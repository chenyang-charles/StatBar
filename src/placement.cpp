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
namespace {
using Microsoft::WRL::ComPtr;



// Windows 11's legacy task-list HWND can end hundreds of pixels before the
// actual last icon. Fetch the visible XAML button bounds in one UIA request.
bool measureGaps(HWND taskbar, RECT& right, RECT& left) {
    // Restrict enumeration to the XAML subtree when available.
    HWND bridge = FindWindowExW(taskbar, nullptr,
                               L"Windows.UI.Composition.DesktopWindowContentBridge", nullptr);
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
    if (FAILED(uia->ElementFromHandle(bridge ? bridge : taskbar, &root)) || !root ||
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
    right.left = cursor;
    return true;
}

bool taskbarSlot(HWND taskbar, const RECT& bar, UINT dpi, RECT& slot, bool& weatherSide) {
    RECT tray{}, apps{};
    HWND notify = FindWindowExW(taskbar, nullptr, L"TrayNotifyWnd", nullptr);
    HWND rebar = FindWindowExW(taskbar, nullptr, L"ReBarWindow32", nullptr);
    if (!notify || !IsWindowVisible(notify) || !GetWindowRect(notify, &tray) ||
        tray.left <= bar.left || tray.left >= bar.right) return false;

    const int padding = MulDiv(2, dpi, 96);
    const int minimum = MulDiv(32, dpi, 96);
    const bool trackApps = rebar && GetWindowRect(rebar, &apps) && !IsRectEmpty(&apps);

    // Poll just the inexpensive HWND geometry on each tick. Remeasure the
    // XAML buttons when Explorer relayouts, plus a periodic consistency check.
    struct Check {
        HWND taskbar;
        RECT bar, tray, apps, gap, left;
        ULONGLONG expires;
    };
    static thread_local Check last{};
    const ULONGLONG now = GetTickCount64();
    const bool changed = taskbar != last.taskbar || !EqualRect(&bar, &last.bar) ||
                         !EqualRect(&tray, &last.tray) || !EqualRect(&apps, &last.apps);
    if (now >= last.expires || changed) {
        RECT gap{bar.left, bar.top, tray.left, bar.bottom};
        RECT left{};
        bool measured = measureGaps(taskbar, gap, left);
        if (!measured) gap = left = {};
        // Explorer animates the buttons after shifting the legacy HWNDs.
        // Verify once after they settle, then keep the cheap geometry checks.
        const auto lifetime = changed ? 900 : measured && trackApps ? 120000 : 5000;
        last = {taskbar, bar, tray, apps, gap, left, now + lifetime};
    }
    weatherSide &= last.left.right - last.left.left >= minimum + padding*2;
    slot = weatherSide ? last.left : last.gap;
    slot.left += padding;
    slot.right -= padding;
    return slot.right - slot.left >= minimum;
}
} // namespace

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
    bool hide = false;
    RECT bar{};
    if (taskbar && IsWindowVisible(taskbar) && GetWindowRect(taskbar, &bar) &&
        bar.left == monitor.left && bar.right == monitor.right &&
        bar.top > monitor.top + (monitor.bottom - monitor.top) / 2) {
        // During auto-hide the work area may still extend under the taskbar.
        work.bottom = std::min(work.bottom, bar.top);
        if (preferTaskbar && bar.bottom > monitor.bottom) hide = true;
        RECT slot;
        if (preferTaskbar && !hide && bar.bottom == monitor.bottom &&
            taskbarSlot(taskbar, bar, dpi, slot, weatherSide)) {
            const int availableWidth = slot.right - slot.left;
            const int availableHeight = slot.bottom - slot.top;
            return {weatherSide ? slot.left : slot.right - std::min(width, availableWidth),
                    slot.top + (availableHeight - std::min(height, availableHeight)) / 2,
                    true, false, availableWidth, availableHeight, weatherSide};
        }
    }
    return {std::max(work.left, work.right - width - margin),
            std::max(work.top, work.bottom - height - margin), false, hide};
}

} // namespace statbar
