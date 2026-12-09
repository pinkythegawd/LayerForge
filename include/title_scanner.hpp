// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// title_scanner.hpp - Enumerates installed titles (SD + game card) and reads
// their SMDH metadata (UTF-16 titles + 48x48 icon) through the
// SAVEDATA_AND_CONTENT archive, the same way FBI does.

#pragma once

#include <3ds.h>

#include <string>
#include <vector>

namespace forge {

// Parsed view of an ExeFS:/icon SMDH block.
// Layout matches the on-disk structure exactly (0x36C0 bytes).
struct SmdhTitle {
    u16 shortDescription[0x40];
    u16 longDescription[0x80];
    u16 publisher[0x40];
};

struct Smdh {
    char magic[4];
    u16 version;
    u16 reserved1;
    SmdhTitle titles[0x10];
    u8 ratings[0x10];
    u32 region;
    u32 matchMakerId;
    u64 matchMakerBitId;
    u32 flags;
    u16 eulaVersion;
    u16 reserved;
    u32 optimalBannerFrame;
    u32 streetpassId;
    u64 reserved2;
    u8 smallIcon[0x480];
    u8 largeIcon[0x1200];
};

struct GameInfo {
    u64 titleId = 0;
    std::string name;          // UTF-8 short title from SMDH
    u64 installedSize = 0;     // bytes (0 when unknown)
    u16 version = 0;           // raw title version
    FS_MediaType mediaType = MEDIATYPE_SD;
    bool installed = false;    // installed on this console (vs staged-only entry)
    size_t modCount = 0;       // filled in by ModManager after scanning staging
    size_t activeModCount = 0; // mods currently deployed for this title

    bool hasUpdateOrDlc() const { return ((titleId >> 32) & 0xFFFF) != 0x00040000; }
    std::string titleIdString() const;
};

// Decodes SMDH UTF-16 (LE) strings to UTF-8 using libctru's utf16_to_utf8().
std::string smdhStringToUtf8(const u16* src, size_t maxCodeUnits);

// Picks the SMDH title entry matching the console language (falls back to
// English, then slot 0).
const SmdhTitle* smdhSelectTitle(const Smdh& smdh);

// Formats a 16-bit AM title version as "M.m.p".
std::string titleVersionString(u16 version);

class TitleScanner {
public:
    // Fills `out` with installed application titles (0x00040000 type) from the
    // SD card and, when a CTR game card is inserted, from the game card.
    // `progress` is invoked while indexing metadata; it is pumped on the
    // graphics thread and may cancel the scan by returning false.
    using ProgressFn = bool (*)(void* user, size_t indexed, size_t total);

    Result scan(std::vector<GameInfo>& out, void* user, ProgressFn progress);

    // Reads the SMDH icon block of an installed title. Returns false when the
    // title has no readable icon.
    bool readTitleSmdh(u64 titleId, FS_MediaType mediaType, Smdh& out) const;

private:
    bool scanMediaType(FS_MediaType mediaType, std::vector<GameInfo>& out, void* user,
                       ProgressFn progress, size_t& indexed);
};

} // namespace forge
