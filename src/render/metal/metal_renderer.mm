// The native Metal backend of the renderer (macOS): the device, the window's layer, frames in flight, the picture and
// test pipelines, ImGui. The same behaviour as the Vulkan backend (src/render/vk/vk_renderer.cpp), from the same shaders
// (cmake/msl.cmake). Objective-C++ with ARC.
#include "render/metal/metal_renderer.h"

#include "profiler/host_profiler.h"

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_metal.h>

#include <imgui.h>
#include <imgui_impl_metal.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>

// (the frame's autorelease pool: begin_frame and end_frame are separate calls, so no @autoreleasepool block spans them)
extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void* pool);

namespace rac2::render {
namespace {

// The shaders in Metal's language, translated from the Vulkan backend's GLSL at build time (cmake/msl.cmake).
const char kTriangleVert[] =
#include "triangle.vert.msl.inc"
    ;
const char kTriangleFrag[] =
#include "triangle.frag.msl.inc"
    ;
const char kPictureVert[] =
#include "picture.vert.msl.inc"
    ;
const char kPictureFrag[] =
#include "picture.frag.msl.inc"
    ;

// Two frames in flight: the CPU records frame N+1 while the GPU draws frame N.
constexpr int kFramesInFlight = 2;

// The test pipeline's push constants (both shaders read the same block, [[buffer(0)]]).
struct TrianglePush {
    float color[4];
    float xform[4];
};

double steady_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

class MetalRenderer final : public Renderer {
public:
    explicit MetalRenderer(SDL_Window* window) : window_(window) {}
    ~MetalRenderer() override;

    bool init(std::string& error);

    bool begin_frame() override;
    void clear(Color c) override;
    void draw_picture(const std::uint32_t* rgba, int w, int h, float aspect) override;
    void draw_gpu_picture(const GpuPicture& pic, float aspect) override;
    void draw_test_triangle(Color c) override;
    void end_frame() override;
    void resize(int, int) override { size_dirty_ = true; }
    void set_antialias(int mode) override { aa_mode_ = mode; }
    void set_vsync(bool on) override {
        vsync_ = on;
        if (layer_ != nil) layer_.displaySyncEnabled = on ? YES : NO;
    }

    bool imgui_init() override;
    void imgui_shutdown() override;
    void imgui_new_frame() override;

    std::string_view device_name() const override { return device_name_; }
    Api api() const override { return Api::Metal; }
    id<MTLDevice> device() const { return device_; }
    id<MTLCommandQueue> queue() const { return queue_; }

private:
    // One frame slot: what frame N needs until the GPU has finished with it.
    struct Frame {
        id<MTLTexture> picture = nil;  // draw_picture's image
        id<MTLBuffer> staging = nil;   // its upload (shared memory)
    };

    id<MTLRenderPipelineState> make_pipeline(const char* vert, const char* frag, std::string& error);
    // The drawable's size follows the window's pixels; false when it has none (minimised).
    bool update_size();
    // The frame's render pass, begun at the first draw so that a clear() before it becomes its load clear.
    void begin_rendering();
    // the picture pipeline's quad over `tex` (w x h), `aspect` boxed in the frame
    void draw_picture_quad(id<MTLTexture> tex, float aspect, int w, int h);
    void abandon_frame();
    static void gpu_info(prof::Resources* r, void* self);

    SDL_Window* window_;
    SDL_MetalView view_ = nullptr;
    CAMetalLayer* layer_ = nil;
    id<MTLDevice> device_ = nil;
    id<MTLCommandQueue> queue_ = nil;
    std::string device_name_;
    dispatch_semaphore_t slots_ = nil;  // the frames in flight: waited at begin_frame, signalled when the GPU is done

    id<MTLRenderPipelineState> triangle_pipeline_ = nil;
    id<MTLRenderPipelineState> picture_pipeline_ = nil;
    id<MTLSamplerState> picture_sampler_ = nil;

    Frame frames_[kFramesInFlight];
    int frame_index_ = 0;
    bool in_frame_ = false;
    bool size_dirty_ = true;
    int width_ = 0, height_ = 0;
    int aa_mode_ = 0;
    bool vsync_ = true;
    Color clear_color_{};

    void* pool_ = nullptr;  // the frame's autorelease pool
    id<MTLCommandBuffer> cmd_ = nil;
    id<CAMetalDrawable> drawable_ = nil;
    id<MTLRenderCommandEncoder> encoder_ = nil;

    bool imgui_ready_ = false;
    MTLRenderPassDescriptor* imgui_pass_ = nil;  // (ImGui's pipeline is made for its formats: the drawable's)
};

MetalRenderer::~MetalRenderer() {
    if (in_frame_) abandon_frame();
    if (slots_ != nil) {
        // the frames in flight finished before anything they use goes
        for (int i = 0; i < kFramesInFlight; ++i) dispatch_semaphore_wait(slots_, DISPATCH_TIME_FOREVER);
        for (int i = 0; i < kFramesInFlight; ++i) dispatch_semaphore_signal(slots_);
    }
    imgui_shutdown();
    prof::set_gpu_info(nullptr, nullptr);
    layer_ = nil;
    if (view_ != nullptr) SDL_Metal_DestroyView(view_);
}

bool MetalRenderer::init(std::string& error) {
    @autoreleasepool {
        device_ = MTLCreateSystemDefaultDevice();
        if (device_ == nil) {
            error = "no Metal GPU";
            return false;
        }
        device_name_ = device_.name.UTF8String;
        queue_ = [device_ newCommandQueue];
        if (queue_ == nil) {
            error = "newCommandQueue failed";
            return false;
        }
        view_ = SDL_Metal_CreateView(window_);
        if (view_ == nullptr) {
            error = std::string("SDL_Metal_CreateView: ") + SDL_GetError();
            return false;
        }
        layer_ = (__bridge CAMetalLayer*)SDL_Metal_GetLayer(view_);
        layer_.device = device_;
        // an 8-bit UNORM format in sRGB's colour space, no curve applied: the colours go out as written (see Color), as
        // the Vulkan backend's B8G8R8A8_UNORM / SRGB_NONLINEAR (which MoltenVK makes this same layer)
        layer_.pixelFormat = MTLPixelFormatBGRA8Unorm;
        CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        layer_.colorspace = srgb;
        CGColorSpaceRelease(srgb);
        layer_.framebufferOnly = YES;
        layer_.maximumDrawableCount = 3;
        layer_.displaySyncEnabled = vsync_ ? YES : NO;
        slots_ = dispatch_semaphore_create(kFramesInFlight);

        triangle_pipeline_ = make_pipeline(kTriangleVert, kTriangleFrag, error);
        if (triangle_pipeline_ == nil) return false;
        picture_pipeline_ = make_pipeline(kPictureVert, kPictureFrag, error);
        if (picture_pipeline_ == nil) return false;
        // Linear filtering: the picture scaled to the window.
        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.minFilter = MTLSamplerMinMagFilterLinear;
        sd.magFilter = MTLSamplerMinMagFilterLinear;
        sd.sAddressMode = sd.tAddressMode = sd.rAddressMode = MTLSamplerAddressModeClampToEdge;
        picture_sampler_ = [device_ newSamplerStateWithDescriptor:sd];
        prof::set_gpu_info(&MetalRenderer::gpu_info, this);
        return picture_sampler_ != nil;
    }
}

id<MTLRenderPipelineState> MetalRenderer::make_pipeline(const char* vert, const char* frag, std::string& error) {
    auto function = [&](const char* src) -> id<MTLFunction> {
        NSError* err = nil;
        id<MTLLibrary> lib = [device_ newLibraryWithSource:@(src) options:[MTLCompileOptions new] error:&err];
        if (lib == nil) {
            error = std::string("a shader did not compile: ") + (err != nil ? err.localizedDescription.UTF8String : "?");
            return nil;
        }
        return [lib newFunctionWithName:@"main0"];
    };
    id<MTLFunction> v = function(vert);
    id<MTLFunction> f = v != nil ? function(frag) : nil;
    if (v == nil || f == nil) return nil;
    MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = v;
    pd.fragmentFunction = f;
    pd.colorAttachments[0].pixelFormat = layer_.pixelFormat;
    NSError* err = nil;
    id<MTLRenderPipelineState> p = [device_ newRenderPipelineStateWithDescriptor:pd error:&err];
    if (p == nil) error = std::string("a pipeline failed: ") + (err != nil ? err.localizedDescription.UTF8String : "?");
    return p;
}

// (the window's thread, when the profiler samples its resources)
void MetalRenderer::gpu_info(prof::Resources* r, void* self) {
    auto* m = static_cast<MetalRenderer*>(self);
    if (r->gpu_name.empty()) {
        r->gpu_name = m->device_name_;
        NSOperatingSystemVersion os = [NSProcessInfo processInfo].operatingSystemVersion;
        r->gpu_driver = "Metal (macOS " + std::to_string(os.majorVersion) + "." + std::to_string(os.minorVersion) +
                        (m->device_.hasUnifiedMemory ? ", unified memory)" : ")");
    }
    r->mtl_mem = true;
    r->mtl_allocated = m->device_.currentAllocatedSize;
    r->mtl_working_set = m->device_.recommendedMaxWorkingSetSize;
}

bool MetalRenderer::update_size() {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    if (w <= 0 || h <= 0) return false;
    if (size_dirty_ || w != width_ || h != height_) {
        layer_.drawableSize = CGSizeMake(w, h);
        width_ = w;
        height_ = h;
        size_dirty_ = false;
    }
    return true;
}

bool MetalRenderer::begin_frame() {
    if (in_frame_) return true;
    if (!update_size()) return false;
    pool_ = objc_autoreleasePoolPush();
    dispatch_semaphore_wait(slots_, DISPATCH_TIME_FOREVER);
    drawable_ = [layer_ nextDrawable];
    if (drawable_ == nil) {  // (none came within its timeout: skip the frame)
        dispatch_semaphore_signal(slots_);
        objc_autoreleasePoolPop(pool_);
        pool_ = nullptr;
        return false;
    }
    cmd_ = [queue_ commandBuffer];
    clear_color_ = Color{};
    encoder_ = nil;
    in_frame_ = true;
    return true;
}

void MetalRenderer::abandon_frame() {
    if (encoder_ != nil) [encoder_ endEncoding];
    if (cmd_ != nil) {
        dispatch_semaphore_t slots = slots_;
        [cmd_ addCompletedHandler:^(id<MTLCommandBuffer>) { dispatch_semaphore_signal(slots); }];
        [cmd_ commit];
    } else {
        dispatch_semaphore_signal(slots_);
    }
    encoder_ = nil;
    cmd_ = nil;
    drawable_ = nil;
    in_frame_ = false;
    if (pool_ != nullptr) objc_autoreleasePoolPop(pool_);
    pool_ = nullptr;
}

void MetalRenderer::begin_rendering() {
    if (encoder_ != nil) return;
    MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = drawable_.texture;
    rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(clear_color_.r, clear_color_.g, clear_color_.b, clear_color_.a);
    encoder_ = [cmd_ renderCommandEncoderWithDescriptor:rp];
    [encoder_ setViewport:MTLViewport{0, 0, static_cast<double>(width_), static_cast<double>(height_), 0, 1}];
}

void MetalRenderer::clear(Color c) {
    if (!in_frame_) return;
    if (encoder_ == nil) {
        clear_color_ = c;
        return;
    }
    // (inside the pass Metal has no clear: the test pipeline's triangle over the whole frame)
    TrianglePush push{{c.r, c.g, c.b, c.a}, {1.0f, 1.0f, 0.0f, 0.0f}};
    [encoder_ setRenderPipelineState:triangle_pipeline_];
    [encoder_ setVertexBytes:&push length:sizeof push atIndex:0];
    [encoder_ setFragmentBytes:&push length:sizeof push atIndex:0];
    [encoder_ drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
}

void MetalRenderer::draw_picture(const std::uint32_t* rgba, int w, int h, float aspect) {
    if (!in_frame_ || rgba == nullptr || w <= 0 || h <= 0) return;
    if (encoder_ != nil) {  // (the upload must go before the rendering: called late, it is dropped)
        std::fprintf(stderr, "[metal] draw_picture after other draws: skipped\n");
        return;
    }
    // this slot's image and staging buffer (the GPU finished with them: begin_frame waited for the slot)
    Frame& f = frames_[frame_index_];
    const NSUInteger bytes = static_cast<NSUInteger>(w) * static_cast<NSUInteger>(h) * 4;
    if (f.picture == nil || static_cast<int>(f.picture.width) != w || static_cast<int>(f.picture.height) != h) {
        MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm  // (0xAABBGGRR: R, G, B, A bytes)
                                                                                      width:static_cast<NSUInteger>(w)
                                                                                     height:static_cast<NSUInteger>(h)
                                                                                  mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;
        f.picture = [device_ newTextureWithDescriptor:td];
    }
    if (f.staging == nil || f.staging.length < bytes) f.staging = [device_ newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    if (f.picture == nil || f.staging == nil) {
        std::fprintf(stderr, "[metal] the picture's image could not be made\n");
        return;
    }
    std::memcpy(f.staging.contents, rgba, bytes);
    id<MTLBlitCommandEncoder> blit = [cmd_ blitCommandEncoder];
    [blit copyFromBuffer:f.staging
               sourceOffset:0
          sourceBytesPerRow:static_cast<NSUInteger>(w) * 4
        sourceBytesPerImage:bytes
                 sourceSize:MTLSizeMake(static_cast<NSUInteger>(w), static_cast<NSUInteger>(h), 1)
                  toTexture:f.picture
           destinationSlice:0
           destinationLevel:0
          destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit endEncoding];
    draw_picture_quad(f.picture, aspect, w, h);
}

void MetalRenderer::draw_gpu_picture(const GpuPicture& pic, float aspect) {
    if (!in_frame_ || pic.handle == nullptr || pic.w <= 0 || pic.h <= 0) return;
    const MtlPicture& mp = *static_cast<const MtlPicture*>(pic.handle);
    if (mp.texture == nullptr) return;
    draw_picture_quad((__bridge id<MTLTexture>)mp.texture, aspect, pic.w, pic.h);
}

void MetalRenderer::draw_picture_quad(id<MTLTexture> tex, float aspect, int w, int h) {
    begin_rendering();
    // the largest `aspect` box in the frame, centred
    const float fw = static_cast<float>(width_), fh = static_cast<float>(height_);
    float sx = 1.0f, sy = 1.0f;
    if (fw / fh > aspect) sx = (fh * aspect) / fw;
    else sy = (fw / aspect) / fh;
    // the vertex shader's placement, then the fragment shader's anti-aliasing: FXAA on, the picture's pixels a screen
    // pixel spans (the larger axis), 1 / the picture's size
    const float span = std::max(static_cast<float>(w) / (sx * fw), static_cast<float>(h) / (sy * fh));
    const float push[8] = {sx, sy, 0.0f, 0.0f, aa_mode_ != 0 ? 1.0f : 0.0f, span, 1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h)};
    [encoder_ setRenderPipelineState:picture_pipeline_];
    [encoder_ setVertexBytes:push length:sizeof push atIndex:0];
    [encoder_ setFragmentBytes:push length:sizeof push atIndex:0];
    [encoder_ setFragmentTexture:tex atIndex:0];
    [encoder_ setFragmentSamplerState:picture_sampler_ atIndex:0];
    [encoder_ drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}

void MetalRenderer::draw_test_triangle(Color c) {
    if (!in_frame_) return;
    begin_rendering();
    // The full-screen triangle scaled down to a right triangle in the middle of the screen.
    TrianglePush push{{c.r, c.g, c.b, c.a}, {0.4f, 0.4f, -0.2f, -0.2f}};
    [encoder_ setRenderPipelineState:triangle_pipeline_];
    [encoder_ setVertexBytes:&push length:sizeof push atIndex:0];
    [encoder_ setFragmentBytes:&push length:sizeof push atIndex:0];
    [encoder_ drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
}

void MetalRenderer::end_frame() {
    if (!in_frame_) return;
    begin_rendering();
    if (imgui_ready_) {
        if (ImDrawData* dd = ImGui::GetDrawData(); dd != nullptr && dd->Valid) ImGui_ImplMetal_RenderDrawData(dd, cmd_, encoder_);
    }
    [encoder_ endEncoding];
    encoder_ = nil;
    [cmd_ presentDrawable:drawable_];
    // the slot free again once the GPU is done; the profiler's GPU time (Metal's clock is CACurrentMediaTime's: moved
    // onto the steady clock the profiler's other times use)
    dispatch_semaphore_t slots = slots_;
    const bool timed = prof::on();
    const double submit = steady_ms(), offset = submit - CACurrentMediaTime() * 1000.0;
    [cmd_ addCompletedHandler:^(id<MTLCommandBuffer> cb) {
        if (timed && cb.GPUEndTime > cb.GPUStartTime && cb.GPUStartTime > 0)
            prof::gpu_time(prof::kGpuWindow, cb.GPUStartTime * 1000.0 + offset, cb.GPUEndTime * 1000.0 + offset, submit);
        dispatch_semaphore_signal(slots);
    }];
    [cmd_ commit];
    cmd_ = nil;
    drawable_ = nil;
    in_frame_ = false;
    objc_autoreleasePoolPop(pool_);
    pool_ = nullptr;
    frame_index_ = (frame_index_ + 1) % kFramesInFlight;
}

bool MetalRenderer::imgui_init() {
    if (imgui_ready_) return true;
    @autoreleasepool {
        // a 1 x 1 image of the drawable's format: what ImGui's NewFrame reads its pipeline's formats from, before a
        // frame has a drawable
        MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:layer_.pixelFormat width:1 height:1 mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget;
        td.storageMode = MTLStorageModePrivate;
        imgui_pass_ = [MTLRenderPassDescriptor renderPassDescriptor];
        imgui_pass_.colorAttachments[0].texture = [device_ newTextureWithDescriptor:td];
        imgui_ready_ = ImGui_ImplMetal_Init(device_);
    }
    return imgui_ready_;
}

void MetalRenderer::imgui_shutdown() {
    if (!imgui_ready_) return;
    @autoreleasepool {
        ImGui_ImplMetal_Shutdown();
    }
    imgui_ready_ = false;
}

void MetalRenderer::imgui_new_frame() {
    if (!imgui_ready_) return;
    @autoreleasepool {
        ImGui_ImplMetal_NewFrame(imgui_pass_);
    }
}

}  // namespace

bool metal_context(Renderer& renderer, MtlContext& out) {
    auto* m = dynamic_cast<MetalRenderer*>(&renderer);
    if (m == nullptr) return false;
    out.device = (__bridge void*)m->device();
    out.queue = (__bridge void*)m->queue();
    return true;
}

std::unique_ptr<Renderer> create_metal_renderer(SDL_Window* window, std::string& error) {
    auto r = std::make_unique<MetalRenderer>(window);
    if (!r->init(error)) return nullptr;
    return r;
}

}  // namespace rac2::render
