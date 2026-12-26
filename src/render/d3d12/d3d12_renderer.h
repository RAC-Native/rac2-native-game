// The Direct3D 12 backend of the renderer (Windows, RAC2_HAVE_D3D12): the window's frames here, the GS on the engine's
// rac::gpu::Device (src/render/d3d12/d3d12_gs.cpp) on the same device and queue. docs/d3d12.md.
#pragma once

#include "render/renderer.h"

#include <memory>
#include <mutex>
#include <string>

struct SDL_Window;
struct ID3D12Device;
struct ID3D12CommandQueue;
namespace rac::gs_gpu {
class GsDevice;
}

namespace rac2::render {

// Creates a Direct3D 12 renderer drawing into `window` (made without SDL_WINDOW_VULKAN). Null on failure, with the reason in
// `error`.
std::unique_ptr<Renderer> create_d3d12_renderer(SDL_Window* window, std::string& error);

// The device and the queue of a renderer made by create_d3d12_renderer; false for another renderer. The queue is used with
// `queue_mutex` held: the GS submits on the game's thread, the window's frames on the main one.
struct D3d12Context {
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    std::mutex* queue_mutex = nullptr;
};
bool d3d12_context(Renderer& renderer, D3d12Context& out);

// The device the window and the headless GS run on: the player's (RAC2_GPU, else Options > Display > GPU), else Windows' own
// high-performance choice; `out` holds one reference to each. False, with the reason, when none can run the game.
bool create_d3d12_device(D3d12Context& out, std::string& name, std::string& error);

// The GS core's device on `c` (d3d12_gs.cpp): the caller keeps the device, the queue and the mutex as long as it lives.
std::unique_ptr<rac::gs_gpu::GsDevice> create_d3d12_gs_device(const D3d12Context& c, std::string& error);

}  // namespace rac2::render

// The DXIL of the window's shaders (made when the game is built: rac_d3d12_gpu_shaders, CMakeLists.txt; the GS's: d3d12_gs.cpp)
namespace rac2_d3d12 {
void register_d3d12_gpu_shaders();
}
