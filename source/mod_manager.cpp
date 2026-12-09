// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// mod_manager.cpp - Implements the staging / deployment engine.

#include "mod_manager.hpp"

#include "json.hpp"
#include "logger.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <map>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace forge {

// ---------------------------------------------------------------------------
// fsutil - small POSIX layer over sdmc:/
// ---------------------------------------------------------------------------

namespace fsutil {

std::string joinPath(const std::string& a, const std::string& b) {
    if (a.empty())
        return b;
    if (b.empty())
        return a;
    if (a.back() == '/')
        return a + b;
    return a + "/" + b;
}

std::string parentPath(const std::string& path) {
    size_t slash = path.rfind('/');
    if (slash == std::string::npos)
        return std::string();
    if (slash == 0)
        return "/";
    return path.substr(0, slash);
}

std::string leafName(const std::string& path) {
    size_t slash = path.rfind('/');
    if (slash == std::string::npos)
        return path;
    return path.substr(slash + 1);
}

bool dirExists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool fileExists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool fileSize(const std::string& path, u64& out) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0)
        return false;
    out = (u64)st.st_size;
    return true;
}

bool mkdirs(const std::string& path) {
    // Paths below a "xxx:/" mount prefix ("sdmc:/") skip the mount root;
    // prefixless paths (hosting/testing) create from the very first component.
    size_t start = 0;
    size_t mountEnd = path.find(":/");
    if (mountEnd != std::string::npos)
        start = mountEnd + 2;

    std::string prefix = path.substr(0, start); // "sdmc:/"
    size_t i = start;
    while (i <= path.size()) {
        size_t next = path.find('/', i);
        if (next == std::string::npos)
            next = path.size();
        std::string partial = path.substr(0, next);
        if (partial.size() > prefix.size()) {
            if (mkdir(partial.c_str(), 0777) != 0 && errno != EEXIST) {
                Logger::error("mkdir(%s) failed (errno %d)", partial.c_str(), errno);
                return false;
            }
        }
        if (next == path.size())
            break;
        i = next + 1;
        if (i == path.size())
            break; // trailing slash, already created
    }
    return true;
}

bool removeFile(const std::string& path) {
    if (!fileExists(path))
        return true;
    if (unlink(path.c_str()) != 0) {
        Logger::error("unlink(%s) failed (errno %d)", path.c_str(), errno);
        return false;
    }
    return true;
}

bool renamePath(const std::string& from, const std::string& to) {
    if (rename(from.c_str(), to.c_str()) != 0) {
        Logger::info("rename(%s -> %s) unavailable (errno %d)", from.c_str(), to.c_str(), errno);
        return false;
    }
    return true;
}

bool atomicSwap(const std::string& from, const std::string& to) {
    if (renamePath(from, to))
        return true;
    // Some filesystems refuse to rename over an existing destination.
    if (removeFile(to) && renamePath(from, to))
        return true;
    return false;
}

bool copyFile(const std::string& from, const std::string& to, u64* outBytesCopied) {
    FILE* in = fopen(from.c_str(), "rb");
    if (in == nullptr) {
        Logger::error("open(%s) for copy failed (errno %d)", from.c_str(), errno);
        return false;
    }
    FILE* out = fopen(to.c_str(), "wb");
    if (out == nullptr) {
        Logger::error("create(%s) failed (errno %d)", to.c_str(), errno);
        fclose(in);
        return false;
    }

    static const size_t kChunk = 64 * 1024;
    std::vector<char> buffer(kChunk, 0);
    u64 copied = 0;
    bool ok = true;
    while (true) {
        size_t got = fread(buffer.data(), 1, buffer.size(), in);
        if (got == 0)
            break;
        size_t put = fwrite(buffer.data(), 1, got, out);
        copied += (u64)got;
        if (put != got) {
            Logger::error("write(%s) short after %llu bytes", to.c_str(), (unsigned long long)copied);
            ok = false;
            break;
        }
    }
    fclose(in);
    if (fclose(out) != 0)
        ok = false;
    if (!ok)
        unlink(to.c_str());
    if (outBytesCopied != nullptr)
        *outBytesCopied = copied;
    return ok;
}

bool listDir(const std::string& path, std::vector<DirEntryInfo>& out) {
    DIR* dir = opendir(path.c_str());
    if (dir == nullptr)
        return false;
    while (struct dirent* entry = readdir(dir)) {
        DirEntryInfo info;
        info.name = entry->d_name;
        info.isDir = false;
        info.size = 0;
        if (info.name == "." || info.name == "..")
            continue;
        std::string full = joinPath(path, info.name);
        struct stat st;
        if (stat(full.c_str(), &st) == 0) {
            info.isDir = S_ISDIR(st.st_mode) != 0;
            info.size = S_ISREG(st.st_mode) ? (u64)st.st_size : 0;
        }
        out.push_back(info);
    }
    closedir(dir);
    return true;
}

void collectFilesRel(const std::string& base, const std::string& prefix, std::vector<std::string>& out) {
    std::vector<DirEntryInfo> entries;
    if (!listDir(base, entries))
        return;
    std::sort(entries.begin(), entries.end(),
              [](const DirEntryInfo& a, const DirEntryInfo& b) { return a.name < b.name; });
    for (const DirEntryInfo& e : entries) {
        std::string rel = prefix.empty() ? e.name : joinPath(prefix, e.name);
        if (e.isDir) {
            collectFilesRel(joinPath(base, e.name), rel, out);
        } else {
            out.push_back(rel);
        }
    }
}

void pruneEmptyDirs(const std::string& root, const std::string& path) {
    // Only ever touch paths that live inside (or equal to) the root.
    if (path.compare(0, root.size(), root) != 0)
        return;
    std::string current = path;
    while (current.size() >= root.size()) {
        std::vector<DirEntryInfo> entries;
        bool empty = listDir(current, entries) && entries.empty();
        if (!empty)
            break;
        if (rmdir(current.c_str()) != 0)
            break; // not removable; stop here
        Logger::info("pruned empty directory: %s", current.c_str());
        if (current == root)
            break;
        std::string parent = parentPath(current);
        if (parent.size() < root.size() || parent == current)
            break;
        current = parent;
    }
}

} // namespace fsutil

// ---------------------------------------------------------------------------
// ModManager
// ---------------------------------------------------------------------------

const char* ModManager::stagingRoot() {
    return "sdmc:/3ds/LayerForge/mods";
}

const char* ModManager::statePath() {
    return "sdmc:/3ds/LayerForge/state.json";
}

const char* ModManager::lumaTitlesRoot() {
    return "sdmc:/luma/titles";
}

std::string ModManager::titleIdString(u64 titleId) {
    char buf[20];
    snprintf(buf, sizeof(buf), "%016llX", (unsigned long long)titleId);
    return std::string(buf);
}

std::string ModManager::stagingDirFor(u64 titleId, const std::string& modName) {
    return fsutil::joinPath(fsutil::joinPath(stagingRoot(), titleIdString(titleId)), modName);
}

std::string ModManager::lumaDirFor(u64 titleId) {
    return fsutil::joinPath(lumaTitlesRoot(), titleIdString(titleId));
}

ModRecord* ModManager::findMod(TitleMods& state, const std::string& name) {
    for (ModRecord& mod : state.mods) {
        if (mod.name == name)
            return &mod;
    }
    return nullptr;
}

const TitleMods* ModManager::modsFor(u64 titleId) const {
    auto it = m_titles.find(titleId);
    if (it == m_titles.end())
        return nullptr;
    return &it->second;
}

TitleMods* ModManager::mutableModsFor(u64 titleId) {
    auto it = m_titles.find(titleId);
    if (it == m_titles.end())
        return nullptr;
    return &it->second;
}

std::vector<u64> ModManager::titleIdsWithMods() const {
    std::vector<u64> ids;
    ids.reserve(m_titles.size());
    for (const auto& kv : m_titles)
        ids.push_back(kv.first);
    return ids;
}

Result ModManager::init() {
    if (!fsutil::mkdirs(stagingRoot())) {
        Logger::error("could not create staging root %s", stagingRoot());
        return -1;
    }
    loadState();
    return 0;
}

Result ModManager::rescan() {
    reconcileState();

    std::vector<fsutil::DirEntryInfo> titles;
    fsutil::listDir(stagingRoot(), titles);
    for (const fsutil::DirEntryInfo& t : titles) {
        if (!t.isDir || t.name.size() != 16)
            continue;
        bool hexOk = true;
        for (char c : t.name) {
            if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'))) {
                hexOk = false;
                break;
            }
        }
        if (!hexOk)
            continue;
        u64 tid = strtoull(t.name.c_str(), nullptr, 16);
        if (tid == 0)
            continue;
        refreshTitle(tid);
    }

    saveState(m_titles);
    m_dirty = false;
    return 0;
}

void ModManager::shutdown() {
    if (m_dirty)
        saveState(m_titles);
}

void ModManager::refreshTitle(u64 titleId) {
    TitleMods& state = m_titles[titleId];

    const std::string titleStaging = fsutil::joinPath(stagingRoot(), titleIdString(titleId));
    if (!fsutil::dirExists(titleStaging)) {
        // Mods that are fully deployed (rename-based) keep their manifest even
        // when the staging folder is gone; nothing to refresh.
        return;
    }

    std::vector<fsutil::DirEntryInfo> modDirs;
    fsutil::listDir(titleStaging, modDirs);
    std::sort(modDirs.begin(), modDirs.end(),
              [](const fsutil::DirEntryInfo& a, const fsutil::DirEntryInfo& b) { return a.name < b.name; });

    for (const fsutil::DirEntryInfo& dir : modDirs) {
        if (!dir.isDir)
            continue;
        ModRecord* rec = findMod(state, dir.name);
        if (rec == nullptr) {
            ModRecord fresh;
            fresh.name = dir.name;
            fresh.meta.name = dir.name;
            state.mods.push_back(fresh);
            rec = &state.mods.back();
            m_dirty = true;
        }
        rec->stagingPath = fsutil::joinPath(titleStaging, dir.name);
        rec->stagingPresent = true;

        // mod.json metadata (optional)
        ModMeta meta;
        meta.name = dir.name;
        rec->hasMeta = false;
        std::string metaPath = fsutil::joinPath(rec->stagingPath, "mod.json");
        FILE* mf = fopen(metaPath.c_str(), "rb");
        if (mf != nullptr) {
            std::string raw;
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), mf)) > 0)
                raw.append(buf, n);
            fclose(mf);
            json::Value root;
            std::string err;
            if (json::Value::parse(raw, root, err)) {
                const json::Value* nameVal = root.find("name");
                const json::Value* authorVal = root.find("author");
                const json::Value* versionVal = root.find("version");
                const json::Value* descVal = root.find("description");
                if (nameVal && nameVal->isString())
                    meta.name = nameVal->asString();
                if (authorVal && authorVal->isString())
                    meta.author = authorVal->asString();
                if (versionVal && versionVal->isString())
                    meta.version = versionVal->asString();
                if (descVal && descVal->isString())
                    meta.description = descVal->asString();
                rec->hasMeta = true;
            } else {
                Logger::warn("bad mod.json in %s: %s", metaPath.c_str(), err.c_str());
            }
        }
        rec->meta = meta;

        // staged contents (everything except mod.json itself)
        std::vector<std::string> files;
        fsutil::collectFilesRel(rec->stagingPath, "", files);
        rec->stagedFileCount = 0;
        rec->stagedFileSize = 0;
        for (const std::string& rel : files) {
            if (rel == "mod.json")
                continue;
            rec->stagedFileCount++;
            u64 sz = 0;
            if (fsutil::fileSize(fsutil::joinPath(rec->stagingPath, rel), sz))
                rec->stagedFileSize += sz;
        }
    }
}

bool ModManager::loadState() {
    FILE* f = fopen(statePath(), "rb");
    if (f == nullptr)
        return false;

    std::string raw;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        raw.append(buf, n);
    fclose(f);

    json::Value root;
    std::string err;
    if (!json::Value::parse(raw, root, err)) {
        Logger::error("state.json parse failed: %s", err.c_str());
        return false;
    }

    const json::Value* titles = root.find("titles");
    if (titles == nullptr || !titles->isObject())
        return true;

    for (size_t i = 0; i < titles->memberCount(); ++i) {
        u64 tid = strtoull(titles->memberKey(i).c_str(), nullptr, 16);
        if (tid == 0)
            continue;
        const json::Value& val = titles->memberValue(i);
        const json::Value* mods = val.find("mods");
        if (mods == nullptr || !mods->isArray())
            continue;

        TitleMods& state = m_titles[tid];
        for (size_t j = 0; j < mods->size(); ++j) {
            const json::Value* mod = mods->at(j);
            if (mod == nullptr)
                continue;
            const json::Value* name = mod->find("name");
            if (name == nullptr)
                continue;

            ModRecord rec;
            rec.name = name->asString();
            rec.meta.name = rec.name;
            const json::Value* author = mod->find("author");
            const json::Value* version = mod->find("version");
            const json::Value* desc = mod->find("description");
            if (author && author->isString())
                rec.meta.author = author->asString();
            if (version && version->isString())
                rec.meta.version = version->asString();
            if (desc && desc->isString())
                rec.meta.description = desc->asString();
            rec.stagingPath = stagingDirFor(tid, rec.name);
            rec.stagingPresent = fsutil::dirExists(rec.stagingPath);

            const json::Value* entries = mod->find("entries");
            if (entries != nullptr && entries->isArray()) {
                for (size_t k = 0; k < entries->size(); ++k) {
                    const json::Value* e = entries->at(k);
                    if (e == nullptr)
                        continue;
                    const json::Value* path = e->find("path");
                    const json::Value* mode = e->find("mode");
                    if (path == nullptr)
                        continue;
                    DeployedEntry de;
                    de.relPath = path->asString();
                    de.mode = (mode != nullptr && mode->asNumber(0) == 1) ? DeployMode::Moved
                                                                          : DeployMode::Copied;
                    if (!de.relPath.empty())
                        rec.deployed.push_back(de);
                }
            }
            state.mods.push_back(rec);
        }
    }
    Logger::info("loaded state.json with %u titles", (unsigned)m_titles.size());
    return true;
}

bool ModManager::saveState(const std::map<u64, TitleMods>& snapshot) const {
    json::Value root = json::Value::makeObject();
    root.set("version", json::Value::makeNumber(1));
    json::Value titles = json::Value::makeObject();
    for (const auto& kv : snapshot) {
        if (kv.second.mods.empty())
            continue;
        json::Value titleVal = json::Value::makeObject();
        json::Value mods = json::Value::makeArray();
        for (const ModRecord& rec : kv.second.mods) {
            json::Value mod = json::Value::makeObject();
            mod.set("name", json::Value::makeString(rec.name));
            if (rec.hasMeta || !rec.meta.author.empty())
                mod.set("author", json::Value::makeString(rec.meta.author));
            if (rec.hasMeta || !rec.meta.version.empty())
                mod.set("version", json::Value::makeString(rec.meta.version));
            json::Value entries = json::Value::makeArray();
            for (const DeployedEntry& de : rec.deployed) {
                json::Value e = json::Value::makeObject();
                e.set("path", json::Value::makeString(de.relPath));
                e.set("mode", json::Value::makeNumber(de.mode == DeployMode::Moved ? 1 : 0));
                entries.append(e);
            }
            mod.set("entries", entries);
            mods.append(mod);
        }
        titleVal.set("mods", mods);
        titles.set(titleIdString(kv.first), titleVal);
    }
    root.set("titles", titles);

    const std::string tmp = std::string(statePath()) + ".tmp";
    std::string data = root.dump();
    FILE* f = fopen(tmp.c_str(), "wb");
    if (f == nullptr) {
        Logger::error("cannot write %s (errno %d)", tmp.c_str(), errno);
        return false;
    }
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    if (fclose(f) != 0)
        ok = false;
    if (!ok) {
        unlink(tmp.c_str());
        return false;
    }
    if (!fsutil::atomicSwap(tmp, statePath())) {
        Logger::error("state.json swap failed (errno %d)", errno);
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

void ModManager::reconcileState() {
    bool changed = false;
    for (auto& kv : m_titles) {
        TitleMods& state = kv.second;
        for (ModRecord& rec : state.mods) {
            std::vector<DeployedEntry> keep;
            keep.reserve(rec.deployed.size());
            for (DeployedEntry& de : rec.deployed) {
                std::string target = fsutil::joinPath(lumaDirFor(kv.first), de.relPath);
                if (fsutil::fileExists(target)) {
                    keep.push_back(de);
                } else {
                    Logger::warn("manifest entry vanished: %s (%s)", target.c_str(), rec.name.c_str());
                    changed = true;
                }
            }
            rec.deployed.swap(keep);
        }
        for (size_t i = 0; i < state.mods.size();) {
            if (state.mods[i].deployed.empty() && !state.mods[i].stagingPresent) {
                Logger::info("forgetting mod %s (no staging, no deployment)", state.mods[i].name.c_str());
                state.mods.erase(state.mods.begin() + i);
                changed = true;
            } else {
                ++i;
            }
        }
    }
    if (changed) {
        saveState(m_titles);
        m_dirty = false;
    }
}

std::vector<std::string> ModManager::unmanagedFiles(u64 titleId) const {
    const std::string lumaDir = lumaDirFor(titleId);
    std::vector<std::string> all;
    if (fsutil::dirExists(lumaDir))
        fsutil::collectFilesRel(lumaDir, "", all);

    std::vector<std::string> owned;
    auto it = m_titles.find(titleId);
    if (it != m_titles.end()) {
        for (const ModRecord& rec : it->second.mods)
            for (const DeployedEntry& de : rec.deployed)
                owned.push_back(de.relPath);
    }
    std::sort(owned.begin(), owned.end());

    std::vector<std::string> out;
    for (const std::string& rel : all) {
        if (!std::binary_search(owned.begin(), owned.end(), rel))
            out.push_back(rel);
    }
    return out;
}

std::vector<Conflict> ModManager::conflictsFor(u64 titleId, const std::string& modName) const {
    std::vector<Conflict> out;
    const std::string staging = stagingDirFor(titleId, modName);
    std::vector<std::string> files;
    if (fsutil::dirExists(staging))
        fsutil::collectFilesRel(staging, "", files);
    // mod.json is metadata, payload comparisons simply ignore it.
    files.erase(std::remove(files.begin(), files.end(), "mod.json"), files.end());
    if (files.empty())
        return out;

    std::vector<std::string> owned;
    std::vector<std::string> owners;
    auto it = m_titles.find(titleId);
    if (it != m_titles.end()) {
        for (const ModRecord& rec : it->second.mods) {
            if (rec.name == modName)
                continue;
            for (const DeployedEntry& de : rec.deployed) {
                owned.push_back(de.relPath);
                owners.push_back(rec.name);
            }
        }
    }

    // Unmanaged files currently sitting in the Luma folder are also clashes:
    // silently overwriting them would destroy a hand-made setup (import it
    // through the Tools drawer instead).
    std::vector<std::string> unmanaged = unmanagedFiles(titleId);
    for (const std::string& rel : unmanaged) {
        owned.push_back(rel);
        owners.push_back("");
    }

    for (const std::string& rel : files) {
        for (size_t i = 0; i < owned.size(); ++i) {
            if (owned[i] == rel) {
                Conflict c;
                c.relPath = rel;
                c.ownerMod = owners[i];
                c.unmanaged = owners[i].empty();
                out.push_back(c);
                break;
            }
        }
    }
    return out;
}

OperationResult ModManager::enable(u64 titleId, const std::string& modName, const ProgressFn& progress) {
    OperationResult result;

    TitleMods& state = m_titles[titleId]; // creates on demand
    ModRecord* rec = findMod(state, modName);
    if (rec == nullptr) {
        result.message = modName + " is not known to LayerForge";
        return result;
    }
    if (!fsutil::dirExists(rec->stagingPath)) {
        if (!rec->deployed.empty()) {
            // Zero staged files, full deployment: already enabled.
            result.ok = true;
            result.message = "already enabled";
            return result;
        }
        result.message = "staged folder not found: " + rec->stagingPath;
        return result;
    }

    std::vector<std::string> files;
    fsutil::collectFilesRel(rec->stagingPath, "", files);
    // mod.json is LayerForge metadata, never a LayeredFS payload.
    files.erase(std::remove(files.begin(), files.end(), "mod.json"), files.end());
    if (files.empty()) {
        result.message = "staged folder is empty: " + rec->stagingPath;
        return result;
    }

    const std::string lumaDir = lumaDirFor(titleId);
    if (!fsutil::mkdirs(lumaDir)) {
        result.message = "cannot create " + lumaDir + " (is the SD writable?)";
        Logger::error("enable(%s) aborted: %s", modName.c_str(), result.message.c_str());
        return result;
    }

    for (size_t fi = 0; fi < files.size(); ++fi) {
        const std::string& rel = files[fi];
        const std::string src = fsutil::joinPath(rec->stagingPath, rel);
        const std::string target = fsutil::joinPath(lumaDir, rel);

        // Resolve an existing clash at this exact path first so that disabling
        // either mod later always returns files to the correct home.
        for (ModRecord& other : state.mods) {
            if (other.name == modName)
                continue;
            for (size_t k = 0; k < other.deployed.size();) {
                if (other.deployed[k].relPath != rel) {
                    ++k;
                    continue;
                }
                if (other.deployed[k].mode == DeployMode::Moved && fsutil::fileExists(target)) {
                    // Move the borrowed file back into the owner's staging dir.
                    const std::string home = fsutil::joinPath(other.stagingPath, rel);
                    fsutil::mkdirs(fsutil::parentPath(home));
                    if (fsutil::renamePath(target, home)) {
                        Logger::info("returned %s to %s", rel.c_str(), other.name.c_str());
                    }
                }
                other.deployed.erase(other.deployed.begin() + k);
                m_dirty = true;
            }
        }

        // The active path must exist up to the deepest component of rel.
        fsutil::mkdirs(fsutil::parentPath(target));

        DeployedEntry entry;
        entry.relPath = rel;

        // Fast path: zero-copy rename out of staging; buffered copy (64 KB
        // chunks) only when rename is refused by the filesystem.
        if (fsutil::renamePath(src, target))
            entry.mode = DeployMode::Moved;
        else if (fsutil::copyFile(src, target, nullptr))
            entry.mode = DeployMode::Copied;
        else {
            result.message = "failed to deploy " + rel;
            Logger::error("enable(%s): %s", modName.c_str(), result.message.c_str());
            saveState(m_titles);
            return result;
        }

        // Replace or append this mod's manifest entry for rel (checkpointed
        // per file so an interrupted deployment can never lose ownership).
        bool replaced = false;
        for (DeployedEntry& existing : rec->deployed) {
            if (existing.relPath == rel) {
                existing.mode = entry.mode;
                replaced = true;
            }
        }
        if (!replaced)
            rec->deployed.push_back(entry);
        saveState(m_titles);
        m_dirty = false;

        if (progress != nullptr && !progress(fi + 1, files.size(), rel)) {
            result.cancelled = true;
            result.ok = true;
            result.message = "deployment cancelled; " + std::to_string(fi + 1) + " of " +
                             std::to_string(files.size()) + " files deployed";
            return result;
        }
    }

    refreshTitle(titleId);
    result.ok = true;
    result.message = std::to_string(files.size()) + " files deployed";
    Logger::info("enabled mod %s for %016llX: %s", modName.c_str(), (unsigned long long)titleId,
                 result.message.c_str());
    return result;
}

OperationResult ModManager::disable(u64 titleId, const std::string& modName, const ProgressFn& progress) {
    OperationResult result;

    auto it = m_titles.find(titleId);
    if (it == m_titles.end()) {
        result.message = "no such mod is active";
        return result;
    }
    TitleMods& state = it->second;
    ModRecord* rec = findMod(state, modName);
    if (rec == nullptr) {
        result.message = "no such mod is active";
        return result;
    }
    if (rec->deployed.empty()) {
        result.ok = true;
        result.message = "already disabled";
        return result;
    }

    const std::string lumaDir = lumaDirFor(titleId);
    const std::string staging = stagingDirFor(titleId, modName);

    std::vector<DeployedEntry> entries = rec->deployed;
    size_t total = entries.size();
    for (size_t ei = 0; ei < entries.size(); ++ei) {
        const DeployedEntry& de = entries[ei];
        const std::string target = fsutil::joinPath(lumaDir, de.relPath);

        if (!fsutil::fileExists(target)) {
            Logger::warn("disable(%s): %s already gone", modName.c_str(), target.c_str());
        } else if (de.mode == DeployMode::Moved) {
            const std::string home = fsutil::joinPath(staging, de.relPath);
            fsutil::mkdirs(fsutil::parentPath(home));
            if (!fsutil::renamePath(target, home)) {
                // Same-device rename should normally succeed; try a buffer
                // copy back as a last resort before giving up.
                if (!fsutil::copyFile(target, home, nullptr)) {
                    result.message = "critical: could not return " + de.relPath;
                    Logger::error("disable(%s): %s", modName.c_str(), result.message.c_str());
                    return result; // keep the entry so a retry can still fix it
                }
                fsutil::removeFile(target);
            }
        } else if (!fsutil::removeFile(target)) {
            result.message = "failed to remove " + de.relPath;
            Logger::error("disable(%s): %s", modName.c_str(), result.message.c_str());
            return result;
        }

        // Drop the entry now (checkpoint), so an interrupted disable never
        // removes a file twice.
        auto found = std::find_if(rec->deployed.begin(), rec->deployed.end(),
                                  [&de](const DeployedEntry& e) { return e.relPath == de.relPath; });
        if (found != rec->deployed.end())
            rec->deployed.erase(found);
        saveState(m_titles);
        m_dirty = false;

        if (progress != nullptr && !progress(ei + 1, total, de.relPath)) {
            result.cancelled = true;
            result.ok = true;
            result.message = "disable cancelled; some files remain deployed";
            return result;
        }
    }

    fsutil::pruneEmptyDirs(std::string(lumaTitlesRoot()), lumaDir);
    refreshTitle(titleId);
    result.ok = true;
    result.message = std::to_string(total) + " files returned to staging";
    Logger::info("disabled mod %s for %016llX", modName.c_str(), (unsigned long long)titleId);
    return result;
}

OperationResult ModManager::importUnmanaged(u64 titleId, const ProgressFn& progress) {
    OperationResult result;

    std::vector<std::string> files = unmanagedFiles(titleId);
    if (files.empty()) {
        result.message = "there are no unmanaged files to import";
        return result;
    }

    const std::string titleStaging = fsutil::joinPath(stagingRoot(), titleIdString(titleId));
    if (!fsutil::mkdirs(titleStaging)) {
        result.message = "cannot create " + titleStaging;
        return result;
    }

    // Pick a unique wrapper name: Imported_Mod, Imported_Mod 2, ...
    std::string wrapName = "Imported_Mod";
    auto it = m_titles.find(titleId);
    if (it != m_titles.end()) {
        int suffix = 2;
        while (findMod(it->second, wrapName) != nullptr ||
               fsutil::dirExists(fsutil::joinPath(titleStaging, wrapName)))
            wrapName = "Imported_Mod " + std::to_string(suffix++);
    }
    const std::string wrapDir = fsutil::joinPath(titleStaging, wrapName);
    if (!fsutil::mkdirs(wrapDir)) {
        result.message = "cannot create " + wrapDir;
        return result;
    }

    const std::string lumaDir = lumaDirFor(titleId);
    size_t total = files.size();
    for (size_t i = 0; i < files.size(); ++i) {
        const std::string& rel = files[i];
        const std::string src = fsutil::joinPath(lumaDir, rel);
        const std::string dst = fsutil::joinPath(wrapDir, rel);
        fsutil::mkdirs(fsutil::parentPath(dst));
        if (!fsutil::renamePath(src, dst)) {
            // Same-device rename is normally instant; copy+delete fallback
            // keeps the import under way in every other case.
            if (!fsutil::copyFile(src, dst, nullptr) || !fsutil::removeFile(src)) {
                result.message = "could not move " + rel;
                Logger::error("import(%016llX): %s", (unsigned long long)titleId, result.message.c_str());
                saveState(m_titles);
                return result;
            }
        }
        if (progress != nullptr && !progress(i + 1, total, rel)) {
            result.cancelled = true;
            result.ok = true;
            result.message = "import cancelled after " + std::to_string(i + 1) + " files";
            refreshTitle(titleId);
            saveState(m_titles);
            return result;
        }
    }

    // mod.json so the UI can present it nicely.
    json::Value meta = json::Value::makeObject();
    meta.set("name", json::Value::makeString(wrapName));
    meta.set("author", json::Value::makeString(""));
    meta.set("version", json::Value::makeString(""));
    meta.set("description", json::Value::makeString("Imported from sdmc:/luma/titles"));
    FILE* mf = fopen(fsutil::joinPath(wrapDir, "mod.json").c_str(), "wb");
    if (mf != nullptr) {
        std::string data = meta.dump();
        fwrite(data.data(), 1, data.size(), mf);
        fclose(mf);
    }

    fsutil::pruneEmptyDirs(std::string(lumaTitlesRoot()), lumaDir);
    refreshTitle(titleId);
    saveState(m_titles);
    m_dirty = false;

    result.ok = true;
    result.message = "imported " + std::to_string(total) + " files as \"" + wrapName + "\"";
    Logger::info("imported %016llX -> %s", (unsigned long long)titleId, wrapName.c_str());
    return result;
}

} // namespace forge
