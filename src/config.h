#pragma once
#include <string>
#include <windows.h>

namespace statbar {

enum : unsigned { Net = 1, Cpu = 2, Gpu = 4, Disk = 8, All = 15 };
enum class Position { Corner, Auto, Custom, Weather };
enum class Theme { System, Light, Dark };

struct Config {
    unsigned mask = All;
    unsigned temperatures = 0; // Optional readings on the CPU and GPU chips.
    void toggleTemperature(unsigned chip) {
        temperatures ^= chip;
        mask |= temperatures;
    }
    int seconds = 2;
    int scale = 100;
    Theme theme = Theme::System;
    Position position = Position::Weather;
    int x = 0, y = 0;  // Primary work area, in logical pixels.
    bool bits = false, passThrough = false, hideFullscreen = false;
    bool english = PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_CHINESE;
    const wchar_t* tr(const wchar_t* zh,const wchar_t* en) const { return english ? en : zh; }
    std::wstring adapter;
    static Config load(const std::wstring& path);
    bool save(const std::wstring& path) const;
};

struct Rate {
    std::wstring number, unit;
};
Rate formatRate(double bytes, bool bits);
std::wstring percent(double value);
std::wstring settingsPath();
bool startupEnabled();
bool setStartup(bool enabled);
bool useDark(Theme theme);

} // namespace statbar
