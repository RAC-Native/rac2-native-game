# GLSL shaders compiled to SPIR-V at build time with glslc, embedded into the binary.
#
# rac2_add_spirv(<target> SOURCES <file.vert|file.frag ...>) makes an INTERFACE target <target> whose
# include directory holds, for each shader, <file>.spv.inc: the SPIR-V words as a C initialiser list
# (glslc -mfmt=num), so the code includes it inside an array and the executable needs no shader files.
# INCLUDES: directories on glslc's include path (-I), such as the engine's occlusion bodies (rac_engine_look_glsl).
# NOPAL_SOURCES: shaders compiled a second time with -DNO_PAL into <file>.nopal.spv.inc (the GS fragment shaders
# without the CLUT's 1024 bytes of push constants, for a device whose push constants cannot hold them).
find_program(RAC2_GLSLC glslc HINTS ${Vulkan_GLSLC_EXECUTABLE} REQUIRED)

function(rac2_add_spirv target)
    cmake_parse_arguments(ARG "" "" "SOURCES;NOPAL_SOURCES;INCLUDES" ${ARGN})
    set(incs)
    foreach(dir IN LISTS ARG_INCLUDES)
        list(APPEND incs -I ${dir})
    endforeach()
    set(out_dir ${CMAKE_CURRENT_BINARY_DIR}/generated/${target})
    file(MAKE_DIRECTORY ${out_dir})
    set(outputs)
    foreach(src IN LISTS ARG_SOURCES)
        get_filename_component(abs ${src} ABSOLUTE)
        get_filename_component(name ${src} NAME)
        set(defs)
        if(RAC_LOOK_PREVIEW AND name STREQUAL "mrp_material.frag")
            list(APPEND defs -DRAC_LOOK_PREVIEW)
        endif()
        set(out ${out_dir}/${name}.spv.inc)
        add_custom_command(
            OUTPUT  ${out}
            COMMAND ${RAC2_GLSLC} --target-env=vulkan1.2 -O -mfmt=num ${defs} ${incs} -MD -MF ${out}.d ${abs} -o ${out}
            DEPENDS ${abs}
            DEPFILE ${out}.d
            COMMENT "glslc ${name}"
            VERBATIM)
        list(APPEND outputs ${out})
    endforeach()
    foreach(src IN LISTS ARG_NOPAL_SOURCES)
        get_filename_component(abs ${src} ABSOLUTE)
        get_filename_component(name ${src} NAME)
        set(out ${out_dir}/${name}.nopal.spv.inc)
        add_custom_command(
            OUTPUT  ${out}
            COMMAND ${RAC2_GLSLC} --target-env=vulkan1.2 -O -DNO_PAL -mfmt=num ${incs} -MD -MF ${out}.d ${abs} -o ${out}
            DEPENDS ${abs}
            DEPFILE ${out}.d
            COMMENT "glslc ${name} (NO_PAL)"
            VERBATIM)
        list(APPEND outputs ${out})
    endforeach()
    add_custom_target(${target}_spirv DEPENDS ${outputs})
    add_library(${target} INTERFACE)
    target_include_directories(${target} INTERFACE ${out_dir})
    add_dependencies(${target} ${target}_spirv)
    set_property(TARGET ${target} PROPERTY RAC2_SPIRV_DIR ${out_dir})  # (where the .spv.inc are: the Direct3D 12 shaders are made from them)
endfunction()
