#include "worker.h"
#include <objbase.h>
#include <algorithm>
#include <memory>
#include <utility>

namespace statbar {
Worker::~Worker() {
    if (thread.joinable()) {
        {
            std::lock_guard guard(lock);
            stop = true;
        }
        SetEvent(signal);
        thread.join();
    }
    CloseHandle(signal);
}
void Worker::configure(const Config& cfg, int width, int height, bool paused) {
    std::lock_guard guard(lock);
    // Theme and work-area notifications often arrive in bursts. A layout
    // refresh with identical worker inputs must not discard an in-flight sample.
    bool sameMetrics=request.config.mask==cfg.mask && request.config.temperatures==cfg.temperatures &&
                     request.config.adapter==cfg.adapter &&
                     request.config.seconds==cfg.seconds;
    if (!paused && !request.paused && sameMetrics && request.config.position==cfg.position &&
        request.width==width && request.height==height) {
        SetEvent(signal);
        return;
    }
    // Even if hide + resume happen before the worker gets scheduled, discard
    // the old counter baselines instead of averaging across the hidden period.
    resetRequested |= paused;
    sampleRequested = !paused && (request.paused || !sameMetrics || sampleRequested);
    request = {cfg,width,height,request.generation+1,paused};
    ready = false;
    SetEvent(signal);
}
void Worker::requestLayout(bool remeasure) {
    std::lock_guard guard(lock);
    if (request.paused) return;
    remeasureRequested |= remeasure;
    SetEvent(signal);
}
void Worker::requestSample() {
    std::lock_guard guard(lock);
    if (request.paused || sampleRequested) return;
    sampleRequested = true;
    SetEvent(signal);
}
void Worker::start(HWND target) {
    window = target;
    thread = std::thread([this]{run();});
}
bool Worker::take(Frame& frame) {
    std::lock_guard guard(lock);
    if (!ready) return false;
    frame = latest;
    ready = false;
    return true;
}

void Worker::run() {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    THREAD_POWER_THROTTLING_STATE policy{THREAD_POWER_THROTTLING_CURRENT_VERSION,
        THREAD_POWER_THROTTLING_EXECUTION_SPEED,THREAD_POWER_THROTTLING_EXECUTION_SPEED};
    SetThreadInformation(GetCurrentThread(),ThreadPowerThrottling,&policy,sizeof(policy));
    std::unique_ptr<Metrics> metrics;
    bool com = false;
    bool deferredSample = false;
    Request current;
    ULONGLONG lastSample = 0;
    while (WaitForSingleObject(signal,INFINITE)==WAIT_OBJECT_0) {
        bool sample, reset, remeasure;
        {
            std::lock_guard guard(lock);
            if (stop) break;
            if (current.generation!=request.generation) current=request;
            sample=std::exchange(sampleRequested,false);
            reset=std::exchange(resetRequested,false);
            remeasure=std::exchange(remeasureRequested,false);
        }
        const auto& cfg = current.config;
        if (reset || remeasure) invalidatePlacement();
        if (reset || current.paused) {
            deferredSample=false;
            metrics.reset();
            if (com) { CoUninitialize(); com=false; }
            lastSample=0;
            if (current.paused) continue;
        }
        const bool automatic = cfg.position==Position::Auto || cfg.position==Position::Weather;
        if (automatic && !com) com=SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
        if (!automatic && com) { CoUninitialize(); com=false; }
        Frame frame;
        frame.placement=findPlacement(current.width,current.height,automatic && com,cfg.position==Position::Weather);
        {
            std::lock_guard guard(lock);
            if (stop) break;
            if (request.generation!=current.generation) continue;
        }
        // If the taskbar changed during UIA measurement, deliver this tick
        // on the next layout attempt. Never spin or sample while paused.
        deferredSample |= sample;
        if (!frame.placement.hide && (deferredSample || !metrics)) {
            deferredSample=false;
            const auto now=GetTickCount64();
            if (!metrics || now-lastSample > cfg.seconds*1000ULL+5000) {
                metrics=std::make_unique<Metrics>();
                frame.discontinuity=true;
            }
            frame.sample=metrics->read(cfg.adapter,cfg.mask,cfg.temperatures);
            frame.sampled=true;
            lastSample=now;
        }
        std::lock_guard guard(lock);
        if (request.generation!=current.generation || stop) continue;
        if (!ready || frame.sampled) latest=frame;
        else latest.placement=frame.placement;
        if (!ready) ready=PostMessageW(window,Updated,0,0)!=FALSE;
    }
    metrics.reset();
    if (com) CoUninitialize();
}
} // namespace statbar
