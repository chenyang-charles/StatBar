#include "ui.h"
#include "worker.h"
#include "visibility.h"
#include <windowsx.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace statbar {
namespace {
constexpr wchar_t BarClass[] = L"StatBar.Monitor.1";
constexpr wchar_t PanelClass[] = L"StatBar.Panel.1";
constexpr UINT TrayEvent = WM_APP+11, OpenSettings = WM_APP+12, ShowDetails = WM_APP+13;
constexpr UINT Reposition = WM_APP+14;
constexpr UINT_PTR SampleTimer = 51;
constexpr UINT_PTR LayoutTimer = 56, RetryTimer = 57, MeasureTimer = 58;

RECT workArea() {
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY),&mi);
    return mi.rcWork;
}
POINT bound(POINT pos,int w,int h,RECT area) {
    pos.x = std::max(area.left,std::min(pos.x,area.right-w));
    pos.y = std::max(area.top,std::min(pos.y,area.bottom-h));
    return pos;
}
int pixels(int value,float scale) {
    return int(std::ceil(value*scale));
}

class App {
    HWND bar{}, panel{}, hint{};
    NOTIFYICONDATAW tray{};
    UINT recreated = RegisterWindowMessageW(L"TaskbarCreated");
    const std::wstring path = settingsPath();
    Ui ui;
    Config& cfg = ui.config;
    Surface strip, flyout, expanded;
    Worker worker;
    Visibility visibility;
    View view = View::Visible;
    bool fullscreenFloat = false;
    ULONG_PTR samples = 0;
    ULONGLONG readingAt = 0;
    UINT samplePeriod = 0, failures = 0;
    bool repositionPending = false;
    bool warming = true;
    float dpi = 1, barScale = 1, panelScale = 1;
    int width = 0, height = 0, visibleW = 0, visibleH = 0, compact = 0;
    POINT barPoint{}, panelPoint{}, down{}, origin{};
    bool pressing = false, dragging = false, inMenu = false, forcePaint = true;
    bool active() const {return IsWindowVisible(panel)!=FALSE;}
    void closeHint() {
        if (IsWindowVisible(hint)) ShowWindow(hint,SW_HIDE);
        expanded.clear();
    }
    void showHint() {
        if (!compact || active() || inMenu || pressing || cfg.passThrough) return;
        RECT work = workArea();
        POINT pt = bound({barPoint.x+visibleW-width,work.bottom-height-pixels(6,dpi)},
                         width,height,work);
        if (expanded.draw(hint,pt.x,pt.y,barScale,ui,false,!IsWindowVisible(hint)) && !IsWindowVisible(hint))
            ShowWindow(hint,SW_SHOWNOACTIVATE);
    }
    void scheduleSample(UINT milliseconds) {
        if (milliseconds!=samplePeriod && SetCoalescableTimer(bar,SampleTimer,milliseconds,nullptr,50))
            samplePeriod=milliseconds;
    }
    void retryFrame() {
        // Recover from a transient placement or compositor failure even if
        // readings are unchanged and the normal refresh interval is 10 s.
        constexpr UINT delays[]{80,250,750};
        if (failures<ARRAYSIZE(delays)) SetTimer(bar,RetryTimer,delays[failures++],nullptr);
    }
    void reposition() {
        if (!repositionPending) repositionPending=PostMessageW(bar,Reposition,0,0)!=FALSE;
    }
    void checkDockOrder(bool transition=false) {
        bool docked=view==View::Visible && ui.inTaskbar;
        bool present=false;
        const bool maintainCopy=strip.hasMirror() && !dragging;
        HWND taskbar=docked && (maintainCopy || (!active() && !pressing && !inMenu)) ?
            visibility.restoreDockOrder(strip.hasMirror(),present) : nullptr;
        // Resubmit the existing image once before the taskbar copy goes
        // away, without waiting for the counters to change or sampling again.
        if (present && !strip.showCached(bar)) {
            forcePaint=true;
            retryFrame();
        }
        if (docked && !taskbar && strip.hasMirror() && visibility.keepMenuWindow())
            strip.hideMirror();
        else strip.showInTaskbar(taskbar,barPoint);
        if (docked && transition) visibility.watchAnimation(!taskbar || visibility.keepMenuWindow());
    }
    static void memoryPriority(ULONG value) {
        // Make inactive pages cheaper for Windows to reclaim under pressure.
        // Do not forcibly evict the entire working set on every Alt+Tab.
        MEMORY_PRIORITY_INFORMATION priority{value};
        SetProcessInformation(GetCurrentProcess(),ProcessMemoryPriority,&priority,sizeof(priority));
    }
    void refreshView(bool configure=false,bool sample=false) {
        bool dock=cfg.position==Position::Weather || cfg.position==Position::Auto;
        const bool interacting=active() || pressing || inMenu;
        auto next=visibility.check(dock,cfg.hideFullscreen,interacting);
        const bool floatNow=next==View::FloatOverFullscreen ||
            (next==View::Visible && fullscreenFloat && interacting && dock && !cfg.hideFullscreen);
        if (next==View::FloatOverFullscreen) next=View::Visible;
        if (fullscreenFloat!=floatNow) {
            fullscreenFloat=floatNow;
            configure=true;
        }
        bool layout=visibility.takeLayout();
        if (next!=View::Visible) {
            if (view==View::Visible) {
                KillTimer(bar,SampleTimer);
                KillTimer(bar,LayoutTimer);
                KillTimer(bar,RetryTimer);
                KillTimer(bar,MeasureTimer);
                samplePeriod=failures=0;
                visibility.watchAnimation(false);
                worker.configure(cfg,width,height,true);
                SetPropW(bar,L"StatBar.Paused",reinterpret_cast<HANDLE>(1));
                closeHint();
                strip.clear();
                if (!ui.samples.empty()) ui.preview=ui.samples.back();
                ui.samples.clear();
                memoryPriority(MEMORY_PRIORITY_VERY_LOW);
                forcePaint=true;
            }
            if (next!=view) {
                KillTimer(bar,Visibility::Watchdog);
                // Fallback for a destroyed window or a missed system event.
                // No periodic timer at all while the session/display is off.
                if (next!=View::ScreenOff)
                    SetCoalescableTimer(bar,Visibility::Watchdog,30000,nullptr,1000);
            }
            view=next;
            if (view==View::ScreenOff) {
                ui.preview={};
                if (active()) closePanel();
            }
            // A covered bar stays behind its occluder for accurate hit tests.
            if (view!=View::Covered && IsWindowVisible(bar)) ShowWindow(bar,SW_HIDE);
            return;
        }
        if (view!=View::Visible) {
            memoryPriority(MEMORY_PRIORITY_NORMAL);
            view=View::Visible;
            KillTimer(bar,Visibility::Watchdog);
            RemovePropW(bar,L"StatBar.Paused");
            configure=true;
            warming=true;
            if (!readingAt || GetTickCount64()-readingAt>cfg.seconds*1000ULL+1000)
                ui.preview={};
            checkDockOrder();
        }
        // Remeasure once after the last geometry event, independently of
        // counter sampling. During animation keep using cheap HWND checks.
        if (layout && dock && !fullscreenFloat) SetTimer(bar,MeasureTimer,250,nullptr);
        if (configure) {
            // Switch placement without resetting the metrics or changing the
            // saved taskbar preference. Skip Explorer measurements while away.
            if (fullscreenFloat) {
                Config floating=cfg;
                floating.position=Position::Corner;
                worker.configure(floating,width,height,false);
            } else worker.configure(cfg,width,height,false);
            scheduleSample(warming?1000:cfg.seconds*1000);
        }
        if (sample) {
            if (warming) {
                warming=false;
                scheduleSample(cfg.seconds*1000);
            }
            worker.requestSample();
        } else if (layout && !configure && !fullscreenFloat) worker.requestLayout();
    }
    void recalc() {
        closeHint();
        dpi = GetDpiForWindow(bar) / 96.f;
        barScale = dpi*cfg.scale/100;
        width = pixels(ui.barWidth(),barScale);
        height = pixels(BarHeight,barScale);
        ui.dark = useDark(cfg.theme);
        auto ex = GetWindowLongPtrW(bar,GWL_EXSTYLE);
        if (bool(ex&WS_EX_TRANSPARENT)!=cfg.passThrough)
            SetWindowLongPtrW(bar,GWL_EXSTYLE,cfg.passThrough?ex|WS_EX_TRANSPARENT:ex&~WS_EX_TRANSPARENT);
        refreshView(true);
        forcePaint = true;
    }
    void update() {
        Frame frame;
        if (!worker.take(frame) || view!=View::Visible) return;
        auto place = frame.placement;
        if (place.hide) {
            // A delayed result may refer to an auto-hide animation that has
            // already finished. Keep the last committed slot until rechecked.
            refreshView();
            if (view==View::Visible) retryFrame();
            return;
        }
        if (place.retryMs) SetTimer(bar,LayoutTimer,place.retryMs,nullptr);
        else KillTimer(bar,LayoutTimer);
        bool dockChanged = ui.inTaskbar!=place.inTaskbar;
        ui.inTaskbar = place.inTaskbar;
        if (frame.discontinuity) {
            ui.samples.clear();
            // Temperature is instantaneous, even before the first rate sample.
            ui.preview.cpuTemperature=frame.sample.cpuTemperature;
            ui.preview.cpuZone=frame.sample.cpuZone;
            ui.preview.gpuTemperature=frame.sample.gpuTemperature;
            warming=true;
            scheduleSample(1000);
        }
        if (frame.sampled) {
            SetPropW(bar,L"StatBar.Samples",reinterpret_cast<HANDLE>(++samples));
            if (!frame.discontinuity) {
                readingAt=GetTickCount64();
                ui.preview={};
                if (ui.samples.size() == HistorySize) ui.samples.pop_front();
                ui.samples.push_back(frame.sample);
            }
        }
        POINT point{place.x,place.y};
        float scale = barScale;
        int miniWidth = 0;
        if (place.inTaskbar) {
            scale = std::min(scale,(place.availableHeight-2.f*dpi)/BarHeight);
            if (place.availableWidth < pixels(ui.barWidth(),scale)) {
                const float full = float(place.availableWidth)/ui.barWidth();
                if (full >= .88f*dpi) scale = full;
                else {
                    // Preserve legible digits even when extra apps take space.
                    // Reserve a minimum logical width for the rates and pies.
                    scale = std::min(scale,place.availableWidth/50.f);
                    miniWidth = std::min(ui.barWidth()-1,int(place.availableWidth/scale));
                }
            }
        }
        int w = pixels(miniWidth?miniWidth:ui.barWidth(),scale), h = pixels(BarHeight,scale);
        if (place.inTaskbar) {
            if (place.weatherSide) point.x += (place.availableWidth-w)/2;
            else point.x += std::min(width,place.availableWidth)-w;
            point.y += (std::min(height,place.availableHeight)-h)/2;
        }
        if (dockChanged || miniWidth!=compact || w!=visibleW || h!=visibleH) {
            closeHint();
            forcePaint = true;
            compact = miniWidth;
            visibleW = w;
            visibleH = h;
        }
        if (cfg.position==Position::Custom) {
            auto work = workArea();
            point = bound({work.left + pixels(cfg.x,dpi),work.top + pixels(cfg.y,dpi)},
                          width,height,work);
        }
        if (!pressing && (point.x!=barPoint.x || point.y!=barPoint.y)) {
            barPoint = point;
            forcePaint = true;
        }
        if (IsIconic(bar)) ShowWindow(bar,SW_SHOWNOACTIVATE);
        if (forcePaint || frame.sampled) {
            if (!strip.draw(bar,barPoint.x,barPoint.y,scale,ui,false,forcePaint,compact,ui.inTaskbar)) {
                forcePaint=true;
                retryFrame();
                return;
            }
            if (IsWindowVisible(hint)) showHint();
            forcePaint = false;
        }
        if (failures) { KillTimer(bar,RetryTimer); failures=0; }
        if (!IsWindowVisible(bar)) ShowWindow(bar,SW_SHOWNOACTIVATE);
        checkDockOrder();
        if (active() && ((!ui.settings && frame.sampled) || dockChanged)) paintPanel();
    }
    bool paintPanel() {
        return flyout.draw(panel,panelPoint.x,panelPoint.y,panelScale,ui,true);
    }
    void adapterLabel() {
        ui.adapterName = cfg.tr(L"自动选择",L"Automatic");
        if (cfg.adapter.empty()) return;
        ui.adapterName = cfg.tr(L"所选网卡离线",L"Adapter offline");
        for (auto& a:Metrics::adapters()) if (a.id==cfg.adapter) ui.adapterName = a.name;
    }
    void showPanel(bool settings) {
        if (visibility.desktopOff()) return;
        closeHint();
        ui.hover = ui.focus = None;
        ui.settings = settings;
        if (settings) {
            ui.startup = startupEnabled();
            adapterLabel();
        }
        auto work = workArea();
        panelScale = std::min({dpi,(work.bottom-work.top-12.f)/ui.panelHeight(),
                                   (work.right-work.left-12.f)/PanelWidth});
        int w = pixels(PanelWidth,panelScale), h = pixels(ui.panelHeight(),panelScale);
        const auto gap = pixels(8,panelScale);
        POINT p{barPoint.x+visibleW-w,barPoint.y-gap-h};
        if (p.y < work.top && barPoint.y+height+gap+h <= work.bottom)
            p.y = barPoint.y+height+gap;
        else if (p.y < work.top && barPoint.x-w-gap >= work.left)
            p.x = barPoint.x-w-gap;
        if (!IsWindowVisible(bar)) p = {work.right-w-gap,work.bottom-h-gap};
        panelPoint = bound(p,w,h,work);
        if (!paintPanel()) return;
        ShowWindow(panel,SW_SHOW);
        SetForegroundWindow(panel);
        SetFocus(panel);
        if (view!=View::Visible) refreshView();
    }
    void closePanel() {
        ShowWindow(panel,SW_HIDE);
        flyout.clear();
        ui.hits.clear();
        ui.hover = ui.focus = None;
        PostMessageW(bar,VisibilityChanged,0,0);
    }
    void trayTip() {
        wcscpy_s(tray.szTip,cfg.tr(L"StatBar  ·  单击查看详情，右键打开菜单",
                                  L"StatBar  ·  Click for details, right-click for menu"));
    }
    void addTray() {
        if (!tray.hIcon) {
            tray.cbSize = sizeof(tray);
            tray.hWnd = bar;
            tray.uID = 1;
            tray.uFlags = NIF_ICON|NIF_MESSAGE|NIF_TIP|NIF_SHOWTIP;
            tray.uCallbackMessage = TrayEvent;
            tray.hIcon = HICON(LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(1),
                    IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_DEFAULTCOLOR));
            trayTip();
        }
        if (Shell_NotifyIconW(NIM_ADD,&tray)) {
            tray.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION,&tray);
        }
    }
    void popup() {
        closeHint();
        inMenu = true;
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu,MF_STRING,Details,cfg.tr(L"监控详情",L"System overview"));
        AppendMenuW(menu,MF_STRING,Settings,cfg.tr(L"设置…",L"Settings…"));
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING|(cfg.passThrough?MF_CHECKED:0),ClickThrough,cfg.tr(L"鼠标穿透",L"Click-through"));
        AppendMenuW(menu,MF_STRING,Corner,cfg.tr(L"回到右下角",L"Move to bottom right"));
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,Quit,cfg.tr(L"退出 StatBar",L"Quit StatBar"));
        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(bar);
        UINT id = TrackPopupMenu(menu,TPM_RIGHTBUTTON|TPM_RETURNCMD|TPM_NONOTIFY,
                                 pt.x,pt.y,0,bar,nullptr);
        DestroyMenu(menu);
        PostMessageW(bar,WM_NULL,0,0);
        inMenu = false;
        if (id) act(Action(id));
    }
    bool pickAdapter() {
        auto items = Metrics::adapters();
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu,MF_STRING|(cfg.adapter.empty()?MF_CHECKED:0),1,cfg.tr(L"自动选择",L"Automatic"));
        if (!items.empty()) AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        UINT i=2;
        for (auto& a:items) {
            auto name = a.name;
            for (size_t j=0;(j=name.find(L'&',j))!=std::wstring::npos;j+=2) name.insert(j,1,L'&');
            AppendMenuW(menu,MF_STRING|(a.id==cfg.adapter?MF_CHECKED:0),i++,name.c_str());
        }
        inMenu = true;
        POINT anchor=panelPoint;
        for (const auto& hit:ui.hits) if (hit.action==Interface) {
            anchor.x+=hit.box.left;
            anchor.y+=hit.box.bottom;
            break;
        }
        UINT choice = TrackPopupMenu(menu,TPM_RIGHTBUTTON|TPM_RETURNCMD|TPM_NONOTIFY,
                                     anchor.x,anchor.y,0,panel,nullptr);
        inMenu = false;
        DestroyMenu(menu);
        if (!choice) return false;
        cfg.adapter = choice==1 ? L"" : items[choice-2].id;
        adapterLabel();
        return true;
    }
    void warning(const wchar_t* message) {
        inMenu = true;
        MessageBoxW(active()?panel:bar,message,L"StatBar",MB_OK|MB_ICONWARNING|MB_TOPMOST);
        inMenu = false;
    }
    void save() {
        if (!cfg.save(path)) warning(cfg.tr(L"无法保存设置。此次更改只在本次运行中生效。",
            L"Unable to save settings. Changes will last until you quit."));
    }
    void act(Action a) {
        auto old = cfg;
        if (a>=Network && a<=Storage) {
            unsigned mask = cfg.mask ^ (1u<<(a-Network));
            if (!mask) { MessageBeep(MB_OK); return; }
            cfg.mask = mask;
            cfg.temperatures &= mask;
        } else if (a>=OneSecond && a<=TenSeconds) {
            constexpr int intervals[]{1,2,5,10};
            cfg.seconds = intervals[a-OneSecond];
        } else if (a>=Small && a<=Large) {
            constexpr int sizes[]{90,100,120};
            cfg.scale = sizes[a-Small];
        } else if (a>=System && a<=Dark) {
            cfg.theme = Theme(a-System);
        } else switch (a) {
        case CpuDegrees: cfg.toggleTemperature(Cpu); break;
        case GpuDegrees: cfg.toggleTemperature(Gpu); break;
        case Settings: showPanel(true); return;
        case Details: showPanel(false); return;
        case Close: closePanel(); return;
        case Quit: PostMessageW(bar,WM_CLOSE,0,0); return;
        case Corner: cfg.position = Position::Corner; break;
        case Taskbar: cfg.position = Position::Auto; break;
        case Weather: cfg.position = Position::Weather; break;
        case TaskbarOptions:
            closePanel();
            ShellExecuteW(nullptr,L"open",L"ms-settings:taskbar",nullptr,nullptr,SW_SHOWNORMAL);
            return;
        case Bits: case Bytes: cfg.bits = a==Bits; break;
        case ClickThrough: cfg.passThrough = !cfg.passThrough; break;
        case Fullscreen: cfg.hideFullscreen = !cfg.hideFullscreen; break;
        case Interface: if (!pickAdapter()) return; break;
        case Reset: cfg = Config{}; cfg.english=old.english; adapterLabel(); break;
        case Language:
            cfg.english=!cfg.english;
            adapterLabel();
            trayTip();
            Shell_NotifyIconW(NIM_MODIFY,&tray);
            SetWindowTextW(panel,cfg.tr(L"StatBar · 系统监控",L"StatBar · System overview"));
            SetWindowTextW(hint,cfg.tr(L"StatBar · 实时读数",L"StatBar · Live readings"));
            break;
        case Startup:
            if (!setStartup(!ui.startup)) warning(cfg.tr(L"无法更改 Windows 登录启动设置。",
                L"Unable to change the Windows startup setting."));
            ui.startup = startupEnabled();
            paintPanel();
            return;
        default: return;
        }
        if (old.adapter!=cfg.adapter || old.mask!=cfg.mask || old.seconds!=cfg.seconds) {
            ui.samples.clear();
            ui.preview={};
            readingAt=0;
        }
        save();
        recalc();
        if (active()) {
            if (!ui.settings && old.mask!=cfg.mask) showPanel(false);
            else paintPanel();
        }
    }

    void moveBar() {
        POINT p{};
        GetCursorPos(&p);
        int dx = p.x-down.x, dy = p.y-down.y;
        if (!dragging && std::abs(dx)<4*dpi && std::abs(dy)<4*dpi) return;
        dragging = true;
        barPoint = bound({origin.x+dx,origin.y+dy},width,height,workArea());
        SetWindowPos(bar,nullptr,barPoint.x,barPoint.y,0,0,SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE);
    }
    void finishDrag() {
        bool moved = dragging;
        pressing = dragging = false;
        ReleaseCapture();
        if (moved) {
            auto work = workArea();
            cfg.position = Position::Custom;
            cfg.x = int(std::lround((barPoint.x-work.left)/dpi));
            cfg.y = int(std::lround((barPoint.y-work.top)/dpi));
            save();
            recalc();
        } else if (active()) closePanel();
        else showPanel(false);
    }
    void keyboard(WPARAM key) {
        if (key==VK_ESCAPE) { closePanel(); return; }
        if (key==VK_RETURN || key==VK_SPACE) { act(ui.focus); return; }
        if (key==VK_BACK && ui.settings) { showPanel(false); return; }
        if (key!=VK_TAB && key!=VK_LEFT && key!=VK_UP && key!=VK_RIGHT && key!=VK_DOWN) return;
        bool back = key==VK_LEFT || key==VK_UP || (key==VK_TAB && GetKeyState(VK_SHIFT)<0);
        std::vector<Action> actions;
        for (auto& item:ui.hits)
            if (std::find(actions.begin(),actions.end(),item.action)==actions.end()) actions.push_back(item.action);
        if (actions.empty()) return;
        auto it=std::find(actions.begin(),actions.end(),ui.focus);
        if (it==actions.end()) ui.focus = back?actions.back():actions.front();
        else if (back) ui.focus = it==actions.begin()?actions.back():*std::prev(it);
        else ui.focus = std::next(it)==actions.end()?actions.front():*std::next(it);
        paintPanel();
    }
    LRESULT handle(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
        if (hwnd==panel) {
            auto action = [&]{ return ui.hit(GET_X_LPARAM(lp),GET_Y_LPARAM(lp)); };
            switch (msg) {
            case WM_ACTIVATE:
                if (LOWORD(wp)==WA_INACTIVE && !inMenu && active()) closePanel();
                return 0;
            case WM_CLOSE: closePanel(); return 0;
            case WM_LBUTTONUP:
                ui.focus = None;
                act(action()); return 0;
            case WM_KEYDOWN: keyboard(wp); return 0;
            case WM_MOUSEMOVE: {
                auto a = action();
                if (a!=ui.hover) {
                    ui.hover = a;
                    TRACKMOUSEEVENT t{sizeof(t),TME_LEAVE,panel,0};
                    TrackMouseEvent(&t);
                    paintPanel();
                }
                SetCursor(LoadCursorW(nullptr,a==None?IDC_ARROW:IDC_HAND));
                return 0;
            }
            case WM_MOUSELEAVE:
                if (active() && ui.hover!=None) { ui.hover = None; paintPanel(); }
                return 0;
            }
        } else if (hwnd==bar) {
            if (msg==recreated) { addTray(); reposition(); return 0; }
            switch (msg) {
            case Updated: update(); return 0;
            case WM_TIMER:
                if (wp==SampleTimer) refreshView(false,true);
                else if (wp==LayoutTimer || wp==RetryTimer || wp==MeasureTimer) {
                    KillTimer(bar,wp);
                    if (view==View::Visible) worker.requestLayout(wp==MeasureTimer);
                } else if (wp==Visibility::MenuExitTimer) {
                    KillTimer(bar,wp);
                    checkDockOrder();
                } else if (wp==Visibility::DockSettleTimer) {
                    visibility.watchAnimation(false);
                    checkDockOrder();
                } else if (wp==Visibility::NotifyTimer || wp==Visibility::Watchdog) {
                    refreshView();
                    checkDockOrder();
                }
                return 0;
            case TaskbarOrderChanged: {
                bool transition=visibility.takeTransition() || wp!=0;
                if (transition && view!=View::Visible && !visibility.desktopOff() && GetForegroundWindow())
                    refreshView();
                checkDockOrder(transition);
                return 0;
            }
            case VisibilityChanged: refreshView(); return 0;
            case WM_WTSSESSION_CHANGE:
                visibility.session(wp);
                refreshView();
                return 0;
            case WM_POWERBROADCAST:
                if (visibility.power(wp,lp)) refreshView();
                return TRUE;
            case OpenSettings: showPanel(true); return 0;
            case ShowDetails: showPanel(false); return 0;
            case TrayEvent:
                switch (LOWORD(lp)) {
                case NIN_SELECT: case NIN_KEYSELECT: showPanel(false); break;
                case WM_CONTEXTMENU: popup(); break;
                }
                return 0;
            case WM_DPICHANGED: case WM_DISPLAYCHANGE: case WM_SETTINGCHANGE:
            case WM_THEMECHANGED:
                reposition(); return TRUE;
            case Reposition:
                repositionPending=false;
                recalc();
                if (active()) showPanel(ui.settings);
                return 0;
            case WM_SIZE:
                if (wp==SIZE_MINIMIZED && view==View::Visible) reposition();
                break;
            case WM_WINDOWPOSCHANGED: {
                const auto& pos=*reinterpret_cast<const WINDOWPOS*>(lp);
                visibility.positionChanged(pos);
                // Windows can reposition a tool window during a monitor or
                // desktop switch without changing our cached layout.
                if (view==View::Visible && !pressing && visibleW &&
                    ((pos.flags&SWP_HIDEWINDOW) ||
                     (!(pos.flags&SWP_NOMOVE) && (pos.x!=barPoint.x || pos.y!=barPoint.y)) ||
                     (!(pos.flags&SWP_NOSIZE) && (pos.cx!=visibleW || pos.cy!=visibleH))))
                    reposition();
                break;
            }
            case WM_SHOWWINDOW:
                if (!wp && view==View::Visible) reposition();
                break;
            case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
            case WM_LBUTTONDOWN:
                closeHint();
                GetCursorPos(&down);
                origin = barPoint;
                pressing = true;
                SetCapture(bar);
                return 0;
            case WM_MOUSEMOVE:
                if (pressing) moveBar();
                else if (compact && !IsWindowVisible(hint)) {
                    TRACKMOUSEEVENT t{sizeof(t),TME_HOVER|TME_LEAVE,bar,350};
                    TrackMouseEvent(&t);
                }
                return 0;
            case WM_MOUSEHOVER: showHint(); return 0;
            case WM_MOUSELEAVE: closeHint(); return 0;
            case WM_LBUTTONUP: if (pressing) finishDrag(); return 0;
            case WM_CAPTURECHANGED:
                if (dragging) reposition();
                pressing = dragging = false;
                return 0;
            case WM_RBUTTONUP: popup(); return 0;
            case WM_DESTROY:
                KillTimer(bar,SampleTimer);
                KillTimer(bar,LayoutTimer);
                KillTimer(bar,RetryTimer);
                KillTimer(bar,MeasureTimer);
                visibility.detach();
                RemovePropW(bar,L"StatBar.Paused");
                RemovePropW(bar,L"StatBar.Samples");
                Shell_NotifyIconW(NIM_DELETE,&tray);
                if (tray.hIcon) DestroyIcon(tray.hIcon);
                PostQuitMessage(0); return 0;
            }
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
    static LRESULT CALLBACK proc(HWND window,UINT msg,WPARAM wp,LPARAM lp) {
        auto app = reinterpret_cast<App*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if (msg==WM_NCCREATE) {
            app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));
        }
        return app ? app->handle(window,msg,wp,lp) : DefWindowProcW(window,msg,wp,lp);
    }
public:
    int run(HINSTANCE instance,const std::wstring& args) {
        cfg = Config::load(path);
        if (!path.empty() && GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES &&
            GetLastError()==ERROR_FILE_NOT_FOUND) cfg.save(path);
        WNDCLASSW cls{};
        cls.hInstance = instance;
        cls.hIcon = LoadIconW(instance,MAKEINTRESOURCEW(1));
        cls.lpfnWndProc = proc;
        cls.hCursor = LoadCursorW(nullptr,IDC_HAND);
        cls.lpszClassName = BarClass;
        if (!RegisterClassW(&cls)) return 1;
        cls.lpszClassName = PanelClass;
        cls.hCursor = LoadCursorW(nullptr,IDC_ARROW);
        if (!RegisterClassW(&cls)) return 1;
        const DWORD ex = WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_LAYERED;
        bar = CreateWindowExW(ex|WS_EX_NOACTIVATE,BarClass,L"StatBar",WS_POPUP,
                              0,0,1,1,nullptr,nullptr,instance,this);
        panel = CreateWindowExW(ex,PanelClass,cfg.tr(L"StatBar · 系统监控",L"StatBar · System overview"),WS_POPUP,
                                0,0,1,1,bar,nullptr,instance,this);
        hint = CreateWindowExW(ex|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT,PanelClass,
                               cfg.tr(L"StatBar · 实时读数",L"StatBar · Live readings"),WS_POPUP,0,0,1,1,bar,nullptr,instance,this);
        if (!bar || !panel || !hint) return 1;
        visibility.attach(bar);
        recalc();
        addTray();
        worker.start(bar);
        if (args==L"--settings" || args==L"--details")
            PostMessageW(bar,args==L"--settings"?OpenSettings:ShowDetails,0,0);
        MSG msg{};
        while (GetMessageW(&msg,nullptr,0,0)>0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return 0;
    }
};
} // namespace
} // namespace statbar

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR command,int) {
    using namespace statbar;
    std::wstring args(command);
    HANDLE mutex = CreateMutexW(nullptr,FALSE,L"Local\\StatBar.1.Desktop.Monitor");
    if (!mutex) return 1;
    if (GetLastError()==ERROR_ALREADY_EXISTS) {
        HWND current = FindWindowW(BarClass,nullptr);
        if (current && args!=L"--startup") {
            DWORD pid{};
            GetWindowThreadProcessId(current,&pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(current,args==L"--quit"?WM_CLOSE:args==L"--details"?ShowDetails:OpenSettings,0,0);
        }
        CloseHandle(mutex);
        return 0;
    }
    if (args==L"--quit") { CloseHandle(mutex); return 0; }
    ULONG_PTR token{};
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok) return 1;
    int code = App().run(instance,args);
    Gdiplus::GdiplusShutdown(token);
    CloseHandle(mutex);
    return code;
}
