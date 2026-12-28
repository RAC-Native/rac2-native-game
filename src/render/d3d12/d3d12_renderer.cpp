// The Direct3D 12 backend of the renderer: see d3d12_renderer.h. The passes are the Vulkan backend's (vk_renderer.cpp), with its
// shaders: their SPIR-V names the DXIL the engine made of it (rac-engine docs/d3d12.md, section 6).
#include "render/d3d12/d3d12_renderer.h"
#include "render/gpu_select.h"
#include "rac_game/prof.h"
#include "render/gs_renderer.h"
#include "render/present_statistics.h"
#include "render/queue_places.h"

#include <rac/d3d12/gpu_d3d12_device.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include <SDL3/SDL.h>

#include <imgui.h>
#include <imgui_impl_dx12.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace rac2::render {

namespace {

const std::uint32_t kTriangleVert[] = {
#include "triangle.vert.spv.inc"
};
const std::uint32_t kTriangleFrag[] = {
#include "triangle.frag.spv.inc"
};
const std::uint32_t kPictureVert[] = {
#include "picture.vert.spv.inc"
};
const std::uint32_t kPictureFrag[] = {
#include "picture.frag.spv.inc"
};

constexpr int kFramesInFlight = 2;
constexpr UINT kBuffers = 3;          // the swapchain's images
constexpr UINT kMaxQueued = 3;        // the presents that may wait to be shown when nothing asks for fewer (DXGI's own default)
constexpr UINT kPicturesPerFrame = 32;  // (vk_renderer.cpp's kGpuSetsPerFrame)
constexpr UINT kImguiView = kFramesInFlight * kPicturesPerFrame;  // (the font's; the pictures' views before it)
constexpr DXGI_FORMAT kFormat = DXGI_FORMAT_R8G8B8A8_UNORM;  // the colours go out as written (see Color)
constexpr UINT kPushWords = 12;

template <typename T>
void drop(T*& p) {
    if (p != nullptr) p->Release();
    p = nullptr;
}

double steady_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string hex(HRESULT hr) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08lx", static_cast<unsigned long>(hr));
    return b;
}

std::string narrow(const wchar_t* w) {
    std::string s;
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n > 1) {
        s.resize(static_cast<std::size_t>(n));
        WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
        s.pop_back();  // (the 0)
    }
    return s;
}

class D3d12Renderer final : public Renderer {
public:
    explicit D3d12Renderer(SDL_Window* window) : window_(window) {}
    ~D3d12Renderer() override;

    bool init(std::string& error);

    void wait_frame(int max_queued) override;
    bool limits_queue() const override { return queue_wait_ != nullptr; }
    bool time_shown(double input_ms) override { return timed_input_ = input_ms, true; }
    std::vector<ShownTime> shown_times() override;
    std::string untimed() const override { return untimed_; }
    bool begin_frame() override;
    void clear(Color c) override;
    void draw_picture(const std::uint32_t* rgba, int w, int h, float aspect) override;
    void draw_gpu_picture(const GpuPicture& pic, float aspect) override;
    void draw_test_triangle(Color c) override;
    void end_frame() override;
    std::string failure() const override { return failure_; }
    void resize(int, int) override { swapchain_dirty_ = true; }
    void set_antialias(int mode) override { aa_mode_ = mode; }
    void set_vsync(bool on) override { vsync_ = on; }  // (each present's own: the swapchain stays)

    bool imgui_init() override;
    void imgui_shutdown() override;
    void imgui_new_frame() override;

    std::string_view device_name() const override { return device_name_; }
    Api api() const override { return Api::D3D12; }
    D3d12Context context() { return {c_.device, c_.queue, &queue_mutex_}; }

private:
    // One frame slot: what frame N needs until the GPU has finished with it.
    struct Frame {
        ID3D12CommandAllocator* alloc = nullptr;
        std::uint64_t done = 0;  // the fence's value when the GPU has finished it
        UINT views = 0;
        std::vector<std::shared_ptr<const void>> pictures;  // the GS's, held until then
        ID3D12Resource* staging = nullptr;                  // draw_picture's upload
        std::uint64_t staging_size = 0;
        ID3D12Resource* picture = nullptr;  // and its image
    };

    bool create_pipelines(std::string& error);
    ID3D12PipelineState* pipeline(const std::uint32_t* vert, std::size_t vert_bytes, const std::uint32_t* frag, std::size_t frag_bytes, std::string& error);
    bool create_swapchain(std::string& error);
    // The swapchain's size the window's again, the images' views made; false when the window has no pixels (minimised).
    bool size_swapchain();
    // (the waitable object: the wait for the queue is ours, before the input is read, and never Present's under the queue's lock)
    UINT swapchain_flags() const { return DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (tearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0); }
    // Fewer than `max_queued` presents left to show; once for each present.
    void wait_queue(UINT max_queued);
    void begin_rendering();
    void wait_for(std::uint64_t value);
    void wait_idle();
    bool failed(HRESULT hr, const char* what);  // notes the first failure (failure()); true when `hr` is one
    ID3D12Resource* buffer(std::uint64_t bytes);
    void draw_picture_quad(ID3D12Resource* image, float aspect, int w, int h, float v1);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(UINT i) const { return {rtvs_->GetCPUDescriptorHandleForHeapStart().ptr + std::size_t{i} * rtv_step_}; }
    static void gpu_info(prof::Resources* r, void* self);

    SDL_Window* window_;
    D3d12Context c_;  // (its mutex: queue_mutex_)
    std::mutex queue_mutex_;
    std::string device_name_, failure_;

    IDXGISwapChain3* swapchain_ = nullptr;
    HANDLE queue_wait_ = nullptr;  // the swapchain's waitable object
    QueuePlaces places_;           // (its count)
    bool waited_ = false;          // (wait_queue: this frame's wait done)
    PresentStatistics statistics_;
    double timed_input_ = 0.0;     // (time_shown, for the next present; 0: not timed)
    UINT timed_count_ = 0;         // (the last present timed: its number)
    std::string untimed_;
    ID3D12Resource* images_[kBuffers] = {};
    ID3D12DescriptorHeap *rtvs_ = nullptr, *views_ = nullptr;
    UINT rtv_step_ = 0, view_step_ = 0;
    bool tearing_ = false, swapchain_dirty_ = true, vsync_ = true;
    UINT width_ = 0, height_ = 0;

    ID3D12Fence* fence_ = nullptr;
    HANDLE event_ = nullptr;
    std::uint64_t fence_value_ = 0;
    ID3D12GraphicsCommandList* list_ = nullptr;

    ID3D12RootSignature* root_ = nullptr;
    ID3D12PipelineState *triangle_ = nullptr, *picture_ = nullptr;

    Frame frames_[kFramesInFlight];
    int frame_index_ = 0;
    UINT image_ = 0;
    bool in_frame_ = false, rendering_ = false, imgui_ready_ = false;
    Color clear_color_{};
    int aa_mode_ = 0;
};

D3d12Renderer::~D3d12Renderer() {
    if (fence_ != nullptr) wait_idle();
    imgui_shutdown();
    prof::set_gpu_info(nullptr, nullptr);
    for (Frame& f : frames_) {
        f.pictures.clear();
        drop(f.alloc), drop(f.staging), drop(f.picture);
    }
    drop(list_), drop(triangle_), drop(picture_), drop(root_), drop(fence_), drop(views_), drop(rtvs_);
    for (ID3D12Resource*& i : images_) drop(i);
    if (queue_wait_ != nullptr) CloseHandle(queue_wait_);
    drop(swapchain_), drop(c_.queue), drop(c_.device);
    if (event_ != nullptr) CloseHandle(event_);
}

bool D3d12Renderer::failed(HRESULT hr, const char* what) {
    if (SUCCEEDED(hr)) return false;
    if (failure_.empty()) {
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) hr = c_.device->GetDeviceRemovedReason();
        failure_ = std::string(what) + ": " + hex(hr);
        std::fprintf(stderr, "[d3d12] %s\n", failure_.c_str());
    }
    return true;
}

bool D3d12Renderer::init(std::string& error) {
    if (!create_d3d12_device(c_, device_name_, error)) return false;
    rac2_d3d12::register_d3d12_gpu_shaders();
    ID3D12Device* d = c_.device;
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kBuffers, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    HRESULT hr = d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvs_));
    hd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kImguiView + 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (SUCCEEDED(hr)) hr = d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&views_));
    if (SUCCEEDED(hr)) hr = d->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_));
    for (Frame& f : frames_)
        if (SUCCEEDED(hr)) hr = d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.alloc));
    if (SUCCEEDED(hr)) hr = d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, frames_[0].alloc, nullptr, IID_PPV_ARGS(&list_));
    if (SUCCEEDED(hr)) hr = list_->Close();
    event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (FAILED(hr) || event_ == nullptr) {
        error = "the frame slots could not be made (" + hex(hr) + ")";
        return false;
    }
    rtv_step_ = d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    view_step_ = d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    if (!create_pipelines(error) || !create_swapchain(error)) return false;
    prof::set_gpu_info(&D3d12Renderer::gpu_info, this);
    return true;
}

// (the window's thread, when the profiler samples its resources)
void D3d12Renderer::gpu_info(prof::Resources* r, void* self) {
    auto* m = static_cast<D3d12Renderer*>(self);
    if (r->gpu_name.empty()) r->gpu_name = m->device_name_, r->gpu_driver = "Direct3D 12";
}

// The registers are the engine's (spirv_table.py): the push constants b0 and the base vertex and instance b1 in space 30, the
// picture (set 0, binding 0) t0 with its sampler s0
bool D3d12Renderer::create_pipelines(std::string& error) {
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER p[3]{};
    p[0].ParameterType = p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    p[0].Constants = {0, 30, kPushWords};
    p[1].Constants = {1, 30, 2};
    p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    p[2].DescriptorTable = {1, &range};
    p[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    // Linear filtering: the picture scaled to the window.
    D3D12_STATIC_SAMPLER_DESC s{};
    s.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    s.MaxLOD = D3D12_FLOAT32_MAX;
    s.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    const D3D12_ROOT_SIGNATURE_DESC rd{3, p, 1, &s, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob *sig = nullptr, *why = nullptr;
    const bool ok = SUCCEEDED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &why)) &&
                    SUCCEEDED(c_.device->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&root_)));
    drop(sig), drop(why);
    if (!ok) {
        error = "the window's root signature could not be made";
        return false;
    }
    triangle_ = pipeline(kTriangleVert, sizeof kTriangleVert, kTriangleFrag, sizeof kTriangleFrag, error);
    if (triangle_ != nullptr) picture_ = pipeline(kPictureVert, sizeof kPictureVert, kPictureFrag, sizeof kPictureFrag, error);
    return picture_ != nullptr;
}

ID3D12PipelineState* D3d12Renderer::pipeline(const std::uint32_t* vert, std::size_t vert_bytes, const std::uint32_t* frag, std::size_t frag_bytes,
                                            std::string& error) {
    const rac::d3d12::GpuShader *v = rac::d3d12::find_gpu_shader(vert, vert_bytes), *f = rac::d3d12::find_gpu_shader(frag, frag_bytes);
    if (v == nullptr || f == nullptr) {
        error = "this build has no Direct3D 12 shaders (no dxc when it was built: tools/windows/toolchain.ps1)";
        return nullptr;
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = root_;
    d.VS = {v->dxil, v->size};
    d.PS = {f->dxil, f->size};
    d.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = kFormat;
    d.SampleDesc.Count = 1;
    ID3D12PipelineState* pso = nullptr;
    if (const HRESULT hr = c_.device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pso)); FAILED(hr)) {
        error = "a window pipeline failed (" + hex(hr) + ")";
        return nullptr;
    }
    return pso;
}

bool D3d12Renderer::create_swapchain(std::string& error) {
    auto* hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    IDXGIFactory5* factory = nullptr;
    HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
    if (FAILED(hr) || hwnd == nullptr) {
        error = hwnd == nullptr ? "the window has no HWND" : "CreateDXGIFactory2 failed (" + hex(hr) + ")";
        drop(factory);
        return false;
    }
    BOOL tearing = FALSE;  // (V-Sync off: presents that wait for nothing, a variable refresh display's too)
    tearing_ = SUCCEEDED(factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof tearing)) && tearing != FALSE;
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Format = kFormat;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = kBuffers;
    d.Scaling = DXGI_SCALING_STRETCH;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    d.Flags = swapchain_flags();
    IDXGISwapChain1* sc = nullptr;
    hr = factory->CreateSwapChainForHwnd(c_.queue, hwnd, &d, nullptr, nullptr, &sc);
    if (SUCCEEDED(hr)) hr = sc->QueryInterface(IID_PPV_ARGS(&swapchain_));
    if (SUCCEEDED(hr)) {
        UINT most = 1;  // (a waitable swapchain's own)
        swapchain_->SetMaximumFrameLatency(kMaxQueued);
        swapchain_->GetMaximumFrameLatency(&most);
        places_.start(static_cast<int>(most));
        queue_wait_ = swapchain_->GetFrameLatencyWaitableObject();
    }
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);  // (the host's full screen is the window's)
    drop(sc), drop(factory);
    if (FAILED(hr)) error = "the swapchain could not be made (" + hex(hr) + ")";
    return SUCCEEDED(hr);
}

bool D3d12Renderer::size_swapchain() {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    if (w <= 0 || h <= 0 || (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0) return false;
    if (!swapchain_dirty_ && static_cast<UINT>(w) == width_ && static_cast<UINT>(h) == height_) return true;
    if (static_cast<UINT>(w) != width_ || static_cast<UINT>(h) != height_) {
        wait_idle();
        for (ID3D12Resource*& i : images_) drop(i);
        width_ = height_ = 0;
        statistics_.reset();
        if (failed(swapchain_->ResizeBuffers(kBuffers, static_cast<UINT>(w), static_cast<UINT>(h), kFormat, swapchain_flags()), "the swapchain's ResizeBuffers")) return false;
        for (UINT i = 0; i < kBuffers; ++i) {
            if (failed(swapchain_->GetBuffer(i, IID_PPV_ARGS(&images_[i])), "the swapchain's images")) return false;
            c_.device->CreateRenderTargetView(images_[i], nullptr, rtv(i));
        }
        width_ = static_cast<UINT>(w), height_ = static_cast<UINT>(h);
    }
    swapchain_dirty_ = false;
    return true;
}

void D3d12Renderer::wait_for(std::uint64_t value) {
    if (fence_->GetCompletedValue() >= value) return;  // (a lost device's: UINT64_MAX)
    if (SUCCEEDED(fence_->SetEventOnCompletion(value, event_))) WaitForSingleObject(event_, INFINITE);
}

void D3d12Renderer::wait_idle() {
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        if (FAILED(c_.queue->Signal(fence_, ++fence_value_))) return;
    }
    wait_for(fence_value_);
}

ID3D12Resource* D3d12Renderer::buffer(std::uint64_t bytes) {
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = bytes;
    d.Height = d.DepthOrArraySize = d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* r = nullptr;
    if (FAILED(c_.device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&r)))) return nullptr;
    return r;
}

void barrier(ID3D12GraphicsCommandList* l, ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
    l->ResourceBarrier(1, &b);
}

void D3d12Renderer::wait_queue(UINT max_queued) {
    if (waited_ || queue_wait_ == nullptr) return;
    // (at most 100 ms: a window nobody sees may show none)
    places_.wait(static_cast<int>(max_queued), [this] { return WaitForSingleObjectEx(queue_wait_, 100, FALSE) == WAIT_OBJECT_0; });
    waited_ = true;
}

void D3d12Renderer::wait_frame(int max_queued) {
    if (in_frame_ || !failure_.empty() || width_ == 0) return;
    wait_queue(static_cast<UINT>(std::max(max_queued, 1)));
    wait_for(frames_[frame_index_].done);
}

std::vector<Renderer::ShownTime> D3d12Renderer::shown_times() {
    std::vector<ShownTime> out;
    DXGI_FRAME_STATISTICS s{};
    const HRESULT hr = swapchain_->GetFrameStatistics(&s);
    if (FAILED(hr)) {  // (disjoint: at the first call, and after a change of the window's mode)
        if (hr == DXGI_ERROR_FRAME_STATISTICS_DISJOINT) statistics_.reset();
        untimed_ = "DXGI gives no frame statistics (" + hex(hr) + ")";
        return out;
    }
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    statistics_.sample({s.PresentCount, s.PresentRefreshCount, s.SyncRefreshCount, static_cast<double>(s.SyncQPCTime.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart)}, out);
    untimed_ = "DXGI's frame statistics have none of the presents (the last shown is " + std::to_string(s.PresentCount) + ", the last presented " + std::to_string(timed_count_) + ")";
    return out;
}

bool D3d12Renderer::begin_frame() {
    if (in_frame_) return true;
    if (!failure_.empty() || !size_swapchain()) return false;
    wait_queue(kMaxQueued);
    Frame& f = frames_[frame_index_];
    wait_for(f.done);
    if (failed(c_.device->GetDeviceRemovedReason(), "the GPU stopped")) return false;
    f.pictures.clear();
    f.views = 0;
    if (failed(f.alloc->Reset(), "the window's command allocator") || failed(list_->Reset(f.alloc, nullptr), "the window's command list")) return false;
    image_ = swapchain_->GetCurrentBackBufferIndex();
    barrier(list_, images_[image_], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    clear_color_ = Color{};
    in_frame_ = true;
    rendering_ = false;
    return true;
}

// Rendering starts at the first draw, so a clear() before it becomes the only one.
void D3d12Renderer::begin_rendering() {
    if (rendering_) return;
    const D3D12_CPU_DESCRIPTOR_HANDLE t = rtv(image_);
    const float c[4] = {clear_color_.r, clear_color_.g, clear_color_.b, clear_color_.a};
    list_->OMSetRenderTargets(1, &t, FALSE, nullptr);
    list_->ClearRenderTargetView(t, c, 0, nullptr);
    const D3D12_VIEWPORT vp{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
    const D3D12_RECT sc{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
    list_->RSSetViewports(1, &vp);
    list_->RSSetScissorRects(1, &sc);
    list_->SetGraphicsRootSignature(root_);
    list_->SetDescriptorHeaps(1, &views_);
    const std::uint32_t base[2] = {0, 0};
    list_->SetGraphicsRoot32BitConstants(1, 2, base, 0);
    rendering_ = true;
}

void D3d12Renderer::clear(Color c) {
    if (!in_frame_) return;
    clear_color_ = c;
    if (!rendering_) return;
    const float v[4] = {c.r, c.g, c.b, c.a};
    list_->ClearRenderTargetView(rtv(image_), v, 0, nullptr);
}

void D3d12Renderer::draw_picture(const std::uint32_t* rgba, int w, int h, float aspect) {
    if (!in_frame_ || rgba == nullptr || w <= 0 || h <= 0) return;
    if (rendering_) {  // (the upload goes before the rendering, as on the other backends: called late, it is dropped)
        std::fprintf(stderr, "[d3d12] draw_picture after other draws: skipped\n");
        return;
    }
    // this slot's image and staging buffer (the GPU finished with them: begin_frame waited for the slot)
    Frame& f = frames_[frame_index_];
    const UINT pitch = (static_cast<UINT>(w) * 4 + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~UINT{D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1};
    const std::uint64_t bytes = std::uint64_t{pitch} * static_cast<std::uint64_t>(h);
    const D3D12_RESOURCE_DESC was = f.picture != nullptr ? f.picture->GetDesc() : D3D12_RESOURCE_DESC{};
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    if (was.Width != static_cast<UINT64>(w) || was.Height != static_cast<UINT>(h)) {
        drop(f.picture);
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = static_cast<UINT64>(w);
        d.Height = static_cast<UINT>(h);
        d.DepthOrArraySize = d.MipLevels = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;  // (0xAABBGGRR little-endian: R, G, B, A bytes)
        d.SampleDesc.Count = 1;
        state = D3D12_RESOURCE_STATE_COPY_DEST;
        if (FAILED(c_.device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&f.picture)))) f.picture = nullptr;
    }
    if (f.staging_size < bytes) {
        drop(f.staging);
        f.staging = buffer(bytes);
        f.staging_size = f.staging != nullptr ? bytes : 0;
    }
    void* at = nullptr;
    const D3D12_RANGE none{0, 0};
    if (f.picture == nullptr || f.staging == nullptr || FAILED(f.staging->Map(0, &none, &at))) {
        std::fprintf(stderr, "[d3d12] the picture's image could not be made\n");
        return;
    }
    for (int y = 0; y < h; ++y)
        std::memcpy(static_cast<std::uint8_t*>(at) + std::size_t{pitch} * static_cast<std::size_t>(y), rgba + static_cast<std::size_t>(y) * static_cast<std::size_t>(w),
                    static_cast<std::size_t>(w) * 4);
    f.staging->Unmap(0, nullptr);
    if (state != D3D12_RESOURCE_STATE_COPY_DEST) barrier(list_, f.picture, state, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_TEXTURE_COPY_LOCATION to{}, from{};
    to.pResource = f.picture;
    to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    from.pResource = f.staging;
    from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    from.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, static_cast<UINT>(w), static_cast<UINT>(h), 1, pitch};
    list_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    barrier(list_, f.picture, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    draw_picture_quad(f.picture, aspect, w, h, 1.0f);
}

void D3d12Renderer::draw_gpu_picture(const GpuPicture& pic, float aspect) {
    if (!in_frame_ || pic.handle == nullptr || pic.w <= 0 || pic.h <= 0) return;
    const auto& p = *static_cast<const rac::d3d12::GpuPicture*>(pic.handle);
    if (p.image == nullptr) return;  // (an image not made yet: nothing to sample)
    frames_[frame_index_].pictures.push_back(pic.hold);
    draw_picture_quad(p.image, aspect, pic.w, pic.h, pic.v1);
}

void D3d12Renderer::draw_picture_quad(ID3D12Resource* image, float aspect, int w, int h, float v1) {
    Frame& f = frames_[frame_index_];
    if (f.views >= kPicturesPerFrame) {
        std::fprintf(stderr, "[d3d12] more than %u pictures in a frame\n", kPicturesPerFrame);
        return;
    }
    const UINT view = static_cast<UINT>(frame_index_) * kPicturesPerFrame + f.views++;
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = 1;
    c_.device->CreateShaderResourceView(image, &sd, {views_->GetCPUDescriptorHandleForHeapStart().ptr + std::size_t{view} * view_step_});
    begin_rendering();
    // the largest `aspect` box in the frame, centred
    const float fw = static_cast<float>(width_), fh = static_cast<float>(height_);
    float sx = 1.0f, sy = 1.0f;
    if (fw / fh > aspect) sx = (fh * aspect) / fw;
    else sy = (fw / aspect) / fh;
    // (the push constants: vk_renderer.cpp's draw_picture_quad)
    const float span = std::max(static_cast<float>(w) / (sx * fw), static_cast<float>(h) / (sy * fh));
    const float th = v1 / static_cast<float>(h);
    const float push[kPushWords] = {sx, sy, 0.0f, 0.0f, aa_mode_ != 0 ? 1.0f : 0.0f, span, 1.0f / static_cast<float>(w), th, v1, v1 - 0.5f * th, 0.0f, 0.0f};
    list_->SetPipelineState(picture_);
    list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    list_->SetGraphicsRoot32BitConstants(0, kPushWords, push, 0);
    list_->SetGraphicsRootDescriptorTable(2, {views_->GetGPUDescriptorHandleForHeapStart().ptr + std::uint64_t{view} * view_step_});
    list_->DrawInstanced(4, 1, 0, 0);
}

void D3d12Renderer::draw_test_triangle(Color c) {
    if (!in_frame_) return;
    begin_rendering();
    // The full-screen triangle scaled down to a right triangle in the middle of the screen.
    const float push[8] = {c.r, c.g, c.b, c.a, 0.4f, 0.4f, -0.2f, -0.2f};
    list_->SetPipelineState(triangle_);
    list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list_->SetGraphicsRoot32BitConstants(0, 8, push, 0);
    list_->DrawInstanced(3, 1, 0, 0);
}

void D3d12Renderer::end_frame() {
    if (!in_frame_) return;
    begin_rendering();
    if (imgui_ready_) {
        if (ImDrawData* dd = ImGui::GetDrawData(); dd != nullptr && dd->Valid) ImGui_ImplDX12_RenderDrawData(dd, list_);
    }
    barrier(list_, images_[image_], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    in_frame_ = false;
    rendering_ = false;
    if (failed(list_->Close(), "the window's command list")) return;
    Frame& f = frames_[frame_index_];
    HRESULT hr;
    double at;
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        ID3D12CommandList* const l[] = {list_};
        c_.queue->ExecuteCommandLists(1, l);
        waited_ = false;
        places_.presented();
        at = steady_ms();
        hr = swapchain_->Present(vsync_ ? 1 : 0, !vsync_ && tearing_ ? DXGI_PRESENT_ALLOW_TEARING : 0);
        if (SUCCEEDED(hr)) hr = c_.queue->Signal(fence_, ++fence_value_);
        f.done = fence_value_;
    }
    frame_index_ = (frame_index_ + 1) % kFramesInFlight;
    if (timed_input_ > 0.0 && SUCCEEDED(hr) && SUCCEEDED(swapchain_->GetLastPresentCount(&timed_count_))) statistics_.presented(timed_count_, timed_input_, at, vsync_);
    timed_input_ = 0.0;
    failed(hr, "the window's present");
}

bool D3d12Renderer::imgui_init() {
    if (imgui_ready_) return true;
    const D3D12_CPU_DESCRIPTOR_HANDLE c{views_->GetCPUDescriptorHandleForHeapStart().ptr + std::size_t{kImguiView} * view_step_};
    const D3D12_GPU_DESCRIPTOR_HANDLE g{views_->GetGPUDescriptorHandleForHeapStart().ptr + std::uint64_t{kImguiView} * view_step_};
    imgui_ready_ = ImGui_ImplDX12_Init(c_.device, kFramesInFlight, kFormat, views_, c, g);
    return imgui_ready_;
}

void D3d12Renderer::imgui_shutdown() {
    if (!imgui_ready_) return;
    wait_idle();
    ImGui_ImplDX12_Shutdown();
    imgui_ready_ = false;
}

void D3d12Renderer::imgui_new_frame() {
    if (imgui_ready_) ImGui_ImplDX12_NewFrame();  // (its first call uploads the font, on a queue of its own)
}

}  // namespace

bool create_d3d12_device(D3d12Context& out, std::string& name, std::string& error) {
    const char* dbg = std::getenv("RAC2_D3D12_DEBUG");  // (=1: the debug layer, Windows' optional feature "Graphics Tools")
    if (dbg != nullptr && std::strcmp(dbg, "1") == 0) {
        ID3D12Debug* d = nullptr;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&d)))) d->EnableDebugLayer(), std::fprintf(stderr, "[d3d12] debug layer on\n");
        else std::fprintf(stderr, "[d3d12] RAC2_D3D12_DEBUG=1 but the debug layer is not installed (Windows' Graphics Tools)\n");
        drop(d);
    }
    // (testing) RAC2_D3D12_FAIL=device: no device passes, the host draws with Vulkan
    if (const char* f = std::getenv("RAC2_D3D12_FAIL"); f != nullptr && std::strcmp(f, "device") == 0) {
        error = "RAC2_D3D12_FAIL=device, a test";
        return false;
    }
    IDXGIFactory6* factory = nullptr;
    if (const HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)); FAILED(hr)) {
        error = "CreateDXGIFactory2 failed (" + hex(hr) + "): Windows 10 1803 or later is needed";
        return false;
    }
    // the adapters, Windows' high-performance order (a discrete GPU first, the software one last)
    std::vector<IDXGIAdapter1*> adapters;
    std::vector<GpuDevice> infos;
    IDXGIAdapter1* a = nullptr;
    for (UINT i = 0; factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        a->GetDesc1(&d);
        GpuDevice g;  // (no UUID: DXGI has none that Vulkan's drivers give too; the saved choice is found by its name)
        g.name = narrow(d.Description);
        g.type = (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 ? "cpu" : d.DedicatedVideoMemory >= (std::uint64_t{1} << 30) ? "discrete" : "integrated";
        g.usable = SUCCEEDED(D3D12CreateDevice(a, D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr));
        adapters.push_back(a);
        infos.push_back(g);
    }
    drop(factory);

    std::string want, want_name, want_uuid;
    const char* env = std::getenv("RAC2_GPU");
    const bool from_env = env != nullptr && *env != '\0';
    gpu_choice(want_name, want_uuid);
    want = from_env ? (std::strcmp(env, "auto") == 0 ? "" : env) : want_name;
    // the one asked for first, then the others in their order
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < infos.size(); ++i)
        if (!want.empty() && (from_env ? gpu_contains(infos[i].name, want) : infos[i].name == want)) order.push_back(i);
    const std::size_t wanted = order.size();
    for (std::size_t i = 0; i < infos.size(); ++i)
        if (std::find(order.begin(), order.end(), i) == order.end()) order.push_back(i);
    int chosen = -1;
    for (std::size_t k = 0; k < order.size() && chosen < 0; ++k) {
        const std::size_t i = order[k];
        if (!infos[i].usable) continue;
        ID3D12Device* d = nullptr;
        const char* miss = nullptr;
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (FAILED(D3D12CreateDevice(adapters[i], D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&d)))) miss = "device";
        else miss = rac::d3d12::gpu_device_missing(d);
        if (miss == nullptr && FAILED(d->CreateCommandQueue(&qd, IID_PPV_ARGS(&out.queue)))) miss = "command queue";
        if (miss != nullptr) {
            std::fprintf(stderr, "[gpu] %s cannot run the renderer: no %s\n", infos[i].name.c_str(), miss);
            infos[i].usable = false;
            drop(d);
            continue;
        }
        out.device = d;
        name = infos[i].name;
        chosen = static_cast<int>(i);
        if (!want.empty())
            std::fprintf(stderr, k < wanted ? "[gpu] '%s': %s\n" : "[gpu] '%s': not found or not usable, Automatic instead: %s\n", want.c_str(), name.c_str());
    }
    std::string line;
    for (std::size_t i = 0; i < infos.size(); ++i)
        line += (i > 0 ? "; " : "") + infos[i].name + " (" + infos[i].type + ")" + (static_cast<int>(i) == chosen ? " [chosen]" : infos[i].usable ? "" : " [cannot run the renderer]");
    std::fprintf(stderr, "[gpu] Direct3D 12 devices: %s\n", infos.empty() ? "none" : line.c_str());
    for (IDXGIAdapter1* p : adapters) p->Release();
    gpu_set_devices(infos, chosen);
    if (chosen < 0) error = "no GPU with Direct3D 12 (feature level 12_0, shader model 6.6)";
    return chosen >= 0;
}

bool d3d12_context(Renderer& renderer, D3d12Context& out) {
    auto* r = dynamic_cast<D3d12Renderer*>(&renderer);
    if (r == nullptr) return false;
    out = r->context();
    return true;
}

std::unique_ptr<Renderer> create_d3d12_renderer(SDL_Window* window, std::string& error) {
    auto r = std::make_unique<D3d12Renderer>(window);
    if (!r->init(error)) return nullptr;
    return r;
}

}  // namespace rac2::render
