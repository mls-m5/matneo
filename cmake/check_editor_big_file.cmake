# ctest applet_editor_big_file (docs/editor.md): a matneo Edit file longer than
# the editor's 16 KiB buffer must not be cut when the editor saves.
# 1. matneo-check: open matneo Edit once (it creates its files), save the state;
# 2. matneo-usb --emulated: put a 20000-byte file ending in "TAILMARK" into File 1;
# 3. matneo-check: open the editor on it, delete two characters, leave (it would save), read the
#    file over USB: "TAILMARK" must still be there.
# Variables: CHECK, USB (programs), EDITOR (applet), OUT (work directory).
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(open_editor --press 4:Applets --press 5:Down --press 5.4:Down --press 5.8:Down --press 6.2:Down
    --press 6.6:Down --press 7.4:Enter)
function(run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(result EQUAL 77)
        message("SKIPPED: no firmware dumps")
        set(skipped TRUE PARENT_SCOPE)
        return()
    endif()
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "failed (${result}): ${ARGN}\n${output}")
    endif()
    set(last_output "${output}" PARENT_SCOPE)
endfunction()

run("${CHECK}" --seconds 20 --press 2:Y --press 3:Enter --press 13:Applets --press 14:Down --press 14.4:Down
    --press 14.8:Down --press 15.2:Down --press 15.6:Down --press 16.4:Enter --press 18:Esc
    --applet "${EDITOR}" --save-state "${OUT}/opened.state")
if(skipped)
    return()
endif()
string(REPEAT "0123456789abcdefghi " 1000 body)
file(WRITE "${OUT}/big.txt" "${body}TAILMARK")
run("${USB}" --emulated-state "${OUT}/opened.state" --save-state "${OUT}/big.state" --applet FF71
    put 1 "${OUT}/big.txt" --yes)
run("${CHECK}" --seconds 22 --applet "${EDITOR}" --load-state "${OUT}/big.state" ${open_editor}
    --press 8.5:F1 --press 9.5:Delete --press 10:Delete --press 11:Esc --usb-enumerate 13 --usb-direct --usb-expect-file TAILMARK)
message("big file kept: ${last_output}")
