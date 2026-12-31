// mini-launcher: Alt+Space opens a small box that finds Start menu and desktop shortcuts and opens them.
// Idle it holds only a hotkey. The list is read when the box opens and dropped when it closes, and a short-lived copy
// of this program does the opening, so Windows' shell libraries never stay loaded here.
//   mini-launcher            run in the background (a second start opens the box of the first)
//   mini-launcher quit       stop it
//   mini-launcher tray       run and also collect tray icons (light-shell uses this when no taskbar is running)
//   mini-launcher run "x"    open x, then exit (used internally)
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <string>
#include <vector>
struct App { std::wstring name, key, path; };
static HINSTANCE g_inst; static HWND g_box, g_edit; static HFONT g_font; static WNDPROC g_editProc;
static std::vector<App> g_apps; static std::vector<int> g_hits; static int g_pick; static float g_scale = 1; static UINT g_open, g_quit, g_trayMsg;
constexpr int kRows = 8;
static int S(int v) { return int(v * g_scale + 0.5f); }

// Tray icons. Programs send theirs to whichever window has the class Shell_TrayWnd, so without a taskbar we provide it.
struct Tray { HWND owner; UINT id, callback, version; GUID guid; bool hasGuid, hidden; HICON icon; std::wstring tip; };
#pragma pack(push, 4)
struct TrayWire {  // what Shell_NotifyIcon sends: handles are 32-bit even from 64-bit programs
    DWORD magic, message, size, owner; UINT id, flags, callback; DWORD icon; wchar_t tip[128]; DWORD state, stateMask;
    wchar_t info[256]; UINT version; wchar_t title[64]; DWORD infoFlags; GUID guid; DWORD balloonIcon;
};
#pragma pack(pop)
static HWND g_tray; static std::vector<Tray> g_icons; static int g_hover = -1;
constexpr int kCols = 13, kCell = 40;
static std::vector<int> Shown() { std::vector<int> v; for (int i = 0; i < int(g_icons.size()); ++i) if (!g_icons[i].hidden) v.push_back(i); return v; }
static int ListBottom() { return S(56 + kRows * 36 + 8); }
static void Layout() {
    const int n = int(Shown().size()), rows = (n + kCols - 1) / kCols;
    SetWindowPos(g_box, nullptr, 0, 0, S(560), ListBottom() + (n ? S(32 + rows * kCell + 8) : 0), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(g_box, nullptr, FALSE);
}
static int IconAt(int x, int y) {
    const int top = ListBottom() + S(32); if (y < top || x < S(16)) return -1;
    const int col = (x - S(16)) / S(kCell), row = (y - top) / S(kCell); const auto v = Shown(); const size_t n = size_t(row * kCols + col);
    return col < kCols && n < v.size() ? v[n] : -1;
}
static bool TrayUpdate(const TrayWire& w) {
    const HWND owner = HWND(LONG_PTR(LONG(w.owner))); const bool byGuid = (w.flags & NIF_GUID) != 0;
    auto it = std::find_if(g_icons.begin(), g_icons.end(), [&](const Tray& t) { return byGuid && t.hasGuid ? IsEqualGUID(t.guid, w.guid) != 0 : t.owner == owner && t.id == w.id; });
    if (w.message == NIM_DELETE) { if (it == g_icons.end()) return false; if (it->icon) DestroyIcon(it->icon); g_icons.erase(it); g_hover = -1; }
    else if (w.message == NIM_SETVERSION) { if (it == g_icons.end()) return false; it->version = w.version; return true; }
    else if (w.message == NIM_ADD || w.message == NIM_MODIFY) {
        if (it == g_icons.end()) { if (w.message == NIM_MODIFY || !IsWindow(owner)) return false; g_icons.push_back({owner, w.id, 0, 0, w.guid, byGuid, false, nullptr, L""}); it = g_icons.end() - 1; }
        it->owner = owner; it->id = w.id;
        if (w.flags & NIF_MESSAGE) it->callback = w.callback;
        if (w.flags & NIF_ICON) { if (it->icon) DestroyIcon(it->icon); it->icon = CopyIcon(HICON(LONG_PTR(LONG(w.icon)))); }
        if (w.flags & NIF_TIP) it->tip.assign(w.tip, wcsnlen(w.tip, 128));
        if ((w.flags & NIF_STATE) && (w.stateMask & NIS_HIDDEN)) it->hidden = (w.state & NIS_HIDDEN) != 0;
    } else return w.message == NIM_SETFOCUS;
    if (IsWindowVisible(g_box)) Layout();
    return true;
}
static LRESULT CALLBACK TrayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COPYDATA) {
        const auto* c = reinterpret_cast<const COPYDATASTRUCT*>(l); TrayWire t = {};
        if (!c || c->dwData != 1 || !c->lpData || c->cbData < 32) return 0;  // not a tray icon message
        memcpy(&t, c->lpData, std::min<size_t>(c->cbData, sizeof(t)));
        return t.magic == 0x34753423 && TrayUpdate(t);
    }
    return DefWindowProcW(h, m, w, l);
}
static void SetTray(bool on) {
    if (on == (g_tray != nullptr)) return;
    if (!on) { DestroyWindow(g_tray); g_tray = nullptr; for (auto& t : g_icons) if (t.icon) DestroyIcon(t.icon); std::vector<Tray>().swap(g_icons); return; }
    if (FindWindowW(L"Shell_TrayWnd", nullptr)) return;  // a real taskbar is running
    WNDCLASSW c = {}; c.lpfnWndProc = TrayProc; c.hInstance = g_inst; c.lpszClassName = L"Shell_TrayWnd"; RegisterClassW(&c);
    g_tray = CreateWindowExW(WS_EX_TOOLWINDOW, L"Shell_TrayWnd", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, g_inst, nullptr); if (!g_tray) return;
    ChangeWindowMessageFilterEx(g_tray, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    SendNotifyMessageW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0);  // asks programs to send their icons again
}
static void SendTray(const Tray& t, UINT event) {
    POINT p; GetCursorPos(&p);
    if (t.version >= 4) SendNotifyMessageW(t.owner, t.callback, MAKEWPARAM(p.x, p.y), MAKELPARAM(event, t.id));
    else SendNotifyMessageW(t.owner, t.callback, t.id, event);
}
static void ClickTray(int i, UINT event) {
    const Tray t = g_icons[i]; if (!t.callback) return;
    DWORD pid = 0; GetWindowThreadProcessId(t.owner, &pid); AllowSetForegroundWindow(pid);  // lets it show its menu or window
    SendTray(t, event);
    if (t.version >= 3 && event == WM_LBUTTONUP) SendTray(t, NIN_SELECT);
    if (t.version >= 3 && event == WM_RBUTTONUP) SendTray(t, WM_CONTEXTMENU);
}
static std::wstring Lower(std::wstring s) { CharLowerBuffW(s.data(), DWORD(s.size())); return s; }

// The same keys typed on a Russian layout, as Latin letters.
static std::wstring ToLatin(std::wstring s) {
    static const wchar_t ru[] = L"\u0439\u0446\u0443\u043a\u0435\u043d\u0433\u0448\u0449\u0437\u0444\u044b\u0432\u0430\u043f\u0440\u043e\u043b\u0434\u044f\u0447\u0441\u043c\u0438\u0442\u044c";
    static const wchar_t en[] = L"qwertyuiopasdfghjklzxcvbnm";
    for (wchar_t& c : s) if (const wchar_t* p = wcschr(ru, c); p && c) c = en[p - ru];
    return s;
}
static void Scan(const std::wstring& dir, int depth) {
    WIN32_FIND_DATAW f; HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = f.cFileName;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth > 0 && name[0] != L'.' && !(f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) Scan(dir + L"\\" + name, depth - 1);
            continue;
        }
        const size_t dot = name.rfind(L'.'); if (dot == std::wstring::npos) continue;
        const std::wstring ext = Lower(name.substr(dot));
        if (ext != L".lnk" && ext != L".url" && ext != L".bat" && ext != L".exe") continue;
        App a; a.path = dir + L"\\" + name; a.name = name.substr(0, dot); a.key = Lower(a.name);
        if (a.key.find(L"uninstall") != std::wstring::npos) continue;
        g_apps.push_back(std::move(a));
    } while (FindNextFileW(h, &f));
    FindClose(h);
}
static void Load() {
    g_apps.clear();
    const struct { int id, depth; } places[] = {{CSIDL_DESKTOPDIRECTORY, 0}, {CSIDL_COMMON_DESKTOPDIRECTORY, 0}, {CSIDL_STARTMENU, 5}, {CSIDL_COMMON_STARTMENU, 5}};
    for (const auto& p : places) { wchar_t dir[MAX_PATH]; if (SHGetFolderPathW(nullptr, p.id, nullptr, 0, dir) == S_OK) Scan(dir, p.depth); }
    std::stable_sort(g_apps.begin(), g_apps.end(), [](const App& a, const App& b) { return a.key < b.key; });
    g_apps.erase(std::unique(g_apps.begin(), g_apps.end(), [](const App& a, const App& b) { return a.key == b.key; }), g_apps.end());
}
// Lower is better; -1 is no match. Start of name, start of a word, anywhere, then letters in order.
static int Score(const std::wstring& name, const std::wstring& q) {
    const size_t at = name.find(q);
    if (at == 0) return name.size() == q.size() ? 0 : 1;
    for (size_t i = at; i != std::wstring::npos; i = name.find(q, i + 1)) if (!IsCharAlphaNumericW(name[i - 1])) return 2;
    if (at != std::wstring::npos) return 3;
    size_t n = 0; for (wchar_t c : name) if (n < q.size() && c == q[n]) ++n;
    return q.size() > 1 && n == q.size() ? 4 : -1;
}
static std::wstring Typed() { wchar_t t[260] = {}; GetWindowTextW(g_edit, t, 260); std::wstring s = t; while (!s.empty() && s.back() == L' ') s.pop_back(); return s; }
static void Filter() {
    std::wstring q = Lower(Typed()); g_hits.clear(); g_pick = 0;
    for (int pass = 0; pass < 2 && g_hits.empty(); ++pass) {
        std::vector<std::pair<int, int>> found;
        for (int i = 0; i < int(g_apps.size()); ++i) { const int s = q.empty() ? 0 : Score(g_apps[i].key, q); if (s >= 0) found.push_back({s, i}); }
        std::sort(found.begin(), found.end());
        for (const auto& f : found) if (g_hits.size() < kRows) g_hits.push_back(f.second);
        q = ToLatin(q);
    }
    InvalidateRect(g_box, nullptr, FALSE);
}
static void Hide() {
    if (!IsWindowVisible(g_box)) return;
    ShowWindow(g_box, SW_HIDE); SetWindowTextW(g_edit, L"");
    std::vector<App>().swap(g_apps); std::vector<int>().swap(g_hits);
}
static void Open() {
    std::wstring what = g_hits.empty() ? Typed() : g_apps[g_hits[g_pick]].path;
    if (what.empty() || what.find(L'"') != std::wstring::npos) return;
    wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring line = std::wstring(L"\"") + self + L"\" run \"" + what + L"\"";
    STARTUPINFOW si = {sizeof(si)}; PROCESS_INFORMATION pi = {};
    if (CreateProcessW(self, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { AllowSetForegroundWindow(ASFW_ANY); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    Hide();
}
static void Show() {
    if (IsWindowVisible(g_box)) { Hide(); return; }
    POINT at; GetCursorPos(&at); MONITORINFO mi = {sizeof(mi)}; GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY), &mi); const RECT& r = mi.rcWork;
    SetWindowPos(g_box, HWND_TOPMOST, (r.left + r.right) / 2, r.top + (r.bottom - r.top) / 5, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    g_scale = GetDpiForWindow(g_box) / 96.0f;
    const int w = S(560), h = ListBottom(); g_hover = -1;
    if (g_font) DeleteObject(g_font);
    g_font = CreateFontW(-S(17), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI"); SendMessageW(g_edit, WM_SETFONT, WPARAM(g_font), FALSE);
    SetWindowPos(g_box, HWND_TOPMOST, (r.left + r.right - w) / 2, r.top + (r.bottom - r.top) / 5, w, h, SWP_NOACTIVATE);
    MoveWindow(g_edit, S(18), S(16), w - S(36), S(26), FALSE);
    for (size_t i = g_icons.size(); i-- > 0;) if (!IsWindow(g_icons[i].owner)) { if (g_icons[i].icon) DestroyIcon(g_icons[i].icon); g_icons.erase(g_icons.begin() + i); }
    Layout(); Load(); Filter(); ShowWindow(g_box, SW_SHOW); SetForegroundWindow(g_box); SetFocus(g_edit);
}
static LRESULT CALLBACK EditProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN) {
        const int n = int(g_hits.size());
        if (w == VK_ESCAPE) { Hide(); return 0; }
        if (w == VK_RETURN) { Open(); return 0; }
        if ((w == VK_DOWN || w == VK_UP) && n) { g_pick = (g_pick + (w == VK_DOWN ? 1 : n - 1)) % n; InvalidateRect(g_box, nullptr, FALSE); return 0; }
    }
    if (m == WM_CHAR && (w == VK_RETURN || w == VK_ESCAPE)) return 0;  // no beep
    if (m == WM_SYSCHAR && w == VK_SPACE) return 0;                      // no window menu
    return CallWindowProcW(g_editProc, h, m, w, l);
}
static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_open && g_open) { Show(); return 0; }
    if (m == g_trayMsg && g_trayMsg) { SetTray(w != 0); return g_tray != nullptr; }
    if (m == g_quit && g_quit) { DestroyWindow(h); return 0; }
    switch (m) {
        case WM_HOTKEY: Show(); return 0;
        case WM_ACTIVATE: if (LOWORD(w) == WA_INACTIVE) Hide(); else SetFocus(g_edit); return 0;
        case WM_COMMAND: if (HIWORD(w) == EN_CHANGE && IsWindowVisible(h)) Filter(); return 0;
        case WM_MOUSEMOVE: { const int i = IconAt(short(LOWORD(l)), short(HIWORD(l))); if (i != g_hover) { g_hover = i; InvalidateRect(h, nullptr, FALSE); } return 0; }
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONUP: if (const int i = IconAt(short(LOWORD(l)), short(HIWORD(l))); i >= 0) ClickTray(i, m); return 0;
        case WM_LBUTTONUP: { if (const int i = IconAt(short(LOWORD(l)), short(HIWORD(l))); i >= 0) { ClickTray(i, m); return 0; } const int row = (int(short(HIWORD(l))) - S(56)) / S(36); if (short(HIWORD(l)) >= S(56) && row < int(g_hits.size())) { g_pick = row; Open(); } return 0; }
        case WM_CTLCOLOREDIT: SetTextColor(HDC(w), RGB(245, 245, 245)); SetBkColor(HDC(w), RGB(24, 24, 28)); SetDCBrushColor(HDC(w), RGB(24, 24, 28)); return LRESULT(GetStockObject(DC_BRUSH));
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT rc; GetClientRect(h, &rc); const HBRUSH brush = HBRUSH(GetStockObject(DC_BRUSH));
            SetDCBrushColor(dc, RGB(24, 24, 28)); FillRect(dc, &rc, brush);
            RECT line = {S(12), S(50), rc.right - S(12), S(51)}; SetDCBrushColor(dc, RGB(70, 70, 80)); FillRect(dc, &line, brush);
            HGDIOBJ old = SelectObject(dc, g_font); SetBkMode(dc, TRANSPARENT);
            for (int i = 0; i < int(g_hits.size()); ++i) {
                RECT r = {S(8), S(56 + i * 36), rc.right - S(8), S(56 + (i + 1) * 36)};
                if (i == g_pick) { SetDCBrushColor(dc, RGB(60, 90, 160)); FillRect(dc, &r, brush); }
                r.left += S(10); SetTextColor(dc, RGB(240, 240, 240)); DrawTextW(dc, g_apps[g_hits[i]].name.c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
            }
            if (g_hits.empty()) { RECT r = {S(18), S(56), rc.right - S(18), S(92)}; SetTextColor(dc, RGB(160, 160, 170)); DrawTextW(dc, L"No app found. Enter runs what you typed.", -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX); }
            if (const auto v = Shown(); !v.empty()) {
                const int top = ListBottom(); RECT line2 = {S(12), top, rc.right - S(12), top + S(1)}; SetDCBrushColor(dc, RGB(70, 70, 80)); FillRect(dc, &line2, brush);
                std::wstring title = L"Tray icons"; if (g_hover >= 0 && g_hover < int(g_icons.size()) && !g_icons[g_hover].tip.empty()) title = g_icons[g_hover].tip;
                RECT r = {S(18), top + S(4), rc.right - S(18), top + S(30)}; SetTextColor(dc, RGB(160, 160, 170)); DrawTextW(dc, title.c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
                for (int n = 0; n < int(v.size()); ++n) {
                    RECT c = {S(16 + n % kCols * kCell), top + S(32 + n / kCols * kCell), 0, 0}; c.right = c.left + S(kCell); c.bottom = c.top + S(kCell);
                    if (v[n] == g_hover) { SetDCBrushColor(dc, RGB(60, 60, 72)); FillRect(dc, &c, brush); }
                    if (g_icons[v[n]].icon) DrawIconEx(dc, c.left + S(10), c.top + S(10), g_icons[v[n]].icon, S(20), S(20), 0, nullptr, DI_NORMAL);
                }
            }
            SelectObject(dc, old); EndPaint(h, &ps); return 0;
        }
        case WM_DESTROY: SetTray(false); UnregisterHotKey(h, 1); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int) {
    g_inst = inst;
    if (!wcsncmp(args, L"run \"", 5)) {
        std::wstring what = args + 5; if (!what.empty() && what.back() == L'"') what.pop_back();
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        std::wstring dir; const size_t slash = what.rfind(L'\\'); if (slash != std::wstring::npos && what.size() > 4 && !_wcsicmp(what.c_str() + what.size() - 4, L".bat")) dir = what.substr(0, slash);
        SHELLEXECUTEINFOW e = {sizeof(e)}; e.fMask = SEE_MASK_NOASYNC; e.lpFile = what.c_str(); e.lpDirectory = dir.empty() ? nullptr : dir.c_str(); e.nShow = SW_SHOWNORMAL;
        return ShellExecuteExW(&e) ? 0 : 1;  // Windows shows its own message on failure
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_open = RegisterWindowMessageW(L"MiniLauncherOpen"); g_quit = RegisterWindowMessageW(L"MiniLauncherQuit"); g_trayMsg = RegisterWindowMessageW(L"MiniLauncherTray");
    if (HWND other = FindWindowW(L"MiniLauncherBox", nullptr)) { AllowSetForegroundWindow(ASFW_ANY); const bool tray = !wcscmp(args, L"tray"); PostMessageW(other, tray ? g_trayMsg : wcscmp(args, L"quit") ? g_open : g_quit, tray, 0); return 0; }
    if (!wcscmp(args, L"quit")) return 0;
    WNDCLASSW c = {}; c.style = CS_DROPSHADOW | CS_DBLCLKS; c.lpfnWndProc = Proc; c.hInstance = inst; c.hCursor = LoadCursorW(nullptr, IDC_ARROW); c.lpszClassName = L"MiniLauncherBox"; RegisterClassW(&c);
    g_box = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, c.lpszClassName, L"Mini launcher", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 10, 10, nullptr, nullptr, inst, nullptr);
    if (!g_box) return 1;
    g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, g_box, nullptr, inst, nullptr);
    SendMessageW(g_edit, EM_SETLIMITTEXT, 255, 0); g_editProc = WNDPROC(SetWindowLongPtrW(g_edit, GWLP_WNDPROC, LONG_PTR(EditProc)));
    if (!RegisterHotKey(g_box, 1, MOD_ALT | MOD_NOREPEAT, VK_SPACE)) { MessageBoxW(nullptr, L"Alt+Space is already used by another program, so the launcher can't start.", L"Mini launcher", MB_OK | MB_ICONWARNING); return 1; }
    if (!wcscmp(args, L"tray")) SetTray(true);
    MSG m; while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
