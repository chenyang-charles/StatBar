#pragma once
#include "../src/placement.h"
#include <cassert>
#include <cstdio>

inline void placementStability() {
    using namespace statbar;
    const RECT monitor{0,0,1920,1080}, bar{0,1032,1920,1080};
    assert(taskbarState(monitor,bar,true)==TaskbarState::Docked);
    assert(taskbarState(monitor,{-1,1032,1919,1081},true)==TaskbarState::Docked);
    assert(taskbarState(monitor,{0,1032,1920,1079},true)==TaskbarState::Docked);
    assert(taskbarState(monitor,bar,false)==TaskbarState::Hidden);
    assert(taskbarState(monitor,{0,1078,1920,1080},true)==TaskbarState::Hidden);
    assert(taskbarState(monitor,{0,1078,1920,1126},true)==TaskbarState::Hidden);
    assert(taskbarState(monitor,{0,0,48,1080},true)==TaskbarState::Unavailable);

    placement::Geometry g{HWND_TOPMOST,monitor,bar,{1650,1032,1920,1080},{510,1032,1370,1080},96,true};
    const placement::Gaps gaps{{140,1032,510,1080},{1370,1032,1650,1080},true};
    placement::Cache stable;
    stable.update(g,gaps,0);
    assert(stable.weather && stable.slot.left==142 && stable.slot.right==508 && stable.retryMs(0));
    stable.update(g,gaps,400);
    assert(!stable.retryMs(400) && stable.next>=120000);

    auto cache = stable;
    cache.update(g,{},1000);
    assert(EqualRect(&cache.slot,&stable.slot) && cache.retryMs(1000));
    cache.update(g,gaps,1300);
    assert(EqualRect(&cache.slot,&stable.slot));
    cache.update(g,gaps,1700);
    cache.update(g,{},2000);
    assert(EqualRect(&cache.slot,&stable.slot));
    cache.update(g,{},2900);
    assert(IsRectEmpty(&cache.slot) && !cache.retryMs(2900));
    auto recovered = cache;
    recovered.update(g,gaps,3000);
    assert(recovered.retryMs(3000)==400);
    recovered.update(g,gaps,3400);
    assert(EqualRect(&recovered.slot,&stable.slot) && !recovered.retryMs(3400));
    cache.update(g,gaps,7900);
    assert(IsRectEmpty(&cache.slot) && cache.retryMs(7900));
    cache.update(g,gaps,8300);
    assert(EqualRect(&cache.slot,&stable.slot) && !cache.retryMs(8300));

    // An actual button or a different Explorer invalidates the cached gap.
    cache = stable;
    cache.update(g,{{},{},false,true},1000);
    assert(IsRectEmpty(&cache.slot));
    cache = stable;
    auto restart = g;
    restart.taskbar = nullptr;
    cache.update(restart,{},1000);
    assert(EqualRect(&cache.slot,&stable.slot));
    cache.update(restart,{},1300);
    assert(EqualRect(&cache.slot,&stable.slot));
    restart.taskbar = HWND_BOTTOM;
    cache.update(restart,{},1600);
    assert(IsRectEmpty(&cache.slot));
    cache = stable;
    restart.taskbar = nullptr;
    cache.update(restart,{},1000);
    cache.update(restart,{},1900);
    assert(IsRectEmpty(&cache.slot) && !cache.retryMs(1900));
    restart.taskbar = HWND_BOTTOM;
    cache.update(restart,gaps,2000);
    assert(cache.retryMs(2000));
    cache.update(restart,gaps,2400);
    assert(EqualRect(&cache.slot,&stable.slot) && !cache.retryMs(2400));
    cache = stable;
    auto scaled = g;
    scaled.dpi = 144;
    cache.update(scaled,{},1000);
    assert(IsRectEmpty(&cache.slot));
    cache = stable;
    auto rebuilt = g;
    rebuilt.bridge = HWND_BOTTOM;
    cache.update(rebuilt,{},1000);
    assert(IsRectEmpty(&cache.slot));

    cache = stable;
    auto moved = gaps;
    moved.left.right = 460;
    cache.update(g,moved,1000);
    assert(cache.slot.right==458);
    cache.update(g,moved,1400);
    cache.update(g,gaps,2000);
    assert(cache.slot.right==458);
    cache.update(g,gaps,2400);
    assert(cache.slot.right==508);
    moved.left = {};
    cache.update(g,moved,3000);
    assert(!cache.weather && cache.slot.left==1372);
    moved.right = {};
    cache.update(g,moved,3400);
    assert(IsRectEmpty(&cache.slot));
    // A single wide frame between several narrow ones must not cause a
    // resize every other frame or keep asking the worker to remeasure.
    cache = stable;
    for (int i=0;i<8;++i) {
        auto animated = gaps;
        if (!(i%2)) animated.left.right = 460;
        cache.update(g,animated,1000+i*200);
        assert(cache.slot.right==458);
    }
    assert(!cache.retryMs(2400));
    cache.update(g,gaps,3000);
    assert(cache.slot.right==508 && !cache.retryMs(3000));
    puts("Taskbar bounds, transient layout failures and recovery passed.");
}
