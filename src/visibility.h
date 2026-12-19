#pragma once
#include <windows.h>

namespace statbar {
constexpr UINT VisibilityChanged = WM_APP + 15;
constexpr UINT TaskbarOrderChanged = WM_APP + 16;
enum class View { Visible, FloatOverFullscreen, Covered, Fullscreen, TaskbarHidden, ScreenOff };

// Foreground, hit testing and the compositor can switch back from Start at
// different times. Keep the taskbar copy until the primary is stable.
class MenuClose {
public:
    struct Step {
        bool show = false;
        UINT retryMs = 0;
        bool present = false;
        bool raise = false;
    };
    void begin(ULONGLONG now) { *this={}; closed=now; }
    bool retain(ULONGLONG now) const { return closed && (!release || now<release); }
    Step check(ULONGLONG now,bool primary,bool through);
private:
    ULONGLONG closed=0, stable=0, nextRaise=0, release=0;
};

// Owned by the UI thread. WinEvent callbacks schedule work on the bar window.
class Visibility {
public:
    void attach(HWND window);
    void detach();
    void session(WPARAM event);
    bool power(WPARAM event, LPARAM data);
    View check(bool dock, bool hideFullscreen, bool interacting);
    void watchAnimation(bool enable);
    bool takeTransition();
    bool keepMenuWindow() const;
    bool takeLayout() { bool value=layoutPending; layoutPending=false; return value; }
    void positionChanged(const WINDOWPOS& pos);
    // Returns the taskbar when Start requires a display within its layer.
    HWND restoreDockOrder(bool hasMirror,bool& present);
    bool desktopOff() const {return screenOff || locked || disconnected || sleeping;}
    static constexpr UINT_PTR NotifyTimer = 52;
    static constexpr UINT_PTR Watchdog = 53;
    static constexpr UINT_PTR DockSettleTimer = 54;
    static constexpr UINT_PTR MenuExitTimer = 55;
private:
    HWND bar{}, tracked{}, checkedFront{}, shell{};
    bool menuOpen=false, orderPending=false, transitionPending=false;
    MenuClose closing;
    HWINEVENTHOOK foreground{}, minimize{}, moved{}, closed{}, reorder{}, cloak{}, desktop{};
    HWINEVENTHOOK shellOrder{}, shellMove{};
    HPOWERNOTIFY display{};
    bool locked=false, disconnected=false, screenOff=false, sleeping=false, registered=false;
    bool pending=false, layoutPending=false;
    static thread_local Visibility* owner;
    static void CALLBACK event(HWINEVENTHOOK,DWORD,HWND,LONG,LONG,DWORD,DWORD);
    void watch(HWND target, bool cover);
    void watchTaskbar(HWND taskbar);
    void queueOrder(bool transition);
    bool shellMenu(HWND front);
    HWND coveringWindow(HWND taskbar) const;
};
} // namespace statbar
