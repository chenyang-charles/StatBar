#include "../src/config.h"
#include "../src/metrics.h"
#include "../src/placement.h"
#include "../src/visibility.h"
#include "placement_stability.h"
#include "temperature.h"
#include <objbase.h>
#include <wtsapi32.h>
#include <cassert>
#include <cstdio>
#include <chrono>
#include <cmath>

using namespace statbar;
void renderTests();
namespace {
void startClosing() {
    MenuClose close;
    assert(!close.check(990,true,false).retryMs);
    close.begin(1000);
    // Foreground has changed, but Explorer still wins the hit test.
    assert(close.check(1080,false,false).retryMs);
    auto delayed=close.check(1141,false,false);
    assert(delayed.retryMs && delayed.raise && !delayed.present);
    assert(!close.check(1142,false,false).raise);
    assert(close.check(1320,false,false).retryMs);
    auto returning=close.check(1350,true,false);
    assert(returning.retryMs && returning.present && !returning.raise);
    assert(close.check(1366,true,false).retryMs);
    // One apparent recovery followed by a late raise must reset confirmation.
    assert(close.check(1370,false,false).retryMs);
    assert(close.check(1385,true,false).present);
    assert(close.check(1400,true,false).retryMs);
    assert(!close.check(1420,true,false).show);
    assert(!close.check(1422,true,false).present && close.retain(1422));
    assert(!close.retain(2921) && !close.check(2921,true,false).show);
    // A last hit test at cleanup still wins over an expired deadline.
    assert(close.check(2921,false,false).show && close.retain(2921));
    // Rapid reopen and another close with a stale timer in the queue.
    close.begin(3000);
    assert(close.check(3140,true,false).present);
    close={};
    assert(!close.retain(3150));
    close.begin(3160);
    assert(close.check(3172,true,false).retryMs);
    assert(close.check(3300,true,false).present);
    assert(!close.check(3340,true,false).show);
    close.begin(4000);
    assert(close.check(4150,true,true).retryMs && !close.check(4200,true,true).present);
    assert(close.check(4260,true,true).present);
    assert(!close.check(4300,true,true).show);
    // Closing Start by mouse can leave the taskbar elevated even after the
    // pointer leaves. Neither a slow sampling interval nor the old 1.5s
    // cleanup deadline should ever remove the only visible copy.
    close.begin(5000);
    for (auto now:{5500ull,6550ull,15000ull,65000ull}) {
        auto held=close.check(now,false,false);
        assert(close.retain(now) && held.show && !held.retryMs && !held.raise);
    }
    assert(close.check(65001,true,false).present);
    assert(close.check(65010,true,false).show);
    auto recovered=close.check(65040,true,false);
    assert(!recovered.show && recovered.retryMs==1500);
    assert(close.check(65100,false,false).show);
    assert(close.check(70000,true,false).present);
    assert(!close.check(70040,true,false).show);
    assert(!close.retain(71541));
    puts("Start closing, delayed taskbar, late raises, repeated presses and click-through passed.");
}

void sessionTransitions() {
    Visibility state;
    assert(!state.desktopOff());
    // Exercise the state machine without actually locking or powering off the PC.
    struct DisplayEvent {
        GUID setting;
        DWORD length;
        DWORD value;
    } notice{GUID_SESSION_DISPLAY_STATUS,sizeof(DWORD),0};
    static_assert(offsetof(DisplayEvent,value)==offsetof(POWERBROADCAST_SETTING,Data));
    auto changeDisplay=[&](DWORD value) {
        notice.value=value;
        assert(state.power(PBT_POWERSETTINGCHANGE,reinterpret_cast<LPARAM>(&notice)));
    };
    changeDisplay(0);
    assert(state.desktopOff());
    state.session(WTS_SESSION_LOCK);
    changeDisplay(1);
    assert(state.desktopOff());
    state.session(WTS_SESSION_UNLOCK);
    assert(!state.desktopOff());
    changeDisplay(2); // Dimmed but still visible.
    assert(!state.desktopOff());
    state.session(WTS_REMOTE_DISCONNECT);
    assert(state.desktopOff());
    assert(state.power(PBT_APMSUSPEND,0));
    state.session(WTS_CONSOLE_CONNECT);
    assert(state.desktopOff());
    assert(state.power(PBT_APMRESUMEAUTOMATIC,0));
    assert(!state.desktopOff());
    puts("Display, session and suspend transitions passed.");
}
void settings() {
    wchar_t folder[MAX_PATH]{}, path[MAX_PATH]{};
    assert(GetTempPathW(MAX_PATH,folder));
    assert(GetTempFileNameW(folder,L"stb",0,path));
    auto cfg = Config::load(path);
    assert(cfg.position==Position::Weather && cfg.seconds==2 && cfg.mask==All);
    assert(!Config{}.hideFullscreen && !cfg.hideFullscreen);
    assert(!cfg.temperatures);
    cfg.mask = Cpu|Disk;
    cfg.toggleTemperature(Cpu);
    cfg.seconds = 5;
    cfg.adapter = L"{00112233-4455-6677-8899-AABBCCDDEEFF}";
    cfg.x=330; cfg.y=220;
    cfg.position = Position::Weather;
    cfg.passThrough = cfg.bits = true;
    cfg.hideFullscreen = true;
    cfg.english = true;
    cfg.theme = Theme::Dark;
    cfg.scale = 120;
    assert(cfg.save(path));
    auto copy = Config::load(path);
    assert(copy.mask==cfg.mask && copy.seconds==5 && copy.position==Position::Weather);
    assert(copy.x==330 && copy.y==220 && copy.adapter==cfg.adapter);
    assert(copy.passThrough && copy.bits && copy.hideFullscreen && copy.english);
    copy.hideFullscreen=false;
    assert(copy.save(path) && !Config::load(path).hideFullscreen);
    assert(copy.theme==Theme::Dark && copy.scale==120);
    assert(copy.temperatures==Cpu);
    copy.toggleTemperature(Gpu);
    assert(copy.mask==(Cpu|Gpu|Disk) && copy.temperatures==(Cpu|Gpu));
    assert(copy.save(path) && Config::load(path).temperatures==(Cpu|Gpu));
    copy.toggleTemperature(Cpu);
    assert(copy.mask==(Cpu|Gpu|Disk) && copy.temperatures==Gpu);
    assert(copy.save(path) && Config::load(path).temperatures==Gpu);
    assert(WritePrivateProfileSectionW(L"StatBar",L"Metrics=1\0CpuTemperature=1\0GpuTemperature=1\0",path));
    assert(!Config::load(path).temperatures);
    assert(WritePrivateProfileSectionW(L"StatBar",L"Metrics=0\0Interval=0\0Scale=0\0",path));
    copy = Config::load(path);
    assert(copy.mask==All && copy.scale==100 && copy.seconds==2);
    assert(WritePrivateProfileSectionW(L"StatBar",L"Metrics=7\0Interval=2\0",path));
    copy = Config::load(path);
    assert(!copy.english && !copy.temperatures && !copy.hideFullscreen);
    DeleteFileW(path);
}
void formatting() {
    assert(formatRate(NAN,false).number==L"—");
    assert(formatRate(0,false).number==L"0");
    assert(formatRate(999.9,false).unit==L"KB/s");
    assert(formatRate(125000,true).unit==L"Mb/s");
    assert(formatRate(125000,true).number==L"1.0");
    assert(formatRate(45300000,false).number==L"45.3");
    assert(percent(99.7)==L"100%" && percent(0)==L"0%" && percent(NAN)==L"—");
}
void hardware() {
    using namespace std::chrono;
    Metrics metrics;
    auto first = metrics.read({},All);
    assert(std::isnan(first.cpuTemperature) && std::isnan(first.gpuTemperature));
    assert(std::isnan(first.cpu) && std::isnan(first.gpu) && std::isnan(first.diskRead)
           && std::isnan(first.download));
    for (int i=0;i<3;++i) {
        Sleep(600);
        auto t=steady_clock::now();
        auto s=metrics.read({},All);
        auto us=duration_cast<microseconds>(steady_clock::now()-t).count();
        printf("CPU %.1f%% GPU %.1f%% down/up %.0f/%.0f B/s read/write %.0f/%.0f B/s (%lld us)\n",
               s.cpu,s.gpu,s.download,s.upload,s.diskRead,s.diskWrite,us);
        assert(s.cpu>=0 && s.cpu<=100);
        assert(std::isnan(s.gpu) || (s.gpu>=0 && s.gpu<=100));
        for (auto rate:{s.download,s.upload,s.diskRead,s.diskWrite})
            assert(std::isnan(rate) || (std::isfinite(rate) && rate>=0));
    }
    auto enabled = metrics.read({},All,Cpu|Gpu);
    printf("Temperatures (C): CPU %.1f, GPU %.1f\n",enabled.cpuTemperature,enabled.gpuTemperature);
    for (double value:{enabled.cpuTemperature,enabled.gpuTemperature})
        assert(std::isnan(value) || (value>0 && value<=150));
    auto disabled = metrics.read({},All);
    assert(std::isnan(disabled.cpuTemperature) && std::isnan(disabled.gpuTemperature));
    auto cpuOnly = metrics.read({},Cpu,Gpu);
    assert(std::isnan(cpuOnly.cpuTemperature) && std::isnan(cpuOnly.gpuTemperature));
    assert(std::isnan(cpuOnly.gpu) && std::isnan(cpuOnly.download) && std::isnan(cpuOnly.diskWrite));
    auto none = metrics.read(L"missing-adapter",Net);
    assert(std::isnan(none.download) && std::isnan(none.cpu));
    printf("%zu selectable adapters\n",Metrics::adapters().size());
}
void layout() {
    int scale = GetDpiForSystem();
    for (int position=0;position<3;++position) {
        auto p = findPlacement(MulDiv(238,scale,96),MulDiv(42,scale,96),position!=0,position==2);
        printf("position %d: (%d,%d) docked=%d room=%dx%d weather=%d hide=%d\n",
               position,p.x,p.y,p.inTaskbar,p.availableWidth,p.availableHeight,p.weatherSide,p.hide);
        if (p.inTaskbar) assert(position && p.availableWidth>0 && p.availableHeight>0);
    }
    HWND app = FindWindowW(L"StatBar.Monitor.1",nullptr);
    RECT r{};
    if (app && GetWindowRect(app,&r)) {
        printf("Live bar: (%ld,%ld) %ldx%ld visible=%d\n",r.left,r.top,r.right-r.left,r.bottom-r.top,IsWindowVisible(app));
        printf("Paused: %d, samples received: %zu\n",GetPropW(app,L"StatBar.Paused")!=nullptr,
               reinterpret_cast<size_t>(GetPropW(app,L"StatBar.Samples")));
    }
}
}
int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    sessionTransitions();
    startClosing();
    placementStability();
    temperatureTests();
    formatting();
    settings();
    renderTests();
    layout();
    hardware();
    CoUninitialize();
    puts("Checks passed.");
}
