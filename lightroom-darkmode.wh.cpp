// ==WindhawkMod==
// @id              lightroom-dark-ui
// @name            Lightroom Dark Dialogs & Menus
// @description     Dark mode for Lightroom menus, menu bars, title bars and dialogs
// @version         1.2.0
// @author          neetfrog
// @github          https://github.com/neetfrog
// @include         lightroom.exe
// @compilerOptions -luxtheme -ldwmapi -lcomctl32 -lgdi32 -luser32
// ==/WindhawkMod==

// ==WindhawkModSettings==
/*
- darkTitleBars: true
  $name: Dark title bars
- darkMenuBar: true
  $name: Dark menu bar
- overrideSysColors: true
  $name: Override system colors
  $description: Override system colors for custom-drawn dialogs. Disable if something looks wrong.
*/
// ==/WindhawkModSettings==

#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <windhawk_utils.h>

#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ----------------------------------------------------------------
// Palette
// ----------------------------------------------------------------

static const COLORREF kBg      = RGB(43, 43, 43);
static const COLORREF kCtrlBg  = RGB(32, 32, 32);
static const COLORREF kBarBg   = RGB(32, 32, 32);
static const COLORREF kHot     = RGB(70, 70, 70);
static const COLORREF kText    = RGB(228, 228, 228);
static const COLORREF kTextDis = RGB(125, 125, 125);
static const COLORREF kBorder  = RGB(90, 90, 90);

// ----------------------------------------------------------------
// Settings
// ----------------------------------------------------------------

static struct {
    bool darkTitleBars;
    bool darkMenuBar;
    bool overrideSysColors;
} g_settings = {true, true, true};

// ----------------------------------------------------------------
// Brushes
// ----------------------------------------------------------------

static HBRUSH g_brBg = nullptr;
static HBRUSH g_brCtrl = nullptr;
static HBRUSH g_brBar = nullptr;
static HBRUSH g_brHot = nullptr;

static HBRUSH g_sysBrush[32] = {};

// ----------------------------------------------------------------
// State and synchronization
// ----------------------------------------------------------------

static std::mutex g_setMutex;
static std::unordered_set<HWND> g_subclassed;

struct ThreadHookEntry {
    HHOOK hook = nullptr;
    FILETIME creationTime = {};
};

static std::mutex g_hookMutex;
static std::unordered_map<DWORD, ThreadHookEntry> g_threadHooks;

// thread_local only remembers that *this* thread already has a live hook
static thread_local bool t_threadHooked = false;

// ----------------------------------------------------------------
// uxtheme private exports
// ----------------------------------------------------------------

static int (WINAPI* g_SetPreferredAppMode)(int) = nullptr;
static void (WINAPI* g_FlushMenuThemes)() = nullptr;
static void (WINAPI* g_RefreshImmersiveColorPolicyState)() = nullptr;
static BOOL (WINAPI* g_AllowDarkModeForWindow)(HWND, BOOL) = nullptr;

// ----------------------------------------------------------------
// UAH menu structures
// ----------------------------------------------------------------

#define WM_UAHDRAWMENU     0x0091
#define WM_UAHDRAWMENUITEM 0x0092

struct UAHMENU {
    HMENU hmenu;
    HDC hdc;
    DWORD dwFlags;
};

union UAHMENUITEMMETRICS {
    struct {
        DWORD cx, cy;
    } rgsizeBar[2];

    struct {
        DWORD cx, cy;
    } rgsizePopup[4];
};

struct UAHMENUPOPUPMETRICS {
    DWORD rgcx[4];
    DWORD fUpdateMaxWidths : 2;
};

struct UAHMENUITEM {
    int iPosition;
    UAHMENUITEMMETRICS umim;
    UAHMENUPOPUPMETRICS umpm;
};

struct UAHDRAWMENUITEM {
    DRAWITEMSTRUCT dis;
    UAHMENU um;
    UAHMENUITEM umi;
};

// ----------------------------------------------------------------
// System color mapping
// ----------------------------------------------------------------

static bool MapSysColor(int idx, COLORREF* out) {
    switch (idx) {
        case COLOR_SCROLLBAR:
        case COLOR_APPWORKSPACE:
        case COLOR_BTNFACE:
        case COLOR_MENU:
            *out = kBg;
            return true;

        case COLOR_WINDOW:
            *out = kCtrlBg;
            return true;

        case COLOR_WINDOWFRAME:
        case COLOR_BTNSHADOW:
            *out = kBorder;
            return true;

        case COLOR_MENUTEXT:
        case COLOR_WINDOWTEXT:
        case COLOR_BTNTEXT:
            *out = kText;
            return true;

        case COLOR_GRAYTEXT:
            *out = kTextDis;
            return true;

        case COLOR_BTNHIGHLIGHT:
            *out = RGB(75, 75, 75);
            return true;

        case COLOR_3DDKSHADOW:
            *out = RGB(20, 20, 20);
            return true;

        case COLOR_3DLIGHT:
            *out = RGB(64, 64, 64);
            return true;

        case COLOR_MENUHILIGHT:
            *out = kHot;
            return true;

        case COLOR_MENUBAR:
            *out = kBarBg;
            return true;
    }

    return false;
}

// ----------------------------------------------------------------
// System color hooks
// ----------------------------------------------------------------

static DWORD (WINAPI* GetSysColor_orig)(int) = nullptr;

static DWORD WINAPI GetSysColor_hook(int idx) {
    COLORREF color;
    if (MapSysColor(idx, &color)) {
        return color;
    }
    return GetSysColor_orig(idx);
}

static HBRUSH (WINAPI* GetSysColorBrush_orig)(int) = nullptr;

static HBRUSH WINAPI GetSysColorBrush_hook(int idx) {
    if (idx >= 0 && idx < 32 && g_sysBrush[idx]) {
        return g_sysBrush[idx];
    }
    return GetSysColorBrush_orig(idx);
}

// ----------------------------------------------------------------
// Helpers
// ----------------------------------------------------------------

static DWORD GetBuildNumber() {
    typedef LONG(WINAPI* RtlGetVersion_t)(PRTL_OSVERSIONINFOW);

    auto fn = (RtlGetVersion_t)GetProcAddress(
        GetModuleHandleW(L"ntdll.dll"),
        "RtlGetVersion"
    );

    RTL_OSVERSIONINFOW vi = {};
    vi.dwOSVersionInfoSize = sizeof(vi);

    if (fn && fn(&vi) == 0) {
        return vi.dwBuildNumber;
    }
    return 0;
}

static void InitDarkMode() {
    HMODULE ux = LoadLibraryExW(
        L"uxtheme.dll",
        nullptr,
        LOAD_LIBRARY_SEARCH_SYSTEM32
    );

    if (!ux) {
        return;
    }

    g_SetPreferredAppMode =
        (decltype(g_SetPreferredAppMode))
        GetProcAddress(ux, MAKEINTRESOURCEA(135));

    g_FlushMenuThemes =
        (decltype(g_FlushMenuThemes))
        GetProcAddress(ux, MAKEINTRESOURCEA(136));

    g_RefreshImmersiveColorPolicyState =
        (decltype(g_RefreshImmersiveColorPolicyState))
        GetProcAddress(ux, MAKEINTRESOURCEA(104));

    g_AllowDarkModeForWindow =
        (decltype(g_AllowDarkModeForWindow))
        GetProcAddress(ux, MAKEINTRESOURCEA(133));

    DWORD build = GetBuildNumber();

    if (build < 17763) {
        g_AllowDarkModeForWindow = nullptr;
        g_SetPreferredAppMode = nullptr;
        return;
    }

    if (g_SetPreferredAppMode) {
        g_SetPreferredAppMode(build >= 18362 ? 2 : 1);
    }

    if (g_RefreshImmersiveColorPolicyState) {
        g_RefreshImmersiveColorPolicyState();
    }

    if (g_FlushMenuThemes) {
        g_FlushMenuThemes();
    }
}

static bool IsClass(const wchar_t* cls, const wchar_t* name) {
    return _wcsicmp(cls, name) == 0;
}

static bool IsDialogLikeWindow(HWND h) {
    wchar_t cls[64] = {};
    if (!GetClassNameW(h, cls, 64)) {
        return false;
    }
    if (!wcscmp(cls, L"#32770")) {
        return true;
    }
    return (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_DLGMODALFRAME) != 0;
}

static void SetDarkTitleBar(HWND h) {
    BOOL dark = TRUE;
    if (FAILED(DwmSetWindowAttribute(h, 20, &dark, sizeof(dark)))) {
        DwmSetWindowAttribute(h, 19, &dark, sizeof(dark));
    }
}

// ----------------------------------------------------------------
// Menu bar painting
// ----------------------------------------------------------------

static void DrawMenuBarBottomLine(HWND hWnd) {
    if (!GetMenu(hWnd)) {
        return;
    }

    MENUBARINFO mbi = {};
    mbi.cbSize = sizeof(mbi);
    if (!GetMenuBarInfo(hWnd, OBJID_MENU, 0, &mbi)) {
        return;
    }

    RECT rcClient;
    RECT rcWindow;
    GetClientRect(hWnd, &rcClient);
    MapWindowPoints(hWnd, nullptr, (POINT*)&rcClient, 2);
    GetWindowRect(hWnd, &rcWindow);
    OffsetRect(&rcClient, -rcWindow.left, -rcWindow.top);

    RECT line = rcClient;
    line.bottom = line.top;
    line.top--;

    HDC hdc = GetWindowDC(hWnd);
    if (hdc) {
        FillRect(hdc, &line, g_brBar);
        ReleaseDC(hWnd, hdc);
    }
}

static void OnUahDrawMenu(HWND hWnd, UAHMENU* um) {
    if (!um || !um->hdc) {
        return;
    }

    MENUBARINFO mbi = {};
    mbi.cbSize = sizeof(mbi);
    if (!GetMenuBarInfo(hWnd, OBJID_MENU, 0, &mbi)) {
        return;
    }

    RECT rcWindow;
    GetWindowRect(hWnd, &rcWindow);

    RECT rc = mbi.rcBar;
    OffsetRect(&rc, -rcWindow.left, -rcWindow.top);
    FillRect(um->hdc, &rc, g_brBar);
}

static void OnUahDrawMenuItem(HWND hWnd, UAHDRAWMENUITEM* p) {
    if (!p || !p->um.hdc) {
        return;
    }

    wchar_t text[256] = {};
    MENUITEMINFOW mii = {};
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_STRING;
    mii.dwTypeData = text;
    mii.cch = 255;

    if (!GetMenuItemInfoW(p->um.hmenu, p->umi.iPosition, TRUE, &mii)) {
        return;
    }

    UINT st = p->dis.itemState;
    HBRUSH bg = g_brBar;
    COLORREF fg = kText;

    if (st & (ODS_HOTLIGHT | ODS_SELECTED)) {
        bg = g_brHot;
    }
    if (st & (ODS_GRAYED | ODS_DISABLED)) {
        fg = kTextDis;
    }

    DWORD flags = DT_CENTER | DT_SINGLELINE | DT_VCENTER;
    if (st & ODS_NOACCEL) {
        flags |= DT_HIDEPREFIX;
    }

    HDC hdc = p->um.hdc;
    int saved = SaveDC(hdc);

    FillRect(hdc, &p->dis.rcItem, bg);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, fg);
    DrawTextW(hdc, text, (int)mii.cch, &p->dis.rcItem, flags);

    if (saved) {
        RestoreDC(hdc, saved);
    }
}

// ----------------------------------------------------------------
// Window subclass
// ----------------------------------------------------------------

static LRESULT CALLBACK DarkSubclassProc(
    HWND hWnd,
    UINT msg,
    WPARAM wParam,
    LPARAM lParam,
    DWORD_PTR dwRefData
) {
    const bool dialogLike = dwRefData != 0;

    if (msg == WM_NCDESTROY) {
        LRESULT result = DefSubclassProc(hWnd, msg, wParam, lParam);

        WindhawkUtils::RemoveWindowSubclassFromAnyThread(
            hWnd, DarkSubclassProc);

        {
            std::lock_guard<std::mutex> lk(g_setMutex);
            g_subclassed.erase(hWnd);
        }
        return result;
    }

    switch (msg) {
        case WM_UAHDRAWMENU:
            if (g_settings.darkMenuBar) {
                OnUahDrawMenu(hWnd, (UAHMENU*)lParam);
                return TRUE;
            }
            break;

        case WM_UAHDRAWMENUITEM:
            if (g_settings.darkMenuBar) {
                OnUahDrawMenuItem(hWnd, (UAHDRAWMENUITEM*)lParam);
                return TRUE;
            }
            break;

        case WM_NCPAINT:
        case WM_NCACTIVATE: {
            LRESULT r = DefSubclassProc(hWnd, msg, wParam, lParam);
            if (g_settings.darkMenuBar) {
                DrawMenuBarBottomLine(hWnd);
            }
            return r;
        }

        case WM_ERASEBKGND:
            if (dialogLike) {
                RECT rc;
                GetClientRect(hWnd, &rc);
                FillRect((HDC)wParam, &rc, g_brBg);
                return 1;
            }
            break;

        case WM_CTLCOLORMSGBOX:
        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            if (!dialogLike) {
                break;
            }

            HDC hdc = (HDC)wParam;
            HWND ctl = (HWND)lParam;

            bool enabled = !ctl || IsWindowEnabled(ctl);

            bool editLike =
                msg == WM_CTLCOLOREDIT ||
                msg == WM_CTLCOLORLISTBOX;

            if (!editLike && msg == WM_CTLCOLORSTATIC && ctl) {
                wchar_t cls[32] = {};
                if (GetClassNameW(ctl, cls, 32) && IsClass(cls, L"Edit")) {
                    editLike = true;
                }
            }

            SetTextColor(hdc, enabled ? kText : kTextDis);
            SetBkColor(hdc, editLike ? kCtrlBg : kBg);

            return (LRESULT)(editLike ? g_brCtrl : g_brBg);
        }
    }

    return DefSubclassProc(hWnd, msg, wParam, lParam);
}

// ----------------------------------------------------------------
// Subclass installation
// ----------------------------------------------------------------

static void AddSubclass(HWND h, bool dialogLike) {
    if (!IsWindow(h)) {
        return;
    }

    {
        std::lock_guard<std::mutex> lk(g_setMutex);
        if (!g_subclassed.insert(h).second) {
            return;
        }
    }

    if (!WindhawkUtils::SetWindowSubclassFromAnyThread(
            h, DarkSubclassProc, dialogLike ? 1 : 0)) {
        std::lock_guard<std::mutex> lk(g_setMutex);
        g_subclassed.erase(h);
    }
}

// ----------------------------------------------------------------
// Per-window theming
// ----------------------------------------------------------------

static void ThemeChildControl(HWND hWnd, const wchar_t* cls, LONG_PTR style) {
    if (!wcscmp(cls, L"#32770")) {
        AddSubclass(hWnd, true);
        return;
    }

    if (IsClass(cls, L"Button")) {
        switch (style & 0xF) {
            case 0x0: case 0x1: case 0xC: case 0xD: case 0xE: case 0xF:
                SetWindowTheme(hWnd, L"DarkMode_Explorer", nullptr);
                break;
            case 0xB:
                break;
            default: {
                HWND parent = GetParent(hWnd);
                if (parent && IsDialogLikeWindow(parent)) {
                    SetWindowTheme(hWnd, L"", L"");
                } else {
                    SetWindowTheme(hWnd, L"DarkMode_Explorer", nullptr);
                }
                break;
            }
        }
    }
    else if (IsClass(cls, L"Edit") || IsClass(cls, L"ComboBox")) {
        SetWindowTheme(hWnd, L"DarkMode_CFD", nullptr);
    }
    else if (IsClass(cls, L"ListBox") ||
             IsClass(cls, L"ScrollBar") ||
             IsClass(cls, L"msctls_updown32") ||
             IsClass(cls, L"SysTabControl32") ||
             IsClass(cls, L"ComboLBox")) {
        SetWindowTheme(hWnd, L"DarkMode_Explorer", nullptr);
    }
    else if (IsClass(cls, L"SysHeader32")) {
        SetWindowTheme(hWnd, L"DarkMode_ItemsView", nullptr);
    }
    else if (IsClass(cls, L"SysListView32")) {
        SetWindowTheme(hWnd, L"DarkMode_Explorer", nullptr);
        ListView_SetBkColor(hWnd, kCtrlBg);
        ListView_SetTextBkColor(hWnd, kCtrlBg);
        ListView_SetTextColor(hWnd, kText);
    }
    else if (IsClass(cls, L"SysTreeView32")) {
        SetWindowTheme(hWnd, L"DarkMode_Explorer", nullptr);
        TreeView_SetBkColor(hWnd, kCtrlBg);
        TreeView_SetTextColor(hWnd, kText);
    }
}

static void ThemeWindow(HWND hWnd) {
    if (!IsWindow(hWnd)) {
        return;
    }

    wchar_t cls[64] = {};
    if (!GetClassNameW(hWnd, cls, 64)) {
        return;
    }

    // Skip popup menus
    if (!wcscmp(cls, L"#32768")) {
        return;
    }

    LONG_PTR style = GetWindowLongPtrW(hWnd, GWL_STYLE);
    LONG_PTR ex    = GetWindowLongPtrW(hWnd, GWL_EXSTYLE);

    if (g_AllowDarkModeForWindow) {
        g_AllowDarkModeForWindow(hWnd, TRUE);
    }

    if (style & WS_CHILD) {
        ThemeChildControl(hWnd, cls, style);
        return;
    }

    if (IsClass(cls, L"tooltips_class32") || IsClass(cls, L"ComboLBox")) {
        SetWindowTheme(hWnd, L"DarkMode_Explorer", nullptr);
        return;
    }

    if (IsClass(cls, L"IME") ||
        IsClass(cls, L"MSCTFIME UI") ||
        IsClass(cls, L"SysShadow")) {
        return;
    }

    bool caption = (style & WS_CAPTION) == WS_CAPTION;
    bool dialog  = !wcscmp(cls, L"#32770") || (ex & WS_EX_DLGMODALFRAME);

    if (caption && g_settings.darkTitleBars) {
        SetDarkTitleBar(hWnd);
    }

    if (caption || dialog) {
        AddSubclass(hWnd, dialog);
    }
}

// ----------------------------------------------------------------
// Window creation hook (CALLWNDPROCRET)
// ----------------------------------------------------------------

static LRESULT CALLBACK CwpRetProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && lParam) {
        const CWPRETSTRUCT* c = (const CWPRETSTRUCT*)lParam;

        switch (c->message) {
            case WM_CREATE:
                if (c->lResult != -1) {
                    ThemeWindow(c->hwnd);
                }
                break;

            case WM_INITDIALOG:
                ThemeWindow(c->hwnd);
                break;

            case WM_SHOWWINDOW:
                // Only theme top-level windows here
                if (c->wParam &&
                    !(GetWindowLongPtrW(c->hwnd, GWL_STYLE) & WS_CHILD)) {
                    ThemeWindow(c->hwnd);
                }
                break;
        }
    }

    return CallNextHookEx(nullptr, code, wParam, lParam);
}

// ----------------------------------------------------------------
// Thread hook management (the critical fix)
// ----------------------------------------------------------------

static bool SameFileTime(const FILETIME& a, const FILETIME& b) {
    return a.dwLowDateTime == b.dwLowDateTime &&
           a.dwHighDateTime == b.dwHighDateTime;
}

// Returns true if the thread is still alive
static bool IsThreadAlive(DWORD tid, FILETIME* outCreation = nullptr) {
    HANDLE thread = OpenThread(THREAD_QUERY_INFORMATION | SYNCHRONIZE, FALSE, tid);
    if (!thread) {
        return false;
    }

    FILETIME creation = {}, exitTime = {}, kernel = {}, user = {};
    bool ok = GetThreadTimes(thread, &creation, &exitTime, &kernel, &user) != 0;

    if (ok && outCreation) {
        *outCreation = creation;
    }

    // WAIT_OBJECT_0 means the thread has already exited
    bool alive = ok && (WaitForSingleObject(thread, 0) != WAIT_OBJECT_0);

    CloseHandle(thread);
    return alive;
}

// Remove entries whose threads are gone. Called under g_hookMutex.
static void PruneDeadThreadHooks() {
    // Collect candidates first so we don't hold the lock while calling OpenThread
    std::vector<DWORD> candidates;
    candidates.reserve(g_threadHooks.size());

    for (const auto& kv : g_threadHooks) {
        candidates.push_back(kv.first);
    }

    for (DWORD tid : candidates) {
        auto it = g_threadHooks.find(tid);
        if (it == g_threadHooks.end()) {
            continue;
        }

        FILETIME currentCreation = {};
        if (!IsThreadAlive(tid, &currentCreation) ||
            !SameFileTime(it->second.creationTime, currentCreation)) {

            // Thread is dead or TID was reused
            if (it->second.hook) {
                UnhookWindowsHookEx(it->second.hook);
            }
            g_threadHooks.erase(it);
        }
    }
}

static bool EnsureThreadHook(DWORD tid) {
    FILETIME creation = {};
    if (!IsThreadAlive(tid, &creation)) {
        return false;
    }

    std::lock_guard<std::mutex> lk(g_hookMutex);

    // Opportunistic prune when the map is getting large
    if (g_threadHooks.size() > 24) {
        PruneDeadThreadHooks();
    }

    auto it = g_threadHooks.find(tid);
    if (it != g_threadHooks.end()) {
        if (SameFileTime(it->second.creationTime, creation)) {
            return it->second.hook != nullptr;
        }

        // TID was reused – clean the old entry
        if (it->second.hook) {
            UnhookWindowsHookEx(it->second.hook);
        }
        g_threadHooks.erase(it);
    }

    HHOOK hook = SetWindowsHookExW(
        WH_CALLWNDPROCRET,
        CwpRetProc,
        nullptr,
        tid
    );

    if (!hook) {
        return false;
    }

    ThreadHookEntry entry;
    entry.hook = hook;
    entry.creationTime = creation;
    g_threadHooks.emplace(tid, entry);

    return true;
}

static void EnsureCurrentThreadHook() {
    if (t_threadHooked) {
        return;
    }

    if (EnsureThreadHook(GetCurrentThreadId())) {
        t_threadHooked = true;
    }
}

// ----------------------------------------------------------------
// CreateWindowEx hooks
// ----------------------------------------------------------------

static HWND(WINAPI* CreateWindowExW_orig)(
    DWORD, LPCWSTR, LPCWSTR, DWORD,
    int, int, int, int,
    HWND, HMENU, HINSTANCE, LPVOID) = nullptr;

static HWND WINAPI CreateWindowExW_hook(
    DWORD ex, LPCWSTR cls, LPCWSTR name, DWORD style,
    int x, int y, int w, int h,
    HWND parent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    EnsureCurrentThreadHook();
    return CreateWindowExW_orig(ex, cls, name, style, x, y, w, h,
                                parent, menu, inst, param);
}

static HWND(WINAPI* CreateWindowExA_orig)(
    DWORD, LPCSTR, LPCSTR, DWORD,
    int, int, int, int,
    HWND, HMENU, HINSTANCE, LPVOID) = nullptr;

static HWND WINAPI CreateWindowExA_hook(
    DWORD ex, LPCSTR cls, LPCSTR name, DWORD style,
    int x, int y, int w, int h,
    HWND parent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    EnsureCurrentThreadHook();
    return CreateWindowExA_orig(ex, cls, name, style, x, y, w, h,
                                parent, menu, inst, param);
}

// ----------------------------------------------------------------
// Existing windows
// ----------------------------------------------------------------

static BOOL CALLBACK EnumHookThreadsProc(HWND h, LPARAM) {
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(h, &pid);
    if (pid == GetCurrentProcessId()) {
        EnsureThreadHook(tid);
    }
    return TRUE;
}

static BOOL CALLBACK EnumChildThemeProc(HWND h, LPARAM) {
    ThemeWindow(h);
    return TRUE;
}

static BOOL CALLBACK EnumApplyExistingProc(HWND h, LPARAM) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) {
        return TRUE;
    }

    ThemeWindow(h);
    EnumChildWindows(h, EnumChildThemeProc, 0);

    if (GetMenu(h)) {
        DrawMenuBar(h);
    }

    RedrawWindow(h, nullptr, nullptr,
                 RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
    return TRUE;
}

// ----------------------------------------------------------------
// Settings / brushes
// ----------------------------------------------------------------

static void LoadSettings() {
    g_settings.darkTitleBars =
        Wh_GetIntSetting(L"darkTitleBars") != 0;
    g_settings.darkMenuBar =
        Wh_GetIntSetting(L"darkMenuBar") != 0;
    g_settings.overrideSysColors =
        Wh_GetIntSetting(L"overrideSysColors") != 0;
}

static void InitBrushes() {
    g_brBg   = CreateSolidBrush(kBg);
    g_brCtrl = CreateSolidBrush(kCtrlBg);
    g_brBar  = CreateSolidBrush(kBarBg);
    g_brHot  = CreateSolidBrush(kHot);

    for (int i = 0; i < 32; i++) {
        COLORREF color;
        g_sysBrush[i] = MapSysColor(i, &color)
                            ? CreateSolidBrush(color)
                            : nullptr;
    }
}

// ----------------------------------------------------------------
// Windhawk entry points
// ----------------------------------------------------------------

BOOL Wh_ModInit() {
    LoadSettings();
    InitBrushes();
    InitDarkMode();

    if (g_settings.overrideSysColors) {
        Wh_SetFunctionHook(
            (void*)GetSysColor,
            (void*)GetSysColor_hook,
            (void**)&GetSysColor_orig);

        Wh_SetFunctionHook(
            (void*)GetSysColorBrush,
            (void*)GetSysColorBrush_hook,
            (void**)&GetSysColorBrush_orig);
    }

    Wh_SetFunctionHook(
        (void*)CreateWindowExW,
        (void*)CreateWindowExW_hook,
        (void**)&CreateWindowExW_orig);

    Wh_SetFunctionHook(
        (void*)CreateWindowExA,
        (void*)CreateWindowExA_hook,
        (void**)&CreateWindowExA_orig);

    // Install hooks for threads that already exist
    EnumWindows(EnumHookThreadsProc, 0);

    return TRUE;
}

void Wh_ModAfterInit() {
    EnumWindows(EnumApplyExistingProc, 0);
}

BOOL Wh_ModSettingsChanged(BOOL* bReload) {
    *bReload = TRUE;
    return TRUE;
}

void Wh_ModUninit() {
    // Remove all thread hooks
    {
        std::lock_guard<std::mutex> lk(g_hookMutex);
        for (auto& kv : g_threadHooks) {
            if (kv.second.hook) {
                UnhookWindowsHookEx(kv.second.hook);
            }
        }
        g_threadHooks.clear();
    }

    // Remove window subclasses
    std::vector<HWND> wins;
    {
        std::lock_guard<std::mutex> lk(g_setMutex);
        wins.assign(g_subclassed.begin(), g_subclassed.end());
        g_subclassed.clear();
    }

    for (HWND h : wins) {
        if (IsWindow(h)) {
            WindhawkUtils::RemoveWindowSubclassFromAnyThread(
                h, DarkSubclassProc);
        }
    }

    // Restore default app mode
    if (g_SetPreferredAppMode) {
        g_SetPreferredAppMode(0);
    }
    if (g_FlushMenuThemes) {
        g_FlushMenuThemes();
    }

    // Intentionally do NOT destroy the system-color brushes –
    // Lightroom (or other code) may still hold the handles we returned.
}
