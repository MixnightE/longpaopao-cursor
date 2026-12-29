#pragma once

#include "game_guard.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace shu {

// SHQueryUserNotificationState and Shell_NotifyIcon wait for Explorer, which can take 100-200 ms while an
// auto-hide taskbar slides in. They run on this thread so that the render loop never has to wait for them.
class ShellWorker {
public:
    ShellWorker(HWND overlayHwnd, bool gameSilence)
        : overlayHwnd_(overlayHwnd), gameSilence_(gameSilence), thread_([this]() { loop(); }) {}

    ~ShellWorker() {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            stop_ = true;
        }
        cv_.notify_all();
        thread_.join();
    }

    ShellWorker(const ShellWorker&) = delete;
    ShellWorker& operator=(const ShellWorker&) = delete;

    void setGameSilence(bool on) { gameSilence_.store(on); }

    // Latest probe results (refreshed every ~100 ms)
    bool shouldSilence() const { return shouldSilence_.load(); }
    bool isTextCursor() const { return isTextCursor_.load(); }

    // Queues NIM_MODIFY; only the newest pending update is sent
    void updateTray(const NOTIFYICONDATAW& nid) {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            nid_ = nid;
            trayPending_ = true;
        }
        cv_.notify_all();
    }

    // True once after a tray update failed (the icon has to be registered again)
    bool takeTrayFailure() { return trayFailed_.exchange(false); }

private:
    HWND overlayHwnd_;
    std::atomic<bool> gameSilence_;
    std::atomic<bool> shouldSilence_{false};
    std::atomic<bool> isTextCursor_{false};
    std::atomic<bool> trayFailed_{false};

    std::mutex mtx_;
    std::condition_variable cv_;
    NOTIFYICONDATAW nid_{};
    bool trayPending_ = false;
    bool stop_ = false;
    std::thread thread_;  // last member: starts once everything above is initialized

    void loop() {
        using Clock = std::chrono::steady_clock;
        GameGuard guard;
        auto nextProbe = Clock::now();
        std::unique_lock<std::mutex> lk(mtx_);
        for (;;) {
            cv_.wait_until(lk, nextProbe, [this]() { return stop_ || trayPending_; });
            if (stop_) return;
            const bool sendTray = trayPending_;
            trayPending_ = false;
            NOTIFYICONDATAW nid = nid_;
            lk.unlock();

            if (Clock::now() >= nextProbe) {
                SceneState s = guard.probe(overlayHwnd_, gameSilence_.load());
                shouldSilence_.store(s.shouldSilence);
                isTextCursor_.store(s.isTextCursor);
                nextProbe = Clock::now() + std::chrono::milliseconds(100);
            }
            if (sendTray && !Shell_NotifyIconW(NIM_MODIFY, &nid)) trayFailed_.store(true);

            lk.lock();
        }
    }
};

} // namespace shu
