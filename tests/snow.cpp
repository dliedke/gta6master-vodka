// Draws a small scene the way the game does (a 6-target pass, lists that hold only barriers,
// lighting, upscaling to twice the size) with the snow hooks installed, and checks what the snow changed.
//   snow [picture.bmp] [width height] [seconds]
#include "../src/snow_render.hpp"

#include <Windows.h>
#include <MinHook.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

#ifdef SNOW_TEST_SDK
extern "C" {
__declspec(dllexport) extern const UINT D3D12SDKVersion = SNOW_TEST_SDK;
__declspec(dllexport) extern const char* D3D12SDKPath = ".\\D3D12\\";
}
#endif

namespace {

constexpr char kScene[] = R"hlsl(
cbuffer C : register(b0) { float2 size; float tan_x; float tan_y; float3 cam; float pad; float lamp; float yard; };
Texture2D<float4> g0 : register(t0); Texture2D<float4> g1 : register(t1);
Texture2D<float4> g2 : register(t2); Texture2D<float> depth : register(t3); Texture2D<float4> hdr : register(t4);
float4 vs(uint id : SV_VertexID) : SV_Position { return float4(id == 2 ? 3 : -1, id == 1 ? 3 : -1, 0, 1); }
float box(float3 p, float3 c, float3 b) { float3 q = abs(p - c) - b; return length(max(q, 0)) + min(max(q.x, max(q.y, q.z)), 0); }
// Somebody with a bag, a sun lounger and a pole, on ground that the game marks like a thing.
float2 yard_map(float3 p) {
    float2 r = float2(p.z, 0);
    float d = length(p.xy - float2(0, 5)) - 0.06; d = max(d, p.z - 3); if (d < r.x) r = float2(d, 5);
    float3 q = float3(abs(p.x + 1.1) - 0.12, p.y - 4.5, p.z);
    d = max(length(q.xy) - 0.08, abs(q.z - 0.5) - 0.42); if (d < r.x) r = float2(d, 6);
    d = box(p, float3(-1.1, 4.5, 1.15), float3(0.2, 0.12, 0.3)); if (d < r.x) r = float2(d, 6);
    d = box(q, float3(0, -0.08, 0.05), float3(0.05, 0.14, 0.05)); if (d < r.x) r = float2(d, 7);
    d = box(p, float3(-0.76, 4.45, 0.85), float3(0.1, 0.08, 0.15)); if (d < r.x) r = float2(d, 8);
    d = box(p, float3(1.4, 4.5, 0.4), float3(0.33, 0.9, 0.05)); if (d < r.x) r = float2(d, 9);
    d = box(p, float3(1.4, 4.5, 0.17), float3(0.28, 0.8, 0.18)); if (d < r.x) r = float2(d, 10);
    return r;
}
float2 map(float3 p) {
    if (yard > 0) return yard_map(p);
    float2 r = float2(p.z + 0.04 * sin(p.x * 1.7) * sin(p.y * 1.3), 0);
    float d = box(p, float3(-6, 16, 3), float3(3, 4, 3)); if (d < r.x) r = float2(d, 1);
    d = box(p, float3(7, 22, 5), float3(3, 4, 5)); if (d < r.x) r = float2(d, 2);
    d = box(p, float3(1.2, 9, 0.75), float3(0.9, 2.1, 0.4)) - 0.15; if (d < r.x) r = float2(d, 3);
    d = box(p, float3(1.2, 9.2, 1.45), float3(0.7, 1.1, 0.3)) - 0.15; if (d < r.x) r = float2(d, 3);
    d = length(p - float3(-2.2, 7, 0.8)) - 0.8; if (d < r.x) r = float2(d, 4);
    d = length(p.xy - float2(3.6, 7)) - 0.08; d = max(d, p.z - 5); if (d < r.x) r = float2(d, 5);
    return r;
}
float3 ray(float2 pos) { float2 n = pos / size * 2 - 1; return normalize(float3(n.x * tan_x, 1, -n.y * tan_y)); }
float march(float3 o, float3 d, float most, out float id) {
    float t = 0.02; id = -1;
    [loop] for (int i = 0; i < 160 && t < most; ++i) { float2 m = map(o + d * t); if (m.x < 0.001 * t + 0.0005) { id = m.y; return t; } t += m.x * 0.9; }
    return -1;
}
float3 pack(float3 n) {
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    float2 e = n.z >= 0 ? n.xy : (1 - abs(n.yx)) * float2(n.x >= 0 ? 1 : -1, n.y >= 0 ? 1 : -1);
    uint2 q = (uint2)round(saturate(e * 0.5 + 0.5) * 4095); uint p = q.x | q.y << 12;
    return float3(p & 255, p >> 8 & 255, p >> 16) / 255.0;
}
float3 unpack(float3 c) {
    uint3 b = (uint3)round(c * 255); uint p = b.x | b.y << 8 | b.z << 16;
    float2 e = float2(p & 0xfff, p >> 12) / 2047.5 - 1; float3 n = float3(e, 1 - abs(e.x) - abs(e.y));
    float t = saturate(-n.z); n.x += n.x >= 0 ? -t : t; n.y += n.y >= 0 ? -t : t; return normalize(n);
}
struct Out { float4 a : SV_Target0, b : SV_Target1, c : SV_Target2, d : SV_Target3; float2 m : SV_Target4; float4 e : SV_Target5; float z : SV_Depth; };
Out gbuffer_ps(float4 pos : SV_Position) {
    float id; float3 d = ray(pos.xy); float t = march(cam, d, 400, id);
    if (t < 0) discard;
    float3 p = cam + d * t; float2 h = float2(0.002, 0);
    float3 n = normalize(float3(map(p + h.xyy).x - map(p - h.xyy).x, map(p + h.yxy).x - map(p - h.yxy).x, map(p + h.yyx).x - map(p - h.yyx).x));
    // Rough asphalt: its grains are in the normals only, as in the game.
    if (lamp > 0 && id < 0.5 && abs(p.x) < 3.2) {
        float2 k = floor(p.xy * 50); float a = frac(sin(dot(k, float2(12.9898, 78.233))) * 43758.5453) * 6.2832;
        n = normalize(n + float3(cos(a), sin(a), 0) * 0.7);
    }
    float3 c = id < 0.5 ? (abs(p.x) < 3.2 ? 0.06 : float3(0.10, 0.17, 0.05)) : id < 1.5 ? float3(0.45, 0.2, 0.13) :
        id < 2.5 ? float3(0.35, 0.36, 0.4) : id < 3.5 ? float3(0.6, 0.02, 0.02) : id < 4.5 ? float3(0.1, 0.25, 0.5) : 0.1;
    if (id < 0.5 && abs(p.x) < 0.08 && frac(p.y / 4) < 0.5) c = 0.7;
    if ((id > 0.5 && id < 2.5) && abs(n.z) < 0.5 && all(frac(float2(p.x + p.y, p.z) / 1.4) > 0.45)) c = 0.02;
    bool cloth = abs(id - 4) < 0.5 || abs(id - 6) < 0.5 || abs(id - 9) < 0.5;
    if (yard > 0) c = id < 0.5 ? 0.12 : abs(id - 6) < 0.5 ? float3(0.03, 0.05, 0.12) :
        abs(id - 9) < 0.5 ? float3(0.05, 0.2, 0.25) : 0.05;
    Out o; o.a = float4(c, cloth ? 7 / 255.0 : 0); o.b = float4(id > 2.5 && id < 3.5 ? 0.8 : 0.3, pack(n)); o.c = float4(0.2, 0.2, 0.2, 1);
    o.d = yard > 0 ? 0.1 : 1; o.m = 0; o.e = 0; o.z = 0.1 / (t * d.y); return o;
}
float4 light_ps(float4 pos : SV_Position) : SV_Target {
    float3 d = ray(pos.xy); float z = depth.Load(int3(pos.xy, 0));
    float3 sky = lerp(float3(0.75, 0.8, 0.9), float3(0.35, 0.5, 0.85), saturate(d.z * 2)) * 3;
    if (z <= 0) return float4(sky, 1);
    float3 p = cam + d * (0.1 / z / d.y); float4 g = g1.Load(int3(pos.xy, 0)); float3 n = unpack(g.yzw);
    float3 sun = normalize(float3(0.5, -0.45, 0.6)); float id;
    if (lamp > 0) sun = normalize(float3(0.6, -0.75, 0.2));  // hangs low
    float shadow = lamp > 0 || march(p + n * 0.03, sun, 40, id) < 0 ? 1 : 0;
    float3 c = g0.Load(int3(pos.xy, 0)).rgb * (saturate(dot(n, sun)) * shadow * float3(5, 4.6, 4) + float3(1.1, 1.3, 1.7) * (0.6 + 0.4 * n.z));
    float s = g2.Load(int3(pos.xy, 0)).r; float e = exp2(g.x * 10);
    c += s * s * pow(saturate(dot(n, normalize(sun - d))), e) * (e + 8) / 25 * 4 * shadow;
    return float4(lamp > 0 ? c * float3(1, 0.62, 0.12) : c, 1);  // an orange street lamp
}
RWTexture2D<float4> upscaled : register(u0);
[numthreads(8, 8, 1)] void upscale_cs(uint3 id : SV_DispatchThreadID) { upscaled[id.xy] = hdr.Load(int3(id.xy / 2, 0)); }
Texture2D<float4> output : register(t5);
float4 view_ps(float4 pos : SV_Position) : SV_Target { float3 c = (pad > 0 ? output.Load(int3(pos.xy, 0)) : hdr.Load(int3(pos.xy / 2, 0))).rgb * 0.28; return float4(pow(saturate(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14)), 1 / 2.2), 1); }
)hlsl";

int g_line{};
#define CHECK(x) do { if (FAILED(x)) { g_line = __LINE__; return false; } } while (0)

void print(const std::string& line) { std::printf("  %s\n", line.c_str()); }

struct Host {
    UINT width{640}, height{360};  // of the scene; the picture has twice that
    bool upscale{true};
    bool compute_last{};  // the G-buffer's last pass is a compute shader
    bool views{true};     // target views are made anew each frame
    bool lamp{};          // low orange light on rough asphalt
    bool yard{};          // the other scene
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12InfoQueue> messages;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> gbuffer, light, view, upscaler;
    ComPtr<ID3D12DescriptorHeap> rtv, dsv, srv;
    std::array<ComPtr<ID3D12Resource>, 10> textures;  // 0-5 G-buffer, 6 scene, 7 picture, 8 depth, 9 upscaled
    ComPtr<ID3D12Resource> readback;
    struct Frame {
        std::array<ComPtr<ID3D12CommandAllocator>, 7> allocators;
        std::array<ComPtr<ID3D12GraphicsCommandList7>, 7> lists;
        UINT64 fence{};
    };
    std::array<Frame, 3> frames;
    ComPtr<ID3D12Fence> fence;
    UINT64 value{};
    UINT rtv_step{}, srv_step{};
    float cam[3]{0.0f, 0.0f, 1.7f};

    static constexpr DXGI_FORMAT kFormats[10]{DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R32G8X24_TYPELESS,
        DXGI_FORMAT_R16G16B16A16_FLOAT};
    static DXGI_FORMAT view_format(int i) { return i ? kFormats[i] : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; }

    float tan_y() const { return 0.55f; }
    float tan_x() const { return tan_y() * width / height; }

    D3D12_CPU_DESCRIPTOR_HANDLE target(int i) const {
        auto h = rtv->GetCPUDescriptorHandleForHeapStart();
        h.ptr += SIZE_T(i) * rtv_step;
        return h;
    }
    bool create(bool warp, bool debug) {
        if (debug) {
            ComPtr<ID3D12Debug1> layer;
            if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&layer)))) {
                layer->EnableDebugLayer();
                std::puts("debug layer on");
            } else std::puts("debug layer missing");
        }
        (void)warp;
        CHECK(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device)));
        device.As(&messages);
        D3D12_FEATURE_DATA_D3D12_OPTIONS12 options{};
        if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &options, sizeof(options))) ||
            !options.EnhancedBarriersSupported) {
            std::puts("SKIPPED: no enhanced barriers on this device");
            std::exit(0);
        }
        const D3D12_COMMAND_QUEUE_DESC desc{};
        CHECK(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)));
        CHECK(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
        D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 8, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        CHECK(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&rtv)));
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        heap.NumDescriptors = 1;
        CHECK(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&dsv)));
        heap = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 7, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        CHECK(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&srv)));
        rtv_step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        srv_step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_HEAP_PROPERTIES memory{};
        memory.Type = D3D12_HEAP_TYPE_DEFAULT;
        for (int i = 0; i < 10; ++i) {
            const UINT scale = i == 7 || i == 9 ? 2 : 1;
            D3D12_RESOURCE_DESC t{D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, width * scale, height * scale, 1, 1, kFormats[i], {1, 0},
                D3D12_TEXTURE_LAYOUT_UNKNOWN, i == 8 ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL :
                i == 7 ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET :
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
            CHECK(device->CreateCommittedResource(&memory, D3D12_HEAP_FLAG_NONE, &t, D3D12_RESOURCE_STATE_COMMON,
                nullptr, IID_PPV_ARGS(&textures[i])));
        }
        D3D12_DEPTH_STENCIL_VIEW_DESC dv{};
        dv.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        dv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(textures[8].Get(), &dv, dsv->GetCPUDescriptorHandleForHeapStart());
        const int sources[6]{0, 1, 2, 8, 6, 9};
        for (int i = 0; i < 6; ++i) {
            D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
            sv.Format = sources[i] == 8 ? DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS : view_format(sources[i]);
            sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sv.Texture2D.MipLevels = 1;
            auto h = srv->GetCPUDescriptorHandleForHeapStart();
            h.ptr += SIZE_T(i) * srv_step;
            device->CreateShaderResourceView(textures[sources[i]].Get(), &sv, h);
        }
        auto written = srv->GetCPUDescriptorHandleForHeapStart();
        written.ptr += SIZE_T{6} * srv_step;
        device->CreateUnorderedAccessView(textures[9].Get(), nullptr, nullptr, written);
        memory.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC b{D3D12_RESOURCE_DIMENSION_BUFFER, 0, UINT64(pitch()) * height * 2, 1, 1, 1,
            DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
        CHECK(device->CreateCommittedResource(&memory, D3D12_HEAP_FLAG_NONE, &b, D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr, IID_PPV_ARGS(&readback)));
        for (auto& frame : frames) for (int i = 0; i < 7; ++i) {
            CHECK(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&frame.allocators[i])));
            CHECK(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, frame.allocators[i].Get(), nullptr,
                IID_PPV_ARGS(&frame.lists[i])));
            CHECK(frame.lists[i]->Close());
        }
        return pipelines();
    }
    UINT pitch() const { return (width * 2 * 4 + 255) & ~255u; }

    bool pipelines() {
        D3D12_DESCRIPTOR_RANGE ranges[2]{{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 6, 0, 0, 0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 6}};
        D3D12_ROOT_PARAMETER p[2]{};
        p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        p[0].Constants = {0, 0, 10};
        p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        p[1].DescriptorTable = {2, ranges};
        D3D12_ROOT_SIGNATURE_DESC rs{2, p, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> blob, errors, vs, ps;
        CHECK(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors));
        CHECK(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root)));
        const auto compile = [&](const char* entry, const char* model, ComPtr<ID3DBlob>& out) {
            errors.Reset();
            const auto hr = D3DCompile(kScene, sizeof(kScene) - 1, "scene", nullptr, nullptr, entry, model, 0, 0,
                out.ReleaseAndGetAddressOf(), &errors);
            if (FAILED(hr) && errors) std::puts(static_cast<const char*>(errors->GetBufferPointer()));
            return hr;
        };
        CHECK(compile("vs", "vs_5_0", vs));
        D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
        d.pRootSignature = root.Get();
        d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        d.SampleMask = UINT_MAX;
        d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        d.SampleDesc.Count = 1;
        for (auto& target : d.BlendState.RenderTarget) target.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        const auto make = [&](const char* entry, ComPtr<ID3D12PipelineState>& out) {
            const auto hr = compile(entry, "ps_5_0", ps);
            if (FAILED(hr)) return hr;
            d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            return device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&out));
        };
        CHECK(compile("upscale_cs", "cs_5_0", ps));
        D3D12_COMPUTE_PIPELINE_STATE_DESC compute{};
        compute.pRootSignature = root.Get();
        compute.CS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        CHECK(device->CreateComputePipelineState(&compute, IID_PPV_ARGS(&upscaler)));
        d.NumRenderTargets = 1;
        d.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        CHECK(make("light_ps", light));
        d.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        CHECK(make("view_ps", view));
        d.NumRenderTargets = 6;
        for (int i = 0; i < 6; ++i) d.RTVFormats[i] = view_format(i);
        d.DSVFormat = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        d.DepthStencilState = {TRUE, D3D12_DEPTH_WRITE_MASK_ALL, D3D12_COMPARISON_FUNC_ALWAYS};
        CHECK(make("gbuffer_ps", gbuffer));
        return true;
    }

    D3D12_TEXTURE_BARRIER change(int i, D3D12_BARRIER_LAYOUT from, D3D12_BARRIER_LAYOUT to) const {
        const auto sync = [i](D3D12_BARRIER_LAYOUT l) {
            return l == D3D12_BARRIER_LAYOUT_UNDEFINED ? D3D12_BARRIER_SYNC_NONE :
                l == D3D12_BARRIER_LAYOUT_RENDER_TARGET ? D3D12_BARRIER_SYNC_RENDER_TARGET :
                l == D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE ? D3D12_BARRIER_SYNC_DEPTH_STENCIL :
                l == D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS ? D3D12_BARRIER_SYNC_COMPUTE_SHADING :
                static_cast<D3D12_BARRIER_SYNC>(D3D12_BARRIER_SYNC_ALL_SHADING | D3D12_BARRIER_SYNC_COPY);
        };
        const auto access = [](D3D12_BARRIER_LAYOUT l) {
            return l == D3D12_BARRIER_LAYOUT_UNDEFINED ? D3D12_BARRIER_ACCESS_NO_ACCESS :
                l == D3D12_BARRIER_LAYOUT_RENDER_TARGET ? D3D12_BARRIER_ACCESS_RENDER_TARGET :
                l == D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE ? D3D12_BARRIER_ACCESS_DEPTH_STENCIL_WRITE :
                l == D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS ? D3D12_BARRIER_ACCESS_UNORDERED_ACCESS :
                static_cast<D3D12_BARRIER_ACCESS>(D3D12_BARRIER_ACCESS_SHADER_RESOURCE | D3D12_BARRIER_ACCESS_COPY_SOURCE);
        };
        return {sync(from), sync(to), access(from), access(to), from, to, textures[i].Get(), {0xffffffff, 0, 0, 0, 0, 0},
            from == D3D12_BARRIER_LAYOUT_UNDEFINED ? D3D12_TEXTURE_BARRIER_FLAG_DISCARD : D3D12_TEXTURE_BARRIER_FLAG_NONE};
    }
    static void barriers(ID3D12GraphicsCommandList7* list, const std::vector<D3D12_TEXTURE_BARRIER>& all) {
        D3D12_BARRIER_GROUP group{D3D12_BARRIER_TYPE_TEXTURE, static_cast<UINT32>(all.size())};
        group.pTextureBarriers = all.data();
        list->Barrier(1, &group);
    }
    void draw(ID3D12GraphicsCommandList7* list, ID3D12PipelineState* state, UINT scale = 1) {
        ID3D12DescriptorHeap* heaps[]{srv.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetGraphicsRootSignature(root.Get());
        const float constants[10]{float(width), float(height), tan_x(), tan_y(), cam[0], cam[1], cam[2],
            upscale ? 1.0f : 0.0f, lamp ? 1.0f : 0.0f, yard ? 1.0f : 0.0f};
        list->SetGraphicsRoot32BitConstants(0, 10, constants, 0);
        list->SetGraphicsRootDescriptorTable(1, srv->GetGPUDescriptorHandleForHeapStart());
        const D3D12_VIEWPORT viewport{0, 0, float(width * scale), float(height * scale), 0, 1};
        const D3D12_RECT scissor{0, 0, LONG(width * scale), LONG(height * scale)};
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->SetPipelineState(state);
        list->DrawInstanced(3, 1, 0, 0);
    }
    bool finish(UINT64 wanted) {
        const auto until = GetTickCount64() + 10000;
        while (fence->GetCompletedValue() < wanted) {
            if (GetTickCount64() > until || FAILED(device->GetDeviceRemovedReason())) return false;
            SwitchToThread();
        }
        return true;
    }
    bool frame(bool one_submission) {
        auto& f = frames[value % frames.size()];
        if (!finish(f.fence)) return false;
        constexpr auto none = D3D12_BARRIER_LAYOUT_UNDEFINED, rt = D3D12_BARRIER_LAYOUT_RENDER_TARGET,
            read = D3D12_BARRIER_LAYOUT_GENERIC_READ, dw = D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE;
        for (int i = 0; i < 7; ++i) {
            CHECK(f.allocators[i]->Reset());
            CHECK(f.lists[i]->Reset(f.allocators[i].Get(), nullptr));
        }
        for (int i = 0; views && i < 8; ++i) {
            D3D12_RENDER_TARGET_VIEW_DESC tv{};
            tv.Format = view_format(i);
            tv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            device->CreateRenderTargetView(textures[i].Get(), &tv, target(i));
        }
        auto* list = f.lists[0].Get();
        std::vector<D3D12_TEXTURE_BARRIER> all;
        for (int i = 0; i < 6; ++i) all.push_back(change(i, none, rt));
        all.push_back(change(8, none, dw));
        barriers(list, all);
        const auto depth_view = dsv->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE handles[6];
        for (int i = 0; i < 6; ++i) handles[i] = target(i);
        const float black[4]{};
        for (const auto& handle : handles) list->ClearRenderTargetView(handle, black, 0, nullptr);
        list->ClearDepthStencilView(depth_view, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 0, 0, 0, nullptr);
        list->OMSetRenderTargets(6, handles, FALSE, &depth_view);
        draw(list, gbuffer.Get());
        // A, as the game does it: colour, target 3 and the depth; targets 1 and 2 later. What is in
        // view decides whether its last pass draws or is a compute shader.
        constexpr auto uav = D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS;
        const auto last = compute_last ? uav : rt;
        if (compute_last) {
            barriers(list, {change(0, rt, uav), change(1, rt, uav), change(2, rt, uav), change(3, rt, uav)});
            barriers(f.lists[1].Get(), {change(8, dw, read), change(0, uav, read)});
        } else barriers(f.lists[1].Get(), {change(8, dw, read), change(3, rt, read), change(0, rt, read)});
        list = f.lists[2].Get();
        barriers(list, {change(1, last, read), change(2, last, read), change(6, none, rt)});
        if (compute_last) {
            // Not A: the colour and the depth become readable a second time.
            barriers(list, {change(3, uav, read), change(0, read, uav), change(8, read, dw)});
            barriers(list, {change(0, uav, read), change(8, dw, read)});
        }
        handles[0] = target(6);
        list->OMSetRenderTargets(1, handles, FALSE, nullptr);
        draw(list, light.Get());
        // B: motion vectors and the lit picture.
        barriers(f.lists[3].Get(), {change(4, rt, read), change(6, rt, read)});
        // C: the upscaler's list ends with its result made readable.
        if (upscale) {
            list = f.lists[4].Get();
            barriers(list, {change(9, none, uav)});
            ID3D12DescriptorHeap* heaps[]{srv.Get()};
            list->SetDescriptorHeaps(1, heaps);
            list->SetComputeRootSignature(root.Get());
            list->SetComputeRootDescriptorTable(1, srv->GetGPUDescriptorHandleForHeapStart());
            list->SetPipelineState(upscaler.Get());
            list->Dispatch((width * 2 + 7) / 8, (height * 2 + 7) / 8, 1);
            barriers(list, {change(9, uav, read)});
        }
        // The depth is written again before the picture is finished.
        barriers(f.lists[5].Get(), {change(8, read, dw)});
        f.lists[5]->ClearDepthStencilView(depth_view, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
        list = f.lists[6].Get();
        barriers(list, {change(7, none, rt)});
        handles[0] = target(7);
        list->OMSetRenderTargets(1, handles, FALSE, nullptr);
        draw(list, view.Get(), 2);
        barriers(list, {change(7, rt, read)});
        D3D12_TEXTURE_COPY_LOCATION to{readback.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
        to.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, width * 2, height * 2, 1, pitch()};
        D3D12_TEXTURE_COPY_LOCATION from{textures[7].Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        ID3D12CommandList* lists[7];
        for (int i = 0; i < 7; ++i) {
            CHECK(f.lists[i]->Close());
            lists[i] = f.lists[i].Get();
        }
        if (one_submission) queue->ExecuteCommandLists(7, lists);
        else {
            queue->ExecuteCommandLists(2, lists);
            queue->ExecuteCommandLists(5, lists + 2);
        }
        f.fence = ++value;
        CHECK(queue->Signal(fence.Get(), value));
        return true;
    }
    bool pixels(std::vector<std::uint8_t>& out) {
        if (!finish(value)) return false;
        void* data{};
        CHECK(readback->Map(0, nullptr, &data));
        const UINT columns = width * 2, rows = height * 2;
        out.resize(std::size_t{columns} * rows * 3);
        for (UINT y = 0; y < rows; ++y) for (UINT x = 0; x < columns; ++x) {
            const auto* p = static_cast<const std::uint8_t*>(data) + std::size_t{y} * pitch() + x * 4;
            auto* o = &out[(std::size_t{rows - 1 - y} * columns + x) * 3];
            o[0] = p[2]; o[1] = p[1]; o[2] = p[0];
        }
        readback->Unmap(0, nullptr);
        return true;
    }
    unsigned complaints() {
        if (!messages) return 0;
        unsigned count{};
        for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
            SIZE_T size{};
            messages->GetMessage(i, nullptr, &size);
            std::vector<std::byte> memory(size);
            auto* m = reinterpret_cast<D3D12_MESSAGE*>(memory.data());
            if (FAILED(messages->GetMessage(i, m, &size)) || m->Severity > D3D12_MESSAGE_SEVERITY_WARNING ||
                m->ID == D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE ||
                m->ID == D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE) continue;
            if (count++ < 6) std::printf("  D3D12: %s\n", m->pDescription);
        }
        messages->ClearStoredMessages();
        return count;
    }
};

// Average brightness of a block given in fractions of the picture, bottom-up rows.
double brightness(const Host& host, const std::vector<std::uint8_t>& image, double x0, double y0, double x1, double y1) {
    const UINT width = host.width * 2, height = host.height * 2;
    double sum{};
    std::size_t count{};
    for (auto y = UINT((1 - y1) * height); y < UINT((1 - y0) * height); ++y)
        for (auto x = UINT(x0 * width); x < UINT(x1 * width); ++x, ++count) {
            const auto* p = &image[(std::size_t{y} * width + x) * 3];
            sum += (p[0] + p[1] + p[2]) / 3.0;
        }
    return sum / count;
}

// Brightness where a place in the world is seen.
double spot(const Host& host, const std::vector<std::uint8_t>& image, double x, double y, double z) {
    const double u = 0.5 + (x - host.cam[0]) / (y - host.cam[1]) / host.tan_x() / 2;
    const double v = 0.5 - (z - host.cam[2]) / (y - host.cam[1]) / host.tan_y() / 2;
    const double around_x = 2.0 / host.width, around_y = 1.0 / host.height;
    return brightness(host, image, u - around_x, v - around_y, u + around_x, v + around_y);
}

// The yard without snow, with snow, and with a footprint and a tyre track in it.
const char* yard_fault(const Host& host, const std::vector<std::uint8_t>& bare, const std::vector<std::uint8_t>& snowy,
    const std::vector<std::uint8_t>& marked) {
    const double open = spot(host, snowy, -2.4, 4.5, 0);
    struct Place {
        const char* name;
        double x, y, z;
        bool white;
    };
    constexpr Place places[]{
        {"the ground in front of the shoes", -1.1, 4.1, 0, true},
        {"the ground next to the shoes", -0.75, 4.35, 0, true},
        {"the ground next to the lounger", 0.85, 4.4, 0, true},
        {"the cushion", 1.4, 4.4, 0.45, true},
        {"the foot of the pole", 0, 4.94, 0.02, true},
        {"the soles of the shoes", -1.22, 4.28, 0.015, true},
        {"the pole", 0, 4.94, 0.8, false},
        {"the trousers", -1.22, 4.42, 0.55, false},
        {"the bag", -0.76, 4.37, 0.85, false},
        {"the top of the bag", -0.76, 4.45, 1.0, false},
    };
    const char* fault{};
    std::printf("yard: open ground %.1f bare, %.1f with snow\n", spot(host, bare, -2.4, 4.5, 0), open);
    if (open < spot(host, bare, -2.4, 4.5, 0) + 30) fault = "the yard did not turn white";
    for (const auto& place : places) {
        const double before = spot(host, bare, place.x, place.y, place.z);
        const double now = spot(host, snowy, place.x, place.y, place.z);
        const bool right = place.white ? now > open * 0.8 : std::abs(now - before) < 8;
        std::printf("  %s: %.1f bare, %.1f with snow%s\n", place.name, before, now, right ? "" : "  <- wrong");
        if (!right) fault = place.white ? "bare ground in the snow" : "snow on somebody or on what they carry";
    }
    // The darkest part of a strip across the mark, against the same place without it: its walls and
    // its bottom differ.
    const auto darkest = [&](double x, double half, double y) {
        double least = 10;
        for (double at = x - half; at <= x + half; at += 0.01)
            least = std::min(least, spot(host, marked, at, y, 0.02) / spot(host, snowy, at, y, 0.02));
        return least;
    };
    const double foot = darkest(-0.3, 0.08, 3.78), tyre = darkest(0.55, 0.14, 3.5), beside = darkest(0.1, 0.1, 3.8);
    std::printf("  tracks against the snow around: footprint %.2f, tyre %.2f, beside them %.2f\n", foot, tyre, beside);
    if (foot > 0.9 || tyre > 0.9) fault = "no tracks in the snow";
    if (std::abs(beside - 1.0) > 0.03) fault = "tracks where nobody went";
    return fault;
}

// How orange the street is, 0 to 1.
double tint(const Host& host, const std::vector<std::uint8_t>& image) {
    const UINT width = host.width * 2, height = host.height * 2;
    double red{}, blue{};
    for (UINT y = 0; y < height * 15 / 100; ++y) for (UINT x = width * 35 / 100; x < width * 6 / 10; ++x) {
        const auto* p = &image[(std::size_t{y} * width + x) * 3];
        blue += p[0];
        red += p[2];
    }
    return 1.0 - blue / red;
}

// How rough the street looks: the usual step between close pixels, against its brightness. The median
// leaves the flakes in front of it out.
double grain(const Host& host, const std::vector<std::uint8_t>& image) {
    const UINT width = host.width * 2, height = host.height * 2;
    std::vector<int> steps;
    double sum{};
    for (UINT y = 0; y < height * 15 / 100; ++y) for (UINT x = width * 35 / 100; x < width * 6 / 10; ++x) {
        const auto* p = &image[(std::size_t{y} * width + x) * 3];
        steps.push_back(std::abs(p[2] - p[2 + 8 * 3]));
        sum += p[2];
    }
    const auto middle = steps.begin() + steps.size() / 2;
    std::nth_element(steps.begin(), middle, steps.end());
    return *middle / (sum / steps.size());
}

// Share of the sky (the top of the picture) where a flake's rim is: a step between two neighbours.
double flakes(const Host& host, const std::vector<std::uint8_t>& image) {
    const UINT width = host.width * 2, height = host.height * 2;
    std::size_t count{}, steps{};
    for (UINT y = height * 9 / 10; y < height; ++y) for (UINT x = 2; x < width; ++x, ++count) {
        const auto* p = &image[(std::size_t{y} * width + x) * 3];
        steps += std::abs(p[2] - p[2 - 6]) > 8;
    }
    return double(steps) / count;
}

bool save(const Host& host, const std::vector<std::uint8_t>& image, const char* path) {
    const UINT width = host.width * 2, height = host.height * 2;
    std::FILE* file{};
    if (fopen_s(&file, path, "wb") || !file) return false;
    const DWORD row = (width * 3 + 3) & ~3u;
    BITMAPFILEHEADER head{0x4D42, 54 + row * height, 0, 0, 54};
    BITMAPINFOHEADER info{40, LONG(width), LONG(height), 1, 24, BI_RGB, 0, 0, 0, 0, 0};
    std::fwrite(&head, sizeof(head), 1, file);
    std::fwrite(&info, sizeof(info), 1, file);
    const std::uint8_t zero[4]{};
    for (UINT y = 0; y < height; ++y) {
        std::fwrite(&image[std::size_t{y} * width * 3], 1, width * 3, file);
        std::fwrite(zero, 1, row - width * 3, file);
    }
    std::fclose(file);
    return true;
}

int fail(const char* what) {
    std::printf("FAILED: %s (line %d)\n", what, g_line);
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    Host host;
    if (argc > 3) {
        host.width = std::strtoul(argv[2], nullptr, 10);
        host.height = std::strtoul(argv[3], nullptr, 10);
    }
    const double seconds = argc > 4 ? std::strtod(argv[4], nullptr) : 1.5;
    const bool debug = GetEnvironmentVariableW(L"SNOW_TEST_DEBUG", nullptr, 0) != 0;
    if (!host.create(false, debug)) return fail("test scene");
    std::vector<std::uint8_t> plain, snowy, direct, computed, lamplit, after;
    for (int i = 0; i < 4; ++i) if (!host.frame(true)) return fail("plain frame");
    if (!host.pixels(plain)) return fail("plain picture");
    std::vector<std::uint8_t> bare_lamplit;
    host.lamp = true;
    for (int i = 0; i < 4; ++i) if (!host.frame(true)) return fail("plain frame");
    if (!host.pixels(bare_lamplit)) return fail("plain picture");
    host.lamp = false;
    std::vector<std::uint8_t> bare_yard, snowy_yard, marked_yard;
    host.yard = true;
    for (int i = 0; i < 4; ++i) if (!host.frame(true)) return fail("plain frame");
    if (!host.pixels(bare_yard)) return fail("plain picture");
    host.yard = false;
    if (debug) host.complaints();

    if (MH_Initialize() != MH_OK) return fail("MinHook");
    // Taken out again while its shaders are still being made. The game's window waits for the thread that
    // calls update(), so that must not wait for them.
    ULONGLONG longest{};
    const auto update = [&] {
        const auto from = GetTickCount64();
        const bool good = snow_render::update();
        longest = std::max(longest, GetTickCount64() - from);
        return good;
    };
    if (!snow_render::install(print)) return fail("install");
    for (int i = 0; i < 4; ++i) if (!host.frame(true) || !update()) return fail("frame before the snow");
    if (snow_render::prepared() || snow_render::melted()) return fail("the preparation did not run on its own");
    if (!snow_render::remove() || snow_render::installed()) return fail("remove while preparing");
    for (int round = 0; round < 4; ++round) {
        host.upscale = round != 1;  // without it the flakes go into the lit picture
        // The game's other way to end the G-buffer, and views it made long ago.
        host.compute_last = round == 2;
        host.views = round != 2;
        host.lamp = round == 3;
        if (!snow_render::install(print)) return fail("install");
        snow_render::Camera camera{{host.cam[0], host.cam[1], host.cam[2]}, {1, 0, 0}, {0, 0, 1}, {0, 1, 0},
            host.tan_y(), 0.1f, 1.0f, 0.0f};
        snow_render::set_camera(camera);
        snow_render::set_amounts(1.0f, 1.0f);
        auto start = GetTickCount64();
        int frames{};
        // The ground needs seven seconds to turn all white, which only the lamp round waits for.
        const double length = round == 0 ? seconds * 1000 : round == 3 ? 7500 : 1200;
        for (; GetTickCount64() - start < length; ++frames) {
            if (!update()) return fail("pipelines");
            if (frames < 3 || !snow_render::prepared()) start = GetTickCount64();  // a busy computer takes seconds
            // Both ways the game can submit its lists.
            if (!host.frame(frames % 2 == 0)) return fail("snow frame");
        }
        std::printf("round %d: %d frames in %.1f s\n", round, frames, (GetTickCount64() - start) / 1000.0);
        if (!host.pixels(round == 0 ? snowy : round == 1 ? direct : round == 2 ? computed : lamplit)) return fail("snow picture");
        if (snow_render::melted()) return fail("the snow never drew");
        if (round == 3) {
            // The snow is all there now, so the other scene needs no wait for it.
            host.lamp = false;
            host.yard = true;
            const auto show = [&](std::vector<std::uint8_t>& picture) {
                for (const auto from = GetTickCount64(); GetTickCount64() - from < 1000;)
                    if (!snow_render::update() || !host.frame(true)) return false;
                return host.pixels(picture);
            };
            snow_render::set_amounts(0.0f, 1.0f);
            if (!show(snowy_yard)) return fail("yard");
            const snow_tracks::Mark marks[]{
                {{-0.3f, 3.6f, 0.0f}, 0.05f, {-0.3f, 3.78f, 0.0f}, 1.0f, 0.0f, 0.0f, {}},
                {{0.55f, 2.8f, 0.0f}, 0.11f, {0.55f, 5.8f, 0.0f}, 1.0f, 1.0f, 0.0f, {}},
            };
            snow_render::set_tracks(marks);
            if (!show(marked_yard)) return fail("yard with tracks");
            host.yard = false;
        }
        if (!snow_render::remove() || snow_render::installed()) return fail("remove");
        host.upscale = true;
        host.compute_last = false;
        host.lamp = false;
        for (int i = 0; i < 4; ++i) if (!host.frame(true)) return fail("frame after the snow");
    }
    std::printf("longest update: %llu ms\n", longest);
    if (longest > 400) return fail("update() waited for the shaders");
    if (!host.pixels(after)) return fail("last picture");
    MH_Uninitialize();
    if (host.device->GetDeviceRemovedReason() != S_OK) return fail("device removed");
    if (debug && host.complaints()) return fail("debug layer messages");
    if (argc > 1 && !save(host, snowy, argv[1])) return fail("saving the picture");
    if (argc > 1) save(host, plain, (std::string(argv[1]) + ".plain.bmp").c_str());
    if (argc > 1) save(host, bare_lamplit, (std::string(argv[1]) + ".lamp.plain.bmp").c_str());
    if (argc > 1) save(host, lamplit, (std::string(argv[1]) + ".lamp.bmp").c_str());
    if (argc > 1) save(host, bare_yard, (std::string(argv[1]) + ".yard.plain.bmp").c_str());
    if (argc > 1) save(host, marked_yard, (std::string(argv[1]) + ".yard.bmp").c_str());

    // The street at the bottom of the picture.
    const double before = brightness(host, plain, 0.35, 0.85, 0.6, 1.0);
    const double white = brightness(host, snowy, 0.35, 0.85, 0.6, 1.0);
    const double other = brightness(host, computed, 0.35, 0.85, 0.6, 1.0);
    std::printf("street brightness: %.1f plain, %.1f with snow, %.1f after a compute pass\n", before, white, other);
    if (white < before + 15.0 || other < before + 15.0) return fail("the ground did not turn white");
    const double bare_tint = tint(host, bare_lamplit), snow_tint = tint(host, lamplit);
    std::printf("tint under an orange lamp: %.2f plain, %.2f with snow\n", bare_tint, snow_tint);
    if (bare_tint < 0.3 || snow_tint > bare_tint * 0.6) return fail("the snow is not white under a coloured lamp");
    const double bare_grain = grain(host, bare_lamplit), snow_grain = grain(host, lamplit);
    std::printf("asphalt grain under a low lamp: %.3f plain, %.3f with snow\n", bare_grain, snow_grain);
    if (bare_grain < 0.1 || snow_grain > bare_grain * 0.03) return fail("the asphalt shows through the snow");
    const double none = flakes(host, plain), upscaled = flakes(host, snowy), in_scene = flakes(host, direct);
    std::printf("flakes in the sky: %.4f plain, %.4f upscaled, %.4f not upscaled\n", none, upscaled, in_scene);
    if (upscaled < none * 1.5 || in_scene < none * 1.5 || flakes(host, computed) < none * 1.5) return fail("no falling snow");
    if (const char* fault = yard_fault(host, bare_yard, snowy_yard, marked_yard)) return fail(fault);
    if (after != plain) return fail("the picture did not go back to normal");
    std::puts("Snow draws, and leaves nothing behind.");
    return 0;
}
