#include "render/d3d11_offscreen.h"
#include <iostream>
#include <cstring>
#include <stdexcept>
using namespace reburn::render;
void Require(bool v) { if (!v) throw std::runtime_error("D3D11 pixel assertion failed"); }
int main(int argc, char**) {
    try {
        Draw draw{{
            {{-0.5f,0.5f,0.5f,1},{1,0,0,1},{0,0}},
            {{0.5f,0.5f,0.5f,1},{1,0,0,1},{0,0}},
            {{-0.5f,-0.5f,0.5f,1},{1,0,0,1},{0,0}},
            {{0.5f,-0.5f,0.5f,1},{1,0,0,1},{0,0}}}, {0,1,2,2,1,3}};
        // Feed the backend through the guest-format decoder as well as directly.
        uint8_t guest[112]{};
        const float xy[4][2]{{15.5f,11.5f},{47.5f,11.5f},{15.5f,35.5f},{47.5f,35.5f}};
        auto word = [&](size_t at,uint32_t value) {
            for (size_t b=0;b<4;++b) guest[at+b]=uint8_t(value>>(8*b));
        };
        auto real = [&](size_t at,float value) { uint32_t bits; std::memcpy(&bits,&value,4); word(at,bits); };
        for (size_t i=0;i<4;++i) {
            real(i*28,xy[i][0]); real(i*28+4,xy[i][1]); real(i*28+8,0.5f);
            real(i*28+12,1); word(i*28+16,0xffff0000);
        }
        const auto decoded=DecodeIm2D(guest,sizeof(guest),4,4,64,48);
        for (auto dimensions : {std::pair<uint32_t,uint32_t>{64,48},{1920,1080}}) {
            auto w=dimensions.first, h=dimensions.second;
            auto pixels=RenderOffscreen(draw,w,h,argc==1);
            Require(pixels==RenderOffscreen(decoded,w,h,argc==1));
            size_t red=0;
            for (uint32_t y=0;y<h;++y) for (uint32_t x=0;x<w;++x) {
                const size_t p=(size_t(y)*w+x)*4;
                const bool inside=x>=w/4 && x<w*3/4 && y>=h/4 && y<h*3/4;
                Require(pixels[p]==(inside?255:0) && pixels[p+1]==0 && pixels[p+2]==0 && pixels[p+3]==255);
                red+=inside;
            }
            std::cout<<w<<'x'<<h<<": "<<red<<" red pixels, full buffer verified\n";
        }
        draw.indices[0]=99;
        bool rejected=false; try { (void)RenderOffscreen(draw,64,48,true); }
        catch (const std::invalid_argument&) { rejected=true; } Require(rejected);
        return 0;
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
