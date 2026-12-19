#pragma once

namespace statbar {

// Owned by the sampling thread. No driver calls until the first read.
class GpuTemperature {
public:
    GpuTemperature() = default;
    GpuTemperature(const GpuTemperature&) = delete;
    GpuTemperature& operator=(const GpuTemperature&) = delete;
    ~GpuTemperature();
    double read(); // Degrees Celsius, or NaN if the driver has no reading.

private:
    unsigned adapter = 0;
    unsigned long long retryAt = 0;
};

} // namespace statbar
