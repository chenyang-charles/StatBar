#pragma once
#include <windows.h>

namespace statbar {
constexpr UINT VisibilityChanged = WM_APP + 15;
constexpr UINT TaskbarOrderChanged = WM_APP + 16;
enum class View { Visible, Covered, Fullscreen, TaskbarHidden, ScreenOff };

// Owned by the UI thread. WinEvent callbacks schedule work on the bar window.
class Visibility {
public:
    void attach(HWND window);
    void detach();
    void session(WPARAM event);
    bool power(WPARAM event, LPARAM data);
    View check(bool dock, bool hideFullscreen, bool interacting);
    void watchAnimation(bool enable);
    // Returns the taskbar when Start requires a display within its layer.
    HWND restoreDockOrder();
    bool desktopOff() const {return screenOff || locked || disconnected || sleeping;}
    static constexpr UINT_PTR NotifyTimer = 52;
    static constexpr UINT_PTR Watchdog = 53;
    static constexpr UINT_PTR DockSettleTimer = 54;
private:
    HWND bar{}, tracked{}, checkedFront{};
    bool startOpen=false;
    HWINEVENTHOOK foreground{}, minimize{}, moved{}, closed{}, reorder{};
    HPOWERNOTIFY display{};
    bool locked=false, disconnected=false, screenOff=false, sleeping=false, registered=false;
    bool pending=false;
    static thread_local Visibility* owner;
    static void CALLBACK event(HWINEVENTHOOK,DWORD,HWND,LONG,LONG,DWORD,DWORD);
    void watch(HWND target, bool cover);
    HWND coveringWindow(HWND taskbar) const;
};
} // namespace statbar
