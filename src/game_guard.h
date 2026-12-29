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

        // 2. Check genuine FPS mouse-lock via GetClipCursor & foreground-first fullscreen detection:
        //    - Locked to a tiny center box (<= 32x32), OR
        //    - Real non-desktop, non-wallpaper foreground application is fullscreen / hidden+clipped!
        if (enableGameSilence) {
            HWND fg = GetForegroundWindow();
            bool eligibleFg = isEligibleGameForeground(fg, ownHwnd);

            RECT clipRc{};
            bool clippedTight = false;
            if (GetClipCursor(&clipRc)) {
                int cw = clipRc.right - clipRc.left;
                int ch = clipRc.bottom - clipRc.top;
                if (cw > 0 && ch > 0 && cw <= 32 && ch <= 32) {
                    st.isLockedCursor = true;
                } else if (cw > 0 && ch > 0 && eligibleFg) {
                    // Compare against the foreground window's monitor (NOT whole virtual desktop!)
                    // so multi-monitor single-screen clipping never falsely triggers silence.
                    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{};
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(mon, &mi)) {
                        int mw = mi.rcMonitor.right - mi.rcMonitor.left;
                        int mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
                        if (cw < mw - 8 || ch < mh - 8) {
                            clippedTight = true;
                        }
                    }
                }
            }

            // Foreground-first classification: NEVER let global QUNS_BUSY or Wallpaper Engine
            // bypass desktop/wallpaper exclusions!
            if (eligibleFg) {
                st.isFullscreen = detectBorderlessFullscreen(fg);
                if (!st.isFullscreen) {
                    QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
                    if (SUCCEEDED(SHQueryUserNotificationState(&quns)) &&
                        quns == QUNS_RUNNING_D3D_FULL_SCREEN) {
                        st.isFullscreen = true;
                    }
                }
            }

            // ONLY silence on actual fullscreen games, tiny FPS cursor lock, or hidden+clipped game cursor!
            // Normal desktop typing (Backspace, numpad, IME) and wallpaper hosts will NEVER hide Shu Bean!
            st.shouldSilence = st.isFullscreen || st.isLockedCursor || (eligibleFg && st.isHiddenCursor && clippedTight);
        }

        return st;
    }

    // Smart Z-order management: keeps overlay above normal windows & taskbar,
    // while ALWAYS yielding strictly BELOW visible Windows tray overflow popups,
    // tooltips, context menus, XAML flyouts, and IME candidate bars!
    static int syncOverlayZOrder(HWND overlayHwnd, bool forceTopIfClear) { // DIAG: returns the action taken
        if (!overlayHwnd) return 0;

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
                return 1;
            }
        } else if (forceTopIfClear || !overlaySeen || taskbarAboveOverlay) {
            // No system popup open: keep overlay cleanly above normal apps & taskbar
            SetWindowPos(overlayHwnd, HWND_TOPMOST, 0, 0, 0, 0, flags);
            return 2;
        }
        return 0;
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

    static bool isWallpaperHost(HWND h) {
        if (!h) return false;

        // 1. Check parent/owner hierarchy for WorkerW / Progman wallpaper hosting
        HWND parent = GetParent(h);
        if (!parent) parent = GetAncestor(h, GA_PARENT);
        if (parent && parent != GetDesktopWindow()) {
            wchar_t pcls[128]{};
            if (GetClassNameW(parent, pcls, 128) > 0 &&
                (wcscmp(pcls, L"WorkerW") == 0 || wcscmp(pcls, L"Progman") == 0)) {
                return true;
            }
        }

        // 2. Check owning process executable basename (Wallpaper Engine, Lively, Rainmeter, etc.)
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == 0) return false;

        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!hProc) return false;

        wchar_t path[MAX_PATH * 2]{};
        DWORD len = static_cast<DWORD>(sizeof(path) / sizeof(path[0]));
        bool matched = false;
        if (QueryFullProcessImageNameW(hProc, 0, path, &len) && len > 0) {
            const wchar_t* base = path;
            for (const wchar_t* p = path; *p; ++p) {
                if (*p == L'\\' || *p == L'/') base = p + 1;
            }
            static constexpr const wchar_t* kWallpaperExes[] = {
                L"wallpaper32.exe",
                L"wallpaper64.exe",
                L"webwallpaper32.exe",
                L"ui32.exe",
                L"lively.exe",
                L"lively.playercefsharp.exe",
                L"lively.playerwebview2.exe",
                L"lively.playermpv.exe",
                L"deskscapes.exe",
                L"rainmeter.exe",
                L"translucenttb.exe",
                L"explorer.exe",
            };
            for (const wchar_t* exe : kWallpaperExes) {
                if (_wcsicmp(base, exe) == 0) {
                    matched = true;
                    break;
                }
            }
        }
        CloseHandle(hProc);
        return matched;
    }

    static bool isEligibleGameForeground(HWND fg, HWND ownHwnd) {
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
        if (isWallpaperHost(fg)) {
            return false;
        }
        return true;
    }

    static bool detectBorderlessFullscreen(HWND fg) {
        if (!fg) return false;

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
