#pragma once
#include "config.h"
#include "metrics.h"
#include <array>
#include <deque>
#include <memory>
#include <vector>

namespace statbar {

enum Action {
    None, Close, Settings, Details, Quit, Reset,
    Network, Processor, GraphicsCard, Storage,
    OneSecond, TwoSeconds, FiveSeconds, TenSeconds,
    Small, Normal, Large, System, Light, Dark, Corner, Taskbar, Weather, Custom,
    Bytes, Bits, Interface, Startup, ClickThrough, Fullscreen, TaskbarOptions, Language
};
struct Hit { Action action; RECT box; };
struct Ui {
    Config config;
    std::deque<Sample> samples;
    std::vector<Hit> hits;
    bool dark = false, settings = false, startup = false, inTaskbar = false;
    std::wstring adapterName;
    Action hover = None, focus = None;
    int barWidth() const;
    int panelHeight() const;
    Action hit(int x, int y) const;
};
constexpr int BarHeight = 42;
constexpr int PanelWidth = 342;
constexpr size_t HistorySize = 60;

// Reuse the small backing DIB. The larger popup buffer lives only while open.
class Surface {
public:
    Surface();
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    ~Surface();
    void clear();
    void showInTaskbar(HWND taskbar, POINT position);
    void draw(HWND window, int x, int y, float scale, Ui& ui, bool panel, bool force = false,
              int compactWidth = 0, bool docked = false);
private:
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ previous = nullptr;
    void* pixels = nullptr;
    int width = 0, height = 0;
    HWND mirror = nullptr, rejectedParent = nullptr;
    bool mirrorDirty = false;
    void releaseBuffer();
    void removeMirror();
    bool present(HWND window, POINT* dest) const;
    struct Cache;
    std::unique_ptr<Cache> cache;
    bool resize(int w, int h);
};

} // namespace statbar
