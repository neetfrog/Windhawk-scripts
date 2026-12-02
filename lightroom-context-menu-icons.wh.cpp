// ==WindhawkMod==

// @id              lightroom-context-menu-icons

// @name            Lightroom Classic Menu & Context Icons

// @description     Adds distinct, high-visibility, relevant icons across File, Edit, Develop, Photo, Settings, Tools, View, Window, Help, and popup context menus in Adobe Lightroom Classic.

// @version         1.6

// @author          Custom

// @github          https://github.com/neetfrog

// @include         Lightroom.exe

// @compilerOptions -luser32 -lgdi32 -lshell32

// ==/WindhawkMod==



// ==WindhawkModReadme==

/*

**# Lightroom Classic Menu & Context Icons**



Decorates top-level menus, dropdowns, submenus, and popup context menus inside `Lightroom.exe` with clear, high-contrast, item-specific icons, including Transform/Rotate, Flags, Color Labels, and Background Options.

*/

// ==/WindhawkModSettings==

/*

- EnableFallbackIcon: true

  $name: Show icon on unmatched items

  $description: Draws a clean icon on any menu item that does not match a specific rule.

- IconSize: 16

  $name: Icon size (pixels)

  $description: Square icon bitmap size in pixels (16 or 18 recommended).

- CustomIconsFolder: ""

  $name: Optional custom icons folder

  $description: Optional directory containing .ico files named after normalized menu items (e.g. undo_module_change.ico, export.ico).

*/

// ==/WindhawkModSettings==



#include <windows.h>

#include <shellapi.h>

#include <string>

#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <algorithm>

#include <cwctype>

#include <cmath>



namespace {



struct ModSettings {

    bool enableFallbackIcon = true;

    int iconSize = 16;

    std::wstring customIconsFolder;

} g_settings;



using TrackPopupMenu_t = BOOL(WINAPI*)(

    HMENU hMenu,

    UINT uFlags,

    int x,

    int y,

    int nReserved,

    HWND hWnd,

    const RECT* prcRect

);



using TrackPopupMenuEx_t = BOOL(WINAPI*)(

    HMENU hmenu,

    UINT fuFlags,

    int x,

    int y,

    HWND hwnd,

    LPTPMPARAMS lptpm

);



using SetMenu_t = BOOL(WINAPI*)(HWND hWnd, HMENU hMenu);

using DrawMenuBar_t = BOOL(WINAPI*)(HWND hWnd);

using CallWndProc_t = LRESULT(CALLBACK*)(int nCode, WPARAM wParam, LPARAM lParam);



TrackPopupMenu_t g_pfnTrackPopupMenu = nullptr;

TrackPopupMenuEx_t g_pfnTrackPopupMenuEx = nullptr;

SetMenu_t g_pfnSetMenu = nullptr;

DrawMenuBar_t g_pfnDrawMenuBar = nullptr;

CallWndProc_t g_pfnCallWndProc = nullptr;



// Cached bitmaps are retained for the Lightroom process lifetime because HMENU
// items may continue to reference them after this mod is unloaded.
std::unordered_map<std::wstring, HBITMAP> g_iconCache;
std::unordered_set<HBITMAP> g_ownedBitmaps;
CRITICAL_SECTION g_bitmapCs;
HHOOK g_msgHook = nullptr;
bool g_bitmapCsInitialized = false;



std::wstring ToLower(const std::wstring& s) {

    std::wstring out = s;

    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t ch) {

        return static_cast<wchar_t>(std::towlower(ch));

    });

    return out;

}



std::wstring NormalizeMenuLabel(const wchar_t* rawText) {

    if (!rawText) {

        return L"";

    }

    std::wstring text(rawText);

    size_t tabPos = text.find(L'\t');

    if (tabPos != std::wstring::npos) {

        text.erase(tabPos);

    }



    std::wstring cleaned;

    cleaned.reserve(text.size());

    for (size_t i = 0; i < text.size(); ++i) {

        if (text[i] == L'&') {

            if (i + 1 < text.size() && text[i + 1] == L'&') {

                cleaned.push_back(L'&');

                ++i;

            }

        } else {

            cleaned.push_back(text[i]);

        }

    }



    auto trimSpaces = [](std::wstring& str) {

        while (!str.empty() && (str.front() == L' ' || str.front() == L'\t')) {

            str.erase(str.begin());

        }

        while (!str.empty() && (str.back() == L' ' || str.back() == L'\t')) {

            str.pop_back();

        }

    };



    trimSpaces(cleaned);

    if (cleaned.size() >= 3 && cleaned.substr(cleaned.size() - 3) == L"...") {

        cleaned.erase(cleaned.size() - 3);

        trimSpaces(cleaned);

    }

    return ToLower(cleaned);

}



HBITMAP CreateArgbBitmap(int width, int height, void** ppvBits) {

    BITMAPINFO bmi = {};

    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);

    bmi.bmiHeader.biWidth = width;

    bmi.bmiHeader.biHeight = -height;

    bmi.bmiHeader.biPlanes = 1;

    bmi.bmiHeader.biBitCount = 32;

    bmi.bmiHeader.biCompression = BI_RGB;



    HDC hdcScreen = GetDC(nullptr);

    void* bits = nullptr;

    HBITMAP hBmp = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);

    ReleaseDC(nullptr, hdcScreen);



    if (hBmp && bits) {

        ZeroMemory(bits, static_cast<size_t>(width) * height * 4);

        if (ppvBits) {

            *ppvBits = bits;

        }

    }

    return hBmp;

}



void BlendPixel(uint32_t* px, int w, int h, int x, int y,

                uint8_t r, uint8_t g, uint8_t b, uint8_t a) {

    if (x < 0 || y < 0 || x >= w || y >= h || a == 0) {

        return;

    }

    size_t idx = static_cast<size_t>(y) * w + x;

    uint32_t dst = px[idx];

    uint8_t dstA = static_cast<uint8_t>((dst >> 24) & 0xFF);

    uint8_t dstR = static_cast<uint8_t>((dst >> 16) & 0xFF);

    uint8_t dstG = static_cast<uint8_t>((dst >> 8) & 0xFF);

    uint8_t dstB = static_cast<uint8_t>(dst & 0xFF);



    float srcAlpha = a / 255.0f;

    float invAlpha = 1.0f - srcAlpha;



    float outR = r * srcAlpha + dstR * invAlpha;

    float outG = g * srcAlpha + dstG * invAlpha;

    float outB = b * srcAlpha + dstB * invAlpha;

    float outA = srcAlpha + (dstA / 255.0f) * invAlpha;



    px[idx] = (static_cast<uint32_t>(std::clamp(outA * 255.0f, 0.0f, 255.0f)) << 24) |

              (static_cast<uint32_t>(std::clamp(outR, 0.0f, 255.0f)) << 16) |

              (static_cast<uint32_t>(std::clamp(outG, 0.0f, 255.0f)) << 8) |

              static_cast<uint32_t>(std::clamp(outB, 0.0f, 255.0f));

}



void FillRectPx(uint32_t* px, int w, int h, int x0, int y0, int x1, int y1,

                uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {

    for (int y = y0; y <= y1; ++y) {

        for (int x = x0; x <= x1; ++x) {

            BlendPixel(px, w, h, x, y, r, g, b, a);

        }

    }

}



void DrawStrokeLine(uint32_t* px, int w, int h, float x0, float y0, float x1, float y1,

                    float thickness, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {

    float dx = x1 - x0;

    float dy = y1 - y0;

    float lenSq = dx * dx + dy * dy;

    if (lenSq < 0.0001f) {

        return;

    }

    float rad = thickness * 0.5f;

    int minX = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - rad - 1)));

    int maxX = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + rad + 1)));

    int minY = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - rad - 1)));

    int maxY = std::min(h - 1, static_cast<int>(std::ceil(std::max(y0, y1) + rad + 1)));



    for (int y = minY; y <= maxY; ++y) {

        for (int x = minX; x <= maxX; ++x) {

            float t = ((x + 0.5f - x0) * dx + (y + 0.5f - y0) * dy) / lenSq;

            t = std::clamp(t, 0.0f, 1.0f);

            float projX = x0 + t * dx;

            float projY = y0 + t * dy;

            float dist = std::hypot((x + 0.5f) - projX, (y + 0.5f) - projY);

            if (dist <= rad + 0.6f) {

                float cov = std::clamp(rad + 0.6f - dist, 0.0f, 1.0f);

                BlendPixel(px, w, h, x, y, r, g, b, static_cast<uint8_t>(a * cov));

            }

        }

    }

}



void DrawRectOutline(uint32_t* px, int w, int h, int x0, int y0, int x1, int y1,

                     float thickness, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {

    float fx0 = static_cast<float>(x0);

    float fy0 = static_cast<float>(y0);

    float fx1 = static_cast<float>(x1);

    float fy1 = static_cast<float>(y1);

    DrawStrokeLine(px, w, h, fx0, fy0, fx1, fy0, thickness, r, g, b, a);

    DrawStrokeLine(px, w, h, fx1, fy0, fx1, fy1, thickness, r, g, b, a);

    DrawStrokeLine(px, w, h, fx1, fy1, fx0, fy1, thickness, r, g, b, a);

    DrawStrokeLine(px, w, h, fx0, fy1, fx0, fy0, thickness, r, g, b, a);

}



void DrawArc(uint32_t* px, int w, int h, float cx, float cy, float radius,

             float startAngleDeg, float sweepAngleDeg, float thickness,

             uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {

    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

    int steps = std::max(16, static_cast<int>(std::ceil(std::abs(sweepAngleDeg) / 6.0f)));

    float prevX = 0.0f, prevY = 0.0f;

    for (int i = 0; i <= steps; ++i) {

        float frac = static_cast<float>(i) / static_cast<float>(steps);

        float ang = (startAngleDeg + sweepAngleDeg * frac) * kDegToRad;

        float x = cx + std::cos(ang) * radius;

        float y = cy + std::sin(ang) * radius;

        if (i > 0) {

            DrawStrokeLine(px, w, h, prevX, prevY, x, y, thickness, r, g, b, a);

        }

        prevX = x;

        prevY = y;

    }

}



void DrawCircleOutline(uint32_t* px, int w, int h, float cx, float cy, float radius,

                       float thickness, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {

    float halfT = thickness * 0.5f;

    int minX = std::max(0, static_cast<int>(std::floor(cx - radius - halfT - 1)));

    int maxX = std::min(w - 1, static_cast<int>(std::ceil(cx + radius + halfT + 1)));

    int minY = std::max(0, static_cast<int>(std::floor(cy - radius - halfT - 1)));

    int maxY = std::min(h - 1, static_cast<int>(std::ceil(cy + radius + halfT + 1)));



    for (int y = minY; y <= maxY; ++y) {

        for (int x = minX; x <= maxX; ++x) {

            float dist = std::abs(std::hypot((x + 0.5f) - cx, (y + 0.5f) - cy) - radius);

            if (dist <= halfT + 0.6f) {

                float cov = std::clamp(halfT + 0.6f - dist, 0.0f, 1.0f);

                BlendPixel(px, w, h, x, y, r, g, b, static_cast<uint8_t>(a * cov));

            }

        }

    }

}



void FillCircle(uint32_t* px, int w, int h, float cx, float cy, float radius,

                uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {

    int minX = std::max(0, static_cast<int>(std::floor(cx - radius - 1)));

    int maxX = std::min(w - 1, static_cast<int>(std::ceil(cx + radius + 1)));

    int minY = std::max(0, static_cast<int>(std::floor(cy - radius - 1)));

    int maxY = std::min(h - 1, static_cast<int>(std::ceil(cy + radius + 1)));



    for (int y = minY; y <= maxY; ++y) {

        for (int x = minX; x <= maxX; ++x) {

            float dist = std::hypot((x + 0.5f) - cx, (y + 0.5f) - cy);

            if (dist <= radius + 0.6f) {

                float cov = std::clamp(radius + 0.6f - dist, 0.0f, 1.0f);

                BlendPixel(px, w, h, x, y, r, g, b, static_cast<uint8_t>(a * cov));

            }

        }

    }

}



enum class IconKind {

    // Top bar & general

    File, Edit, Develop, Photo, Settings, Tools, View, Window, Help,

    // File menu

    Catalog, Import, Tether, Export, Plugin, Collection, Filter, Print, Exit,

    // Edit menu

    Undo, Redo, Cut, Copy, Paste, SelectAll, SelectNone, InvertSelection,

    SelectFlagged, DeselectFlagged, Preferences, Watermark, IdentityPlate,

    // Develop & Settings menu

    Snapshot, Preset, PrevNext, Proof, Sync, WhiteBalance, AutoTone,

    BlackWhite, HdrMode, Crop,

    // Transform & Rotate submenu

    Rotate, RotateLeft, RotateRight, Flip, FlipHorizontal, FlipVertical,

    ResetOrientation, RestoreOrientation, Orientation,

    // Photo & Metadata

    Reference, Lock, Folder, Merge, Enhance, Dng, Firefly,

    // Flags submenu

    Flag, FlagPick, FlagUnflagged, FlagReject,

    Star,

    // Color Labels submenu

    ColorLabel, ColorRed, ColorYellow, ColorGreen, ColorBlue, ColorPurple, ColorNone,

    // Background Options submenu

    BackgroundOptions, BgWhite, BgLightGray, BgMediumGray, BgDarkGray, BgDarkerGray, BgBlack,

    Reset, Keyword, Stack, VirtualCopy, History, Metadata,

    Transform, Email, Remove,

    // Tools menu

    RedEye, Masking, Upright, Eyedropper, TargetAdjust, Overlay,

    // View & Window menu

    Toolbar, ZoomIn, ZoomOut, Loupe, Grid, Compare, Survey, People,

    Duplicates, Slideshow, ScreenMode, LightsOut, Display, Module,

    // Help & Account

    Info, Feedback, Account, SignIn, Updates,

    // Fallback

    Generic

};



HBITMAP BuildProceduralIcon(IconKind kind, int size) {

    void* rawBits = nullptr;

    HBITMAP hBmp = CreateArgbBitmap(size, size, &rawBits);

    if (!hBmp || !rawBits) {

        return nullptr;

    }



    auto* px = static_cast<uint32_t*>(rawBits);

    float s = static_cast<float>(size);

    float c = s * 0.5f;

    float pad = std::max(2.0f, s * 0.125f);

    float stroke = std::max(1.4f, s * 0.10f);

    int p = static_cast<int>(pad);

    int end = size - p;



    switch (kind) {

        case IconKind::File:

        case IconKind::Catalog: {

            FillRectPx(px, size, size, p + 1, p, end - 2, end, 140, 195, 245);

            DrawStrokeLine(px, size, size, p + 3, p + 4, end - 5, p + 4, stroke * 0.7f, 40, 50, 60);

            DrawStrokeLine(px, size, size, p + 3, p + 7, end - 5, p + 7, stroke * 0.7f, 40, 50, 60);

            break;

        }

        case IconKind::Import: {

            DrawStrokeLine(px, size, size, c, pad + 1, c, s - pad - 3, stroke, 105, 195, 255);

            DrawStrokeLine(px, size, size, c - s * 0.18f, c + 1, c, s - pad - 3, stroke, 105, 195, 255);

            DrawStrokeLine(px, size, size, c + s * 0.18f, c + 1, c, s - pad - 3, stroke, 105, 195, 255);

            DrawStrokeLine(px, size, size, pad, s - pad, s - pad, s - pad, stroke, 105, 195, 255);

            break;

        }

        case IconKind::Tether: {

            FillCircle(px, size, size, c - s * 0.14f, c, s * 0.14f, 245, 180, 75);

            DrawCircleOutline(px, size, size, c + s * 0.12f, c, s * 0.14f, stroke * 0.85f, 130, 215, 250);

            break;

        }

        case IconKind::Export: {

            DrawStrokeLine(px, size, size, c, s - pad - 3, c, pad + 1, stroke, 105, 220, 135);

            DrawStrokeLine(px, size, size, c - s * 0.18f, pad + s * 0.22f, c, pad + 1, stroke, 105, 220, 135);

            DrawStrokeLine(px, size, size, c + s * 0.18f, pad + s * 0.22f, c, pad + 1, stroke, 105, 220, 135);

            DrawStrokeLine(px, size, size, pad, s - pad, s - pad, s - pad, stroke, 105, 220, 135);

            break;

        }

        case IconKind::Plugin: {

            FillRectPx(px, size, size, p + 1, p + 2, end - 1, end, 155, 145, 245);

            FillCircle(px, size, size, c, p + 1, s * 0.11f, 155, 145, 245);

            break;

        }

        case IconKind::Collection: {

            FillRectPx(px, size, size, p + 2, p, end, end - 3, 95, 175, 245);

            FillRectPx(px, size, size, p, p + 3, end - 2, end, 145, 205, 255);

            break;

        }

        case IconKind::Filter: {

            DrawStrokeLine(px, size, size, pad, pad + 2, s - pad, pad + 2, stroke, 125, 215, 195);

            DrawStrokeLine(px, size, size, pad, pad + 2, c + 1, c + 1, stroke, 125, 215, 195);

            DrawStrokeLine(px, size, size, s - pad, pad + 2, c + 1, c + 1, stroke, 125, 215, 195);

            DrawStrokeLine(px, size, size, c + 1, c + 1, c + 1, s - pad, stroke, 125, 215, 195);

            break;

        }

        case IconKind::Print: {

            FillRectPx(px, size, size, p + 2, p, end - 2, p + 4, 210, 220, 230);

            FillRectPx(px, size, size, p, p + 4, end, end - 2, 130, 185, 240);

            break;

        }

        case IconKind::Exit: {

            DrawStrokeLine(px, size, size, pad + 2, pad, pad + 2, s - pad, stroke, 245, 95, 85);

            DrawStrokeLine(px, size, size, pad + 2, pad, c, pad, stroke, 245, 95, 85);

            DrawStrokeLine(px, size, size, pad + 2, s - pad, c, s - pad, stroke, 245, 95, 85);

            DrawStrokeLine(px, size, size, c - 1, c, s - pad, c, stroke, 245, 95, 85);

            break;

        }

        case IconKind::Undo: {

            DrawStrokeLine(px, size, size, pad + 1, c, s - pad, c, stroke, 135, 205, 255);

            DrawStrokeLine(px, size, size, pad + 1, c, pad + s * 0.25f, c - s * 0.20f, stroke, 135, 205, 255);

            DrawStrokeLine(px, size, size, pad + 1, c, pad + s * 0.25f, c + s * 0.20f, stroke, 135, 205, 255);

            break;

        }

        case IconKind::Redo: {

            DrawStrokeLine(px, size, size, pad, c, s - pad - 1, c, stroke, 135, 235, 175);

            DrawStrokeLine(px, size, size, s - pad - 1, c, s - pad - s * 0.25f, c - s * 0.20f, stroke, 135, 235, 175);

            DrawStrokeLine(px, size, size, s - pad - 1, c, s - pad - s * 0.25f, c + s * 0.20f, stroke, 135, 235, 175);

            break;

        }

        case IconKind::Cut: {

            DrawStrokeLine(px, size, size, pad + 1, pad + 1, s - pad - 1, s - pad - 1, stroke * 0.9f, 245, 125, 105);

            DrawStrokeLine(px, size, size, s - pad - 1, pad + 1, pad + 1, s - pad - 1, stroke * 0.9f, 245, 125, 105);

            break;

        }

        case IconKind::Copy: {

            FillRectPx(px, size, size, p + 3, p, end, end - 3, 145, 195, 245);

            FillRectPx(px, size, size, p, p + 3, end - 3, end, 210, 225, 240);

            break;

        }

        case IconKind::Paste: {

            FillRectPx(px, size, size, p + 2, p + 2, end - 2, end, 225, 185, 95);

            FillRectPx(px, size, size, p + 4, p, end - 4, p + 3, 165, 175, 185);

            break;

        }

        case IconKind::SelectAll: {

            DrawCircleOutline(px, size, size, c, c, s * 0.28f, stroke * 0.85f, 115, 205, 255);

            FillCircle(px, size, size, c, c, s * 0.12f, 115, 205, 255);

            break;

        }

        case IconKind::SelectNone: {

            DrawCircleOutline(px, size, size, c, c, s * 0.28f, stroke * 0.85f, 185, 190, 200);

            break;

        }

        case IconKind::InvertSelection: {

            FillCircle(px, size, size, c - s * 0.10f, c, s * 0.22f, 120, 195, 250);

            DrawCircleOutline(px, size, size, c + s * 0.10f, c, s * 0.22f, stroke * 0.85f, 250, 185, 85);

            break;

        }

        case IconKind::SelectFlagged: {

            DrawStrokeLine(px, size, size, pad + 2, pad, pad + 2, s - pad, stroke, 235, 235, 235);

            FillRectPx(px, size, size, p + 3, p + 1, end, static_cast<int>(c + 1), 110, 220, 130);

            break;

        }

        case IconKind::DeselectFlagged: {

            DrawStrokeLine(px, size, size, pad + 2, pad, pad + 2, s - pad, stroke, 175, 180, 190);

            FillRectPx(px, size, size, p + 3, p + 1, end, static_cast<int>(c + 1), 150, 155, 165);

            break;

        }

        case IconKind::Preferences:

        case IconKind::Settings: {

            float y1 = s * 0.30f;

            float y2 = s * 0.70f;

            DrawStrokeLine(px, size, size, pad, y1, s - pad, y1, stroke, 160, 195, 235);

            DrawStrokeLine(px, size, size, pad, y2, s - pad, y2, stroke, 160, 195, 235);

            FillCircle(px, size, size, s * 0.65f, y1, s * 0.12f, 220, 235, 255);

            FillCircle(px, size, size, s * 0.35f, y2, s * 0.12f, 220, 235, 255);

            break;

        }

        case IconKind::Watermark:

        case IconKind::IdentityPlate: {

            FillCircle(px, size, size, c, c, s * 0.24f, 155, 210, 245, 210);

            break;

        }

        case IconKind::Develop: {

            DrawStrokeLine(px, size, size, pad, s - pad, s - pad, pad, stroke, 255, 185, 75);

            FillCircle(px, size, size, c, c, s * 0.13f, 115, 205, 255);

            break;

        }

        case IconKind::Photo: {

            FillRectPx(px, size, size, p, p, end, end, 95, 185, 245);

            FillCircle(px, size, size, end - 3, p + 3, s * 0.11f, 255, 215, 85);

            break;

        }

        case IconKind::Tools: {

            DrawStrokeLine(px, size, size, pad + 1, pad + 1, s - pad - 1, s - pad - 1, stroke * 1.15f, 215, 175, 95);

            FillCircle(px, size, size, s - pad - 1, pad + 1, s * 0.14f, 215, 175, 95);

            break;

        }

        case IconKind::View:

        case IconKind::Loupe: {

            DrawCircleOutline(px, size, size, c, c, s * 0.27f, stroke * 0.85f, 135, 215, 255);

            FillCircle(px, size, size, c, c, s * 0.11f, 135, 215, 255);

            break;

        }

        case IconKind::Window: {

            FillRectPx(px, size, size, p, p, end, end, 175, 190, 210);

            FillRectPx(px, size, size, p, p, end, p + 3, 95, 165, 240);

            break;

        }

        case IconKind::Help:

        case IconKind::Info: {

            DrawCircleOutline(px, size, size, c, c, s * 0.30f, stroke * 0.85f, 125, 220, 175);

            FillCircle(px, size, size, c, c, s * 0.10f, 125, 220, 175);

            break;

        }

        case IconKind::Snapshot: {

            FillRectPx(px, size, size, p, p + 2, end, end - 1, 135, 205, 245);

            FillCircle(px, size, size, c, c, s * 0.15f, 255, 195, 80);

            break;

        }

        case IconKind::Preset: {

            FillCircle(px, size, size, c, c, s * 0.24f, 245, 175, 85);

            DrawStrokeLine(px, size, size, c, pad, c, s - pad, stroke * 0.75f, 255, 225, 135);

            break;

        }

        case IconKind::PrevNext: {

            DrawStrokeLine(px, size, size, pad + 1, c, s - pad - 1, c, stroke, 165, 215, 250);

            FillCircle(px, size, size, c, c, s * 0.12f, 245, 195, 85);

            break;

        }

        case IconKind::Proof: {

            FillRectPx(px, size, size, p, p, static_cast<int>(c), end, 135, 195, 245);

            FillRectPx(px, size, size, static_cast<int>(c) + 1, p, end, end, 245, 195, 95);

            break;

        }

        case IconKind::Sync: {

            DrawCircleOutline(px, size, size, c, c, s * 0.27f, stroke * 0.85f, 115, 220, 165);

            break;

        }

        case IconKind::WhiteBalance: {

            FillCircle(px, size, size, c - s * 0.12f, c, s * 0.18f, 125, 195, 255);

            FillCircle(px, size, size, c + s * 0.12f, c, s * 0.18f, 255, 195, 85);

            break;

        }

        case IconKind::AutoTone: {

            DrawStrokeLine(px, size, size, c, pad, c, s - pad, stroke, 255, 220, 95);

            DrawStrokeLine(px, size, size, pad, c, s - pad, c, stroke, 255, 220, 95);

            break;

        }

        case IconKind::BlackWhite: {

            FillRectPx(px, size, size, p, p, static_cast<int>(c), end, 235, 235, 235);

            FillRectPx(px, size, size, static_cast<int>(c) + 1, p, end, end, 95, 100, 110);

            break;

        }

        case IconKind::HdrMode: {

            FillRectPx(px, size, size, p, p + 2, end, end - 2, 255, 215, 85);

            FillCircle(px, size, size, c, c, s * 0.14f, 115, 210, 255);

            break;

        }

        case IconKind::Crop:

        case IconKind::Transform: {

            DrawStrokeLine(px, size, size, pad + 2, pad, pad + 2, s - pad - 2, stroke, 125, 215, 165);

            DrawStrokeLine(px, size, size, pad, s - pad - 2, s - pad, s - pad - 2, stroke, 125, 215, 165);

            DrawStrokeLine(px, size, size, s - pad - 2, pad + 2, s - pad - 2, c, stroke * 0.8f, 125, 215, 165);

            break;

        }

        case IconKind::RotateLeft: {

            float r = s * 0.27f;

            DrawArc(px, size, size, c, c, r, 0.0f, -265.0f, stroke * 0.9f, 115, 205, 255);

            float tipX = c + r;

            float tipY = c;

            DrawStrokeLine(px, size, size, tipX, tipY, tipX - s * 0.16f, tipY - s * 0.12f, stroke * 0.9f, 115, 205, 255);

            DrawStrokeLine(px, size, size, tipX, tipY, tipX + s * 0.13f, tipY - s * 0.15f, stroke * 0.9f, 115, 205, 255);

            break;

        }

        case IconKind::RotateRight: {

            float r = s * 0.27f;

            DrawArc(px, size, size, c, c, r, 180.0f, 265.0f, stroke * 0.9f, 125, 230, 165);

            float tipX = c - r;

            float tipY = c;

            DrawStrokeLine(px, size, size, tipX, tipY, tipX + s * 0.16f, tipY - s * 0.12f, stroke * 0.9f, 125, 230, 165);

            DrawStrokeLine(px, size, size, tipX, tipY, tipX - s * 0.13f, tipY - s * 0.15f, stroke * 0.9f, 125, 230, 165);

            break;

        }

        case IconKind::FlipHorizontal: {

            DrawStrokeLine(px, size, size, c, pad, c, s - pad, stroke * 0.75f, 245, 195, 85);

            DrawStrokeLine(px, size, size, pad + 1, c, c - 2, c, stroke * 0.9f, 125, 205, 255);

            DrawStrokeLine(px, size, size, pad + 1, c, pad + s * 0.18f, c - s * 0.14f, stroke * 0.85f, 125, 205, 255);

            DrawStrokeLine(px, size, size, pad + 1, c, pad + s * 0.18f, c + s * 0.14f, stroke * 0.85f, 125, 205, 255);

            DrawStrokeLine(px, size, size, c + 2, c, s - pad - 1, c, stroke * 0.9f, 125, 205, 255);

            DrawStrokeLine(px, size, size, s - pad - 1, c, s - pad - s * 0.18f, c - s * 0.14f, stroke * 0.85f, 125, 205, 255);

            DrawStrokeLine(px, size, size, s - pad - 1, c, s - pad - s * 0.18f, c + s * 0.14f, stroke * 0.85f, 125, 205, 255);

            break;

        }

        case IconKind::FlipVertical: {

            DrawStrokeLine(px, size, size, pad, c, s - pad, c, stroke * 0.75f, 245, 195, 85);

            DrawStrokeLine(px, size, size, c, pad + 1, c, c - 2, stroke * 0.9f, 125, 205, 255);

            DrawStrokeLine(px, size, size, c, pad + 1, c - s * 0.14f, pad + s * 0.18f, stroke * 0.85f, 125, 205, 255);

            DrawStrokeLine(px, size, size, c, pad + 1, c + s * 0.14f, pad + s * 0.18f, stroke * 0.85f, 125, 205, 255);

            DrawStrokeLine(px, size, size, c, c + 2, c, s - pad - 1, stroke * 0.9f, 125, 205, 255);

            DrawStrokeLine(px, size, size, c, s - pad - 1, c - s * 0.14f, s - pad - s * 0.18f, stroke * 0.85f, 125, 205, 255);

            DrawStrokeLine(px, size, size, c, s - pad - 1, c + s * 0.14f, s - pad - s * 0.18f, stroke * 0.85f, 125, 205, 255);

            break;

        }

        case IconKind::ResetOrientation:

        case IconKind::RestoreOrientation: {

            DrawCircleOutline(px, size, size, c, c, s * 0.27f, stroke * 0.85f, 145, 210, 250);

            DrawStrokeLine(px, size, size, c, c - s * 0.14f, c, c + s * 0.14f, stroke * 0.85f, 245, 195, 85);

            DrawStrokeLine(px, size, size, c - s * 0.14f, c, c + s * 0.14f, c, stroke * 0.85f, 245, 195, 85);

            break;

        }

        case IconKind::Flip:

        case IconKind::Rotate:

        case IconKind::Orientation: {

            DrawCircleOutline(px, size, size, c, c, s * 0.26f, stroke * 0.85f, 120, 195, 250);

            FillCircle(px, size, size, c, c, s * 0.09f, 120, 195, 250);

            break;

        }

        case IconKind::Reference: {

            DrawStrokeLine(px, size, size, pad, pad, s - pad, pad, stroke, 210, 220, 230);

            DrawStrokeLine(px, size, size, pad, s - pad, s - pad, s - pad, stroke, 210, 220, 230);

            DrawStrokeLine(px, size, size, pad, pad, pad, s - pad, stroke, 210, 220, 230);

            DrawStrokeLine(px, size, size, s - pad, pad, s - pad, s - pad, stroke, 210, 220, 230);

            DrawStrokeLine(px, size, size, c, pad + 1, c, s - pad - 1, stroke, 95, 190, 255);

            break;

        }

        case IconKind::Lock: {

            DrawCircleOutline(px, size, size, c, s * 0.40f, s * 0.18f, stroke, 245, 190, 75);

            FillRectPx(px, size, size, static_cast<int>(c - s * 0.25f), static_cast<int>(c),

                       static_cast<int>(c + s * 0.25f), end, 245, 190, 75);

            break;

        }

        case IconKind::Folder: {

            FillRectPx(px, size, size, p, p, static_cast<int>(pad + s * 0.36f), static_cast<int>(pad + s * 0.16f), 225, 180, 75);

            FillRectPx(px, size, size, p, static_cast<int>(pad + s * 0.14f), end, end, 240, 195, 85);

            break;

        }

        case IconKind::Merge: {

            FillCircle(px, size, size, c - s * 0.13f, c, s * 0.23f, 110, 195, 255, 215);

            FillCircle(px, size, size, c + s * 0.13f, c, s * 0.23f, 255, 175, 95, 215);

            break;

        }

        case IconKind::Enhance: {

            DrawStrokeLine(px, size, size, c, pad, c, s - pad, stroke, 255, 225, 105);

            DrawStrokeLine(px, size, size, pad, c, s - pad, c, stroke, 255, 225, 105);

            DrawStrokeLine(px, size, size, pad + 2, pad + 2, s - pad - 2, s - pad - 2, stroke * 0.7f, 255, 225, 105);

            DrawStrokeLine(px, size, size, s - pad - 2, pad + 2, pad + 2, s - pad - 2, stroke * 0.7f, 255, 225, 105);

            break;

        }

        case IconKind::Dng: {

            DrawCircleOutline(px, size, size, c, c, s * 0.30f, stroke, 85, 220, 200);

            FillCircle(px, size, size, c, c, s * 0.10f, 85, 220, 200);

            break;

        }

        case IconKind::Firefly: {

            FillCircle(px, size, size, c, c, s * 0.26f, 175, 130, 255);

            DrawStrokeLine(px, size, size, c, pad, c, s - pad, stroke * 0.8f, 215, 185, 255);

            DrawStrokeLine(px, size, size, pad, c, s - pad, c, stroke * 0.8f, 215, 185, 255);

            break;

        }

        case IconKind::FlagPick: {

            DrawStrokeLine(px, size, size, pad + 2, pad, pad + 2, s - pad, stroke, 235, 235, 235);

            FillRectPx(px, size, size, p + 3, p + 1, end, static_cast<int>(c + 1), 105, 225, 125);

            break;

        }

        case IconKind::FlagUnflagged: {

            DrawStrokeLine(px, size, size, pad + 2, pad, pad + 2, s - pad, stroke, 175, 180, 190);

            DrawRectOutline(px, size, size, p + 3, p + 1, end, static_cast<int>(c + 1),

                            stroke * 0.75f, 175, 180, 190);

            break;

        }

        case IconKind::FlagReject: {

            DrawStrokeLine(px, size, size, pad + 2, pad, pad + 2, s - pad, stroke, 235, 110, 100);

            FillRectPx(px, size, size, p + 3, p + 1, end, static_cast<int>(c + 1), 240, 85, 75, 160);

            DrawStrokeLine(px, size, size, c - s * 0.10f, pad + 2, c + s * 0.20f, c, stroke * 0.75f, 255, 240, 240);

            DrawStrokeLine(px, size, size, c + s * 0.20f, pad + 2, c - s * 0.10f, c, stroke * 0.75f, 255, 240, 240);

            break;

        }

        case IconKind::Flag: {

            DrawStrokeLine(px, size, size, pad + 2, pad, pad + 2, s - pad, stroke, 230, 230, 230);

            FillRectPx(px, size, size, p + 3, p + 1, end, static_cast<int>(c + 1), 245, 95, 75);

            break;

        }

        case IconKind::Star: {

            FillCircle(px, size, size, c, c, s * 0.26f, 255, 205, 55);

            DrawStrokeLine(px, size, size, c, pad, c, s - pad, stroke * 0.85f, 255, 205, 55);

            DrawStrokeLine(px, size, size, pad, c, s - pad, c, stroke * 0.85f, 255, 205, 55);

            break;

        }

        case IconKind::ColorRed: {

            FillRectPx(px, size, size, p, p, end, end, 235, 75, 75);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.65f, 255, 180, 180);

            break;

        }

        case IconKind::ColorYellow: {

            FillRectPx(px, size, size, p, p, end, end, 245, 205, 65);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.65f, 255, 235, 165);

            break;

        }

        case IconKind::ColorGreen: {

            FillRectPx(px, size, size, p, p, end, end, 85, 205, 105);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.65f, 185, 245, 195);

            break;

        }

        case IconKind::ColorBlue: {

            FillRectPx(px, size, size, p, p, end, end, 85, 155, 245);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.65f, 185, 220, 255);

            break;

        }

        case IconKind::ColorPurple: {

            FillRectPx(px, size, size, p, p, end, end, 175, 105, 245);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.65f, 225, 190, 255);

            break;

        }

        case IconKind::ColorNone: {

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.75f, 185, 190, 200);

            DrawStrokeLine(px, size, size, pad + 1, s - pad - 1, s - pad - 1, pad + 1, stroke * 0.8f, 225, 100, 100);

            break;

        }

        case IconKind::ColorLabel: {

            int mid = static_cast<int>(c);

            FillRectPx(px, size, size, p, p, mid - 1, mid - 1, 240, 85, 85);

            FillRectPx(px, size, size, mid + 1, p, end, mid - 1, 95, 215, 105);

            FillRectPx(px, size, size, p, mid + 1, mid - 1, end, 95, 165, 250);

            FillRectPx(px, size, size, mid + 1, mid + 1, end, end, 245, 205, 70);

            break;

        }

        case IconKind::BgWhite: {

            FillRectPx(px, size, size, p, p, end, end, 245, 247, 250);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.7f, 130, 140, 150);

            break;

        }

        case IconKind::BgLightGray: {

            FillRectPx(px, size, size, p, p, end, end, 195, 199, 205);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.7f, 235, 238, 242);

            break;

        }

        case IconKind::BgMediumGray: {

            FillRectPx(px, size, size, p, p, end, end, 140, 144, 150);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.7f, 215, 220, 225);

            break;

        }

        case IconKind::BgDarkGray: {

            FillRectPx(px, size, size, p, p, end, end, 86, 90, 96);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.7f, 195, 200, 208);

            break;

        }

        case IconKind::BgDarkerGray: {

            FillRectPx(px, size, size, p, p, end, end, 52, 55, 60);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.7f, 185, 192, 202);

            break;

        }

        case IconKind::BgBlack: {

            FillRectPx(px, size, size, p, p, end, end, 18, 20, 24);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.7f, 190, 198, 210);

            break;

        }

        case IconKind::BackgroundOptions: {

            FillRectPx(px, size, size, p, p, end, end, 110, 115, 124);

            DrawRectOutline(px, size, size, p, p, end, end, stroke * 0.75f, 215, 222, 232);

            FillRectPx(px, size, size, p + 3, p + 3, end - 3, end - 3, 215, 220, 228);

            break;

        }

        case IconKind::Reset: {

            DrawCircleOutline(px, size, size, c, c, s * 0.27f, stroke, 215, 220, 225);

            DrawStrokeLine(px, size, size, pad + 1, pad + 2, pad + 4, c, stroke, 215, 220, 225);

            break;

        }

        case IconKind::Keyword: {

            FillCircle(px, size, size, c - s * 0.12f, c, s * 0.14f, 130, 215, 180);

            DrawStrokeLine(px, size, size, c, c, s - pad, c, stroke, 130, 215, 180);

            DrawStrokeLine(px, size, size, s - pad - 1, c, s - pad - 1, c + s * 0.16f, stroke, 130, 215, 180);

            break;

        }

        case IconKind::Stack: {

            DrawStrokeLine(px, size, size, pad, s * 0.28f, s - pad, s * 0.28f, stroke, 200, 210, 220);

            DrawStrokeLine(px, size, size, pad, s * 0.50f, s - pad, s * 0.50f, stroke, 200, 210, 220);

            DrawStrokeLine(px, size, size, pad, s * 0.72f, s - pad, s * 0.72f, stroke, 200, 210, 220);

            break;

        }

        case IconKind::VirtualCopy: {

            DrawStrokeLine(px, size, size, pad + 3, pad, s - pad, pad, stroke * 0.8f, 110, 210, 235);

            DrawStrokeLine(px, size, size, s - pad, pad, s - pad, s - pad - 3, stroke * 0.8f, 110, 210, 235);

            FillRectPx(px, size, size, p, p + 3, end - 3, end, 130, 225, 245, 200);

            break;

        }

        case IconKind::History: {

            DrawCircleOutline(px, size, size, c, c, s * 0.30f, stroke * 0.85f, 210, 215, 225);

            DrawStrokeLine(px, size, size, c, c, c, pad + 3, stroke * 0.85f, 210, 215, 225);

            DrawStrokeLine(px, size, size, c, c, s - pad - 3, c + 1, stroke * 0.85f, 210, 215, 225);

            break;

        }

        case IconKind::Metadata: {

            DrawStrokeLine(px, size, size, pad, s * 0.30f, s - pad, s * 0.30f, stroke, 150, 200, 245);

            DrawStrokeLine(px, size, size, pad, s * 0.50f, s - pad, s * 0.50f, stroke, 150, 200, 245);

            DrawStrokeLine(px, size, size, pad, s * 0.70f, c + 2, s * 0.70f, stroke, 150, 200, 245);

            break;

        }

        case IconKind::Email: {

            int top = static_cast<int>(s * 0.25f);

            int bot = static_cast<int>(s * 0.75f);

            FillRectPx(px, size, size, p, top, end, bot, 150, 195, 240);

            DrawStrokeLine(px, size, size, p, top, c, c, stroke * 0.8f, 55, 60, 65);

            DrawStrokeLine(px, size, size, end, top, c, c, stroke * 0.8f, 55, 60, 65);

            break;

        }

        case IconKind::Remove: {

            DrawStrokeLine(px, size, size, pad + 1, pad + 1, s - pad - 1, s - pad - 1, std::max(2.0f, stroke * 1.2f), 245, 90, 90);

            DrawStrokeLine(px, size, size, s - pad - 1, pad + 1, pad + 1, s - pad - 1, std::max(2.0f, stroke * 1.2f), 245, 90, 90);

            break;

        }

        case IconKind::RedEye: {

            DrawCircleOutline(px, size, size, c, c, s * 0.26f, stroke * 0.85f, 245, 115, 115);

            FillCircle(px, size, size, c, c, s * 0.11f, 245, 85, 85);

            break;

        }

        case IconKind::Masking: {

            FillCircle(px, size, size, c, c, s * 0.25f, 165, 135, 255, 210);

            DrawCircleOutline(px, size, size, c, c, s * 0.28f, stroke * 0.75f, 225, 210, 255);

            break;

        }

        case IconKind::Upright: {

            DrawStrokeLine(px, size, size, pad + 2, pad, pad + 2, s - pad, stroke, 125, 225, 185);

            DrawStrokeLine(px, size, size, s - pad - 2, pad, s - pad - 2, s - pad, stroke, 125, 225, 185);

            DrawStrokeLine(px, size, size, pad + 2, c, s - pad - 2, c, stroke * 0.75f, 255, 205, 85);

            break;

        }

        case IconKind::Eyedropper: {

            DrawStrokeLine(px, size, size, pad + 2, s - pad - 2, s - pad - 2, pad + 2, stroke * 1.1f, 130, 215, 250);

            FillCircle(px, size, size, s - pad - 2, pad + 2, s * 0.12f, 255, 195, 85);

            break;

        }

        case IconKind::TargetAdjust: {

            DrawCircleOutline(px, size, size, c, c, s * 0.28f, stroke * 0.8f, 255, 190, 85);

            FillCircle(px, size, size, c, c, s * 0.10f, 255, 190, 85);

            break;

        }

        case IconKind::Overlay: {

            FillRectPx(px, size, size, p, p, end, end, 125, 195, 245, 175);

            DrawStrokeLine(px, size, size, pad, pad, s - pad, pad, stroke * 0.75f, 245, 245, 245);

            DrawStrokeLine(px, size, size, pad, s - pad, s - pad, s - pad, stroke * 0.75f, 245, 245, 245);

            break;

        }

        case IconKind::Toolbar: {

            FillRectPx(px, size, size, p, p, end, p + 3, 125, 200, 250);

            FillRectPx(px, size, size, p, p + 5, end, end, 175, 185, 195, 160);

            break;

        }

        case IconKind::ZoomIn: {

            DrawCircleOutline(px, size, size, c - 1, c - 1, s * 0.22f, stroke * 0.85f, 130, 210, 255);

            DrawStrokeLine(px, size, size, c + 2, c + 2, s - pad, s - pad, stroke, 130, 210, 255);

            break;

        }

        case IconKind::ZoomOut: {

            DrawCircleOutline(px, size, size, c - 1, c - 1, s * 0.22f, stroke * 0.85f, 225, 185, 95);

            DrawStrokeLine(px, size, size, c + 2, c + 2, s - pad, s - pad, stroke, 225, 185, 95);

            break;

        }

        case IconKind::Grid: {

            int mid = static_cast<int>(c);

            FillRectPx(px, size, size, p, p, mid - 1, mid - 1, 135, 205, 250);

            FillRectPx(px, size, size, mid + 1, p, end, mid - 1, 135, 205, 250);

            FillRectPx(px, size, size, p, mid + 1, mid - 1, end, 135, 205, 250);

            FillRectPx(px, size, size, mid + 1, mid + 1, end, end, 135, 205, 250);

            break;

        }

        case IconKind::Compare:

        case IconKind::Survey: {

            FillRectPx(px, size, size, p, p + 1, static_cast<int>(c) - 1, end - 1, 125, 205, 250);

            FillRectPx(px, size, size, static_cast<int>(c) + 1, p + 1, end, end - 1, 125, 225, 165);

            break;

        }

        case IconKind::People: {

            FillCircle(px, size, size, c, pad + s * 0.16f, s * 0.14f, 245, 190, 125);

            FillRectPx(px, size, size, p + 2, static_cast<int>(c + 1), end - 2, end, 135, 195, 245);

            break;

        }

        case IconKind::Duplicates: {

            FillRectPx(px, size, size, p + 2, p + 1, end, end - 2, 235, 175, 85);

            FillRectPx(px, size, size, p, p + 3, end - 2, end, 245, 205, 115);

            break;

        }

        case IconKind::Slideshow: {

            FillRectPx(px, size, size, p, p + 2, end, end - 2, 115, 210, 255);

            FillCircle(px, size, size, c, c, s * 0.12f, 255, 225, 105);

            break;

        }

        case IconKind::ScreenMode: {

            DrawStrokeLine(px, size, size, pad, pad + 3, pad, pad, stroke * 0.8f, 210, 220, 230);

            DrawStrokeLine(px, size, size, pad, pad, pad + 3, pad, stroke * 0.8f, 210, 220, 230);

            DrawStrokeLine(px, size, size, s - pad, s - pad - 3, s - pad, s - pad, stroke * 0.8f, 210, 220, 230);

            DrawStrokeLine(px, size, size, s - pad, s - pad, s - pad - 3, s - pad, stroke * 0.8f, 210, 220, 230);

            break;

        }

        case IconKind::LightsOut: {

            FillCircle(px, size, size, c, c, s * 0.25f, 110, 120, 140);

            break;

        }

        case IconKind::Display: {

            FillRectPx(px, size, size, p, p + 1, end, end - 3, 135, 195, 245);

            DrawStrokeLine(px, size, size, c, end - 3, c, end, stroke, 195, 205, 215);

            break;

        }

        case IconKind::Module: {

            FillRectPx(px, size, size, p, p, end, end, 150, 185, 235);

            FillRectPx(px, size, size, p + 2, p + 2, end - 2, end - 2, 42, 46, 52);

            FillCircle(px, size, size, c, c, s * 0.13f, 245, 185, 75);

            break;

        }

        case IconKind::Feedback: {

            FillRectPx(px, size, size, p, p + 1, end, end - 3, 135, 215, 195);

            break;

        }

        case IconKind::Account:

        case IconKind::SignIn: {

            FillCircle(px, size, size, c, pad + s * 0.16f, s * 0.13f, 145, 205, 250);

            FillRectPx(px, size, size, p + 3, static_cast<int>(c + 1), end - 3, end, 145, 205, 250);

            break;

        }

        case IconKind::Updates: {

            DrawCircleOutline(px, size, size, c, c, s * 0.27f, stroke * 0.85f, 115, 225, 155);

            break;

        }

        case IconKind::Generic:

        default: {

            FillCircle(px, size, size, c, c, s * 0.15f, 205, 212, 222);

            break;

        }

    }



    return hBmp;

}



HBITMAP TryLoadCustomIcon(const std::wstring& normLabel, int size) {

    if (g_settings.customIconsFolder.empty() || normLabel.empty()) {

        return nullptr;

    }



    std::wstring base = g_settings.customIconsFolder;

    if (!base.empty() && base.back() != L'\\' && base.back() != L'/') {

        base.push_back(L'\\');

    }



    std::wstring safeName;

    for (wchar_t ch : normLabel) {

        if (std::iswalnum(ch)) {

            safeName.push_back(ch);

        } else if (ch == L' ' || ch == L'-' || ch == L'/') {

            if (!safeName.empty() && safeName.back() != L'_') {

                safeName.push_back(L'_');

            }

        }

    }

    while (!safeName.empty() && safeName.back() == L'_') {

        safeName.pop_back();

    }

    if (safeName.empty()) {

        return nullptr;

    }



    std::wstring icoPath = base + safeName + L".ico";

    HICON hIcon = static_cast<HICON>(LoadImageW(

        nullptr, icoPath.c_str(), IMAGE_ICON, size, size, LR_LOADFROMFILE

    ));

    if (!hIcon) {

        return nullptr;

    }



    void* rawBits = nullptr;

    HBITMAP hBmp = CreateArgbBitmap(size, size, &rawBits);

    if (!hBmp) {

        DestroyIcon(hIcon);

        return nullptr;

    }



    HDC hdcMem = CreateCompatibleDC(nullptr);

    HGDIOBJ oldBmp = SelectObject(hdcMem, hBmp);

    DrawIconEx(hdcMem, 0, 0, hIcon, size, size, 0, nullptr, DI_NORMAL);

    SelectObject(hdcMem, oldBmp);

    DeleteDC(hdcMem);

    DestroyIcon(hIcon);



    return hBmp;

}



IconKind ClassifyMenuLabel(const std::wstring& norm) {

    // Top-level menu bar items

    if (norm == L"file") return IconKind::File;

    if (norm == L"edit") return IconKind::Edit;

    if (norm == L"develop") return IconKind::Develop;

    if (norm == L"photo") return IconKind::Photo;

    if (norm == L"settings") return IconKind::Settings;

    if (norm == L"tools") return IconKind::Tools;

    if (norm == L"view") return IconKind::View;

    if (norm == L"window") return IconKind::Window;

    if (norm == L"help") return IconKind::Help;



    // Exact / specific submenu items for Flags, Color Labels, Background Options, and Transform

    if (norm == L"flagged") return IconKind::FlagPick;

    if (norm == L"unflagged") return IconKind::FlagUnflagged;

    if (norm == L"rejected") return IconKind::FlagReject;



    if (norm == L"red") return IconKind::ColorRed;

    if (norm == L"yellow") return IconKind::ColorYellow;

    if (norm == L"green") return IconKind::ColorGreen;

    if (norm == L"blue") return IconKind::ColorBlue;

    if (norm == L"purple") return IconKind::ColorPurple;

    if (norm == L"none") return IconKind::ColorNone;



    if (norm == L"background options" || norm == L"background color") return IconKind::BackgroundOptions;

    if (norm == L"white") return IconKind::BgWhite;

    if (norm == L"light gray") return IconKind::BgLightGray;

    if (norm == L"medium gray") return IconKind::BgMediumGray;

    if (norm == L"dark gray") return IconKind::BgDarkGray;

    if (norm == L"darker gray") return IconKind::BgDarkerGray;

    if (norm == L"black") return IconKind::BgBlack;



    if (norm.find(L"rotate left") != std::wstring::npos) return IconKind::RotateLeft;

    if (norm.find(L"rotate right") != std::wstring::npos) return IconKind::RotateRight;

    if (norm.find(L"flip horizontal") != std::wstring::npos) return IconKind::FlipHorizontal;

    if (norm.find(L"flip vertical") != std::wstring::npos) return IconKind::FlipVertical;

    if (norm.find(L"reset to camera orientation") != std::wstring::npos) return IconKind::ResetOrientation;

    if (norm.find(L"restore orientation") != std::wstring::npos) return IconKind::RestoreOrientation;



    // File menu

    if (norm.find(L"catalog") != std::wstring::npos && norm.find(L"settings") == std::wstring::npos)

        return IconKind::Catalog;

    if (norm.find(L"import") != std::wstring::npos) return IconKind::Import;

    if (norm.find(L"tether") != std::wstring::npos) return IconKind::Tether;

    if (norm.find(L"export") != std::wstring::npos) return IconKind::Export;

    if (norm.find(L"plug-in") != std::wstring::npos || norm.find(L"plugin") != std::wstring::npos || norm.find(L"extension") != std::wstring::npos)

        return IconKind::Plugin;

    if (norm.find(L"collection") != std::wstring::npos) return IconKind::Collection;

    if (norm.find(L"filter") != std::wstring::npos) return IconKind::Filter;

    if (norm.find(L"print") != std::wstring::npos && norm.size() <= 12) return IconKind::Print;

    if (norm.find(L"page setup") != std::wstring::npos) return IconKind::Print;

    if (norm.find(L"exit") != std::wstring::npos) return IconKind::Exit;



    // Edit menu

    if (norm.find(L"undo") != std::wstring::npos) return IconKind::Undo;

    if (norm.find(L"redo") != std::wstring::npos) return IconKind::Redo;

    if (norm == L"cut") return IconKind::Cut;

    if (norm == L"copy") return IconKind::Copy;

    if (norm == L"paste") return IconKind::Paste;

    if (norm.find(L"select all") != std::wstring::npos) return IconKind::SelectAll;

    if (norm.find(L"select none") != std::wstring::npos) return IconKind::SelectNone;

    if (norm.find(L"invert selection") != std::wstring::npos) return IconKind::InvertSelection;

    if (norm.find(L"select flagged") != std::wstring::npos) return IconKind::SelectFlagged;

    if (norm.find(L"deselect unflagged") != std::wstring::npos || norm.find(L"deselect flagged") != std::wstring::npos)

        return IconKind::DeselectFlagged;

    if (norm.find(L"preferences") != std::wstring::npos || norm.find(L"catalog settings") != std::wstring::npos)

        return IconKind::Preferences;

    if (norm.find(L"watermark") != std::wstring::npos) return IconKind::Watermark;

    if (norm.find(L"identity plate") != std::wstring::npos) return IconKind::IdentityPlate;



    // Develop & Settings menu

    if (norm.find(L"snapshot") != std::wstring::npos) return IconKind::Snapshot;

    if (norm.find(L"preset") != std::wstring::npos) return IconKind::Preset;

    if (norm.find(L"previous photo") != std::wstring::npos || norm.find(L"next photo") != std::wstring::npos)

        return IconKind::PrevNext;

    if (norm.find(L"proof") != std::wstring::npos) return IconKind::Proof;

    if (norm.find(L"sync") != std::wstring::npos || norm.find(L"match total exposures") != std::wstring::npos ||

        norm.find(L"copy settings") != std::wstring::npos || norm.find(L"paste settings") != std::wstring::npos ||

        norm.find(L"after's settings") != std::wstring::npos || norm.find(L"before's settings") != std::wstring::npos ||

        norm.find(L"swap before") != std::wstring::npos)

        return IconKind::Sync;

    if (norm.find(L"white balance") != std::wstring::npos) return IconKind::WhiteBalance;

    if (norm.find(L"auto settings") != std::wstring::npos) return IconKind::AutoTone;

    if (norm.find(L"black & white") != std::wstring::npos) return IconKind::BlackWhite;

    if (norm.find(L"hdr edit") != std::wstring::npos) return IconKind::HdrMode;

    if (norm.find(L"crop") != std::wstring::npos && norm.find(L"guide") == std::wstring::npos) return IconKind::Crop;

    if (norm.find(L"flip") != std::wstring::npos) return IconKind::Flip;

    if (norm.find(L"rotate") != std::wstring::npos) return IconKind::Rotate;

    if (norm.find(L"orientation") != std::wstring::npos || norm.find(L"process version") != std::wstring::npos)

        return IconKind::Orientation;



    // Photo & Context items

    if (norm.find(L"reference") != std::wstring::npos) return IconKind::Reference;

    if (norm.find(L"lock") != std::wstring::npos && norm.find(L"zoom") == std::wstring::npos) return IconKind::Lock;

    if (norm.find(L"folder") != std::wstring::npos || norm.find(L"explorer") != std::wstring::npos)

        return IconKind::Folder;

    if (norm.find(L"edit in") != std::wstring::npos) return IconKind::Edit;

    if (norm.find(L"merge") != std::wstring::npos) return IconKind::Merge;

    if (norm.find(L"enhance") != std::wstring::npos) return IconKind::Enhance;

    if (norm.find(L"dng") != std::wstring::npos) return IconKind::Dng;

    if (norm.find(L"firefly") != std::wstring::npos) return IconKind::Firefly;

    if (norm.find(L"flag") != std::wstring::npos) return IconKind::Flag;

    if (norm.find(L"rating") != std::wstring::npos) return IconKind::Star;

    if (norm.find(L"color label") != std::wstring::npos) return IconKind::ColorLabel;

    if (norm.find(L"background") != std::wstring::npos) return IconKind::BackgroundOptions;

    if (norm.find(L"reset") != std::wstring::npos) return IconKind::Reset;

    if (norm.find(L"keyword") != std::wstring::npos) return IconKind::Keyword;

    if (norm.find(L"virtual cop") != std::wstring::npos) return IconKind::VirtualCopy;

    if (norm.find(L"stack") != std::wstring::npos) return IconKind::Stack;

    if (norm.find(L"history") != std::wstring::npos) return IconKind::History;

    if (norm.find(L"metadata") != std::wstring::npos) return IconKind::Metadata;

    if (norm.find(L"transform") != std::wstring::npos) return IconKind::Transform;

    if (norm.find(L"email") != std::wstring::npos) return IconKind::Email;

    if (norm.find(L"remove") != std::wstring::npos || norm.find(L"delete") != std::wstring::npos)

        return IconKind::Remove;



    // Tools menu

    if (norm.find(L"red eye") != std::wstring::npos) return IconKind::RedEye;

    if (norm.find(L"mask") != std::wstring::npos) return IconKind::Masking;

    if (norm.find(L"upright") != std::wstring::npos) return IconKind::Upright;

    if (norm.find(L"selector") != std::wstring::npos) return IconKind::Eyedropper;

    if (norm.find(L"target adjustment") != std::wstring::npos) return IconKind::TargetAdjust;

    if (norm.find(L"overlay") != std::wstring::npos || norm.find(L"clipping") != std::wstring::npos)

        return IconKind::Overlay;



    // View & Window menu

    if (norm.find(L"toolbar") != std::wstring::npos || norm.find(L"panels") != std::wstring::npos)

        return IconKind::Toolbar;

    if (norm.find(L"zoom out") != std::wstring::npos) return IconKind::ZoomOut;

    if (norm.find(L"zoom") != std::wstring::npos) return IconKind::ZoomIn;

    if (norm.find(L"loupe") != std::wstring::npos || norm.find(L"before / after") != std::wstring::npos ||

        norm.find(L"view options") != std::wstring::npos)

        return IconKind::Loupe;

    if (norm.find(L"grid") != std::wstring::npos) return IconKind::Grid;

    if (norm.find(L"compare") != std::wstring::npos) return IconKind::Compare;

    if (norm.find(L"survey") != std::wstring::npos) return IconKind::Survey;

    if (norm.find(L"people") != std::wstring::npos) return IconKind::People;

    if (norm.find(L"duplicates") != std::wstring::npos) return IconKind::Duplicates;

    if (norm.find(L"slideshow") != std::wstring::npos) return IconKind::Slideshow;

    if (norm.find(L"screen mode") != std::wstring::npos) return IconKind::ScreenMode;

    if (norm.find(L"lights out") != std::wstring::npos) return IconKind::LightsOut;

    if (norm.find(L"secondary display") != std::wstring::npos) return IconKind::Display;

    if (norm.find(L"go back") != std::wstring::npos || norm.find(L"go forward") != std::wstring::npos ||

        norm.find(L"library") != std::wstring::npos || norm.find(L"map") != std::wstring::npos ||

        norm.find(L"book") != std::wstring::npos || norm.find(L"web") != std::wstring::npos ||

        norm.find(L"module") != std::wstring::npos)

        return IconKind::Module;



    // Help & Account

    if (norm.find(L"feedback") != std::wstring::npos) return IconKind::Feedback;

    if (norm.find(L"account") != std::wstring::npos) return IconKind::Account;

    if (norm.find(L"sign in") != std::wstring::npos) return IconKind::SignIn;

    if (norm.find(L"updates") != std::wstring::npos) return IconKind::Updates;

    if (norm.find(L"what's new") != std::wstring::npos || norm.find(L"help") != std::wstring::npos ||

        norm.find(L"tutorial") != std::wstring::npos || norm.find(L"tips") != std::wstring::npos ||

        norm.find(L"overview") != std::wstring::npos || norm.find(L"shortcuts") != std::wstring::npos ||

        norm.find(L"online") != std::wstring::npos || norm.find(L"system info") != std::wstring::npos ||

        norm.find(L"about") != std::wstring::npos)

        return IconKind::Info;



    // Broad context-menu coverage: Lightroom labels often differ slightly between modules.

    if (norm.find(L"copy") != std::wstring::npos) return IconKind::Copy;

    if (norm.find(L"paste") != std::wstring::npos) return IconKind::Paste;

    if (norm.find(L"move") != std::wstring::npos || norm.find(L"relocate") != std::wstring::npos)

        return IconKind::Folder;

    if (norm.find(L"rename") != std::wstring::npos) return IconKind::Metadata;

    if (norm.find(L"show in") != std::wstring::npos || norm.find(L"open in") != std::wstring::npos)

        return IconKind::Folder;

    if (norm.find(L"open") != std::wstring::npos) return IconKind::Folder;

    if (norm.find(L"add") != std::wstring::npos) return IconKind::Collection;

    if (norm.find(L"create") != std::wstring::npos || norm.find(L"new ") != std::wstring::npos)

        return IconKind::Enhance;

    if (norm.find(L"hide") != std::wstring::npos || norm.find(L"remove") != std::wstring::npos)

        return IconKind::Remove;

    if (norm.find(L"sort") != std::wstring::npos || norm.find(L"arrange") != std::wstring::npos)

        return IconKind::Grid;

    if (norm.find(L"rotate") != std::wstring::npos) return IconKind::Rotate;

    if (norm.find(L"copy name") != std::wstring::npos || norm.find(L"filename") != std::wstring::npos)

        return IconKind::Metadata;

    if (norm.find(L"publish") != std::wstring::npos || norm.find(L"share") != std::wstring::npos)

        return IconKind::Export;

    if (norm.find(L"edit") != std::wstring::npos) return IconKind::Edit;

    if (norm.find(L"select") != std::wstring::npos) return IconKind::SelectAll;

    if (norm.find(L"view") != std::wstring::npos) return IconKind::View;

    if (norm.find(L"search") != std::wstring::npos || norm.find(L"find") != std::wstring::npos)

        return IconKind::Filter;

    if (norm.find(L"update") != std::wstring::npos) return IconKind::Updates;



    return g_settings.enableFallbackIcon ? IconKind::Generic : static_cast<IconKind>(-1);

}



HBITMAP GetOrCreateMenuIcon(const std::wstring& normLabel, int size) {
    if (normLabel.empty() || !g_bitmapCsInitialized) {
        return nullptr;
    }

    std::wstring key = normLabel;
    key.push_back(L'\n');
    key += std::to_wstring(size);
    key.push_back(L'\n');
    key += g_settings.customIconsFolder;
    key.push_back(L'\n');
    key += g_settings.enableFallbackIcon ? L"1" : L"0";

    // Windows CRITICAL_SECTION objects are recursive; bitmap creation registers
    // its handles under this same lock.
    EnterCriticalSection(&g_bitmapCs);
    auto it = g_iconCache.find(key);
    if (it != g_iconCache.end()) {
        HBITMAP cached = it->second;
        LeaveCriticalSection(&g_bitmapCs);
        return cached;
    }

    HBITMAP bitmap = TryLoadCustomIcon(normLabel, size);
    if (!bitmap) {
        IconKind kind = ClassifyMenuLabel(normLabel);
        if (static_cast<int>(kind) >= 0) {
            bitmap = BuildProceduralIcon(kind, size);
        }
    }

    if (bitmap) {
        g_ownedBitmaps.insert(bitmap);
        g_iconCache.emplace(std::move(key), bitmap);
    }
    LeaveCriticalSection(&g_bitmapCs);
    return bitmap;
}


bool IsOwnedMenuBitmap(HBITMAP bitmap) {
    if (!bitmap || !g_bitmapCsInitialized) {
        return false;
    }

    EnterCriticalSection(&g_bitmapCs);
    const bool owned = g_ownedBitmaps.find(bitmap) != g_ownedBitmaps.end();
    LeaveCriticalSection(&g_bitmapCs);
    return owned;
}

void DecorateMenu(HMENU hMenu) {
    if (!hMenu || !IsMenu(hMenu)) {
        return;
    }

    const int count = GetMenuItemCount(hMenu);
    if (count <= 0) {
        return;
    }

    for (int i = 0; i < count; ++i) {
        MENUITEMINFOW info = {};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_FTYPE | MIIM_SUBMENU | MIIM_BITMAP;

        if (!GetMenuItemInfoW(hMenu, static_cast<UINT>(i), TRUE, &info)) {
            continue;
        }

        // Owner-draw items are rendered by Lightroom; injecting MIIM_BITMAP can
        // conflict with its custom renderer. Separators have no icon slot.
        if (info.fType & (MFT_SEPARATOR | MFT_OWNERDRAW)) {
            continue;
        }

        if (info.hSubMenu) {
            DecorateMenu(info.hSubMenu);
        }

        // Preserve application-supplied bitmaps. Replace only bitmaps created by
        // this mod, allowing IconSize / CustomIconsFolder changes to take effect.
        const bool currentBitmapIsOurs = IsOwnedMenuBitmap(info.hbmpItem);
        if (info.hbmpItem && !currentBitmapIsOurs) {
            continue;
        }

        MENUITEMINFOW textInfo = {};
        textInfo.cbSize = sizeof(textInfo);
        textInfo.fMask = MIIM_STRING;

        // First query the exact length; fixed 256-character buffers silently
        // truncated long localized labels and caused incorrect icon matching.
        if (!GetMenuItemInfoW(hMenu, static_cast<UINT>(i), TRUE, &textInfo)) {
            continue;
        }

        std::vector<wchar_t> textBuf(static_cast<size_t>(textInfo.cch) + 1, L'\0');
        textInfo.dwTypeData = textBuf.data();
        textInfo.cch = static_cast<UINT>(textBuf.size());

        if (!GetMenuItemInfoW(hMenu, static_cast<UINT>(i), TRUE, &textInfo)) {
            continue;
        }

        const std::wstring norm = NormalizeMenuLabel(textBuf.data());
        HBITMAP iconBitmap = GetOrCreateMenuIcon(norm, g_settings.iconSize);

        // A null bitmap also clears an obsolete bitmap from this mod when the
        // fallback option is disabled or a custom icon is no longer available.
        if (iconBitmap != info.hbmpItem) {
            MENUITEMINFOW update = {};
            update.cbSize = sizeof(update);
            update.fMask = MIIM_BITMAP;
            update.hbmpItem = iconBitmap;
            SetMenuItemInfoW(hMenu, static_cast<UINT>(i), TRUE, &update);
        }
    }
}


void DecorateWindowMenuBar(HWND hWnd) {

    if (!hWnd || !IsWindow(hWnd)) {

        return;

    }

    HMENU hMenuBar = GetMenu(hWnd);

    if (hMenuBar && IsMenu(hMenuBar)) {

        DecorateMenu(hMenuBar);

    }

}



LRESULT CALLBACK CallWndProc_Hook(int nCode, WPARAM wParam, LPARAM lParam) {

    if (nCode >= 0 && lParam) {

        auto* cwp = reinterpret_cast<const CWPSTRUCT*>(lParam);

        if (cwp->message == WM_INITMENUPOPUP) {

            // Decorate the popup as it is opened, including dynamically populated submenus.

            DecorateMenu(reinterpret_cast<HMENU>(cwp->wParam));

        } else if (cwp->message == WM_INITMENU) {

            // Refresh the menu tree immediately before the menu system starts tracking it.

            DecorateMenu(reinterpret_cast<HMENU>(cwp->wParam));

            DecorateWindowMenuBar(cwp->hwnd);

        } else if (cwp->message == WM_CREATE || cwp->message == WM_NCACTIVATE ||

                   cwp->message == WM_ENTERMENULOOP) {

            DecorateWindowMenuBar(cwp->hwnd);

        }

    }

    return CallNextHookEx(nullptr, nCode, wParam, lParam);

}



BOOL WINAPI TrackPopupMenu_Hook(

    HMENU hMenu,

    UINT uFlags,

    int x,

    int y,

    int nReserved,

    HWND hWnd,

    const RECT* prcRect

) {

    DecorateMenu(hMenu);

    return g_pfnTrackPopupMenu(hMenu, uFlags, x, y, nReserved, hWnd, prcRect);

}



BOOL WINAPI TrackPopupMenuEx_Hook(

    HMENU hmenu,

    UINT fuFlags,

    int x,

    int y,

    HWND hwnd,

    LPTPMPARAMS lptpm

) {

    DecorateMenu(hmenu);

    return g_pfnTrackPopupMenuEx(hmenu, fuFlags, x, y, hwnd, lptpm);

}



BOOL WINAPI SetMenu_Hook(HWND hWnd, HMENU hMenu) {

    if (hMenu && IsMenu(hMenu)) {

        DecorateMenu(hMenu);

    }

    return g_pfnSetMenu(hWnd, hMenu);

}



BOOL WINAPI DrawMenuBar_Hook(HWND hWnd) {

    DecorateWindowMenuBar(hWnd);

    return g_pfnDrawMenuBar(hWnd);

}



void LoadSettings() {

    g_settings.enableFallbackIcon = Wh_GetIntSetting(L"EnableFallbackIcon") != 0;

    int size = Wh_GetIntSetting(L"IconSize");

    g_settings.iconSize = std::clamp(size, 12, 32);



    PCWSTR folder = Wh_GetStringSetting(L"CustomIconsFolder");
    g_settings.customIconsFolder = folder ? folder : L"";

    if (folder) {
        Wh_FreeStringSetting(folder);
    }

}



} // namespace



BOOL Wh_ModInit() {

    InitializeCriticalSection(&g_bitmapCs);
    g_bitmapCsInitialized = true;

    LoadSettings();



    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");

    if (!hUser32) {
        DeleteCriticalSection(&g_bitmapCs);
        g_bitmapCsInitialized = false;
        return FALSE;
    }



    auto pfnTpm = reinterpret_cast<TrackPopupMenu_t>(GetProcAddress(hUser32, "TrackPopupMenu"));

    auto pfnTpmEx = reinterpret_cast<TrackPopupMenuEx_t>(GetProcAddress(hUser32, "TrackPopupMenuEx"));

    auto pfnSetMenu = reinterpret_cast<SetMenu_t>(GetProcAddress(hUser32, "SetMenu"));

    auto pfnDrawMenuBar = reinterpret_cast<DrawMenuBar_t>(GetProcAddress(hUser32, "DrawMenuBar"));



    if (pfnTpm) {

        Wh_SetFunctionHook(

            reinterpret_cast<void*>(pfnTpm),

            reinterpret_cast<void*>(TrackPopupMenu_Hook),

            reinterpret_cast<void**>(&g_pfnTrackPopupMenu)

        );

    }

    if (pfnTpmEx) {

        Wh_SetFunctionHook(

            reinterpret_cast<void*>(pfnTpmEx),

            reinterpret_cast<void*>(TrackPopupMenuEx_Hook),

            reinterpret_cast<void**>(&g_pfnTrackPopupMenuEx)

        );

    }

    if (pfnSetMenu) {

        Wh_SetFunctionHook(

            reinterpret_cast<void*>(pfnSetMenu),

            reinterpret_cast<void*>(SetMenu_Hook),

            reinterpret_cast<void**>(&g_pfnSetMenu)

        );

    }

    if (pfnDrawMenuBar) {

        Wh_SetFunctionHook(

            reinterpret_cast<void*>(pfnDrawMenuBar),

            reinterpret_cast<void*>(DrawMenuBar_Hook),

            reinterpret_cast<void**>(&g_pfnDrawMenuBar)

        );

    }



    // Hook WM_INITMENUPOPUP so dynamically populated dropdowns also get decorated

    g_msgHook = SetWindowsHookExW(
        WH_CALLWNDPROC,
        CallWndProc_Hook,
        nullptr,
        GetCurrentThreadId()
    );



    if (!(g_pfnTrackPopupMenu || g_pfnTrackPopupMenuEx ||
          g_pfnSetMenu || g_pfnDrawMenuBar)) {
        if (g_msgHook) {
            UnhookWindowsHookEx(g_msgHook);
            g_msgHook = nullptr;
        }
        DeleteCriticalSection(&g_bitmapCs);
        g_bitmapCsInitialized = false;
        return FALSE;
    }

    return TRUE;

}



void Wh_ModUninit() {

    if (g_msgHook) {
        UnhookWindowsHookEx(g_msgHook);
        g_msgHook = nullptr;
    }

    if (g_bitmapCsInitialized) {
        EnterCriticalSection(&g_bitmapCs);
        g_iconCache.clear();
        // Keep the ownership set and bitmap handles alive: HMENU items can still
        // reference these handles after the mod is unloaded.
        LeaveCriticalSection(&g_bitmapCs);

        // Do not delete these HBITMAPs here: menu items can still reference them.
        // They are cached, so allocations are bounded by unique icon keys rather
        // than by the number of menu openings.
        DeleteCriticalSection(&g_bitmapCs);
        g_bitmapCsInitialized = false;
    }
}
void Wh_ModSettingsChanged() {

    LoadSettings();

}
