#include "cpu_temperature.h"
#include <windows.h>
#include <perflib.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <limits>
#include <string_view>

namespace statbar::cpu_sensor {
namespace {
constexpr double Missing=std::numeric_limits<double>::quiet_NaN();
constexpr size_t CoreBytes=2686;

// Published binary interfaces have different alignment rules. Read only
// the fields needed here, including unaligned doubles in the SM2 records.
template<class T> T field(const unsigned char* data,size_t offset) {
    T value;
    std::memcpy(&value,data+offset,sizeof(value));
    return value;
}
void hottest(double& result,double value) {
    if (value>0 && value<=150 && (!std::isfinite(result) || value>result)) result=value;
}
std::string_view label(const unsigned char* p,size_t length) {
    auto s=reinterpret_cast<const char*>(p);
    return {s,strnlen_s(s,length)};
}
bool table(size_t bytes,size_t start,size_t stride,size_t count,size_t minimum) {
    return start>=44 && start<=bytes && stride>=minimum && count<=(bytes-start)/stride;
}

// Do not keep mappings alive after the publisher exits. The OS closes the
// object when its last view and handle are gone.
double mapped(const wchar_t* name,bool core) {
    HANDLE file=OpenFileMappingW(FILE_MAP_READ,FALSE,name);
    if (!file) return Missing;
    auto view=MapViewOfFile(file,FILE_MAP_READ,0,0,core?CoreBytes:0);
    double result=Missing;
    if (view) {
        if (core) result=coreTemp(view,CoreBytes);
        else {
            MEMORY_BASIC_INFORMATION info{};
            if (VirtualQuery(view,&info,sizeof(info)) && info.State==MEM_COMMIT)
                result=hwinfo(view,info.RegionSize,std::time(nullptr));
        }
        UnmapViewOfFile(view);
    }
    CloseHandle(file);
    return result;
}
}

// Core Temp's original and extended shared areas use the same prefix.
// https://www.alcpu.com/CoreTemp/developers.html
double coreTemp(const void* data,size_t bytes) {
    if (!data || bytes<CoreBytes) return Missing;
    auto p=static_cast<const unsigned char*>(data);
    auto cores=field<unsigned>(p,1536), cpus=field<unsigned>(p,1540);
    if (!cpus || cpus>128 || !cores || cores>256/cpus || p[2684]>1 || p[2685]>1) return Missing;
    const bool fahrenheit=p[2684]!=0, distance=p[2685]!=0;
    double result=Missing;
    for (unsigned i=0;i<cores*cpus;++i) {
        double t=field<float>(p,1544+4*i);
        if (!std::isfinite(t) || t<0) continue;
        if (distance) {
            unsigned limit=field<unsigned>(p,1024+4*(i/cores));
            if (!limit) continue;
            t=limit-t;
        }
        hottest(result,fahrenheit?(t-32.)/1.8:t);
    }
    return result;
}

// HWiNFO Shared Memory Interface v2. Use the publisher's record strides
// and original English labels, independent of localized and renamed fields.
// https://www.hwinfo.com/forum/threads/shared-memory-interface-v2.1032/
double hwinfo(const void* data,size_t bytes,std::int64_t now) {
    if (!data || bytes<44) return Missing;
    auto p=static_cast<const unsigned char*>(data);
    if (std::memcmp(p,"HWiS",4)!=0) return Missing;
    auto stamp=field<std::int64_t>(p,12);
    if (stamp<=0 || stamp<now-60 || stamp>now+5) return Missing;
    auto sensors=field<unsigned>(p,20), ss=field<unsigned>(p,24), ns=field<unsigned>(p,28);
    auto readings=field<unsigned>(p,32), rs=field<unsigned>(p,36), nr=field<unsigned>(p,40);
    if (!table(bytes,sensors,ss,ns,136) || !table(bytes,readings,rs,nr,292) ||
        ns>4096 || nr>32768) return Missing;
    double package=Missing,die=Missing;
    for (size_t i=0;i<nr;++i) {
        auto entry=p+readings+i*rs;
        if (field<unsigned>(entry,0)!=1) continue;
        size_t index=field<unsigned>(entry,4);
        if (index>=ns) continue;
        auto device=label(p+sensors+index*ss+8,128);
        if (device.substr(0,6)!="CPU [#") continue;
        auto name=label(entry+12,128);
        if (name!="CPU Package" && name!="CPU (Tctl/Tdie)" && name!="CPU Die (average)") continue;
        auto unit=label(entry+268,16);
        if (unit.empty() || (unit.back()!='C' && unit.back()!='F')) continue;
        double value=field<double>(entry,284);
        hottest(name=="CPU Package"?package:die,unit.back()=='F'?(value-32.)/1.8:value);
    }
    return std::isfinite(package)?package:die;
}

namespace {
double sharedReading(bool& busy) {
    double value=mapped(L"CoreTempMappingObjectEx",true);
    if (!std::isfinite(value)) value=mapped(L"CoreTempMappingObject",true);
    if (std::isfinite(value)) return value;

    HANDLE mutex=OpenMutexW(SYNCHRONIZE,FALSE,L"Global\\HWiNFO_SM2_MUTEX");
    if (!mutex) return Missing;
    DWORD wait=WaitForSingleObject(mutex,5);
    busy=wait==WAIT_TIMEOUT;
    if (wait==WAIT_OBJECT_0 || wait==WAIT_ABANDONED) {
        if (wait==WAIT_OBJECT_0) value=mapped(L"Global\\HWiNFO_SENS_SM2",false);
        ReleaseMutex(mutex);
    }
    CloseHandle(mutex);
    return value;
}

bool cpuLabel(std::wstring_view name) {
    // ACPI names are platform-specific. Only accept an explicit CPU label
    // on the zone itself. A path through a CPU device is not enough.
    const auto dot=name.find_last_of(L".\\");
    if (dot!=name.npos) name.remove_prefix(dot+1);
    return name==L"CPU" || name==L"CPU_" || name==L"CPUZ" || name==L"TCPU" || name==L"CPUT" ||
           (name.size()==4 && name.substr(0,3)==L"CPU" && name[3]>=L'0' && name[3]<=L'9');
}

HANDLE openZone() {
    // Windows Thermal Zone Information, counter 3 = High Precision
    // Temperature (tenths of a kelvin). The ID is language independent.
    constexpr GUID thermal{0x52bc5412,0xdac2,0x449c,{0x8b,0xc2,0x96,0x44,0x38,0x88,0xfe,0x6b}};
    struct { PERF_COUNTER_IDENTIFIER id; wchar_t name[4]; } spec{
        {thermal,0,sizeof(spec),3,PERF_WILDCARD_COUNTER,0,0},L"*"};
    HANDLE query=nullptr;
    if (PerfOpenQueryHandle(nullptr,&query)) return nullptr;
    if (!PerfAddCounters(query,&spec.id,sizeof(spec)) && !spec.id.Status) return query;
    PerfCloseQueryHandle(query);
    return nullptr;
}
}

double windowsZone(const void* data,size_t bytes,bool& noCpuZone) {
    noCpuZone=false;
    constexpr size_t head=sizeof(PERF_DATA_HEADER)+sizeof(PERF_COUNTER_HEADER);
    if (!data || bytes<head+sizeof(PERF_MULTI_INSTANCES)) return Missing;
    auto p=static_cast<const unsigned char*>(data);
    auto header=field<PERF_DATA_HEADER>(p,0);
    auto counter=field<PERF_COUNTER_HEADER>(p,sizeof(header));
    if (header.dwNumCounters!=1 || counter.dwStatus || counter.dwType!=PERF_MULTIPLE_INSTANCES)
        return Missing;
    auto list=field<PERF_MULTI_INSTANCES>(p,head);
    size_t pos=head+sizeof(list);
    double result=Missing;
    bool matched=false;
    for (DWORD i=0;i<list.dwInstances;++i) {
        if (bytes-pos<sizeof(PERF_INSTANCE_HEADER)) return Missing;
        auto instance=field<PERF_INSTANCE_HEADER>(p,pos);
        if (instance.Size<sizeof(instance)+sizeof(wchar_t) || instance.Size>bytes-pos ||
            instance.Size%sizeof(wchar_t)) return Missing;
        auto text=reinterpret_cast<const wchar_t*>(p+pos+sizeof(instance));
        size_t limit=(instance.Size-sizeof(instance))/sizeof(wchar_t);
        size_t length=wcsnlen_s(text,limit);
        if (length==limit) return Missing;
        pos+=instance.Size;
        if (bytes-pos<sizeof(PERF_COUNTER_DATA)) return Missing;
        auto value=field<PERF_COUNTER_DATA>(p,pos);
        if (value.dwDataSize!=sizeof(DWORD) || value.dwSize<sizeof(value)+sizeof(DWORD) ||
            value.dwSize>bytes-pos || value.dwSize%sizeof(wchar_t)) return Missing;
        if (cpuLabel({text,length})) {
            matched=true;
            hottest(result,field<DWORD>(p,pos+sizeof(value))*.1-273.15);
        }
        pos+=value.dwSize;
    }
    noCpuZone=list.dwInstances!=0 && !matched;
    return result;
}

Reader::~Reader() { close(); }
void Reader::close() {
    if (query) PerfCloseQueryHandle(query);
    query=nullptr;
}

double Reader::read(bool& isZone) {
    isZone=false;
    const auto now=GetTickCount64();
    // Prefer real core/package sensors. Don't reopen three absent objects on
    // every tick, and don't treat a busy publisher as a missing one.
    if (now>=checkSharedAt) {
        bool busy=false;
        double t=sharedReading(busy);
        if (std::isfinite(t)) {
            close();
            return t;
        }
        if (!busy) checkSharedAt=now+30000;
    }
    if (now<checkZoneAt) return Missing;
    if (!query) query=openZone();
    alignas(PERF_DATA_HEADER) BYTE data[4096];
    DWORD size=0;
    bool noCpuZone=false;
    if (query && !PerfQueryCounterData(query,reinterpret_cast<PERF_DATA_HEADER*>(data),
                                       sizeof(data),&size) && size<=sizeof(data)) {
        double t=windowsZone(data,size,noCpuZone);
        if (std::isfinite(t)) {
            isZone=true;
            return t;
        }
    }
    close();
    // Firmware zone names are fixed. Recheck a confirmed absence only on
    // resume or re-enabling, but allow transient counter errors to recover.
    checkZoneAt=noCpuZone ? UINT64_MAX : now+30000;
    return Missing;
}
} // namespace statbar::cpu_sensor
