// LayerForge - Luma3DS LayeredFS Mod Manager
// Copyright (c) 2024 MikePinku
// Licensed under the MIT License.
//
// ui.cpp - Citro2D rendering, icon cache, touch zones.

#include "ui.hpp"

#include "logger.hpp"
#include "mod_manager.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace forge {

// ---- Reserved zone ids (rows use ids >= 0x0100) ---------------------------
constexpr u16 kZoneFilterChip = 0x0001;
constexpr u16 kZoneScrollbar = 0x0002;
constexpr u16 kZoneModalOk = 0x0003;
constexpr u16 kZoneModalCancel = 0x0004;
constexpr u16 kZoneSettingsRow = 0x0100; // + row index

using listmeta::kListBottom;
using listmeta::kListLeft;
using listmeta::kListRight;
using listmeta::kListTop;
using listmeta::kRowHeight;

// ---- Compiled-in pixel icon sheet (data/icons.bin via bin2s) --------------
// 128x32 RGBA8, 16 glyphs of 16x16 laid out in 8 columns x 2 rows. RGBA8 is
// one of the PICA linear formats, so C3D_TexUpload copies the raw bytes
// without swizzling (same principle as the RGB565 SMDH path below).
extern "C" const u8 icons_bin[];
extern "C" const u32 icons_bin_size;

constexpr u16 kIconSize = 16;
constexpr u16 kSheetW = 128;
constexpr u16 kSheetH = 32;

static Tex3DS_SubTexture iconSubFor(int index) {
    const int col = index % 8;
    const int row = index / 8;
    const float x0 = (float)(col * kIconSize);
    const float y0 = (float)(row * kIconSize);
    // v axis is bottom-up on the GPU: v = 1 - y/height.
    Tex3DS_SubTexture sub{};
    sub.width = kIconSize;
    sub.height = kIconSize;
    sub.left = x0 / (float)kSheetW;
    sub.top = 1.0f - y0 / (float)kSheetH;
    sub.right = (x0 + kIconSize) / (float)kSheetW;
    sub.bottom = 1.0f - (y0 + kIconSize) / (float)kSheetH;
    return sub;
}

static bool initIconSheet(C3D_Tex* tex, Tex3DS_SubTexture* subs, C2D_Image* imgs) {
    if (!C3D_TexInit(tex, kSheetW, kSheetH, GPU_RGBA8)) {
        Logger::error("icon sheet: C3D_TexInit failed");
        return false;
    }
    C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexUpload(tex, icons_bin);
    C3D_TexFlush(tex);
    for (int i = 0; i < 16; ++i) {
        subs[i] = iconSubFor(i);
        imgs[i] = C2D_Image{tex, &subs[i]};
    }
    return true;
}

C2D_Image Ui::iconImage(IconId id) const {
    if (!m_iconTexInit || id == IconId::None)
        return C2D_Image{nullptr, nullptr};
    return m_iconImgs[(int)id - 1];
}

void Ui::icon(IconId id, float x, float y, float scale, float depth) {
    C2D_Image img = iconImage(id);
    if (img.tex == nullptr)
        return;
    C2D_DrawImageAt(img, x, y, depth, nullptr, scale, scale);
}

// ---------------------------------------------------------------------------
// IconCache
// ---------------------------------------------------------------------------

void IconCache::reset() {
    for (Slot& slot : m_slots) {
        if (slot.used) {
            C3D_TexDelete(&slot.tex);
            slot.used = false;
            slot.key = 0;
            slot.media = 0;
            slot.lastUse = 0;
        }
    }
}

bool texFromSmdh(C3D_Tex* tex, const Smdh& smdh) {
    // 64x64 RGB565; the 48x48 icon occupies the lower 48 texture rows so the
    // subtexture {48, 48, 0.0f, 48/64.0f, 48/64.0f, 0.0f} samples it exactly
    // like Checkpoint's proven loadTextureFromBytes path.
    if (!C3D_TexInit(tex, 64, 64, GPU_RGB565))
        return false;
    C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

    u16* dest = (u16*)tex->data + (64 - 48) * 64;
    const u16* src = reinterpret_cast<const u16*>(smdh.largeIcon);
    for (int j = 0; j < 48; j += 8) {
        memcpy(dest, src, 48 * 8 * sizeof(u16));
        src += 48 * 8;
        dest += 64 * 8;
    }
    C3D_TexFlush(tex);
    return true;
}

C2D_Image IconCache::get(u64 key, FS_MediaType mediaType, const std::function<bool(Smdh&)>& fetch) {
    ++m_frame;

    for (Slot& slot : m_slots) {
        if (slot.used && slot.key == key && slot.media == (u32)mediaType) {
            slot.lastUse = m_frame;
            return C2D_Image{&slot.tex, &slot.subtex};
        }
    }

    Smdh smdh;
    memset(&smdh, 0, sizeof(smdh));
    if (fetch == nullptr || !fetch(smdh))
        return C2D_Image{nullptr, nullptr};

    Slot* target = nullptr;
    for (Slot& slot : m_slots) {
        if (!slot.used) {
            target = &slot;
            break;
        }
    }
    if (target == nullptr) {
        Slot* lru = &m_slots[0];
        for (Slot& slot : m_slots) {
            if (slot.lastUse < lru->lastUse)
                lru = &slot;
        }
        C3D_TexDelete(&lru->tex);
        target = lru;
    }
    if (!texFromSmdh(&target->tex, smdh))
        return C2D_Image{nullptr, nullptr};

    target->used = true;
    target->key = key;
    target->media = (u32)mediaType;
    target->lastUse = m_frame;
    return C2D_Image{&target->tex, &target->subtex};
}

void IconCache::evictOld(u32 maxAge) {
    for (Slot& slot : m_slots) {
        if (slot.used && m_frame >= slot.lastUse + maxAge) {
            C3D_TexDelete(&slot.tex);
            slot.used = false;
            slot.key = 0;
            slot.media = 0;
            slot.lastUse = 0;
        }
    }
}

// ---------------------------------------------------------------------------
// Ui lifecycle
// ---------------------------------------------------------------------------

Result Ui::init() {
    m_top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    m_bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    if (m_top == nullptr || m_bottom == nullptr) {
        Logger::error("C2D_CreateScreenTarget failed");
        return -1;
    }
    m_textBufTop = C2D_TextBufNew(4096);
    m_textBufBottom = C2D_TextBufNew(4096);
    if (m_textBufTop == nullptr || m_textBufBottom == nullptr) {
        Logger::error("C2D_TextBufNew failed");
        return -1;
    }
    // NOTE: global C2D_SetTintMode(C2D_TintMult) is not used here; per-image
    // tints (C2D_PlainImageTint) remain available for individual draws.

    // Compiled-in pixel icons (16 KB linear RGBA8). Failure is non-fatal:
    // callers get null images and keep drawing the text fallbacks.
    m_iconTexInit = initIconSheet(&m_iconTex, m_iconSub, m_iconImgs);
    return 0;
}

void Ui::shutdown() {
    m_icons.reset();
    if (m_iconTexInit) {
        C3D_TexDelete(&m_iconTex);
        m_iconTexInit = false;
    }
    if (m_textBufTop != nullptr) {
        C2D_TextBufDelete(m_textBufTop);
        m_textBufTop = nullptr;
    }
    if (m_textBufBottom != nullptr) {
        C2D_TextBufDelete(m_textBufBottom);
        m_textBufBottom = nullptr;
    }
    m_top = nullptr;
    m_bottom = nullptr;
}

void Ui::beginTop() {
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(m_top, theme::BG);
    C2D_SceneBegin(m_top);
    C2D_TextBufClear(m_textBufTop);
    m_icons.evictOld(600); // keep at most ~10s of untouched icon textures
}

void Ui::beginBottom() {
    C2D_TargetClear(m_bottom, theme::BG);
    C2D_SceneBegin(m_bottom);
    C2D_TextBufClear(m_textBufBottom);
    m_zones.clear();
}

void Ui::endFrame() {
    C3D_FrameEnd(0);
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
}

void Ui::addZone(int x, int y, int w, int h, u16 id) {
    TouchZone zone;
    zone.left = x;
    zone.top = y;
    zone.right = x + w;
    zone.bottom = y + h;
    zone.id = id;
    m_zones.push_back(zone);
}

// ---------------------------------------------------------------------------
// Text primitives
// ---------------------------------------------------------------------------

void Ui::text(C2D_TextBuf buf, const char* str, float x, float y, u32 flags, u32 color,
              float scale, float depth) {
    C2D_Text text;
    if (C2D_TextParse(&text, buf, str) == nullptr)
        return;
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, flags | C2D_WithColor, x, y, depth, scale, scale, color);
}

float Ui::textWidth(C2D_TextBuf buf, const char* str, float scale) {
    C2D_Text text;
    if (C2D_TextParse(&text, buf, str) == nullptr)
        return 0.0f;
    float w = 0.0f;
    C2D_TextGetDimensions(&text, scale, scale, &w, nullptr);
    return w;
}

std::string Ui::fitText(C2D_TextBuf buf, const std::string& str, float scale, float maxWidth) {
    if (textWidth(buf, str.c_str(), scale) <= maxWidth)
        return str;
    // Binary-free crop: walk back by bytes until it fits with an ellipsis.
    std::string out = str;
    // Trim from the end; skip continuation bytes of multi-byte UTF-8.
    while (!out.empty()) {
        size_t cut = out.size();
        while (cut > 0 && ((out[cut - 1] & 0xC0) == 0x80))
            --cut; // pop continuation bytes first
        if (cut == 0)
            break;
        --cut;
        out.resize(cut);
        if (textWidth(buf, (out + "\xE2\x80\xA6").c_str(), scale) <= maxWidth)
            return out + "\xE2\x80\xA6";
    }
    return std::string();
}

// ---------------------------------------------------------------------------
// Shapes
// ---------------------------------------------------------------------------

void Ui::drawRounded(float x, float y, float w, float h, float radius, u32 color, float depth) {
    if (w <= 0 || h <= 0)
        return;
    float r = radius;
    if (r * 2.0f > w)
        r = w / 2.0f;
    if (r * 2.0f > h)
        r = h / 2.0f;
    if (r < 1.0f) {
        C2D_DrawRectSolid(x, y, depth, w, h, color);
        return;
    }
    // Cross of rects + four corner circles produces a quarter-rounded panel.
    C2D_DrawRectSolid(x, y + r, depth, w, h - 2.0f * r, color);
    C2D_DrawRectSolid(x + r, y, depth, w - 2.0f * r, h, color);
    C2D_DrawCircleSolid(x + r, y + r, depth, r, color);
    C2D_DrawCircleSolid(x + w - r, y + r, depth, r, color);
    C2D_DrawCircleSolid(x + r, y + h - r, depth, r, color);
    C2D_DrawCircleSolid(x + w - r, y + h - r, depth, r, color);
}

void Ui::drawImageScaled(C2D_Image img, float x, float y, float scale, float depth) {
    if (img.tex == nullptr)
        return;
    C2D_DrawImageAt(img, x, y, depth, nullptr, scale, scale);
}

void Ui::drawIconFallback(C2D_TextBuf buf, float x, float y, float size) {
    drawRounded(x, y, size, size, 6.0f, theme::SURFACE_HI, 0.5f);
    drawRounded(x + 1.5f, y + 1.5f, size - 3.0f, size - 3.0f, 5.0f, theme::SURFACE, 0.51f);
    text(buf, "LF", x + size / 2.0f, y + size * 0.28f, C2D_AlignCenter, theme::ACCENT,
         size / 48.0f * 0.75f);
}

void Ui::drawToggleButton(float x, float y, bool on) {
    constexpr float w = 48.0f;
    constexpr float h = 20.0f;
    constexpr float r = 10.0f;
    u32 track = on ? theme::MINT : theme::SURFACE_HI;
    u32 border = on ? theme::MINT : theme::LINE;
    drawRounded(x, y, w, h, r, border, 0.55f);
    drawRounded(x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, r - 1.0f, track, 0.56f);
    // Knob slides left (off) / right (on).
    C2D_DrawCircleSolid(on ? x + w - r : x + r, y + h / 2.0f, 0.57f, 7.0f, theme::TEXT);
}

// ---------------------------------------------------------------------------
// Top screen: header + dashboards
// ---------------------------------------------------------------------------

void Ui::drawTopHeader(const std::string& author, const std::string& version, bool patchingOn,
                       bool configMissing) {
    C2D_DrawRectSolid(0, 0, 0.45f, TOP_W, 30.0f, theme::BG_ALT);
    C2D_DrawRectSolid(0, 30.0f, 0.45f, TOP_W, 1.0f, theme::LINE);

    static const char* kApp = "LayerForge";
    float xOff = 8.0f;
    text(m_textBufTop, kApp, xOff, 6.0f, 0, theme::ACCENT, TXT_MD);
    xOff += textWidth(m_textBufTop, kApp, TXT_MD) + 6.0f;
    std::string ver = "v" + version;
    text(m_textBufTop, ver.c_str(), xOff, 9.0f, 0, theme::TEXT_DIM, TXT_XS);

    std::string credit = "by " + author;
    float creditW = textWidth(m_textBufTop, credit.c_str(), TXT_XS);
    text(m_textBufTop, credit.c_str(), (TOP_W - creditW) * 0.5f, 9.0f, 0, theme::TEXT_DIM, TXT_XS);

    // Status pill, flush right.
    const char* label = configMissing ? "NO CONFIG" : (patchingOn ? "PATCHING ON" : "PATCHING OFF");
    u32 pillColor = configMissing ? theme::AMBER : (patchingOn ? theme::MINT : theme::AMBER);
    float pillW = textWidth(m_textBufTop, label, TXT_XS) + 16.0f;
    float pillX = TOP_W - pillW - 8.0f;
    drawRounded(pillX, 7.0f, pillW, 16.0f, 8.0f, pillColor, 0.47f);
    text(m_textBufTop, label, pillX + pillW / 2.0f, 10.0f,
         C2D_AlignCenter, 0xFF12141A, TXT_XS);
}

void Ui::drawGameCard(C2D_Image icon, const std::string& game, const std::string& tidLine,
                      const std::string& metadataLine, const std::string& countLine,
                      const std::string& legend) {
    drawRounded(8.0f, 38.0f, TOP_W - 16.0f, 168.0f, 10.0f, theme::SURFACE, 0.46f);
    drawRounded(8.0f, 38.0f, 3.0f, 168.0f, 1.5f, theme::ACCENT, 0.47f);

    // Game icon: 96x96 (48x48 SMDH rendered at 2x for detail).
    if (icon.tex != nullptr)
        drawImageScaled(icon, 24.0f, 54.0f, 2.0f);
    else
        drawIconFallback(m_textBufTop, 24.0f, 54.0f, 96.0f);

    float tx = 136.0f;
    text(m_textBufTop, fitText(m_textBufTop, game, TXT_LG, TOP_W - tx - 16.0f).c_str(), tx, 56.0f,
         0, theme::TEXT, TXT_LG);
    text(m_textBufTop, tidLine.c_str(), tx, 92.0f, 0, theme::TEXT_DIM, TXT_SM);
    text(m_textBufTop, metadataLine.c_str(), tx, 112.0f, 0, theme::TEXT_DIM, TXT_SM);
    text(m_textBufTop, countLine.c_str(), tx, 140.0f, 0, theme::MINT, TXT_MD);

    // Legend strip at the bottom of the top screen.
    float lw = textWidth(m_textBufTop, legend.c_str(), TXT_XS);
    drawRounded((TOP_W - lw - 20.0f) * 0.5f, TOP_H - 30.0f, lw + 20.0f, 22.0f, 11.0f,
                theme::BG_ALT, 0.46f);
    text(m_textBufTop, legend.c_str(), TOP_W / 2.0f, TOP_H - 26.0f, C2D_AlignCenter, theme::TEXT_DIM,
         TXT_XS);
}

void Ui::drawModCard(const std::string& game, const std::string& modName,
                     const std::string& metaLine, const std::string& fileLine,
                     const std::string& conflictLine, const std::string& legend) {
    drawRounded(8.0f, 38.0f, TOP_W - 16.0f, 168.0f, 10.0f, theme::SURFACE, 0.46f);
    drawRounded(8.0f, 38.0f, 3.0f, 168.0f, 1.5f, theme::ACCENT, 0.47f);

    std::string context = "In " + game;
    text(m_textBufTop, context.c_str(), 20.0f, 44.0f, 0, theme::TEXT_DIM, TXT_XS);

    text(m_textBufTop, fitText(m_textBufTop, modName, TXT_LG, TOP_W - 40.0f).c_str(), 20.0f, 62.0f,
         0, theme::TEXT, TXT_LG);
    text(m_textBufTop, metaLine.c_str(), 20.0f, 100.0f, 0, theme::TEXT_DIM, TXT_SM);
    text(m_textBufTop, fileLine.c_str(), 20.0f, 124.0f, 0, theme::TEXT_DIM, TXT_SM);
    text(m_textBufTop, conflictLine.c_str(), 20.0f, 148.0f, 0, theme::AMBER, TXT_SM);

    float lw = textWidth(m_textBufTop, legend.c_str(), TXT_XS);
    drawRounded((TOP_W - lw - 20.0f) * 0.5f, TOP_H - 30.0f, lw + 20.0f, 22.0f, 11.0f,
                theme::BG_ALT, 0.46f);
    text(m_textBufTop, legend.c_str(), TOP_W / 2.0f, TOP_H - 26.0f, C2D_AlignCenter, theme::TEXT_DIM,
         TXT_XS);
}

// ---------------------------------------------------------------------------
// Bottom screen: lists, settings, overlays
// ---------------------------------------------------------------------------

void Ui::drawScrollbar(float listTop, float listBottom, size_t rowCount, float scrollY,
                       float rowHeight) {
    float trackH = listBottom - listTop;
    C2D_DrawRectSolid(BOT_W - 10.0f, listTop, 0.5f, 4.0f, trackH, theme::SCROLLBAR);
    if (rowCount == 0)
        return;
    float contentH = rowCount * rowHeight;
    float thumbH = std::max(24.0f, trackH * (trackH / contentH));
    float maxScroll = std::max(0.0f, contentH - trackH);
    float t = (maxScroll > 0.0f) ? (scrollY / maxScroll) : 0.0f;
    float thumbY = listTop + t * (trackH - thumbH);
    drawRounded(BOT_W - 10.0f, thumbY, 4.0f, thumbH, 2.0f, theme::ACCENT, 0.52f);
    addZone(BOT_W - 20, (int)listTop, 18, (int)trackH, kZoneScrollbar);
}

void Ui::drawList(const std::string& header, const std::string& rightChip,
                  const std::vector<ListRowData>& rows, size_t selectedIndex, float scrollY,
                  const std::function<C2D_Image(const ListRowData&)>& iconFor, u16 rowIdBase) {
    // Header bar with mode title and optional filter chip.
    C2D_DrawRectSolid(0, 0, 0.45f, BOT_W, 40.0f, theme::BG_ALT);
    C2D_DrawRectSolid(0, 40.0f, 0.45f, BOT_W, 1.0f, theme::LINE);
    text(m_textBufBottom, fitText(m_textBufBottom, header, TXT_MD, BOT_W - 150.0f).c_str(), 10.0f,
         11.0f, 0, theme::TEXT, TXT_MD);

    if (!rightChip.empty()) {
        float chipW = textWidth(m_textBufBottom, rightChip.c_str(), TXT_XS) + 18.0f;
        float chipX = BOT_W - chipW - 8.0f;
        drawRounded(chipX, 10.0f, chipW, 20.0f, 10.0f, theme::ACCENT_DIM, 0.47f);
        text(m_textBufBottom, rightChip.c_str(), chipX + chipW / 2.0f, 14.0f, C2D_AlignCenter,
             theme::ACCENT, TXT_XS);
        addZone((int)chipX, 8, (int)chipW, 24, kZoneFilterChip);
    }

    size_t first = (size_t)std::max(0.0f, (float)((int)(scrollY / kRowHeight)));
    float y = kListTop - (scrollY - first * kRowHeight);
    for (size_t i = first; i < rows.size() && y < kListBottom; ++i, y += kRowHeight) {
        if (y + kRowHeight < kListTop)
            continue;
        const ListRowData& row = rows[i];

        bool sel = row.highlighted || (i == selectedIndex);
        u32 cardColor = sel ? theme::SURFACE_HI : theme::SURFACE;
        drawRounded(kListLeft, y, kListRight - kListLeft, kRowHeight - 6.0f, 6.0f, cardColor, 0.48f);
        if (sel)
            drawRounded(kListLeft, y, 3.0f, kRowHeight - 6.0f, 1.5f, theme::ACCENT, 0.49f);

        // Icon slot
        float iconSize = 40.0f;
        float iconX = kListLeft + 8.0f;
        float iconY = y + 5.0f;
        C2D_Image icon = iconFor ? iconFor(row) : C2D_Image{nullptr, nullptr};
        if (icon.tex != nullptr)
            drawImageScaled(icon, iconX, iconY, iconSize / 48.0f);
        else
            drawIconFallback(m_textBufBottom, iconX, iconY, iconSize);

        float tx = iconX + iconSize + 8.0f;
        float maxTitle = 150.0f;
        if (row.toggle >= 0)
            maxTitle = kListRight - tx - 70.0f;
        else
            maxTitle = kListRight - tx - 16.0f;
        text(m_textBufBottom, fitText(m_textBufBottom, row.title, TXT_MD, maxTitle).c_str(), tx,
             y + 7.0f, 0, theme::TEXT, TXT_MD);
        text(m_textBufBottom, fitText(m_textBufBottom, row.subtitle, TXT_XS, maxTitle).c_str(), tx,
             y + 31.0f, 0, theme::TEXT_DIM, TXT_XS);

        if (row.badgeConflict) {
            C2D_DrawCircleSolid(kListRight - 14.0f, y + 12.0f, 0.5f, 7.0f, theme::AMBER);
            text(m_textBufBottom, "!", kListRight - 14.0f, y + 5.0f, C2D_AlignCenter, 0xFF000000,
                 TXT_XS);
        }
        if (row.toggle >= 0)
            drawToggleButton(kListRight - 56.0f, y + 11.0f, row.toggle == 1);

        int zy = (int)std::max(y, kListTop);
        int zb = (int)std::min(y + kRowHeight, kListBottom);
        addZone((int)kListLeft, zy, (int)(kListRight - kListLeft), zb - zy, (u16)(rowIdBase + i));
    }
    drawScrollbar(kListTop, kListBottom, rows.size(), scrollY, kRowHeight);
}

void Ui::drawSettings(const std::vector<std::string>& items, size_t selected,
                      const std::vector<bool>& enabledItems) {
    C2D_DrawRectSolid(0, 0, 0.45f, BOT_W, 40.0f, theme::BG_ALT);
    C2D_DrawRectSolid(0, 40.0f, 0.45f, BOT_W, 1.0f, theme::LINE);
    text(m_textBufBottom, "Tools & Settings", 10.0f, 11.0f, 0, theme::TEXT, TXT_MD);

    float y = 50.0f;
    for (size_t i = 0; i < items.size(); ++i, y += 46.0f) {
        bool sel = (i == selected);
        u32 card = sel ? theme::SURFACE_HI : theme::SURFACE;
        drawRounded(kListLeft, y, kListRight - kListLeft, 40.0f, 6.0f, card, 0.48f);
        if (sel)
            drawRounded(kListLeft, y, 3.0f, 40.0f, 1.5f, theme::ACCENT, 0.49f);

        bool enabled = i < enabledItems.size() ? enabledItems[i] : true;
        u32 dot = enabled ? theme::MINT : theme::AMBER;
        if (i < enabledItems.size())
            C2D_DrawCircleSolid(20.0f, y + 20.0f, 0.5f, 5.0f, dot);
        std::string label = items[i];
        text(m_textBufBottom, fitText(m_textBufBottom, label, TXT_SM, kListRight - 60.0f).c_str(),
             i < enabledItems.size() ? 32.0f : 16.0f, y + 13.0f, 0, theme::TEXT, TXT_SM);
        addZone((int)kListLeft, (int)y, (int)(kListRight - kListLeft), 40,
                (u16)(kZoneSettingsRow + i));
    }

    std::string hint = "A/tap: activate   B: close";
    text(m_textBufBottom, hint.c_str(), BOT_W / 2.0f, BOT_H - 22.0f, C2D_AlignCenter, theme::TEXT_DIM,
         TXT_XS);
}

void Ui::drawAbout(const std::string& version) {
    text(m_textBufBottom, "LayerForge", BOT_W / 2.0f, 44.0f, C2D_AlignCenter, theme::ACCENT, TXT_LG);
    std::string ver = "v" + version;
    text(m_textBufBottom, ver.c_str(), BOT_W / 2.0f, 76.0f, C2D_AlignCenter, theme::TEXT_DIM, TXT_SM);
    text(m_textBufBottom, "Mod manager for Luma3DS LayeredFS", BOT_W / 2.0f, 104.0f, C2D_AlignCenter,
         theme::TEXT, TXT_SM);
    text(m_textBufBottom, "Created by MikePinku", BOT_W / 2.0f, 132.0f, C2D_AlignCenter,
         theme::TEXT, TXT_SM);
    text(m_textBufBottom, "github.com/pinkythegawd", BOT_W / 2.0f, 150.0f, C2D_AlignCenter,
         theme::TEXT_DIM, TXT_SM);
    text(m_textBufBottom, "MIT License \xC2\xB7 No warranty", BOT_W / 2.0f, 176.0f, C2D_AlignCenter,
         theme::TEXT_DIM, TXT_SM);
    text(m_textBufBottom, "B: back", BOT_W / 2.0f, BOT_H - 26.0f, C2D_AlignCenter, theme::TEXT_DIM,
         TXT_XS);
}

void Ui::drawModal(const std::string& title, const std::string& bodyLine1,
                   const std::string& bodyLine2, const std::string& okLabel,
                   const std::string& cancelLabel, IconId icon) {
    C2D_DrawRectSolid(0, 0, 0.8f, BOT_W, BOT_H, 0xB0000000);
    drawRounded(22.0f, 52.0f, BOT_W - 44.0f, 140.0f, 9.0f, theme::ACCENT_DIM, 0.81f);
    drawRounded(23.0f, 53.0f, BOT_W - 46.0f, 138.0f, 8.0f, theme::SURFACE, 0.82f);

    // With a status icon the title moves down to make room for it.
    const bool hasIcon = icon != IconId::None;
    const float titleY = hasIcon ? 88.0f : 64.0f;
    const float body1Y = hasIcon ? 110.0f : 92.0f;
    const float body2Y = hasIcon ? 128.0f : 112.0f;
    if (hasIcon)
        this->icon(icon, (BOT_W - 24.0f) * 0.5f, 58.0f, 24.0f / kIconSize, 0.85f);

    text(m_textBufBottom, fitText(m_textBufBottom, title, TXT_MD, BOT_W - 60.0f).c_str(),
         BOT_W / 2.0f, titleY, C2D_AlignCenter, theme::ACCENT, TXT_MD, 0.85f);
    text(m_textBufBottom, fitText(m_textBufBottom, bodyLine1, TXT_SM, BOT_W - 64.0f).c_str(),
         BOT_W / 2.0f, body1Y, C2D_AlignCenter, theme::TEXT, TXT_SM, 0.85f);
    if (!bodyLine2.empty())
        text(m_textBufBottom, fitText(m_textBufBottom, bodyLine2, TXT_SM, BOT_W - 64.0f).c_str(),
             BOT_W / 2.0f, body2Y, C2D_AlignCenter, theme::TEXT_DIM, TXT_SM, 0.85f);

    // Buttons: Cancel (B) on the left, OK (A) on the right. When the cancel
    // label is empty only the OK button is shown, centered.
    float bw = cancelLabel.empty() ? 140.0f : 108.0f;
    float by = 148.0f;
    float bh = 28.0f;
    if (cancelLabel.empty()) {
        float bx = (BOT_W - bw) * 0.5f;
        drawRounded(bx, by, bw, bh, 14.0f, theme::ACCENT, 0.83f);
        text(m_textBufBottom, okLabel.c_str(), bx + bw / 2.0f, by + 7.0f, C2D_AlignCenter,
             0xFF12141A, TXT_SM, 0.85f);
        addZone((int)bx, (int)by, (int)bw, (int)bh, kZoneModalOk);
    } else {
        float bx1 = 40.0f;
        float bx2 = BOT_W - 40.0f - bw;

        drawRounded(bx1, by, bw, bh, 14.0f, theme::BG_ALT, 0.83f);
        text(m_textBufBottom, cancelLabel.c_str(), bx1 + bw / 2.0f, by + 7.0f, C2D_AlignCenter,
             theme::TEXT, TXT_SM, 0.85f);
        addZone((int)bx1, (int)by, (int)bw, (int)bh, kZoneModalCancel);

        drawRounded(bx2, by, bw, bh, 14.0f, theme::ACCENT, 0.83f);
        text(m_textBufBottom, okLabel.c_str(), bx2 + bw / 2.0f, by + 7.0f, C2D_AlignCenter,
             0xFF12141A, TXT_SM, 0.85f);
        addZone((int)bx2, (int)by, (int)bw, (int)bh, kZoneModalOk);
    }
}

void Ui::drawProgressOverlay(const std::string& title, const std::string& message, size_t done,
                             size_t total) {
    C2D_DrawRectSolid(0, 0, 0.8f, BOT_W, BOT_H, 0xB0000000);
    drawRounded(24.0f, 84.0f, BOT_W - 48.0f, 76.0f, 9.0f, theme::SURFACE, 0.81f);
    text(m_textBufBottom, fitText(m_textBufBottom, title, TXT_MD, BOT_W - 70.0f).c_str(),
         BOT_W / 2.0f, 94.0f, C2D_AlignCenter, theme::ACCENT, TXT_MD, 0.85f);

    // Busy spinner: refresh glyph rotating top-right of the panel. Driven by
    // osGetTime so it animates even while the operation pump redraws.
    {
        C2D_Image spin = iconImage(IconId::Refresh);
        if (spin.tex != nullptr) {
            const float period = 1200.0f; // ms per revolution
            float angle = (float)(osGetTime() % (u64)period) / period * 6.2831853f;
            C2D_DrawImageAtRotated(spin, BOT_W - 42.0f, 96.0f, 0.86f, angle, nullptr,
                                   20.0f / kIconSize, 20.0f / kIconSize);
        }
    }
    std::string msg = fitText(m_textBufBottom, message, TXT_XS, BOT_W - 70.0f);
    text(m_textBufBottom, msg.c_str(), BOT_W / 2.0f, 116.0f, C2D_AlignCenter, theme::TEXT_DIM, TXT_XS, 0.85f);

    float frac = total > 0 ? (float)done / (float)total : 0.0f;
    frac = std::min(1.0f, std::max(0.0f, frac));
    C2D_DrawRectSolid(36.0f, 136.0f, 0.83f, BOT_W - 72.0f, 10.0f, theme::LINE);
    C2D_DrawRectSolid(36.0f, 136.0f, 0.84f, (BOT_W - 72.0f) * frac, 10.0f, theme::ACCENT);

    char counter[48];
    snprintf(counter, sizeof(counter), "%u / %u", (unsigned)done, (unsigned)total);
    text(m_textBufBottom, counter, BOT_W - 36.0f, 86.0f, C2D_AlignRight, theme::TEXT_DIM, TXT_XS, 0.85f);
}

void Ui::drawToast(const std::string& message, u32 framesLeft, IconId icon) {
    if (framesLeft == 0)
        return;
    float alpha = framesLeft < 30 ? (0.55f + 0.45f * framesLeft / 30.0f) : 1.0f;
    (void)alpha; // keep the pill simple; the timer communicates "fading"
    const bool hasIcon = icon != IconId::None && m_iconTexInit;
    float w = textWidth(m_textBufBottom, message.c_str(), TXT_SM) + 24.0f + (hasIcon ? 22.0f : 0.0f);
    w = std::min(w, BOT_W - 20.0f);
    float x = (BOT_W - w) * 0.5f;
    drawRounded(x, BOT_H - 44.0f, w, 30.0f, 15.0f, theme::BG_ALT, 0.85f);
    drawRounded(x, BOT_H - 44.0f, 2.0f, 30.0f, 1.0f, theme::MINT, 0.86f);
    if (hasIcon)
        this->icon(icon, x + 10.0f, BOT_H - 44.0f + 5.0f, 20.0f / kIconSize, 0.86f);
    float tx = hasIcon ? x + 32.0f : x;
    float tw = hasIcon ? w - 42.0f : w - 16.0f;
    text(m_textBufBottom, fitText(m_textBufBottom, message, TXT_SM, tw).c_str(),
         hasIcon ? tx + tw / 2.0f : BOT_W / 2.0f, BOT_H - 35.0f, C2D_AlignCenter, theme::TEXT,
         TXT_SM, 0.87f);
}

} // namespace forge
