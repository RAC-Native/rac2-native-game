# The Metal backend's shaders (macOS, src/render/metal/shaders/*.metal), embedded into the binary as text and compiled by
# the Metal device when the program starts (no Metal compiler needed to build: the Command Line Tools have none).
#
# rac2_add_metal_shaders(<target> SOURCES <file.metal ...>) makes an INTERFACE target <target> whose include directory
# holds, for each shader, <file>.metal.inc: its source as a C++ raw string literal.

set(RAC2_EMBED_TEXT_SCRIPT ${CMAKE_CURRENT_LIST_DIR}/embed_text.cmake)

function(rac2_add_metal_shaders target)
    cmake_parse_arguments(ARG "" "" "SOURCES" ${ARGN})
    set(out_dir ${CMAKE_CURRENT_BINARY_DIR}/generated/${target})
    file(MAKE_DIRECTORY ${out_dir})
    set(outputs)
    foreach(src IN LISTS ARG_SOURCES)
        get_filename_component(abs ${src} ABSOLUTE)
        get_filename_component(name ${src} NAME)
        set(out ${out_dir}/${name}.inc)
        add_custom_command(
            OUTPUT  ${out}
            COMMAND ${CMAKE_COMMAND} -DIN=${abs} -DOUT=${out} -P ${RAC2_EMBED_TEXT_SCRIPT}
            DEPENDS ${abs} ${RAC2_EMBED_TEXT_SCRIPT}
            COMMENT "metal ${name}"
            VERBATIM)
        list(APPEND outputs ${out})
    endforeach()
    add_custom_target(${target}_src DEPENDS ${outputs})
    add_library(${target} INTERFACE)
    target_include_directories(${target} INTERFACE ${out_dir})
    add_dependencies(${target} ${target}_src)
endfunction()
