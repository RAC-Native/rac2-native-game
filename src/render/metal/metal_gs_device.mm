// The GS core's device on Metal (gs/gs_device.h), its shaders shaders/gs.metal and shaders/tie.metal (the target's pixel
// read by framebuffer fetch). One command buffer per slot (and one committed before it, for the
// textures' uploads), on the renderer's queue: the pictures it publishes are drawn by the renderer's later frames. The
// encoders are opened as the core's calls need them: the target's render pass from begin_rendering (reopened after a
// transfer), a blit encoder for the transfers, a short render pass for the clears and the scaled copies. Objective-C++
// with ARC; the resources tracked by Metal (no barriers here).
#include "render/gs/gs_core.h"
#include "render/gs_renderer.h"
#include "render/metal/metal_renderer.h"

#include "rac_game/prof.h"

#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

namespace rac2::render {
namespace {

// (embedded by cmake/metal_shaders.cmake)
const char kGsMsl[] =
#include "gs.metal.inc"
    ;
const char kTieMsl[] =
#include "tie.metal.inc"
    ;

// A frame's rectangle copied to another scale, as vkCmdBlitImage with VK_FILTER_NEAREST does it: the destination pixel's
// centre mapped onto the source, rounded down. (One triangle over the target, the scissor the destination's rectangle.)
const char kScaleMsl[] = R"(
#include <metal_stdlib>
using namespace metal;
struct ScalePush { float2 dst0; float2 ratio; int2 src0; int2 pad; };
vertex float4 scale_vert(uint vid [[vertex_id]]) {
    float2 p = float2(float((vid << 1) & 2u), float(vid & 2u));
    return float4(p * 2.0 - 1.0, 0.0, 1.0);
}
fragment float4 scale_frag(float4 pos [[position]], constant ScalePush& pc [[buffer(0)]], texture2d<float, access::read> src [[texture(0)]]) {
    int2 at = pc.src0 + int2(floor((pos.xy - pc.dst0) * pc.ratio));
    return src.read(uint2(at));
}
)";
struct ScalePush {
    float dst0[2];
    float ratio[2];
    std::int32_t src0[2];
    std::int32_t pad[2];
};

constexpr NSUInteger kVertexIndex = 30;  // (the vertices' buffer: after the push constants' 0 and the ties' 1-3)

struct FragPush {  // (gs_main.glsl's Push: GsPush, then the CLUT)
    GsPush push;
    std::uint32_t pal[256];
};
static_assert(sizeof(FragPush) == kGsPalOffset + kGsPalBytes);

double steady_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct MtlImg final : GsImage {
    id<MTLTexture> tex = nil;
    MtlPicture pic;
};

struct MtlBuf final : GsBuffer {
    id<MTLBuffer> buf = nil;
};

MtlImg* img(GsImage* im) { return static_cast<MtlImg*>(im); }
id<MTLBuffer> mbuf(const GsBuffer* b) { return static_cast<const MtlBuf*>(b)->buf; }

MTLBlendOperation blend_op(std::uint32_t v) {
    switch (v) {
    case kGsSubtract: return MTLBlendOperationSubtract;
    case kGsReverseSubtract: return MTLBlendOperationReverseSubtract;
    default: return MTLBlendOperationAdd;
    }
}

MTLBlendFactor blend_factor(std::uint32_t v) {
    switch (v) {
    case kGsZero: return MTLBlendFactorZero;
    case kGsDstAlpha: return MTLBlendFactorDestinationAlpha;
    case kGsOneMinusDstAlpha: return MTLBlendFactorOneMinusDestinationAlpha;
    case kGsConstantAlpha: return MTLBlendFactorBlendAlpha;
    case kGsOneMinusConstantAlpha: return MTLBlendFactorOneMinusBlendAlpha;
    case kGsSrc1Alpha: return MTLBlendFactorSource1Alpha;
    case kGsOneMinusSrc1Alpha: return MTLBlendFactorOneMinusSource1Alpha;
    default: return MTLBlendFactorOne;
    }
}

MTLCompareFunction compare(std::uint32_t v) {
    switch (v) {
    case kGsNever: return MTLCompareFunctionNever;
    case kGsGreater: return MTLCompareFunctionGreater;
    case kGsGreaterOrEqual: return MTLCompareFunctionGreaterEqual;
    default: return MTLCompareFunctionAlways;
    }
}

class MetalGsDevice final : public GsDevice {
public:
    MetalGsDevice(id<MTLDevice> device, id<MTLCommandQueue> queue) : dev_(device), queue_(queue) {}
    ~MetalGsDevice() override {
        // (a slot begun and never submitted: its encoders closed, its commands dropped)
        end_encoders();
        if (up_blit_ != nil) [up_blit_ endEncoding];
        wait_idle();
    }

    bool init(bool tie, bool tie_verify, std::string& error) override;
    const GsCaps& caps() const override { return caps_; }
    const char* tag() const override { return "gs-mtl"; }

    GsBuffer* make_buffer(GsBufferKind kind, std::uint64_t size) override;
    void destroy(GsBuffer* b) override { delete static_cast<MtlBuf*>(b); }
    GsImage* make_image(GsImageKind kind, std::uint32_t w, std::uint32_t h) override;
    void destroy(GsImage* im) override { delete img(im); }
    const void* picture(GsImage* present) override { return &img(present)->pic; }
    bool set_tie_buffers(int slot, GsBuffer* templates, GsBuffer* instances, GsBuffer* check) override;
    void use_tie(bool on) override { tie_on_ = on; }

    void wait_slot(int slot) override;
    void begin_slot(int slot) override;
    std::uint64_t submit_slot(int slot) override;
    void wait_idle() override;

    void clear_texture(GsImage* tex) override;
    void clear_depth(GsImage* depth) override;
    void upload_rows(GsImage* target, GsImage* copy, const GsBuffer* src, std::uint64_t off, std::uint32_t w, std::uint32_t y0, std::uint32_t y1,
                     float sx, float sy) override;
    void copy_regions(GsImage* target, GsImage* copy, const std::vector<GsRect>& regions) override;
    // The scaled replica restores the same rows it copied at store().
    void copy_image(GsImage* src, GsRect r, GsImage* dst, std::int32_t dx, std::int32_t dy) override {
        if (dx == r.x && dy == r.y) copy_regions(src, dst, {r});
    }
    void read_rows(GsImage* target, GsImage* copy, std::uint32_t w, std::uint32_t y0, std::uint32_t y1, float sx, float sy, GsBuffer* dst) override;
    void read_image(GsImage* i, GsBuffer* dst) override;
    void upload_texture(GsImage* tex, const GsBuffer* src, std::uint64_t off) override;
    void begin_rendering(GsImage* target, GsImage* depth) override;
    void end_rendering() override;
    bool draw(const GsDrawKey& k, const GsBuffer* vb, std::uint32_t first, std::uint32_t count, const std::uint32_t* pal) override;
    void present_copy(GsImage* target, GsImage* shown, std::int32_t sx, std::int32_t sy, std::int32_t w, std::int32_t h) override;
    void present_upload(GsImage* shown, const GsBuffer* src, std::uint64_t off) override;

private:
    struct Slot {
        id<MTLCommandBuffer> last = nil;  // (its last commit)
        id<MTLBuffer> tie[3] = {nil, nil, nil};
    };

    // `name` from `src` compiled with the macro `define` (null: none); precise: without fast math (the ties' arithmetic and
    // the scaled copies are exact), else with it (gs.metal: so it drew byte for byte the
    // pixels of the Vulkan device on MoltenVK, which compiled gs_main.glsl so)
    id<MTLFunction> function(const char* src, const char* name, bool precise, std::string& error, const char* define = nullptr);
    id<MTLRenderPipelineState> pipeline(std::uint32_t key);
    // the encoders: none open, a blit encoder, the GS's render pass
    void end_encoders();
    id<MTLBlitCommandEncoder> blit();
    bool open_render();
    // a render pass over `tex` alone, cleared (colour: black; depth: 0), then closed
    void clear_pass(id<MTLTexture> tex, bool depth);
    // `src`'s rectangle (sx, sy, sw, sh) into `dst`'s (dx, dy, dw, dh), nearest
    void scale_copy(id<MTLTexture> src, std::int32_t sx, std::int32_t sy, std::int32_t sw, std::int32_t sh, id<MTLTexture> dst, std::int32_t dx,
                    std::int32_t dy, std::int32_t dw, std::int32_t dh);

    id<MTLDevice> dev_;
    id<MTLCommandQueue> queue_;
    GsCaps caps_;
    bool tie_verify_ = false, tie_on_ = false;
    id<MTLFunction> vert_ = nil, frag_ = nil, fetch_frag_ = nil, dst_frag_ = nil, tie_vert_ = nil;
    id<MTLRenderPipelineState> scale_pipe_ = nil;
    id<MTLSamplerState> sampler_ = nil;
    id<MTLDepthStencilState> depth_states_[8][2] = {};
    std::unordered_map<std::uint32_t, id<MTLRenderPipelineState>> pipes_;
    std::uint32_t pipe_key_[2] = {~0u, ~0u};
    id<MTLRenderPipelineState> pipe_val_[2] = {nil, nil};
    unsigned pipe_next_ = 0;
    bool warned_pipe_ = false;

    std::array<Slot, kGsSlots> slots_{};
    int slot_i_ = 0;
    id<MTLCommandBuffer> cmd_ = nil, up_ = nil;
    id<MTLBlitCommandEncoder> blit_ = nil, up_blit_ = nil;
    id<MTLRenderCommandEncoder> render_ = nil;
    bool rendering_ = false;  // (between begin_rendering and end_rendering: render_ reopened by the next draw if a transfer closed it)
    MtlImg* target_ = nullptr;
    MtlImg* depth_ = nullptr;
    std::uint32_t rt_w_ = 0, rt_h_ = 0;  // (the render pass's size)

    // what the render encoder has bound
    id<MTLRenderPipelineState> bound_pipe_ = nil;
    id<MTLTexture> bound_tex_ = nil;
    id<MTLBuffer> bound_vbuf_ = nil;
    FragPush bound_{};
    bool push_valid_ = false;
    std::uint32_t bound_pal_ = 0;
    MTLScissorRect bound_sc_{};
    int bound_cmp_ = -1, bound_dwrite_ = -1;
    float bound_bconst_ = -1.0f;
};

id<MTLFunction> MetalGsDevice::function(const char* src, const char* name, bool precise, std::string& error, const char* define) {
    NSError* err = nil;
    MTLCompileOptions* o = [MTLCompileOptions new];
    o.mathMode = precise ? MTLMathModeSafe : MTLMathModeFast;
    o.mathFloatingPointFunctions = precise ? MTLMathFloatingPointFunctionsPrecise : MTLMathFloatingPointFunctionsFast;
    if (define != nullptr) o.preprocessorMacros = @{@(define) : @"1"};
    id<MTLLibrary> lib = [dev_ newLibraryWithSource:@(src) options:o error:&err];
    if (lib == nil) {
        error = std::string("a GS shader did not compile: ") + (err != nil ? err.localizedDescription.UTF8String : "?");
        return nil;
    }
    return [lib newFunctionWithName:@(name)];
}

bool MetalGsDevice::init(bool tie, bool tie_verify, std::string& error) {
    @autoreleasepool {
        tie_verify_ = tie_verify;
        vert_ = function(kGsMsl, "gs_vert", false, error);
        frag_ = vert_ != nil ? function(kGsMsl, "gs_frag", false, error) : nil;
        id<MTLFunction> sv = frag_ != nil ? function(kScaleMsl, "scale_vert", true, error) : nil;
        id<MTLFunction> sf = sv != nil ? function(kScaleMsl, "scale_frag", true, error) : nil;
        if (sf == nil) return false;
        MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
        pd.vertexFunction = sv;
        pd.fragmentFunction = sf;
        pd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
        NSError* err = nil;
        scale_pipe_ = [dev_ newRenderPipelineStateWithDescriptor:pd error:&err];
        if (scale_pipe_ == nil) {
            error = std::string("GS: the scaling pipeline: ") + (err != nil ? err.localizedDescription.UTF8String : "?");
            return false;
        }
        MTLSamplerDescriptor* sd = [MTLSamplerDescriptor new];
        sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterNearest;
        sd.sAddressMode = sd.tAddressMode = sd.rAddressMode = MTLSamplerAddressModeClampToEdge;
        sampler_ = [dev_ newSamplerStateWithDescriptor:sd];
        for (int c = 0; c < 8; ++c)
            for (int w = 0; w < 2; ++w) {
                MTLDepthStencilDescriptor* dd = [MTLDepthStencilDescriptor new];
                dd.depthCompareFunction = compare(static_cast<std::uint32_t>(c));
                dd.depthWriteEnabled = w != 0;
                depth_states_[c][w] = [dev_ newDepthStencilStateWithDescriptor:dd];
            }
        // the target's pixel read (framebuffer fetch): Apple's GPUs
        if ([dev_ supportsFamily:MTLGPUFamilyApple1] && std::getenv("RAC2_NO_LOCAL_READ") == nullptr) {
            std::string ignored;
            fetch_frag_ = function(kGsMsl, "gs_frag", false, ignored, "FETCH");
            dst_frag_ = fetch_frag_ != nil ? function(kGsMsl, "gs_frag", false, ignored, "DSTREAD") : nil;
        }
        caps_.fetch = fetch_frag_ != nil;
        caps_.dst_read = dst_frag_ != nil;
        caps_.palette = true;
        if (tie) {
            std::string ignored;
            tie_vert_ = function(kTieMsl, "tie_vert", true, ignored, tie_verify_ ? "CHECK" : nullptr);
        }
        caps_.tie = tie_vert_ != nil;
        caps_.moby_light = caps_.tie && std::getenv("RAC2_MOBY_LIGHT_CPU") == nullptr;  // (testing: the colours worked out on the CPU)
        return true;
    }
}

GsBuffer* MetalGsDevice::make_buffer(GsBufferKind, std::uint64_t size) {
    auto b = std::make_unique<MtlBuf>();
    b->buf = [dev_ newBufferWithLength:size options:MTLResourceStorageModeShared];
    if (b->buf == nil) return nullptr;
    b->ptr = static_cast<std::uint8_t*>(b->buf.contents);
    b->size = size;
    return b.release();
}

GsImage* MetalGsDevice::make_image(GsImageKind kind, std::uint32_t w, std::uint32_t h) {
    @autoreleasepool {
        MTLTextureDescriptor* td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
        td.storageMode = MTLStorageModePrivate;
        // (every colour image is drawn into by a clear or a scaled copy, and read by the shaders or a scaled copy)
        td.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        if (kind == GsImageKind::Depth) {
            td.pixelFormat = MTLPixelFormatDepth32Float;
            td.usage = MTLTextureUsageRenderTarget;
        }
        auto im = std::make_unique<MtlImg>();
        im->kind = kind;
        im->w = w;
        im->h = h;
        im->tex = [dev_ newTextureWithDescriptor:td];
        if (im->tex == nil) return nullptr;
        im->pic.texture = (__bridge void*)im->tex;
        return im.release();
    }
}

bool MetalGsDevice::set_tie_buffers(int slot, GsBuffer* templates, GsBuffer* instances, GsBuffer* check) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    s.tie[0] = mbuf(templates);
    s.tie[1] = mbuf(instances);
    s.tie[2] = mbuf(check);
    return true;
}

// ---- the slots ----

void MetalGsDevice::wait_slot(int slot) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    if (s.last == nil) return;
    [s.last waitUntilCompleted];
    if (s.last.status == MTLCommandBufferStatusError)
        std::fprintf(stderr, "[gs-mtl] a command buffer failed: %s\n", s.last.error.localizedDescription.UTF8String);
    s.last = nil;
}

void MetalGsDevice::begin_slot(int slot) {
    @autoreleasepool {
        wait_slot(slot);
        slot_i_ = slot;
        cmd_ = [queue_ commandBuffer];
        up_ = nil;
        rendering_ = false;
    }
}

std::uint64_t MetalGsDevice::submit_slot(int slot) {
    @autoreleasepool {
        end_encoders();
        rendering_ = false;
        if (up_ != nil) {
            [up_blit_ endEncoding];
            up_blit_ = nil;
            [up_ commit];  // (before the slot's commands: the queue runs them in this order)
            up_ = nil;
        }
        if (prof::on()) {
            const double submit = steady_ms(), offset = submit - CACurrentMediaTime() * 1000.0;
            [cmd_ addCompletedHandler:^(id<MTLCommandBuffer> cb) {
                if (cb.GPUEndTime > cb.GPUStartTime && cb.GPUStartTime > 0)
                    prof::gpu_time(prof::kGpuGs, cb.GPUStartTime * 1000.0 + offset, cb.GPUEndTime * 1000.0 + offset, submit);
            }];
        }
        [cmd_ commit];
        slots_[static_cast<std::size_t>(slot)].last = cmd_;
        cmd_ = nil;
        return 0;
    }
}

void MetalGsDevice::wait_idle() {
    for (int i = 0; i < kGsSlots; ++i) wait_slot(i);
}

// ---- the encoders ----

void MetalGsDevice::end_encoders() {
    if (render_ != nil) {
        [render_ endEncoding];
        render_ = nil;
    }
    if (blit_ != nil) {
        [blit_ endEncoding];
        blit_ = nil;
    }
}

id<MTLBlitCommandEncoder> MetalGsDevice::blit() {
    if (render_ != nil) {
        [render_ endEncoding];
        render_ = nil;
    }
    if (blit_ == nil) blit_ = [cmd_ blitCommandEncoder];
    return blit_;
}

bool MetalGsDevice::open_render() {
    if (render_ != nil) return true;
    if (!rendering_ || target_ == nullptr || depth_ == nullptr) return false;
    end_encoders();
    @autoreleasepool {
        MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture = target_->tex;
        rp.colorAttachments[0].loadAction = MTLLoadActionLoad;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.depthAttachment.texture = depth_->tex;
        rp.depthAttachment.loadAction = MTLLoadActionLoad;
        rp.depthAttachment.storeAction = MTLStoreActionStore;
        rt_w_ = std::min(target_->w, depth_->w);
        rt_h_ = std::min(target_->h, depth_->h);
        rp.renderTargetWidth = rt_w_;
        rp.renderTargetHeight = rt_h_;
        render_ = [cmd_ renderCommandEncoderWithDescriptor:rp];
    }
    [render_ setViewport:MTLViewport{0, 0, static_cast<double>(target_->w), static_cast<double>(target_->h), 0, 1}];
    [render_ setFragmentSamplerState:sampler_ atIndex:0];
    if (tie_on_) {
        const Slot& s = slots_[static_cast<std::size_t>(slot_i_)];
        for (NSUInteger i = 0; i < 3; ++i) [render_ setVertexBuffer:s.tie[i] offset:0 atIndex:1 + i];
    }
    bound_pipe_ = nil;
    bound_tex_ = nil;
    bound_vbuf_ = nil;
    push_valid_ = false;
    bound_pal_ = 0;
    bound_sc_ = MTLScissorRect{0, 0, rt_w_, rt_h_};
    bound_cmp_ = bound_dwrite_ = -1;
    bound_bconst_ = -1.0f;
    return true;
}

void MetalGsDevice::clear_pass(id<MTLTexture> tex, bool depth) {
    end_encoders();
    @autoreleasepool {
        MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
        if (depth) {
            rp.depthAttachment.texture = tex;
            rp.depthAttachment.loadAction = MTLLoadActionClear;
            rp.depthAttachment.storeAction = MTLStoreActionStore;
            rp.depthAttachment.clearDepth = 0.0;
        } else {
            rp.colorAttachments[0].texture = tex;
            rp.colorAttachments[0].loadAction = MTLLoadActionClear;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
        }
        [[cmd_ renderCommandEncoderWithDescriptor:rp] endEncoding];
    }
}

void MetalGsDevice::scale_copy(id<MTLTexture> src, std::int32_t sx, std::int32_t sy, std::int32_t sw, std::int32_t sh, id<MTLTexture> dst,
                               std::int32_t dx, std::int32_t dy, std::int32_t dw, std::int32_t dh) {
    end_encoders();
    @autoreleasepool {
        MTLRenderPassDescriptor* rp = [MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture = dst;
        rp.colorAttachments[0].loadAction = MTLLoadActionLoad;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> e = [cmd_ renderCommandEncoderWithDescriptor:rp];
        [e setRenderPipelineState:scale_pipe_];
        [e setViewport:MTLViewport{0, 0, static_cast<double>(dst.width), static_cast<double>(dst.height), 0, 1}];
        [e setScissorRect:MTLScissorRect{static_cast<NSUInteger>(dx), static_cast<NSUInteger>(dy), static_cast<NSUInteger>(dw), static_cast<NSUInteger>(dh)}];
        const ScalePush p{{static_cast<float>(dx), static_cast<float>(dy)},
                          {static_cast<float>(sw) / static_cast<float>(dw), static_cast<float>(sh) / static_cast<float>(dh)},
                          {sx, sy},
                          {0, 0}};
        [e setFragmentBytes:&p length:sizeof p atIndex:0];
        [e setFragmentTexture:src atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [e endEncoding];
    }
}

// ---- transfers ----

void MetalGsDevice::clear_texture(GsImage* tex) { clear_pass(img(tex)->tex, false); }

void MetalGsDevice::clear_depth(GsImage* depth) { clear_pass(img(depth)->tex, true); }

void MetalGsDevice::upload_rows(GsImage* target, GsImage* copy, const GsBuffer* src, std::uint64_t off, std::uint32_t w, std::uint32_t y0,
                                std::uint32_t y1, float sx, float) {
    const int scale = static_cast<int>(sx + 0.5f);  // (the replica's whole scale: no MRP frame here)
    const std::uint32_t h = y1 - y0;
    @autoreleasepool {
        // (scale 1: into the target; else through the copy, unscaled at its top, then scaled up)
        id<MTLTexture> to = scale == 1 ? img(target)->tex : img(copy)->tex;
        [blit() copyFromBuffer:mbuf(src)
                   sourceOffset:off
              sourceBytesPerRow:w * 4
            sourceBytesPerImage:static_cast<NSUInteger>(w) * h * 4
                     sourceSize:MTLSizeMake(w, h, 1)
                      toTexture:to
               destinationSlice:0
               destinationLevel:0
              destinationOrigin:MTLOriginMake(0, scale == 1 ? y0 : 0, 0)];
    }
    if (scale != 1)
        scale_copy(img(copy)->tex, 0, 0, static_cast<std::int32_t>(w), static_cast<std::int32_t>(h), img(target)->tex, 0, static_cast<std::int32_t>(y0) * scale,
                   static_cast<std::int32_t>(w) * scale, static_cast<std::int32_t>(h) * scale);
}

void MetalGsDevice::copy_regions(GsImage* target, GsImage* copy, const std::vector<GsRect>& regions) {
    if (regions.empty()) return;
    @autoreleasepool {
        id<MTLBlitCommandEncoder> b = blit();
        for (const GsRect& r : regions)
            [b copyFromTexture:img(target)->tex
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake(static_cast<NSUInteger>(r.x), static_cast<NSUInteger>(r.y), 0)
                      sourceSize:MTLSizeMake(r.w, r.h, 1)
                       toTexture:img(copy)->tex
                destinationSlice:0
                destinationLevel:0
               destinationOrigin:MTLOriginMake(static_cast<NSUInteger>(r.x), static_cast<NSUInteger>(r.y), 0)];
    }
}

// orig: (host) an image's pixels, all of it, into `dst` (testing: RAC2_DUMP_PICTURE)
void MetalGsDevice::read_image(GsImage* i, GsBuffer* dst) {
    [blit() copyFromTexture:img(i)->tex
                sourceSlice:0
                sourceLevel:0
               sourceOrigin:MTLOriginMake(0, 0, 0)
                 sourceSize:MTLSizeMake(i->w, i->h, 1)
                   toBuffer:mbuf(dst)
          destinationOffset:0
     destinationBytesPerRow:static_cast<NSUInteger>(i->w) * 4
   destinationBytesPerImage:static_cast<NSUInteger>(i->w) * i->h * 4];
}

void MetalGsDevice::read_rows(GsImage* target, GsImage* copy, std::uint32_t w, std::uint32_t y0, std::uint32_t y1, float sx, float, GsBuffer* dst) {
    const int scale = static_cast<int>(sx + 0.5f);  // (the replica's whole scale: no MRP frame here)
    const std::uint32_t h = y1 - y0;
    id<MTLTexture> from = img(target)->tex;
    if (scale != 1) {  // down to 1x through the copy (its rows y0..y1)
        scale_copy(from, 0, static_cast<std::int32_t>(y0) * scale, static_cast<std::int32_t>(w) * scale, static_cast<std::int32_t>(h) * scale, img(copy)->tex, 0,
                   static_cast<std::int32_t>(y0), static_cast<std::int32_t>(w), static_cast<std::int32_t>(h));
        from = img(copy)->tex;
    }
    @autoreleasepool {
        [blit() copyFromTexture:from
                         sourceSlice:0
                         sourceLevel:0
                        sourceOrigin:MTLOriginMake(0, y0, 0)
                          sourceSize:MTLSizeMake(w, h, 1)
                            toBuffer:mbuf(dst)
                   destinationOffset:0
              destinationBytesPerRow:w * 4
            destinationBytesPerImage:static_cast<NSUInteger>(w) * h * 4];
    }
}

void MetalGsDevice::upload_texture(GsImage* tex, const GsBuffer* src, std::uint64_t off) {
    @autoreleasepool {
        if (up_ == nil) {
            up_ = [queue_ commandBuffer];
            up_blit_ = [up_ blitCommandEncoder];
        }
        const MtlImg& t = *img(tex);
        [up_blit_ copyFromBuffer:mbuf(src)
                     sourceOffset:off
                sourceBytesPerRow:t.w * 4
              sourceBytesPerImage:static_cast<NSUInteger>(t.w) * t.h * 4
                       sourceSize:MTLSizeMake(t.w, t.h, 1)
                        toTexture:t.tex
                 destinationSlice:0
                 destinationLevel:0
                destinationOrigin:MTLOriginMake(0, 0, 0)];
    }
}

void MetalGsDevice::present_copy(GsImage* target, GsImage* shown, std::int32_t sx, std::int32_t sy, std::int32_t w, std::int32_t h) {
    clear_pass(img(shown)->tex, false);
    if (w <= 0 || h <= 0) return;
    @autoreleasepool {
        [blit() copyFromTexture:img(target)->tex
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake(static_cast<NSUInteger>(sx), static_cast<NSUInteger>(sy), 0)
                      sourceSize:MTLSizeMake(static_cast<NSUInteger>(w), static_cast<NSUInteger>(h), 1)
                       toTexture:img(shown)->tex
                destinationSlice:0
                destinationLevel:0
               destinationOrigin:MTLOriginMake(0, 0, 0)];
    }
}

void MetalGsDevice::present_upload(GsImage* shown, const GsBuffer* src, std::uint64_t off) {
    const MtlImg& s = *img(shown);
    @autoreleasepool {
        [blit() copyFromBuffer:mbuf(src)
                   sourceOffset:off
              sourceBytesPerRow:s.w * 4
            sourceBytesPerImage:static_cast<NSUInteger>(s.w) * s.h * 4
                     sourceSize:MTLSizeMake(s.w, s.h, 1)
                      toTexture:s.tex
               destinationSlice:0
               destinationLevel:0
              destinationOrigin:MTLOriginMake(0, 0, 0)];
    }
}

// ---- drawing ----

id<MTLRenderPipelineState> MetalGsDevice::pipeline(std::uint32_t key) {
    if (key == pipe_key_[0]) return pipe_val_[0];
    if (key == pipe_key_[1]) return pipe_val_[1];
    auto it = pipes_.find(key);
    if (it == pipes_.end()) {
        @autoreleasepool {
            const bool tie = (key & kGsPipeTie) != 0;
            MTLRenderPipelineDescriptor* pd = [MTLRenderPipelineDescriptor new];
            pd.vertexFunction = tie ? tie_vert_ : vert_;
            pd.fragmentFunction = (key & kGsPipeFetch) != 0 ? fetch_frag_ : (key & kGsPipeDst) != 0 ? dst_frag_ : frag_;
            MTLVertexDescriptor* vd = [MTLVertexDescriptor vertexDescriptor];
            if (tie) {
                vd.attributes[0].format = tie_verify_ ? MTLVertexFormatUInt3 : MTLVertexFormatUInt2;
                vd.attributes[0].bufferIndex = kVertexIndex;
                vd.layouts[kVertexIndex].stride = tie_verify_ ? 12 : 8;
            } else {
                const MTLVertexFormat fmt[5] = {MTLVertexFormatFloat2, MTLVertexFormatUInt, MTLVertexFormatUChar4Normalized, MTLVertexFormatFloat3,
                                                MTLVertexFormatFloat};
                const NSUInteger offs[5] = {0, 8, 12, 16, 28};
                for (NSUInteger i = 0; i < 5; ++i) {
                    vd.attributes[i].format = fmt[i];
                    vd.attributes[i].offset = offs[i];
                    vd.attributes[i].bufferIndex = kVertexIndex;
                }
                vd.layouts[kVertexIndex].stride = sizeof(GsVertex);
            }
            pd.vertexDescriptor = vd;
            MTLRenderPipelineColorAttachmentDescriptor* ca = pd.colorAttachments[0];
            ca.pixelFormat = MTLPixelFormatRGBA8Unorm;
            ca.blendingEnabled = (key & 1u) != 0;
            ca.rgbBlendOperation = blend_op((key >> 1) & 3u);
            ca.sourceRGBBlendFactor = blend_factor((key >> 3) & 31u);
            ca.destinationRGBBlendFactor = blend_factor((key >> 8) & 31u);
            ca.alphaBlendOperation = MTLBlendOperationAdd;
            ca.sourceAlphaBlendFactor = MTLBlendFactorOne;
            ca.destinationAlphaBlendFactor = MTLBlendFactorZero;
            const std::uint32_t m = (key >> 13) & 15u;  // (Vulkan's R G B A bits; Metal's the other way round)
            ca.writeMask = ((m & 1u) ? MTLColorWriteMaskRed : 0) | ((m & 2u) ? MTLColorWriteMaskGreen : 0) | ((m & 4u) ? MTLColorWriteMaskBlue : 0) |
                           ((m & 8u) ? MTLColorWriteMaskAlpha : 0);
            pd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
            NSError* err = nil;
            id<MTLRenderPipelineState> p = pd.vertexFunction != nil && pd.fragmentFunction != nil
                                               ? [dev_ newRenderPipelineStateWithDescriptor:pd error:&err]
                                               : nil;
            if (p == nil && !warned_pipe_) {
                warned_pipe_ = true;
                std::fprintf(stderr, "[gs-mtl] a pipeline failed (key %x): %s\n", key, err != nil ? err.localizedDescription.UTF8String : "no shader");
            }
            it = pipes_.emplace(key, p).first;
        }
    }
    const unsigned i = pipe_next_++ & 1;
    pipe_key_[i] = key;
    pipe_val_[i] = it->second;
    return it->second;
}

void MetalGsDevice::begin_rendering(GsImage* target, GsImage* depth) {
    target_ = img(target);
    depth_ = img(depth);
    rendering_ = true;
    open_render();
}

void MetalGsDevice::end_rendering() {
    rendering_ = false;
    if (render_ != nil) {
        [render_ endEncoding];
        render_ = nil;
    }
}

bool MetalGsDevice::draw(const GsDrawKey& k, const GsBuffer* vb, std::uint32_t first, std::uint32_t count, const std::uint32_t* pal) {
    id<MTLRenderPipelineState> pipe = pipeline(k.pipe);
    if (pipe == nil || !open_render()) return false;
    // (Metal's scissor inside the render pass: a rectangle outside it draws nothing)
    const std::uint32_t sx0 = std::min(static_cast<std::uint32_t>(std::max(k.sc.x, 0)), rt_w_), sy0 = std::min(static_cast<std::uint32_t>(std::max(k.sc.y, 0)), rt_h_);
    const std::uint32_t sx1 = std::min(static_cast<std::uint32_t>(std::max(k.sc.x, 0)) + k.sc.w, rt_w_);
    const std::uint32_t sy1 = std::min(static_cast<std::uint32_t>(std::max(k.sc.y, 0)) + k.sc.h, rt_h_);
    if (sx1 <= sx0 || sy1 <= sy0) return true;
    if (pipe != bound_pipe_) {
        [render_ setRenderPipelineState:pipe];
        bound_pipe_ = pipe;
    }
    // (FETCH samples nothing: the target is its pixel)
    if ((k.pipe & kGsPipeFetch) == 0 && img(k.tex)->tex != bound_tex_) {
        bound_tex_ = img(k.tex)->tex;
        [render_ setFragmentTexture:bound_tex_ atIndex:0];
    }
    const std::uint32_t pal_n = k.pad >> 2;
    const bool push_new = !push_valid_ || std::memcmp(&bound_.push, &k.push, sizeof(GsPush)) != 0;
    const bool pal_new = pal_n != 0 && pal_n != bound_pal_ && pal != nullptr;
    if (push_new || pal_new) {
        if (push_new) {
            bound_.push = k.push;
            [render_ setVertexBytes:&bound_.push length:sizeof(GsPush) atIndex:0];
        }
        if (pal_new) {
            std::memcpy(bound_.pal, pal, kGsPalBytes);
            bound_pal_ = pal_n;
        }
        [render_ setFragmentBytes:&bound_ length:sizeof bound_ atIndex:0];
        push_valid_ = true;
    }
    const MTLScissorRect sc{sx0, sy0, sx1 - sx0, sy1 - sy0};
    if (sc.x != bound_sc_.x || sc.y != bound_sc_.y || sc.width != bound_sc_.width || sc.height != bound_sc_.height) {
        [render_ setScissorRect:sc];
        bound_sc_ = sc;
    }
    if (bound_cmp_ != static_cast<int>(k.cmp) || bound_dwrite_ != static_cast<int>(k.dwrite != 0)) {
        [render_ setDepthStencilState:depth_states_[k.cmp & 7u][k.dwrite != 0 ? 1 : 0]];
        bound_cmp_ = static_cast<int>(k.cmp);
        bound_dwrite_ = static_cast<int>(k.dwrite != 0);
    }
    if (bound_bconst_ != k.bconst) {
        [render_ setBlendColorRed:k.bconst green:k.bconst blue:k.bconst alpha:k.bconst];
        bound_bconst_ = k.bconst;
    }
    id<MTLBuffer> buf = mbuf(vb);
    if (buf != bound_vbuf_) {
        [render_ setVertexBuffer:buf offset:0 atIndex:kVertexIndex];
        bound_vbuf_ = buf;
    }
    [render_ drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:first vertexCount:count];
    return true;
}

}  // namespace

std::unique_ptr<GsRenderer> create_metal_gs(Renderer& renderer, std::string& error) {
    MtlContext c;
    if (!metal_context(renderer, c)) {
        error = "not a Metal renderer";
        return nullptr;
    }
    return make_gs_core(std::make_unique<MetalGsDevice>((__bridge id<MTLDevice>)c.device, (__bridge id<MTLCommandQueue>)c.queue), error);
}

std::unique_ptr<GsRenderer> create_headless_metal_gs(std::string& error) {
    id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
    if (dev == nil) {
        error = "no Metal GPU";
        return nullptr;
    }
    id<MTLCommandQueue> q = [dev newCommandQueue];
    if (q == nil) {
        error = "newCommandQueue failed";
        return nullptr;
    }
    return make_gs_core(std::make_unique<MetalGsDevice>(dev, q), error);
}

}  // namespace rac2::render
