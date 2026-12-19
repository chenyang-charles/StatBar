#pragma once
#include <cstddef>
#include <cstdint>

namespace statbar::cpu_sensor {
// Read-only decoders. Invalid or unavailable readings return NaN.
double coreTemp(const void* data, size_t bytes);
double hwinfo(const void* data, size_t bytes, std::int64_t now);
double windowsZone(const void* data, size_t bytes, bool& noCpuZone);

// Owned by the worker only while CPU temperature is enabled.
class Reader {
public:
    Reader() = default;
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    ~Reader();
    double read(bool& isZone);

private:
    void* query = nullptr;
    std::uint64_t checkSharedAt = 0, checkZoneAt = 0;
    void close();
};
} // namespace statbar::cpu_sensor
