# SPDX-License-Identifier: MIT
#
# hdslave re:encode, a 12-bit memory effect for sp16plugins (SPEC 0.2).
#
#   Desktop:  cmake -S . -B build && cmake --build build && ctest --test-dir build
#   The unit: cmake -S . -B build-unit -DCMAKE_TOOLCHAIN_FILE=cmake/sp16plugins-unit.cmake && cmake --build build-unit
#   Its ZIP:  cmake --build build-unit --target sp16-zip
cmake_minimum_required(VERSION 3.16)
project(ReEncode VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(cmake/sp16plugins.cmake)

set(REENCODE_DSP src/dsp/clear.cpp src/dsp/cores.cpp src/dsp/engine.cpp src/dsp/formula.cpp)
# No fused multiply-adds: they would move the last bit between builds and tools.
set_source_files_properties(${REENCODE_DSP} PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
set_source_files_properties(tests/plain_engine.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")

# The file name is part of what a project may store (SPEC 1.5): keep it in every release.
sp16plugins_add_plugin(re-encode
  ${REENCODE_DSP}
  src/banks.cpp
  src/canvas.cpp
  src/console.cpp
  src/entry.cpp
  src/params.cpp
  src/plugin_base.cpp
  src/programs.cpp
  src/reencode.cpp
  src/screen.cpp
  src/words.cpp)
target_compile_definitions(re-encode PRIVATE REENCODE_VERSION="${PROJECT_VERSION}")
target_compile_options(re-encode PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(SP16PLUGINS_UNIT)
  # Leave the full symbol table out of the release: clap_entry is in the dynamic one.
  target_link_options(re-encode PRIVATE "LINKER:--strip-all")
  add_custom_target(sp16-zip
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/package.sh" "$<TARGET_FILE:re-encode>" "${CMAKE_CURRENT_SOURCE_DIR}/release-docs"
            "${CMAKE_CURRENT_BINARY_DIR}/re-encode-${PROJECT_VERSION}-SP-16.zip"
    VERBATIM)
  add_dependencies(sp16-zip re-encode)
endif()

enable_testing()

add_executable(re-encode-dsp-test tests/dsp_test.cpp tests/plain_engine.cpp ${REENCODE_DSP})
target_include_directories(re-encode-dsp-test PRIVATE src tests)
# With the checks inside the engine.
target_compile_options(re-encode-dsp-test PRIVATE -Wall -Wextra -UNDEBUG)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  # Variables nobody set hold NaN instead of whatever was there, so using one shows.
  target_compile_options(re-encode-dsp-test PRIVATE -ftrivial-auto-var-init=pattern)
endif()
add_test(NAME dsp COMMAND re-encode-dsp-test)

add_executable(re-encode-plugin-test tests/plugin_test.cpp)
target_include_directories(re-encode-plugin-test SYSTEM PRIVATE "${CLAP_INCLUDE_DIR}")
target_include_directories(re-encode-plugin-test PRIVATE "${SP16PLUGINS_INCLUDE_DIR}")
find_package(Threads REQUIRED)
target_link_libraries(re-encode-plugin-test PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
target_compile_options(re-encode-plugin-test PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_compile_definitions(re-encode-plugin-test PRIVATE REENCODE_VERSION="${PROJECT_VERSION}" REENCODE_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
add_dependencies(re-encode-plugin-test re-encode)
add_test(NAME plugin COMMAND re-encode-plugin-test $<TARGET_FILE:re-encode>)

# ctest can also run the conformance kit's checker on the plug-in when you tell CMake where it is:
#   cmake -S . -B build -DSP16PLUGINS_CHECK=/path/to/sp16plugins-check
set(SP16PLUGINS_CHECK "" CACHE FILEPATH "The conformance kit's sp16plugins-check, to run it with ctest")
if(SP16PLUGINS_CHECK)
  if(APPLE)
    set(_clap "$<TARGET_BUNDLE_DIR:re-encode>")
  else()
    set(_clap "$<TARGET_FILE:re-encode>")
  endif()
  add_test(NAME sp16plugins-check COMMAND ${SP16PLUGINS_CHECK} -j 3 ${_clap})
endif()
