#pragma once
#include <windows.h>

namespace statbar {

enum class TaskbarState { Unavailable, Docked, Hidden };

// A one-pixel discrepancy at a scaled monitor edge is not auto-hide.
inline TaskbarState taskbarState(const RECT& monitor, const RECT& bar, bool visible) {
    if (IsRectEmpty(&bar) || bar.left < monitor.left-1 || bar.left > monitor.left+1 ||
        bar.right < monitor.right-1 || bar.right > monitor.right+1 ||
        bar.top <= monitor.top+(monitor.bottom-monitor.top)/2 || bar.bottom < monitor.bottom-1)
        return TaskbarState::Unavailable;
    if (!visible || bar.bottom > monitor.bottom+1 || bar.bottom-bar.top <= 2 || bar.top >= monitor.bottom-2)
        return TaskbarState::Hidden;
    return TaskbarState::Docked;
}

struct PlacementResult {
    int x, y;
    bool inTaskbar, hide;
    int availableWidth = 0, availableHeight = 0;
    bool weatherSide = false;
    unsigned retryMs = 0; // One-shot layout check, independent of sampling.
};

// Physical pixels on the primary monitor. Call on a DPI-aware MTA worker.
// When docked, x/y position the requested size clamped to the available slot.
PlacementResult findPlacement(int width, int height, bool preferTaskbar, bool weatherSide = false);
// Call on the same worker after a pause or a shell layout notification.
void invalidatePlacement();

namespace placement {
struct Geometry {
    HWND taskbar{};
    RECT monitor{}, bar{}, tray{}, apps{};
    UINT dpi{};
    bool preferWeather{};
    HWND bridge{};
    bool operator==(const Geometry& other) const;
};
struct Gaps {
    RECT left{}, right{};
    bool measured = false, blocked = false;
};
// Measured in physical pixels. Only the placement worker owns this cache.
struct Cache {
    Geometry geometry{};
    RECT slot{}, proposed{};
    bool weather = false, missing = false;
    ULONGLONG next = 0, retryUntil = 0, settleAfter = 0;
    void update(const Geometry& layout, const Gaps& gaps, ULONGLONG now);
    unsigned retryMs(ULONGLONG now) const;
};
} // namespace placement

} // namespace statbar
