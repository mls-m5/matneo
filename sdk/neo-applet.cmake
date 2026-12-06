# Building Neo SmartApplets with a stock m68k gcc (docs/applet-sdk.md).
#
#   matneo_add_applet(NAME SOURCES...)
#
# builds NAME.os3kapp in the current binary directory (target NAME_applet,
# its path in the target property APPLET_FILE). Only available when the
# cross compiler is found: MATNEO_APPLET_SDK is then ON.

set(MATNEO_M68K_PREFIX "/pis/tools/m68k/bin/m68k-buildroot-linux-uclibc-" CACHE STRING
    "Prefix of the m68k cross tools (PREFIXgcc must exist)")
find_package(Python3 COMPONENTS Interpreter QUIET)
if(EXISTS "${MATNEO_M68K_PREFIX}gcc" AND Python3_Interpreter_FOUND)
    set(MATNEO_APPLET_SDK ON)
else()
    set(MATNEO_APPLET_SDK OFF)
    message(STATUS "m68k gcc not found at ${MATNEO_M68K_PREFIX}gcc: applets are not built")
endif()

set(MATNEO_SDK_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(MATNEO_APPLET_CFLAGS -m68000 -Os -msep-data -ffreestanding -fno-builtin -ffunction-sections -fdata-sections
    -Wall -Wextra -I${MATNEO_SDK_DIR}/include)

function(matneo_add_applet name)
    if(NOT MATNEO_APPLET_SDK)
        return()
    endif()
    set(dir "${CMAKE_CURRENT_BINARY_DIR}/${name}.applet")
    file(MAKE_DIRECTORY "${dir}")
    set(objects)
    set(sdk_sources "${MATNEO_SDK_DIR}/crt0.S" "${MATNEO_SDK_DIR}/syscalls.S" "${MATNEO_SDK_DIR}/runtime.c")
    foreach(source IN LISTS ARGN sdk_sources)
        get_filename_component(source "${source}" ABSOLUTE)
        get_filename_component(base "${source}" NAME)
        set(object "${dir}/${base}.o")
        set(flags ${MATNEO_APPLET_CFLAGS})
        if(base STREQUAL "runtime.c")
            list(APPEND flags -fno-tree-loop-distribute-patterns)
        endif()
        add_custom_command(OUTPUT "${object}"
            COMMAND "${MATNEO_M68K_PREFIX}gcc" ${flags} -MD -MF "${object}.d" -c "${source}" -o "${object}"
            DEPENDS "${source}"
            DEPFILE "${object}.d"
            COMMENT "Compiling ${base} for the Neo"
            VERBATIM)
        list(APPEND objects "${object}")
    endforeach()
    set(elf "${dir}/${name}.elf")
    set(image "${CMAKE_CURRENT_BINARY_DIR}/${name}.os3kapp")
    add_custom_command(OUTPUT "${elf}"
        COMMAND "${MATNEO_M68K_PREFIX}gcc" -m68000 -nostdlib -static -Wl,--gc-sections -Wl,--emit-relocs
            -Wl,--no-warn-rwx-segments -Wl,-T,${MATNEO_SDK_DIR}/neo-applet.ld ${objects} -o "${elf}"
        DEPENDS ${objects} "${MATNEO_SDK_DIR}/neo-applet.ld"
        COMMENT "Linking ${name}.elf"
        VERBATIM)
    add_custom_command(OUTPUT "${image}"
        COMMAND Python3::Interpreter "${MATNEO_SDK_DIR}/../tools/neo_applet_pack.py" "${elf}" "${image}"
        DEPENDS "${elf}" "${MATNEO_SDK_DIR}/../tools/neo_applet_pack.py"
        COMMENT "Packing ${name}.os3kapp"
        VERBATIM)
    add_custom_target(${name}_applet ALL DEPENDS "${image}")
    set_target_properties(${name}_applet PROPERTIES APPLET_FILE "${image}")
endfunction()
