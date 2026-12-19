#include "metrics.h"
#include <winsock2.h>
#include "config.h"
#include "cpu_temperature.h"
#include "gpu_temperature.h"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <objbase.h>
#include <perflib.h>
#include <winioctl.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <optional>
#include <string_view>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ole32.lib")

namespace statbar {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

ULONGLONG ticks(FILETIME value) {
    return (ULONGLONG(value.dwHighDateTime) << 32) | value.dwLowDateTime;
}

struct CpuSampler {
    ULONGLONG idle = 0, total = 0;

    void read(Sample& sample) {
        FILETIME i, k, u;
        if (!GetSystemTimes(&i, &k, &u)) return;
        // Kernel time already includes idle time.
        auto nowIdle = ticks(i), nowTotal = ticks(k) + ticks(u);
        if (total && nowTotal > total && nowIdle >= idle) {
            const double busy = 1.0 - double(nowIdle - idle) / double(nowTotal - total);
            sample.cpu = std::clamp(busy * 100.0, 0.0, 100.0);
        }
        total = nowTotal;
        idle = nowIdle;
    }
};

// Track each device separately so unplugging a drive or changing interfaces
// cannot turn a lifetime byte count into a spike in the displayed rate.
struct Rates {
    ULONGLONG in = 0, out = 0;
    Clock::time_point stamp{};
    void update(ULONGLONG a, ULONGLONG b, Clock::time_point now, double& first, double& second) {
        if (stamp != Clock::time_point{} && now > stamp && a >= in && b >= out) {
            const double secs = std::chrono::duration<double>(now - stamp).count();
            if (std::isnan(first)) first = second = 0;
            first += double(a - in) / secs;
            second += double(b - out) / secs;
        }
        in = a;
        out = b;
        stamp = now;
    }
};

struct Interface {
    Adapter adapter;
    NET_LUID luid;
    bool physical, up;
};

std::vector<Interface> interfaces() {
    PMIB_IF_TABLE2 raw = nullptr;
    if (GetIfTable2(&raw) != NO_ERROR) return {};
    std::unique_ptr<MIB_IF_TABLE2, decltype(&FreeMibTable)> table(raw, FreeMibTable);
    std::vector<Interface> list;
    for (ULONG i = 0; i < table->NumEntries; i++) {
        const auto& row = table->Table[i];
        const auto flags = row.InterfaceAndOperStatusFlags;
        const bool up = row.OperStatus == IfOperStatusUp;
        if (flags.FilterInterface || row.Type == IF_TYPE_SOFTWARE_LOOPBACK ||
            (!up && !flags.HardwareInterface)) continue;
        // Windows WAN miniport placeholders look like always-up Ethernet links.
        if (!flags.HardwareInterface && row.Type == IF_TYPE_ETHERNET_CSMACD &&
            row.AccessType == NET_IF_ACCESS_POINT_TO_POINT) continue;
        wchar_t guid[40];
        if (!StringFromGUID2(row.InterfaceGuid, guid, ARRAYSIZE(guid))) continue;
        list.push_back({ {guid, row.Alias}, row.InterfaceLuid, flags.HardwareInterface != 0, up });
    }
    return list;
}

struct Network {
    struct Link { NET_LUID luid; Rates rates; };
    std::vector<Link> links;
    std::wstring selection;
    Clock::time_point refresh{};

    void discover(const std::wstring& id, Clock::time_point now) {
        auto list = interfaces();
        bool physical = std::any_of(list.begin(), list.end(), [](const Interface& i) {
            return i.up && i.physical;
        });
        std::vector<Link> next;
        for (const auto& i : list) {
            // Prefer physical links to avoid counting a VPN's traffic twice.
            if (id.empty() ? (!i.up || (physical && !i.physical)) :
                _wcsicmp(id.c_str(), i.adapter.id.c_str()) != 0) continue;
            Link link{i.luid, {}};
            for (const auto& old : links) {
                if (old.luid.Value == link.luid.Value) link.rates = old.rates;
            }
            next.push_back(link);
        }
        links.swap(next);
        selection = id;
        refresh = now + (links.empty() ? 2s : 15s);
    }

    void read(Sample& sample, const std::wstring& id, Clock::time_point now) {
        if (now >= refresh || selection != id) discover(id, now);
        for (auto& link : links) {
            MIB_IF_ROW2 row{};
            row.InterfaceLuid = link.luid;
            if (GetIfEntry2(&row) || row.OperStatus != IfOperStatusUp) {
                link.rates = {};
                if (id.empty()) refresh = now;
                continue;
            }
            link.rates.update(row.InOctets, row.OutOctets, now, sample.download, sample.upload);
        }
    }
};

struct Disks {
    struct Drive { std::wstring path; Rates rates; };
    std::vector<Drive> drives;
    Clock::time_point refresh{};

    void discover(Clock::time_point now) {
        refresh = now + 15s;
        std::vector<wchar_t> names(4096);
        while (!QueryDosDeviceW(nullptr, names.data(), static_cast<DWORD>(names.size()))) {
            if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || names.size() >= 65536) return;
            names.resize(2 * names.size());
        }
        std::vector<Drive> next;
        for (const wchar_t* p = names.data(); *p; p += wcslen(p) + 1) {
            constexpr std::wstring_view prefix = L"PhysicalDrive";
            if (_wcsnicmp(p, prefix.data(), prefix.size()) != 0) continue;
            const wchar_t* number = p + prefix.size();
            if (!*number || number[wcsspn(number, L"0123456789")]) continue;
            Drive drive{std::wstring(L"\\\\.\\") + p, {}};
            for (const auto& old : drives) {
                if (old.path == drive.path) drive.rates = old.rates;
            }
            next.push_back(std::move(drive));
        }
        drives.swap(next);
    }

    void read(Sample& sample, Clock::time_point now) {
        if (now >= refresh) discover(now);
        for (auto& drive : drives) {
            // No data access. Don't retain handles that could prevent USB ejection.
            HANDLE file = CreateFileW(drive.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE) {
                drive.rates = {};
                continue;
            }
            DISK_PERFORMANCE perf{};
            DWORD bytes = 0;
            BOOL ok = DeviceIoControl(file, IOCTL_DISK_PERFORMANCE, nullptr, 0, &perf,
                                      sizeof(perf), &bytes, nullptr);
            CloseHandle(file);
            if (ok && bytes >= sizeof(perf)) {
                drive.rates.update(perf.BytesRead.QuadPart, perf.BytesWritten.QuadPart, now,
                                   sample.diskRead, sample.diskWrite);
            }
        }
    }
};

// Query the GPU Engine PerfLib v2 provider directly. It returns one snapshot
// of raw running times without opening a PDH counter per process and engine.
struct GpuSampler {
    struct Reading { ULONG id; ULONGLONG time; };
    struct Engine { std::wstring_view key; ULONGLONG delta; };
    HANDLE query = nullptr;
    std::vector<BYTE> data;
    std::vector<Reading> previous, current;
    std::vector<Engine> engines;
    Clock::time_point retry{}, stamp{};
    unsigned smallSnapshots = 0;

    ~GpuSampler() { close(); }
    void close() {
        if (query) PerfCloseQueryHandle(query);
        query = nullptr;
        stamp = {};
        previous.clear();
    }

    // Return temporary peaks to the allocator, keeping the latest baseline.
    // Call only after consuming engine keys, which point into the byte buffer.
    void trim(size_t bytes) {
        engines.clear();
        engines.shrink_to_fit();
        data = std::vector<BYTE>(bytes);
        current.clear();
        current.shrink_to_fit();
        previous.shrink_to_fit();
        smallSnapshots = 0;
    }

    bool open() {
        // GPU Engine counter set, counter 1 = Running Time (100 ns).
        constexpr GUID gpuEngine{0x978c167d, 0x4764, 0x4d9c,
            {0x98, 0x24, 0x14, 0x74, 0x73, 0x51, 0xdc, 0x81}};
        struct { PERF_COUNTER_IDENTIFIER id; wchar_t name[4]; } spec{
            {gpuEngine, 0, sizeof(spec), 1, PERF_WILDCARD_COUNTER, 0, 0}, L"*"};
        if (PerfOpenQueryHandle(nullptr, &query) != ERROR_SUCCESS) return false;
        if (PerfAddCounters(query, &spec.id, sizeof(spec)) != ERROR_SUCCESS || spec.id.Status) {
            close();
            return false;
        }
        data.resize(128 * 1024);
        return true;
    }

    bool snapshot(DWORD& size) {
        auto rc = PerfQueryCounterData(query, reinterpret_cast<PERF_DATA_HEADER*>(data.data()),
                                       static_cast<DWORD>(data.size()), &size);
        if (rc == ERROR_NOT_ENOUGH_MEMORY && size && size <= 16 * 1024 * 1024) {
            data = std::vector<BYTE>(size + size / 4);
            rc = PerfQueryCounterData(query, reinterpret_cast<PERF_DATA_HEADER*>(data.data()),
                                      static_cast<DWORD>(data.size()), &size);
        }
        if (rc || size > data.size() || size < sizeof(PERF_DATA_HEADER) + sizeof(PERF_COUNTER_HEADER) +
                         sizeof(PERF_MULTI_INSTANCES)) return false;
        auto header = reinterpret_cast<const PERF_DATA_HEADER*>(data.data());
        auto counter = reinterpret_cast<const PERF_COUNTER_HEADER*>(header + 1);
        if (header->dwNumCounters != 1 || counter->dwStatus ||
            counter->dwType != PERF_MULTIPLE_INSTANCES) return false;
        auto list = reinterpret_cast<const PERF_MULTI_INSTANCES*>(counter + 1);
        auto p = reinterpret_cast<const BYTE*>(list + 1);
        const BYTE* end = data.data() + size;
        constexpr auto record = sizeof(PERF_INSTANCE_HEADER) + sizeof(PERF_COUNTER_DATA) + sizeof(ULONGLONG);
        if (list->dwInstances > size_t(end - p)/record) return false;
        current.resize(list->dwInstances);
        engines.clear();
        bool descending = true;
        for (DWORD i = 0; i < list->dwInstances; ++i) {
            if (size_t(end - p) < sizeof(PERF_INSTANCE_HEADER)) return false;
            auto instance = reinterpret_cast<const PERF_INSTANCE_HEADER*>(p);
            if (instance->Size < sizeof(*instance) || instance->Size > size_t(end - p)) return false;
            p += instance->Size;
            if (size_t(end - p) < sizeof(PERF_COUNTER_DATA)) return false;
            auto value = reinterpret_cast<const PERF_COUNTER_DATA*>(p);
            if (value->dwDataSize != sizeof(ULONGLONG) || value->dwSize < sizeof(*value) + sizeof(ULONGLONG)
                    || value->dwSize > size_t(end - p)) return false;
            p += value->dwSize;
            ULONGLONG time = *reinterpret_cast<const ULONGLONG*>(value + 1);
            ULONG id = instance->InstanceId;
            // PerfLib commonly returns descending IDs in stable positions.
            // Preserve zero baselines and fall back to ID lookup during churn.
            if (i && current[i-1].id < id) descending = false;
            current[i] = {id, time};
            if (!time) continue;
            auto old = i < previous.size() && previous[i].id == id ? previous.begin() + i :
                std::lower_bound(previous.begin(), previous.end(), id,
                    [](const Reading& r, ULONG key) { return r.id > key; });
            if (old == previous.end() || old->id != id || old->time >= time) continue;
            std::wstring_view name(reinterpret_cast<const wchar_t*>(instance + 1),
                                   (instance->Size - sizeof(*instance)) / sizeof(wchar_t));
            // Remove pid and engine type. Keep the adapter LUID, physical GPU and engine.
            auto start = name.find(L"_luid_"), stop = name.find(L"_engtype_");
            if (stop == name.npos || start >= stop) continue;
            auto key = name.substr(start, stop - start);
            auto engine = std::find_if(engines.begin(), engines.end(),
                [key](const Engine& e) { return e.key == key; });
            if (engine == engines.end()) engines.push_back({key, time - old->time});
            else engine->delta += time - old->time;
        }
        if (!descending) {
            auto higher = [](const Reading& a, const Reading& b) { return a.id > b.id; };
            if (std::is_sorted(current.rbegin(), current.rend(), higher)) std::reverse(current.begin(), current.end());
            else std::sort(current.begin(), current.end(), higher);
        }
        previous.swap(current);
        return !previous.empty();
    }

    void read(Sample& sample, Clock::time_point now) {
        if (now < retry) return;
        DWORD size = 0;
        if ((!query && !open()) || !snapshot(size)) {
            close();
            trim(0);
            retry = now + 10s;
            return;
        }
        if (stamp != Clock::time_point{} && now > stamp) {
            ULONGLONG busiest = 0;
            for (auto& e : engines) busiest = std::max(busiest, e.delta);
            const double seconds = std::chrono::duration<double>(now - stamp).count();
            sample.gpu = std::min(100.0, double(busiest) / (100000.0 * seconds));
        }
        stamp = now;
        // Avoid reallocating when a few GPU clients come and go.
        constexpr DWORD minimum = 16 * 1024;
        if (data.size() <= minimum || size >= data.size()/2) smallSnapshots = 0;
        else if (++smallSnapshots == 16) trim(std::max(minimum, size + size/4));
    }
};
} // namespace

struct Metrics::State {
    CpuSampler cpu;
    Network network;
    Disks disks;
    std::unique_ptr<GpuSampler> gpu;
    std::optional<cpu_sensor::Reader> cpuSensor;
    std::optional<GpuTemperature> gpuSensor;
};

Metrics::Metrics() : state(std::make_unique<State>()) {}
Metrics::~Metrics() = default;

Sample Metrics::read(const std::wstring& networkId, unsigned mask, unsigned temperatures) {
    Sample sample;
    const auto now = Clock::now();
    if (mask & Net) state->network.read(sample, networkId, now);
    else state->network = {};
    if (mask & Cpu) state->cpu.read(sample);
    else state->cpu = {};
    if (mask & Gpu) {
        if (!state->gpu) state->gpu = std::make_unique<GpuSampler>();
        state->gpu->read(sample, now);
    } else state->gpu.reset();
    if (mask & Disk) state->disks.read(sample, now);
    else state->disks = {};
    temperatures &= mask;
    if (temperatures&Cpu) {
        if (!state->cpuSensor) state->cpuSensor.emplace();
        sample.cpuTemperature=state->cpuSensor->read(sample.cpuZone);
    } else state->cpuSensor.reset();
    if (temperatures&Gpu) {
        if (!state->gpuSensor) state->gpuSensor.emplace();
        sample.gpuTemperature=state->gpuSensor->read();
    } else state->gpuSensor.reset();
    return sample;
}

std::vector<Adapter> Metrics::adapters() {
    std::vector<Adapter> result;
    for (auto& item : interfaces()) result.push_back(std::move(item.adapter));
    return result;
}

} // namespace statbar
