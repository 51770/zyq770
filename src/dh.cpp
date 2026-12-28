// dh.cpp —— Delta Game Voice Assistant v1.9.1（作者 770）
// 三合一：① 语音助手（本地离线语音识别 → 模拟按键）
//         ② Alt 防卡（按住 Alt 再按任意键后自动补发 Alt 松开）
//         ③ 分辨率自动切换（进游戏切到目标分辨率，退出恢复）
// 语音识别全程离线（随包的 Vosk 中文小模型），运行时不需要联网。

#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <shlwapi.h>
#include <gdiplus.h>
#include <tlhelp32.h>
#include <mmsystem.h>
#include <uxtheme.h>
#include <mmreg.h>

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
#include <cmath>
#include <ctime>
#include <thread>
#include <atomic>
#include <mutex>
#include <random>
#include <unordered_map>

#include "vosk_api.h"
#include "pinyin_data.h"

// ------------------------------------------------------------ 常量
static const wchar_t* kAppTitle = L"Delta Game Voice Assistant";
static const wchar_t* kVersion = L"v1.9.1";
static const wchar_t* kAuthor = L"770";
static const wchar_t* kDouyinId = L"1241222599";
static const wchar_t* kDouyinUrl = L"https://www.douyin.com/user/MS4wLjABAAAAEDi9UFfOvhsPU7XgomAaxQYg3lCVqck1HQxJwzvCVQA";
static const wchar_t* kDefaultProcess = L"DeltaForceClient-Win64-Shipping.exe";
static const wchar_t* kLauncherProcesses = L"delta_force_launcher.exe;DeltaForceClient.exe;DeltaForceClient-Win64-Shipping.exe";
static const wchar_t* kMainExeName = L"DeltaForceClient-Win64-Shipping.exe";
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunValue = L"DeltaGameVoiceAssistant";
static const wchar_t* kModelSub = L"model\\vosk-model-small-cn-0.22";
static const char* kModelRel = "model\\vosk-model-small-cn-0.22";

// 语音线程 → UI 线程的自定义消息（避开 dgh 的 WM_APP+10 / +11）
#define VWM_LOG       (WM_APP + 20)
#define VWM_STATUS    (WM_APP + 21)
#define VWM_HEARD     (WM_APP + 22)
#define VWM_COUNTDOWN (WM_APP + 23)
#define VWM_TRIGGER   (WM_APP + 24)
// 语音定时器（避开 dgh 的 TIMER_TICK/TEST/ALT = 1/2/3）
#define VTIMER_AUTO      10
#define VTIMER_COUNTDOWN 11

// 新界面配色
static const COLORREF kClrBg = RGB(242, 244, 247);
static const COLORREF kClrCard = RGB(255, 255, 255);
static const COLORREF kClrBorder = RGB(222, 228, 236);
static const COLORREF kClrText = RGB(28, 36, 48);
static const COLORREF kClrMuted = RGB(120, 131, 146);
static const COLORREF kClrAccent = RGB(32, 176, 116);   // 主强调色（绿）
static const COLORREF kClrAccent2 = RGB(46, 107, 255);   // 次强调色（蓝）
static const COLORREF kClrGreen = RGB(22, 163, 74);
static const COLORREF kClrOrange = RGB(200, 110, 0);
static const COLORREF kClrRed = RGB(220, 38, 38);

// ------------------------------------------------------------ 配置（三块合一）
struct Config {
    // ---- 语音助手
    std::wstring keywords = L"准备动手";
    std::wstring key = L"U";
    int cooldownMs = 3000;
    bool onlyGame = true;
    bool fuzzy = true;
    bool startOnLaunch = true;
    int micIndex = -1;
    std::wstring procs = L"DeltaForceClient-Win64-Shipping.exe";
    std::wstring hotkey = L"ctrl+alt+f9";
    bool autoMode = true;
    int autoDelaySec = 10;
    int triggerMode = 1;
    int confirmSec = 15;
    int beepVolume = 8;
    bool voiceEnabled = false;
    int cdRepeat = 0;
    // ---- Alt 防卡
    bool altEnabled = false;
    int altDelayMs = 2000;
    int altMode = 1;
    // ---- 分辨率自动切换
    bool resEnabled = false;
    int width = 2304, height = 1440, hz = 210;
    bool afterFixed = true;
    int afterW = 2560, afterH = 1440, afterHz = 210;
    std::wstring gameDir = L"D:\\游戏\\Delta Force\\Delta Force\\DeltaForce\\Binaries\\Win64";
    std::wstring gameExe = L"D:\\游戏\\Delta Force\\Delta Force\\DeltaForce\\Binaries\\Win64\\DeltaForceClient-Win64-Shipping.exe";
    int restoreDelay = 1;
    bool switched = false;
    int normalW = 0, normalH = 0, normalHz = 0;
    bool minimizeOnClose = true;   // 关闭窗口时最小化到托盘（false = 直接退出）
    // ---- 全局总开关
    bool masterEnabled = true;
};
static Config g_cfg;
static std::mutex g_cfgMu;
static HWND g_hwnd = nullptr;
static void LoadConfig();
static void SaveConfig();
static void Log(const std::wstring& msg);
static std::wstring ConfigDir();
static void ApplyUiToConfig();
static void UpdateVoiceStatus();
static void ApplyMasterSwitch(bool on);
static void ChkSet(HWND h, bool on);
static bool ChkGet(HWND h);

// 界面新增控件 ID / 语音控件 ID（避开 dgh 的 1001~1199、2001+）
enum {
    IDC_CHK_MASTER = 1200, IDC_CHK_VOICE, IDC_SUB,
    IDC_TITLE_SEC1, IDC_TITLE_SEC2, IDC_TITLE_SEC3, IDC_TITLE_SEC4,
    IDC_LBL_KW, IDC_LBL_KEY, IDC_LBL_MODE, IDC_LBL_AFTER, IDC_LBL_CD,
    IDC_LBL_HK, IDC_LBL_MIC, IDC_LBL_VOL, IDC_LBL_DELAY, IDC_LBL_GAME,
    IDC_VSTATUS, IDC_VHEARD, IDC_LBL_GENERIC, IDC_SEC_TITLE, IDC_VLBL_HINT,
    IDC_BTN_DOUYIN, IDC_BTN_OPENFOLDER, IDC_BTN_OPENLOG, IDC_TXT_CFG, IDC_TXT_LOG, IDC_TXT_VER, IDC_TXT_MODEL, IDC_TXT_AUTHOR,
    IDC_ALT_HINT2, IDC_RES_HINT, IDC_CHK_MINCLOSE,
};
enum {
    VIDC_ED_KEYWORD = 4001, VIDC_ED_KEY, VIDC_ED_COOLDOWN, VIDC_ED_PROCS, VIDC_CB_MIC, VIDC_CHK_ONLYGAME, VIDC_CHK_FUZZY,
    VIDC_BTN_TOGGLE, VIDC_BTN_TEST, VIDC_BTN_SAVE, VIDC_LBL_HEARD,
    VIDC_LBL_HINT, VIDC_LBL_HINT2, VIDC_ED_HOTKEY, VIDC_CHK_AUTO, VIDC_ED_AUTODELAY, VIDC_RB_IMMEDIATE, VIDC_RB_CONFIRM,
    VIDC_ED_CONFIRMSEC, VIDC_SLD_VOL, VIDC_LBL_VOLVAL, VIDC_BTN_PREVIEW, VIDC_RB_NEXT_ROUND, VIDC_RB_CDREPEAT,
};

// ------------------------------------------------------------ 全局（语音助手）
static HWND g_vEdKeyword = nullptr, g_vEdKey = nullptr, g_vEdCooldown = nullptr, g_vCbMic = nullptr;
static HWND g_vChkOnlyGame = nullptr, g_vChkFuzzy = nullptr, g_vChkAuto = nullptr, g_vEdAutoDelay = nullptr;
static HWND g_vEdHotkey = nullptr, g_vEdConfirmSec = nullptr, g_vRbImmediate = nullptr, g_vRbConfirm = nullptr;
static HWND g_vRbNextRound = nullptr, g_vRbCdRepeat = nullptr, g_vSldVol = nullptr, g_vLblVolVal = nullptr, g_vBtnPreview = nullptr;
static HWND g_vLblCd = nullptr, g_vHntCd = nullptr, g_vHntConfirmSec = nullptr, g_vLblAfter = nullptr;
static HWND g_vLblVol = nullptr;   // 「提示音音量」标签（立即触发时和音量控件一起置灰）
static HWND g_vChkVoice = nullptr, g_vChkMaster = nullptr, g_vBtnToggle = nullptr, g_vBtnTest = nullptr, g_vBtnSave = nullptr;
static HWND g_vStatus = nullptr, g_vHeard = nullptr;
static COLORREF g_vStatusColor = RGB(30, 100, 220);

static std::vector<BYTE> g_wavStart, g_wavEnd, g_wavPreview; // 提示音内存 WAV（需一直有效）
static std::wstring g_exeDir, g_modelDir;
static std::atomic<bool> g_running{false};
static std::atomic<bool> g_workerAlive{false};   // worker 线程是否还在跑（停止时不等它，退出后由 ReapWorker 回收）
static bool g_startPending = false;              // 上一次 worker 还没退完，等它退完自动开始监听
static Config g_snap;                            // 给 worker 线程读的配置快照（读写都在 g_cfgMu 内，避免跨线程读 g_cfg）
static std::thread g_worker;
static std::atomic<int> g_triggers{0};
static std::atomic<unsigned long long> g_lastTriggerTick{0};
static std::atomic<long long> g_lastTriggerEpoch{0};
static bool g_gamePresent = false;            // 自动检测：语音用的游戏进程状态
static bool g_userPaused = false;
static unsigned long long g_lastAutoStartAttempt = 0;
static unsigned long long g_gameSeenAt = 0;
static bool g_hotkeyRegistered = false;
static std::atomic<bool> g_cdActive{false};
static unsigned long long g_cdStart = 0;
static int g_cdTotalMs = 10000;
static bool g_cdLeftWasDown = false;
static int g_cdTriggerCount = 0;
static std::unordered_map<wchar_t, std::wstring> g_py; // 单字 → 拼音
static HFONT g_fontSection = nullptr;
static HFONT g_fontPageTitle = nullptr;
static HBRUSH g_editBrush = nullptr, g_editDisBrush = nullptr;
static HWND g_hTxtCfg = nullptr, g_hTxtLog = nullptr, g_hTxtVer = nullptr, g_hTxtModel = nullptr;
static HWND g_hBtnDouyin = nullptr, g_hBtnReward = nullptr;

// ------------------------------------------------------------ 日志（语音线程只投递，UI 线程写）
static void PostLog(const std::wstring& line) {
    if (g_hwnd) PostMessageW(g_hwnd, VWM_LOG, 0, (LPARAM)new std::wstring(line));
}
static void PostStatus(const std::wstring& s) {
    if (g_hwnd) PostMessageW(g_hwnd, VWM_STATUS, 0, (LPARAM)new std::wstring(s));
}
static void PostHeard(const std::wstring& s) {
    if (g_hwnd) PostMessageW(g_hwnd, VWM_HEARD, 0, (LPARAM)new std::wstring(s));
}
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
static HICON g_iconBig = nullptr, g_iconSmall = nullptr;
static HFONT g_font = nullptr, g_fontBold = nullptr, g_fontTitle = nullptr, g_fontSmall = nullptr, g_fontLog = nullptr, g_fontRewardTitle = nullptr;
static HBRUSH g_bgBrush = nullptr, g_whiteBrush = nullptr;
static COLORREF g_bgColor = RGB(245, 247, 250);
static int g_dpi = 96;

// 控件句柄
static HWND g_hChkEnable = nullptr;
static HWND g_hComboRes = nullptr, g_hComboHz = nullptr;
static HWND g_hCur = nullptr, g_hGameLabel = nullptr, g_hBtnDetect = nullptr;
static HWND g_hChkAutoStart = nullptr, g_hChkMinClose = nullptr, g_hStatus = nullptr, g_hLog = nullptr, g_hBtnTest = nullptr;
static HWND g_hLink = nullptr, g_hTip = nullptr;
static HWND g_hChkAlt = nullptr, g_hAltCount = nullptr, g_hAltDelay = nullptr;
static HWND g_hChkRes2 = nullptr, g_hComboRes2 = nullptr, g_hComboHz2 = nullptr;
static std::wstring g_logFilePath;

// 界面状态
static COLORREF g_statusColor = RGB(110, 120, 133);
static COLORREF g_gameLabelColor = RGB(110, 120, 135);

// 自动切换失败气泡只弹一次（之后每 10 秒静默重试，直到成功）
static bool g_switchFailNotified = false;
static void Balloon(const wchar_t* title, const wchar_t* text, bool warn = false);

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
        RegDeleteValueW(k, L"DeltaHelper");        // 旧版本用过的键名，顺手清理
        RegDeleteValueW(k, L"DeltaGameHelper");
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
    if (g_resolutions.empty()) { SetStatus(L"无法枚举显示器模式，自动切换不可用", RGB(210, 60, 60)); return; }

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
    if (updateCfg) g_cfg.afterHz = hzs[idx];
}

static void LoadAfterCombos() {
    if (!g_hComboRes2) return;
    SendMessageW(g_hComboRes2, CB_RESETCONTENT, 0, 0);
    for (auto& r : g_resolutions) {
        std::wstring t = std::to_wstring(r.first) + L" \u00D7 " + std::to_wstring(r.second);
        SendMessageW(g_hComboRes2, CB_ADDSTRING, 0, (LPARAM)t.c_str());
    }
    if (g_resolutions.empty()) return;
    if (g_cfg.afterW < 640 || g_cfg.afterH < 480) {
        int cw, ch, cz;
        if (GetCurrentMode(cw, ch, cz)) { g_cfg.afterW = cw; g_cfg.afterH = ch; g_cfg.afterHz = cz; }
    }
    int sel = -1;
    for (size_t i = 0; i < g_resolutions.size(); i++) {
        if (g_resolutions[i].first == g_cfg.afterW && g_resolutions[i].second == g_cfg.afterH) { sel = (int)i; break; }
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
    g_cfg.afterW = g_resolutions[sel].first;
    g_cfg.afterH = g_resolutions[sel].second;
    FillAfterHz(g_cfg.afterW, g_cfg.afterH, g_cfg.afterHz, true);
}

static void OnAfterResChanged() {
    int idx = (int)SendMessageW(g_hComboRes2, CB_GETCURSEL, 0, 0);
    if (idx < 0 || idx >= (int)g_resolutions.size()) return;
    g_cfg.afterW = g_resolutions[idx].first;
    g_cfg.afterH = g_resolutions[idx].second;
    FillAfterHz(g_cfg.afterW, g_cfg.afterH, g_cfg.afterHz, true);
    SaveConfig();
}
static void OnAfterHzChanged() {
    int idx = (int)SendMessageW(g_hComboHz2, CB_GETCURSEL, 0, 0);
    if (idx < 0) return;
    wchar_t buf[32] = { 0 };
    SendMessageW(g_hComboHz2, CB_GETLBTEXT, (WPARAM)idx, (LPARAM)buf);
    g_cfg.afterHz = _wtoi(buf);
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
    std::wstring exe = g_cfg.gameExe;
    bool exists = !exe.empty() && PathExists(exe);
    std::wstring text, tip;
    if (exists) {
        text = exe;
        g_gameLabelColor = RGB(30, 130, 80);
        tip = exe;
    } else if (!exe.empty()) {
        text = L"上次路径已失效：" + ShortenPath(exe, 46) + L"，请重新检测";
        g_gameLabelColor = RGB(200, 110, 0);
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
    std::vector<std::wstring> names = SplitNames(g_cfg.procs);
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
    g_cfg.normalW = g_normalW;
    g_cfg.normalH = g_normalH;
    g_cfg.normalHz = g_normalHz;
    SaveConfig();
}

static void RestoreNormal(const std::wstring& reason) {
    if (g_normalValid) {
        int tw = g_normalW, th = g_normalH, tz = g_normalHz;
        if (g_cfg.afterFixed && g_cfg.afterW >= 640 && g_cfg.afterH >= 480) {
            tw = g_cfg.afterW; th = g_cfg.afterH; tz = g_cfg.afterHz;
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
    g_cfg.normalW = 0; g_cfg.normalH = 0; g_cfg.normalHz = 0;
    SaveConfig();
    UpdateCurrentLabel();
    SetStatus(L"已恢复分辨率 · 等待三角洲启动…", RGB(110, 120, 133));
}

static void Tick() {
    if (g_testMode) { g_altGameRunning = IsGameRunning(); return; }
    UpdateCurrentLabel();
    bool running = IsGameRunning();
    g_altGameRunning = running;
    if (running) g_goneSince = 0;

    if (!g_cfg.resEnabled || !g_cfg.masterEnabled) {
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
            if (!g_normalValid) { SetStatus(L"无法读取当前分辨率，暂不能切换", RGB(210, 60, 60)); return; }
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
                SetStatus(st.str(), RGB(30, 130, 80));
            } else {
                g_lastFailAttempt = now;
                ss << L"切换到 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz << L" 失败（错误码 " << r << L"：" << ErrText(r) << L"），10 秒后重试";
                Log(ss.str());
                SetStatus(L"切换到目标分辨率失败，10 秒后重试（详见日志）", RGB(210, 60, 60));
                if (!g_switchFailNotified) {
                    g_switchFailNotified = true;
                    std::wstring tip = std::wstring(L"切换到 ") + std::to_wstring(g_cfg.width) + L"\u00D7" + std::to_wstring(g_cfg.height) +
                        L"@" + std::to_wstring(g_cfg.hz) + L"Hz 失败：" + ErrText(r) + L"。10 秒后自动重试，详见日志。";
                    Balloon(kAppTitle, tip.c_str(), true);
                }
            }
        } else {
            SetStatus(L"已启用 · 等待三角洲启动…", RGB(110, 120, 133));
        }
        return;
    }

    if (running) {
        std::wostringstream st;
        st << L"三角洲运行中 · 已切换为 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz << L"（完全退出后恢复）";
        SetStatus(st.str(), RGB(30, 130, 80));
    } else {
        ULONGLONG now = GetTickCount64();
        if (g_goneSince == 0) g_goneSince = now;
        double elapsed = (double)(now - g_goneSince) / 1000.0;
        if (elapsed >= g_cfg.restoreDelay) {
            RestoreNormal(L"三角洲已完全退出");
        } else {
            int remain = (int)(g_cfg.restoreDelay - elapsed);
            if ((double)remain < (g_cfg.restoreDelay - elapsed)) remain++;
            std::wostringstream ss;
            ss << L"三角洲已退出 · " << remain << L" 秒后恢复原分辨率（期间重新启动则不恢复）";
            SetStatus(ss.str(), RGB(200, 110, 0));
        }
    }
}

static void ApplyEnabled(bool v) {
    if (g_cfg.resEnabled == v) return;
    g_cfg.resEnabled = v;
    SaveConfig();
    ChkSet(g_hChkEnable, v);
    if (!v) {
        if (g_switched) RestoreNormal(L"已停用自动切换");
        SetStatus(L"已停用 · 不会自动改分辨率", RGB(150, 150, 150));
        Log(L"已停用自动切换。");
    } else {
        g_goneSince = 0;
        g_lastFailAttempt = 0;
        SetStatus(L"已启用 · 等待三角洲启动…", RGB(110, 120, 133));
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
    std::vector<std::wstring> names = SplitNames(g_cfg.procs);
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
        if (!g_cfg.altEnabled || !g_cfg.masterEnabled || !g_altGameRunning) {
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
                        g_altPendingAt = GetTickCount64() + (ULONGLONG)g_cfg.altDelayMs;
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
    if (ms == g_cfg.altDelayMs) return;
    g_cfg.altDelayMs = ms;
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
    FormatDelaySec(g_cfg.altDelayMs, d);
    SetWindowTextW(g_hAltDelay, d);
}

static void UpdateAltCountLabel() {
    if (!g_hAltCount) return;
    wchar_t buf[128];
    swprintf(buf, 128, L"已帮你复位 Alt：%ld 次", g_altCount);
    SetWindowTextW(g_hAltCount, buf);
}

// Alt 防卡的 10ms 定时器按需启停：功能关着的时候不让 UI 线程每秒白醒 100 次
static void ApplyAltTimer() {
    if (!g_hwnd) return;
    if (g_cfg.altEnabled && g_altHook) SetTimer(g_hwnd, TIMER_ALT, 10, nullptr);
    else KillTimer(g_hwnd, TIMER_ALT);
}
static void ApplyAltEnabled(bool v) {
    if (g_cfg.altEnabled == v) return;
    g_cfg.altEnabled = v;
    ApplyAltTimer();
    g_altPendingAt = 0;
    g_altDown = false;
    g_altComboUsed = false;
    g_altWaitSince = 0;
    g_altIdleSince = 0;
    if (!v && g_altTapUpAt) { g_altTapUpAt = 0; SendAltEvent(false); }
    SaveConfig();
    ChkSet(g_hChkAlt, v);
    Log(v ? L"已启用 Alt 防卡。" : L"已停用 Alt 防卡。");
}

// 由 10ms 定时器驱动：到点补发 Alt 松开（mode=2 时补一次完整 Alt 按下+松开）。
// 补发前要满足：Alt 没被按着、没有其它键按着（连续 30ms 空闲）、三角洲在前台；
// 不满足就等，最多等 5 秒，超时放弃本次（下次松开 Alt 会重新触发）。
static void AltTick() {
    ULONGLONG now = GetTickCount64();
    if (g_altPendingAt && now >= g_altPendingAt) {
        if (!g_cfg.altEnabled || !g_cfg.masterEnabled || !g_altGameRunning || g_altDown ||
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
                if (g_cfg.altMode == 2) {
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
    try { *res = GameDetector::Detect(g_cfg.gameExe); } catch (...) {}
    CoUninitialize();
    PostMessageW(g_hwnd, WM_APP_DETECT_DONE, 0, (LPARAM)res);
    return 0;
}

static void OnDetectFinished(const std::wstring& exe) {
    g_detecting = false;
    EnableWindow(g_hBtnDetect, TRUE);
    SetWindowTextW(g_hBtnDetect, L"自动检测并应用");
    if (!exe.empty() && PathExists(exe)) {
        bool changed = LowerW(g_cfg.gameExe) != LowerW(exe);
        g_cfg.gameExe = exe;
        g_cfg.gameDir = DirNameOf(exe);
        g_cfg.procs = FileNameOf(exe);
        SaveConfig();
        g_lastFailAttempt = 0;
        UpdateGameLabel();
        Log(L"检测到游戏主程序：" + exe + (changed ? L"（已应用）" : L"（已是最新）"));
        // 检测后统一校验：安装目录 / 主程序 / 进程名 是否都对得上，三个模块共用这一份结果
        {
            std::wstring dir = g_cfg.gameDir, name = FileNameOf(exe);
            bool dirOk = IsDir(dir), exeOk = PathExists(exe);
            std::vector<std::wstring> pn = SplitNames(g_cfg.procs);
            bool nameOk = false;
            for (auto& n : pn) if (LowerW(FileNameOf(n)) == LowerW(name)) nameOk = true;
            bool running = IsGameRunning();
            Log(L"检测校验：安装目录 " + dir + (dirOk ? L" ✓" : L" ✗不存在") +
                L"；主程序 " + (exeOk ? L" ✓" : L" ✗不存在") +
                L"；进程名 " + g_cfg.procs + (nameOk ? L" ✓(语音/Alt防卡/分辨率共用)" : L" ✗未同步") +
                L"；游戏当前" + (running ? L"运行中" : L"未运行"));
            if (!dirOk || !exeOk || !nameOk)
                Log(L"提示：检测结果不完整，可启动一次游戏后重新点「自动检测并应用」。");
        }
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
    SetStatus(st.str(), RGB(45, 110, 220));
    std::wostringstream lg;
    lg << L"测试：" << cw << L"\u00D7" << ch << L"@" << cz << L" \u2192 " << g_cfg.width << L"\u00D7" << g_cfg.height << L"@" << g_cfg.hz << L"，3 秒后恢复";
    Log(lg.str());
    EnsureOnScreen();
    UpdateCurrentLabel();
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

    // 4) 只删本程序自己的配置文件与日志（白名单），绝不递归删程序目录：
    //    程序目录里还有 model\ 与 *.dll，而且用户可能把 exe 放在桌面等自己的目录里
    DeleteFileW((g_exeDir + L"\\config.ini").c_str());
    DeleteFileW(g_logFilePath.c_str());
    DeleteFileW((g_exeDir + L"\\helper.old.log").c_str());
    DeleteFileW((g_exeDir + L"\\vfa.selftest.txt").c_str());
    // 旧版「三角洲游戏助手」留下的 %APPDATA%\DeltaGameHelper 配置目录（只删这个固定子目录）
    wchar_t appdata[MAX_PATH];
    if (SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appdata) == S_OK) {
        std::wstring oldDir = std::wstring(appdata) + L"\\DeltaGameHelper";
        if (PathExists(oldDir) && IsDir(oldDir)) DeleteDirRecursive(oldDir);
    }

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
        L"· 删除配置文件 config.ini 与日志 helper.log / helper.old.log\n"
        L"· 删除开机自启项\n"
        L"· 正在使用游戏分辨率的话会先恢复\n\n"
        L"注意：model\\ 里的语音模型和 *.dll 运行库不会删除（避免误删同目录其它文件），\n"
        L"需要彻底清理请手动删除整个程序文件夹。\n\n"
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

// 真正退出：停表、恢复分辨率、去托盘、销毁窗口
static void QuitApp() {
    g_exiting = true;
    if (g_hwnd) { KillTimer(g_hwnd, TIMER_TICK); KillTimer(g_hwnd, TIMER_ALT); }
    if (g_testMode) { g_testMode = false; ApplyMode(g_testW, g_testH, g_testHz); }
    if (g_switched) RestoreNormal(L"程序退出");
    RemoveTray();
    if (g_hReward) { DestroyWindow(g_hReward); g_hReward = nullptr; }
    if (g_hwnd) DestroyWindow(g_hwnd);
}
static void ShowTrayMenu() {
    HMENU m = CreatePopupMenu();
    if (!m) return;
    AppendMenuW(m, MF_STRING, IDM_TRAY_OPEN, L"打开主界面");
    AppendMenuW(m, MF_STRING | (g_cfg.resEnabled ? MF_CHECKED : 0), IDM_TRAY_ENABLE, L"启用分辨率自动切换");
    AppendMenuW(m, MF_STRING | (g_cfg.altEnabled ? MF_CHECKED : 0), IDM_TRAY_ALT, L"启用 Alt 防卡");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_TRAY_EXIT, L"退出（恢复分辨率）");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (cmd == IDM_TRAY_OPEN) ShowMain();
    else if (cmd == IDM_TRAY_ENABLE) ApplyEnabled(!g_cfg.resEnabled);
    else if (cmd == IDM_TRAY_ALT) ApplyAltEnabled(!g_cfg.altEnabled);
    else if (cmd == IDM_TRAY_EXIT) { ApplyUiToConfig(); SaveConfig(); QuitApp(); }   // 退出前先把界面上没保存的改动写盘
}

// ------------------------------------------------------------ 界面构建
static HWND MkCtl(const wchar_t* cls, const std::wstring& text, DWORD style, DWORD ex, int x, int y, int w, int h, int id, HFONT f) {
    HWND c = CreateWindowExW(ex, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style,
        S(x), S(y), S(w), S(h), g_hwnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    if (c && f) SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
    return c;
}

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
    if (!g_cfg.switched || g_cfg.normalW < 640 || g_cfg.normalH < 480) {
        Log(L"命令行 --restore：没有“已切换未恢复”的记录，无需恢复。");
        if (!quiet)
            MessageBoxW(nullptr, L"没有找到“已切换但未恢复”的分辨率记录，无需恢复。\n\n如果当前分辨率不对，请在 Windows 设置 → 系统 → 显示 里改回。", kAppTitle, MB_OK | MB_ICONINFORMATION);
        return 0;
    }
    int tw = g_cfg.normalW, th = g_cfg.normalH, tz = g_cfg.normalHz;
    if (g_cfg.afterFixed && g_cfg.afterW >= 640 && g_cfg.afterH >= 480) {
        tw = g_cfg.afterW; th = g_cfg.afterH; tz = g_cfg.afterHz;
    }
    int r = ApplyMode(tw, th, tz);
    std::wostringstream ss;
    ss << L"命令行 --restore：";
    if (r == 0) {
        ss << L"已恢复 " << tw << L"\u00D7" << th << L"@" << tz;
        Log(ss.str());
        g_cfg.switched = false;
        g_cfg.normalW = g_cfg.normalH = g_cfg.normalHz = 0;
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
// ------------------------------------------------------------ 配置读写（合并版，配置跟着 exe 走）
static std::wstring ConfigDir() { return ExeDir(); }
static std::wstring ConfigPath() { return ConfigDir() + L"\\config.ini"; }

// 首次运行（没有 config.ini）：只读地迁移旧版「三角洲游戏助手」(%APPDATA%\DeltaGameHelper) 的设置
static void MigrateOldGameHelper() {
    wchar_t buf[MAX_PATH];
    if (SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, buf) != S_OK) return;
    std::string raw;
    if (!ReadAllBytes(std::wstring(buf) + L"\\DeltaGameHelper\\config.ini", raw)) return;
    std::wstring all = Utf8ToWide(raw);
    for (auto& line : SplitLines(all)) {
        std::wstring l = TrimW(line);
        if (l.empty() || l[0] == L'#' || l[0] == L';') continue;
        size_t eq = l.find(L'=');
        if (eq == std::wstring::npos || eq == 0) continue;
        std::wstring k = LowerW(TrimW(l.substr(0, eq)));
        std::wstring v = TrimW(l.substr(eq + 1));
        bool b = (v == L"1" || LowerW(v) == L"true");
        if (k == L"enabled") g_cfg.resEnabled = b;
        else if (k == L"alt_enabled") g_cfg.altEnabled = b;
        else if (k == L"alt_delay_ms") g_cfg.altDelayMs = _wtoi(v.c_str());
        else if (k == L"alt_mode") g_cfg.altMode = _wtoi(v.c_str());
        else if (k == L"width") g_cfg.width = _wtoi(v.c_str());
        else if (k == L"height") g_cfg.height = _wtoi(v.c_str());
        else if (k == L"hz") g_cfg.hz = _wtoi(v.c_str());
        else if (k == L"after_fixed") g_cfg.afterFixed = b;
        else if (k == L"after_width") g_cfg.afterW = _wtoi(v.c_str());
        else if (k == L"after_height") g_cfg.afterH = _wtoi(v.c_str());
        else if (k == L"after_hz") g_cfg.afterHz = _wtoi(v.c_str());
        else if (k == L"game_dir") g_cfg.gameDir = v;
        else if (k == L"game_exe") g_cfg.gameExe = v;
        else if (k == L"restore_delay") g_cfg.restoreDelay = _wtoi(v.c_str());
        else if (k == L"switched") g_cfg.switched = b;
        else if (k == L"normal_width") g_cfg.normalW = _wtoi(v.c_str());
        else if (k == L"normal_height") g_cfg.normalH = _wtoi(v.c_str());
        else if (k == L"normal_hz") g_cfg.normalHz = _wtoi(v.c_str());
        else if (k == L"processes") { if (!v.empty() && LowerW(v) != LowerW(kLauncherProcesses)) g_cfg.procs = v; }
    }
}

static void LoadConfig() {
    g_cfg = Config();
    std::string raw;
    if (!ReadAllBytes(ConfigPath(), raw)) {
        MigrateOldGameHelper();
    } else {
        std::wstring all = Utf8ToWide(raw);
        for (auto& line : SplitLines(all)) {
            std::wstring l = TrimW(line);
            if (l.empty() || l[0] == L'#' || l[0] == L';') continue;
            size_t eq = l.find(L'=');
            if (eq == std::wstring::npos || eq == 0) continue;
            std::wstring k = LowerW(TrimW(l.substr(0, eq)));
            std::wstring v = TrimW(l.substr(eq + 1));
            bool b = (v == L"1" || LowerW(v) == L"true");
            if (k == L"keywords") g_cfg.keywords = v;
            else if (k == L"key") g_cfg.key = v;
            else if (k == L"cooldown_ms") g_cfg.cooldownMs = _wtoi(v.c_str());
            else if (k == L"only_game") g_cfg.onlyGame = b;
            else if (k == L"fuzzy") g_cfg.fuzzy = b;
            else if (k == L"start_on_launch") g_cfg.startOnLaunch = b;
            else if (k == L"mic_index") g_cfg.micIndex = _wtoi(v.c_str());
            else if (k == L"processes") { if (!v.empty() && LowerW(v) != LowerW(kLauncherProcesses)) g_cfg.procs = v; }
            else if (k == L"hotkey") g_cfg.hotkey = v;
            else if (k == L"auto_mode") g_cfg.autoMode = b;
            else if (k == L"auto_delay_sec") g_cfg.autoDelaySec = _wtoi(v.c_str());
            else if (k == L"trigger_mode") g_cfg.triggerMode = _wtoi(v.c_str());
            else if (k == L"confirm_sec") g_cfg.confirmSec = _wtoi(v.c_str());
            else if (k == L"beep_volume") g_cfg.beepVolume = _wtoi(v.c_str());
            else if (k == L"voice_enabled") g_cfg.voiceEnabled = b;
            else if (k == L"cd_repeat") g_cfg.cdRepeat = _wtoi(v.c_str());
        else if (k == L"minimize_on_close") g_cfg.minimizeOnClose = b;
            else if (k == L"alt_enabled") g_cfg.altEnabled = b;
            else if (k == L"alt_delay_ms") g_cfg.altDelayMs = _wtoi(v.c_str());
            else if (k == L"alt_mode") g_cfg.altMode = _wtoi(v.c_str());
            else if (k == L"res_enabled") g_cfg.resEnabled = b;
            else if (k == L"width") g_cfg.width = _wtoi(v.c_str());
            else if (k == L"height") g_cfg.height = _wtoi(v.c_str());
            else if (k == L"hz") g_cfg.hz = _wtoi(v.c_str());
            else if (k == L"after_fixed") g_cfg.afterFixed = b;
            else if (k == L"after_width") g_cfg.afterW = _wtoi(v.c_str());
            else if (k == L"after_height") g_cfg.afterH = _wtoi(v.c_str());
            else if (k == L"after_hz") g_cfg.afterHz = _wtoi(v.c_str());
            else if (k == L"game_dir") g_cfg.gameDir = v;
            else if (k == L"game_exe") g_cfg.gameExe = v;
            else if (k == L"restore_delay") g_cfg.restoreDelay = _wtoi(v.c_str());
            else if (k == L"switched") g_cfg.switched = b;
            else if (k == L"normal_width") g_cfg.normalW = _wtoi(v.c_str());
            else if (k == L"normal_height") g_cfg.normalH = _wtoi(v.c_str());
            else if (k == L"normal_hz") g_cfg.normalHz = _wtoi(v.c_str());
        }
    }
    if (g_cfg.cooldownMs < 0) g_cfg.cooldownMs = 0;
    if (g_cfg.cooldownMs > 60000) g_cfg.cooldownMs = 60000;
    if (g_cfg.autoDelaySec < 0) g_cfg.autoDelaySec = 0;
    if (g_cfg.autoDelaySec > 600) g_cfg.autoDelaySec = 600;
    if (g_cfg.beepVolume < 0) g_cfg.beepVolume = 0;
    if (g_cfg.beepVolume > 100) g_cfg.beepVolume = 100;
    if (g_cfg.triggerMode != 1) g_cfg.triggerMode = 0;
    if (g_cfg.confirmSec < 1) g_cfg.confirmSec = 15;
    if (g_cfg.confirmSec > 600) g_cfg.confirmSec = 600;
    if (g_cfg.cdRepeat != 1) g_cfg.cdRepeat = 0;
    if (g_cfg.altDelayMs < 20) g_cfg.altDelayMs = 20;
    if (g_cfg.altDelayMs > 5000) g_cfg.altDelayMs = 5000;
    if (g_cfg.altMode != 1 && g_cfg.altMode != 2) g_cfg.altMode = 1;
    if (g_cfg.width < 640 || g_cfg.height < 480) { g_cfg.width = 1920; g_cfg.height = 1080; }
    if (g_cfg.hz < 30) g_cfg.hz = 60;
    if (g_cfg.restoreDelay < 1) g_cfg.restoreDelay = 1;
    if (g_cfg.procs.empty()) g_cfg.procs = kDefaultProcess;
    if (g_cfg.normalW < 640 || g_cfg.normalH < 480) { g_cfg.switched = false; g_cfg.normalW = g_cfg.normalH = g_cfg.normalHz = 0; }
    if (g_cfg.afterW < 640 || g_cfg.afterH < 480) { g_cfg.afterW = 0; g_cfg.afterH = 0; g_cfg.afterHz = 0; }
    g_cfg.masterEnabled = true; // 界面上已取消「总开关」，老配置里写 0 也一律视为启用
}

static void SaveConfig() {
    Config c;
    { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; g_snap = c; }   // 顺手刷新给 worker 线程读的快照
    std::wostringstream ss;
    ss << L"# Delta Game Voice Assistant config\r\n";
    ss << L"# ---- 语音助手\r\n";
    ss << L"keywords=" << c.keywords << L"\r\n";
    ss << L"key=" << c.key << L"\r\n";
    ss << L"cooldown_ms=" << c.cooldownMs << L"\r\n";
    ss << L"only_game=" << (c.onlyGame ? 1 : 0) << L"\r\n";
    ss << L"fuzzy=" << (c.fuzzy ? 1 : 0) << L"\r\n";
    ss << L"start_on_launch=" << (c.startOnLaunch ? 1 : 0) << L"\r\n";
    ss << L"mic_index=" << c.micIndex << L"\r\n";
    ss << L"processes=" << c.procs << L"\r\n";
    ss << L"hotkey=" << c.hotkey << L"\r\n";
    ss << L"auto_mode=" << (c.autoMode ? 1 : 0) << L"\r\n";
    ss << L"auto_delay_sec=" << c.autoDelaySec << L"\r\n";
    ss << L"trigger_mode=" << c.triggerMode << L"\r\n";
    ss << L"confirm_sec=" << c.confirmSec << L"\r\n";
    ss << L"beep_volume=" << c.beepVolume << L"\r\n";
    ss << L"voice_enabled=" << (c.voiceEnabled ? 1 : 0) << L"\r\n";
    ss << L"cd_repeat=" << c.cdRepeat << L"\r\n";
    ss << L"minimize_on_close=" << (c.minimizeOnClose ? 1 : 0) << L"\r\n";
    ss << L"# ---- Alt 防卡\r\n";
    ss << L"alt_enabled=" << (c.altEnabled ? 1 : 0) << L"\r\n";
    ss << L"alt_delay_ms=" << c.altDelayMs << L"\r\n";
    ss << L"alt_mode=" << c.altMode << L"\r\n";
    ss << L"# ---- 分辨率自动切换\r\n";
    ss << L"res_enabled=" << (c.resEnabled ? 1 : 0) << L"\r\n";
    ss << L"width=" << c.width << L"\r\n";
    ss << L"height=" << c.height << L"\r\n";
    ss << L"hz=" << c.hz << L"\r\n";
    ss << L"after_fixed=" << (c.afterFixed ? 1 : 0) << L"\r\n";
    ss << L"after_width=" << c.afterW << L"\r\n";
    ss << L"after_height=" << c.afterH << L"\r\n";
    ss << L"after_hz=" << c.afterHz << L"\r\n";
    ss << L"game_dir=" << c.gameDir << L"\r\n";
    ss << L"game_exe=" << c.gameExe << L"\r\n";
    ss << L"restore_delay=" << c.restoreDelay << L"\r\n";
    ss << L"switched=" << (c.switched ? 1 : 0) << L"\r\n";
    ss << L"normal_width=" << c.normalW << L"\r\n";
    ss << L"normal_height=" << c.normalH << L"\r\n";
    ss << L"normal_hz=" << c.normalHz << L"\r\n";
    ss << L"# ---- 全局\r\n";
    ss << L"master_enabled=" << (c.masterEnabled ? 1 : 0) << L"\r\n";
    WriteAllBytes(ConfigPath(), WideToUtf8(ss.str()));
}
// ---------------------------------------------------------------- 字符串工具
static std::string WToU8(const std::wstring &w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
static std::wstring U8ToW(const std::string &s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
static std::wstring VTrimW(const std::wstring &s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return s.substr(a, b - a);
}
static std::wstring ToLowerW(std::wstring s) {
    for (auto &c : s) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    return s;
}
// 从 vosk 返回的 JSON 中抓字符串字段（非严格解析，够用）
static std::wstring ExtractJsonField(const char *js, const char *key) {
    if (!js) return L"";
    std::string pat = std::string("\"") + key + "\"";
    const char *p = strstr(js, pat.c_str());
    if (!p) return L"";
    p = strchr(p + pat.size(), ':');
    if (!p) return L"";
    p = strchr(p, '"');
    if (!p) return L"";
    ++p;
    std::string out;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            ++p;
            if (*p == 'u') { out += "\\u"; }
            else { out += *p; }
        } else out += *p;
        ++p;
    }
    return U8ToW(out);
}
static std::wstring FmtTime(const SYSTEMTIME &st) {
    wchar_t b[32];
    swprintf(b, 32, L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
    return b;
}
static std::wstring NowTime() {
    SYSTEMTIME st; GetLocalTime(&st);
    return FmtTime(st);
}

// ---------------------------------------------------------------- 拼音/匹配
static void InitPinyin() {
    const wchar_t *p = kPinyinData;
    while (*p) {
        const wchar_t *nl = wcschr(p, L'\n');
        const wchar_t *end = nl ? nl : p + wcslen(p);
        const wchar_t *eq = wcschr(p, L'=');
        if (eq && eq < end) {
            std::wstring py(eq + 1, end);
            g_py[*p] = py;
        }
        if (!nl) break;
        p = nl + 1;
    }
}
static std::wstring PinyinOf(const std::wstring &norm) {
    std::wstring out;
    out.reserve(norm.size() * 4);
    for (wchar_t c : norm) {
        auto it = g_py.find(c);
        if (it != g_py.end()) out += it->second;
    }
    return out;
}
static bool IsCjk(wchar_t c) {
    return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0xF900 && c <= 0xFAFF);
}
static std::wstring NormalizeText(const std::wstring &s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        if (IsCjk(c)) out += c;
        else if (c >= L'a' && c <= L'z') out += c;
        else if (c >= L'0' && c <= L'9') out += c;
        else if (c >= L'A' && c <= L'Z') out += (wchar_t)(c - L'A' + L'a');
    }
    return out;
}
static int EditDist(const wchar_t *a, int na, const wchar_t *b, int nb) {
    static int d[256];
    if (na > 250 || nb > 250) return 999;
    for (int j = 0; j <= nb; ++j) d[j] = j;
    for (int i = 1; i <= na; ++i) {
        int prev = d[0];
        d[0] = i;
        for (int j = 1; j <= nb; ++j) {
            int cur = d[j];
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int v = std::min(std::min(d[j] + 1, d[j - 1] + 1), prev + cost);
            d[j] = v;
            prev = cur;
        }
    }
    return d[nb];
}
static bool MatchText(const std::wstring &norm, const std::wstring &kwNorm, bool fuzzy) {
    if (norm.empty() || kwNorm.empty()) return false;
    if (norm.find(kwNorm) != std::wstring::npos) return true;
    if (!fuzzy) return false;
    std::wstring kp = PinyinOf(kwNorm);
    if (kp.empty()) return false;
    std::wstring tp = PinyinOf(norm);
    if (tp.empty()) return false;
    if (tp.find(kp) != std::wstring::npos) return true;
    int klen = (int)kp.size();
    int tol = (klen >= 5) ? 1 : 0;
    int tlen = (int)tp.size();
    for (int len = std::max(1, klen - 1); len <= klen + 1; ++len) {
        for (int i = 0; i + len <= tlen; ++i) {
            if (EditDist(tp.c_str() + i, len, kp.c_str(), klen) <= tol) return true;
        }
    }
    return false;
}
// 用预处理好的关键词做匹配（kwPy 已缓存，文本拼音 tp 惰性计算一次供多个关键词复用）
static bool MatchOnePrepared(const std::wstring &norm, const std::wstring &kwNorm, const std::wstring &kwPy,
                             std::wstring &tp, bool &tpReady, bool fuzzy) {
    if (norm.empty() || kwNorm.empty()) return false;
    if (norm.find(kwNorm) != std::wstring::npos) return true;
    if (!fuzzy || kwPy.empty()) return false;
    if (!tpReady) { tp = PinyinOf(norm); tpReady = true; }
    if (tp.empty()) return false;
    if (tp.find(kwPy) != std::wstring::npos) return true;
    int klen = (int)kwPy.size();
    int tol = (klen >= 5) ? 1 : 0;
    int tlen = (int)tp.size();
    for (int len = std::max(1, klen - 1); len <= klen + 1; ++len) {
        for (int i = 0; i + len <= tlen; ++i) {
            if (EditDist(tp.c_str() + i, len, kwPy.c_str(), klen) <= tol) return true;
        }
    }
    return false;
}
static std::vector<std::wstring> SplitKeywords(const std::wstring &s) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t c : s) {
        if (c == L',' || c == 0xFF0C || c == 0x3001 || c == L';' || c == 0xFF1B ||
            c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'/' || c == L'|') {
            if (!cur.empty()) { out.push_back(cur); cur.clear(); }
        } else cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// ---------------------------------------------------------------- 键名解析/发送
struct KeyTap {
    bool valid = false;
    bool isMouse = false;
    int mouse = 0; // 1=左 2=右 3=中 4=x1 5=x2
    WORD vk = 0;
    bool modCtrl = false, modShift = false, modAlt = false;
};
static bool IsExtVk(WORD vk) {
    switch (vk) {
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
        case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
        case VK_PRIOR: case VK_NEXT: case VK_RCONTROL: case VK_RMENU:
        case VK_DIVIDE: case VK_NUMLOCK: case VK_LWIN: case VK_RWIN:
        case VK_APPS: case VK_SNAPSHOT:
            return true;
        default: return false;
    }
}
static WORD VkFromName(const std::wstring &n) {
    if (n.empty()) return 0;
    if (n.size() == 1) {
        wchar_t c = n[0];
        if (c >= L'a' && c <= L'z') return (WORD)(c - L'a' + L'A');
        if (c >= L'0' && c <= L'9') return (WORD)c;
        switch (c) {
            case L'-': return VK_OEM_MINUS;
            case L'=': return VK_OEM_PLUS;
            case L'[': return VK_OEM_4;
            case L']': return VK_OEM_6;
            case L'\\': return VK_OEM_5;
            case L';': return VK_OEM_1;
            case L'\'': return VK_OEM_7;
            case L',': return VK_OEM_COMMA;
            case L'.': return VK_OEM_PERIOD;
            case L'/': return VK_OEM_2;
            case L'`': return VK_OEM_3;
        }
        return 0;
    }
    if (n.size() >= 2 && n[0] == L'f') {
        wchar_t *end = nullptr;
        long v = wcstol(n.c_str() + 1, &end, 10);
        if (end && *end == 0 && v >= 1 && v <= 24) return (WORD)(VK_F1 + v - 1);
    }
    if (n == L"plus" || n == L"add") return VK_OEM_PLUS;
    if (n == L"minus" || n == L"subtract") return VK_OEM_MINUS;
    if (n == L"space" || n == L"空格") return VK_SPACE;
    if (n == L"enter" || n == L"return" || n == L"回车") return VK_RETURN;
    if (n == L"tab") return VK_TAB;
    if (n == L"esc" || n == L"escape") return VK_ESCAPE;
    if (n == L"backspace" || n == L"bs") return VK_BACK;
    if (n == L"del" || n == L"delete") return VK_DELETE;
    if (n == L"ins" || n == L"insert") return VK_INSERT;
    if (n == L"home") return VK_HOME;
    if (n == L"end") return VK_END;
    if (n == L"pgup" || n == L"pageup") return VK_PRIOR;
    if (n == L"pgdn" || n == L"pagedown") return VK_NEXT;
    if (n == L"up") return VK_UP;
    if (n == L"down") return VK_DOWN;
    if (n == L"left") return VK_LEFT;
    if (n == L"right") return VK_RIGHT;
    if (n == L"caps" || n == L"capslock") return VK_CAPITAL;
    if (n == L"shift") return VK_SHIFT;
    if (n == L"ctrl" || n == L"control") return VK_CONTROL;
    if (n == L"alt" || n == L"menu") return VK_MENU;
    if (n == L"win") return VK_LWIN;
    if (n == L"print" || n == L"prtsc" || n == L"printscreen") return VK_SNAPSHOT;
    return 0;
}
static KeyTap ParseKey(const std::wstring &raw) {
    KeyTap k;
    std::wstring s = ToLowerW(VTrimW(raw));
    if (s.empty()) return k;

    std::wstring low = s;
    if (low == L"mouse_left" || low == L"mouse_l" || low == L"lmb" || low == L"mouse1") { k.isMouse = true; k.mouse = 1; k.valid = true; return k; }
    if (low == L"mouse_right" || low == L"mouse_r" || low == L"rmb" || low == L"mouse2") { k.isMouse = true; k.mouse = 2; k.valid = true; return k; }
    if (low == L"mouse_middle" || low == L"mouse_mid" || low == L"mmb" || low == L"mouse3") { k.isMouse = true; k.mouse = 3; k.valid = true; return k; }
    if (low == L"mouse_x1" || low == L"mouse4" || low == L"xbutton1" || low == L"mouse_back") { k.isMouse = true; k.mouse = 4; k.valid = true; return k; }
    if (low == L"mouse_x2" || low == L"mouse5" || low == L"xbutton2" || low == L"mouse_forward") { k.isMouse = true; k.mouse = 5; k.valid = true; return k; }

    // 按 + 拆分
    std::vector<std::wstring> parts;
    std::wstring cur;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'+') {
            if (cur.empty()) {
                // "+" 本身
                parts.push_back(L"+");
            } else {
                parts.push_back(cur);
                cur.clear();
            }
        } else cur += s[i];
    }
    if (!cur.empty()) parts.push_back(cur);
    if (parts.empty()) return k;

    WORD mainVk = 0;
    for (auto &part : parts) {
        std::wstring t = VTrimW(part);
        if (t.empty()) continue;
        if (t == L"ctrl" || t == L"control") { k.modCtrl = true; continue; }
        if (t == L"shift") { k.modShift = true; continue; }
        if (t == L"alt" || t == L"menu") { k.modAlt = true; continue; }
        if (t == L"+") { mainVk = VK_OEM_PLUS; continue; }
        WORD vk = VkFromName(t);
        if (vk) mainVk = vk;
    }
    if (!mainVk) return k;
    k.vk = mainVk;
    k.valid = true;
    return k;
}
// 按住时长：每次 80~120ms 随机（v1.5 起不可自定义）
static int RandHoldMs() {
    static thread_local std::mt19937 rng((unsigned)(GetTickCount64() & 0xFFFFFFFFu) ^ (unsigned)(GetCurrentThreadId() * 2654435761u));
    std::uniform_int_distribution<int> d(80, 120);
    return d(rng);
}
// 发送一次按键/鼠标点击；返回是否全部注入成功（失败时 errOut 带回 GetLastError，holdUsed 带回本次随机按住时长）
static bool SendKeyTap(const KeyTap &k, DWORD *errOut, int *holdUsed = nullptr) {
    if (errOut) *errOut = 0;
    if (!k.valid) return false;
    int holdMs = RandHoldMs();
    if (holdUsed) *holdUsed = holdMs;

    auto mkin = [](WORD vk, bool down) {
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = 0;
        in.ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
        in.ki.dwFlags = KEYEVENTF_SCANCODE | (down ? 0 : KEYEVENTF_KEYUP) |
                        (IsExtVk(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
        return in;
    };
    auto send = [&](const std::vector<INPUT> &v) -> bool {
        if (v.empty()) return true;
        UINT n = SendInput((UINT)v.size(), const_cast<INPUT *>(v.data()), sizeof(INPUT));
        if (n != (UINT)v.size()) { if (errOut) *errOut = GetLastError(); return false; }
        return true;
    };

    if (k.isMouse) {
        std::vector<INPUT> pre;
        if (k.modCtrl) pre.push_back(mkin(VK_CONTROL, true));
        if (k.modShift) pre.push_back(mkin(VK_SHIFT, true));
        if (k.modAlt) pre.push_back(mkin(VK_MENU, true));
        INPUT mid{};
        mid.type = INPUT_MOUSE;
        switch (k.mouse) {
            case 1: mid.mi.dwFlags = MOUSEEVENTF_LEFTDOWN; break;
            case 2: mid.mi.dwFlags = MOUSEEVENTF_RIGHTDOWN; break;
            case 3: mid.mi.dwFlags = MOUSEEVENTF_MIDDLEDOWN; break;
            case 4: mid.mi.dwFlags = MOUSEEVENTF_XDOWN; mid.mi.mouseData = XBUTTON1; break;
            case 5: mid.mi.dwFlags = MOUSEEVENTF_XDOWN; mid.mi.mouseData = XBUTTON2; break;
        }
        INPUT rel{};
        rel.type = INPUT_MOUSE;
        switch (k.mouse) {
            case 1: rel.mi.dwFlags = MOUSEEVENTF_LEFTUP; break;
            case 2: rel.mi.dwFlags = MOUSEEVENTF_RIGHTUP; break;
            case 3: rel.mi.dwFlags = MOUSEEVENTF_MIDDLEUP; break;
            case 4: rel.mi.dwFlags = MOUSEEVENTF_XUP; rel.mi.mouseData = XBUTTON1; break;
            case 5: rel.mi.dwFlags = MOUSEEVENTF_XUP; rel.mi.mouseData = XBUTTON2; break;
        }
        std::vector<INPUT> post;
        if (k.modAlt) post.push_back(mkin(VK_MENU, false));
        if (k.modShift) post.push_back(mkin(VK_SHIFT, false));
        if (k.modCtrl) post.push_back(mkin(VK_CONTROL, false));

        std::vector<INPUT> midv(1, mid), relv(1, rel);
        bool ok = send(pre) && send(midv);
        Sleep(holdMs);
        ok = send(relv) && ok;
        ok = send(post) && ok;
        return ok;
    }

    std::vector<INPUT> down;
    if (k.modCtrl) down.push_back(mkin(VK_CONTROL, true));
    if (k.modShift) down.push_back(mkin(VK_SHIFT, true));
    if (k.modAlt) down.push_back(mkin(VK_MENU, true));
    down.push_back(mkin(k.vk, true));
    std::vector<INPUT> up;
    up.push_back(mkin(k.vk, false));
    if (k.modAlt) up.push_back(mkin(VK_MENU, false));
    if (k.modShift) up.push_back(mkin(VK_SHIFT, false));
    if (k.modCtrl) up.push_back(mkin(VK_CONTROL, false));

    bool ok = send(down);
    Sleep(holdMs);
    ok = send(up) && ok;
    return ok;
}

// 当前进程是否以管理员（提升）权限运行
static bool IsProcessElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION te{};
    DWORD sz = sizeof(te);
    bool ok = GetTokenInformation(tok, TokenElevation, &te, sz, &sz) && te.TokenIsElevated != 0;
    CloseHandle(tok);
    return ok;
}
// ---------------------------------------------------------------- 提示音（可调音量）
// 生成内存 WAV：16bit / 单声道 / 44.1k，freqs[] 各响 durs[] 毫秒，音之间静音 gapMs
static void BuildToneWav(std::vector<BYTE> &out, const int *freqs, const int *durs, int n, int gapMs, int volume) {
    const int sr = 44100;
    int vol = volume < 0 ? 0 : (volume > 100 ? 100 : volume);
    double amp = 0.9 * vol / 100.0;
    std::vector<short> pcm;
    pcm.reserve(sr);
    for (int i = 0; i < n; ++i) {
        int ns = sr * durs[i] / 1000;
        int fade = std::min(ns / 4, sr * 5 / 1000);
        for (int s = 0; s < ns; ++s) {
            double env = 1.0;
            if (s < fade) env = (double)s / fade;
            else if (s > ns - fade) env = (double)(ns - s) / fade;
            double v = sin(2.0 * 3.14159265358979 * freqs[i] * s / sr) * env * amp;
            pcm.push_back((short)(v * 32767.0));
        }
        if (i + 1 < n && gapMs > 0) pcm.insert(pcm.end(), (size_t)(sr * gapMs / 1000), 0);
    }
    DWORD dataBytes = (DWORD)(pcm.size() * 2);
    out.resize(44 + dataBytes);
    BYTE *p = out.data();
    auto wr32 = [&](int off, DWORD v) { memcpy(p + off, &v, 4); };
    auto wr16 = [&](int off, WORD v) { memcpy(p + off, &v, 2); };
    memcpy(p, "RIFF", 4); wr32(4, 36 + dataBytes); memcpy(p + 8, "WAVE", 4);
    memcpy(p + 12, "fmt ", 4); wr32(16, 16); wr16(20, 1); wr16(22, 1);
    wr32(24, sr); wr32(28, sr * 2); wr16(32, 2); wr16(34, 16);
    memcpy(p + 36, "data", 4); wr32(40, dataBytes);
    memcpy(p + 44, pcm.data(), dataBytes);
}
static void RebuildToneWavs() {
    PlaySoundW(nullptr, nullptr, 0);   // 先停掉正在播的提示音：下面会重建缓冲区，SND_MEMORY 还在播就悬空了
    int vol;
    { std::lock_guard<std::mutex> lk(g_cfgMu); vol = g_cfg.beepVolume; }
    const int f1[1] = {1000}, d1[1] = {90};
    const int f2[1] = {700}, d2[1] = {120};
    const int f3[2] = {1000, 700}, d3[2] = {140, 170};
    BuildToneWav(g_wavStart, f1, d1, 1, 0, vol);
    BuildToneWav(g_wavEnd, f2, d2, 1, 0, vol);
    BuildToneWav(g_wavPreview, f3, d3, 2, 240, vol);
}
static void PlayTone(const std::vector<BYTE> &wav) {
    if (!wav.empty()) PlaySoundW((LPCWSTR)wav.data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}
// ---------------------------------------------------------------- 前台进程
// 把进程名列表（分号/逗号分隔，可带路径）拆成小写 basename 列表
static std::vector<std::wstring> ParseProcsList(const std::wstring &procs) {
    std::vector<std::wstring> out;
    std::wstring list = procs;
    for (auto &ch : list) if (ch == L',' || ch == 0xFF0C || ch == L'|' || ch == L'\n') ch = L';';
    size_t start = 0;
    while (start <= list.size()) {
        size_t semi = list.find(L';', start);
        std::wstring item = VTrimW(list.substr(start, semi == std::wstring::npos ? std::wstring::npos : semi - start));
        if (!item.empty()) {
            size_t sl = item.find_last_of(L"\\/");
            if (sl != std::wstring::npos) item = item.substr(sl + 1);
            out.push_back(ToLowerW(item));
        }
        if (semi == std::wstring::npos) break;
        start = semi + 1;
    }
    return out;
}
static bool VoiceForegroundIsGame(const Config &c) {
    std::vector<std::wstring> names = ParseProcsList(c.procs);
    if (names.empty()) return true;
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (!pid) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    WCHAR path[1024];
    DWORD n = 1024;
    bool ok = QueryFullProcessImageNameW(h, 0, path, &n) != 0;
    CloseHandle(h);
    if (!ok) return false;
    const wchar_t *base = path;
    for (const wchar_t *p = path; *p; ++p) if (*p == L'\\' || *p == L'/') base = p + 1;
    std::wstring exe = ToLowerW(base);
    for (auto &nm : names) if (nm == exe) return true;
    return false;
}
// 遍历全部进程：三角洲是否在运行（自动检测用）
static bool GameProcessPresent(const Config &c) {
    std::vector<std::wstring> names = ParseProcsList(c.procs);
    if (names.empty()) return false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            std::wstring exe = ToLowerW(pe.szExeFile);
            for (auto &nm : names) if (nm == exe) { found = true; break; }
            if (found) break;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}
// 自定义快捷键（ctrl+alt+f9 之类）→ 修饰键 + 主键
static bool ParseHotkey(const std::wstring &raw, UINT &mods, UINT &vk) {
    mods = 0; vk = 0;
    std::wstring s = ToLowerW(VTrimW(raw));
    if (s.empty()) return false;
    std::vector<std::wstring> parts;
    std::wstring cur;
    for (wchar_t c : s) {
        if (c == L'+') { if (!cur.empty()) { parts.push_back(cur); cur.clear(); } }
        else cur += c;
    }
    if (!cur.empty()) parts.push_back(cur);
    for (auto &part : parts) {
        std::wstring t = VTrimW(part);
        if (t.empty()) continue;
        if (t == L"ctrl" || t == L"control") { mods |= MOD_CONTROL; continue; }
        if (t == L"shift") { mods |= MOD_SHIFT; continue; }
        if (t == L"alt" || t == L"menu") { mods |= MOD_ALT; continue; }
        if (t == L"win" || t == L"super") { mods |= MOD_WIN; continue; }
        WORD v = VkFromName(t);
        if (v) vk = v;
    }
    return vk != 0;
}

// ---------------------------------------------------------------- 音频
struct AudioIn {
    HWAVEIN h = nullptr;
    HANDLE evt = nullptr;
    int rate = 0, ch = 0;
    static const int NBUF = 8;
    static const int MS_PER_BUF = 20;
    WAVEHDR hdr[NBUF];
    std::vector<BYTE> bufs[NBUF];
    bool opened = false;
};
static bool OpenAudio(AudioIn &a, int devIndex, std::wstring &err) {
    a.evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!a.evt) { err = L"创建事件失败"; return false; }
    static const int combos[][2] = {{16000, 1}, {48000, 1}, {44100, 1}, {48000, 2}, {44100, 2}};
    bool ok = false;
    for (auto &cb : combos) {
        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = (WORD)cb[1];
        wf.nSamplesPerSec = (DWORD)cb[0];
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = (WORD)(wf.nChannels * wf.wBitsPerSample / 8);
        wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
        MMRESULT r = waveInOpen(&a.h, devIndex < 0 ? WAVE_MAPPER : (UINT)devIndex, &wf,
                                (DWORD_PTR)a.evt, 0, CALLBACK_EVENT);
        if (r == MMSYSERR_NOERROR) { a.rate = cb[0]; a.ch = cb[1]; ok = true; break; }
    }
    if (!ok) { err = L"无法打开麦克风（格式不被支持或设备被占用）"; return false; }
    for (int i = 0; i < AudioIn::NBUF; ++i) {
        size_t n = (size_t)(a.rate * AudioIn::MS_PER_BUF / 1000) * a.ch * 2;
        a.bufs[i].resize(n);
        a.hdr[i] = {};
        a.hdr[i].lpData = (LPSTR)a.bufs[i].data();
        a.hdr[i].dwBufferLength = (DWORD)n;
        waveInPrepareHeader(a.h, &a.hdr[i], sizeof(WAVEHDR));
        waveInAddBuffer(a.h, &a.hdr[i], sizeof(WAVEHDR));
    }
    waveInStart(a.h);
    a.opened = true;
    return true;
}
static void CloseAudio(AudioIn &a) {
    if (a.h) {
        waveInStop(a.h);
        waveInReset(a.h);
        for (int i = 0; i < AudioIn::NBUF; ++i) {
            if (a.hdr[i].lpData) waveInUnprepareHeader(a.h, &a.hdr[i], sizeof(WAVEHDR));
        }
        waveInClose(a.h);
        a.h = nullptr;
    }
    if (a.evt) { CloseHandle(a.evt); a.evt = nullptr; }
    a.opened = false;
}
// 立体声/重采样 → 16k 单声道 16bit
static void AppendDownsampled(const short *pcm, size_t nSamples, int ch, int rate, std::vector<short> &out) {
    if (ch == 1 && rate == 16000) {
        out.insert(out.end(), pcm, pcm + nSamples);
        return;
    }
    size_t n = nSamples / (size_t)ch;
    if (n < 2) return;
    std::vector<float> mono(n);
    for (size_t i = 0; i < n; ++i) {
        float s = 0;
        for (int c = 0; c < ch; ++c) s += pcm[i * ch + c];
        mono[i] = s / ch;
    }
    double step = (double)rate / 16000.0;
    double pos = 0.0;
    while (pos + 1.0 < (double)n) {
        size_t i = (size_t)pos;
        double frac = pos - (double)i;
        float v = (float)(mono[i] * (1.0 - frac) + mono[i + 1] * frac);
        if (v > 32767.0f) v = 32767.0f;
        if (v < -32768.0f) v = -32768.0f;
        out.push_back((short)v);
        pos += step;
    }
}

// ---------------------------------------------------------------- WAV（自测用）
static bool LoadWav16k(const std::wstring &path, std::vector<short> &out, std::wstring &info) {
    FILE *f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 44) { fclose(f); return false; }
    std::vector<char> bytes((size_t)sz);
    fread(bytes.data(), 1, (size_t)sz, f);
    fclose(f);
    const char *d = bytes.data();
    int rate = 0, ch = 0, bits = 0;
    size_t dataOff = 0, dataLen = 0;
    size_t i = 12;
    while (i + 8 <= bytes.size()) {
        uint32_t cs = 0;
        memcpy(&cs, d + i + 4, 4);
        if (!memcmp(d + i, "fmt ", 4) && cs >= 16) {
            memcpy(&ch, d + i + 10, 2);
            uint32_t sr; memcpy(&sr, d + i + 12, 4); rate = (int)sr;
            memcpy(&bits, d + i + 22, 2);
        } else if (!memcmp(d + i, "data", 4)) {
            dataOff = i + 8;
            dataLen = cs;
            if (dataOff + dataLen > bytes.size()) dataLen = bytes.size() - dataOff;
            break;
        }
        i += 8 + cs + (cs & 1);
    }
    if (!dataOff || bits != 16 || rate <= 0 || ch <= 0) return false;
    const short *s = (const short *)(d + dataOff);
    size_t n = dataLen / 2;
    AppendDownsampled(s, n, ch, rate, out);
    wchar_t b[64];
    swprintf(b, 64, L"%d Hz %d ch", rate, ch);
    info = b;
    return true;
}

// ---------------------------------------------------------------- 识别线程
static void UpdateRunUi();

static void WorkerMain() {
    SetCurrentDirectoryW(g_exeDir.c_str());
    // worker 线程只读快照 g_snap（在 g_cfgMu 内读写），不直接读 UI 线程会改的 g_cfg
    Config cfg;
    { std::lock_guard<std::mutex> lk(g_cfgMu); cfg = g_snap; }

    PostStatus(L"● 正在加载语音模型...");
    std::string modelU8 = kModelRel;
    VoskModel *model = vosk_model_new(modelU8.c_str());
    if (!model) {
        PostLog(L"模型加载失败：" + g_modelDir);
        PostStatus(L"● 已停止：模型加载失败");
        g_running = false;
        g_workerAlive = false;
        PostMessageW(g_hwnd, VWM_TRIGGER, 0, 0);
        return;
    }
    vosk_set_log_level(-1);

    if (!g_running) { vosk_model_free(model); g_workerAlive = false; return; }

    AudioIn audio;
    int micIdx = cfg.micIndex;
    std::wstring err;
    if (!OpenAudio(audio, micIdx, err)) {
        PostLog(err);
        PostStatus(L"● 已停止：" + err);
        vosk_model_free(model);
        g_running = false;
        g_workerAlive = false;
        PostMessageW(g_hwnd, VWM_TRIGGER, 0, 0);
        return;
    }

    VoskRecognizer *rec = vosk_recognizer_new(model, 16000.0f);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); // 让游戏优先

    PostLog(L"语音识别已就绪，麦克风：" + std::to_wstring(audio.rate) + L" Hz / " +
            std::to_wstring(audio.ch) + L" 声道");
    PostStatus(L"● 监听中");

    std::vector<short> pending;
    pending.reserve(16000);
    std::wstring lastPartialNorm;
    int utteranceId = 0;      // 语音段号：每出一句 final 后 +1
    int hitUtterance = -1;    // 倒计时模式：已命中过的段落号（同一段语音只算一次）
    std::wstring cachedKwRaw;
    struct KPrep { std::wstring norm; std::wstring py; };
    std::vector<KPrep> kwPrep;
    unsigned long long lastHeardPost = 0;
    unsigned long long lastSpeechTick = GetTickCount64();
    unsigned long long lastRebuildTick = GetTickCount64();

    auto handleText = [&](const std::wstring &text, bool isFinal) {
        if (text.empty()) return;
        lastSpeechTick = GetTickCount64();
        std::wstring norm = NormalizeText(text);
        if (norm.empty()) return;
        if (!isFinal && norm == lastPartialNorm) return; // 同样的 partial 不重复判
        if (!isFinal) lastPartialNorm = norm;

        unsigned long long tnow = GetTickCount64();
        if (isFinal || tnow - lastHeardPost >= 250) { // 界面「最近识别」刷新节流
            lastHeardPost = tnow;
            PostHeard(text);
        }

        Config c;
        { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_snap; }
        if (!c.voiceEnabled || !c.masterEnabled) return; // 总开关关闭：不触发

        // 关键词预处理缓存：只有关键词改动时才重新拆分 / 归一化 / 转拼音
        if (c.keywords != cachedKwRaw) {
            cachedKwRaw = c.keywords;
            kwPrep.clear();
            for (auto &kw : SplitKeywords(c.keywords)) {
                KPrep kp;
                kp.norm = NormalizeText(kw);
                if (!kp.norm.empty()) {
                    kp.py = PinyinOf(kp.norm);
                    kwPrep.push_back(std::move(kp));
                }
            }
        }
        bool hit = false;
        std::wstring tp;
        bool tpReady = false;
        for (auto &kp : kwPrep) {
            if (MatchOnePrepared(norm, kp.norm, kp.py, tp, tpReady, c.fuzzy)) { hit = true; break; }
        }
        if (!hit) return;

        // 命中
        if (c.onlyGame && !VoiceForegroundIsGame(c)) {
            static unsigned long long lastIgnoredLog = 0;
            if (tnow - lastIgnoredLog > 5000) {
                lastIgnoredLog = tnow;
                PostLog(L"识别到关键词，但前台不是三角洲（已忽略）：" + text);
            }
            return;
        }
        KeyTap kt = ParseKey(c.key);
        if (!kt.valid) {
            PostLog(L"按键设置无效：" + c.key);
            return;
        }
        if (c.triggerMode == 1) {
            // 倒计时确认模式：同一段语音只算一次；本轮结束（触发/超时）后，下一句话立刻可以再开始倒计时
            if (hitUtterance == utteranceId) return;
            hitUtterance = utteranceId;
            if (g_cdActive.load()) return;   // 已经在倒计时中：不重置、也不再重复写日志
            PostLog(L"识别到「" + text + L"」→ 开始 " + std::to_wstring(c.confirmSec) + L" 秒倒计时（按鼠标左键触发）");
            PostMessageW(g_hwnd, VWM_COUNTDOWN, 0, 0);
            return;
        }
        unsigned long long now = tnow;
        if (now - g_lastTriggerTick.load() < (unsigned long long)std::max(0, c.cooldownMs)) return;
        DWORD err = 0;
        int holdUsed = 0;
        bool ok = SendKeyTap(kt, &err, &holdUsed);
        if (!ok) {
            PostLog(L"识别到「" + text + L"」，但按键注入失败（错误码 " + std::to_wstring(err) +
                    L"）—— 若游戏以管理员身份运行，请以管理员身份运行本程序");
            return;
        }
        g_lastTriggerTick = now;
        g_lastTriggerEpoch = (long long)time(nullptr);
        g_triggers.fetch_add(1);
        wchar_t buf[256];
        swprintf(buf, 256, L"识别到「%ls」→ 触发按键 %ls（按住 %dms）", text.c_str(), c.key.c_str(), holdUsed);
        PostLog(buf);
        PostMessageW(g_hwnd, VWM_TRIGGER, 0, 0);
    };

    while (g_running) {
        DWORD w = WaitForSingleObject(audio.evt, 200);
        (void)w;

        // 取走完成的缓冲，并立刻重新投递
        for (int i = 0; i < AudioIn::NBUF; ++i) {
            if (audio.hdr[i].dwFlags & WHDR_DONE) {
                DWORD bytes = audio.hdr[i].dwBytesRecorded;
                if (bytes > 0) {
                    AppendDownsampled((const short *)audio.hdr[i].lpData, bytes / 2,
                                      audio.ch, audio.rate, pending);
                }
                audio.hdr[i].dwFlags &= ~WHDR_DONE;
                audio.hdr[i].dwBytesRecorded = 0;
                if (g_running) waveInAddBuffer(audio.h, &audio.hdr[i], sizeof(WAVEHDR));
            }
        }

        while (pending.size() >= 800 && g_running) {   // 50ms 一块，更低延迟
            int r = vosk_recognizer_accept_waveform(rec, (const char *)pending.data(), 800 * 2);
            pending.erase(pending.begin(), pending.begin() + 800);
            if (r == 1) {
                std::wstring finalText = ExtractJsonField(vosk_recognizer_result(rec), "text");
                lastPartialNorm.clear();
                handleText(finalText, true);
                ++utteranceId; // 这句结束了，下一段语音可以重新算命中
            } else if (r == 0) {
                std::wstring partial = ExtractJsonField(vosk_recognizer_partial_result(rec), "partial");
                handleText(partial, false);
            } else {
                // 识别器异常，重置
                vosk_recognizer_reset(rec);
                pending.clear();
            }
        }

        // 定期重建识别器：Vosk 在持续解码时内存会一直涨（实测约 0.5MB/s），
        // 每 60 秒重建一次（只在最近 1.5 秒内没有说话文本的空档做，避免打断正在说的那句）内存就稳住了
        unsigned long long rbNow = GetTickCount64();
        if (g_running && rbNow - lastRebuildTick >= 60000ULL && rbNow - lastSpeechTick >= 1500ULL) {
            VoskRecognizer *nr = vosk_recognizer_new(model, 16000.0f);   // 先建新的，失败就继续用旧的
            if (nr) { vosk_recognizer_free(rec); rec = nr; }
            pending.clear();
            lastRebuildTick = rbNow;
            lastPartialNorm.clear();
        }
    }

    CloseAudio(audio);
    vosk_recognizer_free(rec);
    vosk_model_free(model);
    g_running = false;
    g_workerAlive = false;
    PostMessageW(g_hwnd, VWM_TRIGGER, 0, 0);
}

static void StopCountdown();

static void StartWorker() {
    if (g_running) return;
    // 上一次的 worker 还没退干净：已经退出的直接回收（join 立即返回）；
    // 还在收尾的（关麦/释放模型）就记下来，等它退完由 ReapWorker 自动开始，不阻塞 UI 线程
    if (g_worker.joinable()) {
        if (g_workerAlive.load()) { g_startPending = true; UpdateVoiceStatus(); return; }
        g_worker.join();
    }
    g_startPending = false;
    g_running = true;
    g_workerAlive = true;
    g_triggers = 0;
    g_lastTriggerEpoch = 0;
    g_lastTriggerTick = 0;
    g_worker = std::thread(WorkerMain);
    UpdateVoiceStatus();
}
// 停止：只置标志，不等线程（join 放在 ReapWorker 里，等 worker 自己跑完再回收），
// 这样 UI 线程不会因为模型加载/释放被卡住（也就不会拖到键盘钩子的超时）
static void StopWorker() {
    StopCountdown();
    g_startPending = false;
    if (!g_running && !g_worker.joinable()) return;
    g_running = false;
    UpdateVoiceStatus();
}
// worker 已退出时把它 join 回来（此时 join 立即返回，不阻塞）
static void ReapWorker() {
    if (g_worker.joinable() && !g_workerAlive.load()) {
        g_worker.join();
        g_running = false;
        if (g_startPending) { g_startPending = false; StartWorker(); }
    }
}
// 退出程序时用：等 worker 真正结束（此时界面已经要关了，等一下没关系）
static void StopWorkerAndWait() {
    StopCountdown();
    g_startPending = false;
    g_running = false;
    if (g_worker.joinable()) g_worker.join();
    g_workerAlive = false;
}
// ---------------------------------------------------------------- 倒计时确认模式
static void StopCountdown() {
    if (!g_cdActive) return;
    g_cdActive = false;
    KillTimer(g_hwnd, VTIMER_COUNTDOWN);
    timeEndPeriod(1);
}
static void StartCountdown() {
    if (g_cdActive) return; // 倒计时中再次听到关键词：不重置
    Config c;
    { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; }
    if (!c.voiceEnabled || !c.masterEnabled || c.triggerMode != 1) return;
    g_cdActive = true;
    g_cdStart = GetTickCount64();
    g_cdTotalMs = c.confirmSec * 1000;
    g_cdTriggerCount = 0;
    g_cdLeftWasDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0; // 开始时就按着不算一次
    PlayTone(g_wavStart);   // 倒计时开始：滴一声
    timeBeginPeriod(1);     // 倒计时期间系统定时器精度提到 1ms，左键响应更及时
    SetTimer(g_hwnd, VTIMER_COUNTDOWN, 20, nullptr);
    UpdateVoiceStatus();
}
static void CountdownTick() {
    if (!g_cdActive) return;
    Config c;
    { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; }
    if (!c.voiceEnabled || !c.masterEnabled) { StopCountdown(); UpdateVoiceStatus(); return; }
    if (c.triggerMode != 1) { StopCountdown(); UpdateVoiceStatus(); return; }   // 改成「立即触发」后不再倒计时、也不响提示音
    int elapsed = (int)(GetTickCount64() - g_cdStart);
    if (elapsed >= g_cdTotalMs) {
        StopCountdown();
        PlayTone(g_wavEnd);
        if (c.cdRepeat && g_cdTriggerCount > 0)
            PostLog(L"倒计时结束（本轮共触发 " + std::to_wstring(g_cdTriggerCount) + L" 次）");
        else
            PostLog(L"倒计时结束，未按鼠标左键，本次不触发");
        UpdateVoiceStatus();
        return;
    }
    bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool justPressed = down && !g_cdLeftWasDown; // 按下沿：松开后再按才算新的一次
    g_cdLeftWasDown = down;
    if (!justPressed) return;
    if (c.onlyGame && !VoiceForegroundIsGame(c)) return; // 左键是在别的窗口点的，不算，继续倒计时
    bool repeat = (c.cdRepeat == 1);
    if (!repeat) StopCountdown(); // 默认：本轮结束，下一句关键词立刻开始新一轮
    // 按左键触发时不播提示音：结束提示音只在倒计时到点结束的那一刻响一次（可反复触发时反复按也不响）
    KeyTap kt = ParseKey(c.key);
    if (!kt.valid) {
        PostLog(L"按键设置无效：" + c.key);
        UpdateVoiceStatus();
        return;
    }
    DWORD err = 0;
    int holdUsed = 0;
    if (!SendKeyTap(kt, &err, &holdUsed)) {
        PostLog(L"按键注入失败（错误码 " + std::to_wstring(err) + L"）—— 若游戏以管理员身份运行，请以管理员身份运行本程序");
    } else {
        g_lastTriggerTick = GetTickCount64();
        g_lastTriggerEpoch = (long long)time(nullptr);
        g_triggers.fetch_add(1);
        ++g_cdTriggerCount;
        PostLog(L"倒计时内按下鼠标左键 → 触发按键 " + c.key + L"（按住 " + std::to_wstring(holdUsed) + L"ms）");
    }
    UpdateVoiceStatus();
}

static void ToggleWorker() {
    {
        bool en = true;
        { std::lock_guard<std::mutex> lk(g_cfgMu); en = g_cfg.voiceEnabled; }
        if (!en && !g_running) {
            Log(L"语音助手已停用：请先勾选「启用语音助手」");
            UpdateVoiceStatus();
            return;
        }
    }
    if (g_running || g_startPending) {
        StopWorker();                            // 内含 g_startPending = false
        if (g_cfg.autoMode) g_userPaused = true; // 自动模式下手动停止：暂停到游戏退出
    } else {
        ApplyUiToConfig();
        SaveConfig();
        g_userPaused = false;
        StartWorker();
    }
    UpdateVoiceStatus();
}

static void RegisterHotkeyFromConfig() {
    if (g_hotkeyRegistered) { UnregisterHotKey(g_hwnd, 1); g_hotkeyRegistered = false; }
    Config c;
    { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; }
    std::wstring hk = VTrimW(c.hotkey);
    if (hk.empty()) return;
    UINT mods = 0, vk = 0;
    if (!ParseHotkey(hk, mods, vk)) { PostLog(L"快捷键无效（示例：ctrl+alt+f9）：" + hk); return; }
    if (RegisterHotKey(g_hwnd, 1, mods | MOD_NOREPEAT, vk)) g_hotkeyRegistered = true;
    else PostLog(L"快捷键注册失败（可能被其它程序占用）：" + hk);
}

// 自动检测：三角洲进程出现 → 等 N 秒 → 开始监听；进程消失 → 停止监听
static void AutoTick() {
    Config c;
    { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; }
    if (!c.voiceEnabled || !c.masterEnabled) { // 总开关/语音开关关闭：不检测，若在监听则停掉
        if (g_running || g_worker.joinable()) StopWorker();
        g_gamePresent = false;
        return;
    }
    if (!c.autoMode) return;
    bool present = GameProcessPresent(c);
    unsigned long long now = GetTickCount64();
    if (present && !g_gamePresent) {
        g_gameSeenAt = now;
        g_userPaused = false;
        PostLog(L"检测到三角洲进程，将在 " + std::to_wstring(c.autoDelaySec) + L" 秒后开始监听");
    }
    if (!present && g_gamePresent) {
        if (g_running || g_worker.joinable()) StopWorker();
        g_userPaused = false;
        PostLog(L"三角洲已退出，已停止监听");
    }
    if (present && !g_running && !g_userPaused &&
        now - g_gameSeenAt >= (unsigned long long)c.autoDelaySec * 1000ULL &&
        now - g_lastAutoStartAttempt > 15000ULL) {
        g_lastAutoStartAttempt = now;
        PostLog(L"自动开始监听");
        StartWorker();
    }
    g_gamePresent = present;
}

// 自动检测开关变化时启停 1 秒定时器
static void ApplyAutoTimer() {
    bool am;
    { std::lock_guard<std::mutex> lk(g_cfgMu); am = g_cfg.autoMode; }
    if (am) {
        SetTimer(g_hwnd, VTIMER_AUTO, 1000, nullptr);
    } else {
        KillTimer(g_hwnd, VTIMER_AUTO);
        g_gamePresent = false;
        UpdateVoiceStatus();
    }
}

static void FillMicList() {
    SendMessageW(g_vCbMic, CB_RESETCONTENT, 0, 0);
    int idx = (int)SendMessageW(g_vCbMic, CB_ADDSTRING, 0, (LPARAM)L"系统默认设备");
    SendMessageW(g_vCbMic, CB_SETITEMDATA, idx, -1);
    UINT n = waveInGetNumDevs();
    for (UINT i = 0; i < n; ++i) {
        WAVEINCAPSW caps{};
        if (waveInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            int k = (int)SendMessageW(g_vCbMic, CB_ADDSTRING, 0, (LPARAM)caps.szPname);
            SendMessageW(g_vCbMic, CB_SETITEMDATA, k, (LPARAM)i);
        }
    }
}

static int RunSelfTest(const std::wstring &wavPath) {
    SetCurrentDirectoryW(g_exeDir.c_str());
    std::wstring outPath = g_exeDir + L"\\vfa.selftest.txt";
    FILE *of = _wfopen(outPath.c_str(), L"wb");
    auto out = [&](const std::wstring &s) {
        std::string u8 = WToU8(s + L"\r\n");
        if (of) fwrite(u8.data(), 1, u8.size(), of);
    };
    vosk_set_log_level(-1);
    std::string modelU8 = kModelRel;
    VoskModel *model = vosk_model_new(modelU8.c_str());
    if (!model) { out(L"model load failed: " + g_modelDir); if (of) fclose(of); return 2; }
    std::vector<short> pcm;
    std::wstring info;
    if (!LoadWav16k(wavPath, pcm, info)) { out(L"wav load failed: " + wavPath); vosk_model_free(model); if (of) fclose(of); return 3; }
    out(L"wav: " + wavPath + L"  " + info + L"  samples=" + std::to_wstring(pcm.size()));

    Config c;
    { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; }
    std::vector<std::wstring> kws = SplitKeywords(c.keywords);
    out(L"keywords=" + c.keywords + L"  key=" + c.key + L"  fuzzy=" + (c.fuzzy ? L"1" : L"0"));

    VoskRecognizer *rec = vosk_recognizer_new(model, 16000.0f);
    size_t pos = 0;
    int hit = 0;
    std::wstring lastPartial;
    while (pos < pcm.size()) {
        size_t n = std::min<size_t>(1600, pcm.size() - pos);
        int r = vosk_recognizer_accept_waveform(rec, (const char *)(pcm.data() + pos), (int)(n * 2));
        pos += n;
        if (r == 1) {
            std::wstring t = ExtractJsonField(vosk_recognizer_result(rec), "text");
            out(L"FINAL: " + t);
            std::wstring norm = NormalizeText(t);
            for (auto &kw : kws) {
                if (MatchText(norm, NormalizeText(kw), c.fuzzy)) { out(L"  HIT(final) kw=" + kw); hit = 1; }
            }
        } else if (r == 0) {
            std::wstring p = ExtractJsonField(vosk_recognizer_partial_result(rec), "partial");
            if (p != lastPartial) {
                out(L"partial: " + p);
                lastPartial = p;
                std::wstring norm = NormalizeText(p);
                for (auto &kw : kws) {
                    if (MatchText(norm, NormalizeText(kw), c.fuzzy)) { out(L"  HIT(partial) kw=" + kw); hit = 1; }
                }
            }
        }
    }
    vosk_recognizer_free(rec);
    vosk_model_free(model);
    out(hit ? L"RESULT: HIT" : L"RESULT: MISS");
    if (of) fclose(of);
    return hit ? 0 : 1;
}
// ============================================================ 界面（v2.1 游戏加加风格：深色 + 左侧导航 + 设置页）
static std::vector<HWND> g_pageCtrls[4];
static std::unordered_map<HWND, bool> g_chkState; // 自绘开关/单选的状态
static void ChkSet(HWND h, bool on) { if (!h) return; g_chkState[h] = on; InvalidateRect(h, nullptr, TRUE); }
static bool ChkGet(HWND h) { auto it = g_chkState.find(h); return it != g_chkState.end() && it->second; }
static bool IsRadioId(int id) { return id == VIDC_RB_IMMEDIATE || id == VIDC_RB_CONFIRM || id == VIDC_RB_NEXT_ROUND || id == VIDC_RB_CDREPEAT; }
static int g_page = 0;
static int g_navHover = -1, g_topBtnHover = -1;
static bool g_mouseTracking = false;
static const COLORREF kClrSide = RGB(255, 255, 255);
static const COLORREF kClrCardHover = RGB(233, 246, 239);
static const COLORREF kClrEdit = RGB(246, 248, 251);
static const COLORREF kClrNavText = RGB(98, 110, 124);

static const wchar_t* kPageTitle[4] = { L"语音助手", L"Alt 防卡", L"分辨率自动切换", L"设置" };
static const wchar_t* kPageSub[4] = {
    L"说出口令 → 自动按键 · Vosk 离线识别，不联网",
    L"按住 Alt 再按别的键后自动补发一次 Alt 松开，避免 Alt 卡住",
    L"三角洲启动切到目标分辨率，退出自动恢复",
    L"游戏位置 · 作者/打赏 · 开机自启动 · 版本信息"
};
static const wchar_t* kNavName[4] = { L"语音助手", L"Alt 防卡", L"分辨率切换", L"设置" };

static const RECT kUiCard[4][4] = {
    { { 192, 68, 904, 404 }, { 192, 412, 904, 608 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
    { { 192, 68, 904, 300 }, { 192, 310, 904, 420 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
    { { 192, 68, 904, 296 }, { 192, 306, 904, 486 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
    { { 192, 68, 904, 212 }, { 192, 222, 904, 330 }, { 192, 340, 904, 478 }, { 192, 488, 904, 610 } },
};
static const int kUiCardCount[4] = { 2, 2, 2, 4 };

static RECT NavRect(int i) { RECT r = { 10, 88 + i * 46, 166, 88 + i * 46 + 38 }; return r; }
static RECT MinBtnRect() { RECT r = { 848, 12, 878, 42 }; return r; }
static RECT CloseBtnRect() { RECT r = { 884, 12, 914, 42 }; return r; }
static bool PtIn(const RECT& r, POINT p) { return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom; }
static bool PtInS(const RECT& r, POINT p) {
    RECT s = { S(r.left), S(r.top), S(r.right), S(r.bottom) };
    return PtIn(s, p);
}

// ---- 暗色主题：Win10 未文档化的 uxtheme 接口（失败则控件保持系统外观，不影响功能）
typedef int (WINAPI* PFN_SetPreferredAppMode)(int);
typedef BOOL (WINAPI* PFN_AllowDarkModeForWindow)(HWND, BOOL);
static PFN_SetPreferredAppMode g_pSetPreferredAppMode = nullptr;
static PFN_AllowDarkModeForWindow g_pAllowDarkModeForWindow = nullptr;
static void InitDarkApp() { /* 浅色主题：不启用系统暗色模式 */ }
static void DarkCtl(HWND h) {
    if (!h) return;
    SetWindowTheme(h, L"Explorer", nullptr); // 统一走浅色资源管理器样式
}

// ---- 控件工具
static std::wstring VGetText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s((size_t)n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize((size_t)n);
    return s;
}
static void VSetText(HWND h, const std::wstring& s) { if (h) SetWindowTextW(h, s.c_str()); }

static HWND MkP(int page, const wchar_t* cls, const std::wstring& text, DWORD style, int x, int y, int w, int h, int id, HFONT f) {
    HWND c = MkCtl(cls, text, style, 0, x, y, w, h, id, f);
    if (c) { DarkCtl(c); if (page >= 0) g_pageCtrls[page].push_back(c); }
    return c;
}
static HWND MkLabel(int page, const std::wstring& t, int x, int y, int w, int h, HFONT f = g_font) {
    return MkP(page, L"STATIC", t, SS_LEFT, x, y, w, h, IDC_LBL_GENERIC, f);
}
static HWND MkHint(int page, const std::wstring& t, int x, int y, int w, int h) {
    return MkP(page, L"STATIC", t, SS_LEFT, x, y, w, h, IDC_HINT, g_fontSmall);
}
static HWND MkSec(int page, const std::wstring& t, int x, int y) {
    return MkP(page, L"STATIC", t, SS_LEFT, x, y, 300, 24, IDC_SEC_TITLE, g_fontSection);
}
static HWND MkChk(int page, const std::wstring& t, int x, int y, int w, DWORD id, HFONT f = g_font) {
    return MkP(page, L"BUTTON", t, WS_TABSTOP | BS_OWNERDRAW, x, y, w, 20, id, f);
}
static HWND MkRadio(int page, const std::wstring& t, int x, int y, int w, DWORD id, DWORD extra = 0, HFONT f = g_font) {
    return MkP(page, L"BUTTON", t, WS_TABSTOP | BS_OWNERDRAW | (extra & WS_GROUP), x, y, w, 20, id, f);
}
static HWND MkBtn(int page, const std::wstring& t, int x, int y, int w, int id, HFONT f = g_font) {
    return MkP(page, L"BUTTON", t, WS_TABSTOP | BS_PUSHBUTTON, x, y, w, 28, id, f);
}
static HWND MkEdit(int page, int x, int y, int w, int h, int id) {
    return MkP(page, L"EDIT", L"", ES_AUTOHSCROLL | WS_BORDER, x, y, w, h, id, g_font);
}
static LRESULT CALLBACK ArrowProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            // 与下拉字段同底色（白），避免右侧出现一块灰方块
            HBRUSH b = CreateSolidBrush(kClrCard);
            FillRect(dc, &rc, b);
            DeleteObject(b);
            // 补字段右边那条 1px 边框（自绘白底会把系统画的右/下边盖掉）
            {
                HPEN bp = CreatePen(PS_SOLID, 1, kClrBorder);
                HGDIOBJ opb = SelectObject(dc, bp);
                MoveToEx(dc, rc.right - 1, rc.top, nullptr);
                LineTo(dc, rc.right - 1, rc.bottom);
                SelectObject(dc, opb);
                DeleteObject(bp);
            }
            HWND cb = (HWND)GetWindowLongPtrW(h, GWLP_USERDATA);
            bool dropped = cb && (SendMessageW(cb, CB_GETDROPPEDSTATE, 0, 0) != 0);
            int cx = (rc.left + rc.right) / 2, cy = (rc.top + rc.bottom) / 2;
            int hw = S(5), hh = S(3);
            HPEN pen = CreatePen(PS_SOLID, S(2), dropped ? kClrAccent : kClrMuted);
            HGDIOBJ op = SelectObject(dc, pen);
            SetBkMode(dc, TRANSPARENT);
            if (dropped) {
                POINT pts[3] = { { cx - hw, cy + hh / 2 }, { cx, cy - hh }, { cx + hw, cy + hh / 2 } };
                Polyline(dc, pts, 3);
            } else {
                POINT pts[3] = { { cx - hw, cy - hh / 2 }, { cx, cy + hh }, { cx + hw, cy - hh / 2 } };
                Polyline(dc, pts, 3);
            }
            SelectObject(dc, op);
            DeleteObject(pen);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            HWND cb = (HWND)GetWindowLongPtrW(h, GWLP_USERDATA);
            if (cb) {
                SetFocus(cb);
                SendMessageW(cb, CB_SHOWDROPDOWN, TRUE, 0);
            }
            return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static std::map<HWND, WNDPROC> s_comboOld;
static LRESULT CALLBACK ComboProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto it = s_comboOld.find(h);
    WNDPROC old = (it != s_comboOld.end()) ? it->second : nullptr;
    if (msg == WM_PAINT) {
        LRESULT r = old ? CallWindowProcW(old, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
        // 系统只画了字段的上/左两条边，右/下被自绘填充盖掉 → 这里补一个完整的 1px 矩形边框
        HDC dc = GetDC(h);
        if (dc) {
            RECT rc;
            GetClientRect(h, &rc);
            HPEN pen = CreatePen(PS_SOLID, 1, kClrBorder);
            HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
            Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
            SelectObject(dc, ob);
            SelectObject(dc, op);
            DeleteObject(pen);
            ReleaseDC(h, dc);
        }
        return r;
    }
    if (msg == WM_NCDESTROY) s_comboOld.erase(h);
    return old ? CallWindowProcW(old, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

static HWND MkCombo(int page, int x, int y, int w, int id) {
    HWND cb = MkP(page, L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP, x, y, w, 200, id, g_font);
    if (cb) {
        WNDPROC old = (WNDPROC)SetWindowLongPtrW(cb, GWLP_WNDPROC, (LONG_PTR)ComboProc);
        if (old) s_comboOld[cb] = old;
    }
    // 用自绘小窗口盖住系统画的白色下拉箭头（按字段实际高度垂直居中，宽 26）
    RECT crc{};
    GetWindowRect(cb, &crc);
    POINT tl = { crc.left, crc.top };
    ScreenToClient(g_hwnd, &tl);
    int fw = crc.right - crc.left, fh = crc.bottom - crc.top;
    if (fw <= 0) fw = S(w);
    if (fh <= 0 || fh > 80) fh = S(26);
    int aw = S(24);
    HWND ar = CreateWindowExW(0, L"DhArrow", L"", WS_CHILD | WS_VISIBLE, tl.x + fw - aw, tl.y + (fh - S(26)) / 2, aw, S(26), g_hwnd, nullptr, g_hInst, nullptr);
    if (ar) {
        SetWindowLongPtrW(ar, GWLP_USERDATA, (LONG_PTR)cb);
        if (page >= 0) g_pageCtrls[page].push_back(ar);
    }
    return cb;
}

// 触发方式联动：选「立即触发」→ 倒计时相关置灰不可改；选「倒计时确认」→ 冷却置灰不可改
static void UpdateTriggerModeUi() {
    if (!g_vRbConfirm) return;
    bool confirm = ChkGet(g_vRbConfirm);
    // 倒计时确认专属：倒计时秒数 / 触发后模式 / 提示音（立即触发时程序完全不响，音量与试听一起置灰）
    HWND confirmCtrls[] = { g_vEdConfirmSec, g_vHntConfirmSec, g_vLblAfter, g_vRbNextRound, g_vRbCdRepeat,
                            g_vLblVol, g_vSldVol, g_vLblVolVal, g_vBtnPreview };
    HWND immediateCtrls[] = { g_vLblCd, g_vEdCooldown, g_vHntCd };
    for (HWND h : confirmCtrls) if (h) { EnableWindow(h, confirm ? TRUE : FALSE); InvalidateRect(h, nullptr, TRUE); }
    for (HWND h : immediateCtrls) if (h) { EnableWindow(h, confirm ? FALSE : TRUE); InvalidateRect(h, nullptr, TRUE); }
    if (!confirm) PlaySoundW(nullptr, nullptr, 0);   // 立即触发：连正在播的提示音也停掉
}

// ---- 配置 → 界面
static void ApplyConfigToUi() {
    Config c;
    { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; }
    VSetText(g_vEdKeyword, c.keywords);
    VSetText(g_vEdKey, c.key);
    VSetText(g_vEdCooldown, std::to_wstring(c.cooldownMs));
    VSetText(g_vEdHotkey, c.hotkey);
    VSetText(g_vEdAutoDelay, std::to_wstring(c.autoDelaySec));
    VSetText(g_vEdConfirmSec, std::to_wstring(c.confirmSec));
    ChkSet(g_vChkOnlyGame, (c.onlyGame));
    ChkSet(g_vChkFuzzy, (c.fuzzy));
    ChkSet(g_vChkAuto, (c.autoMode));
    ChkSet(g_vRbImmediate, c.triggerMode != 1);
    ChkSet(g_vRbConfirm, (c.triggerMode == 1));
    ChkSet(g_vRbNextRound, c.cdRepeat == 0);
    ChkSet(g_vRbCdRepeat, (c.cdRepeat));
    ChkSet(g_vChkVoice, (c.voiceEnabled));
    {
        int vol = c.beepVolume < 0 ? 0 : (c.beepVolume > 100 ? 100 : c.beepVolume);
        if (g_vSldVol) SendMessageW(g_vSldVol, TBM_SETPOS, TRUE, vol);
        VSetText(g_vLblVolVal, std::to_wstring(vol) + L"%");
    }
    {
        int n = (int)SendMessageW(g_vCbMic, CB_GETCOUNT, 0, 0), sel = 0;
        for (int i = 0; i < n; ++i)
            if ((int)SendMessageW(g_vCbMic, CB_GETITEMDATA, i, 0) == c.micIndex) { sel = i; break; }
        SendMessageW(g_vCbMic, CB_SETCURSEL, sel, 0);
    }
    // Alt 防卡
    ChkSet(g_hChkAlt, (c.altEnabled));
    { wchar_t d[32]; FormatDelaySec(c.altDelayMs, d); SetWindowTextW(g_hAltDelay, d); }
    // 分辨率自动切换
    ChkSet(g_hChkEnable, (c.resEnabled));
    ChkSet(g_hChkRes2, (c.afterFixed));
    EnableWindow(g_hComboRes2, c.afterFixed ? TRUE : FALSE);
    EnableWindow(g_hComboHz2, c.afterFixed ? TRUE : FALSE);
    // 设置页：开机自动启动（注册表）
    if (g_hChkAutoStart) ChkSet(g_hChkAutoStart, (IsAutoStart()));
    if (g_hChkMinClose) ChkSet(g_hChkMinClose, c.minimizeOnClose);
    UpdateTriggerModeUi();
}

// ---- 界面 → 配置
static void ApplyUiToConfig() {
    std::lock_guard<std::mutex> lk(g_cfgMu);
    g_cfg.keywords = TrimW(VGetText(g_vEdKeyword));
    g_cfg.key = TrimW(VGetText(g_vEdKey));
    int cd = _wtoi(VGetText(g_vEdCooldown).c_str());
    g_cfg.cooldownMs = cd < 0 ? 0 : (cd > 60000 ? 60000 : cd);
    g_cfg.hotkey = TrimW(VGetText(g_vEdHotkey));
    g_cfg.onlyGame = ChkGet(g_vChkOnlyGame);
    g_cfg.fuzzy = ChkGet(g_vChkFuzzy);
    g_cfg.autoMode = ChkGet(g_vChkAuto);
    int ad = _wtoi(VGetText(g_vEdAutoDelay).c_str());
    g_cfg.autoDelaySec = ad < 0 ? 0 : (ad > 600 ? 600 : ad);
    g_cfg.triggerMode = (ChkGet(g_vRbConfirm)) ? 1 : 0;
    int cs = _wtoi(VGetText(g_vEdConfirmSec).c_str());
    g_cfg.confirmSec = cs < 1 ? 15 : (cs > 600 ? 600 : cs);
    g_cfg.beepVolume = g_vSldVol ? (int)SendMessageW(g_vSldVol, TBM_GETPOS, 0, 0) : g_cfg.beepVolume;
    g_cfg.cdRepeat = (ChkGet(g_vRbCdRepeat)) ? 1 : 0;
    g_cfg.voiceEnabled = ChkGet(g_vChkVoice);
    int sel = (int)SendMessageW(g_vCbMic, CB_GETCURSEL, 0, 0);
    if (sel >= 0) g_cfg.micIndex = (int)SendMessageW(g_vCbMic, CB_GETITEMDATA, sel, 0);
    // Alt 防卡（延迟由 OnAltDelayChanged 写）
    g_cfg.altEnabled = ChkGet(g_hChkAlt);
    // 分辨率
    g_cfg.resEnabled = ChkGet(g_hChkEnable);
    g_cfg.afterFixed = ChkGet(g_hChkRes2);
    if (g_hChkMinClose) g_cfg.minimizeOnClose = ChkGet(g_hChkMinClose);
}

static void UpdateVoiceStatus() {
    Config c;
    { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; }
    if (!c.masterEnabled) {
        VSetText(g_vStatus, L"○ 总开关已关闭");
        VSetText(g_vBtnToggle, L"开始监听");
        return;
    }
    if (!c.voiceEnabled) {
        VSetText(g_vStatus, L"○ 语音助手已停用");
        VSetText(g_vBtnToggle, L"开始监听");
        return;
    }
    if (g_cdActive && g_running) {
        VSetText(g_vStatus, L"● 监听中（倒计时中，按左键触发）");
        VSetText(g_vBtnToggle, L"停止监听");
        return;
    }
    std::wstring s;
    if (g_running) {
        s = L"● 监听中";
        int n = g_triggers.load();
        if (n > 0) {
            time_t t = (time_t)g_lastTriggerEpoch.load();
            struct tm* lt = localtime(&t);
            wchar_t tb[32] = L"";
            if (lt) swprintf(tb, 32, L"%02d:%02d:%02d", lt->tm_hour, lt->tm_min, lt->tm_sec);
            s += L" | 已触发 " + std::to_wstring(n) + L" 次 " + tb;
        } else {
            s += L" | 等待关键词…";
        }
    } else if (g_startPending) {
        s = L"● 正在开始监听…";
    } else if (c.autoMode) {
        s = L"○ 等待三角洲启动…";
    } else {
        s = L"○ 已停止";
    }
    VSetText(g_vStatus, s);
    VSetText(g_vBtnToggle, (g_running || g_startPending) ? L"停止监听" : L"开始监听");
    if (g_page == 0) InvalidateRect(g_vStatus, nullptr, FALSE);
}

// 语音：关闭/恢复（语音开关会用到）
static void RefreshVoiceRunState() {
    Config c;
    { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; }
    if (!c.masterEnabled || !c.voiceEnabled) {
        StopCountdown();
        StopWorker();
    } else {
        g_userPaused = false;
        g_lastAutoStartAttempt = 0;
        if (c.autoMode) AutoTick();
        else if (c.startOnLaunch && !g_running) StartWorker();
    }
    UpdateVoiceStatus();
}

static void ApplyMasterSwitch(bool on) {
    { std::lock_guard<std::mutex> lk(g_cfgMu); g_cfg.masterEnabled = on; }
    SaveConfig();
    Log(on ? L"总开关：已启用" : L"总开关：已关闭（暂停全部功能）");
    RefreshVoiceRunState();
}

// ------------------------------------------------------------ 页面切换 / 设置页信息
static void UpdateSettingsInfo() {
    if (!g_hTxtCfg) return;
    bool minClose = true;
    { std::lock_guard<std::mutex> lk(g_cfgMu); minClose = g_cfg.minimizeOnClose; }
    SetWindowTextW(g_hTxtCfg, (L"配置文件：" + ConfigPath()).c_str());
    SetWindowTextW(g_hTxtLog, (L"日志文件：" + g_logFilePath).c_str());
    std::wstring ver = std::wstring(L"版本：") + kVersion + L"  ·  运行权限：" +
        (IsProcessElevated() ? L"管理员" : L"普通用户（游戏为管理员时建议以管理员运行）") +
        L"  ·  开机自启：" + (IsAutoStart() ? L"已开启" : L"未开启") +
        L"  ·  关闭按钮：" + (minClose ? L"最小化到托盘" : L"直接退出");
    SetWindowTextW(g_hTxtVer, ver.c_str());
    std::wstring mdl = g_modelDir;
    bool ok = PathExists(mdl + L"\\am\\final.mdl");
    SetWindowTextW(g_hTxtModel, ok ? (L"离线语音模型：已就绪（" + mdl + L"）").c_str()
                                   : (L"离线语音模型：缺失！请确认 model 文件夹完整（" + mdl + L"）").c_str());
}

// 下拉框重绘后会把系统画的白色箭头露出来：把所有箭头覆盖层重画一遍
static void RefreshArrows() {
    for (int i = 0; i < 4; ++i)
        for (HWND h : g_pageCtrls[i]) {
            wchar_t cls[32] = { 0 };
            GetClassNameW(h, cls, 32);
            if (!_wcsicmp(cls, L"DhArrow")) InvalidateRect(h, nullptr, FALSE);
        }
}

static void SwitchPage(int p) {
    if (p < 0 || p > 3) return;
    g_page = p;
    for (int i = 0; i < 4; ++i)
        for (HWND h : g_pageCtrls[i])
            ShowWindow(h, i == p ? SW_SHOW : SW_HIDE);
    if (p == 3) UpdateSettingsInfo();
    InvalidateRect(g_hwnd, nullptr, FALSE);
    RefreshArrows();
}

// ------------------------------------------------------------ 绘制
static void UiFillRound(HDC dc, const RECT& r, COLORREF fill, COLORREF border, int rad) {
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, S(r.left), S(r.top), S(r.right), S(r.bottom), S(rad), S(rad));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

static void UiText(HDC dc, const std::wstring& s, RECT r, HFONT f, COLORREF clr, UINT flags) {
    HGDIOBJ of = SelectObject(dc, f);
    SetTextColor(dc, clr);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, flags);
    SelectObject(dc, of);
}

static void PaintUi(HWND hwnd, HDC dc) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    HBRUSH bg = CreateSolidBrush(kClrBg);
    FillRect(dc, &rc, bg);
    DeleteObject(bg);

    // 侧栏
    RECT sb = { 0, 0, S(176), rc.bottom };
    HBRUSH sbb = CreateSolidBrush(kClrSide);
    FillRect(dc, &sb, sbb);
    DeleteObject(sbb);

    // logo 方块
    {
        RECT lg = { 18, 20, 48, 50 };
        HBRUSH lb = CreateSolidBrush(kClrAccent2);
        HPEN lp = CreatePen(PS_SOLID, 1, kClrAccent2);
        HGDIOBJ ob = SelectObject(dc, lb), op = SelectObject(dc, lp);
        RoundRect(dc, S(lg.left), S(lg.top), S(lg.right), S(lg.bottom), S(9), S(9));
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(lb);
        DeleteObject(lp);
        RECT tr = { 18, 20, 48, 50 };
        UiText(dc, L"DG", tr, g_fontBold, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        UiText(dc, L"Delta Game", RECT{ 56, 10, 172, 30 }, g_fontSection, kClrText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        UiText(dc, L"Voice Assistant", RECT{ 56, 28, 172, 44 }, g_fontSmall, kClrMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        UiText(dc, kVersion, RECT{ 56, 44, 172, 60 }, g_fontSmall, kClrAccent, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    // 导航
    for (int i = 0; i < 4; ++i) {
        RECT r = NavRect(i);
        RECT sr = { S(r.left), S(r.top), S(r.right), S(r.bottom) };
        bool active = (i == g_page);
        if (active || i == g_navHover) {
            HBRUSH nb = CreateSolidBrush(active ? kClrCardHover : RGB(243, 246, 249));
            HPEN np = CreatePen(PS_SOLID, 1, active ? RGB(206, 232, 216) : RGB(243, 246, 249));
            HGDIOBJ ob = SelectObject(dc, nb), op = SelectObject(dc, np);
            RoundRect(dc, sr.left, sr.top, sr.right, sr.bottom, S(8), S(8));
            SelectObject(dc, ob);
            SelectObject(dc, op);
            DeleteObject(nb);
            DeleteObject(np);
        }
        if (active) {
            HBRUSH ab = CreateSolidBrush(kClrAccent);
            RECT bar = { sr.left, sr.top + S(9), sr.left + S(3), sr.bottom - S(9) };
            FillRect(dc, &bar, ab);
            DeleteObject(ab);
        }
        RECT tr = { sr.left + S(16), sr.top, sr.right, sr.bottom };
        UiText(dc, kNavName[i], tr, active ? g_fontBold : g_font, active ? kClrAccent : kClrNavText,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    // 侧栏底部
    UiText(dc, L"作者 770", RECT{ 20, 548, 168, 568 }, g_fontSmall, RGB(128, 140, 154), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    UiText(dc, L"抖音 1241222599", RECT{ 20, 568, 168, 588 }, g_fontSmall, RGB(160, 170, 182), DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // 分隔线
    {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(226, 232, 240));
        HGDIOBJ op = SelectObject(dc, pen);
        MoveToEx(dc, S(176), 0, nullptr);
        LineTo(dc, S(176), rc.bottom);
        MoveToEx(dc, S(176), S(56), nullptr);
        LineTo(dc, rc.right, S(56));
        SelectObject(dc, op);
        DeleteObject(pen);
    }

    // 顶栏：页面标题 + 副标题
    UiText(dc, kPageTitle[g_page], RECT{ 200, 10, 760, 40 }, g_fontPageTitle, kClrText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    UiText(dc, kPageSub[g_page], RECT{ 200, 32, 800, 52 }, g_fontSmall, kClrMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // 顶栏按钮：最小化 / 关闭
    for (int k = 0; k < 2; ++k) {
        RECT r = (k == 0) ? MinBtnRect() : CloseBtnRect();
        RECT sr = { S(r.left), S(r.top), S(r.right), S(r.bottom) };
        if (g_topBtnHover == k) {
            HBRUSH hb = CreateSolidBrush(k == 0 ? RGB(233, 238, 244) : RGB(229, 72, 77));
            HGDIOBJ ob = SelectObject(dc, hb);
            RoundRect(dc, sr.left, sr.top, sr.right, sr.bottom, S(6), S(6));
            SelectObject(dc, ob);
            DeleteObject(hb);
        }
        COLORREF gcol = (k == 1 && g_topBtnHover == 1) ? RGB(255, 255, 255) : kClrNavText;
        if (k == 0) {
            HBRUSH gb = CreateSolidBrush(gcol);
            RECT bar = { sr.left + S(9), sr.top + S(14), sr.right - S(9), sr.top + S(16) };
            FillRect(dc, &bar, gb);
            DeleteObject(gb);
        } else {
            HPEN pen = CreatePen(PS_SOLID, 2, gcol);
            HGDIOBJ op = SelectObject(dc, pen);
            MoveToEx(dc, sr.left + S(10), sr.top + S(10), nullptr);
            LineTo(dc, sr.right - S(10), sr.bottom - S(10));
            MoveToEx(dc, sr.right - S(10), sr.top + S(10), nullptr);
            LineTo(dc, sr.left + S(10), sr.bottom - S(10));
            SelectObject(dc, op);
            DeleteObject(pen);
        }
    }

    // 卡片
    for (int i = 0; i < kUiCardCount[g_page]; ++i)
        UiFillRound(dc, kUiCard[g_page][i], kClrCard, kClrBorder, 10);
}

// ------------------------------------------------------------ 构建界面
static void BuildUi() {
    // ================= 页面 0：语音助手 =================
    MkSec(0, L"语音设置", 208, 76);
    g_vChkVoice = MkChk(0, L"启用语音助手", 208, 102, 160, IDC_CHK_VOICE, g_fontBold);
    g_vChkMaster = nullptr;

    MkLabel(0, L"关键词", 208, 128, 52, 20);
    g_vEdKeyword = MkEdit(0, 264, 124, 118, 24, VIDC_ED_KEYWORD);
    MkLabel(0, L"触发按键", 398, 128, 58, 20);
    g_vEdKey = MkEdit(0, 460, 124, 70, 24, VIDC_ED_KEY);
    MkHint(0, L"U / F5 / ctrl+G / mouse_x1", 542, 128, 220, 20);

    MkLabel(0, L"触发方式", 208, 156, 60, 20);
    g_vRbImmediate = MkRadio(0, L"立即触发", 272, 156, 80, VIDC_RB_IMMEDIATE, WS_GROUP);
    g_vRbConfirm = MkRadio(0, L"倒计时确认：听到后", 356, 156, 142, VIDC_RB_CONFIRM, 0, g_fontSmall);
    g_vEdConfirmSec = MkEdit(0, 502, 152, 36, 24, VIDC_ED_CONFIRMSEC);
    g_vHntConfirmSec = MkHint(0, L"秒内按鼠标左键触发", 544, 156, 130, 20);

    g_vLblAfter = MkLabel(0, L"倒计时触发后", 208, 184, 84, 20);
    g_vRbNextRound = MkRadio(0, L"立刻开始下一轮", 296, 184, 118, VIDC_RB_NEXT_ROUND, WS_GROUP, g_fontSmall);
    g_vRbCdRepeat = MkRadio(0, L"可反复触发：松开左键再按左键（直到倒计时结束）", 418, 184, 380, VIDC_RB_CDREPEAT, 0, g_fontSmall);

    g_vLblCd = MkLabel(0, L"冷却(ms)", 208, 212, 60, 20);
    g_vEdCooldown = MkEdit(0, 272, 208, 46, 24, VIDC_ED_COOLDOWN);
    g_vHntCd = MkHint(0, L"只对「立即触发」生效：触发一次后这段时间内不再重复触发", 330, 212, 400, 20);

    g_vChkOnlyGame = MkChk(0, L"仅三角洲在前台时触发", 208, 238, 186, VIDC_CHK_ONLYGAME);
    g_vChkFuzzy = MkChk(0, L"拼音模糊匹配（容错）", 410, 238, 180, VIDC_CHK_FUZZY);

    g_vChkAuto = MkChk(0, L"自动检测三角洲：启动后", 208, 264, 196, VIDC_CHK_AUTO);
    g_vEdAutoDelay = MkEdit(0, 412, 260, 40, 24, VIDC_ED_AUTODELAY);
    MkHint(0, L"秒开始监听，退出游戏自动停止", 458, 264, 240, 20);

    MkLabel(0, L"快捷键", 208, 292, 52, 20);
    g_vEdHotkey = MkEdit(0, 264, 288, 100, 24, VIDC_ED_HOTKEY);
    MkLabel(0, L"麦克风", 380, 292, 52, 20);
    g_vCbMic = MkCombo(0, 436, 288, 180, VIDC_CB_MIC);
    FillMicList();

    g_vLblVol = MkLabel(0, L"提示音音量", 208, 320, 70, 20);
    g_vSldVol = MkP(0, L"msctls_trackbar32", L"", WS_TABSTOP | TBS_HORZ | TBS_AUTOTICKS, 284, 314, 150, 26, VIDC_SLD_VOL, g_font);
    SendMessageW(g_vSldVol, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
    SendMessageW(g_vSldVol, TBM_SETTICFREQ, 10, 0);
    SendMessageW(g_vSldVol, TBM_SETPOS, TRUE, 60);
    g_vLblVolVal = MkP(0, L"STATIC", L"60%", SS_LEFT, 440, 318, 44, 20, VIDC_LBL_VOLVAL, g_font);
    g_vBtnPreview = MkP(0, L"BUTTON", L"试听", WS_TABSTOP | BS_PUSHBUTTON, 488, 314, 60, 26, VIDC_BTN_PREVIEW, g_font);

    g_vBtnToggle = MkBtn(0, L"开始监听", 208, 348, 96, VIDC_BTN_TOGGLE);
    g_vBtnTest = MkBtn(0, L"测试按键", 310, 348, 96, VIDC_BTN_TEST);
    g_vBtnSave = MkBtn(0, L"保存配置", 412, 348, 96, VIDC_BTN_SAVE);
    g_vStatus = MkP(0, L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, 524, 348, 364, 28, IDC_VSTATUS, g_fontBold);
    g_vHeard = MkHint(0, L"最近识别：", 208, 382, 680, 18);

    // 日志卡
    MkSec(0, L"运行日志", 208, 418);
    MkHint(0, L"helper.log", 820, 420, 70, 18);
    g_hLog = MkP(0, L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_NOHIDESEL, 208, 444, 680, 152, IDC_LOG, g_fontLog);
    // ================= 页面 1：Alt 防卡 =================
    MkSec(1, L"Alt 防卡", 208, 76);
    g_hChkAlt = MkChk(1, L"启用 Alt 防卡（只在游戏运行时生效）", 208, 102, 300, IDC_CHK_ALT, g_fontBold);
    MkLabel(1, L"补发延迟", 208, 136, 60, 20);
    g_hAltDelay = MkP(1, L"EDIT", L"", WS_BORDER | ES_CENTER | ES_AUTOHSCROLL, 272, 132, 50, 24, IDC_EDIT_ALT_DELAY, g_font);
    MkHint(1, L"秒（可填小数 0.02~5）", 328, 136, 170, 20);
    g_hAltCount = MkP(1, L"STATIC", L"已帮你复位 Alt：0 次", SS_RIGHT, 660, 136, 228, 20, IDC_ALT_COUNT, g_fontBold);
    MkP(1, L"STATIC", L"按住 Alt 再按任意键后，游戏会把 Alt 判成一直按住 → 松开 Alt 后按设定秒数自动补发一次 Alt 松开；补发前再按 Alt 会取消这次补发。", SS_LEFT,
        208, 170, 680, 42, IDC_ALT_DESC, g_fontSmall);
    MkHint(1, L"只有以下条件全部满足才真正补发：键盘上没有按着其它键 + 三角洲在前台 + 最多等 5 秒（超时放弃本次）", 208, 222, 680, 20);
    MkHint(1, L"只按 Alt（没按其它键）不会触发；若游戏以管理员身份运行，本程序也要以管理员身份运行。", 208, 246, 680, 20);

    MkSec(1, L"为什么会有这个问题", 208, 326);
    MkP(1, L"STATIC", L"用 Alt+D / Alt+F 这类组合键时，游戏偶尔会漏掉 Alt 抬起的消息，于是把 Alt 当成一直按住（技能锁住、画面提示 Alt 被按住）。\r\n本功能就是替你补发一次「左 Alt 松开」，等价于你再按一下 Alt；日志右侧会记录已经帮你复位了多少次。", SS_LEFT,
        208, 354, 680, 50, IDC_ALT_HINT2, g_fontSmall);

    // ================= 页面 2：分辨率自动切换 =================
    MkSec(2, L"分辨率自动切换", 208, 76);
    g_hChkEnable = MkChk(2, L"启用自动切换", 208, 102, 140, IDC_CHK_ENABLE, g_fontBold);
    MkLabel(2, L"游戏运行时", 208, 136, 72, 20);
    g_hComboRes = MkCombo(2, 284, 132, 130, IDC_COMBO_RES);
    MkLabel(2, L"刷新率", 424, 136, 52, 20);
    g_hComboHz = MkCombo(2, 478, 132, 80, IDC_COMBO_HZ);
    MkLabel(2, L"Hz", 562, 136, 24, 20);
    g_hCur = MkP(2, L"STATIC", L"当前：-", SS_RIGHT | SS_CENTERIMAGE | SS_ENDELLIPSIS, 600, 136, 288, 20, IDC_CUR, g_font);

    g_hChkRes2 = MkChk(2, L"退出游戏后固定使用下面的分辨率", 208, 170, 230, IDC_CHK_RES2);
    g_hComboRes2 = MkCombo(2, 444, 166, 130, IDC_COMBO_RES2);
    g_hComboHz2 = MkCombo(2, 588, 166, 80, IDC_COMBO_HZ2);
    MkLabel(2, L"Hz", 672, 170, 24, 20);

    g_hStatus = MkP(2, L"STATIC", L"状态：正在初始化…", SS_LEFT | SS_ENDELLIPSIS, 208, 204, 680, 20, IDC_STATUS, g_fontBold);
    g_hBtnTest = MkBtn(2, L"试一下（切 3 秒后恢复）", 208, 236, 190, IDC_BTN_TEST);
    MkHint(2, L"关闭窗口的默认行为可在「设置」页调整", 412, 242, 480, 18);

    MkSec(2, L"提示", 208, 316);
    MkP(2, L"STATIC", L"· 进游戏自动切到「游戏运行时」的分辨率；游戏完全退出约 1 秒后按上面设置恢复（勾了「退出游戏后固定使用」就切到那个固定值）。\r\n· 游戏位置（路径）已移到「设置」页，首次安装或路径失效时会自动检测。\r\n· 要是分辨率被改坏了：双击程序文件夹里的「恢复分辨率.bat」，或右键托盘图标 →「退出（恢复分辨率）」。", SS_LEFT,
        208, 344, 680, 70, IDC_RES_HINT, g_fontSmall);
    MkSec(2, L"备用", 208, 424);
    MkHint(2, L"如果游戏正在运行时不想被切分辨率：把上面的「启用自动切换」取消勾选即可（已切换的会先帮你恢复）。", 208, 452, 680, 20);

    // ================= 页面 3：设置 =================
    MkSec(3, L"关于作者", 208, 76);
    MkP(3, L"STATIC", L"作者：770", SS_LEFT, 208, 102, 300, 22, IDC_TXT_AUTHOR, g_fontBold);
    MkHint(3, L"抖音号：1241222599", 208, 126, 300, 18);
    g_hBtnDouyin = MkBtn(3, L"打开抖音主页", 208, 150, 130, IDC_BTN_DOUYIN);
    g_hBtnReward = MkBtn(3, L"打赏作者", 348, 150, 110, IDC_BTN_REWARD);
    MkHint(3, L"觉得好用可以请作者喝杯咖啡～ 本程序免费使用，无广告无联网。", 208, 184, 680, 18);

    MkSec(3, L"游戏位置", 208, 232);
    MkLabel(3, L"游戏路径", 208, 262, 60, 20);
    g_hGameLabel = MkP(3, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | SS_CENTERIMAGE, 272, 260, 404, 22, IDC_GAME_LABEL, g_font);
    g_hBtnDetect = MkBtn(3, L"自动检测并应用", 688, 258, 190, IDC_BTN_DETECT);
    MkHint(3, L"首次安装（没有配置文件）或路径失效时会自动检测一次；换电脑/换盘后可点「自动检测并应用」", 208, 292, 680, 18);

    MkSec(3, L"通用", 208, 350);
    g_hChkAutoStart = MkChk(3, L"开机自动启动（启动后最小化到托盘）", 208, 378, 280, IDC_CHK_AUTOSTART);
    g_hChkMinClose = MkChk(3, L"关闭窗口时最小化到托盘（不退出程序）", 208, 402, 300, IDC_CHK_MINCLOSE);
    MkBtn(3, L"打开程序文件夹", 208, 430, 130, IDC_BTN_OPENFOLDER);
    MkBtn(3, L"打开日志文件", 348, 430, 120, IDC_BTN_OPENLOG);
    MkBtn(3, L"清除残留并卸载", 478, 430, 140, IDC_BTN_CLEANUP);
    MkHint(3, L"不勾「关闭窗口时最小化到托盘」则点关闭按钮直接退出（会先恢复分辨率）；「清除残留并卸载」会删掉 exe，不可恢复", 208, 460, 680, 18);

    MkSec(3, L"信息", 208, 496);
    g_hTxtCfg = MkP(3, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 208, 520, 680, 18, IDC_TXT_CFG, g_fontSmall);
    g_hTxtLog = MkP(3, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 208, 541, 680, 18, IDC_TXT_LOG, g_fontSmall);
    g_hTxtVer = MkP(3, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 208, 562, 680, 18, IDC_TXT_VER, g_fontSmall);
    g_hTxtModel = MkP(3, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 208, 583, 680, 18, IDC_TXT_MODEL, g_fontSmall);
    // 游戏路径 tooltip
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

    SwitchPage(0);
}

// ------------------------------------------------------------ 窗口过程
static void OpenUrl(const wchar_t* url) { ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL); }
static void OpenPath(const std::wstring& p) { ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_hwnd = hwnd;
            BuildUi();
            ApplyConfigToUi();
            LoadModes();
            UpdateGameLabel();
            UpdateCurrentLabel();
            UpdateAltCountLabel();
            {
                Config c;
                { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; }
                if (c.resEnabled) SetStatus(L"已启用 · 等待三角洲启动…", RGB(110, 120, 133));
                else SetStatus(L"已停用 · 不会自动改分辨率", RGB(150, 150, 150));
            }
            UpdateVoiceStatus();
            RefreshArrows();
            Log(std::wstring(kAppTitle) + L" " + kVersion + L" 已启动");
            Log(IsProcessElevated()
                    ? L"权限：管理员（可向管理员权限的游戏发送按键）"
                    : L"权限：普通用户 —— 若三角洲以管理员身份运行，按键会被系统拦截，请以管理员身份运行本程序");
            return 0;
        }
        case WM_NCHITTEST: {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd, &pt);
            if (PtInS(MinBtnRect(), pt) || PtInS(CloseBtnRect(), pt)) return HTCLIENT;
            if (pt.y < S(56)) return HTCAPTION;
            if (pt.x < S(176) && pt.y < S(76)) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_LBUTTONDOWN: {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            for (int i = 0; i < 4; ++i) {
                if (PtInS(NavRect(i), pt)) { if (i != g_page) SwitchPage(i); return 0; }
            }
            if (PtInS(MinBtnRect(), pt)) { ShowWindow(hwnd, SW_MINIMIZE); return 0; }
            if (PtInS(CloseBtnRect(), pt)) { PostMessageW(hwnd, WM_CLOSE, 0, 0); return 0; }
            return 0;
        }
        case WM_MOUSEMOVE: {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (!g_mouseTracking) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                g_mouseTracking = true;
            }
            int nh = -1;
            for (int i = 0; i < 4; ++i) if (PtInS(NavRect(i), pt)) nh = i;
            int bh = -1;
            if (PtInS(MinBtnRect(), pt)) bh = 0;
            else if (PtInS(CloseBtnRect(), pt)) bh = 1;
            if (nh != g_navHover || bh != g_topBtnHover) {
                g_navHover = nh;
                g_topBtnHover = bh;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            g_mouseTracking = false;
            if (g_navHover != -1 || g_topBtnHover != -1) { g_navHover = -1; g_topBtnHover = -1; InvalidateRect(hwnd, nullptr, FALSE); }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            PaintUi(hwnd, dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wp;
            int id = GetDlgCtrlID((HWND)lp);
            COLORREF tc = kClrText;
            switch (id) {
                case IDC_SEC_TITLE: tc = kClrAccent; break;
                case IDC_STATUS: tc = g_statusColor; break;
                case IDC_CUR: tc = kClrMuted; break;
                case IDC_GAME_LABEL: tc = g_gameLabelColor; break;
                case IDC_HINT: case IDC_VHEARD: case IDC_VLBL_HINT: tc = kClrMuted; break;
                case IDC_ALT_DESC: case IDC_ALT_HINT2: case IDC_RES_HINT: tc = kClrMuted; break;
                case IDC_TXT_CFG: case IDC_TXT_LOG: case IDC_TXT_VER: case IDC_TXT_MODEL: tc = kClrMuted; break;
                case IDC_VSTATUS: tc = kClrAccent; break;
                default: break;
            }
            if (!IsWindowEnabled((HWND)lp)) tc = RGB(170, 178, 190);  // 禁用态统一浅灰
            SetTextColor(hdc, tc);
            SetBkColor(hdc, kClrCard);
            SetBkMode(hdc, TRANSPARENT);
            return (LRESULT)g_whiteBrush;
        }
        case WM_CTLCOLORBTN: {
            HDC hdc = (HDC)wp;
            SetBkColor(hdc, kClrCard);
            SetTextColor(hdc, kClrText);
            return (LRESULT)g_whiteBrush;
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = (HDC)wp;
            if (!IsWindowEnabled((HWND)lp)) {
                SetBkColor(hdc, RGB(240, 242, 245));
                SetTextColor(hdc, RGB(170, 178, 190));
                return (LRESULT)(g_editDisBrush ? g_editDisBrush : g_editBrush);
            }
            SetBkColor(hdc, kClrEdit);
            SetTextColor(hdc, kClrText);
            return (LRESULT)g_editBrush;
        }
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = (HDC)wp;
            SetBkColor(hdc, kClrCard);
            SetTextColor(hdc, kClrText);
            return (LRESULT)g_whiteBrush;
        }
        case WM_MEASUREITEM: {
            MEASUREITEMSTRUCT* mi = (MEASUREITEMSTRUCT*)lp;
            if (mi && mi->CtlType == ODT_COMBOBOX) { mi->itemHeight = (UINT)S(24); return TRUE; }
            break;
        }
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)lp;
            if (!di) break;
            if (di->CtlType == ODT_BUTTON) {
                bool checked = ChkGet(di->hwndItem);
                bool dis = (di->itemState & ODS_DISABLED) != 0;
                bool radio = IsRadioId((int)di->CtlID);
                RECT rc = di->rcItem;
                HBRUSH bb = CreateSolidBrush(kClrCard);
                FillRect(di->hDC, &rc, bb);
                DeleteObject(bb);
                wchar_t buf[256] = { 0 };
                GetWindowTextW(di->hwndItem, buf, 256);
                COLORREF tclr = dis ? RGB(110, 120, 132) : kClrText;
                if (radio) {
                    int d = S(15);
                    int cy = (rc.top + rc.bottom) / 2;
                    RECT cr = { rc.left + S(1), cy - d / 2, rc.left + S(1) + d, cy - d / 2 + d };
                    HPEN cp = CreatePen(PS_SOLID, 2, dis ? RGB(198, 205, 214) : (checked ? kClrAccent : RGB(162, 174, 188)));
                    HBRUSH cb = CreateSolidBrush(kClrCard);
                    HGDIOBJ ob = SelectObject(di->hDC, cb), op = SelectObject(di->hDC, cp);
                    Ellipse(di->hDC, cr.left, cr.top, cr.right + 1, cr.bottom + 1);
                    SelectObject(di->hDC, ob);
                    SelectObject(di->hDC, op);
                    DeleteObject(cb);
                    DeleteObject(cp);
                    if (checked) {
                        int dd = d - S(6);
                        HBRUSH db = CreateSolidBrush(dis ? RGB(198, 205, 214) : kClrAccent);
                        HPEN np = CreatePen(PS_SOLID, 1, dis ? RGB(198, 205, 214) : kClrAccent);
                        HGDIOBJ ob2 = SelectObject(di->hDC, db), op2 = SelectObject(di->hDC, np);
                        int cx = cr.left + d / 2, cyy = cr.top + d / 2;
                        Ellipse(di->hDC, cx - dd / 2, cyy - dd / 2, cx - dd / 2 + dd, cyy - dd / 2 + dd);
                        SelectObject(di->hDC, ob2);
                        SelectObject(di->hDC, op2);
                        DeleteObject(db);
                        DeleteObject(np);
                    }
                    RECT tr = { cr.right + S(7), rc.top, rc.right, rc.bottom };
                    SelectObject(di->hDC, g_font);
                    SetTextColor(di->hDC, tclr);
                    SetBkMode(di->hDC, TRANSPARENT);
                    DrawTextW(di->hDC, buf, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                } else {
                    int sw = S(34), sh = S(18);
                    int cy = (rc.top + rc.bottom) / 2;
                    RECT sr = { rc.left, cy - sh / 2, rc.left + sw, cy - sh / 2 + sh };
                    COLORREF fill = checked ? (dis ? RGB(150, 208, 183) : kClrAccent) : RGB(204, 213, 223);
                    HBRUSH sb = CreateSolidBrush(fill);
                    HPEN sp = CreatePen(PS_SOLID, 1, checked ? fill : RGB(190, 200, 212));
                    HGDIOBJ ob = SelectObject(di->hDC, sb), op = SelectObject(di->hDC, sp);
                    RoundRect(di->hDC, sr.left, sr.top, sr.right + 1, sr.bottom + 1, sh, sh);
                    SelectObject(di->hDC, ob);
                    SelectObject(di->hDC, op);
                    DeleteObject(sb);
                    DeleteObject(sp);
                    int kd = sh - S(4);
                    RECT kr;
                    if (checked) { kr = { sr.right - kd - S(2), cy - kd / 2, sr.right - S(2), cy - kd / 2 + kd }; }
                    else { kr = { sr.left + S(2), cy - kd / 2, sr.left + S(2) + kd, cy - kd / 2 + kd }; }
                    HBRUSH kb = CreateSolidBrush(RGB(255, 255, 255));
                    HPEN kp = CreatePen(PS_SOLID, 1, checked ? fill : RGB(172, 184, 198));
                    HGDIOBJ ob2 = SelectObject(di->hDC, kb), op2 = SelectObject(di->hDC, kp);
                    Ellipse(di->hDC, kr.left, kr.top, kr.right + 1, kr.bottom + 1);
                    SelectObject(di->hDC, ob2);
                    SelectObject(di->hDC, op2);
                    DeleteObject(kb);
                    DeleteObject(kp);
                    RECT tr = { sr.right + S(8), rc.top, rc.right, rc.bottom };
                    SelectObject(di->hDC, g_font);
                    SetTextColor(di->hDC, tclr);
                    SetBkMode(di->hDC, TRANSPARENT);
                    DrawTextW(di->hDC, buf, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                }
                return TRUE;
            }
            if (di->CtlType == ODT_COMBOBOX) {
                bool field = (di->itemID == (UINT)-1);
                COLORREF bg = field ? kClrCard : ((di->itemState & ODS_SELECTED) ? RGB(224, 237, 252) : kClrCard);
                HBRUSH bb = CreateSolidBrush(bg);
                FillRect(di->hDC, &di->rcItem, bb);
                DeleteObject(bb);
                wchar_t buf[256] = { 0 };
                if (field) {
                    int sel = (int)SendMessageW(di->hwndItem, CB_GETCURSEL, 0, 0);
                    if (sel >= 0) SendMessageW(di->hwndItem, CB_GETLBTEXT, sel, (LPARAM)buf);
                } else {
                    SendMessageW(di->hwndItem, CB_GETLBTEXT, di->itemID, (LPARAM)buf);
                }
                RECT rc = di->rcItem;
                rc.left += S(8);
                rc.right -= S(4);
                if (field) rc.right -= S(18);
                SelectObject(di->hDC, g_font);
                SetTextColor(di->hDC, (di->itemState & ODS_DISABLED) ? RGB(110, 120, 132) : kClrText);
                SetBkMode(di->hDC, TRANSPARENT);
                DrawTextW(di->hDC, buf, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                return TRUE;
            }
            break;
        }
        case WM_HSCROLL: {
            if (g_vSldVol && (HWND)lp == g_vSldVol) {
                int v = (int)SendMessageW(g_vSldVol, TBM_GETPOS, 0, 0);
                { std::lock_guard<std::mutex> lk(g_cfgMu); g_cfg.beepVolume = v; }
                VSetText(g_vLblVolVal, std::to_wstring(v) + L"%");
                RebuildToneWavs();
            }
            return 0;
        }
        case WM_HOTKEY: {
            if (wp == 1) {
                bool ven;
                { std::lock_guard<std::mutex> lk(g_cfgMu); ven = g_cfg.voiceEnabled; }
                if (!ven) {
                    ChkSet(g_vChkVoice, true);
                    ApplyUiToConfig();
                    SaveConfig();
                    RefreshVoiceRunState();
                } else ToggleWorker();
            }
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            // 下拉展开 / 收起时重画箭头（展开时箭头朝上、改成绿色）
            if (code == CBN_DROPDOWN || code == CBN_CLOSEUP) {
                HWND cb = (HWND)lp;
                for (int i = 0; i < 4 && cb; ++i)
                    for (HWND c : g_pageCtrls[i])
                        if ((HWND)GetWindowLongPtrW(c, GWLP_USERDATA) == cb) InvalidateRect(c, nullptr, FALSE);
            }
            // 下拉框选择变化：CBN_SELCHANGE = 1（注意和 BN_CLICKED = 0 区分，不能放进下面的 BN_CLICKED 分支里）
            if (code == CBN_SELCHANGE) {
                if (id == IDC_COMBO_RES) { OnResolutionChanged(); RefreshArrows(); }
                else if (id == IDC_COMBO_HZ) { OnHzChanged(); RefreshArrows(); }
                else if (id == IDC_COMBO_RES2) { OnAfterResChanged(); RefreshArrows(); }
                else if (id == IDC_COMBO_HZ2) { OnAfterHzChanged(); RefreshArrows(); }
                else if (id == VIDC_CB_MIC) {
                    ApplyUiToConfig();
                    SaveConfig();
                    wchar_t nm[128] = { 0 };
                    int sel = (int)SendMessageW(g_vCbMic, CB_GETCURSEL, 0, 0);
                    if (sel >= 0) SendMessageW(g_vCbMic, CB_GETLBTEXT, (WPARAM)sel, (LPARAM)nm);
                    Log(std::wstring(L"麦克风：") + nm + (g_running ? L"（正在监听，先停再开始监听后生效）" : L""));
                }
                return 0;
            }
            if (code == BN_CLICKED) {
                // 自绘开关 / 单选：自己维护状态（BS_OWNERDRAW 不自动改状态）
                {
                    HWND ctl = GetDlgItem(hwnd, id);
                    if (ctl) {
                        if (IsRadioId(id)) {
                            if (id == VIDC_RB_IMMEDIATE) { ChkSet(g_vRbImmediate, true); ChkSet(g_vRbConfirm, false); }
                            else if (id == VIDC_RB_CONFIRM) { ChkSet(g_vRbConfirm, true); ChkSet(g_vRbImmediate, false); }
                            else if (id == VIDC_RB_NEXT_ROUND) { ChkSet(g_vRbNextRound, true); ChkSet(g_vRbCdRepeat, false); }
                            else { ChkSet(g_vRbCdRepeat, true); ChkSet(g_vRbNextRound, false); }
                        } else {
                            wchar_t cls[32] = { 0 };
                            GetClassNameW(ctl, cls, 32);
                            if (cls[0] == L'B' || cls[0] == L'b') ChkSet(ctl, !ChkGet(ctl));
                        }
                    }
                }
                if (id == VIDC_BTN_TOGGLE) {
                    ToggleWorker();
                } else if (id == VIDC_BTN_TEST) {
                    ApplyUiToConfig();
                    Config c;
                    { std::lock_guard<std::mutex> lk(g_cfgMu); c = g_cfg; }
                    KeyTap kt = ParseKey(c.key);
                    if (kt.valid) {
                        DWORD err = 0;
                        int held = 0;
                        if (SendKeyTap(kt, &err, &held)) Log(L"测试：已发送按键 " + c.key + L"（按住 " + std::to_wstring(held) + L"ms）");
                        else Log(L"测试：按键注入失败（错误码 " + std::to_wstring(err) + L"）");
                    } else {
                        Log(L"按键设置无效：" + c.key + L"（示例：U / F5 / ctrl+G / mouse_x1）");
                    }
                } else if (id == VIDC_BTN_SAVE) {
                    ApplyUiToConfig();
                    SaveConfig();
                    RegisterHotkeyFromConfig();
                    ApplyAutoTimer();
                    RefreshVoiceRunState();
                    std::wstring kw;
                    { std::lock_guard<std::mutex> lk(g_cfgMu); kw = g_cfg.keywords; }
                    Log(L"配置已保存（关键词：" + kw + L"）");
                } else if (id == VIDC_CHK_AUTO) {
                    ApplyUiToConfig();
                    SaveConfig();
                    ApplyAutoTimer();
                    UpdateVoiceStatus();
                } else if (id == VIDC_BTN_PREVIEW) {
                    PlayTone(g_wavPreview);
                } else if (id == VIDC_RB_IMMEDIATE || id == VIDC_RB_CONFIRM) {
                    ApplyUiToConfig();
                    SaveConfig();
                    StopCountdown();          // 换触发方式时把还在跑的倒计时停掉（立即触发下不该有倒计时、也不该响提示音）
                    UpdateTriggerModeUi();
                    UpdateVoiceStatus();
                    bool cd;
                    { std::lock_guard<std::mutex> lk(g_cfgMu); cd = (g_cfg.triggerMode == 1); }
                    Log(cd ? L"触发方式：倒计时确认（按鼠标左键触发）" : L"触发方式：立即触发（不播放提示音）");
                } else if (id == VIDC_RB_NEXT_ROUND || id == VIDC_RB_CDREPEAT) {
                    ApplyUiToConfig();
                    SaveConfig();
                    bool rep;
                    { std::lock_guard<std::mutex> lk(g_cfgMu); rep = (g_cfg.cdRepeat == 1); }
                    Log(rep ? L"倒计时触发后：可反复触发（松开左键再按左键，直到倒计时结束）" : L"倒计时触发后：本轮结束，下一句关键词立刻开始新一轮");
                } else if (id == IDC_CHK_VOICE) {
                    ApplyUiToConfig();
                    SaveConfig();
                    bool ve;
                    { std::lock_guard<std::mutex> lk(g_cfgMu); ve = g_cfg.voiceEnabled; }
                    Log(ve ? L"语音助手：已启用" : L"语音助手：已停用");
                    RefreshVoiceRunState();
                } else if (id == IDC_CHK_AUTOSTART) {
                    bool v = ChkGet(g_hChkAutoStart);
                    SetAutoStart(v);
                    Log(v ? L"已开启开机自动启动。" : L"已关闭开机自动启动。");
                    UpdateSettingsInfo();
                } else if (id == IDC_CHK_MINCLOSE) {
                    bool v = ChkGet(g_hChkMinClose);
                    { std::lock_guard<std::mutex> lk(g_cfgMu); g_cfg.minimizeOnClose = v; }
                    SaveConfig();
                    Log(v ? L"关闭按钮：最小化到托盘（程序继续在后台工作）" : L"关闭按钮：直接退出程序（会先恢复分辨率）");
                    UpdateSettingsInfo();
                } else if (id == IDC_CHK_ALT) {
                    bool v = ChkGet(g_hChkAlt);
                    ApplyAltEnabled(v);
                } else if (id == IDC_CHK_ENABLE) {
                    bool v = ChkGet(g_hChkEnable);
                    ApplyEnabled(v);
                } else if (id == IDC_BTN_DETECT) {
                    StartDetect();
                } else if (id == IDC_BTN_TEST) {
                    OnTestClick();
                } else if (id == IDC_BTN_CLEANUP) {
                    OnCleanupClick();
                } else if (id == IDC_BTN_DOUYIN) {
                    OpenUrl(kDouyinUrl);
                } else if (id == IDC_BTN_REWARD) {
                    ShowReward();
                } else if (id == IDC_BTN_OPENFOLDER) {
                    OpenPath(g_exeDir);
                } else if (id == IDC_BTN_OPENLOG) {
                    OpenPath(g_logFilePath);
                } else if (id == IDC_CHK_RES2) {
                    bool v = ChkGet(g_hChkRes2);
                    { std::lock_guard<std::mutex> lk(g_cfgMu); g_cfg.afterFixed = v; }
                    SaveConfig();
                    EnableWindow(g_hComboRes2, v ? TRUE : FALSE);
                    EnableWindow(g_hComboHz2, v ? TRUE : FALSE);
                    Log(v ? L"退出游戏后将固定使用所设分辨率。" : L"退出游戏后恢复进入游戏前的分辨率。");
                }
            } else if ((id == IDC_EDIT_ALT_DELAY) && (code == EN_CHANGE)) {
                OnAltDelayChanged();
            } else if ((id == IDC_EDIT_ALT_DELAY) && (code == EN_KILLFOCUS)) {
                OnAltDelayKillFocus();
            }
            return 0;
        }
        case WM_TIMER: {
            if (wp == TIMER_TICK) {
                if (g_pendingDetect) { g_pendingDetect = false; StartDetect(); }
                ReapWorker();
                Tick();
            } else if (wp == TIMER_TEST) {
                OnTestDone();
            } else if (wp == TIMER_ALT) {
                AltTick();
            } else if (wp == VTIMER_AUTO) {
                AutoTick();
            } else if (wp == VTIMER_COUNTDOWN) {
                CountdownTick();
            }
            return 0;
        }
        case VWM_COUNTDOWN:
            StartCountdown();
            return 0;
        case WM_APP_DETECT_DONE: {
            std::wstring* p = (std::wstring*)lp;
            if (p) { std::wstring exe = *p; delete p; OnDetectFinished(exe); }
            return 0;
        }
        case WM_APP_TRAY: {
            int ev = (int)lp;
            if (ev == WM_LBUTTONDBLCLK) ShowMain();
            else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) ShowTrayMenu();
            return 0;
        }
        case VWM_LOG: {
            std::wstring* s = (std::wstring*)lp;
            if (s) { Log(*s); delete s; }
            return 0;
        }
        case VWM_STATUS: {
            std::wstring* s = (std::wstring*)lp;
            if (s) { VSetText(g_vStatus, *s); delete s; }
            return 0;
        }
        case VWM_HEARD: {
            std::wstring* s = (std::wstring*)lp;
            if (s) { VSetText(g_vHeard, L"最近识别：" + *s); delete s; }
            return 0;
        }
        case VWM_TRIGGER:
            ReapWorker();
            UpdateVoiceStatus();
            return 0;
        case WM_CLOSE: {
            // 由「设置 → 通用 → 关闭窗口时最小化到托盘」决定：最小化到托盘 或 直接退出
            ApplyUiToConfig();
            SaveConfig();
            bool minClose;
            { std::lock_guard<std::mutex> lk(g_cfgMu); minClose = g_cfg.minimizeOnClose; }
            if (!minClose) { QuitApp(); return 0; }
            ShowWindow(hwnd, SW_HIDE);
            if (!g_trayHintShown) {
                g_trayHintShown = true;
                Balloon(kAppTitle, L"已最小化到托盘，右键托盘图标可退出。");
            }
            return 0;
        }
        case WM_DESTROY: {
            StopWorkerAndWait();
            if (g_cdActive) StopCountdown();
            KillTimer(hwnd, VTIMER_AUTO);
            KillTimer(hwnd, VTIMER_COUNTDOWN);
            KillTimer(hwnd, TIMER_TICK);
            KillTimer(hwnd, TIMER_ALT);
            if (g_hotkeyRegistered) { UnregisterHotKey(hwnd, 1); g_hotkeyRegistered = false; }
            if (g_altHook) { UnhookWindowsHookEx(g_altHook); g_altHook = nullptr; }
            RemoveTray();
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ------------------------------------------------------------ 崩溃日志
// 出了未处理异常也留一条记录（只用 Win32 API，崩溃时不依赖 C++ 运行时）
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS *ep) {
    DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    void *addr = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t buf[256];
    wsprintfW(buf, L"[%02d:%02d:%02d] 程序异常崩溃：错误码 0x%08X，地址 %p\r\n", st.wHour, st.wMinute, st.wSecond, code, addr);
    HANDLE h = CreateFileW(g_logFilePath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        std::string u = WideToUtf8(buf);
        DWORD wrote = 0;
        WriteFile(h, u.data(), (DWORD)u.size(), &wrote, nullptr);
        FlushFileBuffers(h);
        CloseHandle(h);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

// ------------------------------------------------------------ 入口
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInstance;
    wchar_t exePath[MAX_PATH * 2];
    DWORD nExe = GetModuleFileNameW(nullptr, exePath, MAX_PATH * 2);
    g_exeDir = DirNameOf(std::wstring(exePath, nExe));
    g_modelDir = g_exeDir + L"\\" + kModelSub;
    g_logFilePath = g_exeDir + L"\\helper.log";

    {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(g_logFilePath.c_str(), GetFileExInfoStandard, &fad) &&
            fad.nFileSizeHigh == 0 && fad.nFileSizeLow > 2 * 1024 * 1024) {
            std::wstring oldLog = g_exeDir + L"\\helper.old.log";
            MoveFileExW(g_logFilePath.c_str(), oldLog.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool minimized = false, noElevate = false, testMutex = false, cliRestore = false, cliQuiet = false;
    std::wstring selftestWav;
    for (int i = 1; i < argc; ++i) {
        if (!_wcsicmp(argv[i], L"--minimized") || !_wcsicmp(argv[i], L"--min")) minimized = true;
        else if (!_wcsicmp(argv[i], L"--no-elevate")) noElevate = true;
        else if (!_wcsicmp(argv[i], L"--test-mutex")) testMutex = true;
        else if (!_wcsicmp(argv[i], L"--restore")) cliRestore = true;
        else if (!_wcsicmp(argv[i], L"--quiet")) cliQuiet = true;
        else if (!_wcsicmp(argv[i], L"--selftest") && i + 1 < argc) selftestWav = argv[++i];
    }

    SetCurrentDirectoryW(g_exeDir.c_str()); // vosk 用 ANSI 相对路径打开模型
    SetUnhandledExceptionFilter(CrashFilter);
    InitPinyin();
    LoadConfig();

    if (cliRestore) return CliRestore(cliQuiet); // 应急恢复（不受单实例限制）
    if (!selftestWav.empty()) return RunSelfTest(selftestWav);

    // 管理员提权（三角洲以管理员运行，普通权限 SendInput 会被 UIPI 拦截）
    if (!noElevate && !IsProcessElevated()) {
        std::wstring selfArgs;
        for (int i = 1; i < argc; ++i) {
            if (i > 1) selfArgs += L' ';
            std::wstring a = argv[i];
            if (a.find(L' ') != std::wstring::npos || a.find(L'\t') != std::wstring::npos || a.find(L'"') != std::wstring::npos)
                selfArgs += L'"' + a + L'"';
            else
                selfArgs += a;
        }
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        sei.lpFile = exePath;
        sei.lpParameters = selfArgs.empty() ? nullptr : selfArgs.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei)) {
            if (sei.hProcess) CloseHandle(sei.hProcess);
            return 0;
        }
    }

    // 单实例
    HANDLE mtx = CreateMutexW(nullptr, TRUE, testMutex ? L"DGVA_SingleInstance_Mutex_TEST" : L"DGVA_SingleInstance_Mutex");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND ex = FindWindowW(L"DgvaMain", nullptr);
        if (ex) { ShowWindow(ex, SW_RESTORE); SetForegroundWindow(ex); }
        else MessageBoxW(nullptr, (std::wstring(kAppTitle) + L" 已经在运行中（看屏幕右下角托盘图标）。").c_str(), kAppTitle, MB_OK | MB_ICONINFORMATION);
        return 0;
    }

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

    InitDarkApp(); // 让标准控件（复选框 / 输入框 / 下拉框 / 滚动条）走 Win10 暗色主题

    g_bgColor = kClrBg;
    g_bgBrush = CreateSolidBrush(g_bgColor);
    g_whiteBrush = CreateSolidBrush(kClrCard);
    g_editBrush = CreateSolidBrush(kClrEdit);
    g_editDisBrush = CreateSolidBrush(RGB(240, 242, 245));
    g_font = MakeFont(9, FW_NORMAL);
    g_fontBold = MakeFont(9, FW_BOLD);
    g_fontTitle = MakeFont(16, FW_BOLD);
    g_fontPageTitle = MakeFont(15, FW_BOLD);
    g_fontSmall = MakeFont(8, FW_NORMAL);
    g_fontLog = MakeFont(9, FW_NORMAL);
    g_fontSection = MakeFont(11, FW_BOLD);

    g_iconBig = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    g_iconSmall = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);

    RebuildToneWavs();

    if (g_cfg.switched && g_cfg.normalW > 0 && g_cfg.normalH > 0) {
        g_switched = true;
        g_normalValid = true;
        g_normalW = g_cfg.normalW;
        g_normalH = g_cfg.normalH;
        g_normalHz = g_cfg.normalHz;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = g_iconBig;
    wc.hIconSm = g_iconSmall;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"DgvaMain";
    if (!RegisterClassExW(&wc)) return 1;

    // 下拉箭头覆盖层窗口类
    WNDCLASSEXW wc3{};
    wc3.cbSize = sizeof(wc3);
    wc3.lpfnWndProc = ArrowProc;
    wc3.hInstance = hInstance;
    wc3.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc3.hbrBackground = nullptr;
    wc3.lpszClassName = L"DhArrow";
    RegisterClassExW(&wc3);

    // 打赏二维码窗口的窗口类
    WNDCLASSEXW wc2{};
    wc2.cbSize = sizeof(wc2);
    wc2.style = CS_HREDRAW | CS_VREDRAW;
    wc2.lpfnWndProc = RewardWndProc;
    wc2.hInstance = hInstance;
    wc2.hIcon = g_iconBig;
    wc2.hIconSm = g_iconSmall;
    wc2.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc2.hbrBackground = CreateSolidBrush(RGB(255, 255, 255));
    wc2.lpszClassName = L"DeltaGameHelperRewardWnd";
    RegisterClassExW(&wc2);

    // 无边框窗口（自绘标题栏：可拖动，右侧自绘最小化/关闭）
    DWORD style = WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN;
    int ww = S(920), wh = S(620);
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    std::wstring title = std::wstring(kAppTitle) + L" " + kVersion;
    HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"DgvaMain", title.c_str(), style,
        (sw - ww) / 2, (sh - wh) / 2, ww, wh, nullptr, nullptr, hInstance, nullptr);
    if (!hwnd) return 1;

    SaveConfig(); // 首次运行写出一份默认配置

    if (g_cfg.gameExe.empty() || !PathExists(g_cfg.gameExe)) g_pendingDetect = true;

    AddTray();
    ShowWindow(hwnd, minimized ? SW_HIDE : (nCmdShow ? nCmdShow : SW_SHOW));
    UpdateWindow(hwnd);

    SetTimer(hwnd, TIMER_TICK, 1000, nullptr);
    g_altHook = SetWindowsHookExW(WH_KEYBOARD_LL, AltHookProc, hInstance, 0);
    if (!g_altHook) Log(L"Alt 防卡：键盘钩子安装失败，该功能不可用。");
    ApplyAltTimer();   // Alt 防卡开启时才启 10ms 定时器（关着就不必 100Hz 空转）

    RegisterHotkeyFromConfig();
    if (g_cfg.autoMode) SetTimer(hwnd, VTIMER_AUTO, 1000, nullptr);
    if (g_cfg.masterEnabled && g_cfg.voiceEnabled && !g_cfg.autoMode && g_cfg.startOnLaunch) StartWorker();

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    if (g_altHook) { UnhookWindowsHookEx(g_altHook); g_altHook = nullptr; }
    RemoveTray();
    Gdiplus::GdiplusShutdown(gdiToken);
    CoUninitialize();
    return 0;
}
