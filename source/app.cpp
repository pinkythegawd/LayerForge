// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// app.cpp - Application state machine: library <-> mods <-> tools, overlays
// and the 60 FPS render/input loop.

#include "app.hpp"

#include "logger.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace forge {

// ---- touch zone ids shared with ui.cpp (rows use ids >= the bases below) --
namespace {
constexpr u16 Z_FILTER_CHIP = 0x0001;
constexpr u16 Z_SCROLLBAR = 0x0002;
constexpr u16 Z_MODAL_OK = 0x0003;
constexpr u16 Z_MODAL_CANCEL = 0x0004;
constexpr u16 Z_SETTINGS_ROW = 0x0100; // + settings index
constexpr u16 Z_LIBRARY_ROW = 0x1000;  // + library row index
constexpr u16 Z_MOD_ROW = 0x2000;      // + mod row index
} // namespace

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

Result App::init() {
    Result res = m_ui.init();
    if (R_FAILED(res))
        return res;

    // Create the data directories before opening the log file so a completely
    // fresh install still gets working logging.
    m_mods.init();

    Logger::init("sdmc:/3ds/LayerForge/error.log");
    Logger::info("LayerForge v%s starting", appVersion());
    m_luma.load();
    Logger::info("Luma3DS patching state: %s", m_luma.describe().c_str());

    scanEverything();
    return 0;
}

// Scanner trampoline: TitleScanner pumps this between title reads.
bool App::scanProgressThunk(void* self, size_t done, size_t total) {
    App* app = static_cast<App*>(self);
    return app->pumpScan(done, total);
}

bool App::pumpScan(size_t done, size_t total) {
    m_busyTitle = "Indexing games";
    m_busyMessage = "Reading SMDH metadata (name + icon)";

    m_ui.beginTop();
    drawTop();
    m_ui.beginBottom();
    drawBottom(); // library behind the overlay
    m_ui.drawProgressOverlay(m_busyTitle, m_busyMessage, done, total);
    m_ui.endFrame();
    return true; // the initial scan cannot be cancelled
}

void App::scanEverything() {
    m_games.clear();
    m_busyTitle = "Scanning titles";
    m_busyMessage = "Enumerating installed games";

    // First frame that tells the user what is happening (AM is not slow, but
    // hundreds of SMDH reads deserve a visible progress bar).
    m_ui.beginTop();
    drawTop();
    m_ui.beginBottom();
    m_ui.drawProgressOverlay(m_busyTitle, m_busyMessage, 0, 1);
    m_ui.endFrame();

    m_scanner.scan(m_games, this, &App::scanProgressThunk);

    m_mods.rescan();
    buildGameList();
}

void App::buildGameList() {
    // Merge staged-only titles into the library.
    std::vector<u64> modded = m_mods.titleIdsWithMods();
    for (u64 tid : modded) {
        bool known = false;
        for (const GameInfo& g : m_games) {
            if (g.titleId == tid) {
                known = true;
                break;
            }
        }
        if (known)
            continue;
        GameInfo info;
        info.titleId = tid;
        info.name = ModManager::titleIdString(tid);
        info.installed = false;
        m_games.push_back(info);
    }
    std::sort(m_games.begin(), m_games.end(), [](const GameInfo& a, const GameInfo& b) {
        int c = a.name.compare(b.name);
        if (c != 0)
            return c < 0;
        return a.titleId < b.titleId;
    });

    for (GameInfo& g : m_games)
        refreshCountsFor(g);
    rebuildLibrary();
}

void App::refreshCountsFor(GameInfo& g) {
    g.modCount = 0;
    g.activeModCount = 0;
    if (const TitleMods* recs = m_mods.modsFor(g.titleId)) {
        g.modCount = recs->mods.size();
        for (const ModRecord& rec : recs->mods) {
            if (!rec.deployed.empty())
                ++g.activeModCount;
        }
    }
}

void App::refreshCounts(u64 titleId) {
    for (GameInfo& g : m_games) {
        if (g.titleId == titleId) {
            refreshCountsFor(g);
            return;
        }
    }
}

void App::run() {
    touchPosition touch{};
    while (aptMainLoop() && !m_exitRequested) {
        clampScrolls();

        m_ui.beginTop();
        drawTop();
        m_ui.beginBottom();
        drawBottom();
        m_ui.endFrame();

        hidScanInput();
        u32 down = hidKeysDown();
        u32 held = hidKeysHeld();
        u32 repeat = hidKeysDownRepeat();
        hidTouchRead(&touch);

        if (m_toastFrames > 0 && --m_toastFrames == 0)
            m_toast.clear();

        handleInput(down, held, repeat, touch);
    }
}

void App::shutdown() {
    m_mods.shutdown();
    m_ui.shutdown();
    Logger::info("LayerForge exiting");
    Logger::shutdown();
}

// ---------------------------------------------------------------------------
// Scroll helpers
// ---------------------------------------------------------------------------

static float maxScrollForRows(size_t rows) {
    float content = (float)rows * listmeta::kRowHeight;
    float visible = listmeta::kListBottom - listmeta::kListTop;
    float max = content - visible;
    return max > 0.0f ? max : 0.0f;
}

void App::clampScrolls() {
    float maxLib = maxScrollForRows(m_libraryRows.size());
    m_scrollLibrary = std::min(maxLib, std::max(0.0f, m_scrollLibrary));
    float maxMods = maxScrollForRows(m_modRows.size());
    m_scrollMods = std::min(maxMods, std::max(0.0f, m_scrollMods));
}

void App::ensureVisible(float& scroll, size_t index, size_t rows) {
    float top = listmeta::kListTop;
    float bottom = listmeta::kListBottom;
    float rowTop = (float)index * listmeta::kRowHeight;
    float rowBottom = rowTop + listmeta::kRowHeight;

    if (rowTop < scroll)
        scroll = rowTop;
    if (rowBottom > scroll + (bottom - top)) {
        scroll = rowBottom - (bottom - top);
        if (scroll < 0.0f)
            scroll = 0.0f;
    }
    (void)rows;
    clampScrolls();
}

void App::listNav(size_t count, size_t& sel, float& scroll, u32 down, u32 repeat) {
    if (count == 0)
        return;
    int upKey = (int)((down | repeat) & KEY_UP);
    int downKey = (int)((down | repeat) & KEY_DOWN);
    if (upKey && sel > 0) {
        --sel;
        ensureVisible(scroll, sel, count);
    } else if (downKey && sel + 1 < count) {
        ++sel;
        ensureVisible(scroll, sel, count);
    }

    // Page jumps (D-pad left/right and shoulder buttons).
    size_t page = 4;
    if (down & (KEY_LEFT | KEY_L)) {
        sel = (sel > page) ? sel - page : 0;
        ensureVisible(scroll, sel, count);
    }
    if (down & (KEY_RIGHT | KEY_R)) {
        sel = std::min(count - 1, sel + page);
        ensureVisible(scroll, sel, count);
    }

    // Circle Pad: smooth free scrolling decoupled from the cursor.
    circlePosition cp;
    hidCircleRead(&cp);
    scroll -= (float)cp.dy * 0.055f;
    clampScrolls();
}

// ---------------------------------------------------------------------------
// Lists
// ---------------------------------------------------------------------------

void App::rebuildLibrary() {
    m_libraryRows.clear();
    m_libraryRowMap.clear();

    for (size_t i = 0; i < m_games.size(); ++i) {
        const GameInfo& g = m_games[i];
        if (m_moddedOnly && g.modCount == 0)
            continue;

        ListRowData row;
        row.title = g.name;
        char sub[112];
        if (g.installed) {
            snprintf(sub, sizeof(sub), "%s - %s - %u mods (%u active)", g.titleIdString().c_str(),
                     g.mediaType == MEDIATYPE_GAME_CARD ? "Game Card" : "SD app",
                     (unsigned)g.modCount, (unsigned)g.activeModCount);
        } else {
            snprintf(sub, sizeof(sub), "%s - staged mods only (not installed)",
                     g.titleIdString().c_str());
        }
        row.subtitle = sub;
        row.iconKey = g.installed ? g.titleId : 0;
        row.iconMedia = g.mediaType;
        row.highlighted = false;
        m_libraryRows.push_back(row);
        m_libraryRowMap.push_back(i);
    }

    if (m_selectLibrary >= m_libraryRows.size())
        m_selectLibrary = m_libraryRows.empty() ? 0 : m_libraryRows.size() - 1;
}

void App::rebuildModList(u64 titleId) {
    m_modsForTitle.clear();
    m_modRows.clear();
    m_modConflicts.clear();
    m_currentTid = titleId;
    if (titleId == 0)
        return;

    if (const TitleMods* recs = m_mods.modsFor(titleId))
        m_modsForTitle = recs->mods;

    for (size_t i = 0; i < m_modsForTitle.size(); ++i) {
        const ModRecord& rec = m_modsForTitle[i];
        ListRowData row;
        row.title = rec.name;
        char sub[112];
        if (!rec.deployed.empty())
            snprintf(sub, sizeof(sub), "ACTIVE - %u files deployed", (unsigned)rec.deployed.size());
        else
            snprintf(sub, sizeof(sub), "%u files - %s", (unsigned)rec.stagedFileCount,
                     formatSize(rec.stagedFileSize).c_str());
        row.subtitle = sub;

        std::vector<Conflict> conflicts;
        if (rec.deployed.empty())
            conflicts = m_mods.conflictsFor(titleId, rec.name);
        m_modConflicts.push_back(conflicts);

        row.badgeConflict = !conflicts.empty();
        row.toggle = rec.deployed.empty() ? 0 : 1;
        row.iconKey = 0;
        m_modRows.push_back(row);
    }

    if (m_selectMod >= m_modRows.size())
        m_selectMod = m_modRows.empty() ? 0 : m_modRows.size() - 1;
}

u64 App::selectedGameTid() const {
    if (m_selectLibrary >= m_libraryRowMap.size())
        return 0;
    return m_games[m_libraryRowMap[m_selectLibrary]].titleId;
}

const ModRecord* App::selectedMod() const {
    if (m_selectMod >= m_modsForTitle.size())
        return nullptr;
    return &m_modsForTitle[m_selectMod];
}

std::string App::legendLibrary() const {
    return "A: Open | Y: Tools | SELECT: Filter | L/R: Page | START: Exit";
}

std::string App::legendMods() const {
    return "A: Toggle | B: Back | Y: Config | X: Rescan | START: Exit";
}

// ---------------------------------------------------------------------------
// Navigation & operations
// ---------------------------------------------------------------------------

void App::openSelectedGame() {
    if (m_selectLibrary >= m_libraryRowMap.size())
        return;
    const GameInfo& g = m_games[m_libraryRowMap[m_selectLibrary]];
    if (g.modCount == 0) {
        showModal(Overlay::Info, "No mods found", g.name,
                  "Create sdmc:/3ds/LayerForge/mods/<TitleID>/<Mod>/", PendingOp::None, "OK", "",
                  g.titleId, "");
        return;
    }
    m_selectMod = 0;
    m_scrollMods = 0;
    rebuildModList(g.titleId);
    m_mode = Mode::Mods;
}

void App::backToLibrary() {
    refreshCounts(m_currentTid);
    rebuildLibrary();
    m_modRows.clear();
    m_modsForTitle.clear();
    m_modConflicts.clear();
    m_currentTid = 0;
    m_scrollMods = 0;
    m_mode = Mode::Library;
}

void App::beginBusyOp(const std::string& title) {
    m_busyTitle = title;
    m_busyMessage = "Preparing...";
    m_overlay = Overlay::Busy;

    // Paint one full frame before blocking inside the operation, so the very
    // first (potentially slow) file never renders as a frozen screen.
    m_ui.beginTop();
    drawTop();
    m_ui.beginBottom();
    drawBottom();
    m_ui.endFrame();
}

void App::finishOp(const OperationResult& r) {
    m_overlay = Overlay::None;
    m_pendingOp = PendingOp::None;
    rebuildModList(m_currentTid);
    refreshCounts(m_currentTid);
    if (r.ok)
        showToast(r.message, IconId::Check);
    else
        showToast("Error: " + r.message, IconId::Cross);
}

void App::toggleMod(bool allowOverwrite) {
    const ModRecord* mod = selectedMod();
    if (mod == nullptr)
        return;

    if (mod->deployed.empty()) {
        // Enabling: check for clashes with active / unmanaged files first.
        std::vector<Conflict> conflicts = m_mods.conflictsFor(m_currentTid, mod->name);
        if (!conflicts.empty() && !allowOverwrite) {
            const Conflict& first = conflicts.front();
            std::string owner = first.ownerMod.empty() ? std::string("(unmanaged files)")
                                                       : first.ownerMod;
            showModal(Overlay::Confirm, "Conflict with " + owner,
                      std::to_string(conflicts.size()) + " clashing file(s), first: " + first.relPath,
                      "Overwrite moves the active owner's files back to its staging folder",
                      PendingOp::Enable, "Overwrite", "Cancel", m_currentTid, mod->name);
            return;
        }
        beginBusyOp("Enabling " + mod->name);
        OperationResult r = m_mods.enable(m_currentTid, mod->name,
                                          [this](size_t d, size_t t, const std::string& l) {
                                              return pumpProgress(d, t, l);
                                          });
        finishOp(r);
    } else {
        beginBusyOp("Disabling " + mod->name);
        OperationResult r = m_mods.disable(m_currentTid, mod->name,
                                           [this](size_t d, size_t t, const std::string& l) {
                                               return pumpProgress(d, t, l);
                                           });
        finishOp(r);
    }
}

void App::runEnable(const std::string& modName) {
    beginBusyOp("Enabling " + modName);
    OperationResult r = m_mods.enable(m_currentTid, modName,
                                      [this](size_t d, size_t t, const std::string& l) {
                                          return pumpProgress(d, t, l);
                                      });
    finishOp(r);
}

void App::runDisable(const std::string& modName) {
    beginBusyOp("Disabling " + modName);
    OperationResult r = m_mods.disable(m_currentTid, modName,
                                       [this](size_t d, size_t t, const std::string& l) {
                                           return pumpProgress(d, t, l);
                                       });
    finishOp(r);
}

void App::rescanMods() {
    m_mods.rescan();
    buildGameList();
    rebuildModList(m_currentTid);
    m_overlay = Overlay::None;
    m_pendingOp = PendingOp::None;
    showToast("Rescan & reconcile complete", IconId::Check);
}

void App::runImport() {
    u64 tid = m_pendingTid != 0 ? m_pendingTid
                                : (m_mode == Mode::Mods ? m_currentTid : selectedGameTid());
    if (tid == 0) {
        showToast("No game selected");
        return;
    }
    m_pendingTid = tid;

    std::vector<std::string> unmanaged = m_mods.unmanagedFiles(tid);
    if (unmanaged.empty()) {
        showToast("No unmanaged Luma mods found for this game");
        return;
    }
    showModal(Overlay::Confirm, "Import existing Luma mods",
              std::to_string(unmanaged.size()) + " unmanaged file(s) in /luma/titles",
              "They move into a managed mod folder (Imported_Mod)", PendingOp::Import, "Import",
              "Cancel", tid, "");
}

bool App::runImportNow() {
    u64 tid = m_pendingTid;
    beginBusyOp("Importing mods");
    OperationResult r = m_mods.importUnmanaged(tid, [this](size_t d, size_t t, const std::string& l) {
        return pumpProgress(d, t, l);
    });
    m_pendingTid = 0;
    m_overlay = Overlay::None;
    m_pendingOp = PendingOp::None;
    if (m_currentTid == tid)
        rebuildModList(tid);
    rebuildLibrary();
    refreshCounts(tid);
    if (r.ok) {
        showToast(r.message, IconId::Check);
        return true;
    }
    showToast("Error: " + r.message, IconId::Cross);
    return false;
}

void App::runTogglePatching() {
    bool currently = m_luma.patchingEnabled();
    bool ok = m_luma.setPatchingEnabled(!currently);
    if (ok) {
        showToast(!currently ? "Game patching ENABLED - reboot to apply"
                             : "Game patching DISABLED for next boot", IconId::Check);
        Logger::info("enable_game_patching -> %d", (int)!currently);
    } else {
        showToast("Failed to write sdmc:/luma/config.ini", IconId::Cross);
    }
    m_overlay = Overlay::None;
    m_pendingOp = PendingOp::None;
}

bool App::pumpProgress(size_t done, size_t total, const std::string& label) {
    m_busyMessage = label;
    m_ui.beginTop();
    drawTop();
    m_ui.beginBottom();
    m_ui.drawProgressOverlay(m_busyTitle, m_busyMessage, done, total);
    m_ui.endFrame();

    hidScanInput();
    if (hidKeysDown() & KEY_B) {
        Logger::info("operation cancelled by user");
        return false;
    }
    return true;
}

void App::showModal(Overlay kind, const std::string& title, const std::string& line1,
                    const std::string& line2, PendingOp op, const std::string& okLabel,
                    const std::string& cancelLabel, u64 tid, const std::string& modName) {
    m_overlay = kind;
    m_modalTitle = title;
    m_modalLine1 = line1;
    m_modalLine2 = line2;
    m_pendingOp = op;
    m_pendingMod = modName;
    m_pendingTid = tid;
    m_modalOk = okLabel.empty() ? "OK" : okLabel;
    m_modalCancel = cancelLabel;
}

void App::showToast(const std::string& message, IconId icon) {
    m_toast = message;
    m_toastFrames = 180;
    m_toastIcon = icon;
}

// ---------------------------------------------------------------------------
// Modal dispatch (shared by A button, tap zones)
// ---------------------------------------------------------------------------

void App::commitModalOk() {
    Overlay kind = m_overlay;
    PendingOp op = m_pendingOp;
    std::string mod = m_pendingMod;
    m_overlay = Overlay::None;
    m_pendingOp = PendingOp::None;

    switch (op) {
        case PendingOp::Enable:
            if (kind == Overlay::Confirm)
                m_mode = Mode::Mods;
            runEnable(mod);
            break;
        case PendingOp::Disable:
            runDisable(mod);
            break;
        case PendingOp::Import:
            runImportNow();
            break;
        case PendingOp::TogglePatching:
            runTogglePatching();
            break;
        case PendingOp::Exit:
            m_exitRequested = true;
            break;
        case PendingOp::None:
        default:
            break;
    }
}

void App::commitModalCancel() {
    m_pendingOp = PendingOp::None;
    m_pendingTid = 0;
    m_overlay = Overlay::None;
}

// ---------------------------------------------------------------------------
// Touch
// ---------------------------------------------------------------------------

bool App::hit(const TouchZone& zone, int px, int py) {
    return px >= zone.left && px < zone.right && py >= zone.top && py < zone.bottom;
}

void App::handleTouch(u32 down, u32 held, const touchPosition& touch) {
    if (down & KEY_TOUCH) {
        m_touchStart = touch;
        m_touchStartScroll = (m_mode == Mode::Mods) ? m_scrollMods : m_scrollLibrary;
        m_touchDrag = false;

        // 1) Overlay buttons always win.
        if (m_overlay == Overlay::Confirm || m_overlay == Overlay::Info) {
            for (const TouchZone& zone : m_ui.zones()) {
                if (!hit(zone, touch.px, touch.py))
                    continue;
                if (zone.id == Z_MODAL_OK)
                    commitModalOk();
                else if (zone.id == Z_MODAL_CANCEL)
                    commitModalCancel();
                return;
            }
            if (m_overlay == Overlay::Confirm)
                commitModalCancel(); // tap outside = cancel
            return;
        }
        if (m_overlay != Overlay::None)
            return;

        // 2) About: any tap returns to the tools drawer.
        if (m_mode == Mode::About) {
            m_mode = Mode::Settings;
            return;
        }

        // 3) Regular screens.
        for (const TouchZone& zone : m_ui.zones()) {
            if (!hit(zone, touch.px, touch.py))
                continue;

            if (zone.id == Z_FILTER_CHIP && m_mode == Mode::Library) {
                toggleFilter();
                return;
            }
            if (zone.id == Z_SCROLLBAR) {
                float range = (float)(touch.py - (int)listmeta::kListTop) /
                              (listmeta::kListBottom - listmeta::kListTop);
                float& scroll = (m_mode == Mode::Mods) ? m_scrollMods : m_scrollLibrary;
                size_t rows = (m_mode == Mode::Mods) ? m_modRows.size() : m_libraryRows.size();
                scroll = maxScrollForRows(rows) * std::min(1.0f, std::max(0.0f, range));
                return;
            }
            if (zone.id >= Z_SETTINGS_ROW && zone.id < Z_LIBRARY_ROW && m_mode == Mode::Settings) {
                size_t idx = zone.id - Z_SETTINGS_ROW;
                m_selectSettings = idx;
                activateSetting(idx);
                return;
            }
            if (zone.id >= Z_LIBRARY_ROW && zone.id < Z_MOD_ROW && m_mode == Mode::Library) {
                size_t idx = zone.id - Z_LIBRARY_ROW;
                if (idx < m_libraryRows.size()) {
                    m_selectLibrary = idx;
                    ensureVisible(m_scrollLibrary, idx, m_libraryRows.size());
                    openSelectedGame();
                }
                return;
            }
            if (zone.id >= Z_MOD_ROW && m_mode == Mode::Mods) {
                size_t idx = zone.id - Z_MOD_ROW;
                if (idx < m_modRows.size()) {
                    if (m_selectMod == idx) {
                        toggleMod(false); // second tap / selected row toggles
                    } else {
                        m_selectMod = idx;
                        ensureVisible(m_scrollMods, idx, m_modRows.size());
                    }
                }
                return;
            }
        }
        return;
    }

    // Drag-to-scroll (held pen/finger that moved beyond the tap threshold).
    if (held & KEY_TOUCH && !m_touchDrag) {
        int dy = (int)touch.py - (int)m_touchStart.py;
        int dx = (int)touch.px - (int)m_touchStart.px;
        if (dy > 14 || dy < -14 || dx > 30 || dx < -30)
            m_touchDrag = true;
    }
    if (held & KEY_TOUCH && m_touchDrag && m_overlay == Overlay::None) {
        if (m_mode == Mode::Library || m_mode == Mode::Mods) {
            float* s = (m_mode == Mode::Mods) ? &m_scrollMods : &m_scrollLibrary;
            size_t rows = (m_mode == Mode::Mods) ? m_modRows.size() : m_libraryRows.size();
            float target = m_touchStartScroll - (float)((int)touch.py - (int)m_touchStart.py);
            *s = std::min(maxScrollForRows(rows), std::max(0.0f, target));
        }
    }
}

void App::toggleFilter() {
    m_moddedOnly = !m_moddedOnly;
    rebuildLibrary();
    showToast(m_moddedOnly ? "Showing games with mods only" : "Showing all installed games");
}

void App::activateSetting(size_t index) {
    switch (index) {
        case 0: { // patching toggle
            std::string current = m_luma.state() == LumaConfig::State::NotFound
                                      ? std::string("config.ini not found")
                                      : m_luma.describe();
            showModal(
                Overlay::Confirm, "Toggle Game Patching", current,
                std::string("sdmc:/luma/config.ini - takes effect after a reboot"),
                PendingOp::TogglePatching, m_luma.patchingEnabled() ? std::string("Disable")
                                                                    : std::string("Enable"),
                "Cancel", m_currentTid != 0 ? m_currentTid : selectedGameTid(), "");
            break;
        }
        case 1: // import existing Luma mods
            runImport();
            break;
        case 2: // rescan & reconcile
            rescanMods();
            break;
        case 3: // about
            m_mode = Mode::About;
            break;
        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// Button input
// ---------------------------------------------------------------------------

void App::handleInput(u32 down, u32 held, u32 repeat, const touchPosition& touch) {
    handleTouch(down, held, touch);

    switch (m_overlay) {
        case Overlay::Busy:
            return; // progress overlays pump their own input via pumpProgress
        case Overlay::Confirm:
            if (down & KEY_A)
                commitModalOk();
            else if (down & KEY_B)
                commitModalCancel();
            return;
        case Overlay::Info:
            if (down & (KEY_A | KEY_B))
                commitModalCancel();
            return;
        case Overlay::None:
        default:
            break;
    }

    if (down & KEY_START) {
        m_exitRequested = true;
        return;
    }

    if (m_mode == Mode::About) {
        if (down & (KEY_A | KEY_B))
            m_mode = Mode::Settings;
        return;
    }

    if (m_mode == Mode::Settings) {
        constexpr size_t kSettingsCount = 4;
        if ((down | repeat) & KEY_UP) {
            if (m_selectSettings > 0)
                --m_selectSettings;
        } else if ((down | repeat) & KEY_DOWN) {
            if (m_selectSettings + 1 < kSettingsCount)
                ++m_selectSettings;
        }
        if (down & KEY_A)
            activateSetting(m_selectSettings);
        if (down & (KEY_B | KEY_Y)) {
            m_mode = (m_currentTid != 0) ? Mode::Mods : Mode::Library;
            m_selectSettings = 0;
        }
        return;
    }

    if (m_mode == Mode::Library) {
        if (down & KEY_A)
            openSelectedGame();
        if (down & (KEY_B | KEY_SELECT))
            toggleFilter();
        if (down & KEY_Y)
            m_mode = Mode::Settings;
        listNav(m_libraryRows.size(), m_selectLibrary, m_scrollLibrary, down, repeat);
        return;
    }

    if (m_mode == Mode::Mods) {
        if (down & KEY_A)
            toggleMod(false);
        if (down & KEY_B)
            backToLibrary();
        if (down & KEY_Y)
            m_mode = Mode::Settings;
        if (down & KEY_X)
            rescanMods();
        listNav(m_modRows.size(), m_selectMod, m_scrollMods, down, repeat);
        return;
    }
}

// ---------------------------------------------------------------------------
// Frame drawing
// ---------------------------------------------------------------------------

void App::drawTop() {
    m_ui.drawTopHeader(appAuthor(), appVersion(), m_luma.patchingEnabled(),
                       m_luma.state() == LumaConfig::State::NotFound);

    if (m_mode == Mode::Mods && m_selectMod < m_modsForTitle.size()) {
        std::string gameName;
        for (const GameInfo& g : m_games) {
            if (g.titleId == m_currentTid) {
                gameName = g.name;
                break;
            }
        }
        if (gameName.empty())
            gameName = ModManager::titleIdString(m_currentTid);

        const ModRecord& rec = m_modsForTitle[m_selectMod];
        std::string metaLine;
        if (rec.hasMeta) {
            std::string author = rec.meta.author.empty() ? std::string("unknown") : rec.meta.author;
            metaLine = "by " + author;
            if (!rec.meta.version.empty())
                metaLine += " - v" + rec.meta.version;
        } else {
            metaLine = "(no mod.json - folder name only)";
        }
        std::string fileLine;
        if (rec.deployed.empty()) {
            fileLine = std::to_string(rec.stagedFileCount) + " files - " +
                       formatSize(rec.stagedFileSize) + " - staged, ready to enable";
        } else {
            fileLine = std::to_string(rec.deployed.size()) + " files deployed to /luma/titles";
        }
        std::string conflictLine;
        if (m_selectMod < m_modConflicts.size() && !m_modConflicts[m_selectMod].empty()) {
            const Conflict& c = m_modConflicts[m_selectMod].front();
            std::string owner = c.ownerMod.empty() ? "(unmanaged)" : c.ownerMod;
            conflictLine = "CONFLICT with " + owner + " over " + c.relPath;
        } else if (!rec.deployed.empty()) {
            conflictLine = "Active - no pending conflicts";
        } else {
            conflictLine = "No conflicts with active mods";
        }
        m_ui.drawModCard(gameName, rec.name, metaLine, fileLine, conflictLine, legendMods());
        return;
    }

    if (m_mode == Mode::About) {
        C2D_Image image{nullptr, nullptr};
        m_ui.drawGameCard(image, "LayerForge",
                          "LayeredFS Mod Manager - v" + std::string(appVersion()),
                          "Manage rom hacks & translations without a PC",
                          "Created by MikePinku", "github.com/pinkythegawd");
        return;
    }

    if (m_selectLibrary < m_libraryRowMap.size()) {
        const GameInfo& g = m_games[m_libraryRowMap[m_selectLibrary]];
        std::string metadataLine;
        if (g.installed)
            metadataLine = std::string(g.mediaType == MEDIATYPE_GAME_CARD ? "Game Card" : "SD app") +
                           " - installed size " + formatSize(g.installedSize);
        else
            metadataLine = "Staged mods only (title not installed)";
        char counts[96];
        snprintf(counts, sizeof(counts), "Mods available: %u - Active: %u", (unsigned)g.modCount,
                 (unsigned)g.activeModCount);

        C2D_Image icon{nullptr, nullptr};
        if (g.installed) {
            u64 tid = g.titleId;
            FS_MediaType mt = g.mediaType;
            icon = m_ui.icons().get(tid, mt, [this, tid, mt](Smdh& smdh) {
                return m_scanner.readTitleSmdh(tid, mt, smdh);
            });
        }
        m_ui.drawGameCard(icon, g.name, g.titleIdString(), metadataLine, counts, legendLibrary());
        return;
    }

    C2D_Image image{nullptr, nullptr};
    m_ui.drawGameCard(image, "No games found",
                      "Create sdmc:/3ds/LayerForge/mods/<TitleID>/<Mod>/",
                      "then use Tools > Rescan to pick them up", "", legendLibrary());
}

void App::drawBottom() {
    switch (m_mode) {
        case Mode::Library: {
            std::string header = "Game Library - " + std::to_string(m_libraryRows.size());
            m_ui.drawList(header, m_moddedOnly ? std::string("MODDED ONLY") : std::string("ALL GAMES"),
                          m_libraryRows, m_selectLibrary, m_scrollLibrary,
                          [this](const ListRowData& row) -> C2D_Image {
                              if (row.iconKey == 0)
                                  return m_ui.iconImage(IconId::Sd); // staged only, no SMDH
                              u64 tid = row.iconKey;
                              FS_MediaType mt = row.iconMedia;
                              return m_ui.icons().get(tid, mt, [this, tid, mt](Smdh& smdh) {
                                  return m_scanner.readTitleSmdh(tid, mt, smdh);
                              });
                          },
                          Z_LIBRARY_ROW);
            break;
        }
        case Mode::Mods: {
            std::string tidLine = ModManager::titleIdString(m_currentTid);
            std::string header = "Mods - " + tidLine;
            m_ui.drawList(header, std::string(), m_modRows, m_selectMod, m_scrollMods,
                          [this](const ListRowData&) {
                              return m_ui.iconImage(IconId::Folder); // mods carry no SMDH
                          },
                          Z_MOD_ROW);
            break;
        }
        case Mode::Settings: {
            std::vector<std::string> items;
            std::vector<bool> marks;
            items.push_back(std::string("Game patching: ") +
                            (m_luma.state() == LumaConfig::State::NotFound
                                 ? "config not found"
                                 : (m_luma.patchingEnabled() ? "ENABLED" : "disabled")));
            marks.push_back(m_luma.patchingEnabled());
            items.push_back("Import existing Luma mods");
            marks.push_back(false);
            items.push_back("Rescan mods & reconcile state");
            marks.push_back(false);
            items.push_back("About LayerForge");
            marks.push_back(false);
            if (m_selectSettings >= items.size())
                m_selectSettings = items.empty() ? 0 : items.size() - 1;
            m_ui.drawSettings(items, m_selectSettings, marks);
            break;
        }
        case Mode::About:
            m_ui.drawAbout(appVersion());
            break;
    }

    switch (m_overlay) {
        case Overlay::Confirm:
            m_ui.drawModal(m_modalTitle, m_modalLine1, m_modalLine2, m_modalOk, m_modalCancel,
                           IconId::Warn);
            break;
        case Overlay::Info:
            m_ui.drawModal(m_modalTitle, m_modalLine1, m_modalLine2, m_modalOk, "", IconId::Info);
            break;
        case Overlay::Busy:
            // During live operations the pump paints this; between frames show
            // a resting reminder.
            m_ui.drawProgressOverlay(m_busyTitle, m_busyMessage, 0, 1);
            break;
        default:
            break;
    }

    if (m_toastFrames > 0 && !m_toast.empty())
        m_ui.drawToast(m_toast, m_toastFrames, m_toastIcon);
}

} // namespace forge
