#include "placement.h"

#include <windows.h>
#include <objbase.h>
#include <UIAutomation.h>
#include <wrl/client.h>
#include <algorithm>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")

namespace statbar {
namespace placement {
bool Geometry::operator==(const Geometry& other) const {
    return taskbar==other.taskbar && bridge==other.bridge && dpi==other.dpi &&
           preferWeather==other.preferWeather &&
           EqualRect(&monitor,&other.monitor) && EqualRect(&bar,&other.bar) &&
           EqualRect(&tray,&other.tray) && EqualRect(&apps,&other.apps);
}

unsigned Cache::retryMs(ULONGLONG now) const {
    if (!retryUntil || next>retryUntil) return 0;
    return next>now ? unsigned(next-now) : 1;
}

void Cache::update(const Geometry& layout, const Gaps& gaps, ULONGLONG now) {
    const bool same = geometry==layout;
    const bool newHost = layout.taskbar && layout.taskbar!=geometry.taskbar;
    const bool sameScreen = geometry.dpi==layout.dpi && EqualRect(&geometry.monitor,&layout.monitor) &&
                            geometry.preferWeather==layout.preferWeather;
    if (!gaps.measured) {
        // A failed UIA transaction says nothing about the available space.
        // Bridge it only on unchanged geometry or while Explorer is absent.
        if (!retryUntil || newHost) retryUntil = now+900;
        const bool retry = now<retryUntil;
        if (!retry || gaps.blocked || (!same && (layout.taskbar || !sameScreen))) slot = {};
        missing = true;
        next = retry ? std::min(retryUntil,now+300) : now+5000;
    } else {
        const int padding = MulDiv(2,layout.dpi,96), minimum = MulDiv(32,layout.dpi,96);
        auto usable = [&](RECT gap) {
            RECT r{};
            if (!IntersectRect(&r,&gap,&layout.bar)) return RECT{};
            r.left += padding;
            r.right = std::min(r.right,layout.tray.left)-padding;
            return r.right-r.left>=minimum ? r : RECT{};
        };
        RECT left = usable(gaps.left), right = usable(gaps.right);
        bool useLeft = layout.preferWeather && !IsRectEmpty(&left);
        RECT target = useLeft ? left : right;
        // Shrink immediately if an icon moves into the strip. Wait for the
        // animation to settle before expanding, changing sides or re-docking.
        if (!same || missing || !EqualRect(&target,&proposed)) {
            proposed = target;
            settleAfter = now+400;
            if (!retryUntil || newHost || (missing && now>=retryUntil+1000)) retryUntil = now+900;
            else if (missing && IsRectEmpty(&slot) && !IsRectEmpty(&target) && now>=retryUntil)
                retryUntil = settleAfter;
        }
        const bool settling = now<settleAfter;
        if (settling && sameScreen) {
            RECT safe{};
            if (IsRectEmpty(&slot)) target = {};
            else if (IntersectRect(&safe,&slot,weather?&left:&right) && safe.right-safe.left>=minimum) {
                target = safe;
                useLeft = weather;
            }
        }
        slot = target;
        weather = useLeft;
        missing = false;
        // Repeated geometry changes can defer expansion but must never
        // extend the burst of extra UIA queries indefinitely.
        if (!settling) retryUntil = 0;
        const bool stable = !settling && !IsRectEmpty(&slot) && !IsRectEmpty(&layout.apps);
        next = settling && now<retryUntil ? std::min(settleAfter,retryUntil)
                                         : now + (stable ? 120000 : 5000);
    }
    geometry = layout;
}
} // namespace placement

namespace {
using Microsoft::WRL::ComPtr;
thread_local placement::Cache cache{};

// Windows 11's legacy task-list HWND can end hundreds of pixels before the
// actual last icon. Fetch the visible XAML button bounds in one UIA request.
bool measureGaps(const placement::Geometry& layout, const RECT& previous, placement::Gaps& gaps) {
    auto& left = gaps.left;
    auto& right = gaps.right;
    right = layout.bar;
    right.right = layout.tray.left;
    ComPtr<IUIAutomation2> uia;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr,
                                CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))))
        return false;
    uia->put_ConnectionTimeout(300);
    uia->put_TransactionTimeout(400);

    ComPtr<IUIAutomationElement> root;
    ComPtr<IUIAutomationCondition> condition;
    ComPtr<IUIAutomationCacheRequest> request;
    ComPtr<IUIAutomationElementArray> buttons;
    VARIANT type{};
    type.vt = VT_I4;
    type.lVal = UIA_ButtonControlTypeId;
    if (FAILED(uia->ElementFromHandle(layout.bridge ? layout.bridge : layout.taskbar, &root)) || !root ||
        FAILED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, type, &condition)) ||
        FAILED(uia->CreateCacheRequest(&request)) ||
        FAILED(request->put_AutomationElementMode(AutomationElementMode_None)) ||
        FAILED(request->AddProperty(UIA_BoundingRectanglePropertyId)) ||
        FAILED(request->AddProperty(UIA_ClassNamePropertyId)) ||
        FAILED(request->AddProperty(UIA_IsOffscreenPropertyId)) ||
        FAILED(root->FindAllBuildCache(TreeScope_Descendants, condition.Get(),
                                       request.Get(), &buttons)) || !buttons)
        return false;

    int count = 0;
    if (FAILED(buttons->get_Length(&count))) return false;
    LONG endOfApps = 0;
    bool foundTray = false;
    std::vector<RECT> buttonsOnBar;
    for (int i = 0; i < count; ++i) {
        ComPtr<IUIAutomationElement> button;
        BOOL offscreen;
        if (FAILED(buttons->GetElement(i, &button)) || !button ||
            FAILED(button->get_CachedIsOffscreen(&offscreen))) return false;
        if (offscreen) continue;

        RECT bounds{};
        if (FAILED(button->get_CachedBoundingRectangle(&bounds)) ||
            IsRectEmpty(&bounds)) return false;
        RECT overlap{};
        if (!IntersectRect(&overlap,&layout.bar,&bounds)) continue;
        if (IntersectRect(&overlap,&previous,&bounds)) gaps.blocked = true;
        BSTR name = nullptr;
        if (FAILED(button->get_CachedClassName(&name)) || !name) return false;
        if (!wcsncmp(name, L"SystemTray.", 11)) {
            // The legacy tray rectangle can be off by a physical pixel.
            right.right = std::min(right.right, bounds.left);
            foundTray = true;
        } else {
            buttonsOnBar.push_back(bounds);
            if (!wcsncmp(name, L"Taskbar.TaskListButton", 22))
                endOfApps = std::max(endOfApps, bounds.right);
        }
        SysFreeString(name);
    }
    if (!endOfApps || !foundTray) return false;
    // When the Start button is left aligned, Widgets moves between the
    // running apps and the tray. Treat it as the right edge of the free slot.
    std::sort(buttonsOnBar.begin(),buttonsOnBar.end(),[](const RECT& a,const RECT& b) {
        return a.left < b.left;
    });
    LONG cursor = right.left;
    for (const auto& r:buttonsOnBar) {
        if (r.left >= endOfApps) {
            right.right = std::min(right.right,r.left);
        } else {
            if (r.left-cursor > left.right-left.left)
                left = {cursor,right.top,r.left,right.bottom};
            cursor = std::max(cursor,r.right);
        }
    }
    left.right = std::min(left.right,right.right);
    right.left = cursor;
    return true;
}

placement::Geometry geometry(HWND taskbar, const RECT& monitor, const RECT& bar, UINT dpi, bool weather) {
    placement::Geometry layout{taskbar,monitor,bar,{},{},dpi,weather};
    if (!taskbar || IsRectEmpty(&bar)) return layout;
    HWND notify = FindWindowExW(taskbar,nullptr,L"TrayNotifyWnd",nullptr);
    HWND rebar = FindWindowExW(taskbar,nullptr,L"ReBarWindow32",nullptr);
    layout.bridge = FindWindowExW(taskbar,nullptr,L"Windows.UI.Composition.DesktopWindowContentBridge",nullptr);
    if (notify && IsWindowVisible(notify)) GetWindowRect(notify,&layout.tray);
    if (rebar) GetWindowRect(rebar,&layout.apps);
    return layout;
}
} // namespace

void invalidatePlacement() {
    cache.next = 0;
}

PlacementResult findPlacement(int width, int height, bool preferTaskbar, bool weatherSide) {
    MONITORINFO screen{};
    screen.cbSize = sizeof(screen);
    if (!GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &screen))
        return {0, 0, false, true};

    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    const auto& monitor = screen.rcMonitor;
    auto work = screen.rcWork;
    const UINT dpi = GetDpiForSystem();
    const int margin = MulDiv(10, dpi, 96);
    RECT bar{};
    if (taskbar) GetWindowRect(taskbar,&bar);
    const auto state = taskbarState(monitor,bar,taskbar && IsWindowVisible(taskbar));
    if (state==TaskbarState::Docked) work.bottom = std::min(work.bottom,bar.top);
    PlacementResult result{std::max(work.left, work.right-width-margin),
                           std::max(work.top, work.bottom-height-margin),false,
                           preferTaskbar && state==TaskbarState::Hidden};
    if (!preferTaskbar || result.hide) {
        cache = {};
        return result;
    }

    RECT bounds{};
    if (state==TaskbarState::Docked) IntersectRect(&bounds,&bar,&monitor);
    const auto layout = geometry(taskbar,monitor,bounds,dpi,weatherSide);
    // Cheap HWND checks on each tick. Only ask UIA when the shell relayouts,
    // a short verification is due, or the periodic consistency check expires.
    if (!(cache.geometry==layout) || GetTickCount64()>=cache.next) {
        placement::Gaps gaps;
        if (bounds.bottom-bounds.top>=MulDiv(20,dpi,96) &&
            layout.tray.left>bounds.left && layout.tray.left<bounds.right && !IsRectEmpty(&layout.tray)) {
            gaps.measured = measureGaps(layout,cache.slot,gaps);
            // A slow UIA call can straddle an Explorer restart or resize.
            RECT current{};
            if (!IsWindowVisible(taskbar) || !GetWindowRect(taskbar,&current) || !EqualRect(&current,&bar) ||
                !(geometry(taskbar,monitor,bounds,dpi,weatherSide)==layout)) {
                // This result belongs to a layout that no longer exists.
                // Discard the whole observation, not the last confirmed slot.
                // The UI rechecks visibility and schedules a bounded retry.
                invalidatePlacement();
                return {0,0,false,true};
            }
        } else {
            gaps.blocked = taskbar!=nullptr;
        }
        cache.update(layout,gaps,GetTickCount64());
    }
    result.retryMs = cache.retryMs(GetTickCount64());
    const auto& slot = cache.slot;
    if (!IsRectEmpty(&slot)) {
        const int w = slot.right-slot.left, h = slot.bottom-slot.top;
        return {cache.weather ? slot.left : slot.right-std::min(width,w),
                slot.top+(h-std::min(height,h))/2, true,false,w,h,cache.weather,result.retryMs};
    }
    return result;
}

} // namespace statbar
