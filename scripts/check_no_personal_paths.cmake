# Guard for Spec 008 task 1.3: the repository must carry no developer-specific
# absolute path. Those paths only ever worked on one machine, and a stale one
# silently shadows a correct lookup (Studio would copy an SDL3.dll from a path
# that does not exist anywhere else).
#
# Run standalone with:
#   cmake -DDRAGON_REPO_ROOT=<repo> -P scripts/check_no_personal_paths.cmake
# It is also registered as the CTest `no_personal_paths`.
#
# Replacements: DRAGON_TOOLCHAIN_DIR / DRAGON_SDL3_DIR, PATH lookup, or a path
# resolved relative to the repository (see studio/src/pipeline.cpp,
# studio/src/packager.cpp, run-studio.bat).

cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED DRAGON_REPO_ROOT)
  get_filename_component(DRAGON_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

# Patterns that must not appear in the repository's own sources and scripts.
# Written split so this file does not match itself.
set(_forbidden
  "C:[\\\\]+Users[\\\\]+devel"       # hardcoded Windows home of one machine
  "anime-games-launcher"             # personal Wine/Proton prefix
  "xodus-nexus"                      # personal Wine/Proton prefix
  "SDL3-3[.]4[.]20"                  # version-pinned SDL3 install directory
)

set(_globs
  "${DRAGON_REPO_ROOT}/*.bat"
  "${DRAGON_REPO_ROOT}/*/*.cpp" "${DRAGON_REPO_ROOT}/*/*/*.cpp" "${DRAGON_REPO_ROOT}/*/*/*/*.cpp"
  "${DRAGON_REPO_ROOT}/*/*.h"   "${DRAGON_REPO_ROOT}/*/*/*.h"   "${DRAGON_REPO_ROOT}/*/*/*/*.h"
  "${DRAGON_REPO_ROOT}/*/*.c"   "${DRAGON_REPO_ROOT}/*/*/*.c"   "${DRAGON_REPO_ROOT}/*/*/*/*.c"
  "${DRAGON_REPO_ROOT}/scripts/*.sh"
  "${DRAGON_REPO_ROOT}/scripts/*.cmake"
  "${DRAGON_REPO_ROOT}/.github/workflows/*.yml"
  "${DRAGON_REPO_ROOT}/CMakeLists.txt"
  "${DRAGON_REPO_ROOT}/*/CMakeLists.txt"
  "${DRAGON_REPO_ROOT}/*/*/CMakeLists.txt"
)

file(GLOB_RECURSE _candidates LIST_DIRECTORIES false ${_globs})

set(_offenders "")
foreach(_file IN LISTS _candidates)
  # third_party/ is vendored verbatim and build/ is generated; neither is ours.
  if(_file MATCHES "/third_party/" OR _file MATCHES "/build/" OR _file MATCHES "/generated/")
    continue()
  endif()
  if(_file STREQUAL "${CMAKE_CURRENT_LIST_FILE}")
    continue()
  endif()
  file(READ "${_file}" _text)
  foreach(_pattern IN LISTS _forbidden)
    if(_text MATCHES "${_pattern}")
      file(RELATIVE_PATH _rel "${DRAGON_REPO_ROOT}" "${_file}")
      list(APPEND _offenders "${_rel}: ${_pattern}")
    endif()
  endforeach()
endforeach()

list(LENGTH _candidates _count)
if(_offenders)
  message("Personal paths found in ${_count} scanned files:")
  foreach(_o IN LISTS _offenders)
    message("  - ${_o}")
  endforeach()
  message(FATAL_ERROR
    "Replace them with DRAGON_TOOLCHAIN_DIR / DRAGON_SDL3_DIR, a PATH lookup, "
    "or a repo-relative path (Spec 008 task 1.3).")
endif()

message(STATUS "no_personal_paths: ${_count} files scanned, none carries a developer-specific path.")
