#include "snow_render.hpp"

#include "snow_shaders.hpp"

#include <Windows.h>
#include <MinHook.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace snow_render {
namespace {

using Microsoft::WRL::ComPtr;
using List = ID3D12GraphicsCommandList7;

// ---------------------------------------------------------------------------------------------
// What the hooks learn about the frame.

struct Target {
    ID3D12Resource* resource{};
    DXGI_FORMAT view{};
};
struct GBuffer {
    // Never dereferenced unless the current frame uses them: see Trigger.
    ID3D12Resource* colour{};    // target 0: sRGB colour, material in alpha
    ID3D12Resource* normal{};    // target 1: gloss in red, packed world normal
    ID3D12Resource* specular{};  // target 2
    ID3D12Resource* ambient{};   // target 3
    ID3D12Resource* motion{};    // target 4 or 5, RG16F
    std::uint64_t width{};
    std::uint32_t height{};
};
struct ListInfo {
    bool begins{};           // the G-buffer becomes the target again: a new frame
    bool colour_readable{};  // at the end of the list, as is the depth
    bool motion_readable{};
    ID3D12Resource* depth{};
    ID3D12Resource* scene{};
    ID3D12Resource* output{};
    int normal_layout{-1};
    int specular_layout{-1};
    int ambient_layout{-1};
};

SRWLOCK g_lock = SRWLOCK_INIT;  // g_targets, g_gbuffer, g_lists, g_camera
SRWLOCK g_marks_lock = SRWLOCK_INIT;  // g_marks
std::vector<snow_tracks::Mark> g_marks;
std::unordered_map<std::uintptr_t, Target> g_targets;
std::unordered_map<ID3D12CommandList*, ListInfo> g_lists;
GBuffer g_gbuffer;
Camera g_camera{};
bool g_has_camera{};
std::atomic<ID3D12Resource*> g_colour{}, g_motion{}, g_normal{}, g_specular{}, g_ambient{};
std::atomic<std::uint64_t> g_width{};
std::atomic<std::uint32_t> g_height{};
std::atomic<std::uint32_t> g_marked{};       // entries in g_lists
std::atomic<UINT> g_rtv_step{};
std::atomic<ID3D12Device*> g_device{};       // holds a reference
std::atomic<unsigned> g_active{};
std::atomic<float> g_falling{}, g_ground{};
std::atomic<bool> g_melted{true}, g_failed{};
std::atomic<ULONGLONG> g_last_frame{};
thread_local bool t_own_work{};
Log g_log{};
bool g_installed{};

struct ActiveCall {
    ActiveCall() noexcept { g_active.fetch_add(1, std::memory_order_acq_rel); }
    ~ActiveCall() { g_active.fetch_sub(1, std::memory_order_acq_rel); }
};
struct Exclusive {
    explicit Exclusive(SRWLOCK& value) noexcept : lock(value) { AcquireSRWLockExclusive(&lock); }
    ~Exclusive() { ReleaseSRWLockExclusive(&lock); }
    SRWLOCK& lock;
};

void log(const std::string& line) {
    if (g_log) g_log(line);
}
std::string hex(HRESULT value) {
    char text[16]{};
    std::snprintf(text, sizeof(text), "0x%08lX", static_cast<unsigned long>(value));
    return text;
}

// ---------------------------------------------------------------------------------------------
// Renderer.

struct Constants {
    float cam[3], time;
    float right[3], tan_x;
    float up[3], tan_y;
    float forward[3], near_plane;
    float size[2], ground, outdoors;
    float drift[3], box;
    float flake_size, haze, brightness, seed;
    float first, smooth_lum, shelter, map_on;
    float map[2], map_width, unused;
};
static_assert(sizeof(Constants) == 144);

constexpr unsigned kSlots = 24;          // three per frame
constexpr unsigned kConstantViews = 3;   // per slot
constexpr UINT kConstantStride = 256;
constexpr UINT kSrvCount = 6;            // t0 to t4 and t6; t5 is a root view
constexpr UINT kTrackView = 5;           // t6
constexpr UINT kRtvCount = 5;
constexpr UINT kLightEntries = 1 + 32 * 18;

// The footprints and tyre tracks from above, drawn anew in every frame around a point ahead of the camera.
constexpr UINT kMapSize = 3072;
constexpr float kMapTexel = 0.02f;  // metres
constexpr auto kMapFormat = DXGI_FORMAT_R10G10B10A2_UNORM;
constexpr UINT64 kMarkBytes = UINT64{kMaxMarks} * sizeof(snow_tracks::Mark);  // per slot

struct Tune {
    float close{110000.0f}, wide{260000.0f};
    float close_size{0.0125f}, wide_size{0.032f};
    float brightness{1.6f};
};
Tune g_tune;

// The layouts the game leaves readable textures in, and what it lets follow.
constexpr auto kReadSync = static_cast<D3D12_BARRIER_SYNC>(D3D12_BARRIER_SYNC_ALL_SHADING | D3D12_BARRIER_SYNC_COPY);
constexpr auto kReadAccess = static_cast<D3D12_BARRIER_ACCESS>(
    D3D12_BARRIER_ACCESS_SHADER_RESOURCE | D3D12_BARRIER_ACCESS_COPY_SOURCE);

struct Slot {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> list;
    std::uint64_t fence{};
};

struct Renderer {
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> ground, marks, light, average, haze, flakes;
    ComPtr<ID3D12DescriptorHeap> views, targets;
    ComPtr<ID3D12Resource> constants, light_buffer;
    ComPtr<ID3D12Resource> colour_copy, normal_copy, depth_copy, scene_copy;
    ComPtr<ID3D12Resource> cover_mask;  // how much snow A put on each pixel
    std::uint64_t mask_frame{};         // the frame it belongs to
    ComPtr<ID3D12Resource> track_map, mark_buffer;  // made when there are tracks
    std::uint8_t* mapped_marks{};
    bool map_failed{};
    ComPtr<ID3D12Fence> fence;
    HANDLE event{};
    std::uint8_t* mapped{};
    UINT view_step{}, target_step{};
    std::uint64_t fence_value{};
    std::array<Slot, kSlots> slots;
    unsigned next{};
    // Animation.
    LARGE_INTEGER frequency{}, previous{};
    double time{};
    double drift[3]{};
    float falling{}, cover{}, outdoors{1.0f};
    std::uint64_t frames{};
    std::uint64_t output_frame{};  // the last frame whose upscaled picture was recognised

    ~Renderer() {
        if (event) CloseHandle(event);
    }
    bool wait(std::uint64_t value, DWORD timeout) const {
        if (fence->GetCompletedValue() >= value) return true;
        if (FAILED(fence->SetEventOnCompletion(value, event))) return false;
        const auto until = GetTickCount64() + timeout;
        while (fence->GetCompletedValue() < value) {
            const auto now = GetTickCount64();
            if (now >= until) return false;
            WaitForSingleObject(event, static_cast<DWORD>(until - now));
        }
        return true;
    }
};

SRWLOCK g_render_lock = SRWLOCK_INIT;  // g_renderer and everything in it, and the layouts
std::unique_ptr<Renderer> g_renderer;
int g_normal_layout{-1};
int g_specular_layout{-1};
int g_ambient_layout{-1};
bool g_ground_due{};  // the frame has begun and A has not come yet
bool g_lost{};  // menu thread
enum class Stage { none, ground, scene };
Stage g_stage{};            // the last point of the frame that was seen
ID3D12Resource* g_scene{};  // the lit picture of this frame
ID3D12Resource* g_depth{};  // the depth that A made readable

struct Blobs {
    ComPtr<ID3DBlob> fullscreen_vs, ground_ps, mark_vs, mark_ps, light_cs, average_cs, haze_ps, flake_vs, flake_ps;
    ComPtr<ID3DBlob> root;
};
Blobs g_blobs;

bool compile(const char* source, std::size_t length, const char* entry, const char* target,
             ComPtr<ID3DBlob>& result) {
    ComPtr<ID3DBlob> errors;
    const HRESULT status = D3DCompile(source, length, "snow", nullptr, nullptr, entry, target,
        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &result, &errors);
    if (SUCCEEDED(status)) return true;
    log(std::string("Snow shader ") + entry + " did not compile: " +
        (errors ? static_cast<const char*>(errors->GetBufferPointer()) : hex(status)));
    return false;
}

bool compile_all(Blobs& blobs, const char* source, std::size_t length) {
    return compile(source, length, "fullscreen_vs", "vs_5_0", blobs.fullscreen_vs) &&
        compile(source, length, "ground_ps", "ps_5_0", blobs.ground_ps) &&
        compile(source, length, "mark_vs", "vs_5_0", blobs.mark_vs) &&
        compile(source, length, "mark_ps", "ps_5_0", blobs.mark_ps) &&
        compile(source, length, "light_cs", "cs_5_0", blobs.light_cs) &&
        compile(source, length, "average_cs", "cs_5_0", blobs.average_cs) &&
        compile(source, length, "haze_ps", "ps_5_0", blobs.haze_ps) &&
        compile(source, length, "flake_vs", "vs_5_0", blobs.flake_vs) &&
        compile(source, length, "flake_ps", "ps_5_0", blobs.flake_ps);
}

bool serialize_root(HMODULE runtime, ComPtr<ID3DBlob>& result) {
    const auto serialize = reinterpret_cast<PFN_D3D12_SERIALIZE_ROOT_SIGNATURE>(
        reinterpret_cast<void*>(GetProcAddress(runtime, "D3D12SerializeRootSignature")));
    if (!serialize) return false;
    const D3D12_DESCRIPTOR_RANGE ranges[]{{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kTrackView, 0, 0, 0},
        {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 6, 0, kTrackView}};
    D3D12_ROOT_PARAMETER parameters[4]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable = {2, ranges};
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[2].Descriptor.ShaderRegister = 5;
    parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = 4;
    desc.pParameters = parameters;
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    desc.NumStaticSamplers = 1;
    desc.pStaticSamplers = &sampler;
    ComPtr<ID3DBlob> errors;
    return SUCCEEDED(serialize(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &result, &errors));
}

D3D12_SHADER_BYTECODE code(const ComPtr<ID3DBlob>& blob) {
    return {blob->GetBufferPointer(), blob->GetBufferSize()};
}

bool make_pipelines(Renderer& r, const Blobs& blobs) {
    HRESULT status = r.device->CreateRootSignature(0, blobs.root->GetBufferPointer(),
        blobs.root->GetBufferSize(), IID_PPV_ARGS(&r.root));
    if (FAILED(status)) return log("Snow root signature failed: " + hex(status)), false;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC base{};
    base.pRootSignature = r.root.Get();
    base.SampleMask = UINT_MAX;
    base.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    base.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    base.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    base.SampleDesc.Count = 1;
    D3D12_RENDER_TARGET_BLEND_DESC over{};
    over.BlendEnable = TRUE;
    over.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    over.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    over.BlendOp = D3D12_BLEND_OP_ADD;
    over.SrcBlendAlpha = D3D12_BLEND_ZERO;
    over.DestBlendAlpha = D3D12_BLEND_ONE;
    over.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    over.LogicOp = D3D12_LOGIC_OP_NOOP;
    over.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN |
        D3D12_COLOR_WRITE_ENABLE_BLUE;
    auto whole = over;
    whole.BlendEnable = FALSE;
    whole.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    auto ground = base;
    ground.VS = code(blobs.fullscreen_vs);
    ground.PS = code(blobs.ground_ps);
    ground.BlendState.IndependentBlendEnable = TRUE;
    ground.BlendState.RenderTarget[0] = over;
    ground.BlendState.RenderTarget[1] = whole;
    ground.BlendState.RenderTarget[2] = over;
    ground.BlendState.RenderTarget[3] = whole;
    ground.NumRenderTargets = 4;
    ground.RTVFormats[3] = DXGI_FORMAT_R8_UNORM;
    ground.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    ground.RTVFormats[1] = ground.RTVFormats[2] = DXGI_FORMAT_R8G8B8A8_UNORM;
    if (FAILED(status = r.device->CreateGraphicsPipelineState(&ground, IID_PPV_ARGS(&r.ground))))
        return log("Snow ground pipeline failed: " + hex(status)), false;

    auto marks = base;
    marks.VS = code(blobs.mark_vs);
    marks.PS = code(blobs.mark_ps);
    auto& deepest = marks.BlendState.RenderTarget[0];
    deepest = over;
    deepest.SrcBlend = deepest.DestBlend = deepest.SrcBlendAlpha = deepest.DestBlendAlpha = D3D12_BLEND_ONE;
    deepest.BlendOp = deepest.BlendOpAlpha = D3D12_BLEND_OP_MAX;
    marks.NumRenderTargets = 1;
    marks.RTVFormats[0] = kMapFormat;
    if (FAILED(status = r.device->CreateGraphicsPipelineState(&marks, IID_PPV_ARGS(&r.marks))))
        return log("Snow track pipeline failed: " + hex(status)), false;

    auto veil = base;
    veil.VS = code(blobs.fullscreen_vs);
    veil.PS = code(blobs.haze_ps);
    veil.BlendState.RenderTarget[0] = over;
    veil.BlendState.RenderTarget[0].BlendEnable = FALSE;  // it reads a copy of the picture
    veil.NumRenderTargets = 1;
    veil.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
    if (FAILED(status = r.device->CreateGraphicsPipelineState(&veil, IID_PPV_ARGS(&r.haze))))
        return log("Snow haze pipeline failed: " + hex(status)), false;
    veil.BlendState.RenderTarget[0] = over;
    veil.VS = code(blobs.flake_vs);
    veil.PS = code(blobs.flake_ps);
    if (FAILED(status = r.device->CreateGraphicsPipelineState(&veil, IID_PPV_ARGS(&r.flakes))))
        return log("Snow flake pipeline failed: " + hex(status)), false;

    D3D12_COMPUTE_PIPELINE_STATE_DESC compute{};
    compute.pRootSignature = r.root.Get();
    compute.CS = code(blobs.light_cs);
    if (FAILED(status = r.device->CreateComputePipelineState(&compute, IID_PPV_ARGS(&r.light))))
        return log("Snow light pipeline failed: " + hex(status)), false;
    compute.CS = code(blobs.average_cs);
    if (FAILED(status = r.device->CreateComputePipelineState(&compute, IID_PPV_ARGS(&r.average))))
        return log("Snow light pipeline failed: " + hex(status)), false;
    return true;
}

ComPtr<ID3D12Resource> make_buffer(ID3D12Device* device, UINT64 size, D3D12_HEAP_TYPE type,
                                   D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = flags;
    ComPtr<ID3D12Resource> result;
    device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(&result));
    return result;
}

std::unique_ptr<Renderer> make_renderer(ID3D12Device* device) {
    auto r = std::make_unique<Renderer>();
    r->device = device;
    if (!make_pipelines(*r, g_blobs)) return {};
    D3D12_DESCRIPTOR_HEAP_DESC heap{};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heap.NumDescriptors = kSlots * kSrvCount;
    heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    HRESULT status = device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&r->views));
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap.NumDescriptors = kSlots * kRtvCount;
    heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (SUCCEEDED(status)) status = device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&r->targets));
    if (SUCCEEDED(status)) status = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&r->fence));
    for (auto& slot : r->slots) {
        if (SUCCEEDED(status)) status = device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator));
        if (SUCCEEDED(status)) status = device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
            slot.allocator.Get(), nullptr, IID_PPV_ARGS(&slot.list));
        if (SUCCEEDED(status)) status = slot.list->Close();
    }
    if (FAILED(status)) return log("Snow resources failed: " + hex(status)), nullptr;
    r->constants = make_buffer(device, UINT64{kSlots} * kConstantViews * kConstantStride,
        D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
    r->light_buffer = make_buffer(device, UINT64{kLightEntries} * 16, D3D12_HEAP_TYPE_DEFAULT,
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
    r->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!r->constants || !r->light_buffer || !r->event ||
        FAILED(r->constants->Map(0, nullptr, reinterpret_cast<void**>(&r->mapped))))
        return log("Snow buffers failed."), nullptr;
    r->view_step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    r->target_step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    QueryPerformanceFrequency(&r->frequency);
    QueryPerformanceCounter(&r->previous);
    return r;
}

D3D12_TEXTURE_BARRIER barrier(ID3D12Resource* resource, D3D12_BARRIER_LAYOUT before,
                              D3D12_BARRIER_LAYOUT after) {
    const auto sync = [](D3D12_BARRIER_LAYOUT layout) {
        switch (layout) {
        case D3D12_BARRIER_LAYOUT_UNDEFINED: return D3D12_BARRIER_SYNC_NONE;
        case D3D12_BARRIER_LAYOUT_RENDER_TARGET: return D3D12_BARRIER_SYNC_RENDER_TARGET;
        case D3D12_BARRIER_LAYOUT_COPY_SOURCE:
        case D3D12_BARRIER_LAYOUT_COPY_DEST: return D3D12_BARRIER_SYNC_COPY;
        case D3D12_BARRIER_LAYOUT_SHADER_RESOURCE:
        case D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS: return D3D12_BARRIER_SYNC_ALL_SHADING;
        default: return kReadSync;
        }
    };
    const auto access = [](D3D12_BARRIER_LAYOUT layout) {
        switch (layout) {
        case D3D12_BARRIER_LAYOUT_UNDEFINED: return D3D12_BARRIER_ACCESS_NO_ACCESS;
        case D3D12_BARRIER_LAYOUT_RENDER_TARGET: return D3D12_BARRIER_ACCESS_RENDER_TARGET;
        case D3D12_BARRIER_LAYOUT_COPY_SOURCE: return D3D12_BARRIER_ACCESS_COPY_SOURCE;
        case D3D12_BARRIER_LAYOUT_COPY_DEST: return D3D12_BARRIER_ACCESS_COPY_DEST;
        case D3D12_BARRIER_LAYOUT_SHADER_RESOURCE: return D3D12_BARRIER_ACCESS_SHADER_RESOURCE;
        case D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS: return D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
        default: return kReadAccess;
        }
    };
    D3D12_TEXTURE_BARRIER result{};
    result.SyncBefore = sync(before);
    result.SyncAfter = sync(after);
    result.AccessBefore = access(before);
    result.AccessAfter = access(after);
    result.LayoutBefore = before;
    result.LayoutAfter = after;
    result.pResource = resource;
    result.Subresources.IndexOrFirstMipLevel = 0xffffffff;
    if (before == D3D12_BARRIER_LAYOUT_UNDEFINED) result.Flags = D3D12_TEXTURE_BARRIER_FLAG_DISCARD;
    return result;
}

template <std::size_t N>
void transition(List* list, const std::array<D3D12_TEXTURE_BARRIER, N>& barriers) {
    D3D12_BARRIER_GROUP group{};
    group.Type = D3D12_BARRIER_TYPE_TEXTURE;
    group.NumBarriers = static_cast<UINT32>(N);
    group.pTextureBarriers = barriers.data();
    list->Barrier(1, &group);
}

void light_barrier(Renderer& r, List* list, bool last) {
    D3D12_BUFFER_BARRIER buffer{};
    buffer.SyncBefore = D3D12_BARRIER_SYNC_COMPUTE_SHADING;
    buffer.AccessBefore = D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
    buffer.SyncAfter = last ? D3D12_BARRIER_SYNC_ALL_SHADING : D3D12_BARRIER_SYNC_COMPUTE_SHADING;
    buffer.AccessAfter = last ? D3D12_BARRIER_ACCESS_SHADER_RESOURCE : D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
    buffer.pResource = r.light_buffer.Get();
    buffer.Size = UINT64_MAX;
    D3D12_BARRIER_GROUP group{};
    group.Type = D3D12_BARRIER_TYPE_BUFFER;
    group.NumBarriers = 1;
    group.pBufferBarriers = &buffer;
    list->Barrier(1, &group);
}

void texture_view(Renderer& r, unsigned slot, UINT index, ID3D12Resource* resource, DXGI_FORMAT format) {
    D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.Format = format;
    desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    desc.Texture2D.MipLevels = 1;
    auto handle = r.views->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += SIZE_T{slot * kSrvCount + index} * r.view_step;
    r.device->CreateShaderResourceView(resource, &desc, handle);
}

D3D12_CPU_DESCRIPTOR_HANDLE target_view(Renderer& r, unsigned slot, UINT index, ID3D12Resource* resource,
                                        DXGI_FORMAT format) {
    D3D12_RENDER_TARGET_VIEW_DESC desc{};
    desc.Format = format;
    desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    auto handle = r.targets->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += SIZE_T{slot * kRtvCount + index} * r.target_step;
    r.device->CreateRenderTargetView(resource, &desc, handle);
    return handle;
}

// Starts the next command list. nullptr: the GPU is far behind or a call failed.
List* begin(Renderer& r, unsigned& index) {
    index = r.next;
    auto& slot = r.slots[index];
    if (!r.wait(slot.fence, 100)) return nullptr;
    if (FAILED(slot.allocator->Reset()) || FAILED(slot.list->Reset(slot.allocator.Get(), nullptr))) return nullptr;
    r.next = (r.next + 1) % kSlots;
    return slot.list.Get();
}

D3D12_GPU_VIRTUAL_ADDRESS write_constants(Renderer& r, unsigned slot, unsigned index, const Constants& value) {
    const UINT64 offset = UINT64{slot * kConstantViews + index} * kConstantStride;
    std::memcpy(r.mapped + offset, &value, sizeof(value));
    return r.constants->GetGPUVirtualAddress() + offset;
}

void bind(Renderer& r, List* list, unsigned slot, std::uint64_t width, std::uint32_t height) {
    ID3D12DescriptorHeap* heaps[]{r.views.Get()};
    list->SetDescriptorHeaps(1, heaps);
    auto table = r.views->GetGPUDescriptorHandleForHeapStart();
    table.ptr += UINT64{slot * kSrvCount} * r.view_step;
    list->SetGraphicsRootSignature(r.root.Get());
    list->SetGraphicsRootDescriptorTable(1, table);
    list->SetComputeRootSignature(r.root.Get());
    list->SetComputeRootDescriptorTable(1, table);
    const D3D12_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
    const D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
}

bool same_size(const ComPtr<ID3D12Resource>& copy, const D3D12_RESOURCE_DESC& desc) {
    if (!copy) return false;
    const auto have = copy->GetDesc();
    return have.Width == desc.Width && have.Height == desc.Height && have.Format == desc.Format;
}

bool make_copy(Renderer& r, ComPtr<ID3D12Resource>& copy, ID3D12Resource* source,
               DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN, D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE) {
    auto desc = source->GetDesc();
    if (format != DXGI_FORMAT_UNKNOWN) desc.Format = format;
    if (same_size(copy, desc)) return true;
    // Earlier frames may still read the old one.
    if (copy && !r.wait(r.fence_value, 1000)) return false;
    copy.Reset();
    desc.Flags = flags;
    desc.Alignment = 0;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    const HRESULT status = r.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&copy));
    if (FAILED(status)) log("Snow texture copy failed: " + hex(status));
    return SUCCEEDED(status);
}

// Once per frame, before the first list.
void advance(Renderer& r, float outdoors) {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const double step = std::clamp(static_cast<double>(now.QuadPart - r.previous.QuadPart) /
        static_cast<double>(r.frequency.QuadPart), 0.0, 0.1);
    r.previous = now;
    r.time += step;
    // Slow gusts; the offset is summed so a change of wind never makes flakes jump.
    r.drift[0] += step * (0.9 + 0.6 * std::sin(r.time * 0.13) + 0.3 * std::sin(r.time * 0.47));
    r.drift[1] += step * (0.4 + 0.5 * std::sin(r.time * 0.09 + 1.0));
    r.drift[2] += step * 1.15;
    const auto ease = [step](float& value, float target, float rise, float drop) {
        const float limit = static_cast<float>(step) / (target > value ? rise : drop);
        value += std::clamp(target - value, -limit, limit);
    };
    // The first flakes come at once, the ground turns white over a few seconds.
    ease(r.falling, g_falling.load(), 2.5f, 1.5f);
    ease(r.cover, g_ground.load(), 7.0f, 2.5f);
    ease(r.outdoors, outdoors, 0.8f, 0.8f);
    g_melted.store(r.falling <= 0.0f && r.cover <= 0.0f, std::memory_order_release);
    ++r.frames;
}

Constants make_constants(const Renderer& r, const Camera& camera, std::uint64_t width, std::uint32_t height) {
    Constants c{};
    std::copy_n(camera.position, 3, c.cam);
    std::copy_n(camera.right, 3, c.right);
    std::copy_n(camera.up, 3, c.up);
    std::copy_n(camera.forward, 3, c.forward);
    c.tan_x = camera.tan_y * static_cast<float>(width) / static_cast<float>(height);
    c.tan_y = camera.tan_y;
    c.time = static_cast<float>(std::fmod(r.time, 3600.0));
    c.near_plane = camera.near_plane;
    c.size[0] = static_cast<float>(width);
    c.size[1] = static_cast<float>(height);
    c.ground = r.cover;
    c.outdoors = r.outdoors;
    for (int i = 0; i < 3; ++i) c.drift[i] = static_cast<float>(r.drift[i]);
    c.brightness = g_tune.brightness;
    c.smooth_lum = 0.12f;
    c.shelter = camera.shelter;
    return c;
}


// The map and the buffer for the marks. False: the snow stays without tracks.
bool make_track_map(Renderer& r) {
    if (r.track_map) return true;
    if (r.map_failed) return false;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = desc.Height = kMapSize;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Format = kMapFormat;
    desc.SampleDesc.Count = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE clear{};
    clear.Format = kMapFormat;
    HRESULT status = r.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_COMMON, &clear, IID_PPV_ARGS(&r.track_map));
    if (SUCCEEDED(status)) {
        r.mark_buffer = make_buffer(r.device.Get(), kSlots * kMarkBytes, D3D12_HEAP_TYPE_UPLOAD,
            D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
        status = r.mark_buffer ? r.mark_buffer->Map(0, nullptr, reinterpret_cast<void**>(&r.mapped_marks)) :
            E_OUTOFMEMORY;
    }
    if (SUCCEEDED(status)) return true;
    log("Snow track map failed: " + hex(status));
    r.track_map.Reset();
    r.mark_buffer.Reset();
    r.map_failed = true;
    return false;
}

// Copies the marks for this slot. Returns how many there are.
UINT take_marks(Renderer& r, unsigned slot) {
    const Exclusive guard(g_marks_lock);
    if (g_marks.empty() || !make_track_map(r)) return 0;
    const auto count = std::min<std::size_t>(g_marks.size(), kMaxMarks);
    std::memcpy(r.mapped_marks + slot * kMarkBytes, g_marks.data(), count * sizeof(snow_tracks::Mark));
    return static_cast<UINT>(count);
}

// A: the G-buffer. The colour was just made readable. The others are still what the game's last pass
// left them as: render targets, or written by its compute shaders.
List* record_ground(Renderer& r, const GBuffer& g, ID3D12Resource* depth, const Camera& camera) {
    if (!make_copy(r, r.colour_copy, g.colour) || !make_copy(r, r.normal_copy, g.normal) ||
        !make_copy(r, r.cover_mask, g.normal, DXGI_FORMAT_R8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))
        return nullptr;
    unsigned slot{};
    auto* list = begin(r, slot);
    if (!list) return nullptr;
    constexpr auto read = D3D12_BARRIER_LAYOUT_GENERIC_READ;
    constexpr auto target = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
    constexpr auto source = D3D12_BARRIER_LAYOUT_COPY_SOURCE;
    constexpr auto dest = D3D12_BARRIER_LAYOUT_COPY_DEST;
    constexpr auto undefined = D3D12_BARRIER_LAYOUT_UNDEFINED;
    constexpr auto sampled = D3D12_BARRIER_LAYOUT_SHADER_RESOURCE;
    const auto normal = static_cast<D3D12_BARRIER_LAYOUT>(g_normal_layout);
    const auto specular = static_cast<D3D12_BARRIER_LAYOUT>(g_specular_layout);
    const auto ambient = static_cast<D3D12_BARRIER_LAYOUT>(g_ambient_layout);
    transition(list, std::array{barrier(g.colour, read, source), barrier(g.normal, normal, source),
        barrier(r.colour_copy.Get(), undefined, dest), barrier(r.normal_copy.Get(), undefined, dest)});
    list->CopyResource(r.colour_copy.Get(), g.colour);
    list->CopyResource(r.normal_copy.Get(), g.normal);
    transition(list, std::array{barrier(g.colour, source, target), barrier(g.normal, source, target),
        barrier(g.specular, specular, target), barrier(r.cover_mask.Get(), undefined, target),
        barrier(r.colour_copy.Get(), dest, sampled), barrier(r.normal_copy.Get(), dest, sampled)});
    if (ambient != read) transition(list, std::array{barrier(g.ambient, ambient, read)});

    texture_view(r, slot, 0, r.colour_copy.Get(), DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    texture_view(r, slot, 1, r.normal_copy.Get(), DXGI_FORMAT_R8G8B8A8_UNORM);
    texture_view(r, slot, 2, g.ambient, DXGI_FORMAT_R8G8B8A8_UNORM);
    texture_view(r, slot, 3, depth, DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS);
    texture_view(r, slot, 4, nullptr, DXGI_FORMAT_R16G16B16A16_FLOAT);
    const D3D12_CPU_DESCRIPTOR_HANDLE targets[]{
        target_view(r, slot, 0, g.colour, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB),
        target_view(r, slot, 1, g.normal, DXGI_FORMAT_R8G8B8A8_UNORM),
        target_view(r, slot, 2, g.specular, DXGI_FORMAT_R8G8B8A8_UNORM),
        target_view(r, slot, 3, r.cover_mask.Get(), DXGI_FORMAT_R8_UNORM)};
    constexpr float bare[4]{};
    list->ClearRenderTargetView(targets[3], bare, 0, nullptr);
    const UINT marks = take_marks(r, slot);
    texture_view(r, slot, kTrackView, marks ? r.track_map.Get() : nullptr, kMapFormat);
    auto values = make_constants(r, camera, g.width, g.height);
    if (marks) {
        // Whole texels, or the marks would shimmer as the camera moves.
        for (int i = 0; i < 2; ++i)
            values.map[i] = std::floor((camera.position[i] + camera.forward[i] * 14.0f) / kMapTexel) * kMapTexel;
        values.map_width = kMapSize * kMapTexel;
        values.map_on = 1.0f;
    }
    bind(r, list, slot, g.width, g.height);
    list->SetGraphicsRootConstantBufferView(0, write_constants(r, slot, 0, values));
    if (marks) {
        const auto map = target_view(r, slot, 4, r.track_map.Get(), kMapFormat);
        transition(list, std::array{barrier(r.track_map.Get(), undefined, target)});
        list->ClearRenderTargetView(map, bare, 0, nullptr);
        const D3D12_VIEWPORT viewport{0, 0, float{kMapSize}, float{kMapSize}, 0, 1};
        const D3D12_RECT scissor{0, 0, LONG{kMapSize}, LONG{kMapSize}};
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->SetGraphicsRootShaderResourceView(2, r.mark_buffer->GetGPUVirtualAddress() + slot * kMarkBytes);
        list->OMSetRenderTargets(1, &map, FALSE, nullptr);
        list->SetPipelineState(r.marks.Get());
        list->DrawInstanced(6, marks, 0, 0);
        transition(list, std::array{barrier(r.track_map.Get(), target, sampled)});
        const D3D12_VIEWPORT whole{0, 0, static_cast<float>(g.width), static_cast<float>(g.height), 0, 1};
        const D3D12_RECT all{0, 0, static_cast<LONG>(g.width), static_cast<LONG>(g.height)};
        list->RSSetViewports(1, &whole);
        list->RSSetScissorRects(1, &all);
    }
    list->SetGraphicsRootShaderResourceView(2, r.light_buffer->GetGPUVirtualAddress());
    list->OMSetRenderTargets(4, targets, FALSE, nullptr);
    list->SetPipelineState(r.ground.Get());
    list->DrawInstanced(3, 1, 0, 0);
    transition(list, std::array{barrier(g.colour, target, read), barrier(g.normal, target, normal),
        barrier(g.specular, target, specular), barrier(r.cover_mask.Get(), target, sampled)});
    if (ambient != read) transition(list, std::array{barrier(g.ambient, read, ambient)});
    if (FAILED(list->Close())) return nullptr;
    r.slots[slot].fence = r.fence_value + 1;
    r.mask_frame = r.frames;
    return list;
}

// Close flakes one by one, and a wider, sparser volume behind them. The target is bound.
void draw_flakes(Renderer& r, List* list, unsigned slot, Constants values) {
    const auto draw = [&](unsigned index, float box, float size, float first, float seed, float full) {
        values.box = box;
        values.flake_size = size;
        values.first = first;
        values.seed = seed;
        list->SetGraphicsRootConstantBufferView(0, write_constants(r, slot, index, values));
        list->DrawInstanced(6, static_cast<UINT>(full * r.falling * std::sqrt(r.falling)), 0, 0);
    };
    list->SetPipelineState(r.flakes.Get());
    draw(1, 56.0f, g_tune.wide_size, 5.5f, 900001.0f, g_tune.wide);
    draw(2, 15.0f, g_tune.close_size, 0.5f, 17.0f, g_tune.close);
}

// B: the lit picture. Both it and the depth are readable. Snow under coloured lamps gets its white
// back and the veil goes in here; the flakes only when no upscaled picture follows.
List* record_scene(Renderer& r, ID3D12Resource* scene, ID3D12Resource* depth, const Camera& camera) {
    if (!make_copy(r, r.depth_copy, depth, DXGI_FORMAT_R32_FLOAT) || !make_copy(r, r.scene_copy, scene)) return nullptr;
    const auto desc = scene->GetDesc();
    unsigned slot{};
    auto* list = begin(r, slot);
    if (!list) return nullptr;
    // By the time of C the game may be writing its depth again.
    constexpr auto undefined = D3D12_BARRIER_LAYOUT_UNDEFINED;
    constexpr auto dest = D3D12_BARRIER_LAYOUT_COPY_DEST;
    constexpr auto sampled = D3D12_BARRIER_LAYOUT_SHADER_RESOURCE;
    transition(list, std::array{barrier(r.depth_copy.Get(), undefined, dest),
        barrier(r.scene_copy.Get(), undefined, dest)});
    const D3D12_TEXTURE_COPY_LOCATION to{r.depth_copy.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
    const D3D12_TEXTURE_COPY_LOCATION from{depth, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
    list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    list->CopyResource(r.scene_copy.Get(), scene);
    transition(list, std::array{barrier(r.depth_copy.Get(), dest, sampled),
        barrier(r.scene_copy.Get(), dest, sampled)});

    const bool masked = r.mask_frame == r.frames && r.cover_mask;
    texture_view(r, slot, 0, nullptr, DXGI_FORMAT_R8G8B8A8_UNORM);
    texture_view(r, slot, 1, masked ? r.cover_mask.Get() : nullptr, DXGI_FORMAT_R8_UNORM);
    texture_view(r, slot, 2, nullptr, DXGI_FORMAT_R8G8B8A8_UNORM);
    texture_view(r, slot, 3, r.depth_copy.Get(), DXGI_FORMAT_R32_FLOAT);
    texture_view(r, slot, 4, r.scene_copy.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT);
    texture_view(r, slot, kTrackView, nullptr, kMapFormat);
    const auto target = target_view(r, slot, 0, scene, DXGI_FORMAT_R16G16B16A16_FLOAT);
    bind(r, list, slot, desc.Width, desc.Height);
    auto values = make_constants(r, camera, desc.Width, desc.Height);
    values.haze = r.falling;
    const auto constants = write_constants(r, slot, 0, values);
    list->SetComputeRootConstantBufferView(0, constants);
    list->SetComputeRootUnorderedAccessView(3, r.light_buffer->GetGPUVirtualAddress());
    list->SetPipelineState(r.light.Get());
    list->Dispatch(4, 3, 1);
    light_barrier(r, list, false);
    list->SetPipelineState(r.average.Get());
    list->Dispatch(1, 1, 1);
    light_barrier(r, list, true);

    transition(list, std::array{barrier(scene, D3D12_BARRIER_LAYOUT_GENERIC_READ,
        D3D12_BARRIER_LAYOUT_RENDER_TARGET)});
    list->OMSetRenderTargets(1, &target, FALSE, nullptr);
    list->SetGraphicsRootShaderResourceView(2, r.light_buffer->GetGPUVirtualAddress());
    list->SetGraphicsRootConstantBufferView(0, constants);
    list->SetPipelineState(r.haze.Get());
    list->DrawInstanced(3, 1, 0, 0);
    if (r.frames - r.output_frame > 10) draw_flakes(r, list, slot, values);
    transition(list, std::array{barrier(scene, D3D12_BARRIER_LAYOUT_RENDER_TARGET,
        D3D12_BARRIER_LAYOUT_GENERIC_READ)});
    if (FAILED(list->Close())) return nullptr;
    r.slots[slot].fence = r.fence_value + 1;
    return list;
}

// C: the upscaled picture. The upscaler takes small fast things for noise, so the flakes come after it.
List* record_flakes(Renderer& r, ID3D12Resource* output, const Camera& camera) {
    const auto desc = output->GetDesc();
    unsigned slot{};
    auto* list = begin(r, slot);
    if (!list) return nullptr;
    for (UINT i = 0; i < 3; ++i) texture_view(r, slot, i, nullptr, DXGI_FORMAT_R8G8B8A8_UNORM);
    texture_view(r, slot, 3, r.depth_copy.Get(), DXGI_FORMAT_R32_FLOAT);
    texture_view(r, slot, 4, nullptr, DXGI_FORMAT_R16G16B16A16_FLOAT);
    texture_view(r, slot, kTrackView, nullptr, kMapFormat);
    const auto target = target_view(r, slot, 0, output, DXGI_FORMAT_R16G16B16A16_FLOAT);
    bind(r, list, slot, desc.Width, desc.Height);
    transition(list, std::array{barrier(output, D3D12_BARRIER_LAYOUT_GENERIC_READ,
        D3D12_BARRIER_LAYOUT_RENDER_TARGET)});
    list->OMSetRenderTargets(1, &target, FALSE, nullptr);
    list->SetGraphicsRootShaderResourceView(2, r.light_buffer->GetGPUVirtualAddress());
    draw_flakes(r, list, slot, make_constants(r, camera, desc.Width, desc.Height));
    transition(list, std::array{barrier(output, D3D12_BARRIER_LAYOUT_RENDER_TARGET,
        D3D12_BARRIER_LAYOUT_GENERIC_READ)});
    if (FAILED(list->Close())) return nullptr;
    r.slots[slot].fence = r.fence_value + 1;
    return list;
}

// ---------------------------------------------------------------------------------------------
// Hooks. They only watch, except for the lists added to a submission.

using CreateRtvFn = void(STDMETHODCALLTYPE*)(ID3D12Device*, ID3D12Resource*,
    const D3D12_RENDER_TARGET_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE);
using SetTargetsFn = void(STDMETHODCALLTYPE*)(List*, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE*, BOOL,
    const D3D12_CPU_DESCRIPTOR_HANDLE*);
using BarrierFn = void(STDMETHODCALLTYPE*)(List*, UINT32, const D3D12_BARRIER_GROUP*);
using ResetFn = HRESULT(STDMETHODCALLTYPE*)(List*, ID3D12CommandAllocator*, ID3D12PipelineState*);
using ExecuteFn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
CreateRtvFn g_create_rtv{};
SetTargetsFn g_set_targets{};
BarrierFn g_barrier{};
ResetFn g_reset{};
ExecuteFn g_execute{};

void STDMETHODCALLTYPE hooked_create_rtv(ID3D12Device* device, ID3D12Resource* resource,
        const D3D12_RENDER_TARGET_VIEW_DESC* desc, D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    const ActiveCall active;
    if (!t_own_work) {
        const Exclusive guard(g_lock);
        if (g_targets.size() > 100000) g_targets.clear();
        g_targets[handle.ptr] = {resource, desc ? desc->Format : DXGI_FORMAT_UNKNOWN};
    }
    g_create_rtv(device, resource, desc, handle);
}

bool take_device(List* list) {
    if (g_device.load(std::memory_order_acquire) && g_rtv_step.load(std::memory_order_acquire)) return true;
    ID3D12Device* device{};
    if (FAILED(list->GetDevice(IID_PPV_ARGS(&device)))) return false;
    g_rtv_step.store(device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV), std::memory_order_release);
    ID3D12Device* none{};
    if (!g_device.compare_exchange_strong(none, device)) device->Release();
    return true;
}

// g_lock is held.
void use_gbuffer(const GBuffer& found) {
    g_gbuffer = found;
    g_colour.store(found.colour);
    g_normal.store(found.normal);
    g_specular.store(found.specular);
    g_ambient.store(found.ambient);
    g_motion.store(found.motion);
    g_width.store(found.width);
    g_height.store(found.height);
}

// The game keeps its target views for minutes, so the views alone can be long in coming. Every frame
// begins with the barriers that make the G-buffer the target, in the order of the targets.
void learn_from_barrier(List* list, const D3D12_TEXTURE_BARRIER& b) {
    thread_local GBuffer opening;
    thread_local List* opening_list{};
    thread_local int plain{};
    if (b.LayoutAfter != D3D12_BARRIER_LAYOUT_RENDER_TARGET) return;
    if (b.pResource == g_colour.load(std::memory_order_acquire)) {
        opening_list = nullptr;
        return;
    }
    const auto desc = b.pResource->GetDesc();
    if (desc.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS && desc.MipLevels == 1 && desc.SampleDesc.Count == 1) {
        opening = {b.pResource, nullptr, nullptr, nullptr, nullptr, desc.Width, desc.Height};
        opening_list = list;
        plain = 0;
        return;
    }
    if (list != opening_list) return;
    const bool fits = desc.Width == opening.width && desc.Height == opening.height;
    if (fits && desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM) {
        if (plain < 3) std::array{&opening.normal, &opening.specular, &opening.ambient}[plain][0] = b.pResource;
        ++plain;
        return;
    }
    opening_list = nullptr;
    if (!fits || desc.Format != DXGI_FORMAT_R16G16_FLOAT || plain < 3 || plain > 4 || !take_device(list)) return;
    opening.motion = b.pResource;
    const Exclusive guard(g_lock);
    use_gbuffer(opening);
}

void learn_targets(List* list, const D3D12_CPU_DESCRIPTOR_HANDLE* handles, bool range) {
    if (!take_device(list)) return;
    const auto step = g_rtv_step.load(std::memory_order_acquire);
    const Exclusive guard(g_lock);
    std::array<Target, 6> bound{};
    for (UINT i = 0; i < 6; ++i) {
        const auto found = g_targets.find(range ? handles[0].ptr + SIZE_T{i} * step : handles[i].ptr);
        if (found == g_targets.end() || !found->second.resource) return;
        bound[i] = found->second;
    }
    if (bound[0].view != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) return;
    if (bound[0].resource == g_gbuffer.colour && bound[1].resource == g_gbuffer.normal &&
        bound[2].resource == g_gbuffer.specular && bound[3].resource == g_gbuffer.ambient) return;
    const auto desc = bound[0].resource->GetDesc();
    GBuffer found{bound[0].resource, bound[1].resource, bound[2].resource, bound[3].resource, nullptr,
        desc.Width, desc.Height};
    for (int i = 1; i < 6; ++i) {
        const auto other = bound[i].resource->GetDesc();
        if (other.Width != desc.Width || other.Height != desc.Height || other.SampleDesc.Count != 1) return;
        if (i < 4 && other.Format != DXGI_FORMAT_R8G8B8A8_UNORM) return;
        if (i >= 4 && other.Format == DXGI_FORMAT_R16G16_FLOAT) found.motion = bound[i].resource;
    }
    if (!found.motion || desc.Format != DXGI_FORMAT_R8G8B8A8_TYPELESS) return;
    use_gbuffer(found);
}

void STDMETHODCALLTYPE hooked_set_targets(List* list, UINT count, const D3D12_CPU_DESCRIPTOR_HANDLE* handles,
        BOOL range, const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
    const ActiveCall active;
    if (count == 6 && handles && !t_own_work) learn_targets(list, handles, range != FALSE);
    g_set_targets(list, count, handles, range, depth);
}


void watch(List* list, const D3D12_TEXTURE_BARRIER& b) {
    const auto before = b.LayoutBefore, after = b.LayoutAfter;
    auto* const resource = b.pResource;
    const auto with_info = [&](auto change) {
        const Exclusive guard(g_lock);
        change(g_lists[list]);
        g_marked.store(static_cast<std::uint32_t>(g_lists.size()), std::memory_order_release);
    };
    if (resource == g_normal.load(std::memory_order_acquire))
        return with_info([&](ListInfo& info) { info.normal_layout = after; });
    if (resource == g_specular.load(std::memory_order_acquire))
        return with_info([&](ListInfo& info) { info.specular_layout = after; });
    if (resource == g_ambient.load(std::memory_order_acquire))
        return with_info([&](ListInfo& info) { info.ambient_layout = after; });
    if (resource == g_colour.load(std::memory_order_acquire))
        return with_info([&](ListInfo& info) {
            info.colour_readable = after == D3D12_BARRIER_LAYOUT_GENERIC_READ;
            if (after == D3D12_BARRIER_LAYOUT_RENDER_TARGET && (before == D3D12_BARRIER_LAYOUT_GENERIC_READ ||
                before == D3D12_BARRIER_LAYOUT_COMMON || before == D3D12_BARRIER_LAYOUT_UNDEFINED)) info.begins = true;
        });
    if (after != D3D12_BARRIER_LAYOUT_GENERIC_READ) {
        if (before == D3D12_BARRIER_LAYOUT_GENERIC_READ && g_marked.load(std::memory_order_acquire)) {
            const Exclusive guard(g_lock);
            const auto entry = g_lists.find(list);
            if (entry != g_lists.end() && entry->second.depth == resource) entry->second.depth = nullptr;
        }
        return;
    }
    if (before == D3D12_BARRIER_LAYOUT_RENDER_TARGET) {
        if (resource == g_motion.load(std::memory_order_acquire))
            return with_info([](ListInfo& info) { info.motion_readable = true; });
        const auto desc = resource->GetDesc();
        if (desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && desc.Width == g_width.load() &&
            desc.Height == g_height.load() && (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))
            with_info([&](ListInfo& info) { info.scene = resource; });
    } else if (before == D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS) {
        // What the upscaler wrote: the picture's format and shape, at least as large.
        const auto desc = resource->GetDesc();
        const auto width = g_width.load();
        const auto height = g_height.load();
        constexpr auto flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        if (desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT && (desc.Flags & flags) == flags && height &&
            desc.DepthOrArraySize == 1 && desc.MipLevels == 1 && desc.Width >= width && desc.Height + 16 > height &&
            std::abs(static_cast<double>(desc.Width) * height / (static_cast<double>(width) * desc.Height) - 1.0) < 0.03)
            with_info([&](ListInfo& info) { info.output = resource; });
    } else if (before == D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE) {
        const auto desc = resource->GetDesc();
        if (desc.Format == DXGI_FORMAT_R32G8X24_TYPELESS && desc.Width == g_width.load() &&
            desc.Height == g_height.load() && !(desc.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE))
            with_info([&](ListInfo& info) { info.depth = resource; });
    }
}

void STDMETHODCALLTYPE hooked_barrier(List* list, UINT32 count, const D3D12_BARRIER_GROUP* groups) {
    const ActiveCall active;
    if (!t_own_work && groups) {
        for (UINT32 i = 0; i < count; ++i) {
            if (groups[i].Type != D3D12_BARRIER_TYPE_TEXTURE) continue;
            for (UINT32 k = 0; k < groups[i].NumBarriers; ++k) {
                const auto& b = groups[i].pTextureBarriers[k];
                if (!b.pResource) continue;
                learn_from_barrier(list, b);
                if (g_colour.load(std::memory_order_acquire)) watch(list, b);
            }
        }
    }
    g_barrier(list, count, groups);
}

HRESULT STDMETHODCALLTYPE hooked_reset(List* list, ID3D12CommandAllocator* allocator, ID3D12PipelineState* state) {
    const ActiveCall active;
    if (!t_own_work && g_marked.load(std::memory_order_acquire)) {
        const Exclusive guard(g_lock);
        g_lists.erase(list);
        g_marked.store(static_cast<std::uint32_t>(g_lists.size()), std::memory_order_release);
    }
    return g_reset(list, allocator, state);
}

void STDMETHODCALLTYPE hooked_execute(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists) {
    const ActiveCall active;
    if (t_own_work || !lists || !g_marked.load(std::memory_order_acquire)) return g_execute(queue, count, lists);

    struct Found { UINT index; ListInfo info; };
    std::vector<Found> found;
    GBuffer gbuffer;
    Camera camera;
    bool has_camera{};
    {
        const Exclusive guard(g_lock);
        for (UINT i = 0; i < count; ++i) {
            const auto entry = g_lists.find(lists[i]);
            if (entry == g_lists.end()) continue;
            found.push_back({i, entry->second});
            g_lists.erase(entry);
        }
        g_marked.store(static_cast<std::uint32_t>(g_lists.size()), std::memory_order_release);
        gbuffer = g_gbuffer;
        camera = g_camera;
        has_camera = g_has_camera;
    }
    if (found.empty()) return g_execute(queue, count, lists);

    const Exclusive guard(g_render_lock);
    std::vector<ID3D12CommandList*> submission;
    UINT copied{};
    t_own_work = true;
    const bool direct = queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT;
    for (const auto& [index, info] : found) {
        if (info.normal_layout >= 0) g_normal_layout = info.normal_layout;
        if (info.specular_layout >= 0) g_specular_layout = info.specular_layout;
        if (info.ambient_layout >= 0) g_ambient_layout = info.ambient_layout;
        if (direct && info.begins) {
            g_ground_due = true;
            g_stage = Stage::none;
        }
        // Later lists of the frame make the colour and the depth readable once more; only the first is A.
        const bool ground = direct && g_ground_due && info.colour_readable && info.depth;
        const bool scene = direct && !ground && info.motion_readable && info.scene && g_stage == Stage::ground;
        const bool output = direct && !ground && !scene && info.output && g_stage == Stage::scene &&
            info.output != g_scene;
        if (!ground && !scene && !output) continue;
        g_last_frame.store(GetTickCount64(), std::memory_order_release);
        if (ground) {
            g_depth = info.depth;
            g_ground_due = false;
        }
        List* own{};
        if (g_renderer && has_camera && !g_failed.load(std::memory_order_acquire)) {
            auto& r = *g_renderer;
            const auto usable = [](int layout) {
                return layout == D3D12_BARRIER_LAYOUT_RENDER_TARGET || layout == D3D12_BARRIER_LAYOUT_GENERIC_READ ||
                    layout == D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS;
            };
            if (ground) {
                advance(r, camera.outdoors);
                if (r.cover > 0.0f && r.outdoors > 0.0f && usable(g_normal_layout) && usable(g_specular_layout) &&
                    usable(g_ambient_layout))
                    own = record_ground(r, gbuffer, info.depth, camera);
            } else if (output) {
                if (r.depth_copy && r.falling > 0.0f && r.outdoors > 0.0f) {
                    // Not in a frame that already got its flakes at B.
                    if (r.frames - r.output_frame <= 10) own = record_flakes(r, info.output, camera);
                }
                r.output_frame = r.frames;
            } else if ((r.falling > 0.0f || r.cover > 0.0f) && r.outdoors > 0.0f) {
                own = record_scene(r, info.scene, g_depth, camera);
            }
        }
        g_stage = ground ? Stage::ground : scene ? Stage::scene : Stage::none;
        if (scene) g_scene = info.scene;
        if (!own) continue;
        submission.insert(submission.end(), lists + copied, lists + index + 1);
        submission.push_back(own);
        copied = index + 1;
    }
    if (submission.empty()) {
        t_own_work = false;
        return g_execute(queue, count, lists);
    }
    submission.insert(submission.end(), lists + copied, lists + count);
    g_execute(queue, static_cast<UINT>(submission.size()), submission.data());
    queue->Signal(g_renderer->fence.Get(), ++g_renderer->fence_value);
    t_own_work = false;
}

struct Hook {
    void* target{};
    void* replacement{};
    void** original{};
};
std::array<Hook, 5> g_hooks{};

// The shaders and the pipelines take seconds while the game keeps the processor busy. The menu's thread
// must not wait for them: its window belongs to the game's, and the game would stop taking input too.
std::thread g_worker;                // menu thread
std::atomic<bool> g_worker_done{};
std::unique_ptr<Renderer> g_made;    // these two are the worker's until it is done
std::string g_made_in;

void prepare(ID3D12Device* device) noexcept {
    t_own_work = true;
    try {
        const auto began = GetTickCount64();
        const bool compiled = g_blobs.flake_ps ||
            compile_all(g_blobs, snow::kShaderSource, sizeof(snow::kShaderSource) - 1);
        const auto shaders = GetTickCount64();
        if (compiled) g_made = make_renderer(device);
        const auto end = GetTickCount64();
        FILETIME created{}, exited{}, kernel{}, user{};
        GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user);
        const auto ms = [](const FILETIME& time) {
            return ((std::uint64_t{time.dwHighDateTime} << 32) | time.dwLowDateTime) / 10000;
        };
        g_made_in = std::to_string(end - began) + " ms: shaders " + std::to_string(shaders - began) +
            ", pipelines " + std::to_string(end - shaders) + ", processor time " +
            std::to_string(ms(kernel) + ms(user));
    } catch (...) {
        g_made.reset();
    }
    t_own_work = false;
    g_worker_done.store(true, std::memory_order_release);
}

void* method(void* object, std::size_t index) { return (*static_cast<void***>(object))[index]; }

bool find_methods() {
    const auto runtime = GetModuleHandleW(L"d3d12.dll");
    if (!runtime) return log("Snow: the game's Direct3D 12 runtime is not loaded."), false;
    const auto create = reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(
        reinterpret_cast<void*>(GetProcAddress(runtime, "D3D12CreateDevice")));
    if (!create || !serialize_root(runtime, g_blobs.root)) return log("Snow: Direct3D 12 entry points are missing."), false;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> list;
    ComPtr<ID3D12CommandQueue> queue;
    HRESULT status = create(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device));
    if (SUCCEEDED(status)) status = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
    if (SUCCEEDED(status)) status = device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
        allocator.Get(), nullptr, IID_PPV_ARGS(&list));
    const D3D12_COMMAND_QUEUE_DESC desc{};
    if (SUCCEEDED(status)) status = device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue));
    if (FAILED(status)) return log("Snow: no usable Direct3D 12 device: " + hex(status)), false;
    list->Close();
    // Positions in the public COM interfaces.
    g_hooks = {{
        {method(device.Get(), 20), reinterpret_cast<void*>(&hooked_create_rtv), reinterpret_cast<void**>(&g_create_rtv)},
        {method(list.Get(), 46), reinterpret_cast<void*>(&hooked_set_targets), reinterpret_cast<void**>(&g_set_targets)},
        {method(list.Get(), 80), reinterpret_cast<void*>(&hooked_barrier), reinterpret_cast<void**>(&g_barrier)},
        {method(list.Get(), 10), reinterpret_cast<void*>(&hooked_reset), reinterpret_cast<void**>(&g_reset)},
        {method(queue.Get(), 10), reinterpret_cast<void*>(&hooked_execute), reinterpret_cast<void**>(&g_execute)},
    }};
    return true;
}

} // namespace

bool installed() noexcept { return g_installed; }
bool prepared() noexcept { return g_renderer != nullptr; }

bool install(Log output) noexcept {
    if (g_installed) return true;
    g_log = output;
    if (!find_methods()) return false;
    g_failed = false;
    std::size_t created{};
    MH_STATUS status = MH_OK;
    for (; created < g_hooks.size(); ++created) {
        status = MH_CreateHook(g_hooks[created].target, g_hooks[created].replacement, g_hooks[created].original);
        if (status != MH_OK) break;
    }
    if (status == MH_OK) {
        for (const auto& hook : g_hooks) MH_QueueEnableHook(hook.target);
        status = MH_ApplyQueued();
    }
    g_installed = true;
    if (status == MH_OK) return true;
    log(std::string("Snow hooks failed: ") + MH_StatusToString(status));
    for (std::size_t i = created; i < g_hooks.size(); ++i) g_hooks[i].target = nullptr;
    remove();
    return false;
}

bool update() noexcept {
    if (!g_installed || g_failed.load(std::memory_order_acquire)) return !g_failed.load(std::memory_order_acquire);
    {
        const Exclusive guard(g_render_lock);
        if (g_renderer) {
            // For bug reports: snow that is on but finds no picture to draw into.
            const bool lost = GetTickCount64() - g_last_frame.load(std::memory_order_acquire) > 1500;
            if (lost != g_lost) {
                g_lost = lost;
                log(lost ? "Snow: no frame recognised for 1.5 s (menu, loading or paused game)."
                         : "Snow: frames are back.");
            }
            return true;
        }
    }
    auto* const device = g_device.load(std::memory_order_acquire);
    if (!device) return true;  // The next frame shows it.
    if (!g_worker.joinable()) {
        g_worker_done.store(false, std::memory_order_release);
        try {
            g_worker = std::thread(prepare, device);
        } catch (...) {
            log("Snow: no thread to prepare it.");
            g_failed.store(true, std::memory_order_release);
            return false;
        }
        return true;
    }
    if (!g_worker_done.load(std::memory_order_acquire)) return true;
    g_worker.join();
    if (!g_made) {
        g_failed.store(true, std::memory_order_release);
        return false;
    }
    log("Snow is drawing into the game's frame (prepared in " + g_made_in + ").");
    const Exclusive guard(g_render_lock);
    g_renderer = std::move(g_made);
    g_last_frame.store(GetTickCount64(), std::memory_order_release);
    return true;
}

bool remove() noexcept {
    if (!g_installed) return true;
    if (g_worker.joinable()) g_worker.join();
    g_made.reset();
    bool disabled = true;
    for (const auto& hook : g_hooks) {
        if (!hook.target) continue;
        const auto status = MH_DisableHook(hook.target);
        disabled = disabled && (status == MH_OK || status == MH_ERROR_DISABLED);
    }
    if (!disabled) return log("The snow hooks could not be disabled."), false;
    // A thread may be about to enter or leave a hook.
    for (int idle = 0, tries = 0; idle < 5; ++tries) {
        if (tries > 500) return log("The snow hooks stayed busy."), false;
        idle = g_active.load(std::memory_order_acquire) == 0 ? idle + 1 : 0;
        Sleep(10);
    }
    for (auto& hook : g_hooks) {
        if (hook.target && MH_RemoveHook(hook.target) != MH_OK)
            return log("The snow hooks could not be removed."), false;
        hook = {};
    }
    if (g_renderer) {
        const auto frames = g_renderer->frames;
        if (g_renderer->wait(g_renderer->fence_value, 3000)) {
            g_renderer.reset();
        } else {
            log("The GPU did not finish the last snow frame; its resources stay allocated.");
            static_cast<void>(g_renderer.release());
        }
        log("Snow stopped after " + std::to_string(frames) + " frames.");
    }
    if (auto* device = g_device.exchange(nullptr)) device->Release();
    g_targets.clear();
    g_lists.clear();
    g_marked = 0;
    g_gbuffer = {};
    g_colour = g_normal = g_specular = g_ambient = g_motion = nullptr;
    g_width = 0;
    g_height = 0;
    g_normal_layout = g_specular_layout = g_ambient_layout = -1;
    g_ground_due = false;
    g_stage = Stage::none;
    g_lost = false;
    g_scene = nullptr;
    g_depth = nullptr;
    g_has_camera = false;
    set_tracks({});
    g_melted = true;
    g_installed = false;
    return true;
}

void set_camera(const Camera& camera) noexcept {
    const Exclusive guard(g_lock);
    g_camera = camera;
    g_has_camera = true;
}

void set_tracks(std::span<const snow_tracks::Mark> marks) noexcept {
    const Exclusive guard(g_marks_lock);
    try {
        g_marks.assign(marks.begin(), marks.begin() + std::min(marks.size(), kMaxMarks));
    } catch (...) {
        g_marks.clear();
    }
}

void set_amounts(float falling, float ground) noexcept {
    if (falling > 0.0f || ground > 0.0f) g_melted.store(false, std::memory_order_release);
    g_falling.store(std::clamp(falling, 0.0f, 1.0f), std::memory_order_release);
    g_ground.store(std::clamp(ground, 0.0f, 1.0f), std::memory_order_release);
}

bool melted() noexcept {
    if (g_worker.joinable()) return false;  // remove() would wait for it
    // A paused or minimised game may not draw at all.
    return g_melted.load(std::memory_order_acquire) || !g_renderer ||
        GetTickCount64() - g_last_frame.load(std::memory_order_acquire) > 1000;
}

} // namespace snow_render
