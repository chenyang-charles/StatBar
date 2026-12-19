#pragma once

#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace statbar {

// Percent for CPU/GPU, bytes per second for both pairs of rates.
// A missing sample (including warm-up) is distinct from a measured zero.
struct Sample {
    static constexpr double missing = std::numeric_limits<double>::quiet_NaN();
    double cpu = missing, gpu = missing;
    double download = missing, upload = missing;
    double diskRead = missing, diskWrite = missing;
    double cpuTemperature = missing, gpuTemperature = missing; // Celsius
    bool cpuZone = false; // Firmware zone, distinct from a core or package sensor.
};

struct Adapter {
    std::wstring id, name;
};

class Metrics {
public:
    Metrics();
    ~Metrics();
    // Called from one worker thread. Mask bits: network 1, CPU 2, GPU 4, disk 8.
    Sample read(const std::wstring& networkId, unsigned mask, unsigned temperatures=0);
    static std::vector<Adapter> adapters();

private:
    struct State;
    std::unique_ptr<State> state;
};

} // namespace statbar
