// Compare the real strip renderer with and without reuse, entirely offscreen.
#include "../src/ui.cpp"
#include <cassert>
#include <cstdio>

namespace statbar {
namespace {
void checkStrip(Ui& ui,float scale,int width) {
    const int w=int(std::ceil(width*scale)),h=int(std::ceil(BarHeight*scale));
    std::vector<DWORD> pixels(w*h),reference(w*h);
    TextCache cache,fresh;
    Values previous;
    for (int step=0;step<8;++step) {
        ui.preview={step==0?NAN:step==4?100.:53.,step==4?99.:5.,
                    step==2?999000000.:step==1?999.:45.,step==5?999999.:step==4?99500.:5500.,
                    step==7?0.:step==5?10900000.:2560000.,step==1?NAN:2000.,step==6?NAN:step==3?104.:43.,
                    step==3?50.:42.,step==1 || step==2};
        Values current(ui);
        auto render=[&](DWORD* target,TextCache& fonts,bool reuse) {
            Bitmap image(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(target));
            Canvas canvas(image,ui,scale,fonts,true,reuse);
            drawBar(canvas,current,float(width),reuse?&previous:nullptr);
        };
        render(pixels.data(),cache,step!=0);
        render(reference.data(),fresh,false);
        assert(pixels==reference);
        previous=std::move(current);
    }
}
}
}

void renderTests() {
    using namespace statbar;
    ULONG_PTR token{};
    Gdiplus::GdiplusStartupInput input;
    assert(Gdiplus::GdiplusStartup(&token,&input,nullptr)==Gdiplus::Ok);
    Ui ui;
    ui.inTaskbar=true;
    for (float scale:{.88f,.9f,1.f,1.25f,1.5f,1.75f,2.f,2.875f,3.f}) for (bool temperatures:{false,true}) {
        ui.dark=temperatures;
        ui.config.english=scale>1.25f;
        ui.config.temperatures=temperatures?Cpu|Gpu:0;
        for (int width:{ui.barWidth(),149,81}) checkStrip(ui,scale,width);
    }
    Gdiplus::GdiplusShutdown(token);
    puts("Partial strip repaints match full renders.");
}
