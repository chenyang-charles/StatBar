// Capture the same GDI+ surfaces as the app with deterministic demo samples.
// This tool never captures the desktop, user settings or live counters.
// Run in an x64 Visual Studio prompt at the repository root after build.cmd:
// cl /nologo /std:c++17 /utf-8 /EHsc /O2 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Fobuild\ /Febuild\screenshots.exe tools\screenshots.cpp src\config.cpp user32.lib gdi32.lib gdiplus.lib shell32.lib advapi32.lib
#include "../src/ui.cpp"
#include <filesystem>
#include <random>
#include <stdexcept>

namespace statbar {
namespace {
void fillHistory(Ui& ui) {
    std::mt19937 random(719);
    auto noise=[&]{return double(random()%1000)/1000.;};
    for (int i=0;i<int(HistorySize);++i) {
        auto wave=[&](double center,double width) {
            double t=(i-center)/width;
            return std::exp(-t*t);
        };
        double transfer=wave(14,6)+.86*wave(37,8)+.68*wave(61,6);
        double upload=wave(22,4)+.84*wave(49,5);
        double cpu=9+29*transfer+32*wave(27,2.5)+12*noise()+13*wave(48,3);
        double gpu=5+11*noise()+48*wave(18,4)+58*wave(47,8)+12*wave(58,3);
        auto down=(.4+(30+18*noise())*transfer)*1e6;
        auto up=(.8+noise()+(12+6*noise())*upload)*1e6;
        auto read=(2+noise()*5+wave(22,4)*92+wave(36,1.4)*176+wave(52,3)*94)*1e6;
        auto write=(2+(18+noise()*27)*transfer+14*upload)*1e6;
        ui.samples.push_back({cpu,gpu,down,up,read,write});
    }
    ui.samples.back()={38,24,24600000,1850000,8700000,32100000,57,43};
}

void capture(Ui& ui,const std::wstring& name,bool panel) {
    const int w=panel?PanelWidth:ui.barWidth(), h=panel?ui.panelHeight():BarHeight;
    const int scale=panel?2:3;
    Bitmap image(w*scale,h*scale,PixelFormat32bppPARGB);
    {
        TextCache cache;
        Canvas canvas(image,ui,float(scale),cache,false);
        canvas.frame(float(w),float(h),panel?14.f:9.f);
        Values values(ui);
        if (!panel) drawBar(canvas,values,float(w));
        else {
            ui.hits.clear();
            header(canvas);
            if (ui.settings) drawSettings(canvas);
            else drawDetails(canvas,values);
        }
    }
    const CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
    auto path=L"docs\\images\\"+name+L".png";
    if (image.Save(path.c_str(),&png,nullptr)!=Ok) throw std::runtime_error("PNG export failed");
}
void gallery() {
    std::filesystem::create_directories(L"docs/images");
    Ui ui;
    ui.inTaskbar=true;
    fillHistory(ui);
    for (bool dark:{false,true}) {
        ui.dark=dark;
        ui.config.temperatures=0;
        capture(ui,dark?L"bar-dark":L"bar-light",false);
        ui.config.temperatures=Cpu|Gpu;
        if (dark) capture(ui,L"bar-temperature",false);
        for (bool english:{false,true}) {
            ui.config.english=english;
            ui.adapterName=ui.config.tr(L"自动选择",L"Automatic");
            ui.settings=dark;
            capture(ui,std::wstring(dark?L"settings":L"overview")+(english?L"-en":L"-zh"),true);
        }
    }
}
}
}

int main() {
    ULONG_PTR token{};
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok) return 1;
    statbar::gallery();
    Gdiplus::GdiplusShutdown(token);
}
