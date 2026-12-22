# Imports the host built `shermes` and `hermesc` binaries into the OpenHarmony cross
# build.
#
# Hermes compiles its own internal JavaScript into a static unit while it is being
# built. That step needs a `shermes` binary that runs on the *build machine*, so a
# cross build has to import the host build's binaries instead of building them for the
# target. `NITRO_UI_HERMES_HOST_COMPILERS` points at the host build directory.

if(NOT DEFINED NITRO_UI_HERMES_HOST_COMPILERS OR NITRO_UI_HERMES_HOST_COMPILERS STREQUAL "")
  message(FATAL_ERROR
    "NITRO_UI_HERMES_HOST_COMPILERS must point at the host build directory that "
    "contains bin/shermes and bin/hermesc.")
endif()

set(NITRO_UI_HOST_SHERMES "${NITRO_UI_HERMES_HOST_COMPILERS}/bin/shermes")
set(NITRO_UI_HOST_HERMESC "${NITRO_UI_HERMES_HOST_COMPILERS}/bin/hermesc")

foreach(binary "${NITRO_UI_HOST_SHERMES}" "${NITRO_UI_HOST_HERMESC}")
  if(NOT EXISTS "${binary}")
    message(FATAL_ERROR "Missing host compiler '${binary}'. Run 'build-ohos.sh host' first.")
  endif()
endforeach()

add_executable(imported-hermesc IMPORTED)
set_target_properties(imported-hermesc PROPERTIES IMPORTED_LOCATION "${NITRO_UI_HOST_HERMESC}")
add_executable(imported-shermes IMPORTED)
set_target_properties(imported-shermes PROPERTIES IMPORTED_LOCATION "${NITRO_UI_HOST_SHERMES}")
