#include "visibility.h"
#include "placement.h"
#include <wtsapi32.h>
#include <dwmapi.h>
#include <cstring>

#pragma comment(lib,"Wtsapi32.lib")
#pragma comment(lib,"Dwmapi.lib")
#pragma comment(lib,"Uuid.lib")

namespace statbar {
namespace {
constexpr DWORD Flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
bool contains(const RECT& a,const RECT& b) {
    return a.left<=b.left && a.top<=b.top && a.right>=b.right && a.bottom>=b.bottom;
}
HWND rootAt(LONG x,LONG y) {
    return GetAncestor(WindowFromPoint({x,y}),GA_ROOT);
}
bool above(HWND window,HWND bar) {
    HWND prev=GetWindow(bar,GW_HWNDPREV);
    for (int i=0;prev && prev!=window && i<64;++i) prev=GetWindow(prev,GW_HWNDPREV);
    return prev==window;
}
bool isShellMenu(HWND window) {
    // On Windows 11, SearchHost can own the foreground throughout Start.
    wchar_t cls[64]{};
    if (!window || !GetClassNameW(window,cls,ARRAYSIZE(cls)) ||
        (wcscmp(cls,L"Windows.UI.Core.CoreWindow") && wcscmp(cls,L"XamlExplorerHostIslandWindow")))
        return false;
    DWORD pid{};
    GetWindowThreadProcessId(window,&pid);
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if (!process) return false;
    wchar_t path[MAX_PATH]{};
    DWORD count=ARRAYSIZE(path);
    bool ok=QueryFullProcessImageNameW(process,0,path,&count)!=FALSE;
    CloseHandle(process);
    const wchar_t* name=ok ? wcsrchr(path,L'\\') : nullptr;
    return name && (!_wcsicmp(name+1,L"StartMenuExperienceHost.exe") ||
                    !_wcsicmp(name+1,L"SearchHost.exe") ||
                    !_wcsicmp(name+1,L"ShellExperienceHost.exe") ||
                    !_wcsicmp(name+1,L"ShellHost.exe"));
}
bool cloaked(HWND window) {
    DWORD hidden{};
    return SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&hidden,sizeof(hidden))) && hidden;
}
bool isFullscreen(HWND window, HWND taskbar, const MONITORINFO& screen) {
    RECT r{};
    if (!window || window==taskbar || !IsWindowVisible(window) || IsIconic(window) ||
        !GetWindowRect(window,&r) || !contains(r,screen.rcMonitor) || cloaked(window)) return false;
    wchar_t name[64]{};
    GetClassNameW(window,name,ARRAYSIZE(name));
    if (!wcscmp(name,L"WorkerW") || !wcscmp(name,L"Progman") || window==GetShellWindow()) return false;
    // A maximized browser can extend its invisible resize borders beyond the
    // work area. Only its actual frame should count as covering the display.
    RECT frame{};
    if (SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_EXTENDED_FRAME_BOUNDS,&frame,sizeof(frame))) &&
        !IsRectEmpty(&frame) && !contains(frame,screen.rcMonitor)) return false;
    return !EqualRect(&screen.rcMonitor,&screen.rcWork) || !IsZoomed(window) ||
           (GetWindowLongPtrW(window,GWL_STYLE)&WS_CAPTION)!=WS_CAPTION;
}
}

thread_local Visibility* Visibility::owner = nullptr;
void Visibility::attach(HWND window) {
    bar=window;
    owner=this;
    registered=WTSRegisterSessionNotification(bar,NOTIFY_FOR_THIS_SESSION)!=FALSE;
    display=RegisterPowerSettingNotification(bar,&GUID_SESSION_DISPLAY_STATUS,DEVICE_NOTIFY_WINDOW_HANDLE);
    foreground=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,
                               event,0,0,Flags);
    minimize=SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART,EVENT_SYSTEM_MINIMIZEEND,nullptr,
                             event,0,0,Flags);
    desktop=SetWinEventHook(EVENT_SYSTEM_DESKTOPSWITCH,EVENT_SYSTEM_DESKTOPSWITCH,nullptr,
                            event,0,0,Flags);
}
void Visibility::detach() {
    owner=nullptr;
    watchAnimation(false);
    watch(nullptr,false);
    watchTaskbar(nullptr);
    if (foreground) UnhookWinEvent(foreground);
    if (minimize) UnhookWinEvent(minimize);
    if (desktop) UnhookWinEvent(desktop);
    if (registered) WTSUnRegisterSessionNotification(bar);
    if (display) UnregisterPowerSettingNotification(display);
    KillTimer(bar,NotifyTimer);
    KillTimer(bar,Watchdog);
    KillTimer(bar,MenuExitTimer);
}
void Visibility::queueOrder(bool transition) {
    transitionPending |= transition;
    if (!orderPending) orderPending=PostMessageW(bar,TaskbarOrderChanged,0,0)!=FALSE;
}
void Visibility::positionChanged(const WINDOWPOS& pos) {
    // Some tools lower the strip directly, outside Explorer's UI thread.
    if (shell && !(pos.flags&SWP_NOZORDER) && pos.hwndInsertAfter==shell) queueOrder(false);
}
bool Visibility::takeTransition() {
    orderPending=false;
    bool transition=transitionPending;
    transitionPending=false;
    return transition;
}
void CALLBACK Visibility::event(HWINEVENTHOOK hook,DWORD type,HWND hwnd,LONG object,LONG child,DWORD,DWORD) {
    auto self=owner;
    if (!self || self->desktopOff()) return;
    if (type==EVENT_OBJECT_REORDER) {
        if (object!=OBJID_CLIENT || child || hwnd!=GetDesktopWindow()) return;
        // Lowering a covering window need not move, hide or deactivate it.
        if (hook!=self->closed) {
            if (hook==self->reorder || hook==self->shellOrder) self->queueOrder(false);
            return;
        }
    } else if (type==EVENT_SYSTEM_FOREGROUND || type==EVENT_SYSTEM_MINIMIZESTART ||
               type==EVENT_SYSTEM_MINIMIZEEND || type==EVENT_SYSTEM_DESKTOPSWITCH) {
        self->queueOrder(true);
    } else {
        if (object!=OBJID_WINDOW || child || !hwnd) return;
        if (hwnd==self->shell) {
            self->layoutPending=true;
            if (type==EVENT_OBJECT_SHOW) self->queueOrder(true);
        } else if (self->shell && (hook==self->shellMove || hook==self->shellOrder) &&
                   IsChild(self->shell,hwnd)) {
            // Legacy task list / notification area can move inside an
            // unchanged outer taskbar, including at long sample intervals.
            self->layoutPending=true;
        } else if (hwnd!=self->tracked) return;
    }
    if (self->pending) return;
    self->pending=SetTimer(self->bar,NotifyTimer,80,nullptr)!=0;
    if (!self->pending) PostMessageW(self->bar,VisibilityChanged,0,0);
}
void Visibility::watchTaskbar(HWND taskbar) {
    if (shell==taskbar && (!taskbar || (shellOrder && shellMove))) return;
    if (shell!=taskbar) {
        closing={};
        KillTimer(bar,MenuExitTimer);
    }
    if (shellOrder) UnhookWinEvent(shellOrder);
    if (shellMove) UnhookWinEvent(shellMove);
    shellOrder=shellMove=nullptr;
    shell=taskbar;
    DWORD tid=taskbar ? GetWindowThreadProcessId(taskbar,nullptr) : 0;
    if (!tid) return;
    // Explorer can restack the taskbar long after a minimize animation, or
    // without a foreground change. Limit persistent hooks to its UI thread.
    shellOrder=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_REORDER,nullptr,event,0,tid,Flags);
    shellMove=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,
                              nullptr,event,0,tid,Flags);
}
void Visibility::watch(HWND target,bool cover) {
    if (tracked==target && bool(closed)==cover && (!target || moved)) return;
    if (moved) UnhookWinEvent(moved);
    if (closed) UnhookWinEvent(closed);
    if (cloak) UnhookWinEvent(cloak);
    moved=closed=cloak=nullptr;
    tracked=target;
    DWORD tid=target ? GetWindowThreadProcessId(target,nullptr) : 0;
    if (!tid || tid==GetCurrentThreadId()) return;
    // Restrict geometry events to the foreground/obscuring window's thread.
    // F11 can change its bounds without ever changing foreground ownership.
    moved=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,
                          nullptr,event,0,tid,Flags);
    if (cover) {
        closed=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_REORDER,nullptr,event,0,tid,Flags);
        cloak=SetWinEventHook(EVENT_OBJECT_CLOAKED,EVENT_OBJECT_UNCLOAKED,nullptr,event,0,tid,Flags);
    }
}
void Visibility::session(WPARAM type) {
    switch (type) {
    case WTS_SESSION_LOCK: locked=true; break;
    case WTS_SESSION_UNLOCK: locked=false; break;
    case WTS_CONSOLE_DISCONNECT: case WTS_REMOTE_DISCONNECT: disconnected=true; break;
    case WTS_CONSOLE_CONNECT: case WTS_REMOTE_CONNECT: disconnected=false; break;
    }
}
bool Visibility::power(WPARAM type,LPARAM data) {
    switch (type) {
    case PBT_APMSUSPEND: sleeping=true; return true;
    case PBT_APMRESUMEAUTOMATIC: case PBT_APMRESUMESUSPEND: case PBT_APMRESUMECRITICAL:
        sleeping=false; return true;
    case PBT_POWERSETTINGCHANGE: {
        auto notice=reinterpret_cast<POWERBROADCAST_SETTING*>(data);
        if (notice && notice->PowerSetting==GUID_SESSION_DISPLAY_STATUS && notice->DataLength==sizeof(DWORD)) {
            DWORD value{};
            memcpy(&value,notice->Data,sizeof(value));
            screenOff=value==0;
            return true;
        }
    }
    }
    return false;
}
void Visibility::watchAnimation(bool enable) {
    // Watch late taskbar raises only during the minimize/restore animation.
    // Bursts share one hook and one final check. Never poll while idle.
    if (enable && SetTimer(bar,DockSettleTimer,400,nullptr)) {
        if (!reorder) reorder=SetWinEventHook(EVENT_OBJECT_REORDER,EVENT_OBJECT_REORDER,
                                             nullptr,event,0,0,Flags);
    } else {
        KillTimer(bar,DockSettleTimer);
        if (reorder) UnhookWinEvent(reorder);
        reorder=nullptr;
    }
}
MenuClose::Step MenuClose::check(ULONGLONG now,bool primary,bool through) {
    // The cleanup timer can run after a late raise. Recheck ownership before
    // discarding a copy whose hidden grace period has just expired.
    if (!closed || (primary && !retain(now))) return {};
    const auto elapsed=now-closed;
    // A click-through window never wins hit testing. Allow a longer animation
    // window before relying on its ordinary Z-order instead.
    const UINT guard=through?260:120;
    if (elapsed<guard) return {true,guard-UINT(elapsed)};
    if (!primary) {
        stable=release=0;
        // A second click on Start can keep Explorer's taskbar in a higher
        // layer indefinitely. Stop fast retries, NOT the visible copy.
        // Normal samples and window events will recheck the layer.
        if (elapsed>=450) return {true};
        bool raise=now>=nextRaise;
        if (raise) nextRaise=now+64;
        return {true,24,false,raise};
    }
    if (!stable) {
        stable=now;
        return {true,32,true};
    }
    if (now-stable<32) return {true,32-UINT(now-stable)};
    // Only a hidden copy can expire. The timeout starts *after* recovery.
    if (!release) release=now+1500;
    return {false,UINT(release-now)};
}

bool Visibility::shellMenu(HWND front) {
    if (front!=checkedFront) {
        checkedFront=front;
        bool open=isShellMenu(front);
        if (open) {
            closing={};
            KillTimer(bar,MenuExitTimer);
        } else if (menuOpen && shell) {
            closing.begin(GetTickCount64());
            SetTimer(bar,MenuExitTimer,120,nullptr);
        }
        menuOpen=open;
    }
    return menuOpen;
}
bool Visibility::keepMenuWindow() const {
    return closing.retain(GetTickCount64());
}
HWND Visibility::restoreDockOrder(bool hasMirror,bool& present) {
    HWND front=GetForegroundWindow();
    bool open=shellMenu(front);
    // Prepare even if a resumed strip is waiting for its first worker frame.
    // Windows stops accepting new children once the taskbar changes layers.
    if (!IsWindowVisible(bar)) return open ? FindWindowW(L"Shell_TrayWnd",nullptr) : nullptr;
    RECT r{};
    if (!GetWindowRect(bar,&r)) return nullptr;
    HWND hit=rootAt((r.left+r.right)/2,(r.top+r.bottom)/2);
    if (!open && !hasMirror && (!hit || hit==bar)) return nullptr;
    HWND taskbar=FindWindowW(L"Shell_TrayWnd",nullptr);
    // Activation may briefly be empty between Start and Search. Destroying
    // the child in that gap would make it impossible to replace until exit.
    if (open) return taskbar;
    const bool through=(GetWindowLongPtrW(bar,GWL_EXSTYLE)&WS_EX_TRANSPARENT)!=0;
    const bool behind=hit==taskbar && (!through || above(taskbar,bar));
    if (hasMirror && taskbar && taskbar==shell && (keepMenuWindow() || behind)) {
        const bool primary=through ? !behind : hit==bar;
        const auto step=closing.check(GetTickCount64(),primary,through);
        // A queued timer from a previous close must not cancel the new
        // close's confirmation. The deadline belongs to this transition.
        if (step.retryMs) SetTimer(bar,MenuExitTimer,step.retryMs,nullptr);
        if (step.show) {
            present=step.present;
            if (behind && (step.raise || (!step.retryMs && above(taskbar,bar))))
                SetWindowPos(bar,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
            return taskbar;
        }
    }
    // Only correct Explorer's taskbar, never raise over a real occluder.
    if (taskbar && behind)
        SetWindowPos(bar,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
    return nullptr;
}
HWND Visibility::coveringWindow(HWND taskbar) const {
    RECT r{}, bounds{};
    if (!IsWindowVisible(bar) || !GetWindowRect(bar,&r) || IsRectEmpty(&r)) return nullptr;
    HWND top=rootAt((r.left+r.right)/2,(r.top+r.bottom)/2);
    if (!top || top==bar || top==taskbar || top==GetShellWindow() || !GetWindowRect(top,&bounds) ||
        !contains(bounds,r)) return nullptr;
    DWORD pid=0;
    GetWindowThreadProcessId(top,&pid);
    if (pid==GetCurrentProcessId() || cloaked(top) || (menuOpen && top==checkedFront)) return nullptr;
    // Start's backdrop can outlive its foreground status during dismissal.
    if (shell && keepMenuWindow() && isShellMenu(top)) return nullptr;
    // A click-through strip also hits windows underneath it. Verify Z-order.
    if ((GetWindowLongPtrW(bar,GWL_EXSTYLE)&WS_EX_TRANSPARENT) && !above(top,bar)) return nullptr;
    if (rootAt(r.left+1,r.top+1)!=top || rootAt(r.right-2,r.bottom-2)!=top ||
        rootAt(r.right-2,r.top+1)!=top || rootAt(r.left+1,r.bottom-2)!=top) return nullptr;
    return top;
}
View Visibility::check(bool dock,bool hideFullscreen,bool interacting) {
    if (pending) { KillTimer(bar,NotifyTimer); pending=false; }
    if (desktopOff()) {
        watchTaskbar(nullptr);
        watch(nullptr,false);
        KillTimer(bar,MenuExitTimer);
        closing={};
        return View::ScreenOff;
    }
    HWND front=GetForegroundWindow();
    HWND taskbar=FindWindowW(L"Shell_TrayWnd",nullptr);
    bool menu=shellMenu(front);
    bool floatOverFullscreen=false;
    MONITORINFO screen{};
    screen.cbSize=sizeof(screen);
    if (!interacting && GetMonitorInfoW(MonitorFromPoint({},MONITOR_DEFAULTTOPRIMARY),&screen)) {
        if (hideFullscreen && !menu && isFullscreen(front,taskbar,screen)) {
            watchTaskbar(nullptr);
            watch(front,true);
            return View::Fullscreen;
        }
        watchTaskbar(dock ? taskbar : nullptr);
        RECT t{};
        if (dock && taskbar && GetWindowRect(taskbar,&t) &&
            taskbarState(screen.rcMonitor,t,IsWindowVisible(taskbar)!=FALSE)==TaskbarState::Hidden) {
            // Some shells move the entire taskbar offscreen in full screen.
            // Only inspect the foreground bounds on this exceptional path
            // when hiding is disabled. Keep ordinary auto-hide behavior.
            if (hideFullscreen || menu || !isFullscreen(front,taskbar,screen)) {
                watch(front,false);
                return View::TaskbarHidden;
            }
            floatOverFullscreen=true;
        }
        if (HWND cover=coveringWindow(taskbar)) {
            watch(cover,true);
            return View::Covered;
        }
    }
    watch(hideFullscreen || floatOverFullscreen ? front : nullptr,false);
    return floatOverFullscreen ? View::FloatOverFullscreen : View::Visible;
}
} // namespace statbar
