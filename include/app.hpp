// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// app.hpp - Application state machine: library <-> mods <-> tools, overlays
// and the main render/input loop.

#pragma once

#include <3ds.h>

#include <string>
#include <vector>

#include "luma_config.hpp"
#include "mod_manager.hpp"
#include "title_scanner.hpp"
#include "ui.hpp"

namespace forge {

class App {
public:
    static const char* appVersion() { return "1.0.0"; }
    static const char* appAuthor() { return "MikePinku"; }

    Result init();
    void run();
    void shutdown();

private:
    enum class Mode : u8 {
        Library,  // bottom: game list (Mode 1)
        Mods,     // bottom: mod list for m_currentTid (Mode 2)
        Settings, // bottom: tools & settings drawer (Mode 3, via Y)
        About,    // bottom: credits overlay
    };

    enum class Overlay : u8 {
        None,
        Info,    // single-button modal
        Confirm, // two-button modal (OK = pink, Cancel = dim)
        Busy,    // progress overlay (drives its own frames via the op pump)
    };

    enum class PendingOp : u8 {
        None,
        Enable,
        Disable,
        Import,
        TogglePatching,
        Exit,
    };

    // ---- lifecycle ------------------------------------------------------
    void scanEverything();
    static bool scanProgressThunk(void* self, size_t done, size_t total);
    bool pumpScan(size_t done, size_t total);

    // ---- lists ----------------------------------------------------------
    void buildGameList();
    void refreshCountsFor(GameInfo& game);
    void refreshCounts(u64 titleId);
    void rebuildLibrary();
    void rebuildModList(u64 titleId);

    // ---- navigation / actions --------------------------------------------
    u64 selectedGameTid() const;
    const ModRecord* selectedMod() const;
    std::string legendLibrary() const;
    std::string legendMods() const;

    void openSelectedGame();
    void backToLibrary();
    void toggleMod(bool allowOverwrite);
    void runEnable(const std::string& modName);
    void runDisable(const std::string& modName);
    void rescanMods();
    void runImport();
    bool runImportNow();
    void runTogglePatching();
    void toggleFilter();
    void activateSetting(size_t index);

    // ---- overlays ---------------------------------------------------------
    void beginBusyOp(const std::string& title);
    void finishOp(const OperationResult& result);
    bool pumpProgress(size_t done, size_t total, const std::string& label);
    void showModal(Overlay kind, const std::string& title, const std::string& line1,
                   const std::string& line2, PendingOp op, const std::string& okLabel,
                   const std::string& cancelLabel, u64 tid, const std::string& modName);
    void commitModalOk();
    void commitModalCancel();
    void showToast(const std::string& message, IconId icon = IconId::None);

    // ---- per-frame --------------------------------------------------------
    void clampScrolls();
    void ensureVisible(float& scroll, size_t index, size_t rows);
    void listNav(size_t count, size_t& sel, float& scroll, u32 down, u32 repeat);
    void handleInput(u32 down, u32 held, u32 repeat, const touchPosition& touch);
    void handleTouch(u32 down, u32 held, const touchPosition& touch);
    static bool hit(const TouchZone& zone, int px, int py);
    void drawTop();
    void drawBottom();

    // ---- state -------------------------------------------------------------
    Ui m_ui;
    ModManager m_mods;
    LumaConfig m_luma;
    TitleScanner m_scanner;

    Mode m_mode = Mode::Library;
    Overlay m_overlay = Overlay::None;

    std::vector<GameInfo> m_games;        // library entries (installed + staged-only)
    std::vector<ListRowData> m_libraryRows;
    std::vector<size_t> m_libraryRowMap;  // row -> m_games index
    bool m_moddedOnly = false;

    u64 m_currentTid = 0;
    std::vector<ModRecord> m_modsForTitle;
    std::vector<ListRowData> m_modRows;
    std::vector<std::vector<Conflict>> m_modConflicts;

    size_t m_selectLibrary = 0;
    size_t m_selectMod = 0;
    size_t m_selectSettings = 0;
    float m_scrollLibrary = 0;
    float m_scrollMods = 0;

    // modal state
    std::string m_modalTitle, m_modalLine1, m_modalLine2;
    std::string m_modalOk, m_modalCancel;
    PendingOp m_pendingOp = PendingOp::None;
    std::string m_pendingMod;
    u64 m_pendingTid = 0;

    // busy state
    std::string m_busyTitle;
    std::string m_busyMessage;

    // touch state
    touchPosition m_touchStart{};
    float m_touchStartScroll = 0;
    bool m_touchDrag = false;

    // toast
    std::string m_toast;
    u32 m_toastFrames = 0;
    IconId m_toastIcon = IconId::None;

    bool m_exitRequested = false;
};

} // namespace forge
