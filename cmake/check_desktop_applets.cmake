# ctest desktop_applets (docs/frontends.md): our applets reach a saved state
# through the emulated USB cable instead of a flash append plus re-registration.
# 1. run without our applets, type into AlphaWord, save the state;
# 2. run with them: both are installed over USB, the text stays;
# 3. run with a changed IR Terminal (version 0.2): it is updated (remove + install);
# 4. run again: nothing to do.
# Variables: MATNEO, DUMP, EDITOR, IRTERM (applet files), OUT (work directory).
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_VIDEODRIVER} dummy)
set(state "${OUT}/neo.state")
function(run_matneo expect_regex)
    execute_process(COMMAND "${MATNEO}" --dump "${DUMP}" --state "${state}" ${ARGN}
        WORKING_DIRECTORY "${OUT}" RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(result EQUAL 77)
        message("SKIPPED: no firmware dumps")
        set(skipped TRUE PARENT_SCOPE)
        return()
    endif()
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "matneo failed (${result}):\n${output}")
    endif()
    if(NOT output MATCHES "${expect_regex}")
        message(FATAL_ERROR "expected '${expect_regex}' in:\n${output}")
    endif()
    set(last_output "${output}" PARENT_SCOPE)
endfunction()

run_matneo("firmware loaded" --no-own-applets --frames 900 --press 2:Y --press 3:Enter --type "12:saved text")
if(skipped)
    return()
endif()
run_matneo("installed matneo Edit over USB.*installed IR Terminal over USB"
    --no-own-applets --applet "${EDITOR}" --applet "${IRTERM}" --frames 400)
# The same applet with version minor (byte $3D) 2: copy it and overwrite one byte with dd.
find_program(DD dd)
if(NOT DD)
    message("desktop applets: installed over USB (no dd, update step skipped)")
    return()
endif()
file(COPY_FILE "${IRTERM}" "${OUT}/irterm2.os3kapp")
execute_process(COMMAND printf "\\002" OUTPUT_FILE "${OUT}/two.bin")
execute_process(COMMAND "${DD}" "if=${OUT}/two.bin" "of=${OUT}/irterm2.os3kapp" bs=1 seek=61 conv=notrunc
    RESULT_VARIABLE patched OUTPUT_QUIET ERROR_QUIET)
file(READ "${OUT}/irterm2.os3kapp" version OFFSET 61 LIMIT 1 HEX)
if(NOT patched EQUAL 0 OR NOT version STREQUAL "02")
    message(FATAL_ERROR "could not write the patched applet (${version})")
endif()
run_matneo("updated IR Terminal over USB"
    --no-own-applets --applet "${EDITOR}" --applet "${OUT}/irterm2.os3kapp" --frames 400)
run_matneo("state loaded" --no-own-applets --applet "${EDITOR}" --applet "${OUT}/irterm2.os3kapp" --frames 300)
if(last_output MATCHES "over USB")
    message(FATAL_ERROR "unchanged applets were installed again:\n${last_output}")
endif()
message("desktop applets: installed, updated and left alone over the emulated USB cable")
