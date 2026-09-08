#include "render/im2d.h"
#include "render/frame.h"
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace reburn::render;
void Require(bool value) { if (!value) throw std::runtime_error("Im2D assertion failed"); }
int main() {
    try {
        uint8_t data[112]{};
        auto word = [&](size_t at, uint32_t value) {
            for (size_t b=0; b<4; ++b) data[at+b]=uint8_t(value>>(b*8));
        };
        auto real = [&](size_t at, float value) { uint32_t w; std::memcpy(&w,&value,4); word(at,w); };
        for (size_t i=0; i<4; ++i) { real(i*28,-0.5f); real(i*28+4,-0.5f); real(i*28+12,0.5f); word(i*28+16,0x80402010); }
        auto d=DecodeIm2D(data,sizeof(data),4,4,640,480);
        Require(d.indices==std::vector<uint32_t>({0,1,2,2,1,3}));
        Require(d.vertices[0].position[0]==-2 && d.vertices[0].position[1]==2 && d.vertices[0].position[3]==2);
        Require(d.vertices[0].color[0]==64.f/255 && d.vertices[0].color[3]==128.f/255);
        Require(DecodeIm2D(data,sizeof(data),4,5,640,480).indices==std::vector<uint32_t>({0,1,2,0,2,3}));
        auto rejects = [&](size_t size,uint32_t count,uint32_t prim,float width) {
            bool rejected=false; try { (void)DecodeIm2D(data,size,count,prim,width,480); }
            catch (const std::invalid_argument&) { rejected=true; } Require(rejected);
        };
        rejects(83,3,3,640); rejects(112,4,3,640); rejects(112,3,1,640);
        rejects(112,3,3,0); rejects(112,3,3,std::numeric_limits<float>::infinity());
        rejects(112,0xffffffff,4,640);
        real(12,0); rejects(112,3,3,640);
        real(12,std::numeric_limits<float>::denorm_min()); rejects(112,3,3,640);
        real(12,1); real(0,std::numeric_limits<float>::quiet_NaN()); rejects(112,3,3,640);
        Frame frame; frame.width=64; frame.height=48; ValidateFrame(frame);
        Submission submission; submission.draw=d; frame.submissions.push_back(submission); ValidateFrame(frame);
        auto badFrame = [&](Frame invalid) {
            bool rejected=false; try { ValidateFrame(invalid); } catch (const std::invalid_argument&) { rejected=true; }
            Require(rejected);
        };
        auto invalid=frame; invalid.submissions[0].texture=TextureRgba8{2,2,{0}}; badFrame(invalid);
        invalid=frame; invalid.submissions[0].filter=static_cast<Filter>(999); badFrame(invalid);
        invalid=frame; invalid.submissions[0].blend=static_cast<Blend>(999); badFrame(invalid);
        invalid=frame; invalid.submissions[0].clip=ClipRect{0,0,65,48}; badFrame(invalid);
        invalid=frame; invalid.submissions[0].draw.vertices[0].uv[0]=std::numeric_limits<float>::infinity(); badFrame(invalid);
        invalid=frame; invalid.clear[0]=-1; badFrame(invalid);
        std::cout << "Im2D layout, topology, clip conversion and rejection tests passed\n";
        return 0;
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
