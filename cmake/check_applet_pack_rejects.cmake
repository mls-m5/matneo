# ctest applet_pack_rejects_rodata_pointer (docs/applet-sdk.md): an applet whose
# pointer table sits in read-only data must be refused by neo_applet_pack.py,
# because flash is never fixed up.
# Variables: GCC (m68k gcc), PYTHON, SDK (sdk directory), SOURCE, OUT, CFLAGS (;-list).
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(objects)
foreach(source "${SOURCE}" "${SDK}/crt0.S" "${SDK}/syscalls.S" "${SDK}/runtime.c")
    get_filename_component(base "${source}" NAME)
    execute_process(COMMAND "${GCC}" ${CFLAGS} -fno-tree-loop-distribute-patterns -c "${source}" -o "${OUT}/${base}.o"
        RESULT_VARIABLE result ERROR_VARIABLE errors)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "compiling ${base} failed:\n${errors}")
    endif()
    list(APPEND objects "${OUT}/${base}.o")
endforeach()
execute_process(COMMAND "${GCC}" -m68000 -nostdlib -static -Wl,--gc-sections -Wl,--emit-relocs
    -Wl,--no-warn-rwx-segments -Wl,-T,${SDK}/neo-applet.ld ${objects} -o "${OUT}/bad.elf"
    RESULT_VARIABLE result ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "linking failed:\n${errors}")
endif()
execute_process(COMMAND "${PYTHON}" "${SDK}/../tools/neo_applet_pack.py" "${OUT}/bad.elf" "${OUT}/bad.os3kapp"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(result EQUAL 0)
    message(FATAL_ERROR "the packer accepted a pointer in read-only data:\n${output}")
endif()
if(NOT output MATCHES "absolute address in read-only")
    message(FATAL_ERROR "unexpected packer error:\n${output}")
endif()
message("refused as expected: ${output}")
