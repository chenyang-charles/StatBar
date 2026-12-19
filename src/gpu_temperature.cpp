#include "gpu_temperature.h"
#include <windows.h>
#include <winternl.h>
#include <d3dkmthk.h>
#include <limits>
#include <utility>
#include <vector>

#pragma comment(lib, "gdi32.lib")

namespace statbar {
namespace {
template<class T>
bool query(D3DKMT_HANDLE adapter, KMTQUERYADAPTERINFOTYPE type, T& data) {
    D3DKMT_QUERYADAPTERINFO info{};
    info.hAdapter = adapter;
    info.Type = type;
    info.pPrivateDriverData = &data;
    info.PrivateDriverDataSize = sizeof(data);
    return D3DKMTQueryAdapterInfo(&info) == 0;
}

void closeAdapter(D3DKMT_HANDLE adapter) {
    if (!adapter) return;
    D3DKMT_CLOSEADAPTER info{adapter};
    (void)D3DKMTCloseAdapter(&info);
}

ULONG temperature(D3DKMT_HANDLE adapter) {
    // The main sensor on physical adapter 0 reports tenths of a degree.
    // Unsupported drivers can return success with zeroed performance data.
    D3DKMT_ADAPTER_PERFDATA data{};
    if (!query(adapter,KMTQAITYPE_ADAPTERPERFDATA,data) || data.Temperature>1500) return 0;
    return data.Temperature;
}

ULONG discover(D3DKMT_HANDLE& selected) {
    D3DKMT_ENUMADAPTERS2 list{};
    if (D3DKMTEnumAdapters2(&list) || !list.NumAdapters) return 0;
    std::vector<D3DKMT_ADAPTERINFO> adapters(list.NumAdapters);
    list.pAdapters = adapters.data();
    if (D3DKMTEnumAdapters2(&list)) return 0;

    // Enumeration opens every adapter. Keep only the best working sensor,
    // preferring discrete GPUs and then the most dedicated video memory.
    ULONG result = 0;
    std::pair<bool,ULONGLONG> best{};
    for (ULONG i=0; i<list.NumAdapters; ++i) {
        auto handle = adapters[i].hAdapter;
        D3DKMT_ADAPTERTYPE type{};
        if (!query(handle,KMTQAITYPE_ADAPTERTYPE,type) || !type.RenderSupported || type.SoftwareDevice) {
            closeAdapter(handle);
            continue;
        }
        D3DKMT_SEGMENTSIZEINFO sizes{};
        query(handle,KMTQAITYPE_GETSEGMENTSIZE,sizes);
        const auto rank = std::make_pair(type.HybridDiscrete!=0,sizes.DedicatedVideoMemorySize);
        const auto value = (!selected || rank>best) ? temperature(handle) : 0;
        if (value) {
            std::swap(selected,handle);
            best = rank;
            result = value;
        }
        closeAdapter(handle);
    }
    return result;
}
} // namespace

GpuTemperature::~GpuTemperature() {
    closeAdapter(adapter);
}

double GpuTemperature::read() {
    if (adapter) {
        if (auto value=temperature(adapter)) return value/10.0;
        // The adapter can disappear after a driver reset or hot unplug.
        closeAdapter(adapter);
        adapter = 0;
    }
    const auto now = GetTickCount64();
    if (now>=retryAt) {
        if (auto value=discover(adapter)) return value/10.0;
        retryAt = now+30000;
    }
    return std::numeric_limits<double>::quiet_NaN();
}
} // namespace statbar
