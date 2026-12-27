// 三角洲游戏助手 v1.0  (作者: 770)
// 原生 Win32 C++ 单文件双功能：① 分辨率自动切换（原三角洲分辨率助手 v2.2）
//                            ② Alt 防卡（原三角洲 Alt 防卡助手 v1.0）
// 两个功能各有独立开关。配置在 %APPDATA%\DeltaGameHelper\config.ini，与原 DeltaResHelper 完全隔离。
// 编译: g++ -std=c++17 -O2 -municode -mwindows -DUNICODE -D_UNICODE -finput-charset=UTF-8 -static -s dgh.cpp app_res.o
//       -o DeltaGameHelper.exe -lcomctl32 -lole32 -luuid -lgdiplus -lgdi32 -luser32 -lshell32 -ladvapi32 -lshlwapi

#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <shlwapi.h>
#include <gdiplus.h>
#include <tlhelp32.h>

#include <string>
#include <vector>
#include <queue>
#include <set>
#include <map>
#include <sstream>
#include <algorithm>
#include <cwchar>
#include <cstdlib>
#include <climits>
#include <cstdio>

// ------------------------------------------------------------ 常量
static const wchar_t* kAppTitle = L"三角洲游戏助手";
static const wchar_t* kVersion = L"v1.7";
static const wchar_t* kAuthor = L"770";
static const wchar_t* kDouyinId = L"1241222599";
static const wchar_t* kDouyinUrl = L"https://www.douyin.com/user/MS4wLjABAAAAEDi9UFfOvhsPU7XgomAaxQYg3lCVqck1HQxJwzvCVQA";
// 只监控游戏主进程（v2.2 起回到 v2.0 的触发方式：启动器不算）
static const wchar_t* kDefaultProcess = L"DeltaForceClient-Win64-Shipping.exe";
// v2.1 用过的“启动器 + 引导 + 主进程”名单，仅用于迁移回单一主进程
static const wchar_t* kLauncherProcesses = L"delta_force_launcher.exe;DeltaForceClient.exe;DeltaForceClient-Win64-Shipping.exe";
static const wchar_t* kMainExeName = L"DeltaForceClient-Win64-Shipping.exe";
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunValue = L"DeltaGameHelper";

// 控件 ID
enum {
    IDC_TITLE = 1001, IDC_VER, IDC_LINK, IDC_DESC,
    IDC_CHK_ENABLE, IDC_GRP_DISPLAY, IDC_LBL_RES, IDC_COMBO_RES, IDC_LBL_HZ, IDC_COMBO_HZ, IDC_LBL_HZUNIT, IDC_CUR,
    IDC_GRP_GAME, IDC_GAME_LABEL, IDC_BTN_DETECT,
    IDC_CHK_AUTOSTART, IDC_STATUS, IDC_LOG, IDC_BTN_TEST, IDC_HINT, IDC_BTN_REWARD,
    IDC_GRP_ALT, IDC_CHK_ALT, IDC_ALT_COUNT, IDC_ALT_DESC, IDC_EDIT_ALT_DELAY,
    IDC_GRP_RES2, IDC_CHK_RES2, IDC_COMBO_RES2, IDC_COMBO_HZ2,
    IDC_BTN_CLEANUP,
    IDC_REWARD_CLOSE = 1101,
    IDM_TRAY_OPEN = 2001, IDM_TRAY_ENABLE, IDM_TRAY_ALT, IDM_TRAY_EXIT
};

#define WM_APP_TRAY (WM_APP + 10)
#define WM_APP_DETECT_DONE (WM_APP + 11)
#define TIMER_TICK 1
#define TIMER_TEST 2
#define TIMER_ALT 3

// ------------------------------------------------------------ 全局
static HINSTANCE g_hInst = nullptr;
static HWND g_hwnd = nullptr;
static HICON g_iconBig = nullptr, g_iconSmall = nullptr;
static HFONT g_font = nullptr, g_fontBold = nullptr, g_fontTitle = nullptr, g_fontSmall = nullptr, g_fontLog = nullptr, g_fontRewardTitle = nullptr;
static HBRUSH g_bgBrush = nullptr, g_whiteBrush = nullptr;
static COLORREF g_bgColor = RGB(245, 247, 250);
static int g_dpi = 96;

// 控件句柄
static HWND g_hChkEnable = nullptr;
static HWND g_hComboRes = nullptr, g_hComboHz = nullptr;
static HWND g_hCur = nullptr, g_hGameLabel = nullptr, g_hBtnDetect = nullptr;
static HWND g_hChkAutoStart = nullptr, g_hStatus = nullptr, g_hLog = nullptr, g_hBtnTest = nullptr;
static HWND g_hLink = nullptr, g_hTip = nullptr;
static HWND g_hChkAlt = nullptr, g_hAltCount = nullptr, g_hAltDelay = nullptr;
static HWND g_hChkRes2 = nullptr, g_hComboRes2 = nullptr, g_hComboHz2 = nullptr;
static std::wstring g_logFilePath;

// 界面状态
static COLORREF g_statusColor = RGB(90, 100, 110);
static COLORREF g_gameLabelColor = RGB(110, 120, 135);

// 自动切换失败气泡只弹一次（之后每 10 秒静默重试，直到成功）
static bool g_switchFailNotified = false;
static void Balloon(const wchar_t* title, const wchar_t* text, bool warn = false);

struct Config {
    bool first_run = false;
    bool enabled = false;                // 分辨率自动切换（默认不勾，用户自己开）
    bool alt_enabled = false;            // Alt 防卡（默认不勾，用户自己开）
    int alt_delay_ms = 2000;
    int alt_mode = 1;                    // 1 = 只补发 Alt 松开；2 = 补一次完整 Alt 按下+松开
    int width = 1920, height = 1080, hz = 60;
    bool after_fixed = false;            // 退出游戏后固定使用指定分辨率（否则恢复进入游戏前的分辨率）
    int after_w = 0, after_h = 0, after_hz = 0;
    std::wstring processes = kDefaultProcess;
    std::wstring game_dir, game_exe;
    int restore_delay = 1;
    bool switched = false;
    int normal_w = 0, normal_h = 0, normal_hz = 0;
};
static Config g_cfg;

struct Mode { int w, h, hz; };
static std::vector<Mode> g_modes;
static std::vector<std::pair<int, int>> g_resolutions;

// 状态机
static bool g_switched = false, g_normalValid = false;
static int g_normalW = 0, g_normalH = 0, g_normalHz = 0;
static ULONGLONG g_goneSince = 0;
static ULONGLONG g_lastFailAttempt = 0;
static bool g_testMode = false;
static int g_testW = 0, g_testH = 0, g_testHz = 0;
static bool g_detecting = false, g_pendingDetect = false;
static bool g_exiting = false, g_trayHintShown = false, g_trayAdded = false;
static HWND g_hReward = nullptr;

// Alt 防卡状态
static HHOOK g_altHook = nullptr;
static bool g_altDown = false;
static bool g_altComboUsed = false;
static ULONGLONG g_altPendingAt = 0;
static ULONGLONG g_altTapUpAt = 0;
static LONG g_altCount = 0;
static bool g_altGameRunning = false;
static bool g_altSendFailLogged = false;
static ULONGLONG g_altWaitSince = 0;   // 到期后因键盘不空闲 / 三角洲不在前台而等待的起点（0=没在等）
static ULONGLONG g_altIdleSince = 0;   // 最后一次看到“有其他键按着”的时刻（用于 30ms 空闲冷却）

static int S(int v) { return MulDiv(v, g_dpi, 96); }

// ------------------------------------------------------------ 字符串 / 文件工具
static std::wstring LowerW(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}
static std::wstring TrimW(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}
static bool StartsWithI(const std::wstring& s, const wchar_t* prefix) {
    std::wstring a = LowerW(s), b = LowerW(prefix);
    return a.size() >= b.size() && a.compare(0, b.size(), b) == 0;
}
static bool EndsWithI(const std::wstring& s, const wchar_t* suffix) {
    std::wstring a = LowerW(s), b = LowerW(suffix);
    return a.size() >= b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0;
}
static bool ContainsI(const std::wstring& s, const wchar_t* sub) {
    return LowerW(s).find(LowerW(sub)) != std::wstring::npos;
}
static std::vector<std::wstring> SplitLines(const std::wstring& s) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t c = s[i];
        if (c == L'\r') continue;
        if (c == L'\n') { out.push_back(cur); cur.clear(); }
        else cur.push_back(c);
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], n, nullptr, nullptr);
    return r;
}
static bool ReadAllBytes(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > 4 * 1024 * 1024) { CloseHandle(h); return false; }
    out.resize((size_t)sz.QuadPart);
    DWORD rd = 0;
    if (sz.QuadPart > 0) ReadFile(h, &out[0], (DWORD)sz.QuadPart, &rd, nullptr);
    CloseHandle(h);
    out.resize(rd);
    return true;
}
// 原子写：先写同目录 .tmp，落盘后再整体替换。避免写到一半断电/崩溃把 config.ini
// 截断，把 switched / normal_* 这类恢复信息一起弄丢。
static bool WriteAllBytes(const std::wstring& path, const std::string& data) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(h, data.data(), (DWORD)data.size(), &wr, nullptr);
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok || wr != data.size()) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}
static bool IsDir(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
static bool PathExists(const std::wstring& p) {
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}
static std::wstring FileNameOf(const std::wstring& p) {
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? p : p.substr(pos + 1);
}
static std::wstring DirNameOf(const std::wstring& p) {
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"" : p.substr(0, pos);
}
static std::wstring ExeDir() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    return DirNameOf(std::wstring(buf, n));
}

// ------------------------------------------------------------ 配置
static std::wstring ConfigDir() {
    wchar_t buf[MAX_PATH];
    if (SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, buf) != S_OK) return L"";
    return std::wstring(buf) + L"\\DeltaGameHelper";
}
static std::wstring ConfigPath() { return ConfigDir() + L"\\config.ini"; }

// 首次运行（本程序还没有 config.ini）：只读地取一次旧版分辨率助手的设置作为初值，
// 绝不修改旧助手(%APPDATA%\DeltaResHelper)的任何文件。旧配置不存在就保持默认。
static void ImportOldResSettings() {
    std::string raw;
    wchar_t buf[MAX_PATH];
    if (SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, buf) != S_OK) return;
    std::wstring oldPath = std::wstring(buf) + L"\\DeltaResHelper\\config.ini";
    if (!ReadAllBytes(oldPath, raw)) return;
    std::wstring all = Utf8ToWide(raw);
    for (auto& line : SplitLines(all)) {
        std::wstring l = TrimW(line);
        if (l.empty() || l[0] == L'#' || l[0] == L';') continue;
        size_t eq = l.find(L'=');
        if (eq == std::wstring::npos || eq == 0) continue;
        std::wstring k = LowerW(TrimW(l.substr(0, eq)));
        std::wstring v = TrimW(l.substr(eq + 1));
        // 注意：不导入 enabled —— 首次运行所有功能一律默认不勾，由用户自己决定
        if (k == L"width") g_cfg.width = _wtoi(v.c_str());
        else if (k == L"height") g_cfg.height = _wtoi(v.c_str());
        else if (k == L"hz") g_cfg.hz = _wtoi(v.c_str());
        else if (k == L"processes") { if (!v.empty()) g_cfg.processes = v; }
        else if (k == L"game_dir") g_cfg.game_dir = v;
        else if (k == L"game_exe") g_cfg.game_exe = v;
        else if (k == L"restore_delay") g_cfg.restore_delay = _wtoi(v.c_str());
    }
}

// 进程名列表（分号/逗号分隔）的工具函数
static std::vector<std::wstring> SplitNames(const std::wstring& s) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t c : s) {
        if (c == L';' || c == L',') {
            std::wstring t = TrimW(cur);
            if (!t.empty()) out.push_back(t);
            cur.clear();
        } else cur.push_back(c);
    }
    std::wstring t = TrimW(cur);
    if (!t.empty()) out.push_back(t);
    return out;
}
static void LoadConfig() {
    g_cfg = Config();
    std::string raw;
    if (!ReadAllBytes(ConfigPath(), raw)) { g_cfg.first_run = true; ImportOldResSettings(); }
    std::wstring all = Utf8ToWide(raw);
    for (auto& line : SplitLines(all)) {
        std::wstring l = TrimW(line);
        if (l.empty() || l[0] == L'#' || l[0] == L';') continue;
        size_t eq = l.find(L'=');
        if (eq == std::wstring::npos || eq == 0) continue;
        std::wstring k = LowerW(TrimW(l.substr(0, eq)));
        std::wstring v = TrimW(l.substr(eq + 1));
        if (k == L"enabled") g_cfg.enabled = (v == L"1" || LowerW(v) == L"true");
        else if (k == L"width") g_cfg.width = _wtoi(v.c_str());
        else if (k == L"height") g_cfg.height = _wtoi(v.c_str());
        else if (k == L"hz") g_cfg.hz = _wtoi(v.c_str());
        else if (k == L"processes") { if (!v.empty()) g_cfg.processes = v; }
        else if (k == L"game_dir") g_cfg.game_dir = v;
        else if (k == L"game_exe") g_cfg.game_exe = v;
        else if (k == L"restore_delay") g_cfg.restore_delay = _wtoi(v.c_str());
        else if (k == L"switched") g_cfg.switched = (v == L"1" || LowerW(v) == L"true");
        else if (k == L"normal_width") g_cfg.normal_w = _wtoi(v.c_str());
        else if (k == L"normal_height") g_cfg.normal_h = _wtoi(v.c_str());
        else if (k == L"normal_hz") g_cfg.normal_hz = _wtoi(v.c_str());
        else if (k == L"alt_enabled") g_cfg.alt_enabled = (v == L"1" || LowerW(v) == L"true");
        else if (k == L"alt_delay_ms") g_cfg.alt_delay_ms = _wtoi(v.c_str());
        else if (k == L"alt_mode") g_cfg.alt_mode = _wtoi(v.c_str());
        else if (k == L"after_fixed") g_cfg.after_fixed = (v == L"1" || LowerW(v) == L"true");
        else if (k == L"after_width") g_cfg.after_w = _wtoi(v.c_str());
        else if (k == L"after_height") g_cfg.after_h = _wtoi(v.c_str());
        else if (k == L"after_hz") g_cfg.after_hz = _wtoi(v.c_str());
    }
    // v2.1 → v2.2 迁移：触发方式回到只监控游戏主进程（去掉启动器/引导进程）
    if (LowerW(g_cfg.processes) == LowerW(kLauncherProcesses)) g_cfg.processes = kDefaultProcess;
    if (g_cfg.width < 640 || g_cfg.height < 480) { g_cfg.width = 1920; g_cfg.height = 1080; }
    if (g_cfg.hz < 30) g_cfg.hz = 60;
    if (g_cfg.restore_delay < 1) g_cfg.restore_delay = 1;
    if (g_cfg.processes.empty()) g_cfg.processes = kDefaultProcess;
    if (g_cfg.normal_w < 640 || g_cfg.normal_h < 480) { g_cfg.switched = false; g_cfg.normal_w = g_cfg.normal_h = g_cfg.normal_hz = 0; }
    if (g_cfg.alt_delay_ms < 20) g_cfg.alt_delay_ms = 20;
    if (g_cfg.alt_delay_ms > 5000) g_cfg.alt_delay_ms = 5000;
    if (g_cfg.alt_mode != 1 && g_cfg.alt_mode != 2) g_cfg.alt_mode = 1;
    if (g_cfg.after_w < 640 || g_cfg.after_h < 480) { g_cfg.after_w = 0; g_cfg.after_h = 0; g_cfg.after_hz = 0; }
}

static void SaveConfig() {
    std::wstring dir = ConfigDir();
    if (!dir.empty() && !IsDir(dir)) CreateDirectoryW(dir.c_str(), nullptr);
    std::wostringstream ss;
    ss << L"# DeltaGameHelper config - edit then restart the app\r\n";
    ss << L"enabled=" << (g_cfg.enabled ? 1 : 0) << L"\r\n";
    ss << L"alt_enabled=" << (g_cfg.alt_enabled ? 1 : 0) << L"\r\n";
    ss << L"alt_delay_ms=" << g_cfg.alt_delay_ms << L"\r\n";
    ss << L"alt_mode=" << g_cfg.alt_mode << L"\r\n";
    ss << L"width=" << g_cfg.width << L"\r\n";
    ss << L"height=" << g_cfg.height << L"\r\n";
    ss << L"hz=" << g_cfg.hz << L"\r\n";
    ss << L"after_fixed=" << (g_cfg.after_fixed ? 1 : 0) << L"\r\n";
    ss << L"after_width=" << g_cfg.after_w << L"\r\n";
    ss << L"after_height=" << g_cfg.after_h << L"\r\n";
    ss << L"after_hz=" << g_cfg.after_hz << L"\r\n";
    ss << L"processes=" << g_cfg.processes << L"\r\n";
    ss << L"game_dir=" << g_cfg.game_dir << L"\r\n";
    ss << L"game_exe=" << g_cfg.game_exe << L"\r\n";
    ss << L"restore_delay=" << g_cfg.restore_delay << L"\r\n";
    ss << L"switched=" << (g_cfg.switched ? 1 : 0) << L"\r\n";
    ss << L"normal_width=" << g_cfg.normal_w << L"\r\n";
    ss << L"normal_height=" << g_cfg.normal_h << L"\r\n";
    ss << L"normal_hz=" << g_cfg.normal_hz << L"\r\n";
    WriteAllBytes(ConfigPath(), WideToUtf8(ss.str()));
}

// ------------------------------------------------------------ 开机自启
static bool IsAutoStart() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    wchar_t buf[2048]; DWORD sz = sizeof(buf), type = 0;
    LONG r = RegQueryValueExW(k, kRunValue, nullptr, &type, (LPBYTE)buf, &sz);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return false;
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    return ContainsI(buf, exe);
}
static void SetAutoStart(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t exe[MAX_PATH * 2];
        GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
        std::wstring val = std::wstring(L"\"") + exe + L"\" --minimized";
        RegSetValueExW(k, kRunValue, 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, kRunValue);
    }
    RegCloseKey(k);
}

// ------------------------------------------------------------ 显示模式
static bool EnumModes(std::vector<Mode>& out) {
    out.clear();
    std::set<std::wstring> seen;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (int i = 0; EnumDisplaySettingsW(nullptr, i, &dm); i++) {
        if (dm.dmBitsPerPel != 32) continue;
        int w = (int)dm.dmPelsWidth, h = (int)dm.dmPelsHeight, hz = (int)dm.dmDisplayFrequency;
        if (w < 640 || h < 480 || hz < 30) continue;
        wchar_t key[40];
        swprintf(key, 40, L"%dx%d@%d", w, h, hz);
        if (!seen.insert(key).second) continue;
        out.push_back({ w, h, hz });
    }
    return !out.empty();
}
static bool GetCurrentMode(int& w, int& h, int& hz) {
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm)) return false;
    w = (int)dm.dmPelsWidth; h = (int)dm.dmPelsHeight; hz = (int)dm.dmDisplayFrequency;
    return w > 0 && h > 0;
}
static std::wstring ErrText(int code) {
    switch (code) {
        case 0: return L"成功";
        case 1: return L"需要重启才能生效";
        case -1: return L"显示驱动拒绝";
        case -2: return L"显示器不支持该模式";
        case -3: return L"写入注册表失败";
        case -4: return L"标志无效";
        case -5: return L"参数无效";
        case -6: return L"多屏配置不支持";
        default: return L"未知错误";
    }
}
static int ApplyMode(int w, int h, int hz) {
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    bool found = false;
    int bestDiff = INT_MAX;
    DEVMODEW best{};
    for (int i = 0; EnumDisplaySettingsW(nullptr, i, &dm); i++) {
        if ((int)dm.dmPelsWidth != w || (int)dm.dmPelsHeight != h) continue;
        if (dm.dmBitsPerPel != 32) continue;
        int f = (int)dm.dmDisplayFrequency;
        int diff = f >= hz ? f - hz : hz - f;
        if (diff < bestDiff) { bestDiff = diff; best = dm; found = true; }
        if (diff == 0) break;
    }
    if (!found) return -2;
    LONG r = ChangeDisplaySettingsExW(nullptr, &best, nullptr, CDS_TEST, nullptr);
    if (r != DISP_CHANGE_SUCCESSFUL) return (int)r;
    r = ChangeDisplaySettingsExW(nullptr, &best, nullptr, 0, nullptr);
    return (int)r;
}

// ------------------------------------------------------------ 界面辅助
static void Log(const std::wstring& msg);
static void SetStatus(const std::wstring& text, COLORREF color);

static void FillHz(int w, int h, int preferred, bool updateCfg) {
    std::vector<int> hzs;
    for (auto& m : g_modes) {
        if (m.w == w && m.h == h && std::find(hzs.begin(), hzs.end(), m.hz) == hzs.end()) hzs.push_back(m.hz);
    }
    std::sort(hzs.begin(), hzs.end());
    SendMessageW(g_hComboHz, CB_RESETCONTENT, 0, 0);
    if (hzs.empty()) return;
    int sel = 0;
    for (size_t i = 0; i < hzs.size(); i++) {
        wchar_t buf[16];
        swprintf(buf, 16, L"%d", hzs[i]);
        SendMessageW(g_hComboHz, CB_ADDSTRING, 0, (LPARAM)buf);
    }
    int idx = -1, idx60 = -1;
    for (size_t i = 0; i < hzs.size(); i++) {
        if (hzs[i] == preferred) idx = (int)i;
        if (hzs[i] == 60) idx60 = (int)i;
    }
    if (idx < 0) idx = (idx60 >= 0) ? idx60 : 0;
    SendMessageW(g_hComboHz, CB_SETCURSEL, (WPARAM)idx, 0);
    if (updateCfg) g_cfg.hz = hzs[idx];
}

static void LoadAfterCombos();
static void LoadModes() {
    EnumModes(g_modes);
    g_resolutions.clear();
    std::set<long long> seen;
    for (auto& m : g_modes) {
        long long k = (long long)m.w * 100000 + m.h;
        if (seen.insert(k).second) g_resolutions.push_back({ m.w, m.h });
    }
    std::sort(g_resolutions.begin(), g_resolutions.end(), [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
        long long aa = (long long)a.first * a.second, ab = (long long)b.first * b.second;
        if (aa != ab) return aa < ab;
        if (a.first != b.first) return a.first < b.first;
        return a.second < b.second;
    });
    SendMessageW(g_hComboRes, CB_RESETCONTENT, 0, 0);
    for (auto& r : g_resolutions) {
        std::wstring t = std::to_wstring(r.first) + L" \u00D7 " + std::to_wstring(r.second);
        SendMessageW(g_hComboRes, CB_ADDSTRING, 0, (LPARAM)t.c_str());
    }
    if (g_resolutions.empty()) { SetStatus(L"无法枚举显示器模式，自动切换不可用", RGB(200, 50, 50)); return; }

    int sel = -1;
    for (size_t i = 0; i < g_resolutions.size(); i++) {
        if (g_resolutions[i].first == g_cfg.width && g_resolutions[i].second == g_cfg.height) { sel = (int)i; break; }
    }
    if (sel < 0) {
        int cw, ch, chz;
        if (GetCurrentMode(cw, ch, chz)) {
            for (size_t i = 0; i < g_resolutions.size(); i++) {
                if (g_resolutions[i].first == cw && g_resolutions[i].second == ch) { sel = (int)i; break; }
            }
        }
    }
    if (sel < 0) {
        for (size_t i = 0; i < g_resolutions.size(); i++) {
            if (g_resolutions[i].first == 1920 && g_resolutions[i].second == 1080) { sel = (int)i; break; }
        }
    }
    if (sel < 0) sel = 0;
    SendMessageW(g_hComboRes, CB_SETCURSEL, (WPARAM)sel, 0);
    g_cfg.width = g_resolutions[sel].first;
    g_cfg.height = g_resolutions[sel].second;
    FillHz(g_cfg.width, g_cfg.height, g_cfg.hz, true);
    LoadAfterCombos();
    SaveConfig();
}

static void OnResolutionChanged() {
    int idx = (int)SendMessageW(g_hComboRes, CB_GETCURSEL, 0, 0);
    if (idx < 0 || idx >= (int)g_resolutions.size()) return;
    g_cfg.width = g_resolutions[idx].first;
    g_cfg.height = g_resolutions[idx].second;
    FillHz(g_cfg.width, g_cfg.height, g_cfg.hz, true);
    SaveConfig();
}
static void OnHzChanged() {
    int idx = (int)SendMessageW(g_hComboHz, CB_GETCURSEL, 0, 0);
    if (idx < 0) return;
    wchar_t buf[32] = { 0 };
    SendMessageW(g_hComboHz, CB_GETLBTEXT, (WPARAM)idx, (LPARAM)buf);
    g_cfg.hz = _wtoi(buf);
    SaveConfig();
}

// ---- 退出游戏后使用的分辨率（第二组下拉框）----
static void FillAfterHz(int w, int h, int preferred, bool updateCfg) {
    std::vector<int> hzs;
    for (auto& m : g_modes) {
        if (m.w == w && m.h == h && std::find(hzs.begin(), hzs.end(), m.hz) == hzs.end()) hzs.push_back(m.hz);
    }
    std::sort(hzs.begin(), hzs.end());
    SendMessageW(g_hComboHz2, CB_RESETCONTENT, 0, 0);
    if (hzs.empty()) return;
    for (size_t i = 0; i < hzs.size(); i++) {
        wchar_t buf[16];
        swprintf(buf, 16, L"%d", hzs[i]);
        SendMessageW(g_hComboHz2, CB_ADDSTRING, 0, (LPARAM)buf);
    }
    int idx = -1, idx60 = -1;
    for (size_t i = 0; i < hzs.size(); i++) {
        if (hzs[i] == preferred) idx = (int)i;
        if (hzs[i] == 60) idx60 = (int)i;
    }
    if (idx < 0) idx = (idx60 >= 0) ? idx60 : 0;
    SendMessageW(g_hComboHz2, CB_SETCURSEL, (WPARAM)idx, 0);
    if (updateCfg) g_cfg.after_hz = hzs[idx];
}

static void LoadAfterCombos() {
    if (!g_hComboRes2) return;
    SendMessageW(g_hComboRes2, CB_RESETCONTENT, 0, 0);
    for (auto& r : g_resolutions) {
        std::wstring t = std::to_wstring(r.first) + L" \u00D7 " + std::to_wstring(r.second);
        SendMessageW(g_hComboRes2, CB_ADDSTRING, 0, (LPARAM)t.c_str());
    }
    if (g_resolutions.empty()) return;
    if (g_cfg.after_w < 640 || g_cfg.after_h < 480) {
        int cw, ch, cz;
        if (GetCurrentMode(cw, ch, cz)) { g_cfg.after_w = cw; g_cfg.after_h = ch; g_cfg.after_hz = cz; }
    }
    int sel = -1;
    for (size_t i = 0; i < g_resolutions.size(); i++) {
        if (g_resolutions[i].first == g_cfg.after_w && g_resolutions[i].second == g_cfg.after_h) { sel = (int)i; break; }
    }
    if (sel < 0) {
        int cw, ch, cz;
        if (GetCurrentMode(cw, ch, cz)) {
            for (size_t i = 0; i < g_resolutions.size(); i++) {
                if (g_resolutions[i].first == cw && g_resolutions[i].second == ch) { sel = (int)i; break; }
            }
        }
    }
    if (sel < 0) sel = 0;
    SendMessageW(g_hComboRes2, CB_SETCURSEL, (WPARAM)sel, 0);
    g_cfg.after_w = g_resolutions[sel].first;
    g_cfg.after_h = g_resolutions[sel].second;
    FillAfterHz(g_cfg.after_w, g_cfg.after_h, g_cfg.after_hz, true);
}

static void OnAfterResChanged() {
    int idx = (int)SendMessageW(g_hComboRes2, CB_GETCURSEL, 0, 0);
    if (idx < 0 || idx >= (int)g_resolutions.size()) return;
    g_cfg.after_w = g_resolutions[idx].first;
    g_cfg.after_h = g_resolutions[idx].second;
    FillAfterHz(g_cfg.after_w, g_cfg.after_h, g_cfg.after_hz, true);
    SaveConfig();
}
static void OnAfterHzChanged() {
    int idx = (int)SendMessageW(g_hComboHz2, CB_GETCURSEL, 0, 0);
    if (idx < 0) return;
    wchar_t buf[32] = { 0 };
    SendMessageW(g_hComboHz2, CB_GETLBTEXT, (WPARAM)idx, (LPARAM)buf);
    g_cfg.after_hz = _wtoi(buf);
    SaveConfig();
}

static std::wstring ShortenPath(const std::wstring& p, int max) {
    if ((int)p.size() <= max) return p;
    int head = max / 2 - 2, tail = max - head - 3;
    if (head < 1) head = 1;
    if (tail < 1) tail = 1;
    return p.substr(0, head) + L"..." + p.substr(p.size() - tail);
}

static void UpdateGameLabel() {
    std::wstring exe = g_cfg.game_exe;
    bool exists = !exe.empty() && PathExists(exe);
    std::wstring text, tip;
    if (exists) {
        text = exe;
        g_gameLabelColor = RGB(30, 100, 60);
        tip = exe;
    } else if (!exe.empty()) {
        text = L"上次路径已失效：" + ShortenPath(exe, 46) + L"，请重新检测";
        g_gameLabelColor = RGB(190, 110, 0);
        tip = exe;
    } else {
        text = L"尚未检测，点右侧「自动检测并应用」";
        g_gameLabelColor = RGB(110, 120, 135);
        tip = text;
    }
    SetWindowTextW(g_hGameLabel, text.c_str());
    InvalidateRect(g_hGameLabel, nullptr, TRUE);
    if (g_hTip) {
        TOOLINFOW ti{};
        ti.cbSize = sizeof(ti);
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = g_hwnd;
        ti.uId = (UINT_PTR)g_hGameLabel;
        ti.lpszText = (LPWSTR)tip.c_str();
        SendMessageW(g_hTip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
    }
}

static void UpdateCurrentLabel() {
    int w, h, hz;
    if (!GetCurrentMode(w, h, hz)) return;
    wchar_t buf[64];
    swprintf(buf, 64, L"当前：%d\u00D7%d @ %dHz", w, h, hz);
    wchar_t old[128] = { 0 };
    GetWindowTextW(g_hCur, old, 128);
    if (wcscmp(old, buf) != 0) SetWindowTextW(g_hCur, buf);
}

static void EnsureOnScreen() {
    if (!g_hwnd || !IsWindowVisible(g_hwnd)) return;
    RECT wr;
    GetWindowRect(g_hwnd, &wr);
    HMONITOR mon = MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return;
    RECT wa = mi.rcWork;
    int w = wr.right - wr.left, h = wr.bottom - wr.top;
    int x = wr.left, y = wr.top;
    if (x + w > wa.right) x = wa.right - w;
    if (y + h > wa.bottom) y = wa.bottom - h;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;
    if (x != wr.left || y != wr.top) SetWindowPos(g_hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// ------------------------------------------------------------ 游戏检测
namespace GameDetector {

static bool NameLooksLikeGame(const std::wstring& name) {
    if (name.empty()) return false;
    std::wstring u = LowerW(name);
    if (u.find(L"delta force") != std::wstring::npos) return true;
    if (u.find(L"deltaforce") != std::wstring::npos) return true;
    if (name.find(L"三角洲") != std::wstring::npos) return true;
    return false;
}
static bool IsMainExeName(const std::wstring& fn) {
    if (LowerW(fn) == LowerW(kMainExeName)) return true;
    return ContainsI(fn, L"DeltaForce") && EndsWithI(fn, L"Shipping.exe");
}

static std::wstring FindMainExe(const std::wstring& root, int maxDepth) {
    if (!IsDir(root)) return L"";
    std::queue<std::pair<std::wstring, int>> q;
    q.push({ root, 0 });
    int visited = 0;
    while (!q.empty() && visited < 1500) {
        auto cur = q.front(); q.pop(); visited++;
        WIN32_FIND_DATAW fd;
        std::wstring pat = cur.first + L"\\*.exe";
        HANDLE h = FindFirstFileW(pat.c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && IsMainExeName(fd.cFileName)) {
                    std::wstring res = cur.first + L"\\" + fd.cFileName;
                    FindClose(h);
                    return res;
                }
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        if (cur.second >= maxDepth) continue;
        std::wstring pat2 = cur.first + L"\\*";
        h = FindFirstFileW(pat2.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            std::wstring nm = LowerW(fd.cFileName);
            if (nm == L"logs" || nm == L"log" || nm == L"saved" || nm == L"save" || nm == L"cache" || nm == L"crashreports" || nm == L"temp" || nm == L"tmp") continue;
            q.push({ cur.first + L"\\" + fd.cFileName, cur.second + 1 });
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return L"";
}

static std::wstring SearchChildren(const std::wstring& dir, int depth) {
    if (!IsDir(dir)) return L"";
    WIN32_FIND_DATAW fd;
    std::wstring pat = dir + L"\\*";
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return L"";
    std::wstring res;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (!NameLooksLikeGame(fd.cFileName)) continue;
        res = FindMainExe(dir + L"\\" + fd.cFileName, depth);
        if (!res.empty()) break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return res;
}

static std::wstring CleanPath(std::wstring s) {
    s = TrimW(s);
    if (s.empty()) return L"";
    if (s.find(L'%') != std::wstring::npos) {
        wchar_t tmp[2048];
        DWORD n = ExpandEnvironmentStringsW(s.c_str(), tmp, 2048);
        if (n > 0 && n < 2048) s = tmp;
    }
    s = TrimW(s);
    if (s.empty()) return L"";
    if (s[0] == L'"') {
        size_t q = s.find(L'"', 1);
        if (q != std::wstring::npos && q > 1) s = s.substr(1, q - 1);
    } else {
        std::wstring u = LowerW(s);
        size_t exe = u.find(L".exe");
        if (exe != std::wstring::npos && exe > 0) s = s.substr(0, exe + 4);
    }
    return TrimW(s);
}

static bool DirMayContainGame(const std::wstring& dir) {
    std::wstring u = LowerW(dir);
    if (u.find(L"\\windows") != std::wstring::npos) return false;
    if (NameLooksLikeGame(FileNameOf(dir))) return true;
    if (u.find(L"wegame") != std::wstring::npos) return true;
    if (u.find(L"steam") != std::wstring::npos) return true;
    if (u.find(L"tencent") != std::wstring::npos) return true;
    if (u.find(L"launcher") != std::wstring::npos) return true;
    if (dir.find(L"游戏") != std::wstring::npos) return true;
    if (u.find(L"game") != std::wstring::npos) return true;
    return false;
}

static std::wstring FromTarget(const std::wstring& target) {
    if (target.empty()) return L"";
    std::wstring t = TrimW(target);
    if (t.size() >= 2 && t.front() == L'"' && t.back() == L'"') t = t.substr(1, t.size() - 2);
    if (PathExists(t) && !IsDir(t) && IsMainExeName(FileNameOf(t))) return t;
    std::wstring dir;
    if (IsDir(t)) dir = t;
    else dir = DirNameOf(t);
    for (int i = 0; i < 3 && !dir.empty(); i++) {
        if (IsDir(dir) && DirMayContainGame(dir)) {
            std::wstring exe = FindMainExe(dir, 6);
            if (!exe.empty()) return exe;
        }
        std::wstring parent = DirNameOf(dir);
        if (parent.empty() || parent == dir) break;
        dir = parent;
    }
    return L"";
}

static std::wstring FromRunningProcesses() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return L"";
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    std::wstring res;
    if (Process32FirstW(snap, &pe)) {
        do {
            std::wstring nm = pe.szExeFile;
            if (!ContainsI(nm, L"DeltaForce") || !ContainsI(nm, L"Shipping")) continue;
            HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!hp) continue;
            wchar_t path[MAX_PATH * 2];
            DWORD sz = MAX_PATH * 2;
            if (QueryFullProcessImageNameW(hp, 0, path, &sz)) {
                std::wstring p(path, sz);
                if (PathExists(p)) { res = p; CloseHandle(hp); break; }
            }
            CloseHandle(hp);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return res;
}

static std::wstring ReadLnkTarget(const std::wstring& lnk) {
    std::wstring res;
    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&psl))) return res;
    IPersistFile* ppf = nullptr;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf))) {
        if (SUCCEEDED(ppf->Load(lnk.c_str(), STGM_READ))) {
            wchar_t buf[MAX_PATH * 2];
            if (SUCCEEDED(psl->GetPath(buf, MAX_PATH * 2, nullptr, 0))) res = buf;
        }
        ppf->Release();
    }
    psl->Release();
    return res;
}

static std::wstring FromShortcuts() {
    std::vector<std::wstring> dirs;
    wchar_t buf[MAX_PATH];
    if (SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, buf) == S_OK) dirs.push_back(buf);
    if (SHGetFolderPathW(nullptr, CSIDL_COMMON_DESKTOPDIRECTORY, nullptr, 0, buf) == S_OK) dirs.push_back(buf);
    if (SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, buf) == S_OK) dirs.push_back(buf);

    for (auto& dir : dirs) {
        std::queue<std::pair<std::wstring, int>> q;
        q.push({ dir, 0 });
        int visited = 0;
        while (!q.empty() && visited++ < 500) {
            auto cur = q.front(); q.pop();
            WIN32_FIND_DATAW fd;
            std::wstring pat = cur.first + L"\\*.lnk";
            HANDLE h = FindFirstFileW(pat.c_str(), &fd);
            std::wstring found;
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    std::wstring nm = fd.cFileName;
                    if (!ContainsI(nm, L"三角洲") && !ContainsI(nm, L"delta")) continue;
                    std::wstring target = ReadLnkTarget(cur.first + L"\\" + nm);
                    found = FromTarget(target);
                    if (!found.empty()) break;
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            if (!found.empty()) return found;
            if (cur.second < 2) {
                std::wstring pat2 = cur.first + L"\\*";
                h = FindFirstFileW(pat2.c_str(), &fd);
                if (h != INVALID_HANDLE_VALUE) {
                    do {
                        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
                        q.push({ cur.first + L"\\" + fd.cFileName, cur.second + 1 });
                    } while (FindNextFileW(h, &fd));
                    FindClose(h);
                }
            }
        }
    }
    return L"";
}

static std::wstring FromRegistry() {
    HKEY hives[2] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE };
    const wchar_t* subs[2] = { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall" };
    for (int hi = 0; hi < 2; hi++) {
        for (int si = 0; si < 2; si++) {
            HKEY root;
            if (RegOpenKeyExW(hives[hi], subs[si], 0, KEY_READ, &root) != ERROR_SUCCESS) continue;
            for (DWORD idx = 0;; idx++) {
                wchar_t name[512];
                DWORD nlen = 512;
                if (RegEnumKeyExW(root, idx, name, &nlen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
                HKEY k;
                if (RegOpenKeyExW(root, name, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
                wchar_t dn[512];
                DWORD dnSz = sizeof(dn), dnType = 0;
                bool hit = false;
                if (RegQueryValueExW(k, L"DisplayName", nullptr, &dnType, (LPBYTE)dn, &dnSz) == ERROR_SUCCESS && (dnType == REG_SZ || dnType == REG_EXPAND_SZ)) {
                    if (NameLooksLikeGame(dn)) {
                        const wchar_t* vals[3] = { L"InstallLocation", L"DisplayIcon", L"UninstallString" };
                        for (int vi = 0; vi < 3 && !hit; vi++) {
                            wchar_t val[1024];
                            DWORD vsz = sizeof(val), vt = 0;
                            if (RegQueryValueExW(k, vals[vi], nullptr, &vt, (LPBYTE)val, &vsz) == ERROR_SUCCESS && (vt == REG_SZ || vt == REG_EXPAND_SZ)) {
                                std::wstring cleaned = CleanPath(val);
                                std::wstring exe = FromTarget(cleaned);
                                if (!exe.empty()) { RegCloseKey(k); RegCloseKey(root); return exe; }
                            }
                        }
                    }
                }
                RegCloseKey(k);
                (void)hit;
            }
            RegCloseKey(root);
        }
    }
    return L"";
}

static std::wstring FromDisk() {
    static const wchar_t* containers[] = {
        L"游戏", L"Games", L"WeGameApps", L"WeGame\\rail_apps",
        L"SteamLibrary\\steamapps\\common", L"Steam\\steamapps\\common",
        L"Program Files\\Tencent", L"Program Files (x86)\\Tencent",
        L"Program Files\\WeGameApps", L"Program Files (x86)\\WeGameApps",
        L"Program Files\\WeGame\\rail_apps", L"Program Files (x86)\\WeGame\\rail_apps",
        L"Program Files (x86)\\Steam\\steamapps\\common", L"Program Files\\Steam\\steamapps\\common"
    };
    wchar_t drives[512];
    DWORD n = GetLogicalDriveStringsW(512, drives);
    for (wchar_t* p = drives; p < drives + n; p += wcslen(p) + 1) {
        UINT dt = GetDriveTypeW(p);
        if (dt != DRIVE_FIXED && dt != DRIVE_REMOVABLE) continue;
        std::wstring root = p;
        std::wstring hit = SearchChildren(root, 7);
        if (!hit.empty()) return hit;
        for (auto c : containers) {
            std::wstring dir = root + c;
            if (!IsDir(dir)) continue;
            hit = SearchChildren(dir, 7);
            if (!hit.empty()) return hit;
        }
    }

    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t steam[MAX_PATH * 2];
        DWORD sz = sizeof(steam), type = 0;
        if (RegQueryValueExW(k, L"SteamPath", nullptr, &type, (LPBYTE)steam, &sz) == ERROR_SUCCESS) {
            std::vector<std::wstring> libs;
            libs.push_back(steam);
            std::string raw;
            if (ReadAllBytes(std::wstring(steam) + L"\\steamapps\\libraryfolders.vdf", raw)) {
                for (auto& line : SplitLines(Utf8ToWide(raw))) {
                    std::wstring l = TrimW(line);
                    if (!StartsWithI(l, L"\"path\"")) continue;
                    size_t p1 = l.find(L'"', 1);
                    size_t p2 = l.find(L'"', p1 + 1);
                    size_t p3 = l.find(L'"', p2 + 1);
                    size_t p4 = l.find(L'"', p3 + 1);
                    if (p3 == std::wstring::npos || p4 == std::wstring::npos) continue;
                    std::wstring v = l.substr(p3 + 1, p4 - p3 - 1);
                    std::wstring v2;
                    for (size_t i = 0; i < v.size(); i++) {
                        if (v[i] == L'\\' && i + 1 < v.size() && v[i + 1] == L'\\') continue;
                        v2.push_back(v[i]);
                    }
                    if (!v2.empty()) libs.push_back(v2);
                }
            }
            for (auto& lib : libs) {
                std::wstring common = lib + L"\\steamapps\\common";
                if (!IsDir(common)) continue;
                std::wstring hit = SearchChildren(common, 7);
                if (!hit.empty()) { RegCloseKey(k); return hit; }
            }
        }
        RegCloseKey(k);
    }
    return L"";
}

static std::wstring Detect(const std::wstring& hintExe) {
    if (!hintExe.empty() && PathExists(hintExe)) return hintExe;
    std::wstring r = FromRunningProcesses();
    if (!r.empty()) return r;
    r = FromShortcuts();
    if (!r.empty()) return r;
    r = FromRegistry();
    if (!r.empty()) return r;
    r = FromDisk();
    if (!r.empty()) return r;
    return L"";
}

} // namespace GameDetector

// ------------------------------------------------------------ 运行状态
static bool IsGameRunning() {
    // 只看名单里的进程（默认只有游戏主进程 DeltaForceClient-Win64-Shipping.exe），
    // 不做其它路径/启动器判断（v2.2 回到 v2.0 的触发方式）
    std::vector<std::wstring> names = SplitNames(g_cfg.processes);
    if (names.empty()) names = SplitNames(kDefaultProcess);

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool running = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            for (auto& n : names) {
                std::wstring fn = FileNameOf(n);
                if (!fn.empty() && LowerW(fn) == LowerW(pe.szExeFile)) { running = true; break; }
            }
            if (running) break;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return running;
}

static void PersistNormal() {
    g_cfg.switched = true;
    g_cfg.normal_w = g_normalW;
    g_cfg.normal_h = g_normalH;
    g_cfg.normal_hz = g_normalHz;
    SaveConfig();
}

static void RestoreNormal(const std::wstring& reason) {
    if (g_normalValid) {
        int tw = g_normalW, th = g_normalH, tz = g_normalHz;
        if (g_cfg.after_fixed && g_cfg.after_w >= 640 && g_cfg.after_h >= 480) {
            tw = g_cfg.after_w; th = g_cfg.after_h; tz = g_cfg.after_hz;
        }
        int r = ApplyMode(tw, th, tz);
        std::wostringstream ss;
        if (r == 0) {
            g_switchFailNotified = false;
            ss << reason << L"：已恢复 " << tw << L"\u00D7" << th << L"@" << tz;
            Log(ss.str());
            EnsureOnScreen();
        } else {
            ss << reason << L"：恢复 " << tw << L"\u00D7" << th << L"@" << tz << L" 失败（错误码 " << r << L"：" << ErrText(r) << L"），请在 Windows 显示设置里手动改回";
            Log(ss.str());
            if (!g_exiting) {
                std::wstring tip = std::wstring(L"恢复 ") + std::to_wstring(tw) + L"\u00D7" + std::to_wstring(th) +
                    L" 失败：" + ErrText(r) + L"。请在 Windows 显示设置里手动改回。";
                Balloon(kAppTitle, tip.c_str(), true);
            }
        }
    }
    g_switched = false;
    g_normalValid = false;
    g_goneSince = 0;
    g_lastFailAttempt = 0;
    g_cfg.switched = false;
    g_cfg.normal_w = 0; g_cfg.normal_h = 0; g_cfg.normal_hz = 0;
    SaveConfig();
    UpdateCurrentLabel();
    SetStatus(L"已恢复分辨率 · 等待三角洲启动…", RGB(90, 100, 110));
}

static void Tick() {
    if (g_testMode) { g_altGameRunning = IsGameRunning(); return; }
    UpdateCurrentLabel();
    bool running = IsGameRunning();
    g_altGameRunning = running;
    if (running) g_goneSince = 0;

    if (!g_cfg.enabled) {
        if (g_switched) RestoreNormal(L"已停用自动切换");
        SetStatus(running ? L"已停用 · 三角洲正在运行（不会改分辨率）" : L"已停用 · 不会自动改分辨率", RGB(150, 150, 150));
        return;
    }

    if (!g_switched) {
        if (running) {
            ULONGLONG now = GetTickCount64();
            if (g_lastFailAttempt != 0 && now - g_lastFailAttempt < 10000) return;
            if (!g_normalValid) {
                int cw, ch, cz;
                if (GetCurrentMode(cw, ch, cz)) { g_normalW = cw; g_normalH = ch; g_normalHz = cz; g_normalValid = true; }
            }
            if (!g_normalValid) { SetStatus(L"无法读取当前分辨率，暂不能切换", RGB(200, 50, 50)); return; }
            int r = ApplyMode(g_cfg.width, g_cfg.height, g_cfg.hz);
            std::wostringstream ss;
            if (r == 0) {
                g_lastFailAttempt = 0;
                g_switchFailNotified = false;
                g_switched = true;
                PersistNormal();
                if (g_normalW == g_cfg.width && g_normalH == g_cfg.height)
                    ss << L"检测到三角洲启动：当前已经是目标分辨率 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz << L"，无需切换";
                else
                    ss << L"检测到三角洲启动：" << g_normalW << L"\u00D7" << g_normalH << L"@" << g_normalHz << L" \u2192 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz;
                Log(ss.str());
                EnsureOnScreen();
                std::wostringstream st;
                st << L"三角洲运行中 · 已切换为 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz << L"（完全退出后恢复）";
                SetStatus(st.str(), RGB(0, 140, 70));
            } else {
                g_lastFailAttempt = now;
                ss << L"切换到 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz << L" 失败（错误码 " << r << L"：" << ErrText(r) << L"），10 秒后重试";
                Log(ss.str());
                SetStatus(L"切换到目标分辨率失败，10 秒后重试（详见日志）", RGB(200, 50, 50));
                if (!g_switchFailNotified) {
                    g_switchFailNotified = true;
                    std::wstring tip = std::wstring(L"切换到 ") + std::to_wstring(g_cfg.width) + L"\u00D7" + std::to_wstring(g_cfg.height) +
                        L"@" + std::to_wstring(g_cfg.hz) + L"Hz 失败：" + ErrText(r) + L"。10 秒后自动重试，详见日志。";
                    Balloon(kAppTitle, tip.c_str(), true);
                }
            }
        } else {
            SetStatus(L"已启用 · 等待三角洲启动…", RGB(90, 100, 110));
        }
        return;
    }

    if (running) {
        std::wostringstream st;
        st << L"三角洲运行中 · 已切换为 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz << L"（完全退出后恢复）";
        SetStatus(st.str(), RGB(0, 140, 70));
    } else {
        ULONGLONG now = GetTickCount64();
        if (g_goneSince == 0) g_goneSince = now;
        double elapsed = (double)(now - g_goneSince) / 1000.0;
        if (elapsed >= g_cfg.restore_delay) {
            RestoreNormal(L"三角洲已完全退出");
        } else {
            int remain = (int)(g_cfg.restore_delay - elapsed);
            if ((double)remain < (g_cfg.restore_delay - elapsed)) remain++;
            std::wostringstream ss;
            ss << L"三角洲已退出 · " << remain << L" 秒后恢复原分辨率（期间重新启动则不恢复）";
            SetStatus(ss.str(), RGB(200, 110, 0));
        }
    }
}

static void ApplyEnabled(bool v) {
    if (g_cfg.enabled == v) return;
    g_cfg.enabled = v;
    SaveConfig();
    SendMessageW(g_hChkEnable, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
    if (!v) {
        if (g_switched) RestoreNormal(L"已停用自动切换");
        SetStatus(L"已停用 · 不会自动改分辨率", RGB(150, 150, 150));
        Log(L"已停用自动切换。");
    } else {
        g_goneSince = 0;
        g_lastFailAttempt = 0;
        SetStatus(L"已启用 · 等待三角洲启动…", RGB(90, 100, 110));
        Log(L"已启用自动切换。");
    }
}

// ------------------------------------------------------------ Alt 防卡（合并自 DeltaAltGuard）
// 除 Alt 与鼠标键外，是否还有键按着：有就等它们松开再补发，避免补发时和按着的键（如 F）变成组合键。
static bool AnyOtherKeyDown() {
    for (int vk = 0x08; vk <= 0xFE; vk++) {
        if (vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU) continue;
        if (vk >= VK_LBUTTON && vk <= VK_XBUTTON2) continue;
        if (GetAsyncKeyState(vk) & 0x8000) return true;
    }
    return false;
}

// 当前前台窗口是不是三角洲（进程名在监控名单里）
static bool ForegroundIsGame() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (!pid) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    wchar_t path[MAX_PATH * 2];
    DWORD sz = MAX_PATH * 2;
    bool ok = QueryFullProcessImageNameW(h, 0, path, &sz) != 0;
    CloseHandle(h);
    if (!ok) return false;
    std::wstring fn = LowerW(FileNameOf(std::wstring(path, sz)));
    std::vector<std::wstring> names = SplitNames(g_cfg.processes);
    if (names.empty()) names = SplitNames(kDefaultProcess);
    for (auto& n : names) {
        if (LowerW(FileNameOf(n)) == fn) return true;
    }
    return false;
}

static bool SendAltEvent(bool down) {
    INPUT in;
    ZeroMemory(&in, sizeof(in));
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = VK_LMENU;
    in.ki.wScan = (WORD)MapVirtualKeyW(VK_LMENU, MAPVK_VK_TO_VSC);
    in.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    return SendInput(1, &in, sizeof(in)) == 1;
}

static LRESULT CALLBACK AltHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        if (!g_cfg.alt_enabled || !g_altGameRunning) {
            g_altDown = false;
            g_altComboUsed = false;
            g_altPendingAt = 0;
            g_altWaitSince = 0;
            g_altIdleSince = 0;
        } else {
            KBDLLHOOKSTRUCT* k = (KBDLLHOOKSTRUCT*)lParam;
            bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
            bool isUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
            bool isAlt = (k->vkCode == VK_LMENU || k->vkCode == 0x12);
            if (isAlt) {
                if (isDown) {
                    g_altDown = true;
                    g_altPendingAt = 0;
                    g_altWaitSince = 0;
                    g_altIdleSince = 0;
                } else if (isUp && g_altDown) {
                    g_altDown = false;
                    if (g_altComboUsed) {
                        g_altComboUsed = false;
                        g_altPendingAt = GetTickCount64() + (ULONGLONG)g_cfg.alt_delay_ms;
                        g_altWaitSince = 0;
                        g_altIdleSince = 0;
                    }
                }
            } else {
                // Alt + 任意键：按住 Alt 期间按下任何其它键都算（不限于 D / F）
                if (isDown && g_altDown) g_altComboUsed = true;
            }
        }
    }
    return CallNextHookEx(g_altHook, nCode, wParam, lParam);
}

// ---- 补发延迟（界面输入，单位秒，支持小数）----
static void FormatDelaySec(int ms, wchar_t* out) {
    swprintf(out, 32, L"%g", (double)ms / 1000.0);
}

static bool ParseDelaySeconds(const wchar_t* text, int& msOut) {
    std::wstring s = TrimW(text);
    for (size_t i = 0; i < s.size(); i++) if (s[i] == L',') s[i] = L'.';
    if (s.empty()) return false;
    wchar_t* endp = nullptr;
    double sec = wcstod(s.c_str(), &endp);
    if (endp == s.c_str() || *endp != 0) return false;
    if (sec < 0.02 || sec > 5.0) return false;
    int ms = (int)(sec * 1000.0 + 0.5);
    if (ms < 20) ms = 20;
    if (ms > 5000) ms = 5000;
    msOut = ms;
    return true;
}

static void ApplyDelayMs(int ms) {
    if (ms == g_cfg.alt_delay_ms) return;
    g_cfg.alt_delay_ms = ms;
    SaveConfig();
    wchar_t d[32], lg[96];
    FormatDelaySec(ms, d);
    swprintf(lg, 96, L"Alt 防卡延迟已设为 %ls 秒。", d);
    Log(lg);
}

static void OnAltDelayChanged() {
    if (!g_hAltDelay) return;
    wchar_t buf[64] = { 0 };
    GetWindowTextW(g_hAltDelay, buf, 64);
    int ms = 0;
    if (!ParseDelaySeconds(buf, ms)) return;   // 还在输入中（如 "0."），先不处理
    ApplyDelayMs(ms);
}

static void OnAltDelayKillFocus() {
    if (!g_hAltDelay) return;
    wchar_t buf[64] = { 0 };
    GetWindowTextW(g_hAltDelay, buf, 64);
    int ms = 0;
    if (ParseDelaySeconds(buf, ms)) ApplyDelayMs(ms);
    wchar_t d[32];
    FormatDelaySec(g_cfg.alt_delay_ms, d);
    SetWindowTextW(g_hAltDelay, d);
}

static void UpdateAltCountLabel() {
    if (!g_hAltCount) return;
    wchar_t buf[128];
    swprintf(buf, 128, L"已帮你复位 Alt：%ld 次", g_altCount);
    SetWindowTextW(g_hAltCount, buf);
}

static void ApplyAltEnabled(bool v) {
    if (g_cfg.alt_enabled == v) return;
    g_cfg.alt_enabled = v;
    g_altPendingAt = 0;
    g_altDown = false;
    g_altComboUsed = false;
    g_altWaitSince = 0;
    g_altIdleSince = 0;
    if (!v && g_altTapUpAt) { g_altTapUpAt = 0; SendAltEvent(false); }
    SaveConfig();
    if (g_hChkAlt) SendMessageW(g_hChkAlt, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
    Log(v ? L"已启用 Alt 防卡。" : L"已停用 Alt 防卡。");
}

// 由 10ms 定时器驱动：到点补发 Alt 松开（mode=2 时补一次完整 Alt 按下+松开）。
// 补发前要满足：Alt 没被按着、没有其它键按着（连续 30ms 空闲）、三角洲在前台；
// 不满足就等，最多等 5 秒，超时放弃本次（下次松开 Alt 会重新触发）。
static void AltTick() {
    ULONGLONG now = GetTickCount64();
    if (g_altPendingAt && now >= g_altPendingAt) {
        if (!g_cfg.alt_enabled || !g_altGameRunning || g_altDown ||
            (GetAsyncKeyState(VK_MENU) & 0x8000) != 0) {
            // Alt 又被按下 / 功能关闭 / 游戏退出：放弃本轮
            g_altPendingAt = 0;
            g_altWaitSince = 0;
            g_altIdleSince = 0;
        } else {
            bool otherKeyDown = AnyOtherKeyDown();
            if (otherKeyDown) g_altIdleSince = now;
            bool idleEnough = (g_altIdleSince == 0) || (now - g_altIdleSince >= 30);
            bool gameForeground = ForegroundIsGame();
            if (otherKeyDown || !idleEnough || !gameForeground) {
                // 先别补，保持 pending，下个 tick 再看
                if (g_altWaitSince == 0) g_altWaitSince = now;
                if (now - g_altWaitSince >= 5000) {
                    g_altPendingAt = 0;
                    g_altWaitSince = 0;
                    g_altIdleSince = 0;
                    Log(L"Alt 防卡：等了 5 秒键盘仍未空闲或三角洲不在前台，放弃本次补发。");
                }
            } else {
                g_altPendingAt = 0;
                g_altWaitSince = 0;
                g_altIdleSince = 0;
                bool ok;
                if (g_cfg.alt_mode == 2) {
                    ok = SendAltEvent(true);
                    g_altTapUpAt = now + 30;
                } else {
                    ok = SendAltEvent(false);
                }
                if (!ok) {
                    if (!g_altSendFailLogged) {
                        g_altSendFailLogged = true;
                        Log(L"Alt 防卡：补发失败，系统拦截了输入注入，请以管理员身份运行本程序。");
                    }
                } else {
                    g_altCount++;
                    wchar_t buf[96];
                    swprintf(buf, 96, L"Alt 防卡：补发 Alt 松开（第 %ld 次）", g_altCount);
                    Log(buf);
                    UpdateAltCountLabel();
                }
            }
        }
    }
    if (g_altTapUpAt && now >= g_altTapUpAt) {
        g_altTapUpAt = 0;
        SendAltEvent(false);
    }
}

static bool OldResHelperRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"DeltaResHelper.exe") == 0) { found = true; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

// ------------------------------------------------------------ 日志 / 状态
static void Log(const std::wstring& msg) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t ts[32];
    swprintf(ts, 32, L"[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
    std::wstring line = std::wstring(ts) + msg + L"\r\n";
    if (!g_logFilePath.empty()) {
        FILE* f = _wfopen(g_logFilePath.c_str(), L"ab");
        if (f) {
            std::string u = WideToUtf8(line);
            fwrite(u.data(), 1, u.size(), f);
            fclose(f);
        }
    }
    if (!g_hLog) return;
    int len = GetWindowTextLengthW(g_hLog);
    if (len > 60000) { SetWindowTextW(g_hLog, L""); len = 0; }
    SendMessageW(g_hLog, EM_SETREADONLY, FALSE, 0);
    SendMessageW(g_hLog, EM_SETSEL, (WPARAM)len, (LPARAM)len);
    SendMessageW(g_hLog, EM_REPLACESEL, FALSE, (LPARAM)line.c_str());
    SendMessageW(g_hLog, EM_SCROLLCARET, 0, 0);
    SendMessageW(g_hLog, EM_SETREADONLY, TRUE, 0);
}

static void SetStatus(const std::wstring& text, COLORREF color) {
    g_statusColor = color;
    std::wstring full = L"状态：" + text;
    wchar_t old[512] = { 0 };
    if (g_hStatus) GetWindowTextW(g_hStatus, old, 512);
    if (wcscmp(old, full.c_str()) != 0) SetWindowTextW(g_hStatus, full.c_str());
    if (g_hStatus) InvalidateRect(g_hStatus, nullptr, TRUE);
}

// ------------------------------------------------------------ 检测线程
static DWORD WINAPI DetectThreadProc(LPVOID) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::wstring* res = new std::wstring();
    try { *res = GameDetector::Detect(g_cfg.game_exe); } catch (...) {}
    CoUninitialize();
    PostMessageW(g_hwnd, WM_APP_DETECT_DONE, 0, (LPARAM)res);
    return 0;
}

static void OnDetectFinished(const std::wstring& exe) {
    g_detecting = false;
    EnableWindow(g_hBtnDetect, TRUE);
    SetWindowTextW(g_hBtnDetect, L"自动检测并应用");
    if (!exe.empty() && PathExists(exe)) {
        bool changed = LowerW(g_cfg.game_exe) != LowerW(exe);
        g_cfg.game_exe = exe;
        g_cfg.game_dir = DirNameOf(exe);
        g_cfg.processes = FileNameOf(exe);
        SaveConfig();
        g_lastFailAttempt = 0;
        UpdateGameLabel();
        Log(L"检测到游戏主程序：" + exe + (changed ? L"（已应用）" : L"（已是最新）"));
    } else {
        SetStatus(L"未检测到游戏位置（不影响按进程名自动切换）", RGB(200, 110, 0));
        Log(L"未检测到三角洲：可先启动一次游戏再点「自动检测并应用」；不检测也能按进程名自动识别。");
    }
}

static void StartDetect() {
    if (g_detecting) return;
    g_detecting = true;
    EnableWindow(g_hBtnDetect, FALSE);
    SetWindowTextW(g_hBtnDetect, L"检测中…");
    Log(L"正在检测三角洲游戏位置…");
    HANDLE th = CreateThread(nullptr, 0, DetectThreadProc, nullptr, 0, nullptr);
    if (th) CloseHandle(th);
    else { g_detecting = false; EnableWindow(g_hBtnDetect, TRUE); SetWindowTextW(g_hBtnDetect, L"自动检测并应用"); }
}

// ------------------------------------------------------------ 测试按钮
static void OnTestDone() {
    KillTimer(g_hwnd, TIMER_TEST);
    int r = ApplyMode(g_testW, g_testH, g_testHz);
    std::wostringstream ss;
    if (r == 0) {
        ss << L"测试结束：已恢复 " << g_testW << L"\u00D7" << g_testH << L"@" << g_testHz;
        Log(ss.str());
        EnsureOnScreen();
    } else {
        ss << L"测试结束：恢复 " << g_testW << L"\u00D7" << g_testH << L"@" << g_testHz << L" 失败（" << ErrText(r) << L"），请手动改回";
        Log(ss.str());
    }
    g_testMode = false;
    EnableWindow(g_hBtnTest, TRUE);
    UpdateCurrentLabel();
}

static void OnTestClick() {
    if (g_testMode) return;
    if (IsGameRunning() || g_switched) {
        MessageBoxW(g_hwnd, L"三角洲正在运行或当前处于已切换状态，不能测试。", kAppTitle, MB_OK | MB_ICONINFORMATION);
        return;
    }
    int cw, ch, cz;
    if (!GetCurrentMode(cw, ch, cz)) {
        MessageBoxW(g_hwnd, L"读取当前分辨率失败。", kAppTitle, MB_OK | MB_ICONWARNING);
        return;
    }
    int r = ApplyMode(g_cfg.width, g_cfg.height, g_cfg.hz);
    if (r != 0) {
        std::wostringstream ss;
        ss << L"切换到 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz << L" 失败：" << ErrText(r);
        MessageBoxW(g_hwnd, ss.str().c_str(), kAppTitle, MB_OK | MB_ICONWARNING);
        return;
    }
    g_testW = cw; g_testH = ch; g_testHz = cz;
    g_testMode = true;
    EnableWindow(g_hBtnTest, FALSE);
    std::wostringstream st;
    st << L"测试中：已切到 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz << L"，3 秒后自动恢复";
    SetStatus(st.str(), RGB(40, 90, 200));
    std::wostringstream lg;
    lg << L"测试：" << cw << L"\u00D7" << ch << L"@" << cz << L" \u2192 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz << L"，3 秒后恢复";
    Log(lg.str());
    EnsureOnScreen();
    SetTimer(g_hwnd, TIMER_TEST, 3000, nullptr);
}

// ------------------------------------------------------------ 打赏弹窗
static Gdiplus::Bitmap* g_rewardBmp = nullptr;
static IStream* g_rewardStream = nullptr;

// 从 exe 资源加载 PNG（保持流打开，直到位图销毁）
static Gdiplus::Bitmap* LoadPngFromResource(int resId) {
    HRSRC hr = FindResourceW(g_hInst, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hr) return nullptr;
    DWORD sz = SizeofResource(g_hInst, hr);
    HGLOBAL hg = LoadResource(g_hInst, hr);
    const void* p = LockResource(hg);
    if (!p || sz == 0) return nullptr;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!mem) return nullptr;
    void* dst = GlobalLock(mem);
    if (!dst) { GlobalFree(mem); return nullptr; }
    memcpy(dst, p, sz);
    GlobalUnlock(mem);
    IStream* st = nullptr;
    if (CreateStreamOnHGlobal(mem, TRUE, &st) != S_OK) { GlobalFree(mem); return nullptr; }
    Gdiplus::Bitmap* bmp = new Gdiplus::Bitmap(st, FALSE);
    if (bmp->GetLastStatus() != Gdiplus::Ok) {
        delete bmp;
        st->Release();
        return nullptr;
    }
    if (g_rewardStream) g_rewardStream->Release();
    g_rewardStream = st;
    return bmp;
}

static void LoadRewardImage() {
    if (g_rewardBmp) { delete g_rewardBmp; g_rewardBmp = nullptr; }
    if (g_rewardStream) { g_rewardStream->Release(); g_rewardStream = nullptr; }
    std::wstring dir = ExeDir();
    const wchar_t* names[] = { L"\\打赏二维码.png", L"\\打赏二维码.jpg", L"\\打赏二维码.jpeg", L"\\reward.png", L"\\reward.jpg" };
    for (auto nm : names) {
        std::wstring p = dir + nm;
        if (!PathExists(p)) continue;
        Gdiplus::Bitmap* bmp = new Gdiplus::Bitmap(p.c_str());
        if (bmp->GetLastStatus() == Gdiplus::Ok) { g_rewardBmp = bmp; break; }
        delete bmp;
    }
    if (!g_rewardBmp) g_rewardBmp = LoadPngFromResource(102);
}

static LRESULT CALLBACK RewardWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            HWND btn = CreateWindowExW(0, L"BUTTON", L"关闭", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                S(150), S(394), S(80), S(30), hwnd, (HMENU)(INT_PTR)IDC_REWARD_CLOSE, g_hInst, nullptr);
            SendMessageW(btn, WM_SETFONT, (WPARAM)g_font, TRUE);
            LoadRewardImage();
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            int cw = rc.right - rc.left;
            HBRUSH bg = CreateSolidBrush(RGB(255, 255, 255));
            FillRect(hdc, &rc, bg);
            DeleteObject(bg);
            SetBkMode(hdc, TRANSPARENT);

            HFONT oldFont = (HFONT)SelectObject(hdc, g_fontRewardTitle);
            SetTextColor(hdc, RGB(24, 34, 60));
            RECT r1 = { 0, S(18), cw, S(50) };
            DrawTextW(hdc, L"感谢支持作者 770", -1, &r1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            SelectObject(hdc, g_font);
            SetTextColor(hdc, RGB(110, 120, 135));
            RECT r2 = { 0, S(52), cw, S(76) };
            DrawTextW(hdc, L"如果这个工具帮到了你，欢迎扫码打赏", -1, &r2, DT_CENTER | DT_SINGLELINE);

            int imgSize = S(220);
            int ix = (cw - imgSize) / 2, iy = S(86);
            if (g_rewardBmp) {
                Gdiplus::Graphics g(hdc);
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                float iw = (float)g_rewardBmp->GetWidth(), ih = (float)g_rewardBmp->GetHeight();
                float scale = std::min((float)imgSize / iw, (float)imgSize / ih);
                int dw = (int)(iw * scale), dh = (int)(ih * scale);
                g.DrawImage(g_rewardBmp, ix + (imgSize - dw) / 2, iy + (imgSize - dh) / 2, dw, dh);
            } else {
                RECT ir = { ix, iy, ix + imgSize, iy + imgSize };
                HBRUSH gbr = CreateSolidBrush(RGB(246, 247, 250));
                FillRect(hdc, &ir, gbr);
                DeleteObject(gbr);
                HPEN pen = CreatePen(PS_DOT, 1, RGB(180, 190, 205));
                HPEN oldPen = (HPEN)SelectObject(hdc, pen);
                HBRUSH oldBr = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));
                Rectangle(hdc, ir.left, ir.top, ir.right, ir.bottom);
                SelectObject(hdc, oldPen);
                SelectObject(hdc, oldBr);
                DeleteObject(pen);

                SelectObject(hdc, g_fontBold);
                SetTextColor(hdc, RGB(120, 130, 145));
                RECT tr = { ix + S(10), iy + S(62), ix + imgSize - S(10), iy + imgSize - S(10) };
                DrawTextW(hdc, L"收款二维码（待放置）\r\n\r\n把图片放到程序同目录\r\n命名为：打赏二维码.png", -1, &tr, DT_CENTER | DT_WORDBREAK);
                SelectObject(hdc, g_font);
            }

            SetTextColor(hdc, RGB(110, 120, 135));
            RECT r3 = { 0, S(320), cw, S(344) };
            DrawTextW(hdc, L"您的支持是我更新的动力", -1, &r3, DT_CENTER | DT_SINGLELINE);
            SetTextColor(hdc, RGB(45, 110, 220));
            RECT r4 = { 0, S(346), cw, S(370) };
            DrawTextW(hdc, (std::wstring(L"抖音号：") + kDouyinId).c_str(), -1, &r4, DT_CENTER | DT_SINGLELINE);

            SelectObject(hdc, oldFont);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(wParam) == IDC_REWARD_CLOSE) { DestroyWindow(hwnd); return 0; }
            return 0;
        case WM_CTLCOLORBTN:
            return (LRESULT)g_bgBrush;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            g_hReward = nullptr;
            if (g_rewardBmp) { delete g_rewardBmp; g_rewardBmp = nullptr; }
            if (g_rewardStream) { g_rewardStream->Release(); g_rewardStream = nullptr; }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void ShowReward() {
    if (g_hReward) {
        ShowWindow(g_hReward, SW_SHOW);
        SetForegroundWindow(g_hReward);
        return;
    }
    RECT rc = { 0, 0, S(380), S(440) };
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    int x = (GetSystemMetrics(SM_CXSCREEN) - ww) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - wh) / 2;
    if (g_hwnd && IsWindowVisible(g_hwnd)) {
        RECT mr;
        GetWindowRect(g_hwnd, &mr);
        x = mr.left + ((mr.right - mr.left) - ww) / 2;
        y = mr.top + ((mr.bottom - mr.top) - wh) / 2;
        HMONITOR mon = MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            if (x < mi.rcWork.left) x = mi.rcWork.left;
            if (y < mi.rcWork.top) y = mi.rcWork.top;
            if (x + ww > mi.rcWork.right) x = mi.rcWork.right - ww;
            if (y + wh > mi.rcWork.bottom) y = mi.rcWork.bottom - wh;
        }
    }
    g_hReward = CreateWindowExW(0, L"DeltaGameHelperRewardWnd", kAppTitle, style,
        x, y, ww, wh, g_hwnd, nullptr, g_hInst, nullptr);
    if (g_hReward) {
        ShowWindow(g_hReward, SW_SHOW);
        SetForegroundWindow(g_hReward);
    }
}

// ------------------------------------------------------------ 清除残留并退出
static void RemoveTray();
static void DeleteDirRecursive(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    std::wstring pat = dir + L"\\*";
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring p = dir + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                DeleteDirRecursive(p);
            } else {
                SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(p.c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

static void DoCleanupAndExit() {
    g_exiting = true;

    // 1) 正在用游戏分辨率的话先恢复回去
    if (g_testMode) { g_testMode = false; ApplyMode(g_testW, g_testH, g_testHz); }
    if (g_switched) RestoreNormal(L"清除残留退出并删除应用");

    // 2) 去掉开机自启项
    SetAutoStart(false);

    // 3) 卸钩子 / 定时器 / 托盘
    if (g_altHook) { UnhookWindowsHookEx(g_altHook); g_altHook = nullptr; }
    if (g_hwnd) { KillTimer(g_hwnd, TIMER_TICK); KillTimer(g_hwnd, TIMER_ALT); }
    RemoveTray();

    // 4) 删除配置和日志目录 %APPDATA%\DeltaGameHelper
    DeleteDirRecursive(ConfigDir());

    // 5) 自己退出后由 cmd 删除本 exe（正在运行的 exe 不能直接删）
    wchar_t exe[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    if (n > 0 && n < MAX_PATH * 2) {
        wchar_t cmd[MAX_PATH * 3 + 64];
        wsprintfW(cmd, L"cmd.exe /c ping -n 3 127.0.0.1 >nul & del /f /q \"%s\"", exe);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }

    // 6) 关窗 → 消息循环结束 → 进程退出
    if (g_hwnd) DestroyWindow(g_hwnd);
}

static void OnCleanupClick() {
    int r = MessageBoxW(g_hwnd,
        L"确定要清除残留、删除本应用并退出吗？\n\n"
        L"· 删除本程序 exe（当前运行的这一个）\n"
        L"· 删除配置和日志目录：%APPDATA%\\DeltaGameHelper\n"
        L"· 删除开机自启项：DeltaGameHelper\n"
        L"· 正在使用游戏分辨率的话会先恢复\n\n"
        L"此操作不可恢复，确定继续吗？",
        kAppTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
    if (r != IDYES) return;
    DoCleanupAndExit();
}

// ------------------------------------------------------------ 托盘
static void ShowMain() {
    if (!g_hwnd) return;
    ShowWindow(g_hwnd, SW_SHOW);
    ShowWindow(g_hwnd, SW_RESTORE);
    SetForegroundWindow(g_hwnd);
}

static void Balloon(const wchar_t* title, const wchar_t* text, bool warn) {
    if (!g_trayAdded) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = warn ? NIIF_WARNING : NIIF_INFO;
    lstrcpynW(nid.szInfoTitle, title, 63);
    lstrcpynW(nid.szInfo, text, 255);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void AddTray() {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = g_iconSmall;
    lstrcpynW(nid.szTip, kAppTitle, 63);
    g_trayAdded = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}
static void RemoveTray() {
    if (!g_trayAdded) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_trayAdded = false;
}

static void ShowTrayMenu() {
    HMENU m = CreatePopupMenu();
    if (!m) return;
    AppendMenuW(m, MF_STRING, IDM_TRAY_OPEN, L"打开主界面");
    AppendMenuW(m, MF_STRING | (g_cfg.enabled ? MF_CHECKED : 0), IDM_TRAY_ENABLE, L"启用分辨率自动切换");
    AppendMenuW(m, MF_STRING | (g_cfg.alt_enabled ? MF_CHECKED : 0), IDM_TRAY_ALT, L"启用 Alt 防卡");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_TRAY_EXIT, L"退出（恢复分辨率）");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (cmd == IDM_TRAY_OPEN) ShowMain();
    else if (cmd == IDM_TRAY_ENABLE) ApplyEnabled(!g_cfg.enabled);
    else if (cmd == IDM_TRAY_ALT) ApplyAltEnabled(!g_cfg.alt_enabled);
    else if (cmd == IDM_TRAY_EXIT) {
        g_exiting = true;
        if (g_hwnd) { KillTimer(g_hwnd, TIMER_TICK); KillTimer(g_hwnd, TIMER_ALT); }
        if (g_testMode) { g_testMode = false; ApplyMode(g_testW, g_testH, g_testHz); }
        if (g_switched) RestoreNormal(L"程序退出");
        RemoveTray();
        if (g_hReward) { DestroyWindow(g_hReward); g_hReward = nullptr; }
        if (g_hwnd) DestroyWindow(g_hwnd);
    }
}

// ------------------------------------------------------------ 界面构建
static HWND MkCtl(const wchar_t* cls, const std::wstring& text, DWORD style, DWORD ex, int x, int y, int w, int h, int id, HFONT f) {
    HWND c = CreateWindowExW(ex, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style,
        S(x), S(y), S(w), S(h), g_hwnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    if (c && f) SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
    return c;
}

static void BuildUi() {
    // 标题区
    MkCtl(L"STATIC", kAppTitle, SS_LEFT, 0, 20, 8, 260, 34, IDC_TITLE, g_fontTitle);
    MkCtl(L"STATIC", kVersion, SS_RIGHT, 0, 592, 18, 34, 16, IDC_VER, g_fontSmall);

    std::wstring linkText = std::wstring(L"<a href=\"") + kDouyinUrl + L"\">作者：" + kAuthor + L"</a>";
    g_hLink = MkCtl(L"SysLink", linkText, WS_TABSTOP, 0, 232, 16, 80, 22, IDC_LINK, g_font);

    MkCtl(L"BUTTON", L"打赏作者", WS_TABSTOP | BS_PUSHBUTTON, 0, 466, 12, 120, 30, IDC_BTN_REWARD, g_font);

    // 开机自启放在“打赏作者”按钮下面（右上角）
    g_hChkAutoStart = MkCtl(L"BUTTON", L"开机自动启动", WS_TABSTOP | BS_AUTOCHECKBOX, 0, 466, 46, 154, 22, IDC_CHK_AUTOSTART, g_font);
    SendMessageW(g_hChkAutoStart, BM_SETCHECK, IsAutoStart() ? BST_CHECKED : BST_UNCHECKED, 0);

    MkCtl(L"STATIC", L"两个功能各自独立开关：① 分辨率自动切换  ② Alt 防卡", SS_LEFT, 0, 22, 48, 420, 20, IDC_DESC, g_font);

    g_hChkEnable = MkCtl(L"BUTTON", L"① 分辨率自动切换（取消勾选 = 不生效，并立即恢复原分辨率）", WS_TABSTOP | BS_AUTOCHECKBOX, 0, 22, 74, 560, 22, IDC_CHK_ENABLE, g_font);
    SendMessageW(g_hChkEnable, BM_SETCHECK, g_cfg.enabled ? BST_CHECKED : BST_UNCHECKED, 0);

    // 分辨率分组
    MkCtl(L"BUTTON", L"游戏运行时使用的分辨率", BS_GROUPBOX, 0, 20, 100, 600, 76, IDC_GRP_DISPLAY, g_font);
    MkCtl(L"STATIC", L"分辨率", SS_LEFT, 0, 34, 132, 52, 20, IDC_LBL_RES, g_font);
    g_hComboRes = MkCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, 86, 126, 170, 200, IDC_COMBO_RES, g_font);
    MkCtl(L"STATIC", L"刷新率", SS_LEFT, 0, 268, 132, 52, 20, IDC_LBL_HZ, g_font);
    g_hComboHz = MkCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, 322, 126, 80, 200, IDC_COMBO_HZ, g_font);
    MkCtl(L"STATIC", L"Hz", SS_LEFT, 0, 406, 132, 24, 20, IDC_LBL_HZUNIT, g_font);
    g_hCur = MkCtl(L"STATIC", L"当前：-", SS_RIGHT | SS_CENTERIMAGE, 0, 430, 130, 178, 22, IDC_CUR, g_font);

    // 退出游戏后使用的分辨率分组
    MkCtl(L"BUTTON", L"退出游戏后使用的分辨率", BS_GROUPBOX, 0, 20, 180, 600, 88, IDC_GRP_RES2, g_font);
    g_hChkRes2 = MkCtl(L"BUTTON", L"退出游戏后固定使用下面的分辨率（不勾选 = 恢复进入游戏前的分辨率）", WS_TABSTOP | BS_AUTOCHECKBOX, 0, 34, 200, 566, 20, IDC_CHK_RES2, g_font);
    SendMessageW(g_hChkRes2, BM_SETCHECK, g_cfg.after_fixed ? BST_CHECKED : BST_UNCHECKED, 0);
    MkCtl(L"STATIC", L"分辨率", SS_LEFT, 0, 34, 232, 52, 20, 0, g_font);
    g_hComboRes2 = MkCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, 86, 226, 170, 200, IDC_COMBO_RES2, g_font);
    MkCtl(L"STATIC", L"刷新率", SS_LEFT, 0, 268, 232, 52, 20, 0, g_font);
    g_hComboHz2 = MkCtl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, 322, 226, 80, 200, IDC_COMBO_HZ2, g_font);
    MkCtl(L"STATIC", L"Hz", SS_LEFT, 0, 406, 232, 24, 20, 0, g_font);
    EnableWindow(g_hComboRes2, g_cfg.after_fixed ? TRUE : FALSE);
    EnableWindow(g_hComboHz2, g_cfg.after_fixed ? TRUE : FALSE);

    // 游戏位置分组
    MkCtl(L"BUTTON", L"游戏位置（自动检测，换电脑也能用）", BS_GROUPBOX, 0, 20, 272, 600, 68, IDC_GRP_GAME, g_font);
    g_hGameLabel = MkCtl(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | SS_CENTERIMAGE, 0, 34, 302, 445, 22, IDC_GAME_LABEL, g_font);
    g_hBtnDetect = MkCtl(L"BUTTON", L"自动检测并应用", WS_TABSTOP | BS_PUSHBUTTON, 0, 488, 291, 122, 30, IDC_BTN_DETECT, g_font);

    g_hStatus = MkCtl(L"STATIC", L"状态：正在初始化…", SS_LEFT, 0, 22, 346, 596, 22, IDC_STATUS, g_fontBold);

    // Alt 防卡分组
    MkCtl(L"BUTTON", L"② Alt 防卡（按住 Alt 再按任意键后，游戏把 Alt 判成一直按住 → 自动补一次 Alt 松开）", BS_GROUPBOX, 0, 20, 374, 600, 98, IDC_GRP_ALT, g_font);
    g_hChkAlt = MkCtl(L"BUTTON", L"启用 Alt 防卡（只在游戏运行时生效）", WS_TABSTOP | BS_AUTOCHECKBOX, 0, 34, 394, 320, 22, IDC_CHK_ALT, g_font);
    SendMessageW(g_hChkAlt, BM_SETCHECK, g_cfg.alt_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    MkCtl(L"STATIC", L"补发延迟", SS_LEFT, 0, 358, 396, 54, 20, 0, g_font);
    g_hAltDelay = MkCtl(L"EDIT", L"", WS_BORDER | ES_CENTER | ES_AUTOHSCROLL, 0, 416, 392, 46, 22, IDC_EDIT_ALT_DELAY, g_font);
    MkCtl(L"STATIC", L"秒（可填小数 0.02~5）", SS_LEFT, 0, 466, 396, 140, 20, 0, g_fontSmall);
    {
        wchar_t d[32];
        FormatDelaySec(g_cfg.alt_delay_ms, d);
        SetWindowTextW(g_hAltDelay, d);
    }
    g_hAltCount = MkCtl(L"STATIC", L"已帮你复位 Alt：0 次", SS_LEFT, 0, 34, 420, 300, 22, IDC_ALT_COUNT, g_fontBold);
    MkCtl(L"STATIC", L"松开 Alt 后按上面设定的秒数补一次左 Alt 松开（补发前再按 Alt 会取消这次补发）", SS_LEFT, 0, 34, 448, 570, 18, IDC_ALT_DESC, g_fontSmall);

    g_hLog = MkCtl(L"EDIT", L"", WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_NOHIDESEL, WS_EX_CLIENTEDGE, 22, 480, 596, 168, IDC_LOG, g_fontLog);

    g_hBtnTest = MkCtl(L"BUTTON", L"试一下（切 3 秒后恢复）", WS_TABSTOP | BS_PUSHBUTTON, 0, 22, 658, 200, 32, IDC_BTN_TEST, g_font);
    MkCtl(L"STATIC", L"关闭窗口只最小化到托盘", SS_LEFT, 0, 236, 666, 180, 18, IDC_HINT, g_fontSmall);
    MkCtl(L"BUTTON", L"清除残留退出并删除应用", WS_TABSTOP | BS_PUSHBUTTON, 0, 426, 658, 190, 32, IDC_BTN_CLEANUP, g_font);

    // tooltip
    g_hTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, g_hwnd, nullptr, g_hInst, nullptr);
    if (g_hTip) {
        TOOLINFOW ti{};
        ti.cbSize = sizeof(ti);
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = g_hwnd;
        ti.uId = (UINT_PTR)g_hGameLabel;
        ti.lpszText = (LPWSTR)L"";
        SendMessageW(g_hTip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }
}

// ------------------------------------------------------------ 窗口过程
static void OpenUrl(const wchar_t* url) {
    ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            g_hwnd = hwnd;
            BuildUi();
            LoadModes();
            UpdateGameLabel();
            UpdateCurrentLabel();
            if (g_cfg.enabled) SetStatus(L"已启用 · 等待三角洲启动…", RGB(90, 100, 110));
            else SetStatus(L"已停用 · 不会自动改分辨率", RGB(150, 150, 150));
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == IDC_CHK_ENABLE && code == BN_CLICKED) {
                bool v = SendMessageW(g_hChkEnable, BM_GETCHECK, 0, 0) == BST_CHECKED;
                ApplyEnabled(v);
            } else if (id == IDC_CHK_AUTOSTART && code == BN_CLICKED) {
                bool v = SendMessageW(g_hChkAutoStart, BM_GETCHECK, 0, 0) == BST_CHECKED;
                SetAutoStart(v);
                Log(v ? L"已开启开机自动启动。" : L"已关闭开机自动启动。");
            } else if (id == IDC_CHK_ALT && code == BN_CLICKED) {
                bool v = SendMessageW(g_hChkAlt, BM_GETCHECK, 0, 0) == BST_CHECKED;
                ApplyAltEnabled(v);
            } else if (id == IDC_EDIT_ALT_DELAY && code == EN_CHANGE) {
                OnAltDelayChanged();
            } else if (id == IDC_EDIT_ALT_DELAY && code == EN_KILLFOCUS) {
                OnAltDelayKillFocus();
            } else if (id == IDC_BTN_DETECT && code == BN_CLICKED) {
                StartDetect();
            } else if (id == IDC_BTN_TEST && code == BN_CLICKED) {
                OnTestClick();
            } else if (id == IDC_BTN_CLEANUP && code == BN_CLICKED) {
                OnCleanupClick();
            } else if (id == IDC_BTN_REWARD && code == BN_CLICKED) {
                ShowReward();
            } else if (id == IDC_COMBO_RES && code == CBN_SELCHANGE) {
                OnResolutionChanged();
            } else if (id == IDC_COMBO_HZ && code == CBN_SELCHANGE) {
                OnHzChanged();
            } else if (id == IDC_CHK_RES2 && code == BN_CLICKED) {
                bool v = SendMessageW(g_hChkRes2, BM_GETCHECK, 0, 0) == BST_CHECKED;
                g_cfg.after_fixed = v;
                SaveConfig();
                EnableWindow(g_hComboRes2, v ? TRUE : FALSE);
                EnableWindow(g_hComboHz2, v ? TRUE : FALSE);
                Log(v ? L"退出游戏后将固定使用所设分辨率。" : L"退出游戏后恢复进入游戏前的分辨率。");
            } else if (id == IDC_COMBO_RES2 && code == CBN_SELCHANGE) {
                OnAfterResChanged();
            } else if (id == IDC_COMBO_HZ2 && code == CBN_SELCHANGE) {
                OnAfterHzChanged();
            }
            return 0;
        }
        case WM_NOTIFY: {
            NMHDR* nh = (NMHDR*)lParam;
            if (nh && nh->hwndFrom == g_hLink && (nh->code == NM_CLICK || nh->code == NM_RETURN)) {
                OpenUrl(kDouyinUrl);
                return 0;
            }
            break;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wParam;
            int id = GetDlgCtrlID((HWND)lParam);
            if (id == IDC_LOG) {
                SetBkColor(hdc, RGB(255, 255, 255));
                SetTextColor(hdc, RGB(30, 35, 45));
                return (LRESULT)g_whiteBrush;
            }
            COLORREF tc = RGB(60, 70, 90);
            switch (id) {
                case IDC_TITLE: tc = RGB(24, 34, 60); break;
                case IDC_DESC: tc = RGB(100, 110, 125); break;
                case IDC_VER: tc = RGB(150, 160, 170); break;
                case IDC_HINT: tc = RGB(130, 140, 150); break;
                case IDC_CUR: tc = RGB(110, 120, 135); break;
                case IDC_GAME_LABEL: tc = g_gameLabelColor; break;
                case IDC_STATUS: tc = g_statusColor; break;
                case IDC_LINK: tc = RGB(45, 110, 220); break;
                case IDC_ALT_COUNT: tc = RGB(24, 34, 60); break;
                case IDC_ALT_DESC: tc = RGB(130, 140, 150); break;
            }
            SetTextColor(hdc, tc);
            SetBkColor(hdc, g_bgColor);
            SetBkMode(hdc, TRANSPARENT);
            return (LRESULT)g_bgBrush;
        }
        case WM_CTLCOLORBTN: {
            HDC hdc = (HDC)wParam;
            SetBkColor(hdc, g_bgColor);
            return (LRESULT)g_bgBrush;
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = (HDC)wParam;
            SetBkColor(hdc, RGB(255, 255, 255));
            SetTextColor(hdc, RGB(30, 35, 45));
            return (LRESULT)g_whiteBrush;
        }
        case WM_TIMER: {
            if (wParam == TIMER_TICK) {
                if (g_pendingDetect) { g_pendingDetect = false; StartDetect(); }
                Tick();
            } else if (wParam == TIMER_TEST) {
                OnTestDone();
            } else if (wParam == TIMER_ALT) {
                AltTick();
            }
            return 0;
        }
        case WM_APP_DETECT_DONE: {
            std::wstring* p = (std::wstring*)lParam;
            if (p) { std::wstring exe = *p; delete p; OnDetectFinished(exe); }
            return 0;
        }
        case WM_APP_TRAY: {
            int ev = (int)lParam;
            if (ev == WM_LBUTTONDBLCLK) ShowMain();
            else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) ShowTrayMenu();
            return 0;
        }
        case WM_CLOSE: {
            if (g_exiting) break;
            ShowWindow(hwnd, SW_HIDE);
            if (!g_trayHintShown) {
                g_trayHintShown = true;
                Balloon(kAppTitle, L"已最小化到托盘，右键托盘图标可退出。");
            }
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ------------------------------------------------------------ 入口
static HFONT MakeFont(int pt, int weight, bool underline = false) {
    return CreateFontW(-MulDiv(pt, g_dpi, 72), 0, 0, 0, weight, FALSE, underline, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

// ------------------------------------------------------------ 应急恢复（命令行）
// DeltaGameHelper.exe --restore [--quiet]
// 不启动界面、不受“已经在运行”的单实例限制：读 config 里记下的 switched/normal_*，
// 直接切回；成功后清掉 switched。给“恢复分辨率.bat”应急用。
static int CliRestore(bool quiet) {
    LoadConfig();
    if (!g_cfg.switched || g_cfg.normal_w < 640 || g_cfg.normal_h < 480) {
        Log(L"命令行 --restore：没有“已切换未恢复”的记录，无需恢复。");
        if (!quiet)
            MessageBoxW(nullptr, L"没有找到“已切换但未恢复”的分辨率记录，无需恢复。\n\n如果当前分辨率不对，请在 Windows 设置 → 系统 → 显示 里改回。", kAppTitle, MB_OK | MB_ICONINFORMATION);
        return 0;
    }
    int tw = g_cfg.normal_w, th = g_cfg.normal_h, tz = g_cfg.normal_hz;
    if (g_cfg.after_fixed && g_cfg.after_w >= 640 && g_cfg.after_h >= 480) {
        tw = g_cfg.after_w; th = g_cfg.after_h; tz = g_cfg.after_hz;
    }
    int r = ApplyMode(tw, th, tz);
    std::wostringstream ss;
    ss << L"命令行 --restore：";
    if (r == 0) {
        ss << L"已恢复 " << tw << L"\u00D7" << th << L"@" << tz;
        Log(ss.str());
        g_cfg.switched = false;
        g_cfg.normal_w = g_cfg.normal_h = g_cfg.normal_hz = 0;
        SaveConfig();
        if (!quiet) {
            std::wostringstream msg;
            msg << L"已恢复分辨率：" << tw << L" × " << th << L" @" << tz << L"Hz";
            MessageBoxW(nullptr, msg.str().c_str(), kAppTitle, MB_OK | MB_ICONINFORMATION);
        }
        return 0;
    }
    ss << L"恢复 " << tw << L"\u00D7" << th << L"@" << tz << L" 失败（错误码 " << r << L"：" << ErrText(r) << L"）";
    Log(ss.str());
    if (!quiet) {
        std::wostringstream msg;
        msg << L"恢复 " << tw << L" × " << th << L" 失败（" << ErrText(r) << L"）。\n\n请手动在 Windows 设置 → 系统 → 显示 里改回。";
        MessageBoxW(nullptr, msg.str().c_str(), kAppTitle, MB_OK | MB_ICONWARNING);
    }
    return 1;
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    g_hInst = hInstance;

    g_logFilePath = ConfigDir() + L"\\app.log";

    // 日志超过 2MB 时轮转到 app.old.log，避免长期使用无限增长
    {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(g_logFilePath.c_str(), GetFileExInfoStandard, &fad) &&
            fad.nFileSizeHigh == 0 && fad.nFileSizeLow > 2 * 1024 * 1024) {
            std::wstring oldLog = ConfigDir() + L"\\app.old.log";
            MoveFileExW(g_logFilePath.c_str(), oldLog.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }

    // 应急恢复：放在单实例检查之前，助手已经在运行时也能用
    if (wcsstr(GetCommandLineW(), L"--restore") != nullptr) {
        return CliRestore(wcsstr(GetCommandLineW(), L"--quiet") != nullptr);
    }

    // 单实例
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"DeltaGameHelper_SingleInstance_Mutex");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"三角洲游戏助手已经在运行中（看屏幕右下角托盘图标）。", kAppTitle, MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    bool minimized = wcsstr(GetCommandLineW(), L"--minimized") != nullptr;

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_LINK_CLASS;
    InitCommonControlsEx(&icc);

    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartup(&gdiToken, &gsi, nullptr);

    SetProcessDPIAware();
    HDC dc = GetDC(nullptr);
    g_dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    if (g_dpi <= 0) g_dpi = 96;

    g_bgBrush = CreateSolidBrush(g_bgColor);
    g_whiteBrush = CreateSolidBrush(RGB(255, 255, 255));
    g_font = MakeFont(9, FW_NORMAL);
    g_fontBold = MakeFont(9, FW_BOLD);
    g_fontTitle = MakeFont(16, FW_BOLD);
    g_fontSmall = MakeFont(8, FW_NORMAL);
    g_fontLog = MakeFont(9, FW_NORMAL);
    g_fontRewardTitle = MakeFont(14, FW_BOLD);

    g_iconBig = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    g_iconSmall = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);

    LoadConfig();
    if (g_cfg.switched && g_cfg.normal_w > 0 && g_cfg.normal_h > 0) {
        g_switched = true;
        g_normalValid = true;
        g_normalW = g_cfg.normal_w;
        g_normalH = g_cfg.normal_h;
        g_normalHz = g_cfg.normal_hz;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = g_iconBig;
    wc.hIconSm = g_iconSmall;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = g_bgBrush;
    wc.lpszClassName = L"DeltaGameHelperMain";
    if (!RegisterClassExW(&wc)) return 1;

    WNDCLASSEXW wc2{};
    wc2.cbSize = sizeof(wc2);
    wc2.style = CS_HREDRAW | CS_VREDRAW;
    wc2.lpfnWndProc = RewardWndProc;
    wc2.hInstance = hInstance;
    wc2.hIcon = g_iconBig;
    wc2.hIconSm = g_iconSmall;
    wc2.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc2.hbrBackground = g_whiteBrush;
    wc2.lpszClassName = L"DeltaGameHelperRewardWnd";
    RegisterClassExW(&wc2);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc = { 0, 0, S(640), S(714) };
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    HWND hwnd = CreateWindowExW(0, L"DeltaGameHelperMain", kAppTitle, style,
        (sw - ww) / 2, (sh - wh) / 2, ww, wh, nullptr, nullptr, hInstance, nullptr);
    if (!hwnd) return 1;

    // 首次运行：不改任何默认勾选，不写开机自启；只自动检测一次游戏位置
    SaveConfig();

    if (g_cfg.game_exe.empty() || !PathExists(g_cfg.game_exe)) g_pendingDetect = true;

    AddTray();
    SetTimer(hwnd, TIMER_TICK, 500, nullptr);

    ShowWindow(hwnd, minimized ? SW_HIDE : SW_SHOW);
    UpdateWindow(hwnd);

    Log(L"程序已启动。");

    g_altHook = SetWindowsHookExW(WH_KEYBOARD_LL, AltHookProc, hInstance, 0);
    if (!g_altHook) Log(L"Alt 防卡：键盘钩子安装失败，该功能不可用。");
    SetTimer(hwnd, TIMER_ALT, 10, nullptr);
    UpdateAltCountLabel();
    if (OldResHelperRunning()) Log(L"提示：旧版三角洲分辨率助手也在运行；两个分辨率功能同时开时建议只留一个，Alt 防卡不受影响。");

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    if (g_altHook) { UnhookWindowsHookEx(g_altHook); g_altHook = nullptr; }
    RemoveTray();
    if (g_trayAdded == false) {
        // 已删除
    }
    Gdiplus::GdiplusShutdown(gdiToken);
    CoUninitialize();
    return 0;
}
