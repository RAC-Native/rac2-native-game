# Third-party libraries downloaded at configure time, each pinned to a release and checked against
# its SHA-256 (THIRD_PARTY_NOTICES.md). System libraries: Vulkan (MoltenVK on macOS), FFmpeg.
include(FetchContent)
set(FETCHCONTENT_QUIET ON)

FetchContent_Declare(glm
    URL      https://github.com/g-truc/glm/archive/refs/tags/1.0.1.tar.gz
    URL_HASH SHA256=9f3174561fd26904b23f0db5e560971cbf9b3cbda0b280f04d5c379d03bf234c
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(sse2neon
    URL      https://github.com/DLTcollab/sse2neon/archive/refs/tags/v1.8.0.tar.gz
    URL_HASH SHA256=e251746e3b761f3f0de1ad462b1efe53532341b6b0498d394765fceb85ce8a46
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(imgui
    URL      https://github.com/ocornut/imgui/archive/refs/tags/v1.91.4-docking.tar.gz
    URL_HASH SHA256=7405bdaf304b77d6d03e6d17d1f31ca3586fa0c65a466fa1dd71b6ca6a222023
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(miniaudio
    URL      https://github.com/mackron/miniaudio/archive/refs/tags/0.11.25.tar.gz
    URL_HASH SHA256=b900edcffe979816e2560a0580b9b1216d674b4f17fbadeca8f777a7f8ab0274
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(glm sse2neon imgui miniaudio)

add_library(glm_headers INTERFACE)
target_include_directories(glm_headers SYSTEM INTERFACE ${glm_SOURCE_DIR})
target_compile_definitions(glm_headers INTERFACE GLM_FORCE_DEPTH_ZERO_TO_ONE)

# sse2neon: the SSE intrinsics of the fast VU programs on ARM (an identity on x86-64)
add_library(sse2neon_headers INTERFACE)
target_include_directories(sse2neon_headers SYSTEM INTERFACE ${sse2neon_SOURCE_DIR})
