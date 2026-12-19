#include "ui.h"
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace statbar {
namespace {
using namespace Gdiplus;
using std::wstring;

// Per-surface typography. Sizes are in logical pixels; the graphics transform
// applies DPI. Drop these GDI+ objects with the DIB on pause or popup close.
struct TextCache {
    struct Face {
        float size{};
        bool chinese{}, strong{};
        std::unique_ptr<Font> font;
    };
    std::array<Face,12> faces{};
    size_t next = 0;
    StringFormat format{StringFormat::GenericTypographic()};

    TextCache() {
        format.SetFormatFlags(StringFormatFlagsNoWrap);
        format.SetTrimming(StringTrimmingEllipsisCharacter);
        format.SetLineAlignment(StringAlignmentCenter);
    }
    const Font& get(float size,bool chinese,bool strong) {
        for (const auto& face:faces) {
            if (!face.font) break;
            if (face.size==size && face.chinese==chinese && face.strong==strong)
                return *face.font;
        }
        const wchar_t* family=chinese ? L"Microsoft YaHei UI" :
            (strong ? L"Segoe UI Semibold" : L"Segoe UI");
        const auto style = chinese && strong ? FontStyleBold : FontStyleRegular;
        auto& face = faces[next++%faces.size()];
        face={size,chinese,strong,std::make_unique<Font>(family,size,style,UnitPixel)};
        if (face.font->GetLastStatus()!=Ok)
            face.font=std::make_unique<Font>(L"Segoe UI",size,FontStyleRegular,UnitPixel);
        return *face.font;
    }
};

using Ink = unsigned long;
constexpr int ChipWidth = 36;
constexpr int TemperatureWidth = 48;
constexpr int RateWidth = 81;
Color color(Ink ink, BYTE alpha = 255) { return Color((ink & 0xffffff) | (Ink(alpha) << 24)); }

struct Palette {
    Ink bg, fg, sub, div, track, sel, blue, green, violet, amber;
};
constexpr Palette day{0xfcfdff,0x152136,0x53627a,0xdbe2eb,0xebf0f6,0xffffff,
                      0x1963d5,0x008273,0x7752c8,0xc26215};
constexpr Palette night{0x181e29,0xf2f6fc,0xa6b4ca,0x333e50,0x242e3f,0x35435a,
                        0x75afff,0x50ddc5,0xba9aff,0xffb16c};

struct Canvas {
    Graphics g;
    const Palette& p;
    Ui& ui;
    float scale;
    TextCache& cache;

    Canvas(Bitmap& image, Ui& model, float s, TextCache& resources, bool transparent, bool reuse=false)
        : g(&image), p(model.dark ? night : day), ui(model), scale(s), cache(resources) {
        // A single alpha step keeps empty spaces on the taskbar clickable.
        if (!reuse) g.Clear(transparent ? color(p.bg,1) : Color(0,0,0,0));
        g.ScaleTransform(s, s);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    }
    void clearColumn(float x,float w,float y=0) {
        // Replace these pixels in the existing transparent DIB. A blended
        // background would leave remnants of the previous text behind.
        g.SetCompositingMode(CompositingModeSourceCopy);
        g.SetSmoothingMode(SmoothingModeNone);
        SolidBrush background(color(p.bg,1));
        g.FillRectangle(&background,x,y,w,BarHeight-y);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetCompositingMode(CompositingModeSourceOver);
    }
    void box(float x, float y, float w, float h, float radius, Ink c, BYTE a = 255) {
        if (w <= 0 || h <= 0) return;
        SolidBrush brush(color(c, a));
        float d = std::min({radius * 2, w, h});
        if (d <= 0) { g.FillRectangle(&brush, x, y, w, h); return; }
        GraphicsPath path;
        path.AddArc(x,y,d,d,180,90); path.AddArc(x+w-d,y,d,d,270,90);
        path.AddArc(x+w-d,y+h-d,d,d,0,90); path.AddArc(x,y+h-d,d,d,90,90);
        path.CloseFigure();
        g.FillPath(&brush, &path);
    }
    void line(float x, float y, float x2, float y2, Ink c, float thickness = 1.5f) {
        Pen pen(color(c), thickness);
        pen.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
        g.DrawLine(&pen,x,y,x2,y2);
    }
    void dot(float x, float y, float radius, Ink c) {
        SolidBrush b(color(c));
        g.FillEllipse(&b,x-radius,y-radius,2*radius,2*radius);
    }
    void pie(float cx, float cy, float radius, int level, Ink ink) {
        RectF bounds(cx-radius,cy-radius,2*radius,2*radius);
        if (level<0) {
            line(cx-radius*.5f,cy,cx+radius*.5f,cy,p.sub);
            return;
        }
        SolidBrush track(color(ink,ui.dark?42:27)), fill(color(ink));
        g.FillEllipse(&track,bounds);
        if (level==100) g.FillEllipse(&fill,bounds);
        else if (level>0) g.FillPie(&fill,bounds,-90.f,3.6f*level);
        Pen edge(color(ink,205),radius<6?.8f:1.f);
        g.DrawEllipse(&edge,bounds);
    }
    void text(const wstring& s, float x, float cy, float width, float sz,
              Ink c, bool strong = false, int align = 0, bool fit = false) {
        if (s.empty()) return;
        const bool chinese = std::any_of(s.begin(),s.end(),[](wchar_t ch){ return ch >= 0x3000; });
        const Font& font = cache.get(sz,chinese,strong);
        StringFormat& fmt = cache.format;
        fmt.SetAlignment(align == 1 ? StringAlignmentCenter : align == 2 ?
            StringAlignmentFar : StringAlignmentNear);
        SolidBrush brush(color(c));
        RectF r(x,cy-sz*1.25f,width,sz*2.5f);
        if (fit) {
            RectF natural;
            g.MeasureString(s.c_str(),-1,&font,PointF(0,0),&fmt,&natural);
            if (natural.Width+.8f > width) {
                const auto state = g.Save();
                g.TranslateTransform(x,0);
                g.ScaleTransform(width/(natural.Width+1.f),1);
                r.X = 0;
                r.Width = natural.Width+1.f;
                g.DrawString(s.c_str(),-1,&font,r,&fmt,&brush);
                g.Restore(state);
                return;
            }
        }
        g.DrawString(s.c_str(),-1,&font,r,&fmt,&brush);
    }
    void frame(float width, float height, float radius) {
        box(.3f,.3f,width-.6f,height-.6f,radius,ui.dark?0x4c596c:0xc6cfdb);
        box(1,1,width-2,height-2,radius-.7f,p.bg);
    }
    bool button(Action act, float x, float y, float w, float h) {
        auto px = [&](float v){return LONG(std::lround(v * scale));};
        ui.hits.push_back({act,{px(x),px(y),px(x+w),px(y+h)}});
        if (ui.focus == act) {
            box(x,y,w,h,6,p.blue);
            box(x+1.5f,y+1.5f,w-3,h-3,5,p.track);
        }
        return act == ui.hover || act == ui.focus;
    }
    void arrow(float x, float y, bool down, Ink ink) {
        float dir = down ? 1.f : -1.f;
        line(x,y-dir*4.4f,x,y+dir*4.4f,ink,1.45f);
        line(x-3.3f,y+dir*1.f,x,y+dir*4.4f,ink,1.45f);
        line(x+3.3f,y+dir*1.f,x,y+dir*4.4f,ink,1.45f);
    }
};

struct Values {
    Rate rates[4];
    int cpuLevel = -2, gpuLevel = -2; // Disabled. -1 means no reading yet.
    int cpuDegrees = -1, gpuDegrees = -1;
    bool cpuZone=false;
    int degrees(bool cpu) const { return cpu?cpuDegrees:gpuDegrees; }
    wstring temperature(bool cpu,bool compact=false) const {
        int value=degrees(cpu);
        if (value<0) return L"—";
        return std::to_wstring(value)+(compact?L"°":L"°C");
    }
    Values() = default;
    explicit Values(const Ui& ui) {
        const auto& s = ui.reading();
        unsigned mask = ui.config.mask;
        if (mask & Net) {
            rates[0] = formatRate(s.download,ui.config.bits);
            rates[1] = formatRate(s.upload,ui.config.bits);
        }
        if (mask & Disk) {
            rates[2] = formatRate(s.diskRead,false);
            rates[3] = formatRate(s.diskWrite,false);
        }
        auto level = [](double v) { return std::isfinite(v) && v>=0 ? int(std::lround(std::min(v,100.))) : -1; };
        if (mask & Cpu) cpuLevel = level(s.cpu);
        if (mask & Gpu) gpuLevel = level(s.gpu);
        auto celsius=[](double t) {return t>0 && t<=150 ? int(std::lround(t)) : -1;};
        if (ui.config.temperatures&Cpu) {
            cpuDegrees=celsius(s.cpuTemperature);
            cpuZone=s.cpuZone && cpuDegrees>=0;
        }
        if (ui.config.temperatures&Gpu) gpuDegrees=celsius(s.gpuTemperature);
    }
    bool same(const Values& other,unsigned metric) const {
        if (metric==Cpu) return cpuLevel==other.cpuLevel && cpuDegrees==other.cpuDegrees && cpuZone==other.cpuZone;
        if (metric==Gpu) return gpuLevel==other.gpuLevel && gpuDegrees==other.gpuDegrees;
        const int first=metric==Net?0:2;
        for (int i=first;i<first+2;++i)
            if (rates[i].number!=other.rates[i].number || rates[i].unit!=other.rates[i].unit) return false;
        return true;
    }
    bool operator==(const Values& other) const {
        return same(other,Cpu) && same(other,Gpu) && same(other,Net) && same(other,Disk);
    }
};

// One layout for the taskbar, hover strip and floating window. At a narrow
// width, shorten the unit before scaling the numbers. Never add a third row.
void drawBar(Canvas& b,const Values& v,float width,const Values* last=nullptr) {
    const auto mask = b.ui.config.mask;
    const unsigned temperatures=b.ui.config.temperatures&mask;
    const auto& p = b.p;
    const int transfers = int(bool(mask&Net))+int(bool(mask&Disk));
    const int chips = int(bool(mask&Cpu))+int(bool(mask&Gpu));
    const float ratio = width/b.ui.barWidth();
    const bool full = ratio>=.999f;
    const float pad = full?2.f:1.f;
    const float space = width-pad*2;
    float x=pad;

    auto chip = [&](bool cpu,float left,float cy,float col,float radius) {
        const bool show=(temperatures&(cpu?Cpu:Gpu)) && col>=23;
        float cx=left+col/2;
        if (show) {
            radius=std::min(radius,col*.154f);
            cx=left+radius+1.5f;
            float tx=cx+radius+1;
            b.text(v.temperature(cpu,col<43),tx,cy,col-(tx-left)-.5f,
                   col<35?10.f:11.5f,v.degrees(cpu)<0?p.sub:p.fg,true,1,true);
        }
        b.pie(cx,cy,radius,cpu?v.cpuLevel:v.gpuLevel,cpu?p.blue:p.green);
    };
    auto transfer = [&](bool net,float col) {
        const float inset = full?5.f:col>=55?3.f:col>=42?1.5f:.5f;
        const float tag = full?14.f:col>=52?12.f:9.5f;
        const int first=net?0:2;
        // At full width the symbols and units have fixed positions. Most
        // ticks only change the numbers. Compact layouts pack text together.
        const bool keepSymbols=full && last;
        const bool keepUnits=keepSymbols && v.rates[first].unit==last->rates[first].unit &&
                            v.rates[first+1].unit==last->rates[first+1].unit;
        if (keepSymbols) b.clearColumn(x+19,(keepUnits?50.f:col)-19);
        for (int i=0;i<2;++i) {
            const Rate& r = v.rates[first+i];
            float y = i?29.5f:12.5f;
            if (!keepSymbols) {
                if (net) b.arrow(x+inset+tag/2,y,!i,i?p.blue:p.green);
                else b.text(i?L"W":L"R",x+inset,y,tag,col<44?9.5f:10.5f,p.sub,true,1,true);
            }
            if (full) {
                b.text(r.number,x+20,y,28,12,p.fg,true,2,true);
                if (!keepUnits) b.text(r.unit,x+51,y+.3f,28,10.2f,p.sub);
                continue;
            }
            float left = x+inset+tag+1.2f;
            float room = col-tag-inset*2-1.5f;
            auto n=r.number;
            if (room<35 && n.size()==4 && n[2]==L'.')
                n=std::to_wstring((n[0]-L'0')*10+(n[1]-L'0')+(n[3]>=L'5'));
            auto unit = r.unit.substr(0,room>=52 ? r.unit.size() : room>=38 && r.unit.size()>3 ? 2 : 1);
            float unitWidth = unit.size()>2 ? 24.f : unit.size()==2 ? 15.f : unit==L"M" ? 8.8f : 7.f;
            unitWidth=std::min(unitWidth,room*.43f);
            b.text(n,left,y,room-unitWidth-1,col<38?10.8f:col<45?11.5f:12.f,p.fg,true,2,true);
            b.text(unit,left+room-unitWidth,y+.6f,unitWidth,9.6f,p.sub,true,0,true);
        }
    };
    if (transfers && space < transfers*(temperatures?36.f:35.f)+chips*(temperatures?28.f:23.f)) {
        if (last) b.g.Clear(color(p.bg,1));
        // Stack the two chips in one column when Explorer takes more room.
        const bool diskDots = transfers==2 && space < 68+(chips?15:0);
        const float dots = diskDots ? std::clamp(space-42.f,4.f,9.f) : 0;
        const float slot = chips ? std::clamp(space-dots-(transfers-int(diskDots))*36.f,
                                              9.f,temperatures?36.f:20.f) : 0;
        const float col = (space-slot-dots)/(transfers-int(diskDots));
        if (mask&Net) { transfer(true,col); x+=col; }
        if (chips) {
            float r=std::min(slot/2-1.f,chips==2?6.4f:8.2f);
            if (mask&Cpu) chip(true,x,chips==2?12.5f:21.f,slot,r);
            if (mask&Gpu) chip(false,x,chips==2?29.5f:21.f,slot,r);
            x+=slot;
        }
        if (diskDots) {
            const auto& sample = b.ui.reading();
            auto disk = [&](double n,float y,Ink ink) {
                float amount = n>0 ? float(std::min(1.,std::log10(1.+n/1000.)/6.)) : 0;
                b.dot(x+dots/2,y,(1.f+amount*2.5f)*dots/9,amount>0?ink:p.sub);
            };
            disk(sample.diskRead,12.5f,p.violet);
            disk(sample.diskWrite,29.5f,p.amber);
        } else if (mask&Disk) transfer(false,col);
        return;
    }
    const float chipCol = full ? float(ChipWidth) : transfers ?
                          std::clamp(space*.195f,23.f,float(ChipWidth)) : space/std::max(1,chips);
    // Keep column widths independent of the current number of digits or
    // sensor availability. Let narrower slots drop the C before the pie.
    const int thermals=int(bool(temperatures&Cpu))+int(bool(temperatures&Gpu));
    const float target=static_cast<float>((chips-thermals)*ChipWidth+thermals*TemperatureWidth);
    float chipSpace=chips*chipCol;
    if (temperatures) {
        const float share=space*target/(target+transfers*RateWidth);
        chipSpace=std::min(space-transfers*36.f,std::max(share,chips*36.f));
    }
    const float rateCol = (space-chipSpace)/std::max(1,transfers);
    for (unsigned flag=Net;flag<=Disk;flag<<=1) {
        if (!(mask&flag)) continue;
        const bool rates = flag==Net || flag==Disk;
        const float col = rates?rateCol:temperatures ?
            chipSpace*((temperatures&flag)?TemperatureWidth:ChipWidth)/target : chipCol;
        if (last && v.same(*last,flag)) {x+=col; continue;}
        const bool keepLabel=last && !rates && (flag==Gpu || v.cpuZone==last->cpuZone);
        if (last && !(rates && full)) b.clearColumn(x,col,keepLabel?19.f:0.f);
        if (rates) transfer(flag==Net,col);
        else {
            bool cpu=flag==Cpu;
            const wchar_t* label=cpu && v.cpuZone ? b.ui.config.tr(L"CPU 区",L"CPU zone") : cpu?L"CPU":L"GPU";
            if (!keepLabel) b.text(label,x+1,11.3f,col-2,col<30?9.6f:10.5f,p.sub,true,1,true);
            chip(cpu,x,28.5f,col,std::min(8.6f,col*.34f));
        }
        x+=col;
    }
}

void chart(Canvas& b, float y, double Sample::*a, double Sample::*other, Ink first, Ink second) {
    const auto& samples = b.ui.samples;
    double max = other ? 1. : 100.;
    if (other) for (const auto& s:samples) {
        max = std::max({max,s.*a,s.*other});
    }
    constexpr float x = 20, width = PanelWidth-40, h = 37;
    b.line(x,y+h,x+width,y+h,b.p.div,.8f);
    for (int i=1;i<4;i++) {
        float tick = x + width * i / 4;
        b.line(tick,y,tick,y+h,b.p.div,.55f);
    }
    auto plot = [&](double Sample::*member, Ink ink) {
        std::array<PointF, HistorySize+2> pts;
        int n = 0;
        auto flush = [&] {
            if (n >= 2) {
                pts[n] = {pts[n-1].X,y+h}; pts[n+1] = {pts[0].X,y+h};
                LinearGradientBrush fill(PointF(x,y),PointF(x,y+h),color(ink,68),color(ink,8));
                b.g.FillPolygon(&fill,pts.data(),n+2);
                Pen pen(color(ink),1.65f);
                pen.SetLineJoin(LineJoinRound);
                b.g.DrawLines(&pen,pts.data(),n);
            }
            if (n && pts[n-1].X >= x+width-1) b.dot(pts[n-1].X,pts[n-1].Y,2.6f,ink);
            n = 0;
        };
        size_t index = HistorySize-samples.size();
        for (const auto& s:samples) {
            double val = s.*member;
            if (!std::isfinite(val)) flush();
            else pts[n++] = {x+float(index)*width/(HistorySize-1),y+h-h*float(val/max)};
            ++index;
        }
        flush();
    };
    plot(a,first);
    if (other) plot(other,second);
}

void header(Canvas& b) {
    const auto& p = b.p;
    const auto& cfg = b.ui.config;
    if (b.ui.settings) {
        if (b.button(Details,10,11,32,32)) b.box(12,13,28,28,6,p.track);
        b.line(29,21,23,27,p.fg,1.9f); b.line(23,27,29,33,p.fg,1.9f);
        b.text(cfg.tr(L"设置",L"Settings"),49,27,80,16,p.fg,true);
        bool lang = b.button(Language,132,12,70,30);
        b.box(135,15,64,24,6,p.track);
        b.text(cfg.tr(L"English",L"中文"),135,27,64,12,lang?p.fg:p.blue,true,1);
        bool over = b.button(Reset,209,12,78,30);
        b.text(cfg.tr(L"恢复默认",L"Reset"),209,27,78,12,over?p.blue:p.sub,false,1);
    } else {
        b.box(18,14,26,26,7,0x1c3055);
        const Ink mint = 0x75f8d9;
        b.line(22,28,26,28,mint,2);
        b.line(26,28,29,21,mint,2);
        b.line(29,21,33,33,mint,2);
        b.line(33,33,36,25,mint,2);
        b.line(36,25,40,25,mint,2);
        b.text(L"StatBar",53,26,94,18,p.fg,true);
        b.dot(225,27,3,p.green);
        b.text(std::to_wstring(cfg.seconds)+cfg.tr(L" 秒",L" s"),234,27,42,12,p.sub);
        if (b.button(Settings,265,11,32,32)) b.box(267,13,28,28,6,p.track);
        for (int i=0;i<3;++i) {
            float cy = 21.f + i*6;
            b.line(274,cy,288,cy,p.fg);
            b.dot(i==1 ? 284.f:278.f,cy,2.4f,p.fg);
        }
    }
    if (b.button(Close,298,11,32,32)) b.box(300,13,28,28,6,p.track);
    b.line(309,22,319,32,p.sub); b.line(319,22,309,32,p.sub);
    b.line(18,53,324,53,p.div,.8f);
}

void drawDetails(Canvas& b, const Values& v) {
    const auto& p = b.p;
    const auto& cfg = b.ui.config;
    float top = 54;
    for (unsigned flag = Net; flag <= Disk; flag <<= 1) {
        if (!(b.ui.config.mask & flag)) continue;
        const bool net = flag==Net, cpu = flag==Cpu;
        float cy = top+21;
        b.text(net?cfg.tr(L"网络",L"Network"):cpu?L"CPU":flag==Gpu?L"GPU":cfg.tr(L"磁盘",L"Disk"),20,cy,65,14,p.fg,true);
        if (net || flag==Disk) {
            Ink a = net?p.green:p.violet, c = net?p.blue:p.amber;
            for (int i=0;i<2;++i) {
                const auto& r = v.rates[(net?0:2)+i];
                float x = 96.f + i*121;
                b.dot(x,cy,3,i?c:a);
                b.text(net ? (i?cfg.tr(L"上传",L"Up"):cfg.tr(L"下载",L"Down")) :
                        (i?cfg.tr(L"写入",L"Write"):cfg.tr(L"读取",L"Read")),x+7,cy,31,11.5f,p.sub,false,0,true);
                b.text(r.number+L" "+r.unit,x+39,cy,66,12.6f,p.fg,true,2,true);
            }
            chart(b,top+42,net?&Sample::download:&Sample::diskRead,
                  net?&Sample::upload:&Sample::diskWrite,a,c);
        } else {
            if (cfg.temperatures&flag) {
                if (v.degrees(cpu)>=0) {
                    Ink ink=cpu?p.blue:p.green;
                    b.box(76,cy-11,62,22,6,ink,b.ui.dark?42:24);
                    b.text(v.temperature(cpu),76,cy,62,13,ink,true,1,true);
                    if (cpu && v.cpuZone) b.text(cfg.tr(L"CPU 热区",L"CPU zone"),146,cy,88,11.5f,p.sub);
                } else {
                    const auto reason=cpu ? cfg.tr(L"未检测到 CPU 传感器或热区",L"No CPU sensor or zone")
                                          : cfg.tr(L"暂无温度数据",L"Temperature unavailable");
                    b.text(reason,76,cy,158,11.5f,p.sub,false,0,true);
                }
            }
            b.text(percent(cpu?v.cpuLevel:v.gpuLevel),230,cy,92,16,p.fg,true,2);
            chart(b,top+42,cpu?&Sample::cpu:&Sample::gpu,nullptr,cpu?p.blue:p.green,0);
        }
        top += 93;
    }
    b.line(18,top+4,324,top+4,p.div,.8f);
    auto secs = (std::max<size_t>(1,b.ui.samples.size())-1)*b.ui.config.seconds;
    wstring history = secs ? cfg.tr(L"最近 ",L"Last ")+std::to_wstring(secs)+cfg.tr(L" 秒",L" s") :
                            cfg.tr(L"正在采样",L"Sampling…");
    b.text(history,20,top+25,184,12,p.sub);
    bool over = b.button(Settings,241,top+9,87,32);
    b.text(cfg.tr(L"显示设置",L"Settings"),245,top+25,62,12.5f,over?p.fg:p.blue,false,2);
    b.line(315,top+21,319,top+25,p.blue);
    b.line(315,top+29,319,top+25,p.blue);
}

void drawSettings(Canvas& b) {
    auto& ui = b.ui;
    const auto& cfg = ui.config;
    const auto& p = b.p;
    auto label = [&](float y,const wchar_t* title) {
        b.text(title,19,y,102,12.7f,p.fg);
    };
    auto options = [&](float y, Action start, int selected, std::initializer_list<const wchar_t*> choices) {
        constexpr float x = 126, width = 198;
        float w = width / float(choices.size());
        b.box(x,y-15,width,30,7,p.track);
        int i=0;
        for (const auto* choice:choices) {
            float left=x+i*w;
            bool over=b.button(Action(int(start)+i),left+1,y-14,w-2,28);
            if (selected == i || over) b.box(left+2,y-13,w-4,26,5,p.sel,selected==i?255:140);
            b.text(choice,left,y,w,12,selected==i?p.blue:p.sub,selected==i,1);
            ++i;
        }
    };
    auto choice = [&](Action action, float x, float y, float w, const wchar_t* name, bool on, float size) {
        bool over=b.button(action,x,y,w,31);
        b.box(x+1,y+1,w-2,29,6,on?p.blue:p.track,over?200:255);
        const auto ink = ui.dark ? 0x0e2544ul : 0xfffffful;
        if (on) {
            b.line(x+11,y+15,x+14,y+18,ink,1.6f);
            b.line(x+14,y+18,x+20,y+12,ink,1.6f);
        }
        b.text(name,x+(on?18:0),y+15.5f,on?w-20:w,size,on?ink:p.sub,true,1,true);
    };
    const wchar_t* names[] = {cfg.tr(L"网络",L"Network"),L"CPU",L"GPU",cfg.tr(L"磁盘",L"Disk")};
    for (int i=0;i<4;++i)
        choice(Action(Network+i),18.f+i*78,69,72,names[i],(cfg.mask&(1u<<i))!=0,cfg.english&&i==0?11.f:12.5f);
    label(125,cfg.tr(L"温度 (°C)",L"Temperature (°C)"));
    choice(CpuDegrees,125,110,98,L"CPU",(cfg.temperatures&Cpu)!=0,12.5f);
    choice(GpuDegrees,227,110,98,L"GPU",(cfg.temperatures&Gpu)!=0,12.5f);
    b.text(cfg.tr(L"支持 Windows CPU 热区、Core Temp 和 HWiNFO",
                  L"Supports Windows CPU zones, Core Temp and HWiNFO."),19,155,305,11.5f,p.sub,false,0,true);
    label(186,cfg.tr(L"刷新间隔",L"Refresh interval"));
    options(186,OneSecond,cfg.seconds==1?0:cfg.seconds==2?1:cfg.seconds==5?2:3,
            {cfg.tr(L"1 秒",L"1 s"),cfg.tr(L"2 秒",L"2 s"),cfg.tr(L"5 秒",L"5 s"),cfg.tr(L"10 秒",L"10 s")});
    label(225,cfg.tr(L"网速单位",L"Network units"));
    options(225,Bytes,cfg.bits,{cfg.tr(L"字节 B/s",L"Bytes (B/s)"),cfg.tr(L"比特 b/s",L"Bits (b/s)")});
    label(264,cfg.tr(L"网络适配器",L"Adapter"));
    bool over = b.button(Interface,126,249,198,30);
    b.box(127,250,196,28,6,p.track);
    b.text(ui.adapterName,137,264,157,12,over?p.blue:p.fg);
    b.line(302,262,306,266,p.sub); b.line(306,266,310,262,p.sub);
    b.line(18,291,324,291,p.div,.8f);
    label(318,cfg.tr(L"显示大小",L"Size"));
    options(318,Small,cfg.scale==90?0:cfg.scale==100?1:2,
            {cfg.tr(L"紧凑",L"Small"),cfg.tr(L"标准",L"Default"),cfg.tr(L"放大",L"Large")});
    label(357,cfg.tr(L"外观",L"Theme"));
    options(357,System,int(cfg.theme),{cfg.tr(L"系统",L"System"),cfg.tr(L"浅色",L"Light"),cfg.tr(L"深色",L"Dark")});
    label(396,cfg.tr(L"停靠位置",L"Position"));
    options(396,Corner,cfg.position==Position::Weather?2:cfg.position==Position::Custom?-1:int(cfg.position),
            {cfg.tr(L"悬浮",L"Float"),cfg.tr(L"靠托盘",L"Tray"),cfg.tr(L"靠天气",L"Weather")});
    const wchar_t* hint = cfg.position==Position::Auto || cfg.position==Position::Weather ?
        (ui.inTaskbar ? cfg.tr(L"已停靠，宽度随可用空间调整",L"Fits the available taskbar space") :
                        cfg.tr(L"空间不足时自动移到右下角",L"Floats when space is limited")) :
        cfg.tr(L"按住状态栏拖动，可自定义位置",L"Drag the bar to reposition it");
    b.text(hint,19,429,193,11.5f,p.sub);
    bool sys = b.button(TaskbarOptions,216,415,108,28);
    b.text(cfg.tr(L"系统任务栏设置",L"Taskbar settings"),216,429,106,11.5f,sys?p.fg:p.blue,false,2);
    b.line(18,450,324,450,p.div,.8f);
    auto toggle = [&](float y,Action act,const wchar_t* title,bool on) {
        bool hot=b.button(act,16,y-16,310,32);
        b.text(title,19,y,245,12.7f,hot?p.blue:p.fg);
        b.box(287,y-10,36,20,10,on?p.blue:p.sub,on?255:130);
        b.dot(on?313.f:297.f,y,7,0xffffff);
    };
    toggle(475,Fullscreen,cfg.tr(L"全屏时隐藏并暂停",L"Hide and pause in full screen"),cfg.hideFullscreen);
    toggle(511,ClickThrough,cfg.tr(L"鼠标穿透（从托盘打开设置）",L"Click-through (use tray for settings)"),cfg.passThrough);
    toggle(547,Startup,cfg.tr(L"登录 Windows 时启动",L"Start with Windows"),ui.startup);
}
} // namespace

int Ui::barWidth() const {
    auto width=[&](unsigned flag) {
        return !(config.mask&flag) ? 0 : (config.temperatures&flag)?TemperatureWidth:ChipWidth;
    };
    return 4 + ((config.mask & Net)?RateWidth:0) + width(Cpu)+width(Gpu) + ((config.mask & Disk)?RateWidth:0);
}
int Ui::panelHeight() const {
    if (settings) return 578;
    int rows = 0;
    for (unsigned flag=Net;flag<=Disk;flag<<=1) if (config.mask&flag) ++rows;
    return 102+93*rows;
}
Action Ui::hit(int x, int y) const {
    for (auto& item:hits) if (PtInRect(&item.box,{x,y})) return item.action;
    return None;
}
struct Surface::Cache {
    TextCache text;
    Values last;
};
Surface::Surface() = default;
Surface::~Surface() { clear(); }
void Surface::clear() {
    removeMirror();
    releaseBuffer();
}
void Surface::releaseBuffer() {
    cache.reset();
    if (dc) {
        if (previous) SelectObject(dc, previous);
        DeleteDC(dc);
    }
    if (bitmap) DeleteObject(bitmap);
    dc = nullptr; bitmap = nullptr; previous = nullptr; pixels = nullptr;
    width = height = 0;
}
bool Surface::resize(int w,int h) {
    if (w==width && h==height && pixels) return true;
    releaseBuffer();
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    dc = CreateCompatibleDC(nullptr);
    bitmap = CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
    if (!dc || !bitmap || !pixels) { releaseBuffer(); return false; }
    previous = SelectObject(dc, bitmap);
    if (!previous) { releaseBuffer(); return false; }
    width = w; height = h;
    return true;
}
bool Surface::draw(HWND window,int x,int y,float scale,Ui& ui,bool panel,bool force,
                   int compactWidth,bool docked) {
    int w = panel?PanelWidth:compactWidth?compactWidth:ui.barWidth(), h = panel?ui.panelHeight():BarHeight;
    if (!resize(int(std::ceil(w*scale)),int(std::ceil(h*scale)))) return false;
    if (!cache) { cache = std::make_unique<Cache>(); force=true; }
    Values v = panel && ui.settings ? Values{} : Values(ui);
    if (!panel && !force && cache->last==v) return true;
    const bool transparent = !panel && docked && ui.config.theme==Theme::System;
    {
        Gdiplus::Bitmap buffer(width,height,width*4,PixelFormat32bppPARGB,static_cast<BYTE*>(pixels));
        const bool reuse=transparent && !force;
        Canvas canvas(buffer,ui,scale,cache->text,transparent,reuse);
        if (panel) {
            ui.hits.clear();
            canvas.frame(float(w),float(h),14);
            header(canvas);
            if (ui.settings) drawSettings(canvas);
            else drawDetails(canvas,v);
        } else {
            if (!transparent) canvas.frame(float(w),BarHeight,9);
            drawBar(canvas,v,float(w),reuse?&cache->last:nullptr);
        }
    }
    POINT dest{x,y};
    if (!present(window,&dest)) return false;
    if (!panel) {
        cache->last = std::move(v);
        mirrorDirty = true;
    }
    return true;
}
bool Surface::present(HWND window,POINT* dest) const {
    POINT src{};
    SIZE size{width,height};
    BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    return UpdateLayeredWindow(window,nullptr,dest,&size,dc,&src,0,&blend,ULW_ALPHA)!=FALSE;
}
void Surface::removeMirror() {
    rejectedParent=nullptr;
    if (!mirror) return;
    HWND old=mirror;
    mirror=nullptr;
    if (GetWindowThreadProcessId(old,nullptr)==GetCurrentThreadId()) DestroyWindow(old);
}
void Surface::hideMirror() {
    // Repeated Windows key presses can raise the taskbar before a new
    // child would be accepted. Reuse this hidden one during a short burst.
    if (mirror && GetWindowThreadProcessId(mirror,nullptr)==GetCurrentThreadId() &&
        IsWindowVisible(mirror)) {
        ShowWindow(mirror,SW_HIDE);
        mirrorDirty=true;
    }
}
void Surface::showInTaskbar(HWND taskbar,POINT position) {
    if (!taskbar) {
        removeMirror();
        return;
    }
    if (mirror && (GetWindowThreadProcessId(mirror,nullptr)!=GetCurrentThreadId() ||
                   GetParent(mirror)!=taskbar)) removeMirror();
    if (rejectedParent==taskbar) return;
    RECT bounds{position.x,position.y,position.x+width,position.y+height},current{};
    const bool inPlace=mirror && IsWindowVisible(mirror) && GetTopWindow(taskbar)==mirror &&
                       GetWindowRect(mirror,&current) && EqualRect(&bounds,&current);
    if (inPlace && !mirrorDirty) return;

    // Start temporarily elevates the taskbar above desktop overlays. Keep the
    // original window and its input handling intact. Only share its rendered
    // pixels with a mouse-transparent child in the taskbar.
    if (!inPlace) MapWindowPoints(nullptr,taskbar,reinterpret_cast<POINT*>(&bounds),2);
    if (!mirror) {
        if (IsHungAppWindow(taskbar)) return;
        constexpr DWORD ex=WS_EX_LAYERED|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_NOPARENTNOTIFY;
        mirror=CreateWindowExW(ex,L"Static",nullptr,WS_CHILD|WS_DISABLED|WS_CLIPSIBLINGS,
                               bounds.left,bounds.top,width,height,taskbar,nullptr,GetModuleHandleW(nullptr),nullptr);
        // If StatBar started after the shell raised the taskbar, wait for
        // the next opening instead of retrying on each reorder or sample.
        if (!mirror) {
            if (GetLastError()==ERROR_ACCESS_DENIED) rejectedParent=taskbar;
            return;
        }
        mirrorDirty=true;
    }
    // A foreground event can arrive before the first frame after a pause.
    // Reserve the child then, but never expose an unpainted window.
    if (!dc) return;
    if (mirrorDirty && !present(mirror,nullptr)) return;
    // Updating readings alone must not restack Explorer's windows.
    if (!inPlace && !SetWindowPos(mirror,HWND_TOP,bounds.left,bounds.top,width,height,
                                  SWP_NOACTIVATE|SWP_SHOWWINDOW)) return;
    mirrorDirty=false;
}
} // namespace statbar
