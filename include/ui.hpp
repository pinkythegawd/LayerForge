// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// ui.hpp - Citro2D dual-screen rendering, theme constants, icon cache and
// touch zone tracking.

#pragma once

#include <3ds.h>
#include <citro2d.h>

#include <functional>
#include <string>
#include <vector>

#include "title_scanner.hpp"

namespace forge {

// ---- Theme (MikePinku "Electric" dark palette) ----------------------------
// All colors are pre-swapped C2D_Color32 RGBA8 constants.
namespace theme {
constexpr u32 BG          = 0xFF1A1412; // #12141A deep slate background
constexpr u32 BG_ALT      = 0xFF291C1C; // subtle elevated backdrop
constexpr u32 SURFACE     = 0xFF29201C; // #1C2029 charcoal cards
constexpr u32 SURFACE_HI  = 0xFF392E28; // selected / pressed card
constexpr u32 ACCENT      = 0xFF8A3EFF; // #FF3E8A electric pink
constexpr u32 ACCENT_DIM  = 0xFF50152A; // dimmed pink (idle borders)
constexpr u32 MINT        = 0xFF9DE52E; // #2EE59D enabled / success
constexpr u32 AMBER       = 0xFF20B0FF; // #FFB020 warning / conflict
constexpr u32 TEXT        = 0xFFFAF6F4; // #F4F6FA primary text
constexpr u32 TEXT_DIM    = 0xFFB5A39A; // #9AA3B5 secondary text
constexpr u32 SCROLLBAR   = 0xFF46383E; // scrollbar track
constexpr u32 LINE        = 0xFF332A2E; // hairline separators
} // namespace theme

// Text drawing scale presets for the 30px system font.
constexpr float TXT_LG = 0.85f; // top screen titles
constexpr float TXT_MD = 0.55f; // list rows
constexpr float TXT_SM = 0.38f; // metadata lines
constexpr float TXT_XS = 0.33f; // legends

constexpr int TOP_W = 400;
constexpr int TOP_H = 240;
constexpr int BOT_W = 320;
constexpr int BOT_H = 240;

// Shared list metrics (used by the UI renderer and the App scrollers).
namespace listmeta {
constexpr float kRowHeight = 56.0f;
constexpr float kListTop = 44.0f;
constexpr float kListBottom = BOT_H - 4.0f;
constexpr float kListLeft = 6.0f;
constexpr float kListRight = BOT_W - 14.0f;
} // namespace listmeta

struct TouchZone {
    int left = 0, top = 0, right = 0, bottom = 0;
    u16 id = 0;
};

// ---- Built-in pixel icon sheet (data/icons.bin, 16x16 px per glyph) ------
// Order must match the generator layout (8 columns x 2 rows).
enum class IconId : u8 {
    None = 0,
    Search,   // magnifier
    Folder,   // mod folder
    Cart,     // game card / title
    Gear,     // settings
    Info,     // circled i
    Check,    // success
    Cross,    // failure
    Plus,     // add / import
    Trash,    // delete
    Warn,     // conflict triangle
    Refresh,  // rescan / busy spinner
    Back,     // left arrow
    Sd,       // SD card (staged only)
    List,     // list / legend
    Download, // import from SD
    Dot,      // plain accent dot
};

// Descriptor the UI needs to draw one row in either list mode.
struct ListRowData {
    std::string title;
    std::string subtitle;
    u64 iconKey = 0;       // 0 = no icon request; otherwise game title id
    FS_MediaType iconMedia = MEDIATYPE_SD;
    bool highlighted = false;
    bool badgeConflict = false;
    int toggle = -1;       // toggle switch: -1 none, 0 = off, 1 = on
};

class IconCache {
public:
    void reset();

    // Returns a drawable image, loading the icon on demand through `fetch`
    // (which must produce a filled SMDH and may return false). When nothing
    // is available, the image carries tex == nullptr. Rarely-touched textures
    // are evicted automatically to cap VRAM/linear-memory usage on O3DS.
    C2D_Image get(u64 key, FS_MediaType mediaType, const std::function<bool(Smdh&)>& fetch);

    // Frees GPU textures not touched within `maxAge` frames.
    void evictOld(u32 maxAge);

private:
    struct Slot {
        u64 key = 0;
        u32 media = 0;
        u32 lastUse = 0;
        bool used = false;
        C3D_Tex tex{};
        Tex3DS_SubTexture subtex{48, 48, 0.0f, 48 / 64.0f, 48 / 64.0f, 0.0f};
    };

    Slot m_slots[24];
    u32 m_frame = 0;
};

class Ui {
public:
    Result init();
    void shutdown();

    // Frame lifecycle: beginTop opens a frame and clears the top screen;
    // drawing follows on both screens; endFrame commits and presents.
    // TouchZone records added while drawing the bottom screen form the
    // interactive map for this frame (ids: see kZone* constants in ui.cpp).
    void beginTop();
    void beginBottom();
    void endFrame();
    void addZone(int x, int y, int w, int h, u16 id);
    const std::vector<TouchZone>& zones() const { return m_zones; }

    // ---- top screen (400x240) --------------------------------------------
    void drawTopHeader(const std::string& author, const std::string& version, bool patchingOn,
                       bool configMissing);
    void drawGameCard(C2D_Image icon, const std::string& game, const std::string& tidLine,
                      const std::string& metadataLine, const std::string& countLine,
                      const std::string& legend);
    void drawModCard(const std::string& game, const std::string& modName,
                     const std::string& metaLine, const std::string& fileLine,
                     const std::string& conflictLine, const std::string& legend);

    // ---- bottom screen (320x240) -----------------------------------------
    void drawList(const std::string& header, const std::string& rightChip,
                  const std::vector<ListRowData>& rows, size_t selectedIndex, float scrollY,
                  const std::function<C2D_Image(const ListRowData&)>& iconFor, u16 rowIdBase);
    void drawSettings(const std::vector<std::string>& items, size_t selected,
                      const std::vector<bool>& enabledItems);
    void drawAbout(const std::string& version);
    void drawModal(const std::string& title, const std::string& bodyLine1,
                   const std::string& bodyLine2, const std::string& okLabel,
                   const std::string& cancelLabel, IconId icon = IconId::None);
    void drawProgressOverlay(const std::string& title, const std::string& message, size_t done,
                             size_t total);
    void drawToast(const std::string& message, u32 framesLeft, IconId icon = IconId::None);

    // Icon cache access for lazy SMDH-backed icons.
    IconCache& icons() { return m_icons; }

    // Built-in pixel icons (compiled-in 128x32 RGBA8 sheet). Returns a
    // C2D_Image handle usable anywhere an SMDH icon is drawn; safe to call
    // every frame. Returns null images when the sheet failed to upload.
    C2D_Image iconImage(IconId id) const;

    // Draws one sheet glyph at integer-pixel scale around its 16x16 design.
    void icon(IconId id, float x, float y, float scale, float depth = 0.55f);

    // Text helper: parses into the given buffer and draws immediately.
    // Overlays (modals/progress/toast) must draw above the dim rectangle, so
    // they pass an explicit depth greater than the overlay panel's depth.
    static void text(C2D_TextBuf buf, const char* str, float x, float y, u32 flags, u32 color,
                     float scale, float depth = 0.6f);
    static float textWidth(C2D_TextBuf buf, const char* str, float scale);
    // Rounds `str` down to `maxWidth` px, appending an ellipsis when cropped.
    static std::string fitText(C2D_TextBuf buf, const std::string& str, float scale, float maxWidth);

private:
    void drawScrollbar(float listTop, float listBottom, size_t rowCount, float scrollY,
                       float rowHeight);
    static void drawRounded(float x, float y, float w, float h, float radius, u32 color, float depth);
    static void drawToggleButton(float x, float y, bool on);
    static void drawIconFallback(C2D_TextBuf buf, float x, float y, float size);
    static void drawImageScaled(C2D_Image img, float x, float y, float scale, float depth = 0.55f);

    C3D_RenderTarget* m_top = nullptr;
    C3D_RenderTarget* m_bottom = nullptr;
    C2D_TextBuf m_textBufTop = nullptr;
    C2D_TextBuf m_textBufBottom = nullptr;
    std::vector<TouchZone> m_zones;
    IconCache m_icons;

    // Compiled-in pixel icon sheet (see data/icons.bin).
    C3D_Tex m_iconTex{};
    Tex3DS_SubTexture m_iconSub[16]{};
    C2D_Image m_iconImgs[16]{};
    bool m_iconTexInit = false;
};

} // namespace forge
