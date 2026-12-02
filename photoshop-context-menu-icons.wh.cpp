
// ==WindhawkMod==
// @id              photoshop-context-menu-icons
// @name            Photoshop Context Menu Icons
// @description     Adds Segoe Fluent icons to Photoshop menus and context menus with optimized GDI rendering, DPI-aware sizing, and extensive command recognition.
// @version         2.0.0
// @author          neetfrog
// @github          https://github.com/neetfrog
// @include         Photoshop.exe
// @compilerOptions -lUser32 -lGdi32
// ==/WindhawkMod==

#include <windows.h>
#include <windhawk_api.h>
#include <windhawk_utils.h>

#include <cwctype>
#include <cstddef>
#include <cstdint>

// ============================================================
// CONFIGURATION
// ============================================================

namespace Config {

constexpr int ICON_SIZE = 13;
constexpr int ICON_GAP = 5;

constexpr bool ENABLE_FLUENT_FONT = true;
constexpr bool ENABLE_DPI_SCALING = true;
constexpr bool ENABLE_MEMORY_DC_FALLBACK = true;

constexpr bool ENABLE_TEXT_OUT = true;
constexpr bool ENABLE_EXT_TEXT_OUT = true;

constexpr int MAX_CACHED_FONTS = 16;

}

// ============================================================
// THREAD-LOCAL STATE
// ============================================================

thread_local int g_menuDepth = 0;
thread_local int g_textHookDepth = 0;
thread_local bool g_drawingIcon = false;

// ============================================================
// ORIGINAL FUNCTIONS
// ============================================================

decltype(&TrackPopupMenu)
    TrackPopupMenu_Original = nullptr;

decltype(&TrackPopupMenuEx)
    TrackPopupMenuEx_Original = nullptr;

decltype(&TextOutW)
    TextOutW_Original = nullptr;

decltype(&ExtTextOutW)
    ExtTextOutW_Original = nullptr;

// ============================================================
// FONT CACHE
// ============================================================

struct IconFontEntry {
    UINT dpi;
    HFONT font;
};

static IconFontEntry g_iconFonts[Config::MAX_CACHED_FONTS] = {};
static int g_iconFontCount = 0;

static SRWLOCK g_fontLock = SRWLOCK_INIT;

HFONT GetIconFont(HDC hdc) {

    UINT dpi = 96;

    if (Config::ENABLE_DPI_SCALING) {
        int dcDpi = GetDeviceCaps(hdc, LOGPIXELSY);

        if (dcDpi > 0)
            dpi = static_cast<UINT>(dcDpi);
    }

    AcquireSRWLockShared(&g_fontLock);

    for (int i = 0; i < g_iconFontCount; i++) {
        if (g_iconFonts[i].dpi == dpi) {
            HFONT font = g_iconFonts[i].font;
            ReleaseSRWLockShared(&g_fontLock);
            return font;
        }
    }

    ReleaseSRWLockShared(&g_fontLock);

    AcquireSRWLockExclusive(&g_fontLock);

    // Check again after acquiring exclusive access.

    for (int i = 0; i < g_iconFontCount; i++) {
        if (g_iconFonts[i].dpi == dpi) {
            HFONT font = g_iconFonts[i].font;
            ReleaseSRWLockExclusive(&g_fontLock);
            return font;
        }
    }

    int fontHeight = Config::ENABLE_DPI_SCALING
        ? MulDiv(Config::ICON_SIZE, dpi, 96)
        : Config::ICON_SIZE;

    if (fontHeight < 8)
        fontHeight = 8;

    HFONT font = nullptr;

    if (Config::ENABLE_FLUENT_FONT) {

        font = CreateFontW(
            -fontHeight,
            0, 0, 0,
            FW_NORMAL,
            FALSE,
            FALSE,
            FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            L"Segoe Fluent Icons"
        );
    }

    // Fallback for older Windows versions.

    if (!font) {
        font = CreateFontW(
            -fontHeight,
            0, 0, 0,
            FW_NORMAL,
            FALSE,
            FALSE,
            FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            L"Segoe MDL2 Assets"
        );
    }

    // Final fallback.

    if (!font) {
        font = CreateFontW(
            -fontHeight,
            0, 0, 0,
            FW_NORMAL,
            FALSE,
            FALSE,
            FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            L"Segoe UI Symbol"
        );
    }

    if (!font) {
        ReleaseSRWLockExclusive(&g_fontLock);
        return nullptr;
    }

    if (g_iconFontCount < Config::MAX_CACHED_FONTS) {

        g_iconFonts[g_iconFontCount].dpi = dpi;
        g_iconFonts[g_iconFontCount].font = font;

        g_iconFontCount++;

        ReleaseSRWLockExclusive(&g_fontLock);

        return font;
    }

    // Cache full: reuse the closest existing DPI font.

    int bestIndex = 0;
    UINT bestDifference = UINT_MAX;

    for (int i = 0; i < g_iconFontCount; i++) {

        UINT difference = g_iconFonts[i].dpi > dpi
            ? g_iconFonts[i].dpi - dpi
            : dpi - g_iconFonts[i].dpi;

        if (difference < bestDifference) {
            bestDifference = difference;
            bestIndex = i;
        }
    }

    DeleteObject(font);

    font = g_iconFonts[bestIndex].font;

    ReleaseSRWLockExclusive(&g_fontLock);

    return font;
}

void DestroyIconFonts() {

    AcquireSRWLockExclusive(&g_fontLock);

    for (int i = 0; i < g_iconFontCount; i++) {

        if (g_iconFonts[i].font)
            DeleteObject(g_iconFonts[i].font);

        g_iconFonts[i].font = nullptr;
        g_iconFonts[i].dpi = 0;
    }

    g_iconFontCount = 0;

    ReleaseSRWLockExclusive(&g_fontLock);
}

// ============================================================
// RAII GUARDS
// ============================================================

struct MenuDepthGuard {

    MenuDepthGuard() {
        ++g_menuDepth;
    }

    ~MenuDepthGuard() {
        if (g_menuDepth > 0)
            --g_menuDepth;
    }
};

struct TextHookGuard {

    bool outer;

    TextHookGuard()
        : outer(g_textHookDepth == 0) {
        ++g_textHookDepth;
    }

    ~TextHookGuard() {
        if (g_textHookDepth > 0)
            --g_textHookDepth;
    }
};

struct DrawingGuard {

    bool previous;

    DrawingGuard()
        : previous(g_drawingIcon) {
        g_drawingIcon = true;
    }

    ~DrawingGuard() {
        g_drawingIcon = previous;
    }
};

// ============================================================
// MENU DETECTION
// ============================================================

bool IsMenuContext(HDC hdc) {

    if (!hdc || g_menuDepth <= 0)
        return false;

    HWND hwnd = WindowFromDC(hdc);

    if (hwnd) {

        wchar_t className[64] = {};

        if (GetClassNameW(
                hwnd,
                className,
                static_cast<int>(_countof(className)))) {

            if (wcscmp(className, L"#32768") == 0)
                return true;
        }

        // Do not mistake ordinary application windows
        // for popup menu windows.

        return false;
    }

    if (Config::ENABLE_MEMORY_DC_FALLBACK) {
        return GetObjectType(hdc) == OBJ_MEMDC;
    }

    return false;
}

// ============================================================
// FAST TEXT MATCHING
// ============================================================

bool IsWordCharacter(wchar_t ch) {

    return iswalnum(ch) != 0 || ch == L'_';
}

bool EqualIgnoreCase(wchar_t a, wchar_t b) {

    return towlower(a) == towlower(b);
}

bool ContainsText(
    const wchar_t* text,
    int length,
    const wchar_t* keyword,
    bool wholeWord = false
) {

    if (!text || !keyword || length <= 0)
        return false;

    int keywordLength = 0;

    while (keyword[keywordLength])
        ++keywordLength;

    if (keywordLength <= 0 || keywordLength > length)
        return false;

    for (int i = 0; i <= length - keywordLength; i++) {

        if (!EqualIgnoreCase(text[i], keyword[0]))
            continue;

        int j = 1;

        while (j < keywordLength &&
               EqualIgnoreCase(text[i + j], keyword[j])) {
            ++j;
        }

        if (j != keywordLength)
            continue;

        if (wholeWord) {

            bool leftBoundary =
                i == 0 || !IsWordCharacter(text[i - 1]);

            bool rightBoundary =
                i + keywordLength >= length ||
                !IsWordCharacter(text[i + keywordLength]);

            if (!leftBoundary || !rightBoundary)
                continue;
        }

        return true;
    }

    return false;
}

// ============================================================
// ICON RULE DATABASE
// ============================================================

struct IconRule {
    const wchar_t* keyword;
    wchar_t icon;
    bool wholeWord;
};

#define RULE(k, i)       {L##k, static_cast<wchar_t>(i), false}
#define WORD_RULE(k, i)  {L##k, static_cast<wchar_t>(i), true}

wchar_t GetCommandIcon(
    const wchar_t* text,
    int length
) {

    if (!text || length <= 0)
        return 0;

    static constexpr IconRule rules[] = {

        // ====================================================
        // FILE - SPECIFIC COMMANDS
        // ====================================================

        RULE("open as smart object", 0xE8A5),
        RULE("close and go to bridge", 0xE8B7),
        RULE("browse in bridge", 0xE8B7),
        RULE("open recent", 0xE81C),
        RULE("save a copy", 0xE74E),
        RULE("save as", 0xE74E),
        RULE("quick export", 0xEDE1),
        RULE("export as", 0xEDE1),
        RULE("search adobe stock", 0xE721),
        RULE("search adobe express", 0xE721),
        RULE("search adobe", 0xE721),
        RULE("place embedded", 0xE8E5),
        RULE("place linked", 0xE8E5),
        RULE("print one copy", 0xE749),
        RULE("file info", 0xE946),
        RULE("close all", 0xE711),
        RULE("close others", 0xE711),
        RULE("new...", 0xE710),
        RULE("open...", 0xE8E5),

        // ====================================================
        // FILE - GENERAL COMMANDS
        // ====================================================

        WORD_RULE("browse", 0xE8B7),
        WORD_RULE("place", 0xE8E5),
        WORD_RULE("package", 0xE7B8),
        WORD_RULE("automate", 0xE9F3),
        WORD_RULE("scripts", 0xE943),
        WORD_RULE("import", 0xE8E5),
        WORD_RULE("export", 0xEDE1),
        WORD_RULE("save", 0xE74E),
        WORD_RULE("open", 0xE8E5),
        WORD_RULE("close", 0xE711),
        WORD_RULE("revert", 0xE72C),
        WORD_RULE("print", 0xE749),
        WORD_RULE("exit", 0xE7E8),
        WORD_RULE("new", 0xE710),

        // ====================================================
        // EDIT - HISTORY
        // ====================================================

        RULE("toggle last state", 0xE7A7),
        RULE("step backward", 0xE7A7),
        RULE("step forward", 0xE7A6),
        WORD_RULE("undo", 0xE7A7),
        WORD_RULE("redo", 0xE7A6),

        // ====================================================
        // EDIT - CLIPBOARD
        // ====================================================

        RULE("copy merged", 0xE8C8),
        RULE("copy css", 0xE8C8),
        RULE("copy svg", 0xE8C8),
        RULE("paste special", 0xE77F),
        RULE("paste in place", 0xE77F),
        RULE("paste into", 0xE77F),
        RULE("paste outside", 0xE77F),
        WORD_RULE("cut", 0xE8C6),
        WORD_RULE("copy", 0xE8C8),
        WORD_RULE("paste", 0xE77F),

        // ====================================================
        // EDIT - OPERATIONS
        // ====================================================

        RULE("generative recompose", 0xE71C),
        RULE("reflection removal", 0xE71C),
        RULE("prompt to edit", 0xE71C),
        RULE("generative fill", 0xE71C),
        RULE("generate image", 0xE71C),
        RULE("content-aware fill", 0xE790),
        RULE("content aware fill", 0xE790),
        RULE("content-aware scale", 0xE7F4),
        RULE("free transform", 0xE7F4),
        RULE("puppet warp", 0xE7F4),
        RULE("perspective warp", 0xE7F4),
        RULE("rotate object", 0xE7AD),
        RULE("rotate 180", 0xE7AD),
        RULE("rotate 90", 0xE7AD),
        RULE("flip horizontal", 0xE8AB),
        RULE("flip vertical", 0xE8AB),
        RULE("fade", 0xE790),
        WORD_RULE("fill", 0xE790),
        WORD_RULE("stroke", 0xE76B),
        WORD_RULE("transform", 0xE7F4),
        WORD_RULE("rotate", 0xE7AD),
        WORD_RULE("flip", 0xE8AB),
        WORD_RULE("warp", 0xE7F4),
        WORD_RULE("distort", 0xE7F4),
        WORD_RULE("skew", 0xE7F4),

        // ====================================================
        // EDIT - SEARCH AND SETTINGS
        // ====================================================

        RULE("find and replace", 0xE721),
        RULE("check spelling", 0xE721),
        WORD_RULE("replace", 0xE721),
        WORD_RULE("search", 0xE721),
        WORD_RULE("find", 0xE721),

        RULE("keyboard shortcuts", 0xE713),
        RULE("color settings", 0xE713),
        RULE("assign profile", 0xE713),
        RULE("convert to profile", 0xE713),
        RULE("remote connections", 0xE71B),
        WORD_RULE("preferences", 0xE713),
        WORD_RULE("settings", 0xE713),
        WORD_RULE("purge", 0xE74D),

        // ====================================================
        // IMAGE - ADJUSTMENTS
        // ====================================================

        RULE("brightness/contrast", 0xE790),
        RULE("hue/saturation", 0xE790),
        RULE("color balance", 0xE790),
        RULE("black & white", 0xE790),
        RULE("photo filter", 0xE790),
        RULE("channel mixer", 0xE790),
        RULE("color lookup", 0xE790),
        RULE("gradient map", 0xE790),
        RULE("selective color", 0xE790),
        RULE("auto contrast", 0xE790),
        RULE("auto tone", 0xE790),
        RULE("auto color", 0xE790),
        RULE("content-aware", 0xE790),
        WORD_RULE("adjustments", 0xE790),
        WORD_RULE("levels", 0xE790),
        WORD_RULE("curves", 0xE790),
        WORD_RULE("exposure", 0xE790),
        WORD_RULE("vibrance", 0xE790),
        WORD_RULE("posterize", 0xE790),
        WORD_RULE("threshold", 0xE790),
        WORD_RULE("invert", 0xE790),
        WORD_RULE("mode", 0xE790),

        // ====================================================
        // IMAGE - SIZE AND TRANSFORMATION
        // ====================================================

        RULE("generative upscale", 0xE71E),
        RULE("image size", 0xE71E),
        RULE("canvas size", 0xE71E),
        RULE("image rotation", 0xE7AD),
        WORD_RULE("resize", 0xE71E),
        WORD_RULE("crop", 0xE7A8),
        WORD_RULE("trim", 0xE7A8),
        RULE("reveal all", 0xE7B3),
        WORD_RULE("duplicate", 0xE8C8),
        RULE("apply image", 0xE9F3),
        WORD_RULE("calculations", 0xE9F3),
        WORD_RULE("variables", 0xE9F3),
        RULE("apply data set", 0xE9F3),
        WORD_RULE("analysis", 0xE9F3),
        WORD_RULE("trap", 0xE9F3),

        // ====================================================
        // LAYER - CREATION
        // ====================================================

        RULE("new adjustment layer", 0xE710),
        RULE("new fill layer", 0xE710),
        RULE("new relight", 0xE710),
        RULE("new layer based slice", 0xE7C3),
        RULE("new group from", 0xE8B8),
        RULE("add adjustment layer", 0xE710),
        RULE("add layer", 0xE710),
        RULE("add group", 0xE8B8),
        WORD_RULE("create", 0xE710),
        RULE("new layer", 0xE710),
        RULE("new group", 0xE8B8),

        // ====================================================
        // LAYER - DUPLICATION / DELETION
        // ====================================================

        RULE("duplicate layer", 0xE8C8),
        RULE("duplicate group", 0xE8C8),
        RULE("delete layer", 0xE74D),
        RULE("delete group", 0xE74D),
        RULE("delete mask", 0xE74D),
        RULE("delete path", 0xE74D),
        WORD_RULE("duplicate", 0xE8C8),
        WORD_RULE("delete", 0xE74D),
        WORD_RULE("remove", 0xE74D),

        // ====================================================
        // LAYER - NAMING / EXPORT
        // ====================================================

        WORD_RULE("rename", 0xE8AC),
        RULE("quick export", 0xEDE1),
        RULE("export as", 0xEDE1),
        WORD_RULE("export", 0xEDE1),

        // ====================================================
        // LAYER - STYLES
        // ====================================================

        RULE("blending options", 0xE794),
        RULE("layer style", 0xE794),
        RULE("drop shadow", 0xE794),
        RULE("inner shadow", 0xE794),
        RULE("outer glow", 0xE794),
        RULE("inner glow", 0xE794),
        RULE("color overlay", 0xE794),
        RULE("gradient overlay", 0xE794),
        RULE("pattern overlay", 0xE794),
        RULE("clear layer style", 0xE794),
        RULE("copy layer style", 0xE794),
        RULE("paste layer style", 0xE794),
        RULE("scale effects", 0xE794),
        RULE("global light", 0xE794),
        WORD_RULE("bevel", 0xE794),
        WORD_RULE("satin", 0xE794),
        WORD_RULE("blending", 0xE794),

        // ====================================================
        // LAYER - MASKS
        // ====================================================

        RULE("create clipping mask", 0xE71C),
        RULE("release clipping mask", 0xE71C),
        RULE("clipping mask", 0xE71C),
        RULE("vector mask", 0xE71C),
        RULE("layer mask", 0xE71C),
        RULE("apply mask", 0xE71C),
        RULE("disable mask", 0xE71C),
        RULE("enable mask", 0xE71C),
        RULE("link mask", 0xE71C),
        RULE("unlink mask", 0xE71C),
        RULE("add mask", 0xE71C),
        WORD_RULE("mask", 0xE71C),

        // ====================================================
        // LAYER - SMART OBJECTS
        // ====================================================

        RULE("convert for smart filters", 0xE8A5),
        RULE("convert to smart object", 0xE8A5),
        RULE("edit contents", 0xE8A5),
        RULE("replace contents", 0xE8A5),
        RULE("export contents", 0xE8A5),
        RULE("linked smart object", 0xE8A5),
        RULE("update modified", 0xE8A5),
        WORD_RULE("relink", 0xE8A5),
        WORD_RULE("embed", 0xE8A5),
        WORD_RULE("smart object", 0xE8A5),
        WORD_RULE("smart filter", 0xE8A5),

        // ====================================================
        // LAYER - GROUPING
        // ====================================================

        RULE("ungroup layers", 0xE8B7),
        WORD_RULE("ungroup", 0xE8B7),
        RULE("group layers", 0xE8B8),
        WORD_RULE("group", 0xE8B8),

        // ====================================================
        // LAYER - VISIBILITY
        // ====================================================

        RULE("hide layers", 0xED1A),
        RULE("show layers", 0xE7B3),
        RULE("show all", 0xE7B3),
        RULE("hide all", 0xED1A),
        WORD_RULE("hide", 0xED1A),
        WORD_RULE("show", 0xE7B3),
        WORD_RULE("reveal", 0xE7B3),

        // ====================================================
        // LAYER - ORDER / ARRANGEMENT
        // ====================================================

        RULE("bring to front", 0xE74A),
        RULE("bring forward", 0xE74A),
        RULE("send to back", 0xE74B),
        RULE("send backward", 0xE74B),
        RULE("combine shapes", 0xE8CB),
        WORD_RULE("arrange", 0xE8CB),
        WORD_RULE("reverse", 0xE8CB),

        // ====================================================
        // LAYER - LOCKING / LINKING
        // ====================================================

        RULE("lock transparency", 0xE72E),
        RULE("lock position", 0xE72E),
        RULE("lock layers", 0xE72E),
        RULE("lock image", 0xE72E),
        WORD_RULE("unlock", 0xE785),
        WORD_RULE("lock", 0xE72E),
        RULE("select linked", 0xE71B),
        WORD_RULE("unlink", 0xE71B),
        WORD_RULE("link", 0xE71B),

        // ====================================================
        // LAYER - MERGING
        // ====================================================

        RULE("merge down", 0xE8E2),
        RULE("merge visible", 0xE8E2),
        RULE("merge layers", 0xE8E2),
        RULE("merge group", 0xE8E2),
        WORD_RULE("flatten", 0xE8E2),
        WORD_RULE("merge", 0xE8E2),
        WORD_RULE("matting", 0xE71C),

        // ====================================================
        // FILTER
        // ====================================================

        WORD_RULE("last filter", 0xE71C),
        RULE("neural filters", 0xE794),
        RULE("filter gallery", 0xE71D),
        RULE("adaptive wide angle", 0xE7F4),
        RULE("camera raw filter", 0xE722),
        WORD_RULE("camera raw", 0xE722),
        RULE("ai denoise", 0xE71C),
        WORD_RULE("denoise", 0xE71C),
        RULE("ai sharpen", 0xE7A1),
        RULE("lens correction", 0xE722),
        WORD_RULE("liquify", 0xE7F4),
        RULE("vanishing point", 0xE7F4),
        RULE("blur gallery", 0xEABE),
        WORD_RULE("sharpen", 0xE7A1),
        WORD_RULE("pixelate", 0xE8A5),
        WORD_RULE("render", 0xE714),
        WORD_RULE("stylize", 0xE794),
        WORD_RULE("artistic", 0xE71C),
        RULE("brush strokes", 0xE71C),
        WORD_RULE("texture", 0xE71C),
        WORD_RULE("blur", 0xEABE),
        WORD_RULE("noise", 0xE790),
        WORD_RULE("filter", 0xE71C),
        WORD_RULE("effects", 0xE71C),

        // ====================================================
        // SELECT
        // ====================================================

        RULE("select and mask", 0xE8B3),
        RULE("select all layers", 0xE8B3),
        RULE("select similar", 0xE8B3),
        RULE("select linked", 0xE8B3),
        RULE("load selection", 0xE8B3),
        RULE("save selection", 0xE8B3),
        RULE("make selection", 0xE8B3),
        RULE("selection from", 0xE8B3),
        RULE("load as selection", 0xE8B3),
        RULE("transform selection", 0xE8B3),
        WORD_RULE("deselect", 0xE8D7),
        WORD_RULE("reselect", 0xE8B3),
        WORD_RULE("inverse", 0xE8AB),
        WORD_RULE("grow", 0xE8B3),
        WORD_RULE("similar", 0xE8B3),
        WORD_RULE("select", 0xE8B3),
        RULE("refine edge", 0xE71C),
        RULE("modify selection", 0xE71C),
        WORD_RULE("feather", 0xE71C),
        WORD_RULE("expand", 0xE71C),
        WORD_RULE("contract", 0xE71C),
        WORD_RULE("border", 0xE71C),

        // ====================================================
        // VIEW / ZOOM
        // ====================================================

        RULE("zoom in", 0xE8A3),
        RULE("zoom out", 0xE71F),
        RULE("zoom to", 0xE71E),
        RULE("fit on screen", 0xE71E),
        RULE("actual pixels", 0xE71E),
        RULE("print size", 0xE71E),
        WORD_RULE("zoom", 0xE71E),
        WORD_RULE("hand", 0xE7C9),
        WORD_RULE("pan", 0xE7C9),

        // ====================================================
        // VIEW / GUIDES / GRIDS
        // ====================================================

        RULE("new guide layout", 0xE8B8),
        RULE("new guide", 0xE8B8),
        RULE("clear guides", 0xE8B8),
        RULE("lock guides", 0xE8B8),
        WORD_RULE("rulers", 0xE8B8),
        WORD_RULE("guides", 0xE8B8),
        WORD_RULE("grid", 0xE8B8),
        WORD_RULE("snap", 0xE8B8),

        // ====================================================
        // VIEW / DISPLAY
        // ====================================================

        WORD_RULE("fullscreen", 0xE740),
        RULE("full screen", 0xE740),
        RULE("screen mode", 0xE740),
        RULE("standard screen", 0xE740),
        WORD_RULE("extras", 0xE7B3),

        // ====================================================
        // TYPE / TEXT
        // ====================================================

        RULE("convert to shape", 0xE8D2),
        RULE("create work path", 0xE76B),
        RULE("faux bold", 0xE8D2),
        RULE("faux italic", 0xE8D2),
        RULE("all caps", 0xE8D2),
        RULE("small caps", 0xE8D2),
        RULE("edit type", 0xE8D2),
        WORD_RULE("superscript", 0xE8D2),
        WORD_RULE("subscript", 0xE8D2),
        WORD_RULE("underline", 0xE8D2),
        WORD_RULE("strikethrough", 0xE8D2),
        WORD_RULE("character", 0xE8D2),
        WORD_RULE("paragraph", 0xE8D2),
        WORD_RULE("font", 0xE8D2),
        WORD_RULE("text", 0xE8D2),
        WORD_RULE("type", 0xE8D2),

        // ====================================================
        // PATHS / SHAPES
        // ====================================================

        RULE("fill path", 0xE76B),
        RULE("stroke path", 0xE76B),
        RULE("clipping path", 0xE76B),
        RULE("delete path", 0xE76B),
        RULE("duplicate path", 0xE76B),
        RULE("convert point", 0xE76B),
        WORD_RULE("anchor", 0xE76B),
        WORD_RULE("subtract", 0xE76B),
        WORD_RULE("intersect", 0xE76B),
        WORD_RULE("exclude", 0xE76B),
        WORD_RULE("vector", 0xE76B),
        WORD_RULE("path", 0xE76B),
        WORD_RULE("shape", 0xE76B),

        // ====================================================
        // COLORS / LABELS
        // ====================================================

        WORD_RULE("label", 0xE790),
        WORD_RULE("color", 0xE790),
        WORD_RULE("red", 0xE790),
        WORD_RULE("orange", 0xE790),
        WORD_RULE("yellow", 0xE790),
        WORD_RULE("green", 0xE790),
        WORD_RULE("blue", 0xE790),
        WORD_RULE("violet", 0xE790),
        WORD_RULE("gray", 0xE790),
        WORD_RULE("none", 0xE790),

        // ====================================================
        // WINDOW / PANELS / COMMON
        // ====================================================

        RULE("panel options", 0xE713),
        WORD_RULE("thumbnail", 0xE713),
        WORD_RULE("options", 0xE713),
        WORD_RULE("edit", 0xE70F),

        RULE("system info", 0xE897),
        WORD_RULE("about", 0xE897),
        WORD_RULE("help", 0xE897),

        RULE("send to", 0xE72D),
        WORD_RULE("share", 0xE72D),

        WORD_RULE("refresh", 0xE72C),
        WORD_RULE("update", 0xE72C),

        WORD_RULE("more", 0xE712),
        RULE("...", 0xE712),
    };

    for (const IconRule& rule : rules) {

        if (ContainsText(
                text,
                length,
                rule.keyword,
                rule.wholeWord)) {

            return rule.icon;
        }
    }

    return 0;
}

#undef RULE
#undef WORD_RULE

// ============================================================
// TEXT POSITION CALCULATION
// ============================================================

int GetTextWidth(
    HDC hdc,
    LPCWSTR text,
    UINT count,
    const INT* dx,
    UINT options
) {

    if (!hdc || !text || count == 0)
        return 0;

    if (dx) {

        long long width = 0;

        for (UINT i = 0; i < count; i++) {

            if (options & ETO_PDY)
                width += dx[i * 2];
            else
                width += dx[i];
        }

        if (width > INT_MAX)
            width = INT_MAX;

        if (width < INT_MIN)
            width = INT_MIN;

        return static_cast<int>(width);
    }

    SIZE size = {};

    if (!GetTextExtentPoint32W(
            hdc,
            text,
            static_cast<int>(count),
            &size)) {

        return 0;
    }

    return size.cx;
}

// ============================================================
// ICON RENDERING
// ============================================================

void DrawCommandIcon(
    HDC hdc,
    int x,
    int y,
    const wchar_t* text,
    int length,
    const INT* dx = nullptr,
    UINT options = 0
) {

    if (!hdc ||
        !text ||
        length < 2 ||
        g_drawingIcon ||
        g_menuDepth <= 0) {

        return;
    }

    if (options & ETO_GLYPH_INDEX)
        return;

    if (!IsMenuContext(hdc))
        return;

    // Avoid matching arbitrary large drawing strings.

    if (length > 512)
        return;

    wchar_t glyph = GetCommandIcon(text, length);

    if (!glyph)
        return;

    HFONT iconFont = GetIconFont(hdc);

    if (!iconFont)
        return;

    int savedDC = SaveDC(hdc);

    if (!savedDC)
        return;

    TEXTMETRICW originalMetrics = {};

    if (!GetTextMetricsW(hdc, &originalMetrics)) {
        RestoreDC(hdc, savedDC);
        return;
    }

    UINT originalAlign = GetTextAlign(hdc);

    if (originalAlign == GDI_ERROR ||
        (originalAlign & TA_UPDATECP)) {

        RestoreDC(hdc, savedDC);
        return;
    }

    // Calculate the actual beginning of the text.

    int textWidth = GetTextWidth(
        hdc,
        text,
        static_cast<UINT>(length),
        dx,
        options
    );

    if (textWidth < 0)
        textWidth = -textWidth;

    int textLeft = x;

    if ((originalAlign & TA_CENTER) == TA_CENTER) {
        textLeft -= textWidth / 2;
    }
    else if ((originalAlign & TA_RIGHT) == TA_RIGHT) {
        textLeft -= textWidth;
    }

    // Determine the original text's vertical position.

    int originalTop = y;

    if ((originalAlign & TA_BASELINE) == TA_BASELINE) {
        originalTop -= originalMetrics.tmAscent;
    }
    else if ((originalAlign & TA_BOTTOM) == TA_BOTTOM) {
        originalTop -= originalMetrics.tmHeight;
    }

    // Select icon font.

    if (!SelectObject(hdc, iconFont)) {
        RestoreDC(hdc, savedDC);
        return;
    }

    TEXTMETRICW iconMetrics = {};

    if (!GetTextMetricsW(hdc, &iconMetrics)) {
        RestoreDC(hdc, savedDC);
        return;
    }

    SIZE iconSize = {};

    if (!GetTextExtentPoint32W(
            hdc,
            &glyph,
            1,
            &iconSize)) {

        RestoreDC(hdc, savedDC);
        return;
    }

    if (iconSize.cx <= 0)
        iconSize.cx = iconMetrics.tmAveCharWidth;

    // DPI-aware spacing.

    UINT dpi = static_cast<UINT>(
        GetDeviceCaps(hdc, LOGPIXELSY)
    );

    if (dpi == 0)
        dpi = 96;

    int gap = Config::ENABLE_DPI_SCALING
        ? MulDiv(Config::ICON_GAP, dpi, 96)
        : Config::ICON_GAP;

    // Position icon to the left of the command label.

    int iconX = textLeft - gap - iconSize.cx;

    int iconY = originalTop +
        (originalMetrics.tmHeight - iconMetrics.tmHeight) / 2;

    // Preserve the menu's existing text color.
    // This automatically respects disabled menu items.

    COLORREF originalColor = GetTextColor(hdc);

    if (originalColor == CLR_INVALID) {
        RestoreDC(hdc, savedDC);
        return;
    }

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, originalColor);

    // Use predictable alignment for the icon itself.

    SetTextAlign(hdc, TA_LEFT | TA_TOP);

    // Do not inherit additional character spacing.

    SetTextCharacterExtra(hdc, 0);

    {
        DrawingGuard guard;

        if (TextOutW_Original) {
            TextOutW_Original(
                hdc,
                iconX,
                iconY,
                &glyph,
                1
            );
        }
    }

    // Restore every modified GDI property.

    RestoreDC(hdc, savedDC);
}

// ============================================================
// TEXTOUT HOOK
// ============================================================

BOOL WINAPI TextOutW_Hook(
    HDC hdc,
    int x,
    int y,
    LPCWSTR text,
    int count
) {

    if (!TextOutW_Original)
        return FALSE;

    TextHookGuard guard;

    if (Config::ENABLE_TEXT_OUT &&
        guard.outer &&
        !g_drawingIcon &&
        text &&
        count > 0) {

        DrawCommandIcon(
            hdc,
            x,
            y,
            text,
            count
        );
    }

    return TextOutW_Original(
        hdc,
        x,
        y,
        text,
        count
    );
}

// ============================================================
// EXTTEXTOUT HOOK
// ============================================================

BOOL WINAPI ExtTextOutW_Hook(
    HDC hdc,
    int x,
    int y,
    UINT options,
    const RECT* rect,
    LPCWSTR text,
    UINT count,
    const INT* dx
) {

    if (!ExtTextOutW_Original)
        return FALSE;

    TextHookGuard guard;

    if (Config::ENABLE_EXT_TEXT_OUT &&
        guard.outer &&
        !g_drawingIcon &&
        text &&
        count > 0 &&
        !(options & ETO_GLYPH_INDEX)) {

        if (count <= 512) {

            DrawCommandIcon(
                hdc,
                x,
                y,
                text,
                static_cast<int>(count),
                dx,
                options
            );
        }
    }

    return ExtTextOutW_Original(
        hdc,
        x,
        y,
        options,
        rect,
        text,
        count,
        dx
    );
}

// ============================================================
// TRACKPOPUPMENU HOOK
// ============================================================

BOOL WINAPI TrackPopupMenu_Hook(
    HMENU menu,
    UINT flags,
    int x,
    int y,
    int reserved,
    HWND hwnd,
    const RECT* rect
) {

    if (!TrackPopupMenu_Original)
        return FALSE;

    MenuDepthGuard guard;

    return TrackPopupMenu_Original(
        menu,
        flags,
        x,
        y,
        reserved,
        hwnd,
        rect
    );
}

// ============================================================
// TRACKPOPUPMENUEX HOOK
// ============================================================

BOOL WINAPI TrackPopupMenuEx_Hook(
    HMENU menu,
    UINT flags,
    int x,
    int y,
    HWND hwnd,
    LPTPMPARAMS params
) {

    if (!TrackPopupMenuEx_Original)
        return FALSE;

    MenuDepthGuard guard;

    return TrackPopupMenuEx_Original(
        menu,
        flags,
        x,
        y,
        hwnd,
        params
    );
}

// ============================================================
// WINDHAWK INITIALIZATION
// ============================================================

BOOL Wh_ModInit() {

    bool success = true;

    Wh_Log(L"Photoshop Context Menu Icons v2.0.0 initializing");

    if (!WindhawkUtils::SetFunctionHook(
            TrackPopupMenu,
            TrackPopupMenu_Hook,
            &TrackPopupMenu_Original)) {

        Wh_Log(L"Failed to hook TrackPopupMenu");
        success = false;
    }

    if (!WindhawkUtils::SetFunctionHook(
            TrackPopupMenuEx,
            TrackPopupMenuEx_Hook,
            &TrackPopupMenuEx_Original)) {

        Wh_Log(L"Failed to hook TrackPopupMenuEx");
        success = false;
    }

    if (!WindhawkUtils::SetFunctionHook(
            TextOutW,
            TextOutW_Hook,
            &TextOutW_Original)) {

        Wh_Log(L"Failed to hook TextOutW");
        success = false;
    }

    if (!WindhawkUtils::SetFunctionHook(
            ExtTextOutW,
            ExtTextOutW_Hook,
            &ExtTextOutW_Original)) {

        Wh_Log(L"Failed to hook ExtTextOutW");
        success = false;
    }

    if (!success) {
        Wh_Log(L"One or more hooks failed to initialize");
        return FALSE;
    }

    Wh_Log(L"Photoshop Context Menu Icons initialized successfully");

    return TRUE;
}

// ============================================================
// WINDHAWK SHUTDOWN
// ============================================================

void Wh_ModUninit() {

    Wh_Log(L"Photoshop Context Menu Icons shutting down");

    DestroyIconFonts();

    Wh_Log(L"Photoshop Context Menu Icons stopped");
}
