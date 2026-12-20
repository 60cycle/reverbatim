cmake_minimum_required(VERSION 3.22)

# The binaries are made for other people's machines: set before project()
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Oldest macOS the binaries run on")

project(Reverbatim VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Release)
endif()
if(MSVC)
	add_compile_definitions(_USE_MATH_DEFINES)
endif()

option(REVERBATIM_PLUGIN "Build the plugin (needs third_party/JUCE8)" ON)

# fitting and the reverb itself: no dependencies
add_library(reverbatimcore STATIC
	fit/Analysis.cpp fit/Fit.cpp fit/Match.cpp fit/Model.cpp fit/Report.cpp
	dsp/Geq.cpp dsp/Fdn.cpp dsp/Convolver.cpp dsp/Reverb.cpp dsp/Output.cpp)
target_include_directories(reverbatimcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(reverbatim tools/reverbatim-cli.cpp)
target_link_libraries(reverbatim PRIVATE reverbatimcore)

# finds better constants for the fitter (tools/improve.sh)
find_package(Threads REQUIRED)
add_executable(reverbatim-tune tools/reverbatim-tune.cpp)
target_link_libraries(reverbatim-tune PRIVATE reverbatimcore Threads::Threads)

enable_testing()
add_executable(reverbatim-tests tests/roundtrip.cpp)
target_link_libraries(reverbatim-tests PRIVATE reverbatimcore)
target_compile_definitions(reverbatim-tests PRIVATE REVERBATIM_FACTORY="${CMAKE_CURRENT_SOURCE_DIR}/factory" REVERBATIM_TMP="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME roundtrip COMMAND reverbatim-tests)

if(REVERBATIM_PLUGIN)
	add_subdirectory(plugin)
endif()
