# Copies the .deb files CPack wrote to FROM into TO (used by the `debs` target).
# Earlier versions of our packages go first, so ./matneo-usb_*.deb names one file.
file(GLOB debs "${FROM}/*.deb")
file(GLOB old "${TO}/matneo_*.deb" "${TO}/matneo-usb_*.deb")
if(old)
    file(REMOVE ${old})
endif()
file(MAKE_DIRECTORY "${TO}")
foreach(deb IN LISTS debs)
    file(COPY "${deb}" DESTINATION "${TO}")
    get_filename_component(name "${deb}" NAME)
    message(STATUS "${TO}/${name}")
endforeach()
