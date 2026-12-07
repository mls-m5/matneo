# Copies the .deb files CPack wrote to FROM into TO (used by the `debs` target).
file(GLOB debs "${FROM}/*.deb")
file(MAKE_DIRECTORY "${TO}")
foreach(deb IN LISTS debs)
    file(COPY "${deb}" DESTINATION "${TO}")
    get_filename_component(name "${deb}" NAME)
    message(STATUS "${TO}/${name}")
endforeach()
