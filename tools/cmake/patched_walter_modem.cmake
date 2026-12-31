# The modem library's one patched file, in the firmware build (task p26-01; docs/upstream.md, *The
# modem library, and the one patch on it*). Included by the top-level CMakeLists.txt after
# project(), when every component - the managed ones among them - has its target.
#
# `dptechnics/walter-modem` is fetched by the component manager into managed_components/ and is
# never edited there: the manager hashes that directory and so does tools/modem_patch.py. What
# this file does instead is small and all of it is here:
#
#   1. tools/modem_patch.py writes `<build>/walter-modem-patched/WalterModem.cpp`: the library's
#      `src/WalterModem.cpp` with components/modem/patches/walter-modem-<version>/*.patch applied,
#      refused unless the library's file is the one the patch was made against and the result is
#      the one the PIN names. At configure time, so that the file is there before anything is
#      generated, and written only when its bytes change, so that a reconfigure compiles nothing.
#   2. in the library's own target, that one source is exchanged for the patched file. Nothing
#      else of the target moves: its other six sources, its include directories, its requirements
#      and its flags (the library's own `-Wno-error`) are the component's.
#
# A library whose target has no `src/WalterModem.cpp`, or has it twice, stops the configure: the
# patch would then be in no build, and tools/verify.sh's build step (modem_patch.py built) holds
# the same from the other side, out of compile_commands.json.
#
# The day the pin moves to a library that has mended its parser, the include of this file goes
# with the patch directory.
set(_walter_modem dptechnics__walter-modem)
set(_walter_modem_dir ${CMAKE_SOURCE_DIR}/managed_components/${_walter_modem})
set(_walter_modem_patched ${CMAKE_BINARY_DIR}/walter-modem-patched/WalterModem.cpp)
idf_build_get_property(_python PYTHON)

execute_process(
  COMMAND ${_python} ${CMAKE_SOURCE_DIR}/tools/modem_patch.py apply
          --library ${_walter_modem_dir} --out ${_walter_modem_patched}
  RESULT_VARIABLE _walter_modem_result
  OUTPUT_VARIABLE _walter_modem_said
  ERROR_VARIABLE _walter_modem_said
  OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT _walter_modem_result EQUAL 0)
  message(FATAL_ERROR
    "the modem library could not be patched (tools/modem_patch.py apply):\n${_walter_modem_said}\n"
    "The firmware is not built from a library other than the pinned one with its one patch; "
    "`python tools/modem_patch.py check` says what differs.")
endif()

idf_component_get_property(_walter_modem_lib ${_walter_modem} COMPONENT_LIB)
get_target_property(_walter_modem_sources ${_walter_modem_lib} SOURCES)
set(_walter_modem_kept "")
set(_walter_modem_exchanged 0)
foreach(_source IN LISTS _walter_modem_sources)
  get_filename_component(_absolute ${_source} ABSOLUTE BASE_DIR ${_walter_modem_dir})
  if(_absolute STREQUAL "${_walter_modem_dir}/src/WalterModem.cpp")
    list(APPEND _walter_modem_kept ${_walter_modem_patched})
    math(EXPR _walter_modem_exchanged "${_walter_modem_exchanged} + 1")
  else()
    list(APPEND _walter_modem_kept ${_source})
  endif()
endforeach()
if(NOT _walter_modem_exchanged EQUAL 1)
  message(FATAL_ERROR
    "the modem library's target has src/WalterModem.cpp ${_walter_modem_exchanged} times among "
    "[${_walter_modem_sources}]; the patch of task p26-01 is for the one file of that name.")
endif()
set_property(TARGET ${_walter_modem_lib} PROPERTY SOURCES ${_walter_modem_kept})

# A change to the patch, its PIN, the tool or the library's file is a new configure, and so a new
# patched file.
file(GLOB _walter_modem_patch_files ${CMAKE_SOURCE_DIR}/components/modem/patches/*/*)
set_property(DIRECTORY ${CMAKE_SOURCE_DIR} APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${CMAKE_SOURCE_DIR}/tools/modem_patch.py ${_walter_modem_dir}/src/WalterModem.cpp
  ${_walter_modem_patch_files})

message(STATUS "walter-modem: ${_walter_modem_said}")
message(STATUS "walter-modem: src/WalterModem.cpp of ${_walter_modem} is compiled from ${_walter_modem_patched}")
