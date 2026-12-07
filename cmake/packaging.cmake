# Debian packages with CPack (docs/packaging.md):
#   matneo-usb  matneo-usb, the udev rule, our applets
#   matneo      the SDL emulator, matneo-check, matneo-dis
# `cmake --build --preset native --target debs` writes them to OUTPUT/packages
# (build/packages). The firmware is never packaged.

include(GNUInstallDirs)

# Version: project(VERSION), plus the commit when this is a git checkout.
set(MATNEO_PACKAGE_VERSION "${PROJECT_VERSION}")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-list --count HEAD WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        OUTPUT_VARIABLE git_count OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE git_count_result)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        OUTPUT_VARIABLE git_hash OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE git_hash_result)
    if(git_count_result EQUAL 0 AND git_hash_result EQUAL 0)
        set(MATNEO_PACKAGE_VERSION "${PROJECT_VERSION}+git${git_count}.${git_hash}")
    endif()
endif()
set(MATNEO_VERSION "${MATNEO_PACKAGE_VERSION}")

# Man pages, gzipped as Debian wants them.
set(man_dir "${CMAKE_CURRENT_BINARY_DIR}/man")
find_program(GZIP_EXECUTABLE gzip)
foreach(page IN ITEMS matneo-usb matneo)
    configure_file("${PROJECT_SOURCE_DIR}/packaging/${page}.1" "${man_dir}/${page}.1" @ONLY)
    if(GZIP_EXECUTABLE)
        execute_process(COMMAND "${GZIP_EXECUTABLE}" -9nf "${man_dir}/${page}.1")
        set(man_${page} "${man_dir}/${page}.1.gz")
    else()
        set(man_${page} "${man_dir}/${page}.1")
    endif()
endforeach()

# ---- matneo-usb ----
if(TARGET matneo-usb)
    install(TARGETS matneo-usb RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT usb)
    install(FILES "${PROJECT_SOURCE_DIR}/packaging/50-alphasmart.rules" DESTINATION lib/udev/rules.d COMPONENT usb)
    install(FILES "${man_matneo-usb}" DESTINATION ${CMAKE_INSTALL_MANDIR}/man1 COMPONENT usb)
    install(FILES "${PROJECT_SOURCE_DIR}/packaging/copyright" DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/matneo-usb
        COMPONENT usb)
    if(MATNEO_APPLET_SDK)
        set(applet_files "${MATNEO_OUTPUT_DIR}/applets/applets.json")
        foreach(name IN LISTS shipped_applets)
            list(APPEND applet_files "${MATNEO_OUTPUT_DIR}/applets/${name}.os3kapp")
        endforeach()
        install(FILES ${applet_files} DESTINATION ${CMAKE_INSTALL_DATADIR}/matneo/applets COMPONENT usb)
    endif()
endif()

# ---- matneo (the emulator) ----
if(TARGET matneo)
    install(TARGETS matneo matneo-check matneo-dis RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT emulator)
    install(FILES "${PROJECT_SOURCE_DIR}/packaging/matneo.desktop" DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
        COMPONENT emulator)
    install(FILES "${PROJECT_SOURCE_DIR}/packaging/matneo.svg"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps COMPONENT emulator)
    install(FILES "${man_matneo}" DESTINATION ${CMAKE_INSTALL_MANDIR}/man1 COMPONENT emulator)
    install(FILES "${PROJECT_SOURCE_DIR}/packaging/copyright" DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/matneo
        COMPONENT emulator)
endif()

set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME matneo)
set(CPACK_PACKAGE_VENDOR "Mattias Lasersköld")
set(CPACK_PACKAGE_CONTACT "Mattias Lasersköld <mattias.l.sk@gmail.com>")
set(CPACK_PACKAGE_VERSION "${MATNEO_PACKAGE_VERSION}")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_GROUPING IGNORE)
set(CPACK_COMPONENTS_ALL)
if(TARGET matneo-usb)
    list(APPEND CPACK_COMPONENTS_ALL usb)
endif()
if(TARGET matneo)
    list(APPEND CPACK_COMPONENTS_ALL emulator)
endif()
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Mattias Lasersköld <mattias.l.sk@gmail.com>")
set(CPACK_DEBIAN_PACKAGE_SECTION utils)
set(CPACK_DEBIAN_PACKAGE_PRIORITY optional)
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)
# Depends from the programs' shared libraries (dpkg-shlibdeps; CPack also needs `file`).
# Without them, fixed ones from the symbol versions the programs use: glibc 2.34,
# GLIBCXX_3.4.29 (GCC 11).
find_program(DPKG_SHLIBDEPS_EXECUTABLE dpkg-shlibdeps)
find_program(FILE_EXECUTABLE file)
if(DPKG_SHLIBDEPS_EXECUTABLE AND FILE_EXECUTABLE)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
else()
    message(STATUS "Debian packages: no dpkg-shlibdeps or file; fixed Depends")
    set(CPACK_DEBIAN_USB_PACKAGE_DEPENDS "libc6 (>= 2.34), libstdc++6 (>= 11), libgcc-s1 (>= 3.0)")
    set(CPACK_DEBIAN_EMULATOR_PACKAGE_DEPENDS
        "libc6 (>= 2.34), libstdc++6 (>= 11), libgcc-s1 (>= 3.0), libsdl2-2.0-0 (>= 2.0.12)")
endif()

set(CPACK_DEBIAN_USB_PACKAGE_NAME matneo-usb)
set(CPACK_DEBIAN_USB_PACKAGE_SECTION utils)
set(CPACK_DEBIAN_USB_DESCRIPTION "Move files and applets between an AlphaSmart Neo and Linux
matneo-usb talks to a real AlphaSmart Neo over USB in direct mode, as NEO
Manager does: list and read every AlphaWord file as UTF-8 text, replace a file,
install and remove SmartApplets. The keyboard layout does not matter.

Also contains the udev rule that gives the logged-in user access to the Neo,
and the SmartApplets of the matneo project (matneo Edit, IR Terminal, examples)
in /usr/share/matneo/applets.")
set(CPACK_DEBIAN_USB_PACKAGE_CONTROL_EXTRA
    "${PROJECT_SOURCE_DIR}/packaging/matneo-usb.postinst" "${PROJECT_SOURCE_DIR}/packaging/matneo-usb.postrm")

set(CPACK_DEBIAN_EMULATOR_PACKAGE_NAME matneo)
set(CPACK_DEBIAN_EMULATOR_PACKAGE_SECTION otherosfs)
set(CPACK_DEBIAN_EMULATOR_PACKAGE_RECOMMENDS matneo-usb)
set(CPACK_DEBIAN_EMULATOR_DESCRIPTION "AlphaSmart Neo emulator
matneo emulates the AlphaSmart Neo laptop keyboard (DragonBall VZ, 68000,
monochrome LCD, USB, infrared) and runs the Neo's own firmware, which is not
included: copy it from NEO Manager into ~/.local/share/matneo/firmware.

Also contains matneo-check (headless runs, screenshots, traces) and matneo-dis
(68000 disassembler).")
# matneo installs our applets from /usr/share/matneo/applets, which matneo-usb ships.

include(CPack)

# The packages, built and copied to OUTPUT/packages (CPack's work files stay in the binary dir).
add_custom_target(debs
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_BINARY_DIR}/packages"
    COMMAND "${CMAKE_CPACK_COMMAND}" --config "${CMAKE_BINARY_DIR}/CPackConfig.cmake" -B "${CMAKE_BINARY_DIR}/packages"
    COMMAND "${CMAKE_COMMAND}" -DFROM=${CMAKE_BINARY_DIR}/packages -DTO=${MATNEO_OUTPUT_DIR}/packages
        -P "${PROJECT_SOURCE_DIR}/cmake/copy_debs.cmake"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    COMMENT "Building the Debian packages"
    VERBATIM)
foreach(target IN ITEMS matneo matneo-check matneo-dis matneo-usb shipped_applets)
    if(TARGET ${target})
        add_dependencies(debs ${target})
    endif()
endforeach()

if(BUILD_TESTING)
    add_test(NAME packaging_udev_rule COMMAND "${CMAKE_COMMAND}" -DRULES=${PROJECT_SOURCE_DIR}/packaging/50-alphasmart.rules
        -DSCRIPT=${PROJECT_SOURCE_DIR}/tools/install_udev_rule.sh -P "${PROJECT_SOURCE_DIR}/cmake/check_udev_rule.cmake")
endif()
