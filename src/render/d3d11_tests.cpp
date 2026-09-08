#include "render/d3d11_offscreen.h"
#include <iostream>
#include <cstring>
#include <cstdlib>
#include <utility>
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
        draw.indices[0]=0;
        for (size_t i=0;i<4;++i) {
            draw.vertices[i].position[0]*=2; draw.vertices[i].position[1]*=2;
            for (auto& c : draw.vertices[i].color) c=1;
            draw.vertices[i].uv[0]=float(i%2); draw.vertices[i].uv[1]=float(i/2);
        }
        Frame frame; frame.width=8; frame.height=8;
        Submission textured; textured.draw=draw;
        textured.texture=TextureRgba8{2,2,{255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,255,255}};
        frame.submissions.push_back(textured);
        auto pixels=RenderOffscreen(frame,argc==1);
        for (uint32_t y=0;y<8;++y) for (uint32_t x=0;x<8;++x) {
            size_t texel=((y>=4?2:0)+(x>=4?1:0))*4, pixel=(y*8+x)*4;
            for (size_t c=0;c<4;++c) Require(pixels[pixel+c]==textured.texture->pixels[texel+c]);
        }
        // Transparent second draw, clipped to the left half. Verify ordering and
        // state reset with a third opaque draw restricted to the top row.
        Submission overlay; overlay.draw=draw; overlay.blend=Blend::StraightAlpha;
        overlay.clip=ClipRect{0,0,4,8};
        for (auto& v : overlay.draw.vertices) { v.color[0]=1; v.color[1]=v.color[2]=0; v.color[3]=0.5f; }
        frame.submissions.push_back(overlay);
        Submission top; top.draw=draw; top.clip=ClipRect{0,0,8,1};
        frame.submissions.push_back(top);
        pixels=RenderOffscreen(frame,argc==1);
        for (uint32_t y=0;y<8;++y) for (uint32_t x=0;x<8;++x) {
            size_t texel=((y>=4?2:0)+(x>=4?1:0))*4, pixel=(y*8+x)*4;
            for (size_t c=0;c<4;++c) {
                int expected=textured.texture->pixels[texel+c];
                if (x<4 && c<3) expected=(expected+(c==0?255:0)+1)/2;
                if (y==0) expected=255;
                Require(std::abs(int(pixels[pixel+c])-expected)<=1);
            }
        }
        frame.submissions.resize(1);
        frame.submissions[0].filter=Filter::Linear;
        for (auto& v : frame.submissions[0].draw.vertices) v.uv[0]=v.uv[1]=0.5f;
        pixels=RenderOffscreen(frame,argc==1);
        for (size_t i=0;i<pixels.size();++i) Require(std::abs(int(pixels[i])-(i%4==3?255:128))<=1);
        frame.submissions.clear(); frame.clear[1]=1;
        pixels=RenderOffscreen(frame,argc==1);
        for (size_t i=0;i<pixels.size();++i) Require(pixels[i]==(i%4==1 || i%4==3?255:0));
        const auto clearPixels=pixels;
        textured.texture=TextureRgba8{1,1,{255,0,0,0}};
        textured.blend=Blend::StraightAlpha; frame.submissions.push_back(textured);
        Require(RenderOffscreen(frame,argc==1)==clearPixels);
        frame.submissions[0].blend=Blend::Opaque;
        frame.submissions[0].clip=ClipRect{4,0,4,8};
        Require(RenderOffscreen(frame,argc==1)==clearPixels);
        std::cout<<"Texture orientation, point/linear sampling, alpha blending, clipping, draw ordering and clear-only frame verified\n";
        return 0;
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
