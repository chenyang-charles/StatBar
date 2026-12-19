#pragma once
#include <cstddef>
#include <cstdint>

namespace statbar::cpu_sensor {
// Read-only decoders. Invalid or unavailable readings return NaN.
double coreTemp(const void* data, size_t bytes);
double hwinfo(const void* data, size_t bytes, std::int64_t now);
double read();
} // namespace statbar::cpu_sensor
