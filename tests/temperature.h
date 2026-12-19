#pragma once
#include "../src/cpu_temperature.h"
#include <perflib.h>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

inline void windowsTemperatureTests() {
    using statbar::cpu_sensor::windowsZone;
    struct Entry {
        PERF_INSTANCE_HEADER instance;
        wchar_t name[24];
        PERF_COUNTER_DATA value;
        DWORD raw, padding;
    };
    struct Snapshot {
        PERF_DATA_HEADER header;
        PERF_COUNTER_HEADER counter;
        PERF_MULTI_INSTANCES instances;
        Entry zones[3];
    } data{};
    data.header.dwNumCounters=1;
    data.counter.dwType=PERF_MULTIPLE_INSTANCES;
    data.instances.dwInstances=3;
    for (auto& item:data.zones) {
        item.instance.Size=offsetof(Entry,value);
        item.value.dwSize=sizeof(Entry)-offsetof(Entry,value);
        item.value.dwDataSize=sizeof(DWORD);
    }
    bool noCpuZone=false;
    auto read=[&]{return windowsZone(&data,sizeof(data),noCpuZone);};
    wcscpy_s(data.zones[0].name,L"\\_TZ.TZ00");
    data.zones[0].raw=3010;
    wcscpy_s(data.zones[1].name,L"\\_SB.CPU0.TZ01");
    data.zones[1].raw=3600;
    wcscpy_s(data.zones[2].name,L"\\_TZ.GPUZ");
    data.zones[2].raw=3450;
    assert(std::isnan(read()) && noCpuZone); // Generic, parent-only and GPU labels.
    wcscpy_s(data.zones[2].name,L"\\_TZ.CPUZ");
    assert(std::abs(read()-71.85)<.001 && !noCpuZone);
    wcscpy_s(data.zones[1].name,L"\\_TZ.CPU0");
    assert(std::abs(read()-86.85)<.001);
    data.zones[1].raw=0;
    data.zones[2].raw=9999;
    assert(std::isnan(read()) && !noCpuZone);
    data.zones[2].raw=3300;
    assert(std::isnan(windowsZone(&data,sizeof(data)-1,noCpuZone)) && !noCpuZone);
    data.zones[2].instance.Size=0xffffffff;
    assert(std::isnan(read()));
    puts("Windows CPU zone labels, decikelvin conversion and malformed data passed.");
}

inline void temperatureTests() {
    windowsTemperatureTests();
    using namespace statbar::cpu_sensor;
    // Construct the publishers' packed records without opening any mappings.
    auto put=[](auto& data,size_t offset,const auto& value) {
        assert(offset+sizeof(value)<=data.size());
        std::memcpy(data.data()+offset,&value,sizeof(value));
    };
    std::array<unsigned char,2686> core{};
    auto readCore=[&]{return coreTemp(core.data(),core.size());};
    assert(std::isnan(readCore()));
    put(core,1536,2u); // Cores per processor
    put(core,1540,2u); // Processors
    put(core,1544,52.f);
    put(core,1548,61.5f);
    put(core,1552,59.f);
    put(core,1556,999.f);
    assert(readCore()==61.5);
    put(core,1544,158.f);
    core[2684]=1; // Fahrenheit
    assert(std::abs(readCore()-70.)<.001);
    core[2684]=0;
    core[2685]=1; // Distance to the processor's TjMax
    put(core,1024,95u);
    put(core,1028,105u);
    put(core,1556,25.f);
    assert(readCore()==80.);
    assert(std::isnan(coreTemp(core.data(),core.size()-1)));
    put(core,1536,129u);
    assert(std::isnan(readCore()));

    // HWiNFO SM2 allows extra fields at the end of each record.
    constexpr unsigned sensor=48, sensorSize=272, first=sensor+sensorSize;
    constexpr unsigned readingSize=324, second=first+readingSize;
    constexpr std::int64_t now=1700000000;
    std::array<unsigned char,second+readingSize> sm{};
    auto readSm=[&]{return hwinfo(sm.data(),sm.size(),now);};
    put(sm,0,"HWiS");
    put(sm,4,2u);
    put(sm,12,now);
    put(sm,20,sensor);
    put(sm,24,sensorSize);
    put(sm,28,1u);
    put(sm,32,first);
    put(sm,36,readingSize);
    put(sm,40,2u);
    put(sm,sensor+8,"CPU [#0]: Test CPU");
    put(sm,first,1u); // Temperature, sensor index 0
    put(sm,first+12,"CPU (Tctl/Tdie)");
    put(sm,first+268,"\xb0" "C");
    put(sm,first+284,64.5);
    put(sm,second,1u);
    put(sm,second+12,"CPU Package");
    put(sm,second+268,"\xb0" "F");
    put(sm,second+284,122.);
    assert(std::abs(readSm()-50.)<.001); // Prefer package even if die is hotter.
    put(sm,second+4,1u); // Out-of-range sensor index
    assert(readSm()==64.5);
    put(sm,first+12,"CPU Die (average)");
    assert(readSm()==64.5);
    put(sm,first+12,"Motherboard");
    assert(std::isnan(readSm()));
    put(sm,first+12,"CPU Package");
    put(sm,sensor+8,"GPU [#0]");
    assert(std::isnan(readSm()));
    put(sm,sensor+8,"CPU [#0]");
    assert(readSm()==64.5);
    assert(std::isnan(hwinfo(sm.data(),sm.size(),now+61)));
    assert(std::isnan(hwinfo(sm.data(),sm.size()-1,now)));
    put(sm,32,0xffffffffu);
    assert(std::isnan(readSm()));
    puts("Core Temp and HWiNFO decoding passed.");
}
