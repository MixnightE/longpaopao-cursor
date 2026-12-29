#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <shellapi.h>
#ifndef SHUBEAN_DESKTOP_ONLY
#include <psapi.h>
#endif
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "shu_renderer.h"
#include "shu_controller.h"
#include "game_guard.h"
#include "shell_worker.h"
#ifndef SHUBEAN_DESKTOP_ONLY
#include "png_writer.h"
#endif

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#ifndef SHUBEAN_DESKTOP_ONLY
#pragma comment(lib, "psapi.lib")
#endif
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "dwmapi.lib")
#endif

namespace {

constexpr UINT WM_TRAYICON = WM_APP + 101;
constexpr UINT TRAY_ID     = 1;

enum MenuCmd : UINT {
    CMD_SIZE_S       = 1001,
    CMD_SIZE_M       = 1002,
    CMD_SIZE_L       = 1003,
    CMD_STICKER      = 1010,
    CMD_GAME_SILENCE = 1011,
    CMD_HIDE_CAPTURE = 1013,

    // Adjustable text-edit translucency percentage (100 = disabled / opaque)
    CMD_TEXT_PCT_100 = 1040,
    CMD_TEXT_PCT_80  = 1041,
    CMD_TEXT_PCT_60  = 1042,
    CMD_TEXT_PCT_40  = 1043,
    CMD_TEXT_PCT_25  = 1044,
    CMD_TEXT_PCT_15  = 1045,

    // Selectable FPS cap
    CMD_FPS_30       = 1050,
    CMD_FPS_60       = 1051,
    CMD_FPS_120      = 1052,

    // Selectable chase speed mode
    CMD_SPEED_NORMAL = 1060,
    CMD_SPEED_TURBO  = 1061,

    CMD_DEMO_HAPPY   = 1020,
    CMD_DEMO_LONG    = 1021,
    CMD_DEMO_NOD     = 1022,
    CMD_DEMO_SHOCK   = 1023,
    CMD_DEMO_SLEEP   = 1024,
    CMD_DEMO_ZOOM    = 1025,
    CMD_PAUSE        = 1030,
    CMD_DIAG_0       = 1070, // DIAG modes 0..5
    CMD_EXIT         = 1099,
};

struct AppConfig {
    int  sizePreset       = 1;     // 0=S(156), 1=M(204), 2=L(256)
    int  textOpacityPct   = 40;    // 100(off), 80, 60, 40, 25, 15
    int  fpsCap           = 60;    // 30, 60, 120
    int  speedMode        = 1;     // 0=Normal, 1=Turbo (time-based boost)
    bool stickerBorder    = true;
    bool gameSilence      = true;
    bool hideInCapture    = false;
    bool paused           = false;
};

struct RawMouseAccum {
    bool leftDown = false;
    bool leftClicked = false;
    bool rightClicked = false;
    bool middleClicked = false;
    float scrollDelta = 0.0f;
};

// DIAG: one row per frame, written to diag.csv next to the exe
struct DiagRow {
    float t, interval, pump, guard, render, present, zorder, tip, late;
    int mode, zact, taskbarTop, curX, curY, petY, msgs, fgOwn;
};
const wchar_t* const kDiagNames[] = {L"0 修正版", L"1 修正前", L"2 修正前 + 模擬原版 CPU 負載"};

struct AppState {
    int diagMode = 0;
    std::vector<DiagRow> diag;
    HWND overlayHwnd = nullptr;
    HWND inputHwnd   = nullptr;
    HICON trayIcon   = nullptr;
    NOTIFYICONDATAW nid{};
    UINT wmTaskbarCreated = 0;
    bool trayRegistered = false;
    int  trayRetryStep = 0;
    std::chrono::steady_clock::time_point nextTrayRetry{};
    bool captureAffinityApplied = false;
    std::wstring configPath;

    HDC     memDC    = nullptr;
    HBITMAP dibBmp   = nullptr;
    HBITMAP oldBmp   = nullptr;
    uint8_t* dibBits = nullptr;
    int     bufW     = 0;
    int     bufH     = 0;

    AppConfig          cfg;
    RawMouseAccum      mouse;
    shu::ShuRenderer   renderer;
    shu::ShuController controller;
    std::unique_ptr<shu::ShellWorker> shell; // everything that has to wait for Explorer

    float curAlpha     = 1.0f;
    bool  overlayShown = false;
    bool  running      = true;
};

AppState* g_app = nullptr;

std::wstring getExeConfigPath() {
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring s(exePath);
    size_t slash = s.find_last_of(L"\\/");
    if (slash != std::wstring::npos) s = s.substr(0, slash + 1);
    return s + L"preferences.ini";
}

void loadConfig(AppConfig& cfg, const std::wstring& path) {
    cfg.sizePreset     = std::clamp<int>(GetPrivateProfileIntW(L"ShuBean", L"SizePreset", 1, path.c_str()), 0, 2);
    cfg.textOpacityPct = std::clamp<int>(GetPrivateProfileIntW(L"ShuBean", L"TextOpacityPct", 40, path.c_str()), 10, 100);
    int fps = GetPrivateProfileIntW(L"ShuBean", L"FpsCap", 60, path.c_str());
    cfg.fpsCap         = (fps == 30 || fps == 120) ? fps : 60;
    cfg.speedMode      = GetPrivateProfileIntW(L"ShuBean", L"SpeedMode", 1, path.c_str()) != 0 ? 1 : 0;
    cfg.stickerBorder  = GetPrivateProfileIntW(L"ShuBean", L"StickerBorder", 1, path.c_str()) != 0;
    cfg.gameSilence    = GetPrivateProfileIntW(L"ShuBean", L"GameSilence", 1, path.c_str()) != 0;
    cfg.hideInCapture  = GetPrivateProfileIntW(L"ShuBean", L"HideInCapture", 0, path.c_str()) != 0;
}

void saveConfig(const AppConfig& cfg, const std::wstring& path) {
    auto writeInt = [&](const wchar_t* key, int val) {
        wchar_t buf[32];
        std::swprintf(buf, std::size(buf), L"%d", val);
        WritePrivateProfileStringW(L"ShuBean", key, buf, path.c_str());
    };
    writeInt(L"SizePreset", cfg.sizePreset);
    writeInt(L"TextOpacityPct", cfg.textOpacityPct);
    writeInt(L"FpsCap", cfg.fpsCap);
    writeInt(L"SpeedMode", cfg.speedMode);
    writeInt(L"StickerBorder", cfg.stickerBorder ? 1 : 0);
    writeInt(L"GameSilence", cfg.gameSilence ? 1 : 0);
    writeInt(L"HideInCapture", cfg.hideInCapture ? 1 : 0);
}

int presetLogicalSize(int preset) {
    if (preset == 0) return 156;
    if (preset == 2) return 256;
    return 204;
}

float getDpiForPoint(int x, int y) {
    POINT pt{x, y};
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static auto fn = reinterpret_cast<GetDpiForMonitorFn>(
        GetProcAddress(LoadLibraryW(L"shcore.dll"), "GetDpiForMonitor"));
    if (fn) {
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(fn(mon, 0, &dx, &dy)) && dx > 0) {
            return static_cast<float>(dx) / 96.0f;
        }
    }
    return 1.0f;
}

void ensureSurface(AppState& app, int w, int h) {
    if (app.bufW == w && app.bufH == h && app.memDC && app.dibBmp) return;
    if (app.memDC) {
        if (app.oldBmp) SelectObject(app.memDC, app.oldBmp);
        if (app.dibBmp) DeleteObject(app.dibBmp);
        DeleteDC(app.memDC);
        app.memDC = nullptr;
        app.dibBmp = nullptr;
        app.oldBmp = nullptr;
        app.dibBits = nullptr;
    }
    HDC screenDC = GetDC(nullptr);
    app.memDC = CreateCompatibleDC(screenDC);
    ReleaseDC(nullptr, screenDC);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    app.dibBmp = CreateDIBSection(app.memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    app.oldBmp = static_cast<HBITMAP>(SelectObject(app.memDC, app.dibBmp));
    app.dibBits = static_cast<uint8_t*>(bits);
    app.bufW = w;
    app.bufH = h;
}

HICON createShuTrayIcon(shu::ShuRenderer& renderer) {
    constexpr int S = 32;
    std::vector<uint8_t> rgba(S * S * 4, 0);
    shu::ShuPose p = shu::ShuPose::rest();
    p.yaw = -0.35f;
    shu::RenderOpts ro;
    ro.width = S;
    ro.height = S;
    ro.scale = 1.25f;
    ro.cameraElevDeg = 12.0f;
    ro.stickerBorder = true;
    ro.groundShadow = false;
    ro.enableFx = false;
    renderer.render(p, ro, rgba.data(), true);

    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = S;
    bi.bV5Height = -S;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask  = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC dc = GetDC(nullptr);
    HBITMAP hColor = CreateDIBSection(dc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!hColor || !bits) return LoadIconW(nullptr, IDI_APPLICATION);

    auto* dst = static_cast<uint8_t*>(bits);
    for (int i = 0; i < S * S; ++i) {
        dst[i * 4 + 0] = rgba[i * 4 + 2];
        dst[i * 4 + 1] = rgba[i * 4 + 1];
        dst[i * 4 + 2] = rgba[i * 4 + 0];
        dst[i * 4 + 3] = rgba[i * 4 + 3];
    }
    // Zero-initialized 1bpp AND mask (passing nullptr leaves uninitialized GDI heap bits that can make the icon invisible!)
    std::vector<uint8_t> maskBits(static_cast<size_t>((S + 7) / 8) * S, 0);
    HBITMAP hMask = CreateBitmap(S, S, 1, 1, maskBits.data());
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = hMask;
    ii.hbmColor = hColor;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(hColor);
    if (hMask) DeleteObject(hMask);
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

void ensureTrayIcon(AppState& app, std::chrono::steady_clock::time_point now, bool forceNow) {
    if (app.trayRegistered || !app.inputHwnd) return;
    if (!forceNow && now < app.nextTrayRetry) return;
    if (Shell_NotifyIconW(NIM_ADD, &app.nid)) {
        app.trayRegistered = true;
        app.trayRetryStep = 0;
    } else {
        static constexpr int kBackoffSec[] = {1, 2, 4, 8, 15};
        int sec = kBackoffSec[std::min(app.trayRetryStep, 4)];
        if (app.trayRetryStep < 4) ++app.trayRetryStep;
        app.nextTrayRetry = now + std::chrono::seconds(sec);
    }
}

void applyCaptureAffinity(AppState& app) {
    if (!app.overlayHwnd) return;
    // Avoid calling SetWindowDisplayAffinity unnecessarily when hideInCapture is disabled at startup!
    if (!app.cfg.hideInCapture && !app.captureAffinityApplied) return;
    DWORD aff = app.cfg.hideInCapture ? 0x00000011u : 0x00000000u;
    SetWindowDisplayAffinity(app.overlayHwnd, aff);
    app.captureAffinityApplied = app.cfg.hideInCapture;
}

void configureOverlayDwm(HWND hwnd) {
    if (!hwnd) return;
    // Disable DWM non-client rendering, transitions, and Win11 rounded-corner chrome on pure per-pixel layered popup
    DWORD ncrp = 1; // DWMNCRP_DISABLED
    DwmSetWindowAttribute(hwnd, 2 /*DWMWA_NCRENDERING_POLICY*/, &ncrp, sizeof(ncrp));
    BOOL disableTrans = TRUE;
    DwmSetWindowAttribute(hwnd, 3 /*DWMWA_TRANSITIONS_FORCEDISABLED*/, &disableTrans, sizeof(disableTrans));
    DWORD cornerPref = 1; // DWMWCP_DONOTROUND
    DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &cornerPref, sizeof(cornerPref));
}

void showTrayMenu(AppState& app) {
    HMENU hMenu = CreatePopupMenu();

    HMENU hSize = CreatePopupMenu();
    AppendMenuW(hSize, MF_STRING | (app.cfg.sizePreset == 0 ? MF_CHECKED : 0), CMD_SIZE_S, L"小 (Small)");
    AppendMenuW(hSize, MF_STRING | (app.cfg.sizePreset == 1 ? MF_CHECKED : 0), CMD_SIZE_M, L"中 (Medium)");
    AppendMenuW(hSize, MF_STRING | (app.cfg.sizePreset == 2 ? MF_CHECKED : 0), CMD_SIZE_L, L"大 (Large)");

    HMENU hTextOp = CreatePopupMenu();
    AppendMenuW(hTextOp, MF_STRING | (app.cfg.textOpacityPct == 100 ? MF_CHECKED : 0), CMD_TEXT_PCT_100, L"关闭 (100% 不透明)");
    AppendMenuW(hTextOp, MF_STRING | (app.cfg.textOpacityPct ==  80 ? MF_CHECKED : 0), CMD_TEXT_PCT_80,  L"80%");
    AppendMenuW(hTextOp, MF_STRING | (app.cfg.textOpacityPct ==  60 ? MF_CHECKED : 0), CMD_TEXT_PCT_60,  L"60%");
    AppendMenuW(hTextOp, MF_STRING | (app.cfg.textOpacityPct ==  40 ? MF_CHECKED : 0), CMD_TEXT_PCT_40,  L"40% (默认)");
    AppendMenuW(hTextOp, MF_STRING | (app.cfg.textOpacityPct ==  25 ? MF_CHECKED : 0), CMD_TEXT_PCT_25,  L"25%");
    AppendMenuW(hTextOp, MF_STRING | (app.cfg.textOpacityPct ==  15 ? MF_CHECKED : 0), CMD_TEXT_PCT_15,  L"15%");

    HMENU hFps = CreatePopupMenu();
    AppendMenuW(hFps, MF_STRING | (app.cfg.fpsCap == 120 ? MF_CHECKED : 0), CMD_FPS_120, L"120 FPS (高刷丝滑)");
    AppendMenuW(hFps, MF_STRING | (app.cfg.fpsCap ==  60 ? MF_CHECKED : 0), CMD_FPS_60,  L"60 FPS (默认)");
    AppendMenuW(hFps, MF_STRING | (app.cfg.fpsCap ==  30 ? MF_CHECKED : 0), CMD_FPS_30,  L"30 FPS (省电)");

    HMENU hSpeed = CreatePopupMenu();
    AppendMenuW(hSpeed, MF_STRING | (app.cfg.speedMode == 1 ? MF_CHECKED : 0), CMD_SPEED_TURBO,  L"涡轮加速 (按时间平滑加速 · 默认)");
    AppendMenuW(hSpeed, MF_STRING | (app.cfg.speedMode == 0 ? MF_CHECKED : 0), CMD_SPEED_NORMAL, L"原速 (温和慢跑)");

    HMENU hDemo = CreatePopupMenu();
    AppendMenuW(hDemo, MF_STRING, CMD_DEMO_HAPPY, L"开心蹦跳 (^ ^)");
    AppendMenuW(hDemo, MF_STRING, CMD_DEMO_LONG,  L"经典拉长豆 (Long Bean)");
    AppendMenuW(hDemo, MF_STRING, CMD_DEMO_NOD,   L"点头嗯。");
    AppendMenuW(hDemo, MF_STRING, CMD_DEMO_SHOCK, L"惊吓炸毛 (O O)");
    AppendMenuW(hDemo, MF_STRING, CMD_DEMO_ZOOM,  L"彩虹冲刺 (Zoomie)");
    AppendMenuW(hDemo, MF_STRING, CMD_DEMO_SLEEP, L"慢慢犯困入睡 (过渡演示)");

    HMENU hDiag = CreatePopupMenu();
    for (int i = 0; i < static_cast<int>(std::size(kDiagNames)); ++i) {
        AppendMenuW(hDiag, MF_STRING | (app.diagMode == i ? MF_CHECKED : 0), CMD_DIAG_0 + i, kDiagNames[i]);
    }
    AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hDiag), L"★ 診斷模式");

    wchar_t textOpLabel[64];
    if (app.cfg.textOpacityPct >= 100) {
        std::swprintf(textOpLabel, std::size(textOpLabel), L"%ls", L"选字/输入时透明度 (已关闭)");
    } else {
        std::swprintf(textOpLabel, std::size(textOpLabel), L"选字/输入时透明度 (%d%%)", app.cfg.textOpacityPct);
    }

    AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hSize),   L"龙泡泡尺寸");
    AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hSpeed),  app.cfg.speedMode == 1 ? L"追逐速度 (涡轮加速)" : L"追逐速度 (原速)");
    AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hFps),    L"刷新率上限");
    AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hTextOp), textOpLabel);
    AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hDemo),   L"动作演示 (中键=拉长豆)");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING | (app.cfg.stickerBorder ? MF_CHECKED : 0), CMD_STICKER,      L"贴纸白边");
    AppendMenuW(hMenu, MF_STRING | (app.cfg.gameSilence   ? MF_CHECKED : 0), CMD_GAME_SILENCE, L"全屏/游戏自动静默");
    AppendMenuW(hMenu, MF_STRING | (app.cfg.hideInCapture ? MF_CHECKED : 0), CMD_HIDE_CAPTURE, L"截图/录屏时隐身");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING | MF_DISABLED | MF_GRAYED, 0, L"作者：Bilibili@Enys型量产机器人10021号");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, CMD_PAUSE, app.cfg.paused ? L"恢复龙泡泡" : L"暂停龙泡泡");
    AppendMenuW(hMenu, MF_STRING, CMD_EXIT,  L"退出");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(app.inputHwnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, app.inputHwnd, nullptr);
    PostMessageW(app.inputHwnd, WM_NULL, 0, 0);
    DestroyMenu(hMenu);
}

void writeDiag(const AppState& app) {
    std::wstring path = app.configPath.substr(0, app.configPath.find_last_of(L"\\/") + 1) + L"diag.csv";
    FILE* f = nullptr;
#ifdef _MSC_VER
    _wfopen_s(&f, path.c_str(), L"w");
#else
    f = _wfopen(path.c_str(), L"w");
#endif
    if (!f) return;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm);
    std::fprintf(f, "# %lux%lu@%luHz fpsCap=%d size=%d buf=%d\n", dm.dmPelsWidth, dm.dmPelsHeight, dm.dmDisplayFrequency,
                 app.cfg.fpsCap, app.cfg.sizePreset, app.bufW);
    std::fprintf(f, "t,mode,interval,pump,guard,render,present,zorder,tip,late,zact,taskbarTop,curX,curY,petY,msgs,fgOwn\n");
    for (const DiagRow& r : app.diag) {
        std::fprintf(f, "%.1f,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%d,%d,%d,%d,%d\n", r.t, r.mode, r.interval, r.pump,
                     r.guard, r.render, r.present, r.zorder, r.tip, r.late, r.zact, r.taskbarTop, r.curX, r.curY, r.petY, r.msgs, r.fgOwn);
    }
    std::fclose(f);
}

void setDiagMode(AppState& app, int mode) {
    app.diagMode = mode;
    app.renderer.diagThreads(mode == 2 ? 12 : 4, false);
    if (mode == 0) {
        if (!app.shell) app.shell = std::make_unique<shu::ShellWorker>(app.overlayHwnd, app.cfg.gameSilence);
    } else {
        app.shell.reset();
    }
}

LRESULT CALLBACK inputWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_app) return DefWindowProcW(hwnd, msg, wp, lp);
    auto& app = *g_app;

    // Recover tray icon immediately if Explorer restarts or finishes shell initialization after launch!
    if (app.wmTaskbarCreated != 0 && msg == app.wmTaskbarCreated) {
        app.trayRegistered = false;
        app.trayRetryStep = 0;
        if (app.shell) app.shell->takeTrayFailure(); // stale: it was about the previous Explorer
        ensureTrayIcon(app, std::chrono::steady_clock::now(), true);
        return 0;
    }

    switch (msg) {
        case WM_INPUT: {
            UINT size = 0;
            GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
            if (size > 0 && size <= 256) {
                uint8_t buf[256];
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, buf, &size, sizeof(RAWINPUTHEADER)) == size) {
                    const auto* raw = reinterpret_cast<const RAWINPUT*>(buf);
                    if (raw->header.dwType == RIM_TYPEMOUSE) {
                        USHORT f = raw->data.mouse.usButtonFlags;
                        if (f & RI_MOUSE_LEFT_BUTTON_DOWN)   { app.mouse.leftDown = true; app.mouse.leftClicked = true; }
                        if (f & RI_MOUSE_LEFT_BUTTON_UP)     { app.mouse.leftDown = false; }
                        if (f & RI_MOUSE_RIGHT_BUTTON_DOWN)  { app.mouse.rightClicked = true; }
                        if (f & RI_MOUSE_MIDDLE_BUTTON_DOWN) { app.mouse.middleClicked = true; }
                        if (f & RI_MOUSE_WHEEL) {
                            SHORT delta = static_cast<SHORT>(raw->data.mouse.usButtonData);
                            app.mouse.scrollDelta += static_cast<float>(delta) / 120.0f;
                        }
                    }
                }
            }
            return 0;
        }
        case WM_TRAYICON: {
            if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
                showTrayMenu(app);
            } else if (lp == WM_LBUTTONDBLCLK) {
                app.cfg.paused = !app.cfg.paused;
            }
            return 0;
        }
        case WM_COMMAND: {
            bool changed = false;
            if (LOWORD(wp) >= CMD_DIAG_0 && LOWORD(wp) < CMD_DIAG_0 + std::size(kDiagNames)) {
                setDiagMode(app, LOWORD(wp) - CMD_DIAG_0);
                return 0;
            }
            switch (LOWORD(wp)) {
                case CMD_SIZE_S: app.cfg.sizePreset = 0; changed = true; break;
                case CMD_SIZE_M: app.cfg.sizePreset = 1; changed = true; break;
                case CMD_SIZE_L: app.cfg.sizePreset = 2; changed = true; break;

                case CMD_TEXT_PCT_100: app.cfg.textOpacityPct = 100; changed = true; break;
                case CMD_TEXT_PCT_80:  app.cfg.textOpacityPct =  80; changed = true; break;
                case CMD_TEXT_PCT_60:  app.cfg.textOpacityPct =  60; changed = true; break;
                case CMD_TEXT_PCT_40:  app.cfg.textOpacityPct =  40; changed = true; break;
                case CMD_TEXT_PCT_25:  app.cfg.textOpacityPct =  25; changed = true; break;
                case CMD_TEXT_PCT_15:  app.cfg.textOpacityPct =  15; changed = true; break;

                case CMD_FPS_30:  app.cfg.fpsCap =  30; changed = true; break;
                case CMD_FPS_60:  app.cfg.fpsCap =  60; changed = true; break;
                case CMD_FPS_120: app.cfg.fpsCap = 120; changed = true; break;

                case CMD_SPEED_NORMAL: app.cfg.speedMode = 0; changed = true; break;
                case CMD_SPEED_TURBO:  app.cfg.speedMode = 1; changed = true; break;

                case CMD_STICKER:      app.cfg.stickerBorder = !app.cfg.stickerBorder; changed = true; break;
                case CMD_GAME_SILENCE:
                    app.cfg.gameSilence = !app.cfg.gameSilence;
                    if (app.shell) app.shell->setGameSilence(app.cfg.gameSilence);
                    changed = true;
                    break;
                case CMD_HIDE_CAPTURE:
                    app.cfg.hideInCapture = !app.cfg.hideInCapture;
                    applyCaptureAffinity(app);
                    changed = true;
                    break;

                case CMD_DEMO_HAPPY: app.controller.triggerDemo(shu::ClipId::HappyHop, 2.8f); break;
                case CMD_DEMO_LONG:  app.controller.triggerDemo(shu::ClipId::LongStretch, 3.0f); break;
                case CMD_DEMO_NOD:   app.controller.triggerDemo(shu::ClipId::Nod, 1.4f); break;
                case CMD_DEMO_SHOCK: app.controller.triggerDemo(shu::ClipId::Shock, 1.8f); break;
                case CMD_DEMO_ZOOM:  app.controller.triggerDemo(shu::ClipId::Run, 2.4f); break;
                case CMD_DEMO_SLEEP: app.controller.triggerDemo(shu::ClipId::Sleep, 4.0f); break;
                case CMD_PAUSE:      app.cfg.paused = !app.cfg.paused; break;
                case CMD_EXIT:       app.running = false; PostQuitMessage(0); break;
            }
            if (changed) saveConfig(app.cfg, app.configPath);
            return 0;
        }
        case WM_DESTROY:
            app.running = false;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK overlayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        ValidateRect(hwnd, nullptr);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

#ifndef SHUBEAN_DESKTOP_ONLY
int runPreviewSheet(const std::string& outPath) {
    constexpr int CELL = 280;
    constexpr int COLS = 4;
    constexpr int ROWS = 3;
    const int W = CELL * COLS;
    const int H = CELL * ROWS;

    std::vector<uint8_t> sheet(W * H * 4, 255);
    std::vector<uint8_t> tile(CELL * CELL * 4, 0);
    shu::ShuRenderer renderer;

    struct Shot {
        shu::ShuPose pose;
        float elevDeg;
        float scale;
    };

    auto makeTurn = [](float yawDeg, float elevDeg = 10.0f) {
        shu::ShuPose p = shu::ShuPose::rest();
        p.yaw = yawDeg * shu::DEG2RAD;
        return Shot{p, elevDeg, 1.04f};
    };

    Shot shots[12] = {
        makeTurn(  0.0f,  6.0f),
        makeTurn(-38.0f, 16.0f),
        makeTurn(-90.0f,  6.0f),
        makeTurn( 90.0f,  6.0f),

        makeTurn(138.0f, 22.0f),
        makeTurn(180.0f, 14.0f),
        makeTurn(  0.0f, 76.0f),
        makeTurn( 32.0f, 22.0f),

        {shu::clips::evalHappyHop(0.24f), 16.0f, 1.00f},
        {shu::clips::evalLongStretch(0.45f, 0.5f), 14.0f, 1.00f},
        {shu::clips::evalShock(0.25f, 0.2f), 16.0f, 1.00f},
        {shu::clips::evalSleep(0.6f), 20.0f, 1.00f},
    };
    shots[8].pose.yaw  = -38.0f * shu::DEG2RAD;
    shots[9].pose.yaw  = -28.0f * shu::DEG2RAD;
    shots[10].pose.yaw = -24.0f * shu::DEG2RAD;
    shots[11].pose.yaw = -34.0f * shu::DEG2RAD;

    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 12; ++i) {
        shu::RenderOpts ro;
        ro.width = CELL;
        ro.height = CELL;
        ro.scale = shots[i].scale;
        ro.cameraElevDeg = shots[i].elevDeg;
        ro.stickerBorder = true;
        ro.groundShadow = (shots[i].elevDeg < 60.0f);
        ro.enableFx = true;
        ro.bgClearOpaque = true;
        ro.bgColor = (i % 2 == 0) ? shu::Color3::fromHex(0xE8ECEF) : shu::Color3::fromHex(0xDFE5EA);

        renderer.render(shots[i].pose, ro, tile.data(), true);

        int col = i % COLS;
        int row = i / COLS;
        for (int y = 0; y < CELL; ++y) {
            const uint8_t* src = tile.data() + y * CELL * 4;
            uint8_t* dst = sheet.data() + ((row * CELL + y) * W + col * CELL) * 4;
            std::memcpy(dst, src, CELL * 4);
        }
    }
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    if (!shu::writePngRGBA(outPath, W, H, sheet.data())) {
        std::fprintf(stderr, "Failed to write PNG: %s\n", outPath.c_str());
        return 1;
    }
    std::printf("Wrote preview sheet (%dx%d, 12 tiles) to %s in %.1f ms (%.2f ms/tile at %dx%d)\n",
                W, H, outPath.c_str(), ms, ms / 12.0, CELL, CELL);
    return 0;
}

int runBenchmark() {
    auto benchSize = [](int S) {
        std::vector<uint8_t> buf(S * S * 4, 0);
        shu::ShuRenderer renderer;
        shu::RenderOpts ro;
        ro.width = S;
        ro.height = S;
        ro.scale = 1.0f;
        ro.cameraElevDeg = 20.0f;
        ro.stickerBorder = true;
        ro.groundShadow = true;
        ro.enableFx = true;

        for (int i = 0; i < 6; ++i) {
            shu::ShuPose p = shu::clips::evalWalk(i * 0.05f, 0.7f);
            p.yaw = i * 0.4f;
            renderer.render(p, ro, buf.data(), false);
        }

        constexpr int N = 120;
        double sumMs = 0.0, worstMs = 0.0;
        for (int i = 0; i < N; ++i) {
            float t = i * (1.0f / 60.0f);
            shu::ShuPose p = (i < 40) ? shu::clips::evalWalk(t, 0.8f)
                           : (i < 80) ? shu::clips::evalHappyHop(t)
                                      : shu::clips::evalLongStretch((i - 80) / 40.0f, t);
            p.yaw = (i * 3.0f) * shu::DEG2RAD;
            auto a = std::chrono::steady_clock::now();
            renderer.render(p, ro, buf.data(), false);
            auto b = std::chrono::steady_clock::now();
            double dt = std::chrono::duration<double, std::milli>(b - a).count();
            sumMs += dt;
            if (dt > worstMs) worstMs = dt;
        }
        PROCESS_MEMORY_COUNTERS pmc{};
        double ramMb = 0.0;
        if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
            ramMb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        }
        std::printf("Benchmark (%dx%d, %d frames): avg=%.2f ms/frame (%.1f FPS max), worst=%.2f ms, WorkingSet=%.2f MB, VRAM=0 MiB\n",
                    S, S, N, sumMs / N, 1000.0 / (sumMs / N), worstMs, ramMb);
    };

    benchSize(204);
    benchSize(306); // 150% DPI real-world test!
    return 0;
}
#endif

} // namespace

int main(int argc, char** argv) {
#ifndef SHUBEAN_DESKTOP_ONLY
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--preview-sheet") == 0 && i + 1 < argc) {
            return runPreviewSheet(argv[i + 1]);
        }
        if (std::strcmp(argv[i], "--benchmark") == 0) {
            return runBenchmark();
        }
    }
#else
    (void)argc;
    (void)argv;
#endif

    // Request 1 ms Windows timer granularity (eliminates 15.6ms Sleep() frame-pacing stutter!)
    timeBeginPeriod(1);

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Local\\ShuBeanCursor_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) CloseHandle(hMutex);
        timeEndPeriod(1);
        return 0;
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    AppState app;
    g_app = &app;
    app.configPath = getExeConfigPath();
    loadConfig(app.cfg, app.configPath);

    app.wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wcIn{};
    wcIn.cbSize = sizeof(wcIn);
    wcIn.lpfnWndProc = inputWndProc;
    wcIn.hInstance = hInst;
    wcIn.lpszClassName = L"ShuBeanInputClass";
    RegisterClassExW(&wcIn);
    // Use a hidden top-level tool window (NOT HWND_MESSAGE!) so broadcast WM_TASKBARCREATED
    // and SetForegroundWindow for tray popup menus work reliably across all Win10/11 shells!
    app.inputHwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wcIn.lpszClassName, L"ShuBeanInput",
                                    WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);

    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01;
    rid.usUsage     = 0x02;
    rid.dwFlags     = RIDEV_INPUTSINK;
    rid.hwndTarget  = app.inputHwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));

    WNDCLASSEXW wcOv{};
    wcOv.cbSize = sizeof(wcOv);
    wcOv.lpfnWndProc = overlayWndProc;
    wcOv.hInstance = hInst;
    wcOv.lpszClassName = L"ShuBeanOverlayClass";
    RegisterClassExW(&wcOv);

    DWORD exStyle = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    app.overlayHwnd = CreateWindowExW(exStyle, wcOv.lpszClassName, L"ShuBeanOverlay", WS_POPUP,
                                      0, 0, 204, 204, nullptr, nullptr, hInst, nullptr);
    configureOverlayDwm(app.overlayHwnd);
    applyCaptureAffinity(app);

    app.trayIcon = createShuTrayIcon(app.renderer);
    app.nid.cbSize = sizeof(app.nid);
    app.nid.hWnd = app.inputHwnd;
    app.nid.uID = TRAY_ID;
    app.nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    app.nid.uCallbackMessage = WM_TRAYICON;
    app.nid.hIcon = app.trayIcon;
    std::swprintf(app.nid.szTip, std::size(app.nid.szTip), L"%ls", L"龙泡泡桌面指针 (黍泡泡 · 双击暂停 / 右键菜单)");
    ensureTrayIcon(app, std::chrono::steady_clock::now(), true);

    POINT initPt{};
    GetCursorPos(&initPt);
    app.controller.reset(static_cast<float>(initPt.x), static_cast<float>(initPt.y));

    auto lastTime = std::chrono::steady_clock::now();
    auto lastTopmostCheck = lastTime;
    auto lastFpsReport = lastTime;
    int  fpsFrames = 0;
    double renderMsSum = 0.0;
    app.shell = std::make_unique<shu::ShellWorker>(app.overlayHwnd, app.cfg.gameSilence);
    shu::SceneState scene{};
    shu::GameGuard legacyGuard;
    auto lastGuardCheck = lastTime;

    // High-resolution waitable timer (Win10 1803+): replaces the ~2 ms busy-wait at the end of each frame
    HANDLE frameTimer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /*CREATE_WAITABLE_TIMER_HIGH_RESOLUTION*/,
                                               TIMER_ALL_ACCESS);

    using DiagClock = std::chrono::steady_clock;
    auto msSince = [](DiagClock::time_point a, DiagClock::time_point b) { return std::chrono::duration<float, std::milli>(b - a).count(); };
    const auto diagStart = DiagClock::now();
    app.diag.reserve(1 << 18);
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    float lateMs = 0.0f;

    MSG msg{};
    while (app.running) {
        const auto pump0 = DiagClock::now();
        int msgs = 0;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            ++msgs;
            if (msg.message == WM_QUIT) {
                app.running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!app.running) break;

        auto frameStart = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(frameStart - lastTime).count();
        lastTime = frameStart;

        // Retry tray registration even while paused or game-silenced!
        ensureTrayIcon(app, frameStart, false);

        if (!app.shell && std::chrono::duration<double, std::milli>(frameStart - lastGuardCheck).count() >= 100.0) {
            scene = legacyGuard.probe(app.overlayHwnd, app.cfg.gameSilence); // DIAG: behaviour before the fix
            lastGuardCheck = frameStart;
        }

        const auto dGuard = DiagClock::now();
        const bool silence = app.shell ? app.shell->shouldSilence() : scene.shouldSilence;
        const bool textCursor = app.shell ? app.shell->isTextCursor() : scene.isTextCursor;
        bool hideNow = app.cfg.paused || silence;
        if (hideNow) {
            if (app.overlayShown) {
                ShowWindow(app.overlayHwnd, SW_HIDE);
                app.overlayShown = false;
            }
            app.mouse.leftClicked = app.mouse.rightClicked = app.mouse.middleClicked = false;
            app.mouse.scrollDelta = 0.0f;
            Sleep(50);
            continue;
        }

        POINT cur{};
        GetCursorPos(&cur);
        float dpi = getDpiForPoint(cur.x, cur.y);

        shu::InputState in;
        in.cursorX = static_cast<float>(cur.x);
        in.cursorY = static_cast<float>(cur.y);
        in.leftDown = app.mouse.leftDown;
        in.leftClicked = app.mouse.leftClicked;
        in.rightClicked = app.mouse.rightClicked;
        in.middleClicked = app.mouse.middleClicked;
        in.scrollDelta = app.mouse.scrollDelta;
        app.mouse.leftClicked = app.mouse.rightClicked = app.mouse.middleClicked = false;
        app.mouse.scrollDelta = 0.0f;

        app.controller.update(dt, in, dpi, app.cfg.speedMode == 1 ? shu::SpeedMode::Turbo : shu::SpeedMode::Normal);

        // Adjustable percentage translucency when hovering text input (IDC_IBEAM)
        float targetAlpha = 1.0f;
        if (app.cfg.textOpacityPct < 100 && textCursor) {
            float pct = static_cast<float>(app.cfg.textOpacityPct) / 100.0f;
            targetAlpha = in.leftDown ? std::max(0.12f, pct * 0.65f) : pct;
        }
        app.curAlpha = shu::lerpf(app.curAlpha, targetAlpha, 1.0f - std::exp(-dt * 12.0f));

        int pixSize = static_cast<int>(std::lround(presetLogicalSize(app.cfg.sizePreset) * dpi));
        pixSize = std::clamp(pixSize, 96, 360);
        ensureSurface(app, pixSize, pixSize);

        // Subpixel-exact window placement: integer window coords + fractional [-0.5, +0.5] SDF offset
        // completely eliminates 1px integer snapping judder during slow mouse following!
        float exactX = app.controller.posX - pixSize * 0.50f;
        float exactY = app.controller.posY - pixSize * 0.69f;
        int wx = static_cast<int>(std::floor(exactX + 0.5f));
        int wy = static_cast<int>(std::floor(exactY + 0.5f));

        shu::RenderOpts ro;
        ro.width = pixSize;
        ro.height = pixSize;
        ro.scale = 1.0f;
        ro.cameraElevDeg = 20.0f;
        ro.masterAlpha = app.curAlpha;
        ro.subpixelX = exactX - static_cast<float>(wx);
        ro.subpixelY = exactY - static_cast<float>(wy);
        ro.stickerBorder = app.cfg.stickerBorder;
        ro.groundShadow = true;
        ro.enableFx = true;
        ro.bgClearOpaque = false;
        // Asleep, breathing moves well under a pixel per frame: re-raymarch only once it adds up to 0.25 px.
        // Compositing, Zzz and window presentation still run at the full frame rate.
        ro.bodyReuseTolPx = app.controller.activeClip == shu::ClipId::Sleep ? 0.25f : 0.0f;

        auto r0 = std::chrono::steady_clock::now();
        app.renderer.render(app.controller.currentPose, ro, app.dibBits, false);
        if (app.diagMode == 2) app.renderer.diagBurn(12, 4.5);
        auto r1 = std::chrono::steady_clock::now();
        renderMsSum += std::chrono::duration<double, std::milli>(r1 - r0).count();
        ++fpsFrames;

        POINT ptDst{wx, wy};
        POINT ptSrc{0, 0};
        SIZE  szWnd{pixSize, pixSize};
        BLENDFUNCTION bf{};
        bf.BlendOp = AC_SRC_OVER;
        bf.SourceConstantAlpha = 255;
        bf.AlphaFormat = AC_SRC_ALPHA;

        GdiFlush();
        if (!UpdateLayeredWindow(app.overlayHwnd, nullptr, &ptDst, &szWnd, app.memDC, &ptSrc, 0, &bf, ULW_ALPHA)) {
            // Self-heal layered DIB surface if DWM/GDI invalidated it
            app.bufW = app.bufH = 0;
            ensureSurface(app, pixSize, pixSize);
            app.renderer.render(app.controller.currentPose, ro, app.dibBits, false);
            GdiFlush();
            UpdateLayeredWindow(app.overlayHwnd, nullptr, &ptDst, &szWnd, app.memDC, &ptSrc, 0, &bf, ULW_ALPHA);
        }

        const auto dPresent = DiagClock::now();
        int zact = 0;
        bool justShown = false;
        if (!app.overlayShown) {
            // Submit first per-pixel alpha frame BEFORE ShowWindow so DWM never flashes an opaque black surface!
            ShowWindow(app.overlayHwnd, SW_SHOWNOACTIVATE);
            app.overlayShown = true;
            justShown = true;
        }

        // Smart Z-order sync (~30 Hz or immediately on show):
        // yields strictly BELOW tray overflow popups, tooltips, context menus & IME bars!
        if (justShown || std::chrono::duration<double, std::milli>(frameStart - lastTopmostCheck).count() >= 33.0) {
            zact = shu::GameGuard::syncOverlayZOrder(app.overlayHwnd, justShown);
            lastTopmostCheck = frameStart;
        }

        const auto dZ = DiagClock::now();
        // Update tray tooltip live FPS every 1.5s
        double elapsedFpsMs = std::chrono::duration<double, std::milli>(frameStart - lastFpsReport).count();
        if (elapsedFpsMs >= 1500.0 && fpsFrames > 0) {
            double realFps = fpsFrames * 1000.0 / elapsedFpsMs;
            double avgRender = renderMsSum / fpsFrames;
            std::swprintf(app.nid.szTip, std::size(app.nid.szTip), L"龙泡泡 (黍泡泡) · %.0f FPS · %.1fms", realFps, avgRender);
            bool trayFailed = false;
            if (app.shell) {
                if (app.trayRegistered) app.shell->updateTray(app.nid);
                trayFailed = app.shell->takeTrayFailure();
            } else {
                trayFailed = app.trayRegistered && !Shell_NotifyIconW(NIM_MODIFY, &app.nid);
            }
            if (trayFailed) {
                app.trayRegistered = false;
                app.trayRetryStep = 0;
            }
            fpsFrames = 0;
            renderMsSum = 0.0;
            lastFpsReport = frameStart;
        }

        {
            RECT tr{};
            if (taskbar) GetWindowRect(taskbar, &tr);
            const auto dTip = DiagClock::now();
            if (app.diag.size() < app.diag.capacity()) {
                app.diag.push_back({msSince(diagStart, frameStart), dt * 1000.0f, msSince(pump0, frameStart), msSince(frameStart, dGuard),
                                    msSince(r0, r1), msSince(r1, dPresent), msSince(dPresent, dZ), msSince(dZ, dTip), lateMs,
                                    app.diagMode, zact, static_cast<int>(tr.top), static_cast<int>(cur.x), static_cast<int>(cur.y),
                                    static_cast<int>(app.controller.posY), msgs, GetForegroundWindow() == app.inputHwnd ? 1 : 0});
            }
        }

        // Precision frame pacing (1ms Sleep for bulk wait + tight yield for final ~1.2ms)
        int targetFps = app.controller.recommendedFps(app.cfg.fpsCap);
        auto targetEnd = frameStart + std::chrono::microseconds(static_cast<int64_t>(1000000.0 / targetFps));
        for (;;) {
            auto curT = std::chrono::steady_clock::now();
            if (curT >= targetEnd) { lateMs = msSince(targetEnd, curT); break; }
            auto remUs = std::chrono::duration_cast<std::chrono::microseconds>(targetEnd - curT).count();
            if (frameTimer && remUs > 700 && app.diagMode != 2) {
                LARGE_INTEGER due{};
                due.QuadPart = -static_cast<LONGLONG>(remUs - 400) * 10; // relative, 100 ns units
                if (SetWaitableTimer(frameTimer, &due, 0, nullptr, nullptr, FALSE)) {
                    WaitForSingleObject(frameTimer, 50);
                } else {
                    CloseHandle(frameTimer);
                    frameTimer = nullptr; // fall back to Sleep() pacing
                }
            } else if (remUs > 2200) {
                Sleep(static_cast<DWORD>((remUs - 1500) / 1000));
            } else {
                SwitchToThread();
            }
        }
    }

    app.shell.reset();
    Shell_NotifyIconW(NIM_DELETE, &app.nid);
    writeDiag(app);
    if (app.trayIcon) DestroyIcon(app.trayIcon);
    if (app.overlayHwnd) DestroyWindow(app.overlayHwnd);
    if (app.inputHwnd) DestroyWindow(app.inputHwnd);
    if (app.memDC) {
        if (app.oldBmp) SelectObject(app.memDC, app.oldBmp);
        if (app.dibBmp) DeleteObject(app.dibBmp);
        DeleteDC(app.memDC);
    }
    if (frameTimer) CloseHandle(frameTimer);
    if (hMutex) CloseHandle(hMutex);
    timeEndPeriod(1);
    return 0;
}
