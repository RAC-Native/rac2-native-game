// The renderer's interface: what the host and, later, the game's draw lists ask of the GPU.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rac::gs_gpu {
struct GpuPicture;
}  // namespace rac::gs_gpu

namespace rac2::render {

// The graphics API behind a renderer (src/render/backend.h chooses it).
enum class Api { Vulkan, Metal, D3D12 };
// The API a run draws with by default: Metal on macOS, Vulkan elsewhere (src/render/backend.cpp).
Api default_api();

// A colour with linear components in [0, 1] (written to the swapchain as they are, no sRGB curve: the
// PS2's output is already gamma-encoded).
struct Color {
    float r = 0, g = 0, b = 0, a = 1;
};

// A picture the GPU already holds (the GS renderer's, src/render/gs_renderer.h): `handle` is the backend's own, `w` x `h`
// its pixels.
using GpuPicture = rac::gs_gpu::GpuPicture;  // (the engine's GS core's: rac-engine src/rac/gs_gpu/gs_renderer.h defines it)

// One frame is begin_frame(), then any number of clear() / draw calls, then end_frame(), which submits and
// presents. A backend (Vulkan; Metal on macOS) hides every API type behind this interface, so nothing above
// src/render/ includes a graphics API header.
class Renderer {
public:
    virtual ~Renderer() = default;

    // With V-Sync on, before the host reads the input and takes the picture to show (docs/pacing.md, "From the pad to the
    // screen"): waits until fewer than `max_queued` presented frames are still to be shown (where the driver can tell) and
    // the next frame has its image, so that begin_frame() then waits for nothing. Optional: without it begin_frame() waits.
    virtual void wait_frame(int max_queued) { (void)max_queued; }
    // Waits for a free frame slot and acquires the next swapchain image. False when there is nothing to draw
    // into this time (window minimised, or the swapchain was just rebuilt): skip the frame, end_frame() included.
    virtual bool begin_frame() = 0;
    // Fills the whole frame with one colour (before any draw it costs nothing: it becomes the load clear).
    virtual void clear(Color c) = 0;
    // The game's picture: `w` x `h` pixels (0xAABBGGRR), shown as large as the window allows at `aspect`
    // (width / height of the shown picture, 4:3 for the PS2's TV frame), centred, the rest of the frame left
    // as cleared. Call it first in a frame (its upload goes before the frame's rendering).
    virtual void draw_picture(const std::uint32_t* rgba, int w, int h, float aspect) = 0;
    // The same for a picture the GPU holds (draw_picture's rules).
    virtual void draw_gpu_picture(const GpuPicture& pic, float aspect) = 0;
    // The host shell's test draw: one flat-coloured triangle through the test pipeline.
    virtual void draw_test_triangle(Color c) = 0;
    // Draws the debug UI recorded this frame (if any), submits the frame and presents it.
    virtual void end_frame() = 0;

    // (testing, RAC2_LATENCY=1) The next end_frame's picture has the input read at `input_ms` (steady_clock, ms): timed until it is
    // shown. False: the driver cannot tell. shown_times: those shown since the last call.
    struct ShownTime {
        double input = 0.0;    // from the input read to its picture shown, ms
        double present = 0.0;  // from the present to its picture shown, ms
    };
    virtual bool time_shown(double input_ms) { return (void)input_ms, false; }
    virtual std::vector<ShownTime> shown_times() { return {}; }
    // Why shown_times() has none, for the log; empty: no picture was shown.
    virtual std::string untimed() const { return {}; }

    // Why nothing can be drawn any more (the driver stopped the GPU, the window's surface is gone), for the log and the
    // player; empty while all is well. begin_frame() is false from then on: the host closes the game.
    virtual std::string failure() const { return {}; }

    // The picture's anti-aliasing: 0 none, 1 FXAA. (A picture larger than its place on screen is always averaged
    // over each screen pixel: a resolution above the window's supersamples.)
    virtual void set_antialias(int mode) { (void)mode; }
    // The present waits for the display's refresh (on) or not (off: the fastest mode the display has, mailbox or
    // immediate). Applied at the next frame (the swapchain made again).
    virtual void set_vsync(bool on) { (void)on; }

    // The window's drawable size changed (pixels); the swapchain is rebuilt at the next begin_frame().
    virtual void resize(int width_px, int height_px) = 0;

    // Dear ImGui's render backend, for the debug overlay. The host owns the ImGui context and the platform
    // backend; the renderer owns the GPU side. init after ImGui::CreateContext(), shutdown before
    // ImGui::DestroyContext(); new_frame before ImGui::NewFrame(). end_frame() draws ImGui::GetDrawData().
    virtual bool imgui_init() = 0;
    virtual void imgui_shutdown() = 0;
    virtual void imgui_new_frame() = 0;

    // The GPU's name, for the debug overlay and logs.
    virtual std::string_view device_name() const = 0;
    // wait_frame() can limit the frames that wait to be shown (else it only waits for the next frame's image).
    virtual bool limits_queue() const { return false; }
    // Its driver's name and version, and the API's: for the logs.
    virtual std::string driver_text() const { return {}; }
    // The graphics API it draws with.
    virtual Api api() const = 0;
};

}  // namespace rac2::render
