#pragma once
#include "metrics.h"
#include "placement.h"
#include "config.h"
#include <mutex>
#include <thread>

namespace statbar {
constexpr UINT Updated = WM_APP + 10;
struct Frame {
    PlacementResult placement{};
    Sample sample;
    bool sampled = false, discontinuity = false;
};

class Worker {
public:
    ~Worker();
    void start(HWND target);
    void configure(const Config& config, int width, int height, bool paused);
    void requestSample();
    void requestLayout(bool remeasure=false);
    bool take(Frame& frame);
private:
    void run();
    struct Request {
        Config config;
        int width = 0, height = 0;
        unsigned generation = 0;
        bool paused = true;
    } request;
    std::mutex lock;
    HWND window{};
    HANDLE signal = CreateEventW(nullptr,FALSE,FALSE,nullptr);
    std::thread thread;
    bool stop = false, ready = false, sampleRequested = false, resetRequested = false;
    bool remeasureRequested = false;
    Frame latest;
};
} // namespace statbar
