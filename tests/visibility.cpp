// Integration test against a running StatBar. Enable fullscreen hiding
// for the pause/resume tests only.
// From an x64 VS developer prompt, in the project root:
// cl /std:c++17 /EHsc /O2 /W4 /Fobuild\visibility.obj /Febuild\visibility.exe tests\visibility.cpp user32.lib
// visibility.exe [--occlusion | --lower | --fullscreen | --always | --interactive | --taskbar | --start] [--hold-ms 2200]
// --always expects default full-screen behavior and waits for a fresh reading.
// --lower uncovers the strip by changing only the covering window's Z-order.
// --start observes one manual open/close of Start. It sends no keystrokes.
// --taskbar exercises minimize/restore with a docked strip and a visible taskbar.
// --interactive waits for the test window to receive focus before changing
// the same window to fullscreen, as a browser would on F11.
// --hold-ms affects ONLY the non-activating rectangle over the strip.
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <cstdlib>
#include <chrono>
#include <initializer_list>

namespace {
HWND bar;
HANDLE process;
bool interactive=false;

bool paused() {
    return reinterpret_cast<ULONG_PTR>(GetPropW(bar,L"StatBar.Paused")) == 1;
}
ULONG_PTR samples() {
    return reinterpret_cast<ULONG_PTR>(GetPropW(bar,L"StatBar.Samples"));
}
bool running() {
    return IsWindowVisible(bar) && !paused();
}

struct Cost {
    ULONGLONG time=GetTickCount64(), ticks=0, cycles=0;
    Cost() {
        FILETIME start{},exit{},kernel{},user{};
        auto count=[](FILETIME t){return (ULONGLONG(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
        if (GetProcessTimes(process,&start,&exit,&kernel,&user)) ticks=count(kernel)+count(user);
        QueryProcessCycleTime(process,&cycles);
    }
};

LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg==WM_TIMER || msg==WM_KEYDOWN || msg==WM_CLOSE) {
        DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
struct Probe {
    HWND hwnd{};
    ~Probe() { if (IsWindow(hwnd)) DestroyWindow(hwnd); }
    bool show(RECT r,bool full,DWORD timeout) {
        if (full && interactive) {
            int unit=GetDpiForSystem();
            hwnd=CreateWindowExW(WS_EX_APPWINDOW,L"StatBar.Test.Cover",L"StatBar fullscreen test",
                WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,unit,unit,unit*3,unit,
                nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
            if (!hwnd || !SetTimer(hwnd,1,45000,nullptr)) return false;
            ShowWindow(hwnd,SW_SHOWNOACTIVATE);
            if (!wait(40000,[&]{return GetForegroundWindow()==hwnd;})) return false;
            // Let the foreground event settle before the same-window resize.
            wait(450,[]{return false;});
            if (!IsWindow(hwnd) || GetForegroundWindow()!=hwnd) return false;
            SetWindowLongPtrW(hwnd,GWL_STYLE,WS_POPUP|WS_VISIBLE);
            SetWindowLongPtrW(hwnd,GWL_EXSTYLE,WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW);
            if (!SetTimer(hwnd,1,timeout,nullptr) || !SetLayeredWindowAttributes(hwnd,0,1,LWA_ALPHA)) return false;
            return !!SetWindowPos(hwnd,HWND_TOPMOST,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_FRAMECHANGED);
        }
        DWORD ex=WS_EX_TOOLWINDOW|WS_EX_TOPMOST|
            (full ? WS_EX_LAYERED|WS_EX_TRANSPARENT : WS_EX_NOACTIVATE);
        hwnd=CreateWindowExW(ex,L"StatBar.Test.Cover",L"StatBar test",WS_POPUP,
            r.left,r.top,r.right-r.left,r.bottom-r.top,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!hwnd || !SetTimer(hwnd,1,timeout,nullptr)) return false;
        // Keep the fullscreen probe almost invisible and mouse-transparent.
        if (full && !SetLayeredWindowAttributes(hwnd,0,1,LWA_ALPHA)) return false;
        ShowWindow(hwnd,SW_SHOWNOACTIVATE);
        if (full) SetForegroundWindow(hwnd);
        return true;
    }
    template<typename Check>
    bool wait(DWORD timeout,Check done) const {
        auto end=GetTickCount64()+timeout;
        do {
            MSG m{};
            while (PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&m);
            if (!IsWindow(hwnd) || !IsWindow(bar)) return false;
            if (done()) return true;
            MsgWaitForMultipleObjectsEx(0,nullptr,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        } while (GetTickCount64()<end);
        return false;
    }
};

// WindowFromPoint can see through a click-through strip even when correctly
// stacked. Check the two top-level windows in actual front-to-back order.
bool aboveTaskbar(HWND taskbar) {
    HWND w=GetTopWindow(nullptr);
    for (int i=0;w && i<256;++i,w=GetWindow(w,GW_HWNDNEXT)) {
        if (w==bar) return true;
        if (w==taskbar) return false;
    }
    return false;
}

int checkStart() {
    HWND taskbar=FindWindowW(L"Shell_TrayWnd",nullptr);
    RECT r{},t{},overlap{};
    if (!running() || !GetWindowRect(bar,&r) || !GetWindowRect(taskbar,&t) ||
        !IntersectRect(&overlap,&r,&t) || !EqualRect(&overlap,&r)) {
        puts("Unavailable: dock StatBar on a visible taskbar first.");
        return 2;
    }
    puts("Open Start with its button or the Windows key. Wait two seconds and repeat to close.");
    fflush(stdout);
    auto begin=GetTickCount64();
    ULONGLONG opened=0,closed=0;
    bool sawCover=false, sawReturn=false;
    const bool through=(GetWindowLongPtrW(bar,GWL_EXSTYLE)&WS_EX_TRANSPARENT)!=0;
    while (GetTickCount64()-begin<45000) {
        Sleep(15);
        auto now=GetTickCount64();
        wchar_t cls[64]{};
        GetClassNameW(GetForegroundWindow(),cls,ARRAYSIZE(cls));
        if (!wcscmp(cls,L"Windows.UI.Core.CoreWindow") || !wcscmp(cls,L"XamlExplorerHostIslandWindow")) {
            if (!opened) opened=now;
            closed=0;
        } else if (!opened) continue;
        else if (!closed) closed=now;
        if (!running() || !GetWindowRect(bar,&r)) {
            puts("FAIL: the strip was hidden or paused.");
            return 1;
        }
        // Ordinary Z-order still reports StatBar above the raised taskbar.
        // Check the actual hit and the visible child at the same location.
        POINT p{(r.left+r.right)/2,(r.top+r.bottom)/2};
        HWND hit=GetAncestor(WindowFromPoint(p),GA_ROOT);
        ScreenToClient(taskbar,&p);
        HWND child=ChildWindowFromPointEx(taskbar,p,CWP_SKIPINVISIBLE);
        DWORD pid{};
        GetWindowThreadProcessId(child,&pid);
        bool own=pid==GetProcessId(process);
        RECT copy{};
        bool matching=own && IsWindowVisible(child) && GetWindowRect(child,&copy) &&
                      EqualRect(&r,&copy) && (GetWindowLongPtrW(child,GWL_EXSTYLE)&WS_EX_TRANSPARENT);
        if (now-opened>=150 && hit==taskbar && (!closed || !through)) {
            if (!matching) {
                puts("FAIL: the taskbar covered the strip without a matching display.");
                return 1;
            }
            if (!closed) sawCover=true;
        }
        // Check the handoff itself, not just the settled state afterwards.
        if (closed && matching && (through ? aboveTaskbar(taskbar) : hit==bar)) sawReturn=true;
        const bool elevated=closed && !through && hit==taskbar && matching && now-closed>=2300;
        if (closed && now-closed>=400 && (!own || elevated || now-closed>=4000)) {
            if (!sawCover || closed-opened<1000) {
                puts("Unavailable: no sustained Start transition observed.");
                return 2;
            }
            if (elevated) {
                printf("PASS Start: %llu ms, matching copy still visible on elevated taskbar, no pause.\n",closed-opened);
                return 0;
            }
            if (!sawReturn || own || !(through ? aboveTaskbar(taskbar) : hit==bar)) {
                puts("FAIL: normal taskbar display was not restored.");
                return 1;
            }
            printf("PASS Start: %llu ms, matching copy through handoff, no pause, primary restored.\n",closed-opened);
            return 0;
        }
    }
    puts("Unavailable: timed out waiting for Start to open and close.");
    return 2;
}

int checkTaskbar() {
    HWND taskbar=FindWindowW(L"Shell_TrayWnd",nullptr);
    RECT r{},t{},overlap{};
    if (!running() || !IsWindowVisible(taskbar) || !GetWindowRect(bar,&r) ||
        !GetWindowRect(taskbar,&t) || !IntersectRect(&overlap,&r,&t) ||
        !(GetWindowLongPtrW(taskbar,GWL_EXSTYLE)&WS_EX_TOPMOST) || !aboveTaskbar(taskbar)) {
        puts("Unavailable: dock StatBar above a visible, always-on-top taskbar.");
        return 2;
    }
    Probe probe;
    int unit=GetDpiForSystem();
    probe.hwnd=CreateWindowExW(WS_EX_APPWINDOW,L"StatBar.Test.Cover",L"StatBar taskbar test",
        WS_OVERLAPPEDWINDOW,unit,unit,unit*3,unit*2,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!probe.hwnd) return 2;
    ShowWindow(probe.hwnd,SW_SHOW);
    SetForegroundWindow(probe.hwnd);
    if (!probe.wait(500,[&]{return GetForegroundWindow()==probe.hwnd;})) {
        puts("Unavailable: Windows did not grant foreground to the taskbar probe.");
        return 2;
    }
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    using namespace std::chrono;
    int result=0;
    for (int action:{SW_MINIMIZE,SW_RESTORE}) {
        // Reproduce the shell winning Z-order without moving or activating
        // Explorer. Only change the running test strip, never other apps.
        auto coverStrip=[&]{return SetWindowPos(bar,taskbar,0,0,0,0,flags);};
        auto start=steady_clock::now();
        auto elapsed=[&]{return duration_cast<milliseconds>(steady_clock::now()-start).count();};
        if (!coverStrip()) return 2;
        ShowWindow(probe.hwnd,action);
        bool sawPause=false,sawHide=false,failed=false;
        long long first=-1,second=-1,lateStart=-1,independent=-1,afterAnimation=-1;
        bool complete=probe.wait(2500,[&]{
            auto now=elapsed();
            sawPause|=paused();
            sawHide|=!IsWindowVisible(bar);
            // Exercise a second reorder after the foreground event has
            // settled, as can happen near the end of the shell animation.
            if (lateStart<0 && now>=180) {
                if (!coverStrip()) {failed=true; return true;}
                lateStart=now;
            }
            // Exercise a raise after the temporary animation hook expires.
            if (independent<0 && now>=750) {
                if (!coverStrip()) {failed=true; return true;}
                independent=now;
            }
            if (!aboveTaskbar(taskbar)) return false;
            if (lateStart<0 && first<0) first=elapsed();
            if (lateStart>=0 && second<0) second=elapsed()-lateStart;
            if (independent>=0 && afterAnimation<0) afterAnimation=elapsed()-independent;
            return running() && now>=950;
        });
        bool ok=complete && !failed && !sawPause && !sawHide &&
                first>=0 && first<150 && second>=0 && second<150 && afterAnimation>=0 && afterAnimation<150;
        printf("%s %s: recovery %lld ms, late reorder %lld ms, after animation %lld ms, paused=%d hidden=%d\n",
               ok?"PASS":"FAIL",action==SW_MINIMIZE?"minimize":"restore",first,second,afterAnimation,sawPause,sawHide);
        if (!ok) result=1;
        if ((!complete || failed) && running()) SetWindowPos(bar,HWND_TOPMOST,0,0,0,0,flags);
    }
    return result;
}

int check(bool full,DWORD hold,bool lower=false,bool always=false) {
    RECT r{};
    MONITORINFO screen{};
    screen.cbSize=sizeof(screen);
    if (!running() || !GetWindowRect(bar,&r) || IsRectEmpty(&r) ||
        !GetMonitorInfoW(MonitorFromWindow(bar,MONITOR_DEFAULTTOPRIMARY),&screen)) {
        puts("Unavailable: the monitor strip must be visible before testing.");
        return 2;
    }
    if (full && EqualRect(&screen.rcMonitor,&screen.rcWork)) {
        puts("Unavailable: no distinct work area for the fullscreen resize test.");
        return 2;
    }
    Probe probe;
    ULONGLONG start=GetTickCount64();
    if (!probe.show(full?screen.rcMonitor:r,full,always?13000:full?4000:hold+12500)) {
        printf("Probe setup failed: %lu\n",GetLastError());
        return 2;
    }
    if (interactive) start=GetTickCount64();
    if (full && !probe.wait(300,[&]{return GetForegroundWindow()==probe.hwnd;})) {
        puts("Unavailable: Windows did not grant foreground to the fullscreen probe.");
        return 2;
    }
    if (always) {
        const auto initial=samples();
        bool lostFocus=false,stopped=false;
        const auto begin=GetTickCount64();
        bool done=probe.wait(12000,[&]{
            lostFocus=GetForegroundWindow()!=probe.hwnd;
            stopped=!running();
            return lostFocus || stopped || (GetTickCount64()-begin>=1000 && samples()!=initial);
        });
        if (lostFocus) { puts("Unavailable: foreground changed during the test."); return 2; }
        if (!done || stopped) { puts("FAIL: no continuous full-screen readings."); return 1; }
        printf("PASS full screen: visible, samples %zu -> %zu.\n",size_t(initial),size_t(samples()));
        return 0;
    }
    auto dormant=[&]{return paused() && (!full || !IsWindowVisible(bar));};
    // A non-activating cover may be detected at the next sample (up to 10 s).
    if (!probe.wait(full?2400:11000,dormant)) {
        printf("FAIL: no pause, paused=%d visible=%d\n",paused(),IsWindowVisible(bar));
        return 1;
    }
    Cost before;
    auto initial=samples();
    auto during=initial;
    bool interrupted=false;
    bool complete=probe.wait(hold+300,[&]{
        during=samples();
        interrupted=!dormant() || during!=initial;
        return interrupted || GetTickCount64()-before.time>=hold;
    });
    Cost after;
    if (!complete || interrupted) {
        puts("FAIL: sample count or visibility changed during pause, or probe timed out.");
        return 1;
    }
    if (full) {
        auto& w=screen.rcWork;
        if (!SetWindowPos(probe.hwnd,nullptr,w.left,w.top,w.right-w.left,w.bottom-w.top,SWP_NOZORDER))
            return 2;
    } else if (lower) {
        if (!SetWindowPos(probe.hwnd,HWND_NOTOPMOST,0,0,0,0,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE))
            return 2;
    } else {
        ShowWindow(probe.hwnd,SW_HIDE);
        KillTimer(probe.hwnd,1);
    }
    if (!probe.wait(full?1200:2900,running)) {
        puts("FAIL: StatBar did not resume.");
        return 1;
    }
    auto resume=GetTickCount64()-after.time;
    ShowWindow(probe.hwnd,SW_HIDE);
    KillTimer(probe.hwnd,1);
    if (initial && !probe.wait(2800,[&]{return running() && samples()!=initial;})) {
        puts("FAIL: no sample after resume.");
        return 1;
    }
    printf("PASS %s: pause %llu ms, held %llu ms, resume %llu ms, CPU %.3f ms, %llu cycles",
           full?"fullscreen -> work area":lower?"occluder lowered":"occluded -> uncovered",
           before.time-start,after.time-before.time,resume,double(after.ticks-before.ticks)/10000,
           after.cycles-before.cycles);
    if (initial) printf(", samples %zu -> %zu -> %zu\n",size_t(initial),size_t(during),size_t(samples()));
    else puts(", sample counter unavailable");
    return 0;
}
}

int wmain(int argc,wchar_t** argv) {
    DWORD hold=2200;
    bool cover=true,full=true,taskbar=false,start=false,lower=false,always=false;
    for (int i=1;i<argc;i++) {
        if (!wcscmp(argv[i],L"--taskbar") && argc==2) taskbar=true;
        else if (!wcscmp(argv[i],L"--start") && argc==2) start=true;
        else if (!wcscmp(argv[i],L"--always") && argc==2) {always=true; cover=false;}
        else if (!wcscmp(argv[i],L"--lower")) {lower=true; full=false;}
        else if (!wcscmp(argv[i],L"--occlusion")) full=false;
        else if (!wcscmp(argv[i],L"--fullscreen")) cover=false;
        else if (!wcscmp(argv[i],L"--interactive")) {interactive=true;cover=false;}
        else if (!wcscmp(argv[i],L"--hold-ms") && i+1<argc) hold=wcstoul(argv[++i],nullptr,10);
        else return 2;
    }
    if ((!cover&&!full) || hold<100 || hold>60000) return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    bar=FindWindowW(L"StatBar.Monitor.1",nullptr);
    DWORD pid{};
    GetWindowThreadProcessId(bar,&pid);
    process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    WNDCLASSW cls{};
    cls.lpfnWndProc=proc;
    cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpszClassName=L"StatBar.Test.Cover";
    cls.hbrBackground=GetSysColorBrush(COLOR_3DFACE);
    if (!bar || !process || !RegisterClassW(&cls)) {
        puts("Unavailable: start StatBar before running this test.");
        return 2;
    }
    int result=0;
    if (taskbar) result=checkTaskbar();
    else if (start) result=checkStart();
    else {
        if (cover) result=check(false,hold,lower);
        if (!result && full) result=check(true,300,false,always);
    }
    CloseHandle(process);
    return result;
}
