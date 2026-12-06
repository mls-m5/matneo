# ctest desktop_usb (docs/usb.md): runs the SDL frontend headless with a key
# script that captures Send text, imports a file and exports all files over the
# emulated USB cable, then checks the files it wrote.
# Variables: MATNEO (the program), DUMP, IMPORT (text file), OUT (work directory).
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{SDL_VIDEODRIVER} dummy)
execute_process(
    COMMAND "${MATNEO}" --dump "${DUMP}" --no-state --no-own-applets --frames 2600
            --press 2:Y --press 3:Enter --type "12:hej usb"
            --host 16:U --press 20:Send --host 26:U
            --import-file "3=${IMPORT}" --host 27:I --host 34:E --export-dir "${OUT}"
    WORKING_DIRECTORY "${OUT}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
if(result EQUAL 77)
    message("SKIPPED: no firmware dumps")
    return()
endif()
if(NOT result EQUAL 0)
    message(FATAL_ERROR "matneo failed (${result}):\n${output}")
endif()
file(GLOB sent "${OUT}/matneo-send-*.txt")
file(GLOB exports "${OUT}/matneo-export-*")
if(NOT sent OR NOT exports)
    message(FATAL_ERROR "missing Send or export output:\n${output}")
endif()
file(READ "${sent}" text)
if(NOT text STREQUAL "hej usb")
    message(FATAL_ERROR "Send text was '${text}'")
endif()
file(READ "${exports}/alphaword-3-File 3.txt" file3)
file(READ "${IMPORT}" expected)
if(NOT file3 STREQUAL expected)
    message(FATAL_ERROR "exported file 3 was '${file3}'")
endif()
message("desktop USB: Send captured, file 3 imported and exported")
