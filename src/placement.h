#pragma once

namespace statbar {

struct PlacementResult {
    int x, y;
    bool inTaskbar, hide;
    int availableWidth = 0, availableHeight = 0;
    bool weatherSide = false;
};

// Physical pixels on the primary monitor. Call on a DPI-aware MTA worker.
// When docked, x/y position the requested size clamped to the available slot.
PlacementResult findPlacement(int width, int height, bool preferTaskbar, bool weatherSide = false);

} // namespace statbar
