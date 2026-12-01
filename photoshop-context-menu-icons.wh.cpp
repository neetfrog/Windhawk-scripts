// ==WindhawkMod==
// @id              photoshop-context-menu-icons
// @name            Photoshop Context Menu Icons
// @description     Adds Fluent icons beside Photoshop context menu commands (safe TextOut method). High variety for File, Edit, Image, Layer, Filter and more.
// @version         1.6.0
// @author          neetfrog
// @github          https://github.com/neetfrog
// @include         Photoshop.exe
// @compilerOptions -lUser32 -lGdi32
// ==/WindhawkMod==

#include <windows.h>
#include <windhawk_api.h>
#include <windhawk_utils.h>
#include <string>
#include <cwctype>

thread_local int  g_menuDepth   = 0;
thread_local bool g_drawingIcon = false;
HFONT             g_iconFont    = nullptr;

decltype(&TrackPopupMenu)   TrackPopupMenu_Original   = nullptr;
decltype(&TrackPopupMenuEx) TrackPopupMenuEx_Original = nullptr;
decltype(&TextOutW)         TextOutW_Original         = nullptr;
decltype(&ExtTextOutW)      ExtTextOutW_Original      = nullptr;

bool IsMenuContext(HDC hdc) {
    HWND hwnd = WindowFromDC(hdc);
    if (hwnd) {
        wchar_t cls[32] = {};
        if (GetClassNameW(hwnd, cls, 32) && wcscmp(cls, L"#32768") == 0)
            return true;
    }
    return GetObjectType(hdc) == OBJ_MEMDC;
}

std::wstring NormalizeText(const wchar_t* text, int length) {
    std::wstring result;
    result.reserve(length);
    for (int i = 0; i < length; i++)
        result += (wchar_t)towlower(text[i]);
    return result;
}

wchar_t GetCommandIcon(const std::wstring& text) {
    auto contains = [&](const wchar_t* w) {
        return text.find(w) != std::wstring::npos;
    };

    // ==================== FILE MENU ====================
    if (contains(L"new..."))                         return 0xE710; // Add / New
    if (contains(L"open as smart object"))           return 0xE8A5; // Smart Object
    if (contains(L"open as") || contains(L"open...")) return 0xE8E5; // Open
    if (contains(L"browse in bridge") || contains(L"browse")) return 0xE8B7; // Folder / Browse
    if (contains(L"open recent"))                    return 0xE81C; // Recent / History-ish
    if (contains(L"close and go to bridge"))          return 0xE8B7;
    if (contains(L"close all") || contains(L"close others") || contains(L"close")) return 0xE711; // Cancel / Close
    if (contains(L"save a copy") || contains(L"save as") || contains(L"save")) return 0xE74E; // Save
    if (contains(L"revert"))                         return 0xE72C; // Refresh / Revert
    if (contains(L"export as") || contains(L"quick export") || contains(L"export")) return 0xEDE1; // Export
    if (contains(L"search adobe stock") || contains(L"search adobe express") || contains(L"search adobe")) return 0xE721; // Search
    if (contains(L"place embedded") || contains(L"place linked") || contains(L"place")) return 0xE8E5; // Open/Place
    if (contains(L"package"))                        return 0xE7B8; // Package
    if (contains(L"automate"))                       return 0xE9F3; // Process
    if (contains(L"scripts"))                        return 0xE943; // Code / Script feel
    if (contains(L"import"))                         return 0xE8E5;
    if (contains(L"file info"))                      return 0xE946; // Info
    if (contains(L"print one copy") || contains(L"print")) return 0xE749; // Print
    if (contains(L"exit"))                           return 0xE7E8; // Power / Exit

    // ==================== EDIT MENU ====================
    if (contains(L"undo") || contains(L"step backward") || contains(L"toggle last state")) return 0xE7A7;
    if (contains(L"redo") || contains(L"step forward")) return 0xE7A6;
    if (contains(L"fade"))                           return 0xE790;
    if (contains(L"cut"))                            return 0xE8C6;
    if (contains(L"copy merged") || contains(L"copy css") || contains(L"copy svg") || contains(L"copy")) return 0xE8C8;
    if (contains(L"paste special") || contains(L"paste in place") || contains(L"paste into") || contains(L"paste outside") || contains(L"paste")) return 0xE77F;
    if (contains(L"clear") || contains(L"delete") || contains(L"remove")) return 0xE74D;

    if (contains(L"check spelling") || contains(L"find and replace") || contains(L"search") || contains(L"find") || contains(L"replace")) return 0xE721;

    if (contains(L"content-aware fill") || contains(L"content aware fill") || contains(L"fill")) return 0xE790;
    if (contains(L"stroke"))                         return 0xE76B;
    if (contains(L"prompt to edit") || contains(L"generative fill") || contains(L"generate image") ||
        contains(L"generative recompose") || contains(L"generative") || contains(L"content-aware") ||
        contains(L"content aware") || contains(L"reflection removal")) return 0xE71C; // Filter / Magic

    if (contains(L"content-aware scale") || contains(L"puppet warp") || contains(L"perspective warp") ||
        contains(L"free transform") || contains(L"transform") || contains(L"warp") ||
        contains(L"distort") || contains(L"skew") || contains(L"perspective")) return 0xE7F4;
    if (contains(L"rotate object") || contains(L"rotate 180") || contains(L"rotate 90") || contains(L"rotate")) return 0xE7AD;
    if (contains(L"flip horizontal") || contains(L"flip vertical") || contains(L"flip")) return 0xE8AB;

    if (contains(L"auto-align") || contains(L"auto-blend") || contains(L"align") || contains(L"distribute")) return 0xE8E3;
    if (contains(L"sky replacement"))                return 0xE71C;

    if (contains(L"define brush") || contains(L"define pattern") || contains(L"define custom") || contains(L"define")) return 0xE70F;
    if (contains(L"purge"))                          return 0xE74D;
    if (contains(L"adobe pdf presets") || contains(L"presets") || contains(L"preset")) return 0xE8B7;
    if (contains(L"remote connections"))             return 0xE71B; // Link
    if (contains(L"color settings") || contains(L"opencolorio") || contains(L"assign profile") ||
        contains(L"convert to profile") || contains(L"keyboard shortcuts") || contains(L"preferences") ||
        contains(L"settings")) return 0xE713;

    // ==================== IMAGE MENU ====================
    if (contains(L"mode"))                           return 0xE790;
    if (contains(L"adjustments") || contains(L"auto tone") || contains(L"auto contrast") ||
        contains(L"auto color") || contains(L"levels") || contains(L"curves") ||
        contains(L"hue/saturation") || contains(L"color balance") || contains(L"black & white") ||
        contains(L"photo filter") || contains(L"channel mixer") || contains(L"color lookup") ||
        contains(L"invert") || contains(L"posterize") || contains(L"threshold") ||
        contains(L"gradient map") || contains(L"selective color") || contains(L"brightness/contrast") ||
        contains(L"exposure") || contains(L"vibrance")) return 0xE790;

    if (contains(L"generative upscale") || contains(L"image size") || contains(L"canvas size") || contains(L"resize")) return 0xE71E;
    if (contains(L"image rotation"))                 return 0xE7AD;
    if (contains(L"crop") || contains(L"trim"))      return 0xE7A8;
    if (contains(L"reveal all"))                     return 0xE7B3;
    if (contains(L"duplicate"))                      return 0xE8C8;
    if (contains(L"apply image") || contains(L"calculations") || contains(L"variables") ||
        contains(L"apply data set") || contains(L"trap") || contains(L"analysis")) return 0xE9F3; // Process

    // ==================== LAYER MENU ====================
    if (contains(L"new fill layer") || contains(L"new adjustment layer") || contains(L"new relight") ||
        contains(L"new layer") || contains(L"new group") || contains(L"new ") || contains(L"create") ||
        contains(L"add layer") || contains(L"add group")) return 0xE710;

    if (contains(L"copy css") || contains(L"copy svg")) return 0xE8C8;
    if (contains(L"duplicate layer") || contains(L"duplicate group") || contains(L"duplicate")) return 0xE8C8;
    if (contains(L"delete"))                         return 0xE74D;
    if (contains(L"quick export") || contains(L"export as") || contains(L"export")) return 0xEDE1;
    if (contains(L"rename"))                         return 0xE8AC;
    if (contains(L"layer style") || contains(L"blending options") || contains(L"blending") ||
        contains(L"drop shadow") || contains(L"inner shadow") || contains(L"outer glow") ||
        contains(L"inner glow") || contains(L"bevel") || contains(L"satin") ||
        contains(L"color overlay") || contains(L"gradient overlay") || contains(L"pattern overlay") ||
        contains(L"clear layer style") || contains(L"copy layer style") || contains(L"paste layer style") ||
        contains(L"scale effects") || contains(L"global light")) return 0xE794;

    if (contains(L"smart filter") || contains(L"convert for smart filters") || contains(L"convert to smart")) return 0xE8A5;
    if (contains(L"harmonize") || contains(L"layer content options")) return 0xE713;

    // Masks
    if (contains(L"layer mask") || contains(L"vector mask") || contains(L"clipping mask") ||
        contains(L"create clipping") || contains(L"release clipping") || contains(L"add mask") ||
        contains(L"delete mask") || contains(L"apply mask") || contains(L"disable mask") ||
        contains(L"enable mask") || contains(L"link mask") || contains(L"unlink mask") ||
        contains(L"mask all") || contains(L"mask") || contains(L"reveal all") || contains(L"hide all")) return 0xE71C;

    if (contains(L"smart objects") || contains(L"smart object") || contains(L"edit contents") ||
        contains(L"replace contents") || contains(L"export contents") || contains(L"embed") ||
        contains(L"linked smart") || contains(L"update modified") || contains(L"relink")) return 0xE8A5;
    if (contains(L"video layers") || contains(L"video")) return 0xE714;
    if (contains(L"rasterize"))                      return 0xE8A5;
    if (contains(L"new layer based slice"))          return 0xE7C3; // Page / Slice-ish

    if (contains(L"group layers") || contains(L"group") || contains(L"new group from")) return 0xE8B8;
    if (contains(L"ungroup") || contains(L"ungroup layers")) return 0xE8B7;
    if (contains(L"hide layers") || contains(L"hide")) return 0xED1A;
    if (contains(L"show") || contains(L"reveal") || contains(L"show all") || contains(L"show layers")) return 0xE7B3;

    if (contains(L"bring to front") || contains(L"bring forward") || contains(L"bring to front of")) return 0xE74A;
    if (contains(L"send to back") || contains(L"send backward") || contains(L"send to back of")) return 0xE74B;
    if (contains(L"arrange") || contains(L"reverse") || contains(L"combine shapes")) return 0xE8CB;

    if (contains(L"align") || contains(L"distribute")) return 0xE8E3;
    if (contains(L"lock layers") || contains(L"lock all") || contains(L"lock position") ||
        contains(L"lock transparency") || contains(L"lock image") || contains(L"lock")) return 0xE72E;
    if (contains(L"unlock"))                         return 0xE785;
    if (contains(L"link layers") || contains(L"link") || contains(L"unlink") || contains(L"select linked")) return 0xE71B;

    if (contains(L"merge down") || contains(L"merge visible") || contains(L"merge layers") ||
        contains(L"merge group") || contains(L"merge") || contains(L"flatten")) return 0xE8E2;
    if (contains(L"matting"))                        return 0xE71C;

    // ==================== FILTER MENU (from previous) ====================
    if (contains(L"last filter"))                    return 0xE71C;
    if (contains(L"convert for smart filters") || contains(L"smart filter")) return 0xE8A5;
    if (contains(L"neural filters") || contains(L"neural")) return 0xE794;
    if (contains(L"filter gallery"))                 return 0xE71D;
    if (contains(L"adaptive wide angle"))            return 0xE7F4;
    if (contains(L"camera raw filter") || contains(L"camera raw")) return 0xE722;
    if (contains(L"ai denoise") || contains(L"denoise")) return 0xE71C;
    if (contains(L"ai sharpen"))                     return 0xE7A1;
    if (contains(L"lens correction"))                return 0xE722;
    if (contains(L"liquify"))                        return 0xE7F4;
    if (contains(L"vanishing point"))                return 0xE7F4;

    if (contains(L"blur gallery") || contains(L"blur")) return 0xEABE; // PortraitBlur
    if (contains(L"sharpen"))                        return 0xE7A1;
    if (contains(L"noise"))                          return 0xE790;
    if (contains(L"pixelate"))                       return 0xE8A5;
    if (contains(L"render"))                         return 0xE714;
    if (contains(L"stylize"))                        return 0xE794;
    if (contains(L"video"))                          return 0xE714;
    if (contains(L"other"))                          return 0xE712;
    if (contains(L"distort"))                        return 0xE7F4;

    if (contains(L"filter") || contains(L"effects") ||
        contains(L"artistic") || contains(L"brush strokes") || contains(L"sketch") ||
        contains(L"texture")) return 0xE71C;

    // ==================== COMMON / FALLBACKS ====================
    if (contains(L"select all") || contains(L"select similar") || contains(L"select linked") ||
        contains(L"reselect") || contains(L"load selection") || contains(L"save selection") ||
        contains(L"make selection") || contains(L"selection from") || contains(L"load as selection") ||
        contains(L"grow") || contains(L"similar") || contains(L"transform selection") || contains(L"select")) return 0xE8B3;
    if (contains(L"deselect") || contains(L"deselect layers")) return 0xE8D7;
    if (contains(L"inverse") || contains(L"invert selection")) return 0xE8AB;
    if (contains(L"refine edge") || contains(L"select and mask") || contains(L"modify") ||
        contains(L"feather") || contains(L"expand") || contains(L"contract") || contains(L"border")) return 0xE71C;

    if (contains(L"zoom in"))                        return 0xE8A3;
    if (contains(L"zoom out"))                       return 0xE71F;
    if (contains(L"zoom to") || contains(L"fit on screen") || contains(L"actual pixels") ||
        contains(L"print size") || contains(L"zoom")) return 0xE71E;
    if (contains(L"hand") || contains(L"pan"))       return 0xE7C9;
    if (contains(L"rulers") || contains(L"guides") || contains(L"grid") || contains(L"snap") ||
        contains(L"snap to") || contains(L"lock guides") || contains(L"clear guides") ||
        contains(L"new guide") || contains(L"new guide layout")) return 0xE8B8;
    if (contains(L"fullscreen") || contains(L"screen mode") || contains(L"standard screen") ||
        contains(L"full screen")) return 0xE740;
    if (contains(L"extras") || contains(L"show extras") || contains(L"hide extras")) return 0xE7B3;

    if (contains(L"edit type") || contains(L"convert to shape") || contains(L"create work path") ||
        contains(L"horizontal") || contains(L"vertical") || contains(L"anti-alias") ||
        contains(L"faux bold") || contains(L"faux italic") || contains(L"all caps") ||
        contains(L"small caps") || contains(L"superscript") || contains(L"subscript") ||
        contains(L"underline") || contains(L"strikethrough") || contains(L"type") ||
        contains(L"text") || contains(L"font") || contains(L"character") || contains(L"paragraph")) return 0xE8D2;

    if (contains(L"make selection") || contains(L"fill path") || contains(L"stroke path") ||
        contains(L"clipping path") || contains(L"delete path") || contains(L"duplicate path") ||
        contains(L"path") || contains(L"shape") || contains(L"vector") || contains(L"anchor") ||
        contains(L"convert point") || contains(L"combine shapes") || contains(L"subtract") ||
        contains(L"intersect") || contains(L"exclude")) return 0xE76B;

    if (contains(L"label") || contains(L"color") || contains(L"no color") ||
        contains(L"red") || contains(L"orange") || contains(L"yellow") ||
        contains(L"green") || contains(L"blue") || contains(L"violet") ||
        contains(L"gray") || contains(L"none")) return 0xE790;

    if (contains(L"edit"))                           return 0xE70F;
    if (contains(L"options") || contains(L"panel options") || contains(L"thumbnail")) return 0xE713;
    if (contains(L"help") || contains(L"about") || contains(L"system info")) return 0xE897;
    if (contains(L"share") || contains(L"send to"))  return 0xE72D;
    if (contains(L"refresh") || contains(L"update")) return 0xE72C;
    if (contains(L"more") || contains(L"..."))       return 0xE712;

    return 0;
}

void DrawCommandIcon(HDC hdc, int x, int y, const wchar_t* text, int length) {
    if (!hdc || !text || length <= 0 || g_drawingIcon || g_menuDepth <= 0)
        return;
    if (!IsMenuContext(hdc))
        return;

    std::wstring normalized = NormalizeText(text, length);
    wchar_t glyph = GetCommandIcon(normalized);
    if (!glyph)
        return;

    if (!g_iconFont) {
        g_iconFont = CreateFontW(
            -13,
            0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            L"Segoe Fluent Icons"
        );
    }
    if (!g_iconFont)
        return;

    int saved = SaveDC(hdc);
    if (!saved) return;

    COLORREF color = GetTextColor(hdc);

    TEXTMETRICW tmOrig = {};
    GetTextMetricsW(hdc, &tmOrig);

    SelectObject(hdc, g_iconFont);

    TEXTMETRICW tmIcon = {};
    GetTextMetricsW(hdc, &tmIcon);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, color);

    int iconX = x - 18;
    int iconY = y + (tmOrig.tmHeight - tmIcon.tmHeight) / 2;

    g_drawingIcon = true;
    TextOutW_Original(hdc, iconX, iconY, &glyph, 1);
    g_drawingIcon = false;

    RestoreDC(hdc, saved);
}

BOOL WINAPI TextOutW_Hook(HDC hdc, int x, int y, LPCWSTR text, int count) {
    if (!g_drawingIcon && text && count > 0)
        DrawCommandIcon(hdc, x, y, text, count);
    return TextOutW_Original(hdc, x, y, text, count);
}

BOOL WINAPI ExtTextOutW_Hook(HDC hdc, int x, int y, UINT options, const RECT* rect,
                             LPCWSTR text, UINT count, const INT* dx) {
    if (!g_drawingIcon && text && count > 0 && !(options & ETO_GLYPH_INDEX))
        DrawCommandIcon(hdc, x, y, text, (int)count);
    return ExtTextOutW_Original(hdc, x, y, options, rect, text, count, dx);
}

BOOL WINAPI TrackPopupMenu_Hook(HMENU menu, UINT flags, int x, int y, int reserved, HWND hwnd, const RECT* rect) {
    g_menuDepth++;
    BOOL r = TrackPopupMenu_Original(menu, flags, x, y, reserved, hwnd, rect);
    g_menuDepth--;
    return r;
}

BOOL WINAPI TrackPopupMenuEx_Hook(HMENU menu, UINT flags, int x, int y, HWND hwnd, LPTPMPARAMS params) {
    g_menuDepth++;
    BOOL r = TrackPopupMenuEx_Original(menu, flags, x, y, hwnd, params);
    g_menuDepth--;
    return r;
}

BOOL Wh_ModInit() {
    bool ok = true;

    if (!WindhawkUtils::SetFunctionHook(TrackPopupMenu,   TrackPopupMenu_Hook,   &TrackPopupMenu_Original))   ok = false;
    if (!WindhawkUtils::SetFunctionHook(TrackPopupMenuEx, TrackPopupMenuEx_Hook, &TrackPopupMenuEx_Original)) ok = false;
    if (!WindhawkUtils::SetFunctionHook(TextOutW,         TextOutW_Hook,         &TextOutW_Original))         ok = false;
    if (!WindhawkUtils::SetFunctionHook(ExtTextOutW,      ExtTextOutW_Hook,      &ExtTextOutW_Original))      ok = false;

    return ok ? TRUE : FALSE;
}

void Wh_ModUninit() {
    if (g_iconFont) {
        DeleteObject(g_iconFont);
        g_iconFont = nullptr;
    }
}
