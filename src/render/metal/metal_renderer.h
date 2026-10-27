// The native Metal backend of the renderer (macOS): only its factory and its picture handle are public.
#pragma once

#include "render/renderer.h"

#include <memory>
#include <string>

struct SDL_Window;

namespace rac2::render {

// Creates a Metal renderer drawing into `window` (made with SDL_WINDOW_METAL). Null on failure, with the reason in
// `error`.
std::unique_ptr<Renderer> create_metal_renderer(SDL_Window* window, std::string& error);

// What GpuPicture::handle points at for the Metal renderer: an id<MTLTexture> (bridged, not retained), whose writes
// were committed on the renderer's device before the frame that draws it.
struct MtlPicture {
    void* texture = nullptr;
};

// The device and the queue of a renderer made by create_metal_renderer (bridged, not retained); false for another renderer.
// The GS on the GPU (metal_gs_device.mm) records on the same queue, so its pictures are drawn after it.
struct MtlContext {
    void* device = nullptr;
    void* queue = nullptr;
};
bool metal_context(Renderer& renderer, MtlContext& out);

}  // namespace rac2::render
