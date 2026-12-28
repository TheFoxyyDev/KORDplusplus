cmake_minimum_required(VERSION 3.21)
project(AnalogPack LANGUAGES CXX)

# Static library, no dependencies besides the C++20 standard library.
#   add_subdirectory(third_party/analog-dsp-pack)
#   target_link_libraries(MyApp PRIVATE AnalogPack::AnalogPack)

file(GLOB_RECURSE ANALOGPACK_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
list(FILTER ANALOGPACK_SOURCES EXCLUDE REGEX "/\\._")   # added for KORD: macOS resource-fork files on external drives
add_library(AnalogPack STATIC ${ANALOGPACK_SOURCES})
add_library(AnalogPack::AnalogPack ALIAS AnalogPack)
target_compile_features(AnalogPack PUBLIC cxx_std_20)
set_target_properties(AnalogPack PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
target_include_directories(AnalogPack PUBLIC include PRIVATE src)

# The circuits are solved per sample. Unoptimised they are far too slow for a session, so Debug builds of the host
# still get an optimised pack.
if(MSVC)
  target_compile_options(AnalogPack PRIVATE /utf-8 /bigobj $<$<NOT:$<CONFIG:Debug>>:/O2>)
  target_compile_definitions(AnalogPack PRIVATE _USE_MATH_DEFINES NOMINMAX)
else()
  target_compile_options(AnalogPack PRIVATE -O2 -Wall -Wextra)
endif()

option(ANALOGPACK_TESTS "Build the offline self test" ${PROJECT_IS_TOP_LEVEL})
if(ANALOGPACK_TESTS)
  enable_testing()
  add_executable(analogpack_selftest tests/selftest.cpp)
  target_link_libraries(analogpack_selftest PRIVATE AnalogPack)
  add_test(NAME analogpack_selftest COMMAND analogpack_selftest)
endif()
