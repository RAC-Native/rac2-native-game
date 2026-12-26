# A PS5 title (an app with its icon) instead of a payload: PS5_Vulkan's payload SDK to compile, link.sh to link an executable.
# Used by tools/ps5/title.sh. RAC2_PS5_TITLE: the PS5_Vulkan checkout, its dependencies set up.
if(NOT RAC2_PS5_TITLE)
    message(FATAL_ERROR "RAC2_PS5_TITLE is not set: use tools/ps5/title.sh")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES RAC2_PS5_TITLE)
include("${RAC2_PS5_TITLE}/.deps/native/ps5-payload-sdk/toolchain/prospero.cmake")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_SKIP_RPATH ON)
set(CMAKE_VERBOSE_MAKEFILE OFF CACHE BOOL "" FORCE)
set(CMAKE_CXX_LINK_EXECUTABLE
    "/bin/bash \"${CMAKE_CURRENT_LIST_DIR}/link.sh\" \"${RAC2_PS5_TITLE}\" <TARGET> <OBJECTS> <LINK_LIBRARIES>")
set(CMAKE_C_LINK_EXECUTABLE "${CMAKE_CXX_LINK_EXECUTABLE}")
# Vulkan: the headers the driver was built with; no loader, link.sh links the driver itself
set(Vulkan_INCLUDE_DIR "${RAC2_PS5_TITLE}/.deps/native/radv-release/include" CACHE PATH "")
set(Vulkan_LIBRARY "${RAC2_PS5_TITLE}/.deps/native/radv-release/nothing.a" CACHE FILEPATH "")
