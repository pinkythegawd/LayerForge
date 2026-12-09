// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// title_scanner.cpp

#include "title_scanner.hpp"

#include "logger.hpp"

#include <3ds/util/utf.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace forge {

namespace {

// Binary file path pointing at ExeFS:/icon inside a title's
// ARCHIVE_SAVEDATA_AND_CONTENT archive. Word 3 spells "icon" (0x6E6F6369).
constexpr u32 kIconFilePath[5] = {0x00000000, 0x00000000, 0x00000002, 0x6E6F6369, 0x00000000};

FS_Path iconBinaryPath(const u32* data, u32 wordCount) {
    FS_Path path;
    path.type = PATH_BINARY;
    path.size = wordCount * sizeof(u32);
    path.data = data;
    return path;
}

} // namespace

std::string GameInfo::titleIdString() const {
    char buf[20];
    snprintf(buf, sizeof(buf), "%016llX", (unsigned long long)titleId);
    return std::string(buf);
}

std::string smdhStringToUtf8(const u16* src, size_t maxCodeUnits) {
    // Find the terminating NUL first (SMDH strings are NUL padded).
    size_t len = 0;
    while (len < maxCodeUnits && src[len] != 0)
        ++len;
    if (len == 0)
        return std::string();
    if (len > 0x80)
        len = 0x80;

    // A 16-bit code unit needs at most 3 UTF-8 bytes (+1 for the NUL).
    static u8 scratch[0x80 * 3 + 1];
    ssize_t written = utf16_to_utf8(scratch, src, len * sizeof(u8));
    if (written < 0)
        return std::string();
    scratch[written] = '\0';
    return std::string(reinterpret_cast<const char*>(scratch));
}

const SmdhTitle* smdhSelectTitle(const Smdh& smdh) {
    // The SMDH language table uses the same ordering as CFG_Language, so the
    // system language id doubles as the slot index.
    u8 language = 1; // default: English (slot 1)
    if (R_SUCCEEDED(cfguInit())) {
        if (R_FAILED(CFGU_GetSystemLanguage(&language)))
            language = 1;
        cfguExit();
    }
    if (language >= 0x10)
        language = 1;

    const SmdhTitle* chosen = &smdh.titles[language];
    // Some titles only fill the standard locales; fall back to English, then 0.
    if (chosen->shortDescription[0] == 0 && language != 1)
        chosen = &smdh.titles[1];
    if (chosen->shortDescription[0] == 0)
        chosen = &smdh.titles[0];
    return chosen;
}

std::string titleVersionString(u16 version) {
    u32 major = (version >> 10) & 0x3F;
    u32 minor = (version >> 4) & 0x3F;
    u32 micro = version & 0xF;
    char buf[32];
    snprintf(buf, sizeof(buf), "%lu.%lu.%lu", (unsigned long)major, (unsigned long)minor,
             (unsigned long)micro);
    return std::string(buf);
}

bool TitleScanner::readTitleSmdh(u64 titleId, FS_MediaType mediaType, Smdh& out) const {
    u32 archivePath[4] = {
        (u32)(titleId & 0xFFFFFFFF),
        (u32)((titleId >> 32) & 0xFFFFFFFF),
        (u32)mediaType,
        0x00000000,
    };

    Handle handle = 0;
    Result res = FSUSER_OpenFileDirectly(
        &handle,
        ARCHIVE_SAVEDATA_AND_CONTENT,
        iconBinaryPath(archivePath, 4),
        iconBinaryPath(kIconFilePath, 5),
        FS_OPEN_READ,
        0);
    if (R_FAILED(res))
        return false;

    u32 bytesRead = 0;
    res = FSFILE_Read(handle, &bytesRead, 0, &out, sizeof(Smdh));
    FSFILE_Close(handle);

    if (R_FAILED(res) || bytesRead != sizeof(Smdh))
        return false;
    if (memcmp(out.magic, "SMDH", 4) != 0)
        return false;
    return true;
}

bool TitleScanner::scanMediaType(FS_MediaType mediaType, std::vector<GameInfo>& out, void* user,
                                 ProgressFn progress, size_t& indexed) {
    u32 count = 0;
    Result res = AM_GetTitleCount(mediaType, &count);
    if (R_FAILED(res)) {
        if (mediaType != MEDIATYPE_GAME_CARD)
            Logger::error("AM_GetTitleCount failed: %s", resultToString(res).c_str());
        return false;
    }
    if (count == 0)
        return true;

    std::vector<u64> tids(count, 0);
    u32 read = 0;
    res = AM_GetTitleList(&read, mediaType, count, tids.data());
    if (R_FAILED(res)) {
        if (mediaType != MEDIATYPE_GAME_CARD)
            Logger::error("AM_GetTitleList failed: %s", resultToString(res).c_str());
        return false;
    }
    tids.resize(read);

    for (size_t i = 0; i < tids.size(); ++i) {
        u64 tid = tids[i];
        // Keep only application titles (base games / e-shop apps); update
        // partitions (0x0004000E), DLC (0x0004000C) and system titles are
        // dropped here.
        if (((tid >> 32) & 0xFFFF) != 0x00040000)
            continue;

        GameInfo info;
        info.titleId = tid;
        info.mediaType = mediaType;
        info.installed = true;

        AM_TitleInfo titleInfo;
        memset(&titleInfo, 0, sizeof(titleInfo));
        if (R_SUCCEEDED(AM_GetTitleInfo(mediaType, 1, &tid, &titleInfo))) {
            info.version = titleInfo.version;
            info.installedSize = titleInfo.size;
        }

        Smdh smdh;
        memset(&smdh, 0, sizeof(smdh));
        if (readTitleSmdh(tid, mediaType, smdh)) {
            const SmdhTitle* title = smdhSelectTitle(smdh);
            info.name = smdhStringToUtf8(title->longDescription, 0x80);
            if (info.name.empty())
                info.name = smdhStringToUtf8(title->shortDescription, 0x40);
        }
        if (info.name.empty())
            info.name = info.titleIdString();

        out.push_back(info);
        if (progress != nullptr && !progress(user, ++indexed, tids.size()))
            return true; // cancelled: keep whatever was collected so far
    }
    return true;
}

Result TitleScanner::scan(std::vector<GameInfo>& out, void* user, ProgressFn progress) {
    size_t indexed = 0;

    // A LayeredFS patchable game card must be a CTR card.
    bool cardInserted = false;
    FS_CardType cardType = CARD_CTR;
    if (R_SUCCEEDED(FSUSER_CardSlotIsInserted(&cardInserted)) && cardInserted) {
        if (R_FAILED(FSUSER_GetCardType(&cardType)) || cardType != CARD_CTR)
            cardInserted = false;
    }
    if (cardInserted)
        scanMediaType(MEDIATYPE_GAME_CARD, out, user, progress, indexed);

    scanMediaType(MEDIATYPE_SD, out, user, progress, indexed);

    // Stable ordering: lexicographic on the UTF-8 name, tie broken by title id
    // so the list never flickers between rescans.
    struct Cmp {
        bool operator()(const GameInfo& a, const GameInfo& b) const {
            int c = a.name.compare(b.name);
            if (c != 0)
                return c < 0;
            return a.titleId < b.titleId;
        }
    };
    std::sort(out.begin(), out.end(), Cmp());
    return 0;
}

} // namespace forge
