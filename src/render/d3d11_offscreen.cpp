#include "render/d3d11_offscreen.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>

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
    if (!width || !height || width > 4096 || height > 4096 || draw.vertices.empty() ||
        draw.indices.empty() || draw.indices.size() % 3 ||
        draw.vertices.size() > 1048576 || draw.indices.size() > 3145728)
        throw std::invalid_argument("invalid offscreen draw dimensions/counts");
    for (auto index : draw.indices) if (index >= draw.vertices.size()) throw std::invalid_argument("draw index out of bounds");
    for (const auto& v : draw.vertices) {
        for (float f : v.position) if (!std::isfinite(f)) throw std::invalid_argument("invalid position");
        for (float f : v.color) if (!std::isfinite(f)) throw std::invalid_argument("invalid color");
        if (v.position[3] <= 0) throw std::invalid_argument("invalid clip w");
    }
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    const D3D_FEATURE_LEVEL requested = D3D_FEATURE_LEVEL_11_0;
    Check(D3D11CreateDevice(nullptr, software ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE,
        nullptr, 0, &requested, 1, D3D11_SDK_VERSION, &device, nullptr, &context), "create D3D11 device");
    const char* shader =
        "struct V {float4 p:POSITION; float4 c:COLOR; float2 uv:TEXCOORD;};"
        "struct P {float4 p:SV_POSITION; float4 c:COLOR;};"
        "P vs(V v){P p;p.p=v.p;p.c=v.c;return p;}"
        "float4 ps(P p):SV_TARGET{return p.c;}";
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
    auto vertices = buffer(draw.vertices.data(), UINT(draw.vertices.size()*sizeof(Vertex)), D3D11_BIND_VERTEX_BUFFER);
    auto indices = buffer(draw.indices.data(), UINT(draw.indices.size()*sizeof(uint32_t)), D3D11_BIND_INDEX_BUFFER);
    D3D11_TEXTURE2D_DESC td{}; td.Width=width; td.Height=height; td.MipLevels=1; td.ArraySize=1;
    td.Format=DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count=1; td.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target, staging;
    Check(device->CreateTexture2D(&td, nullptr, &target), "create target");
    ComPtr<ID3D11RenderTargetView> rtv;
    Check(device->CreateRenderTargetView(target.Get(), nullptr, &rtv), "create RTV");
    td.BindFlags=0; td.Usage=D3D11_USAGE_STAGING; td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    Check(device->CreateTexture2D(&td, nullptr, &staging), "create readback");
    D3D11_RASTERIZER_DESC rd{}; rd.FillMode=D3D11_FILL_SOLID; rd.CullMode=D3D11_CULL_NONE; rd.DepthClipEnable=TRUE;
    ComPtr<ID3D11RasterizerState> raster;
    Check(device->CreateRasterizerState(&rd, &raster), "create raster state");
    context->RSSetState(raster.Get());
    D3D11_VIEWPORT viewport{0,0,float(width),float(height),0,1}; context->RSSetViewports(1,&viewport);
    auto* view=rtv.Get(); context->OMSetRenderTargets(1,&view,nullptr);
    const float clear[]{0,0,0,1}; context->ClearRenderTargetView(view,clear);
    context->IASetInputLayout(layout.Get()); context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    UINT stride=sizeof(Vertex), offset=0; auto* vb=vertices.Get(); context->IASetVertexBuffers(0,1,&vb,&stride,&offset);
    context->IASetIndexBuffer(indices.Get(),DXGI_FORMAT_R32_UINT,0);
    context->VSSetShader(vertexShader.Get(),nullptr,0); context->PSSetShader(pixelShader.Get(),nullptr,0);
    context->DrawIndexed(UINT(draw.indices.size()),0,0);
    context->CopyResource(staging.Get(),target.Get());
    std::vector<uint8_t> pixels(size_t(width)*height*4);
    D3D11_MAPPED_SUBRESOURCE mapped{}; Check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped), "read pixels");
    for (uint32_t y=0; y<height; ++y) std::memcpy(pixels.data()+size_t(y)*width*4,
        static_cast<const uint8_t*>(mapped.pData)+size_t(y)*mapped.RowPitch,size_t(width)*4);
    context->Unmap(staging.Get(),0); return pixels;
}
}
