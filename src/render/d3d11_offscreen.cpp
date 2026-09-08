#include "render/d3d11_offscreen.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace reburn::render {
using Microsoft::WRL::ComPtr;
namespace {
void Check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) throw std::runtime_error(std::string(operation) + " HRESULT=" + std::to_string(uint32_t(hr)));
}
ComPtr<ID3DBlob> Compile(const char* source, const char* entry, const char* profile) {
    ComPtr<ID3DBlob> code, errors;
    HRESULT hr = D3DCompile(source, std::strlen(source), nullptr, nullptr, nullptr,
        entry, profile, D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
    if (FAILED(hr) && errors) throw std::runtime_error(std::string(
        static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize()));
    Check(hr, "compile shader"); return code;
}
}
std::vector<uint8_t> RenderOffscreen(const Draw& draw, uint32_t width, uint32_t height, bool software) {
    Frame frame; frame.width=width; frame.height=height;
    Submission submission; submission.draw=draw; frame.submissions.push_back(std::move(submission));
    return RenderOffscreen(frame,software);
}
std::vector<uint8_t> RenderOffscreen(const Frame& frame, bool software) {
    ValidateFrame(frame);
    const auto width=frame.width, height=frame.height;
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    const D3D_FEATURE_LEVEL requested = D3D_FEATURE_LEVEL_11_0;
    Check(D3D11CreateDevice(nullptr, software ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE,
        nullptr, 0, &requested, 1, D3D11_SDK_VERSION, &device, nullptr, &context), "create D3D11 device");
    const char* shader =
        "struct V {float4 p:POSITION; float4 c:COLOR; float2 uv:TEXCOORD;};"
        "struct P {float4 p:SV_POSITION; float4 c:COLOR; float2 uv:TEXCOORD;};"
        "Texture2D tex:register(t0); SamplerState samp:register(s0);"
        "P vs(V v){P p;p.p=v.p;p.c=v.c;p.uv=v.uv;return p;}"
        "float4 ps(P p):SV_TARGET{return p.c*tex.Sample(samp,p.uv);}";
    auto vs = Compile(shader, "vs", "vs_5_0"), ps = Compile(shader, "ps", "ps_5_0");
    ComPtr<ID3D11VertexShader> vertexShader; ComPtr<ID3D11PixelShader> pixelShader;
    Check(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vertexShader), "create VS");
    Check(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &pixelShader), "create PS");
    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,32,D3D11_INPUT_PER_VERTEX_DATA,0}};
    ComPtr<ID3D11InputLayout> layout;
    Check(device->CreateInputLayout(elements, 3, vs->GetBufferPointer(), vs->GetBufferSize(), &layout), "create input layout");
    auto buffer = [&](const void* data, UINT bytes, UINT bind) {
        D3D11_BUFFER_DESC desc{}; desc.ByteWidth = bytes; desc.Usage = D3D11_USAGE_IMMUTABLE; desc.BindFlags = bind;
        D3D11_SUBRESOURCE_DATA initial{}; initial.pSysMem = data; ComPtr<ID3D11Buffer> result;
        Check(device->CreateBuffer(&desc, &initial, &result), "create draw buffer"); return result;
    };
    D3D11_TEXTURE2D_DESC td{}; td.Width=width; td.Height=height; td.MipLevels=1; td.ArraySize=1;
    td.Format=DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count=1; td.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target, staging;
    Check(device->CreateTexture2D(&td, nullptr, &target), "create target");
    ComPtr<ID3D11RenderTargetView> rtv;
    Check(device->CreateRenderTargetView(target.Get(), nullptr, &rtv), "create RTV");
    td.BindFlags=0; td.Usage=D3D11_USAGE_STAGING; td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    Check(device->CreateTexture2D(&td, nullptr, &staging), "create readback");
    D3D11_RASTERIZER_DESC rd{}; rd.FillMode=D3D11_FILL_SOLID; rd.CullMode=D3D11_CULL_NONE; rd.DepthClipEnable=TRUE; rd.ScissorEnable=TRUE;
    ComPtr<ID3D11RasterizerState> raster;
    Check(device->CreateRasterizerState(&rd, &raster), "create raster state");
    context->RSSetState(raster.Get());
    D3D11_VIEWPORT viewport{0,0,float(width),float(height),0,1}; context->RSSetViewports(1,&viewport);
    auto* view=rtv.Get(); context->OMSetRenderTargets(1,&view,nullptr);
    context->ClearRenderTargetView(view,frame.clear);
    context->IASetInputLayout(layout.Get()); context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vertexShader.Get(),nullptr,0); context->PSSetShader(pixelShader.Get(),nullptr,0);
    for (const auto& submission : frame.submissions) {
        const auto& draw=submission.draw;
        auto vertices=buffer(draw.vertices.data(),UINT(draw.vertices.size()*sizeof(Vertex)),D3D11_BIND_VERTEX_BUFFER);
        auto indices=buffer(draw.indices.data(),UINT(draw.indices.size()*sizeof(uint32_t)),D3D11_BIND_INDEX_BUFFER);
        UINT stride=sizeof(Vertex), offset=0; auto* vb=vertices.Get(); context->IASetVertexBuffers(0,1,&vb,&stride,&offset);
        context->IASetIndexBuffer(indices.Get(),DXGI_FORMAT_R32_UINT,0);
        const uint8_t white[]{255,255,255,255};
        // An untextured draw explicitly modulates by white; missing requested
        // textures are never replaced by this identity texture.
        D3D11_TEXTURE2D_DESC texDesc{}; texDesc.Width=submission.texture ? submission.texture->width : 1;
        texDesc.Height=submission.texture ? submission.texture->height : 1;
        texDesc.ArraySize=1; texDesc.MipLevels=1; texDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        texDesc.SampleDesc.Count=1; texDesc.Usage=D3D11_USAGE_IMMUTABLE; texDesc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA texData{}; texData.pSysMem=submission.texture ? submission.texture->pixels.data() : white;
        texData.SysMemPitch=texDesc.Width*4;
        ComPtr<ID3D11Texture2D> texture; ComPtr<ID3D11ShaderResourceView> srv;
        Check(device->CreateTexture2D(&texDesc,&texData,&texture),"upload texture");
        Check(device->CreateShaderResourceView(texture.Get(),nullptr,&srv),"create texture view");
        auto* resource=srv.Get(); context->PSSetShaderResources(0,1,&resource);
        D3D11_SAMPLER_DESC sd{}; sd.Filter=submission.filter==Filter::Point ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD=0;
        sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
        ComPtr<ID3D11SamplerState> sampler; Check(device->CreateSamplerState(&sd,&sampler),"create sampler");
        auto* sam=sampler.Get(); context->PSSetSamplers(0,1,&sam);
        D3D11_BLEND_DESC bd{}; auto& blend=bd.RenderTarget[0];
        blend.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        blend.BlendEnable=submission.blend==Blend::StraightAlpha;
        blend.SrcBlend=D3D11_BLEND_SRC_ALPHA; blend.DestBlend=D3D11_BLEND_INV_SRC_ALPHA; blend.BlendOp=D3D11_BLEND_OP_ADD;
        blend.SrcBlendAlpha=D3D11_BLEND_ONE; blend.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA; blend.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        ComPtr<ID3D11BlendState> blendState; Check(device->CreateBlendState(&bd,&blendState),"create blend state");
        context->OMSetBlendState(blendState.Get(),nullptr,0xffffffff);
        const auto clip=submission.clip.value_or(ClipRect{0,0,int32_t(width),int32_t(height)});
        const D3D11_RECT rect{clip.left,clip.top,clip.right,clip.bottom}; context->RSSetScissorRects(1,&rect);
        context->DrawIndexed(UINT(draw.indices.size()),0,0);
    }
    context->CopyResource(staging.Get(),target.Get());
    std::vector<uint8_t> pixels(size_t(width)*height*4);
    D3D11_MAPPED_SUBRESOURCE mapped{}; Check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped), "read pixels");
    for (uint32_t y=0; y<height; ++y) std::memcpy(pixels.data()+size_t(y)*width*4,
        static_cast<const uint8_t*>(mapped.pData)+size_t(y)*mapped.RowPitch,size_t(width)*4);
    context->Unmap(staging.Get(),0); return pixels;
}
}
