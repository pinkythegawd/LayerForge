// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// mod_manager.hpp - Staging, deployment, conflict detection and the
// sdmc:/3ds/LayerForge/state.json manifest for LayeredFS mods.

#pragma once

#include <3ds.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace forge {

// Files deployed by a mod: "moved" entries were rename()d out of staging
// (zero-copy, staging acts as the home the file returns to when disabled),
// "copied" entries were buffered into the Luma folder and must simply be
// deleted on disable.
enum class DeployMode : u8 {
    Copied = 0,
    Moved = 1,
};

struct DeployedEntry {
    std::string relPath;    // relative to sdmc:/luma/titles/<TitleID>/
    DeployMode mode = DeployMode::Copied;
};

struct ModMeta {
    std::string name;
    std::string author;
    std::string version;
    std::string description;
};

struct ModRecord {
    std::string name;
    ModMeta meta;             // filled from mod.json when present
    bool hasMeta = false;
    std::string stagingPath;  // "sdmc:/3ds/LayerForge/mods/<tid>/<name>"
    bool stagingPresent = false;

    size_t stagedFileCount = 0;
    u64 stagedFileSize = 0;

    std::vector<DeployedEntry> deployed;  // manifest entries (active files)
};

struct Conflict {
    std::string relPath;    // clashing path, relative to the Luma title dir
    std::string ownerMod;   // name of the active mod (or "unmanaged") holding it
    bool unmanaged = false; // file exists in Luma folder but no manifest owns it
};

// The mod records known for one title (staged folders + manifest entries).
struct TitleMods {
    std::vector<ModRecord> mods;
};

struct OperationResult {
    bool ok = false;
    bool cancelled = false; // user aborted with B on the progress overlay
    std::string message;    // human readable summary / error description
};

class ModManager {
public:
    using ProgressFn = std::function<bool(size_t done, size_t total, const std::string& label)>;

    static const char* stagingRoot();   // "sdmc:/3ds/LayerForge/mods"
    static const char* statePath();     // "sdmc:/3ds/LayerForge/state.json"
    static const char* lumaTitlesRoot(); // "sdmc:/luma/titles"

    Result init();  // creates directories, loads state.json
    Result rescan();
    void shutdown();

    // ---- queries ----------------------------------------------------------
    // Sorted list of title ids that have staged and/or deployed mods.
    std::vector<u64> titleIdsWithMods() const;
    const TitleMods* modsFor(u64 titleId) const;
    TitleMods* mutableModsFor(u64 titleId);

    // Files present in sdmc:/luma/titles/<TitleID> that no manifest entry owns.
    std::vector<std::string> unmanagedFiles(u64 titleId) const;

    // Relative paths the staged mod would overwrite, with the owner of each.
    std::vector<Conflict> conflictsFor(u64 titleId, const std::string& modName) const;

    static std::string titleIdString(u64 titleId);
    static std::string stagingDirFor(u64 titleId, const std::string& modName);
    static std::string lumaDirFor(u64 titleId);

    // ---- operations -------------------------------------------------------
    OperationResult enable(u64 titleId, const std::string& modName, const ProgressFn& progress);
    OperationResult disable(u64 titleId, const std::string& modName, const ProgressFn& progress);
    OperationResult importUnmanaged(u64 titleId, const ProgressFn& progress);

private:
    ModRecord* findMod(TitleMods& state, const std::string& name);
    bool loadState();
    bool saveState(const std::map<u64, TitleMods>& snapshot) const;
    void reconcileState(); // drop manifest entries whose deployed file vanished

    // Keeps disk information (staging folder contents) in sync with the
    // manifest for one title.
    void refreshTitle(u64 titleId);

    std::map<u64, TitleMods> m_titles;
    bool m_dirty = false;
};

// ---- filesystem helpers (shared with the Luma config module) -------------
namespace fsutil {

struct DirEntryInfo {
    std::string name;
    bool isDir;
    u64 size;
};

std::string joinPath(const std::string& a, const std::string& b);
std::string parentPath(const std::string& path);
std::string leafName(const std::string& path);

bool dirExists(const std::string& path);
bool fileExists(const std::string& path);
bool fileSize(const std::string& path, u64& out);

bool mkdirs(const std::string& path);
bool removeFile(const std::string& path);

// Directory rename of a same-device file. Returns true on success.
bool renamePath(const std::string& from, const std::string& to);

// Atomically replaces `to` with `from`: rename first; when the filesystem
// refuses to overwrite the destination it is removed and the rename retried.
bool atomicSwap(const std::string& from, const std::string& to);

// Buffered 64 KB copy used whenever rename() cannot be used.
bool copyFile(const std::string& from, const std::string& to, u64* outBytesCopied);

bool listDir(const std::string& path, std::vector<DirEntryInfo>& out);

// Recursively collects files relative to `base` (never lists `base` itself).
void collectFilesRel(const std::string& base, const std::string& prefix, std::vector<std::string>& out);

// Deletes empty directories bottom-up, starting at `path` and walking parents
// while staying inside `root` (inclusive).
void pruneEmptyDirs(const std::string& root, const std::string& path);

} // namespace fsutil

} // namespace forge
