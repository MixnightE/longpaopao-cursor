#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <cmath>
#include <cstring>

namespace shu {

struct SceneState {
    bool shouldSilence  = false;  // True ONLY in fullscreen games or genuine FPS cursor lock
    bool isTextCursor   = false;  // True when hovering text input / I-beam
    bool isHiddenCursor = false;
    bool isLockedCursor = false;
    bool isFullscreen   = false;
};

class GameGuard {
public:
    GameGuard() {
        hIBeam_ = LoadCursorW(nullptr, IDC_IBEAM);
    }

    SceneState probe(HWND ownHwnd, bool enableGameSilence) {
        SceneState st;

        // 1. Inspect cursor visibility & type
        CURSORINFO ci{};
        ci.cbSize = sizeof(ci);
        if (GetCursorInfo(&ci)) {
            if ((ci.flags & CURSOR_SHOWING) == 0) {
                st.isHiddenCursor = true;
            }
            if (ci.hCursor != nullptr && ci.hCursor == hIBeam_) {
                st.isTextCursor = true;
            }
        }

        // 2. Check genuine FPS mouse-lock via GetClipCursor:
        //    - Locked to a tiny center box (<= 32x32), OR
        //    - Cursor is BOTH hidden AND clipped strictly inside a single foreground window
        //      (NOTE: Windows "Hide pointer while typing" on Backspace/numpad does NOT clip cursor,
        //       so normal typing NEVER triggers silence!)
        RECT clipRc{};
        bool clippedTight = false;
        if (GetClipCursor(&clipRc)) {
            int cw = clipRc.right - clipRc.left;
            int ch = clipRc.bottom - clipRc.top;
            int vScreenW = GetSystemMetrics(SM_CXVIRTUALSCREEN);
            int vScreenH = GetSystemMetrics(SM_CYVIRTUALSCREEN);
            if (cw > 0 && ch > 0 && cw <= 32 && ch <= 32) {
                st.isLockedCursor = true;
            } else if (cw > 0 && ch > 0 && (cw < vScreenW - 8 || ch < vScreenH - 8)) {
                clippedTight = true;
            }
        }

        // 3. Check exclusive D3D fullscreen & borderless fullscreen windows
        if (enableGameSilence) {
            QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
            if (SUCCEEDED(SHQueryUserNotificationState(&quns))) {
                if (quns == QUNS_RUNNING_D3D_FULL_SCREEN || quns == QUNS_BUSY) {
                    st.isFullscreen = true;
                }
            }
            if (!st.isFullscreen) {
                st.isFullscreen = detectBorderlessFullscreen(ownHwnd);
            }

            // ONLY silence on actual fullscreen games, tiny FPS cursor lock, or hidden+clipped game cursor!
            // Normal desktop typing (Backspace, numpad, IME) hiding the pointer will NEVER hide Shu Bean!
            st.shouldSilence = st.isFullscreen || st.isLockedCursor || (st.isHiddenCursor && clippedTight);
        }

        return st;
    }

private:
    HCURSOR hIBeam_ = nullptr;

    static bool isDesktopOrShellClass(const wchar_t* cls) {
        return wcscmp(cls, L"Progman") == 0 ||
               wcscmp(cls, L"WorkerW") == 0 ||
               wcscmp(cls, L"Shell_TrayWnd") == 0 ||
               wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
               wcscmp(cls, L"NotifyIconOverflowWindow") == 0 ||
               wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0;
    }

    static bool detectBorderlessFullscreen(HWND ownHwnd) {
        HWND fg = GetForegroundWindow();
        if (!fg || fg == ownHwnd || fg == GetDesktopWindow() || fg == GetShellWindow()) {
            return false;
        }
        if (!IsWindowVisible(fg) || IsIconic(fg)) {
            return false;
        }
        wchar_t cls[128]{};
        if (GetClassNameW(fg, cls, 128) > 0 && isDesktopOrShellClass(cls)) {
            return false;
        }

        LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
        bool hasCaption = (style & WS_CAPTION) == WS_CAPTION;
        bool hasThickFrame = (style & WS_THICKFRAME) != 0;

        RECT wr{};
        if (!GetWindowRect(fg, &wr)) return false;
        HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(mon, &mi)) return false;

        int mw = mi.rcMonitor.right - mi.rcMonitor.left;
        int mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
        bool coversMonitor = (wr.left <= mi.rcMonitor.left + 2) &&
                             (wr.top <= mi.rcMonitor.top + 2) &&
                             (wr.right >= mi.rcMonitor.right - 2) &&
                             (wr.bottom >= mi.rcMonitor.bottom - 2) &&
                             (wr.right - wr.left >= mw - 4) &&
                             (wr.bottom - wr.top >= mh - 4);

        return coversMonitor && (!hasCaption || !hasThickFrame);
    }
};

} // namespace shu
