# The GLSL shaders turned into Metal's shading language at build time, embedded into the binary (macOS: the native
# Metal backend, src/render/metal/). One source for both backends: glslc makes the SPIR-V the Vulkan backend uses,
# SPIRV-Cross (cmake/dependencies.cmake) translates it, as MoltenVK does at run time.
#
# rac2_add_msl(<target> [FLAGS <spirv-cross flag ...>] SOURCES <file.vert|file.frag ...>) makes an INTERFACE target <target> whose include directory
# holds, for each shader, <file>.msl.inc: its MSL as a C++ raw string literal, compiled by the Metal device when the
# program starts (no Metal compiler needed to build: the Command Line Tools have none). The entry point is `main0`;
# a push-constant block is [[buffer(0)]], a combined image sampler at binding n is [[texture(n)]] / [[sampler(n)]].
# The vertex shaders' Y is flipped (Vulkan's clip space points down, Metal's up), as MoltenVK does.

set(RAC2_EMBED_TEXT_SCRIPT ${CMAKE_CURRENT_LIST_DIR}/embed_text.cmake)

function(rac2_add_msl target)
    cmake_parse_arguments(ARG "" "" "SOURCES;FLAGS" ${ARGN})
    set(out_dir ${CMAKE_CURRENT_BINARY_DIR}/generated/${target})
    file(MAKE_DIRECTORY ${out_dir})
    set(outputs)
    foreach(src IN LISTS ARG_SOURCES)
        get_filename_component(abs ${src} ABSOLUTE)
        get_filename_component(name ${src} NAME)
        set(spv ${out_dir}/${name}.spv)
        set(metal ${out_dir}/${name}.metal)
        set(out ${out_dir}/${name}.msl.inc)
        add_custom_command(
            OUTPUT  ${out}
            COMMAND ${RAC2_GLSLC} --target-env=vulkan1.2 -O -MD -MF ${spv}.d ${abs} -o ${spv}
            COMMAND $<TARGET_FILE:spirv-cross> ${spv} --msl --msl-version 20100 --flip-vert-y ${ARG_FLAGS} --output ${metal}
            COMMAND ${CMAKE_COMMAND} -DIN=${metal} -DOUT=${out} -P ${RAC2_EMBED_TEXT_SCRIPT}
            DEPENDS ${abs} spirv-cross ${RAC2_EMBED_TEXT_SCRIPT}
            DEPFILE ${spv}.d
            COMMENT "msl ${name}"
            VERBATIM)
        list(APPEND outputs ${out})
    endforeach()
    add_custom_target(${target}_msl DEPENDS ${outputs})
    add_library(${target} INTERFACE)
    target_include_directories(${target} INTERFACE ${out_dir})
    add_dependencies(${target} ${target}_msl)
endfunction()
