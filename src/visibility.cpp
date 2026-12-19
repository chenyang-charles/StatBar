#include "visibility.h"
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
bool isStartHost(HWND window) {
    // On Windows 11, SearchHost can own the foreground throughout Start.
    wchar_t cls[64]{};
    if (!window || !GetClassNameW(window,cls,ARRAYSIZE(cls)) ||
        wcscmp(cls,L"Windows.UI.Core.CoreWindow")) return false;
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
                    !_wcsicmp(name+1,L"SearchHost.exe"));
}
bool isFullscreen(HWND window, HWND taskbar, const MONITORINFO& screen) {
    RECT r{};
    if (!window || window==taskbar || !IsWindowVisible(window) || IsIconic(window) ||
        !GetWindowRect(window,&r) || !contains(r,screen.rcMonitor)) return false;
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
}
void Visibility::detach() {
    owner=nullptr;
    watchAnimation(false);
    watch(nullptr,false);
    if (foreground) UnhookWinEvent(foreground);
    if (minimize) UnhookWinEvent(minimize);
    if (registered) WTSUnRegisterSessionNotification(bar);
    if (display) UnregisterPowerSettingNotification(display);
    KillTimer(bar,NotifyTimer);
    KillTimer(bar,Watchdog);
}
void CALLBACK Visibility::event(HWINEVENTHOOK,DWORD type,HWND hwnd,LONG object,LONG child,DWORD,DWORD) {
    auto self=owner;
    if (!self || self->desktopOff()) return;
    if (type==EVENT_OBJECT_REORDER) {
        // Only a top-level Z-order change matters. It must not restart the
        // animation window or trigger CPU/GPU sampling.
        if (self->reorder && object==OBJID_CLIENT && !child && hwnd==GetDesktopWindow())
            PostMessageW(self->bar,TaskbarOrderChanged,0,0);
        return;
    }
    // A taskbar click can change stacking even without a new foreground
    // window. Don't wait for the throttled visibility check or a sample.
    if (type==EVENT_SYSTEM_FOREGROUND || type==EVENT_SYSTEM_MINIMIZESTART || type==EVENT_SYSTEM_MINIMIZEEND)
        PostMessageW(self->bar,TaskbarOrderChanged,1,0);
    else if (object!=OBJID_WINDOW || child!=0 || hwnd!=self->tracked) return;
    if (self->pending) return;
    self->pending=SetTimer(self->bar,NotifyTimer,80,nullptr)!=0;
    if (!self->pending) PostMessageW(self->bar,VisibilityChanged,0,0);
}
void Visibility::watch(HWND target,bool cover) {
    if (tracked==target && bool(closed)==cover && (!target || moved)) return;
    if (moved) UnhookWinEvent(moved);
    if (closed) UnhookWinEvent(closed);
    moved=closed=nullptr;
    tracked=target;
    DWORD tid=target ? GetWindowThreadProcessId(target,nullptr) : 0;
    if (!tid || tid==GetCurrentThreadId()) return;
    // Restrict geometry events to the foreground/obscuring window's thread.
    // F11 can change its bounds without ever changing foreground ownership.
    moved=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,
                          nullptr,event,0,tid,Flags);
    if (cover) closed=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_HIDE,
                                      nullptr,event,0,tid,Flags);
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
HWND Visibility::restoreDockOrder() {
    RECT r{};
    if (!IsWindowVisible(bar) || !GetWindowRect(bar,&r)) return nullptr;
    HWND hit=rootAt((r.left+r.right)/2,(r.top+r.bottom)/2);
    // Start raises the taskbar above topmost apps without changing normal
    // Z-order. Prepare the display as soon as Start takes the foreground,
    // before the taskbar changes layers and stops accepting new children.
    HWND front=GetForegroundWindow();
    if (front!=checkedFront) {
        checkedFront=front;
        startOpen=isStartHost(front);
    }
    // Only correct Explorer's taskbar, never raise over a real occluder.
    if (!hit || (hit==bar && !startOpen)) return nullptr;
    HWND taskbar=FindWindowW(L"Shell_TrayWnd",nullptr);
    if (hit!=bar && hit!=taskbar) return nullptr;
    if (startOpen) return taskbar;
    if (!(GetWindowLongPtrW(bar,GWL_EXSTYLE)&WS_EX_TRANSPARENT) || above(hit,bar))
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
    if (pid==GetCurrentProcessId()) return nullptr;
    // A click-through strip also hits windows underneath it. Verify Z-order.
    if ((GetWindowLongPtrW(bar,GWL_EXSTYLE)&WS_EX_TRANSPARENT) && !above(top,bar)) return nullptr;
    if (rootAt(r.left+1,r.top+1)!=top || rootAt(r.right-2,r.bottom-2)!=top ||
        rootAt(r.right-2,r.top+1)!=top || rootAt(r.left+1,r.bottom-2)!=top) return nullptr;
    return top;
}
View Visibility::check(bool dock,bool hideFullscreen,bool interacting) {
    if (pending) { KillTimer(bar,NotifyTimer); pending=false; }
    if (desktopOff()) { watch(nullptr,false); return View::ScreenOff; }
    HWND front=GetForegroundWindow();
    HWND taskbar=FindWindowW(L"Shell_TrayWnd",nullptr);
    MONITORINFO screen{};
    screen.cbSize=sizeof(screen);
    if (!interacting && GetMonitorInfoW(MonitorFromPoint({},MONITOR_DEFAULTTOPRIMARY),&screen)) {
        if (hideFullscreen && isFullscreen(front,taskbar,screen)) {
            watch(front,false);
            return View::Fullscreen;
        }
        RECT t{};
        if (dock && taskbar && GetWindowRect(taskbar,&t) &&
            t.left==screen.rcMonitor.left && t.right==screen.rcMonitor.right &&
            (t.bottom>screen.rcMonitor.bottom || !IsWindowVisible(taskbar))) {
            watch(taskbar,true);
            return View::TaskbarHidden;
        }
        if (HWND cover=coveringWindow(taskbar)) {
            watch(cover,true);
            return View::Covered;
        }
    }
    watch(hideFullscreen?front:nullptr,false);
    return View::Visible;
}
} // namespace statbar
