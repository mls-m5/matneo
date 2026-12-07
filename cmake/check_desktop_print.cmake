# ctest desktop_print (docs/usb.md, "Printing"): the desktop program with --printer,
# "hej printer" typed in AlphaWord and Print (F9): matneo-print-*.txt holds the text
# and matneo-print-*.prn the raw PCL.
# Variables: MATNEO, DUMP, OUT (work directory).
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_VIDEODRIVER} dummy)
execute_process(COMMAND "${MATNEO}" --dump "${DUMP}" --no-state --no-own-applets --printer --frames 1700
                        --press 2:Y --press 3:Enter --type "12:hej printer" --press 15:F9
    WORKING_DIRECTORY "${OUT}" RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
if(result EQUAL 77)
    message("SKIPPED: no firmware dumps")
    return()
endif()
if(NOT result EQUAL 0)
    message(FATAL_ERROR "matneo failed (${result}):\n${output}")
endif()
file(GLOB texts "${OUT}/matneo-print-*.txt")
file(GLOB raws "${OUT}/matneo-print-*.prn")
if(NOT texts OR NOT raws)
    message(FATAL_ERROR "no print job saved:\n${output}")
endif()
file(READ "${texts}" text)
if(NOT text MATCHES "^hej printer\n")
    message(FATAL_ERROR "unexpected print text '${text}'")
endif()
file(READ "${raws}" raw HEX)
if(NOT raw MATCHES "^1b45") # ESC E: a PCL reset first
    message(FATAL_ERROR "the raw job is not PCL: ${raw}")
endif()
message("desktop print: ${text}")
