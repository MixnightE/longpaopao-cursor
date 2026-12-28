#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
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

    // Smart Z-order management: keeps overlay above normal windows & taskbar,
    // while ALWAYS yielding strictly BELOW visible Windows tray overflow popups,
    // tooltips, context menus, XAML flyouts, and IME candidate bars!
    static void syncOverlayZOrder(HWND overlayHwnd, bool forceTopIfClear) {
        if (!overlayHwnd) return;

        HWND lowestPopup = nullptr;
        bool overlaySeenBeforePopup = false;
        bool overlaySeen = false;
        bool taskbarAboveOverlay = false;

        // Walk ONLY the TOPMOST Z-band from very top downward (typically ~5-15 windows, < 0.02 ms!)
        for (HWND h = GetTopWindow(nullptr); h != nullptr; h = GetWindow(h, GW_HWNDNEXT)) {
            LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
            if ((ex & WS_EX_TOPMOST) == 0) {
                break; // Left TOPMOST band
            }
            if (h == overlayHwnd) {
                overlaySeen = true;
                continue;
            }
            if (!IsWindowVisible(h) || isDwmCloaked(h)) continue;

            RECT rc{};
            if (!GetWindowRect(h, &rc) || (rc.right - rc.left) <= 1 || (rc.bottom - rc.top) <= 1) {
                continue;
            }

            wchar_t cls[128]{};
            if (GetClassNameW(h, cls, 128) <= 0) continue;

            if (isSystemPopupOrMenuClass(cls)) {
                lowestPopup = h;
                if (overlaySeen) {
                    overlaySeenBeforePopup = true;
                }
            } else if (!overlaySeen && (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0)) {
                taskbarAboveOverlay = true;
            }
        }

        constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        if (lowestPopup != nullptr) {
            // If overlay is above ANY visible tray overflow / tooltip / menu / IME, drop it strictly behind lowestPopup!
            if (overlaySeenBeforePopup || !overlaySeen) {
                SetWindowPos(overlayHwnd, lowestPopup, 0, 0, 0, 0, flags);
            }
        } else if (forceTopIfClear || !overlaySeen || taskbarAboveOverlay) {
            // No system popup open: keep overlay cleanly above normal apps & taskbar
            SetWindowPos(overlayHwnd, HWND_TOPMOST, 0, 0, 0, 0, flags);
        }
    }

private:
    HCURSOR hIBeam_ = nullptr;

    static bool isDwmCloaked(HWND h) {
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
            return cloaked != 0;
        }
        return false;
    }

    static bool isSystemPopupOrMenuClass(const wchar_t* cls) {
        return wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 || // Win11 System Tray Overflow popup
               wcscmp(cls, L"NotifyIconOverflowWindow") == 0 ||            // Win10 System Tray Overflow popup
               wcscmp(cls, L"tooltips_class32") == 0 ||                    // System & tray hover tooltips
               wcscmp(cls, L"#32768") == 0 ||                              // Win32 context / popup menus
               wcscmp(cls, L"Xaml_WindowedPopupClass") == 0 ||             // Win11 modern XAML menus & popups
               wcscmp(cls, L"PopupHost") == 0 ||                           // Modern flyout popups
               wcscmp(cls, L"ControlCenterWindow") == 0 ||                 // Win11 Quick Settings / Notification flyout
               wcscmp(cls, L"SoPY_Comp") == 0 ||                           // Sogou Pinyin IME candidate popup
               wcscmp(cls, L"MSCTFIME UI") == 0 ||                         // Windows IME candidate UI
               wcscmp(cls, L"Microsoft.IME.UIManager.CandidateWindow.Host") == 0 || // Win10/11 MS Pinyin candidates
               wcsstr(cls, L"Popup") != nullptr ||
               wcsstr(cls, L"Tooltip") != nullptr;
    }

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
