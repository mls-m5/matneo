cmake_minimum_required(VERSION 3.25)
project(matneo VERSION 0.1.0 LANGUAGES C CXX)

# A plain `cmake --preset native` (or `cmake -S . -B build`) gives a fast build: Release unless a build type
# is chosen (single-config generators).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type (Release by default)" FORCE)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Where the finished programs go (docs/building.md): build/ for the native
# programs and our applets, build-web/ for the web site, so those folders hold
# only what is shipped and build-web/ can be deployed as it is. CMake's own
# files, objects and test output stay in the binary directory, by default
# .tmp/build or .tmp/build-web (CMakePresets.json). Configured the old way
# (-B build or -B build-web), the native programs stay in build/ and the site
# goes to build-web/site.
if(EMSCRIPTEN)
    set(matneo_default_output "${CMAKE_CURRENT_SOURCE_DIR}/build-web")
else()
    set(matneo_default_output "${CMAKE_CURRENT_SOURCE_DIR}/build")
endif()
if(matneo_default_output STREQUAL CMAKE_CURRENT_BINARY_DIR AND EMSCRIPTEN)
    set(matneo_default_output "${CMAKE_CURRENT_BINARY_DIR}/site")
endif()
set(MATNEO_OUTPUT_DIR "${matneo_default_output}" CACHE PATH "Where the programs (native) or the site (web) are written")

option(MATNEO_BUILD_GUI "Build the native SDL frontend" ON)
include(CTest)

# Firmware dumps (the user's own device, private submodule). Tests that need
# them are skipped when the files are missing.
set(MATNEO_DUMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/alphasmart-neo-backup" CACHE PATH "Directory with the Neo firmware dumps")
# SingleStepTests/680x0 (68000/v1/*.json.gz), see docs/cpu.md.
set(MATNEO_CPU_TEST_DIR "/pis/tools/680x0-tests/68000/v1" CACHE PATH "SingleStepTests 68000 directory")

add_library(matneo_core STATIC
    src/cpu.cpp
    src/debug_trace.cpp
    src/disassembler.cpp
    src/dragonball.cpp
    src/emulator_session.cpp
    src/firmware.cpp
    src/flash.cpp
    src/inflate.cpp
    src/ir_link.cpp
    src/ir_receiver.cpp
    src/consumer_ir.cpp
    src/isp1763.cpp
    src/usb_printer.cpp
    src/usb_hub.cpp
    src/keymap.cpp
    src/lcd.cpp
    src/machine.cpp
    src/neo_manager.cpp
    src/neo_protocol.cpp
    src/png_writer.cpp
    src/usb_host.cpp
    src/usb_neo_transport.cpp
    src/usb_transfer.cpp
    src/syscall_names.cpp
)
target_include_directories(matneo_core PUBLIC src)
target_compile_features(matneo_core PUBLIC cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(matneo_core PRIVATE -Wall -Wextra)
endif()

# The editor applet's portable core, built for the host to test it.
add_library(matneo_editor_host STATIC applets/editor/editor_core.c applets/editor/keyboard_layout.c
    applets/irterm/received_text.c applets/irterm/ir_remote.c)
target_include_directories(matneo_editor_host PUBLIC applets/editor)

if(BUILD_TESTING AND NOT EMSCRIPTEN)
    add_library(matneo_test_main STATIC test/mls-unit-test/test_main.cpp)
    target_compile_features(matneo_test_main PUBLIC cxx_std_20)

    foreach(test_name IN ITEMS
            cpu
            debug_trace
            disassembler
            flash
            lcd
            machine
            neo_protocol
            usb
        )
        add_executable(${test_name}_test test/${test_name}_test.cpp)
        target_link_libraries(${test_name}_test PRIVATE matneo_core matneo_test_main)
        add_test(NAME ${test_name} COMMAND ${test_name}_test)
    endforeach()
    if(UNIX)
        # IR link between machines, plus the desktop's Unix socket transport.
        add_executable(ir_link_test test/ir_link_test.cpp src/ir_socket.cpp)
        target_link_libraries(ir_link_test PRIVATE matneo_core matneo_test_main)
        add_test(NAME ir_link COMMAND ir_link_test)
    endif()
    add_executable(editor_core_test test/editor_core_test.cpp)
    target_link_libraries(editor_core_test PRIVATE matneo_editor_host matneo_test_main)
    target_compile_features(editor_core_test PRIVATE cxx_std_20)
    add_test(NAME editor_core COMMAND editor_core_test)
    add_executable(irterm_test test/irterm_test.cpp)
    target_link_libraries(irterm_test PRIVATE matneo_editor_host matneo_test_main)
    target_compile_features(irterm_test PRIVATE cxx_std_20)
    add_test(NAME irterm COMMAND irterm_test)
    # NEC frames: the applet's byte encoding (applets/irterm/ir_remote.c) through the decoder.
    add_executable(consumer_ir_test test/consumer_ir_test.cpp)
    target_link_libraries(consumer_ir_test PRIVATE matneo_core matneo_editor_host matneo_test_main)
    target_compile_features(consumer_ir_test PRIVATE cxx_std_20)
    add_test(NAME consumer_ir COMMAND consumer_ir_test)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT EMSCRIPTEN)
    # File transfer with a real Neo over usbfs (docs/usb-transfer.md).
    add_executable(matneo-usb src/usb_main.cpp src/usbfs_transport.cpp)
    target_link_libraries(matneo-usb PRIVATE matneo_core)
    target_compile_definitions(matneo-usb PRIVATE MATNEO_DUMP_DIR="${MATNEO_DUMP_DIR}")
endif()

if(NOT EMSCRIPTEN)
    add_executable(matneo-check src/check_main.cpp)
    target_link_libraries(matneo-check PRIVATE matneo_core)
    target_compile_definitions(matneo-check PRIVATE MATNEO_DUMP_DIR="${MATNEO_DUMP_DIR}")
    if(BUILD_TESTING)
        # Boots the real firmware (skipped without the dumps): answers the
        # battery question and types into AlphaWord.
        add_test(NAME boot_alphaword COMMAND matneo-check --seconds 16 --press 2:Y --press 3:Enter
            --type "12:hej matneo" --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/boot-alphaword.png")
        set_tests_properties(boot_alphaword PROPERTIES SKIP_RETURN_CODE 77)
        # Power, battery and contrast (docs/hardware.md, Power). The OS
        # switches the Neo off after 4 idle minutes (RTC alarm, PG2 pulse).
        add_test(NAME power_auto_off COMMAND matneo-check --seconds 250 --press 2:Y --press 3:Enter)
        set_tests_properties(power_auto_off PROPERTIES PASS_REGULAR_EXPRESSION "the OS switched the Neo off")
        # Off and on again with the on/off key: AlphaWord comes back with its text.
        add_test(NAME power_cycle COMMAND matneo-check --seconds 25 --press 2:Y --press 3:Enter --type 12:hej
            --power 20 --power 22
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/power-cycle.png")
        # Two-Button On (Control Panel, 4 x Down, Enter, Enter): on/off alone is
        # refused (the OS switches off again), with Enter held it stays on.
        set(control_panel --press 2:Y --press 3:Enter --press 13:Applets --press 14:Down --press 14.4:Down
            --press 14.8:Down --press 15.2:Down --press 16:Enter)
        add_test(NAME power_two_button COMMAND matneo-check --seconds 40 ${control_panel}
            --press 17:Down --press 17.4:Down --press 17.8:Down --press 18.2:Down --press 19:Enter --press 20:Enter
            --power 22 --power 24 --hold 31.5:2:Enter --power 32)
        set_tests_properties(power_two_button PROPERTIES PASS_REGULAR_EXPRESSION
            "24.001 s: on/off key, the Neo is now on\n(log: [^\n]*\n)*[0-9.]+ s: the OS switched the Neo off\n(log: [^\n]*\n)*32.001 s: on/off key, the Neo is now on\n(log: [^\n]*\n)*lcd: display on")
        # Battery status in the Control Panel (8 x Down) at 3.8 V: 63 %.
        add_test(NAME battery_status COMMAND matneo-check --seconds 22 --battery 3800 ${control_panel}
            --press 17:Down --press 17.4:Down --press 17.8:Down --press 18.2:Down --press 18.6:Down --press 19.0:Down
            --press 19.4:Down --press 19.8:Down --press 20.6:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/battery-status.png")
        # 3.4 V: the OS warns at boot (and sends MSG_LOW_BATTERY).
        add_test(NAME battery_low COMMAND matneo-check --seconds 9 --battery 3400 --press 2:Y --press 3:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/battery-low.png")
        # Contrast (Control Panel, 5 x Down, Enter, 8 x Up): volume 51, darker.
        add_test(NAME lcd_contrast COMMAND matneo-check --seconds 25 ${control_panel}
            --press 17:Down --press 17.4:Down --press 17.8:Down --press 18.2:Down --press 18.6:Down --press 19.4:Enter
            --press 20.5:Up --press 20.9:Up --press 21.3:Up --press 21.7:Up --press 22.1:Up --press 22.5:Up
            --press 22.9:Up --press 23.3:Up
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/lcd-contrast.png")
        set_tests_properties(power_auto_off power_cycle power_two_button battery_status battery_low lcd_contrast
            PROPERTIES SKIP_RETURN_CODE 77)
        # Swedish in AlphaWord (docs/swedish.md): with the backup's extra fonts, Ctrl-Option-Cmd-F,
        # 7 x Down = "Custom Font 1" (SVtech6), the US keys ; [ ' show ö å ä; then the stock
        # Option combinations (Option-U O, Option-A, Option-U A) type real ö å ä.
        add_test(NAME swedish_font COMMAND matneo-check --extra-fonts --seconds 27 --press 2:Y --press 3:Enter
            --hold 12:0.4:Ctrl --hold 12:0.4:Option --hold 12:0.4:Command --press 12.1:F
            --press 13:Down --press 13.3:Down --press 13.6:Down --press 13.9:Down --press 14.2:Down
            --press 14.5:Down --press 14.8:Down --press 15.2:Enter
            --type "16:sm;rg[sbord" --hold "19:1.0:Left Shift" --type "19.1:[;2" --press 20.2:Enter
            --type 20.5:sm --hold 21:0.3:Option --press 21.1:U --press 21.4:O --type 21.7:rg
            --hold 22.3:0.3:Option --press 22.4:A --type 22.7:sbord --hold 25:0.3:Option --press 25.1:U --press 25.4:A
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/swedish-font.png")
        set_tests_properties(swedish_font PROPERTIES SKIP_RETURN_CODE 77)
        # Recovery path (docs/usb-transfer.md): right Shift + , . / held at power-on, the
        # password "ernie", Enter: the Small ROM Updater waits for USB.
        add_test(NAME small_rom_updater COMMAND matneo-check --seconds 9 --hold "0:2:Right Shift" --hold 0:2:,
            --hold 0:2:. --hold 0:2:/ --type 4:ernie --press 6:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/small-rom-updater.png")
        set_tests_properties(small_rom_updater PROPERTIES SKIP_RETURN_CODE 77)
        # Two Neos in lockstep (docs/infrared.md): A types "hello beam" and sends
        # File 1 with Beamer, B receives it into File 1 and opens it in AlphaWord.
        add_test(NAME ir_beam COMMAND matneo-check --ir-peer --seconds 50
            --press 2:Y --press 3:Enter --type "12:hello beam" --press 16:Applets --press 17:Down --press 18:Down
            --press 19:Down --press 20:Enter --press 21:Enter --press 22:Enter --press 25:Send
            --peer-press 2:Y --peer-press 3:Enter --peer-press 14:Applets --peer-press 15:Down --peer-press 16:Down
            --peer-press 17:Down --peer-press 18:Enter --peer-press 19:Down --peer-press 20:Enter
            --peer-press 33:Enter --peer-press 38:Esc --peer-press 40:Applets --peer-press 41:Up --peer-press 42:Up
            --peer-press 43:Up --peer-press 44:Enter
            --peer-expect-ram "hello beam"
            --peer-expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/ir-beam-received.png")
        set_tests_properties(ir_beam PROPERTIES SKIP_RETURN_CODE 77)
        # USB (docs/usb.md): type into AlphaWord File 1, plug in, enumerate as the
        # HID keyboard, switch to direct mode and read the files with NeoProtocol.
        add_test(NAME usb_read_file COMMAND matneo-check --seconds 25 --press 2:Y --press 3:Enter
            --type "12:usb test" --usb-enumerate 16 --usb-direct --usb-expect-file "usb test")
        set_tests_properties(usb_read_file PROPERTIES SKIP_RETURN_CODE 77)
        # Keyboard mode: the Send key makes the Neo type File 1 as HID reports.
        # (Send at 22 s: plugged in on batteries, the OS reads no short key
        # press for the first seconds after it notices the cable.)
        add_test(NAME usb_keyboard_send COMMAND matneo-check --seconds 30 --press 2:Y --press 3:Enter
            --type "12:usb test" --usb-enumerate 16 --usb-keyboard 10 --press 22:Send --usb-expect-file "usb test")
        set_tests_properties(usb_keyboard_send PROPERTIES SKIP_RETURN_CODE 77)
        # Direct mode both ways: import a UTF-8 file into AlphaWord file 2, export
        # all files as .txt, unplug and open file 2 on the Neo (F2).
        add_test(NAME usb_import_export COMMAND matneo-check --seconds 34.5 --press 2:Y --press 3:Enter
            --type "12:usb test" --usb-enumerate 16
            --usb-import "2=${CMAKE_CURRENT_SOURCE_DIR}/test/data/usb-import.txt"
            --usb-export "${CMAKE_CURRENT_BINARY_DIR}/usb-export" --usb-unplug --press 30:F2
            --usb-expect-file "Second line"
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/usb-import-file2.png")
        set_tests_properties(usb_import_export PROPERTIES SKIP_RETURN_CODE 77)
        # Stock applets doing their main job (docs/compatibility.md).
        set(compat_menu --press 2:Y --press 3:Enter --press 11:Applets)
        add_test(NAME compat_calculator COMMAND matneo-check --seconds 24 ${compat_menu} --press 12:Down
            --press 12.4:Down --press 12.8:Enter --press 15:Esc --type 16:12 --hold "17:0.4:Left Shift" --press 17.1:8
            --type 18:34 --press 19.5:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/compat-calculator.png")
        add_test(NAME compat_spell_check COMMAND matneo-check --seconds 26 --press 2:Y --press 3:Enter
            --type "12:I like teh cat" --press 17:F10 --press 19:Down --press 19.4:Right --press 19.8:Right
            --press 20.2:Right --press 20.6:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/compat-spell-check.png")
        add_test(NAME compat_thesaurus COMMAND matneo-check --seconds 26 --press 2:Y --press 3:Enter --type 12:big
            --press 14:Left --hold 15:0.4:Ctrl --press 15.1:T --press 20:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/compat-thesaurus.png")
        add_test(NAME compat_mathsfacts COMMAND matneo-check --seconds 34
            --applet "${MATNEO_DUMP_DIR}/neo-manager-files-uk/applets/mathsfactsofflineuk.os3kapp" ${compat_menu}
            --press 12:Down --press 12.4:Down --press 12.8:Down --press 13.2:Down --press 13.6:Down --press 15:Enter
            --press 17:Enter --press 20:Enter --press 23:Enter --press 26:Enter --press 29:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/compat-mathsfacts.png")
        set_tests_properties(compat_calculator compat_spell_check compat_thesaurus compat_mathsfacts
            PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

# The web build (docs/web.md): `cmake --preset web`. The site (index.html,
# app.js, matneo.js, matneo.wasm...) goes to MATNEO_OUTPUT_DIR (build-web/). The
# firmware is never bundled: the page asks the user for the files and keeps
# them in IndexedDB.
if(EMSCRIPTEN)
    # Native WebAssembly exceptions (the firmware loader throws on bad files).
    target_compile_options(matneo_core PUBLIC -fwasm-exceptions)
    set(site_dir "${MATNEO_OUTPUT_DIR}")
    add_executable(matneo src/desktop_main.cpp)
    target_link_libraries(matneo PRIVATE matneo_core)
    target_compile_options(matneo PRIVATE -sUSE_SDL=2)
    target_link_options(matneo PRIVATE
        -fwasm-exceptions
        -sUSE_SDL=2
        -lidbfs.js
        -sINVOKE_RUN=0
        -sALLOW_MEMORY_GROWTH=1
        -sSTACK_SIZE=1MB
        -sEXPORTED_FUNCTIONS=_main,_matneo_save,_matneo_key,_matneo_command,_matneo_import,_matneo_install,_matneo_status,_matneo_applets,_matneo_ir_enable,_matneo_ir_receive,_matneo_usb_bridge_plug,_matneo_usb_bridge_info,_matneo_usb_bridge_control,_matneo_usb_bridge_out,_matneo_usb_bridge_in,_matneo_usb_bridge_unplug,_malloc,_free
        -sEXPORTED_RUNTIME_METHODS=callMain,FS,UTF8ToString,ccall,HEAPU8
    )
    set_target_properties(matneo PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${site_dir}" SUFFIX ".js")
    foreach(asset IN ITEMS index.html style.css app.js keyboard.js infrared.js usb.html neo-usb.js)
        configure_file("web/${asset}" "${site_dir}/${asset}" COPYONLY)
    endforeach()

    # The page for a real Neo over WebUSB (web/usb.html, docs/web-usb.md): the
    # protocol code of matneo-usb; the transfers are awaited through JSPI.
    set(webusb_exports neo_web_info neo_web_read_files neo_web_write_file neo_web_check_applet
        neo_web_install_applet neo_web_remove_applet neo_web_restart)
    list(TRANSFORM webusb_exports PREPEND "_" OUTPUT_VARIABLE webusb_exported)
    list(JOIN webusb_exported "," webusb_exported)
    list(JOIN webusb_exports "," webusb_jspi)
    add_executable(matneo-webusb src/webusb_main.cpp)
    target_link_libraries(matneo-webusb PRIVATE matneo_core)
    target_link_options(matneo-webusb PRIVATE
        -fwasm-exceptions
        -sJSPI
        "-sJSPI_EXPORTS=${webusb_jspi}"
        "-sEXPORTED_FUNCTIONS=${webusb_exported}"
        -sEXPORTED_RUNTIME_METHODS=FS,UTF8ToString,ccall
        -sALLOW_MEMORY_GROWTH=1
        -sENVIRONMENT=web,node
    )
    set_target_properties(matneo-webusb PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${site_dir}" SUFFIX ".js")


    # to WebAssembly, so ctest in the web build boots the real firmware.
    add_executable(matneo-check-node src/check_main.cpp)
    target_link_libraries(matneo-check-node PRIVATE matneo_core)
    target_compile_definitions(matneo-check-node PRIVATE MATNEO_DUMP_DIR="${MATNEO_DUMP_DIR}")
    target_link_options(matneo-check-node PRIVATE -fwasm-exceptions -sNODERAWFS=1 -sENVIRONMENT=node
                        -sALLOW_MEMORY_GROWTH=1 -sEXIT_RUNTIME=1 -sSTACK_SIZE=4MB)
    set_target_properties(matneo-check-node PROPERTIES SUFFIX ".js")
    # emsdk's own Node when it is not on PATH (cmake --preset web without emcmake).
    file(GLOB matneo_emsdk_node "$ENV{EMSDK}/node/*/bin")
    find_program(NODE_EXECUTABLE node HINTS ${matneo_emsdk_node})
    if(NODE_EXECUTABLE)
        enable_testing()
        add_test(NAME wasm_boot_alphaword COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_BINARY_DIR}/matneo-check-node.js"
            --seconds 16 --press 2:Y --press 3:Enter --type "12:hej matneo"
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/boot-alphaword.png")
        set_tests_properties(wasm_boot_alphaword PROPERTIES SKIP_RETURN_CODE 77)
        # The page in headless Chrome (test/web/page_test.mjs): only when the environment
        # at configure time has the browser (source /pis/tools/chrome/env.sh) and the dumps.
        if(DEFINED ENV{MATNEO_CHROME} AND MATNEO_DUMP_DIR)
            add_test(NAME web_page COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test/web/page_test.mjs"
                "${site_dir}" "${MATNEO_DUMP_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
            set_tests_properties(web_page PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180 ENVIRONMENT
                "MATNEO_CHROME=$ENV{MATNEO_CHROME};LD_LIBRARY_PATH=$ENV{LD_LIBRARY_PATH};NODE_PATH=$ENV{NODE_PATH};FONTCONFIG_FILE=$ENV{FONTCONFIG_FILE}")
            # Two tabs beam File 1 with Beamer over BroadcastChannel (test/web/infrared_page_test.mjs).
            add_test(NAME web_page_infrared COMMAND "${NODE_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/web/infrared_page_test.mjs"
                "${site_dir}" "${MATNEO_DUMP_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
            set_tests_properties(web_page_infrared PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240 ENVIRONMENT
                "MATNEO_CHROME=$ENV{MATNEO_CHROME};LD_LIBRARY_PATH=$ENV{LD_LIBRARY_PATH};NODE_PATH=$ENV{NODE_PATH};FONTCONFIG_FILE=$ENV{FONTCONFIG_FILE}")
            # The raw USB bridge with a fake navigator.usb in a second tab (test/web/usb_bridge_test.mjs).
            add_test(NAME web_usb_bridge COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test/web/usb_bridge_test.mjs"
                "${site_dir}" "${MATNEO_DUMP_DIR}")
            set_tests_properties(web_usb_bridge PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180 ENVIRONMENT
                "MATNEO_CHROME=$ENV{MATNEO_CHROME};LD_LIBRARY_PATH=$ENV{LD_LIBRARY_PATH};NODE_PATH=$ENV{NODE_PATH};FONTCONFIG_FILE=$ENV{FONTCONFIG_FILE}")
            # usb.html (WebUSB) against the emulated Neo in a second tab (test/web/usb_page_test.mjs).
            add_test(NAME web_usb_page COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test/web/usb_page_test.mjs"
                "${site_dir}" "${MATNEO_DUMP_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
            set_tests_properties(web_usb_page PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 ENVIRONMENT
                "MATNEO_CHROME=$ENV{MATNEO_CHROME};LD_LIBRARY_PATH=$ENV{LD_LIBRARY_PATH};NODE_PATH=$ENV{NODE_PATH};FONTCONFIG_FILE=$ENV{FONTCONFIG_FILE}")
        endif()
    endif()
endif()

# web/infrared.js between three fake tabs over Node's BroadcastChannel (both builds).
find_program(NODE_EXECUTABLE node)
if(BUILD_TESTING AND NODE_EXECUTABLE)
    add_test(NAME web_infrared COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test/web_infrared_test.js"
        "${CMAKE_CURRENT_SOURCE_DIR}/web/infrared.js")
endif()

# The native frontend (docs/frontends.md).
if(MATNEO_BUILD_GUI AND NOT EMSCRIPTEN)
    find_package(SDL2 REQUIRED)
    add_executable(matneo src/desktop_main.cpp src/ir_socket.cpp)
    target_link_libraries(matneo PRIVATE matneo_core SDL2::SDL2)
    target_compile_definitions(matneo PRIVATE MATNEO_DUMP_DIR="${MATNEO_DUMP_DIR}")
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(matneo PRIVATE -Wall -Wextra)
    endif()
    if(BUILD_TESTING)
        # Smoke test without a display: boots for 2 s (120 frames) and quits.
        # Skipped (exit code 77) without the dumps.
        add_test(NAME desktop_smoke COMMAND matneo --no-state --frames 120)
        set_tests_properties(desktop_smoke PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "SDL_VIDEODRIVER=dummy")
        # A misspelt key in the test script is reported at start-up.
        add_test(NAME desktop_unknown_key COMMAND matneo --no-state --frames 1 --press 1:Nonsense)
        set_tests_properties(desktop_unknown_key PROPERTIES PASS_REGULAR_EXPRESSION "unknown key 'Nonsense'"
            ENVIRONMENT "SDL_VIDEODRIVER=dummy")
        # USB from the frontend: Ctrl+Shift+U (Send capture), I (import), E (export).
        add_test(NAME desktop_usb COMMAND ${CMAKE_COMMAND} -DMATNEO=$<TARGET_FILE:matneo> -DDUMP=${MATNEO_DUMP_DIR}
            -DIMPORT=${CMAKE_CURRENT_SOURCE_DIR}/test/data/usb-import.txt -DOUT=${CMAKE_CURRENT_BINARY_DIR}/desktop-usb
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_desktop_usb.cmake)
        set_tests_properties(desktop_usb PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED")
        # A virtual USB printer (--printer) and the Print key: matneo-print-*.txt/.prn.
        add_test(NAME desktop_print COMMAND ${CMAKE_COMMAND} -DMATNEO=$<TARGET_FILE:matneo> -DDUMP=${MATNEO_DUMP_DIR}
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/desktop-print -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_desktop_print.cmake)
        set_tests_properties(desktop_print PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED")
    endif()
endif()

# SingleStepTests runner for the 68000 core (docs/cpu.md).
if(NOT EMSCRIPTEN)
    add_executable(matneo-dis src/dis_main.cpp)
    target_link_libraries(matneo-dis PRIVATE matneo_core)
    add_executable(matneo-cputest src/cputest_main.cpp src/singlestep.cpp)
    target_link_libraries(matneo-cputest PRIVATE matneo_core)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(matneo-cputest PRIVATE -Wall -Wextra)
    endif()
    if(BUILD_TESTING)
        # Skipped (exit code 77) when the test directory is missing.
        add_test(NAME cpu_singlestep COMMAND matneo-cputest "${MATNEO_CPU_TEST_DIR}"
            --expect "${CMAKE_CURRENT_SOURCE_DIR}/test/cpu_singlestep_expected.txt")
        set_tests_properties(cpu_singlestep PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

# SmartApplets built with the m68k gcc (docs/applet-sdk.md). The cross gcc is
# a host tool, so they are built in the web build too.
include(sdk/neo-applet.cmake)
matneo_add_applet(hello examples/hello/hello.c)
matneo_add_applet(editor applets/editor/editor_applet.c applets/editor/editor_core.c
    applets/editor/font_view.c applets/editor/keyboard_layout.c)
matneo_add_applet(irterm applets/irterm/irterm.c applets/irterm/received_text.c applets/irterm/ir_remote.c
    applets/editor/keyboard_layout.c)
matneo_add_applet(bounce examples/bounce/bounce.c)
if(MATNEO_APPLET_SDK)
    # Our own applets for users: OUTPUT/applets/*.os3kapp and applets.json (name,
    # ID, version, description from each image's header). The web site offers
    # them; natively they are ready to install on a real Neo (matneo-usb).
    set(shipped_applets editor irterm hello bounce)
    set(shipped_applet_files)
    foreach(name IN LISTS shipped_applets)
        list(APPEND shipped_applet_files "${CMAKE_CURRENT_BINARY_DIR}/${name}.os3kapp")
    endforeach()
    add_custom_command(OUTPUT "${MATNEO_OUTPUT_DIR}/applets/applets.json"
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tools/applet_index.py"
            --out "${MATNEO_OUTPUT_DIR}/applets" ${shipped_applet_files}
        DEPENDS ${shipped_applet_files} "${CMAKE_CURRENT_SOURCE_DIR}/tools/applet_index.py"
        COMMENT "Copying our applets to ${MATNEO_OUTPUT_DIR}/applets"
        VERBATIM)
    add_custom_target(shipped_applets ALL DEPENDS "${MATNEO_OUTPUT_DIR}/applets/applets.json")
endif()
if(NOT EMSCRIPTEN)
    matneo_add_applet(sdk_check test/applets/sdk_check.c)
    matneo_add_applet(editor_bench test/applets/editor_bench.c applets/editor/editor_core.c
        applets/editor/font_view.c)
    if(MATNEO_APPLET_SDK AND BUILD_TESTING)
        # The packer refuses pointers it cannot fix up (test/applets/bad_rodata.c).
        add_test(NAME applet_pack_rejects_rodata_pointer COMMAND ${CMAKE_COMMAND} -DGCC=${MATNEO_M68K_PREFIX}gcc
            -DPYTHON=${Python3_EXECUTABLE} -DSDK=${MATNEO_SDK_DIR}
            -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/test/applets/bad_rodata.c -DOUT=${CMAKE_CURRENT_BINARY_DIR}/bad-rodata
            "-DCFLAGS=${MATNEO_APPLET_CFLAGS}" -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_applet_pack_rejects.cmake)
    endif()
    if(MATNEO_APPLET_SDK AND TARGET matneo AND NOT EMSCRIPTEN)
        # The desktop frontend installs our own applets (over USB into a saved state).
        target_compile_definitions(matneo PRIVATE
            "MATNEO_OWN_APPLETS=\"${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp\",\"${CMAKE_CURRENT_BINARY_DIR}/irterm.os3kapp\"")
        add_dependencies(matneo editor_applet irterm_applet)
        if(BUILD_TESTING AND MATNEO_DUMP_DIR)
            # Our applets reach a saved state over the emulated USB cable (installed, updated, left alone).
            add_test(NAME desktop_applets COMMAND ${CMAKE_COMMAND} -DMATNEO=$<TARGET_FILE:matneo>
                -DDUMP=${MATNEO_DUMP_DIR} -DEDITOR=${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp
                -DIRTERM=${CMAKE_CURRENT_BINARY_DIR}/irterm.os3kapp -DOUT=${CMAKE_CURRENT_BINARY_DIR}/desktop-applets
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_desktop_applets.cmake)
            set_tests_properties(desktop_applets PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED")
        endif()
    endif()
    if(MATNEO_APPLET_SDK AND BUILD_TESTING)
        # Boots with hello.os3kapp in the flash, opens it from the applet menu
        # (sixth entry) and types three letters (skipped without the dumps).
        add_test(NAME applet_hello COMMAND matneo-check --seconds 19 --press 2:Y --press 3:Enter
            --press 13:Applets --press 14:Down --press 14.4:Down --press 14.8:Down --press 15.2:Down
            --press 15.6:Down --press 16.4:Enter --type 17.5:abc
            --applet "${CMAKE_CURRENT_BINARY_DIR}/hello.os3kapp"
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/applet-hello.png")
        set_tests_properties(applet_hello PROPERTIES SKIP_RETURN_CODE 77)
        # matneo Edit (docs/editor.md): types "smörgåsbord" with the Swedish
        # layout (; and [ are ö and å), Enter, "hej", Left, Cmd-L three times (Sv Dvorak, Svorak) to US, "[]".
        set(open_editor --press 2:Y --press 3:Enter --press 13:Applets --press 14:Down --press 14.4:Down
            --press 14.8:Down --press 15.2:Down --press 15.6:Down --press 16.4:Enter
            --applet "${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp")
        add_test(NAME applet_editor COMMAND matneo-check --seconds 24 ${open_editor}
            --type 17.5:sm --press "18:;" --type 18.25:rg --press "18.75:[" --type 19:sbord --press 20.25:Enter
            --type 20.5:Hej --press 21.25:Left --press 21.4:Command --press 21.42:L
            --press 21.58:Command --press 21.6:L --press 21.76:Command --press 21.78:L --press "22:[" --press "22.25:]"
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/editor-typing.png")
        # Esc leaves to the applet menu; opened again, the text is still there.
        add_test(NAME applet_editor_reopen COMMAND matneo-check --seconds 23 ${open_editor}
            --type 17.5:abc --press 19:Esc --press 20.5:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/editor-reopen.png")
        # Files: "ett" in File 1, F2, "tva" in File 2, Esc. The OS file table
        # (--files) must hold both texts in matneo Edit's folder; the state
        # (RAM and flash) is saved for the next test.
        add_test(NAME applet_editor_files COMMAND matneo-check --seconds 22 ${open_editor}
            --type 17.5:ett --press 18.5:F2 --type 19:tva --press 20:Esc --files
            --save-state "${CMAKE_CURRENT_BINARY_DIR}/editor-files.state")
        set_tests_properties(applet_editor_files PROPERTIES FIXTURES_SETUP editor_files
            PASS_REGULAR_EXPRESSION "matneo Edit:\n[^\n]*File 1 +3 bytes \"ett\"\n[^\n]*File 2 +3 bytes \"tva\"")
        # Reboot with that state, open the editor (it shows File 2, where it
        # was) and press F1: File 1 is read from the file system.
        add_test(NAME applet_editor_reboot COMMAND matneo-check --seconds 10
            --applet "${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp"
            --load-state "${CMAKE_CURRENT_BINARY_DIR}/editor-files.state"
            --press 4:Applets --press 5:Down --press 5.4:Down --press 5.8:Down --press 6.2:Down --press 6.6:Down
            --press 7.4:Enter --press 8.5:F1
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/editor-reboot.png")
        set_tests_properties(applet_editor_reboot PROPERTIES FIXTURES_REQUIRED editor_files)
        if(TARGET matneo-usb)
            # A file over 16 KiB (put over USB) is read only in matneo Edit and is not cut on save.
            add_test(NAME applet_editor_big_file COMMAND ${CMAKE_COMMAND} -DCHECK=$<TARGET_FILE:matneo-check>
                -DUSB=$<TARGET_FILE:matneo-usb> -DEDITOR=${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp
                -DOUT=${CMAKE_CURRENT_BINARY_DIR}/editor-big-file
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_editor_big_file.cmake)
            set_tests_properties(applet_editor_big_file PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED")
        endif()
        set_tests_properties(applet_editor applet_editor_reopen applet_editor_files applet_editor_reboot
            PROPERTIES SKIP_RETURN_CODE 77)
        # Applet install over USB into a running Neo with a saved file (the OS
        # programs its own flash); matneo Edit then shows in the Applets menu.
        add_test(NAME usb_install_applet COMMAND matneo-check --seconds 38 --press 2:Y --press 3:Enter
            --type "12:keep me" --usb-enumerate 16 --usb-install ${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp
            --usb-unplug --usb-expect-applet FF71 --usb-expect-file "keep me"
            --press 30:Applets --press 31:Down --press 32:Down --press 33:Down --press 34:Down --press 35:Down
            --press 36:Down --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/usb-install-menu.png")
        set_tests_properties(usb_install_applet PROPERTIES SKIP_RETURN_CODE 77)
        add_test(NAME usb_remove_applet COMMAND matneo-check --seconds 17 --press 2:Y --press 3:Enter
            --type "12:keep me" --usb-enumerate 16 --usb-install ${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp
            --usb-remove 0xFF71 --usb-expect-no-applet FF71 --usb-expect-file "keep me")
        set_tests_properties(usb_remove_applet PROPERTIES SKIP_RETURN_CODE 77)
        # Printing (docs/usb.md): the Print key (F9) drives the ISP1763A host controller, its
        # internal hub and a virtual USB printer; the PCL text arrives line by line.
        add_test(NAME usb_print COMMAND matneo-check --seconds 28 --press 2:Y --press 3:Enter
            --type "12:first line" --press 15.2:Enter --type "15.5:second line" --press 20:F9
            --printer ${CMAKE_CURRENT_BINARY_DIR}/usb-print.prn)
        set_tests_properties(usb_print PROPERTIES SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "printer: configured, [0-9]+ bytes; text:\nfirst line\nsecond line\n")
        # Without a printer, Print finds only the internal hub and returns to AlphaWord.
        add_test(NAME usb_print_no_printer COMMAND matneo-check --seconds 24 --press 2:Y --press 3:Enter
            --type 12:hello --press 13.5:F9
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/print-no-printer.png")
        set_tests_properties(usb_print_no_printer PROPERTIES SKIP_RETURN_CODE 77)
        if(TARGET matneo-usb)
            # matneo-usb's commands against the emulated Neo (--emulated: the same code as
            # for a real Neo, minus usbfs). States carry the results from test to test.
            set(usb_tool_dir ${CMAKE_CURRENT_BINARY_DIR}/usb-tool)
            set(usb_tool $<TARGET_FILE:matneo-usb>)
            file(MAKE_DIRECTORY ${usb_tool_dir})
            add_test(NAME usb_tool_info COMMAND ${usb_tool} --emulated info)
            set_tests_properties(usb_tool_info PROPERTIES PASS_REGULAR_EXPRESSION "A000  AlphaWordPlus UK 3.1")
            add_test(NAME usb_tool_put_needs_yes COMMAND ${usb_tool} --emulated put 1
                ${CMAKE_CURRENT_SOURCE_DIR}/test/data/usb-import.txt)
            set_tests_properties(usb_tool_put_needs_yes PROPERTIES PASS_REGULAR_EXPRESSION "nothing written; add --yes")
            add_test(NAME usb_tool_put COMMAND ${usb_tool} --emulated --save-state ${usb_tool_dir}/put.state
                put 1 ${CMAKE_CURRENT_SOURCE_DIR}/test/data/usb-import.txt --yes)
            set_tests_properties(usb_tool_put PROPERTIES PASS_REGULAR_EXPRESSION "file 1 written and verified"
                FIXTURES_SETUP usb_tool_put)
            add_test(NAME usb_tool_get COMMAND ${usb_tool} --emulated-state ${usb_tool_dir}/put.state get 1)
            add_test(NAME usb_tool_get_all COMMAND ${usb_tool} --emulated-state ${usb_tool_dir}/put.state
                get-all ${usb_tool_dir}/all)
            add_test(NAME usb_tool_files COMMAND ${usb_tool} --emulated-state ${usb_tool_dir}/put.state files)
            set_tests_properties(usb_tool_get PROPERTIES PASS_REGULAR_EXPRESSION "Hello from the PC")
            set_tests_properties(usb_tool_get_all PROPERTIES PASS_REGULAR_EXPRESSION "alphaword-1-File 1.txt: 38 bytes")
            set_tests_properties(usb_tool_files PROPERTIES PASS_REGULAR_EXPRESSION "1  File 1 .*key File 1")
            set_tests_properties(usb_tool_get usb_tool_get_all usb_tool_files PROPERTIES FIXTURES_REQUIRED usb_tool_put)
            add_test(NAME usb_tool_install COMMAND ${usb_tool} --emulated --save-state ${usb_tool_dir}/installed.state
                install ${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp --yes)
            set_tests_properties(usb_tool_install PROPERTIES PASS_REGULAR_EXPRESSION "installed matneo Edit 0.1"
                FIXTURES_SETUP usb_tool_installed)
            add_test(NAME usb_tool_install_twice COMMAND ${usb_tool} --emulated-state ${usb_tool_dir}/installed.state
                install ${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp --yes)
            add_test(NAME usb_tool_install_replace COMMAND ${usb_tool} --emulated-state ${usb_tool_dir}/installed.state
                install ${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp --yes --replace)
            add_test(NAME usb_tool_remove COMMAND ${usb_tool} --emulated-state ${usb_tool_dir}/installed.state
                remove FF71 --yes)
            set_tests_properties(usb_tool_install_twice PROPERTIES PASS_REGULAR_EXPRESSION "is already installed")
            set_tests_properties(usb_tool_install_replace PROPERTIES PASS_REGULAR_EXPRESSION "replaced matneo Edit 0.1")
            set_tests_properties(usb_tool_remove PROPERTIES PASS_REGULAR_EXPRESSION "removed matneo Edit")
            set_tests_properties(usb_tool_install_twice usb_tool_install_replace usb_tool_remove
                PROPERTIES FIXTURES_REQUIRED usb_tool_installed)
            add_test(NAME usb_tool_install_bad COMMAND ${usb_tool} --emulated
                install ${CMAKE_CURRENT_SOURCE_DIR}/test/data/usb-import.txt --yes)
            set_tests_properties(usb_tool_install_bad PROPERTIES PASS_REGULAR_EXPRESSION "not a SmartApplet.*nothing sent")
            add_test(NAME usb_tool_keyboard COMMAND ${usb_tool} --emulated keyboard)
            set_tests_properties(usb_tool_keyboard PROPERTIES PASS_REGULAR_EXPRESSION "returns to keyboard mode")
            set_tests_properties(usb_tool_info usb_tool_put_needs_yes usb_tool_put usb_tool_get usb_tool_get_all
                usb_tool_files usb_tool_install usb_tool_install_twice usb_tool_install_replace usb_tool_remove
                usb_tool_install_bad usb_tool_keyboard PROPERTIES SKIP_RETURN_CODE 77)
        endif()
        # Find (F11): "ett tva ett", Home, Find "ett", Enter twice: the second
        # "ett" is selected (inverted).
        add_test(NAME applet_editor_find COMMAND matneo-check --seconds 25 ${open_editor}
            --type "17.5:ett tva ett" --press 21:Home --press 21.5:F11 --type 22:ett --press 23:Enter --press 23.5:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/editor-find.png")
        # The OS clipboard: "abc" copied in AlphaWord (Shift+Left x3, Cmd-C)
        # is pasted after an "x" in matneo Edit (Cmd-V).
        add_test(NAME applet_editor_clipboard COMMAND matneo-check --seconds 22 --press 2:Y --press 3:Enter
            --type 12:abc --hold "13:1.2:Left Shift" --press 13.1:Left --press 13.4:Left --press 13.7:Left
            --hold 14.5:0.3:Command --press 14.55:C --press 15.5:Applets --press 16.5:Down --press 16.9:Down
            --press 17.3:Down --press 17.7:Down --press 18.1:Down --press 18.9:Enter --press 20:X
            --hold 20.5:0.3:Command --press 20.55:V --applet "${CMAKE_CURRENT_BINARY_DIR}/editor.os3kapp"
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/editor-clipboard.png")
        # Cmd-V with an empty clipboard keeps the selection ("abc" stays selected).
        add_test(NAME applet_editor_paste_empty COMMAND matneo-check --seconds 22 ${open_editor}
            --type 17.5:abc --hold "18.5:1.2:Left Shift" --press 18.6:Left --press 18.9:Left --press 19.2:Left
            --hold 20.5:0.3:Command --press 20.55:V
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/editor-paste-empty.png")
        set_tests_properties(applet_editor_find applet_editor_clipboard applet_editor_paste_empty
            PROPERTIES SKIP_RETURN_CODE 77)
        # Bounce (examples/bounce): Right held for 0.2 s right after the start
        # moves the paddle under the first ball: "caught 1".
        add_test(NAME applet_bounce COMMAND matneo-check --seconds 17.5 --press 2:Y --press 3:Enter
            --press 13:Applets --press 14:Down --press 14.4:Down --press 14.8:Down --press 15.2:Down
            --press 15.6:Down --press 16.4:Enter --applet "${CMAKE_CURRENT_BINARY_DIR}/bounce.os3kapp"
            --hold 16.7:0.2:Right --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/bounce.png")
        # SDK services (test/applets/sdk_check.c) at 3.8 V with Left held: battery,
        # auto power-off, SleepCentiseconds against the millisecond tick, file
        # space, DrawBitmap/RasterOp, IsMatrixKeyDown.
        add_test(NAME applet_sdk_check COMMAND matneo-check --seconds 19 --press 2:Y --press 3:Enter
            --press 13:Applets --press 14:Down --press 14.4:Down --press 14.8:Down --press 15.2:Down
            --press 15.6:Down --press 16.4:Enter --battery 3800 --applet "${CMAKE_CURRENT_BINARY_DIR}/sdk_check.os3kapp"
            --hold 18:0.4:Left --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/sdk-check.png")
        # Without RasterOp (slot 19 emptied as in Neo OS 3.01, docs/real-neo.md): the
        # editor underlines its selection, Bounce draws the same frame with DrawBitmap.
        set(no_raster_op --flash-patch 44F0DE:00000000)
        add_test(NAME applet_editor_select_no_rasterop COMMAND matneo-check --seconds 22 ${open_editor}
            --type 17.5:abcdef --hold "19.5:1.2:Left Shift" --press 19.6:Left --press 19.9:Left --press 20.2:Left
            ${no_raster_op} --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/editor-select-no-rasterop.png")
        # The System font (Cmd-F five times: Small, Medium, Large, Very Large, Extra Large, System)
        # without RasterOp: the old OS text path, selection underlined; typing hid the status row.
        set(editor_font_keys --hold 17.5:2.6:Command --press 17.6:F --press 18:F --press 18.4:F --press 18.8:F
            --press 19.2:F)
        add_test(NAME applet_editor_system_font COMMAND matneo-check --seconds 25 ${open_editor} ${editor_font_keys}
            --type 20.5:abcdef --hold "23:1.2:Left Shift" --press 23.1:Left --press 23.4:Left --press 23.7:Left
            ${no_raster_op} --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/editor-system-font.png")
        set_tests_properties(applet_editor_system_font PROPERTIES SKIP_RETURN_CODE 77)
        if(EXISTS "${MATNEO_DUMP_DIR}/extra-fonts/NeoFontNano.OS3KApp")
            # A font applet installed next to the editor (Nano, 8 pixels, after the five stock
            # fonts), Cmd-S pins the status row, then a text that wraps by pixel width.
            add_test(NAME applet_editor_font_applet COMMAND matneo-check --seconds 38 ${open_editor}
                --applet "${MATNEO_DUMP_DIR}/extra-fonts/NeoFontNano.OS3KApp" ${editor_font_keys}
                --hold 20.5:0.3:Command --press 20.55:S
                --type "21:the quick brown fox jumps over the lazy dog and then a smorgasbord"
                --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/editor-font-applet.png")
            set_tests_properties(applet_editor_font_applet PROPERTIES SKIP_RETURN_CODE 77)
        endif()
        add_test(NAME applet_bounce_no_rasterop COMMAND matneo-check --seconds 17.5 --press 2:Y --press 3:Enter
            --press 13:Applets --press 14:Down --press 14.4:Down --press 14.8:Down --press 15.2:Down
            --press 15.6:Down --press 16.4:Enter --applet "${CMAKE_CURRENT_BINARY_DIR}/bounce.os3kapp"
            --hold 16.7:0.2:Right ${no_raster_op} --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/bounce.png")
        set_tests_properties(applet_bounce applet_sdk_check applet_editor_select_no_rasterop applet_bounce_no_rasterop
            PROPERTIES SKIP_RETURN_CODE 77)
        # Send with the computer's layout (docs/editor.md): "smörgås @ 1+1=2"
        # typed with the Neo's Swedish layout, the USB cable in, Send. A
        # Swedish PC (decoded by tools/hid_decode.py) gets the same text...
        add_test(NAME applet_editor_send_swedish COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/hid_decode.py" --layout swedish --expect "smörgås @ 1+1=2"
            -- $<TARGET_FILE:matneo-check> --seconds 34 ${open_editor} --type 17.5:sm --press "18:;" --press 18.25:R --press 18.5:G
            --press "18.75:[" --press 19:S --press 19.25:Space --hold 19.5:0.3:Option --press 19.55:2
            --press 20:Space --press 20.25:1 --press 20.5:- --press 20.75:1 --hold "21:0.3:Left Shift"
            --press 21.05:0 --press 21.5:2 --usb-enumerate 23 --usb-keyboard 10
            --press 29:Send --usb-verbose)
        # ...and after Cmd-K a US PC gets what a US layout can type.
        add_test(NAME applet_editor_send_us COMMAND matneo-check --seconds 34 ${open_editor} --type 17.5:sm --press "18:;" --press 18.25:R --press 18.5:G
            --press "18.75:[" --press 19:S --press 19.25:Space --hold 19.5:0.3:Option --press 19.55:2
            --press 20:Space --press 20.25:1 --press 20.5:- --press 20.75:1 --hold "21:0.3:Left Shift"
            --press 21.05:0 --press 21.5:2 --usb-enumerate 23 --usb-keyboard 10
            --hold 27:0.9:Command --press 27.05:K --press 27.35:K --press 27.65:K --press 29:Send
            --usb-expect-file "smrgs @ 1+1=2")
        # Swedish Dvorak (docs/swedish.md): Cmd-L once, "Öl och ägg på ön." typed by
        # key position (Shift-E = Ö, W = ä, R/Q = p å, E = ö, Z = .), Cmd-K once (PC
        # layout Swedish Dvorak), Send: a Swedish Dvorak PC gets the same text.
        add_test(NAME applet_editor_dvorak COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/hid_decode.py" --layout swedish-dvorak --expect "Öl och ägg på ön."
            -- $<TARGET_FILE:matneo-check> --seconds 34 ${open_editor} --press 17.5:Command --press 17.52:L
            --hold "18.2:0.3:Left Shift" --press 18.25:E --press 18.65:P --press 18.9:Space --press 19.15:S
            --press 19.4:I --press 19.65:J --press 19.9:Space --press 20.15:W --press 20.4:U --press 20.65:U
            --press 20.9:Space --press 21.15:R --press 21.4:Q --press 21.65:Space --press 21.9:E --press 22.15:L
            --press 22.4:Z --hold 23:0.3:Command --press 23.05:K --usb-enumerate 24 --usb-keyboard 9 --press 29:Send
            --usb-verbose --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/editor-dvorak.png")
        set_tests_properties(applet_editor_send_swedish applet_editor_send_us applet_editor_dvorak
            PROPERTIES SKIP_RETURN_CODE 77)
        # IR Terminal (docs/ir-terminal.md) on two Neos facing each other
        # (--ir-peer); both open it from the applet menu.
        # Remote mode (docs/ir-hardware.md): Cmd-R, "04 08" Enter, then Enter for the repeat code;
        # --ir-nec decodes the UART 2 byte timeline back into NEC frames.
        add_test(NAME applet_irterm_remote COMMAND matneo-check --seconds 22
            --applet "${CMAKE_CURRENT_BINARY_DIR}/irterm.os3kapp" --press 2:Y --press 3:Enter --press 13:Applets
            --press 14:Down --press 14.4:Down --press 14.8:Down --press 15.2:Down --press 15.6:Down --press 16.4:Enter
            --hold 17.5:0.3:Command --press 17.6:R --type "18.2:04 08" --press 20:Enter --press 21:Enter --ir-nec)
        set_tests_properties(applet_irterm_remote PROPERTIES SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "ir: carrier 38\\.4 kHz\nir: NEC address 04 command 08\nir: NEC repeat")
        set(open_irterm --ir-peer --applet "${CMAKE_CURRENT_BINARY_DIR}/irterm.os3kapp"
            --press 2:Y --press 3:Enter --press 13:Applets --press 14:Down --press 14.4:Down
            --press 14.8:Down --press 15.2:Down --press 15.6:Down --press 16.4:Enter
            --peer-press 2:Y --peer-press 3:Enter --peer-press 13:Applets --peer-press 14:Down --peer-press 14.4:Down
            --peer-press 14.8:Down --peer-press 15.2:Down --peer-press 15.6:Down --peer-press 16.4:Enter)
        # A types "hej" and Enter at 9600 baud; B shows the line.
        add_test(NAME applet_irterm COMMAND matneo-check --seconds 21 ${open_irterm}
            --type 17.5:hej --press 18.5:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/irterm-send.png"
            --peer-expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/irterm-receive.png")
        # Both switch to 115200 baud (Cmd-B four times); A sends the hex line
        # "c0ffee" (Cmd-X), B shows hex (Cmd-H): C0 FF EE.
        add_test(NAME applet_irterm_hex COMMAND matneo-check --seconds 22 ${open_irterm}
            --press 17:Command --press 17.02:B --press 17.3:Command --press 17.32:B
            --press 17.6:Command --press 17.62:B --press 17.9:Command --press 17.92:B --press 18.2:Command --press 18.22:X
            --peer-press 17:Command --peer-press 17.02:B --peer-press 17.3:Command --peer-press 17.32:B
            --peer-press 17.6:Command --peer-press 17.62:B --peer-press 17.9:Command --peer-press 17.92:B
            --peer-press 18.2:Command --peer-press 18.22:H
            --type 18.5:c0ffee --press 20.2:Enter
            --expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/irterm-hex-send.png"
            --peer-expect-screen "${CMAKE_CURRENT_SOURCE_DIR}/test/expected/irterm-hex-receive.png")
        set_tests_properties(applet_irterm applet_irterm_hex PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

# The native programs go to MATNEO_OUTPUT_DIR (build/ by default); the test
# programs stay in the binary directory.
if(NOT EMSCRIPTEN)
    foreach(program IN ITEMS matneo matneo-check matneo-usb matneo-dis matneo-cputest)
        if(TARGET ${program})
            set_target_properties(${program} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${MATNEO_OUTPUT_DIR}")
        endif()
    endforeach()
endif()

# Debian packages (docs/packaging.md): `cmake --build --preset native --target debs`.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT EMSCRIPTEN)
    include(cmake/packaging.cmake)
endif()
