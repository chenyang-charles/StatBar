#include "config.h"
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <cwchar>

namespace statbar {
namespace {
constexpr wchar_t Section[] = L"StatBar";
constexpr wchar_t RunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RunName[] = L"StatBar";
std::wstring command() {
    wchar_t path[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, path, MAX_PATH) >= MAX_PATH || !*path) return {};
    return L"\"" + std::wstring(path) + L"\" --startup";
}
}
std::wstring settingsPath() {
    wchar_t folder[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, folder))) return {};
    auto dir = std::wstring(folder) + L"\\StatBar";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\settings.ini";
}
Config Config::load(const std::wstring& path) {
    Config c;
    if (path.empty()) return c;
    auto get = [&](const wchar_t* key, int fallback) {
        return static_cast<int>(GetPrivateProfileIntW(Section, key, fallback, path.c_str()));
    };
    int mask = get(L"Metrics", All);
    if (mask >= 1 && mask <= All) c.mask = mask;
    if ((c.mask&Cpu) && get(L"CpuTemperature",0)==1) c.temperatures |= Cpu;
    if ((c.mask&Gpu) && get(L"GpuTemperature",0)==1) c.temperatures |= Gpu;
    int seconds = get(L"Interval", c.seconds);
    if (seconds == 1 || seconds == 2 || seconds == 5 || seconds == 10) c.seconds = seconds;
    int scale = get(L"Scale", c.scale);
    if (scale == 90 || scale == 100 || scale == 120) c.scale = scale;
    c.theme = Theme(std::clamp(get(L"Theme", 0), 0, 2));
    c.position = Position(std::clamp(get(L"Position", int(c.position)), 0, 3));
    c.x = std::clamp(get(L"X", 0), 0, 65535);
    c.y = std::clamp(get(L"Y", 0), 0, 65535);
    c.bits = get(L"Bits", 0) == 1;
    c.passThrough = get(L"PassThrough", 0) == 1;
    c.hideFullscreen = get(L"HideFullscreen", c.hideFullscreen) != 0;
    // Earlier builds only had Chinese UI. Keep that choice on upgrade.
    c.english = get(L"English",get(L"Metrics",0) ? 0 : int(c.english))!=0;
    wchar_t id[128]{};
    GetPrivateProfileStringW(Section, L"Adapter", L"", id, ARRAYSIZE(id), path.c_str());
    c.adapter = id;
    return c;
}
bool Config::save(const std::wstring& path) const {
    if (path.empty()) return false;
    wchar_t data[1024]{};
    int len = swprintf_s(data,
        L"Metrics=%u|Interval=%d|Scale=%d|Theme=%d|Position=%d|X=%d|Y=%d|"
        L"Bits=%d|PassThrough=%d|HideFullscreen=%d|English=%d|Adapter=%s|"
        L"CpuTemperature=%d|GpuTemperature=%d|",
        mask, seconds, scale, int(theme), int(position), x, y, bits, passThrough,
        hideFullscreen, english, adapter.c_str(), bool(temperatures&Cpu), bool(temperatures&Gpu));
    if (len <= 0) return false;
    std::replace(data, data + len, L'|', L'\0');
    return WritePrivateProfileSectionW(Section, data, path.c_str()) != FALSE;
}

bool useDark(Theme theme) {
    if (theme != Theme::System) return theme == Theme::Dark;
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return !light;
}
bool startupEnabled() {
    wchar_t val[MAX_PATH + 32]{};
    DWORD size = sizeof(val);
    return RegGetValueW(HKEY_CURRENT_USER, RunKey, RunName, RRF_RT_REG_SZ, nullptr,
                        val, &size) == ERROR_SUCCESS && command() == val;
}
bool setStartup(bool enabled) {
    if (!enabled) return !startupEnabled() ||
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RunKey, RunName) == ERROR_SUCCESS;
    auto cmd = command();
    return !cmd.empty() && RegSetKeyValueW(HKEY_CURRENT_USER, RunKey, RunName,
        REG_SZ, cmd.c_str(), DWORD((cmd.size()+1)*sizeof(wchar_t))) == ERROR_SUCCESS;
}

Rate formatRate(double bytes, bool bits) {
    if (!std::isfinite(bytes) || bytes < 0) return {L"—", L""};
    // Use decimal SI prefixes and promote rounded values such as 999.9 KB.
    static const wchar_t* units[][5] = {
        {L"B/s", L"KB/s", L"MB/s", L"GB/s", L"TB/s"},
        {L"b/s", L"Kb/s", L"Mb/s", L"Gb/s", L"Tb/s"}
    };
    int index = 0;
    double v = bits ? bytes * 8 : bytes;
    while (v >= 999.5 && index < 4) { v /= 1000; ++index; }
    wchar_t value[32]{};
    swprintf_s(value, index && v < 99.95 ? L"%.1f" : L"%.0f", std::min(999., v));
    return {value, units[bits][index]};
}
std::wstring percent(double value) {
    if (!std::isfinite(value) || value < 0) return L"—";
    return std::to_wstring(std::lround(std::min(100., value))) + L"%";
}
} // namespace statbar
