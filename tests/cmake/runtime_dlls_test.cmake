cmake_minimum_required(VERSION 3.25)

function(run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Command failed (${result}): ${ARGN}\n${output}\n${error}")
    endif()
endfunction()

string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef suffix)
set(work "${TEST_DIRECTORY}/runtime dlls ${suffix}")
set(source "${work}/source")
set(build "${work}/build")
file(MAKE_DIRECTORY "${source}")
file(WRITE "${source}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.25)
project(runtime_dlls LANGUAGES CXX)
include("${SPOT_RUNTIME_LIBRARIES}")
add_library(spot_shared SHARED library.cpp)
set_target_properties(spot_shared PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/engine/$<CONFIG>")
add_executable(app main.cpp)
target_link_libraries(app PRIVATE spot_shared)
set_target_properties(app PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/program/$<CONFIG>")
spot_copy_runtime_dlls(app)
# Like Catch2 discovery, this must find the current DLL on the very first build.
add_custom_command(TARGET app POST_BUILD COMMAND "$<TARGET_FILE:app>" VERBATIM)
]=])
file(WRITE "${source}/library.cpp" "extern \"C\" __declspec(dllexport) int Value() { return 1; }\n")
file(WRITE "${source}/main.cpp" [=[
#include <cstdio>
extern "C" __declspec(dllimport) int Value();
int main() { std::printf("%d", Value()); }
]=])

set(configure -S "${source}" -B "${build}" -G "${GENERATOR}"
    "-DSPOT_RUNTIME_LIBRARIES=${SPOT_SOURCE_DIRECTORY}/cmake/spot_runtime_libraries.cmake"
    "-DCMAKE_BUILD_TYPE=${CONFIGURATION}")
if(PLATFORM)
    list(APPEND configure -A "${PLATFORM}")
endif()
if(TOOLSET)
    list(APPEND configure -T "${TOOLSET}")
endif()
if(INSTANCE)
    list(APPEND configure "-DCMAKE_GENERATOR_INSTANCE=${INSTANCE}")
endif()
if(COMPILER AND NOT GENERATOR MATCHES "^Visual Studio")
    list(APPEND configure "-DCMAKE_CXX_COMPILER=${COMPILER}")
endif()
run("${CMAKE_COMMAND}" ${configure})
run("${CMAKE_COMMAND}" --build "${build}" --config "${CONFIGURATION}" --target app)

set(executable "${build}/program/${CONFIGURATION}/app.exe")
set(original "${build}/engine/${CONFIGURATION}/spot_shared.dll")
set(copy "${build}/program/${CONFIGURATION}/spot_shared.dll")
file(SHA256 "${copy}" old_hash)

# The export stays the same, so the import library and executable can stay unchanged.
file(WRITE "${source}/library.cpp" "extern \"C\" __declspec(dllexport) int Value() { return 2; }\n")
run("${CMAKE_COMMAND}" --build "${build}" --config "${CONFIGURATION}" --target spot_shared)
file(SHA256 "${original}" new_hash)
if(old_hash STREQUAL new_hash)
    message(FATAL_ERROR "The fixture did not rebuild its engine")
endif()
run("${CMAKE_COMMAND}" --build "${build}" --config "${CONFIGURATION}" --target app)
file(SHA256 "${copy}" copied_hash)
if(NOT new_hash STREQUAL copied_hash)
    message(FATAL_ERROR "The executable still has the old engine DLL")
endif()
execute_process(COMMAND "${executable}" RESULT_VARIABLE result OUTPUT_VARIABLE output)
if(NOT result EQUAL 0 OR NOT output STREQUAL "2")
    message(FATAL_ERROR "The executable did not use the new engine: ${result}, '${output}'")
endif()

# Repair a missing runtime without changing or relinking the executable.
file(TIMESTAMP "${executable}" linked_at "%s")
file(REMOVE "${copy}")
run("${CMAKE_COMMAND}" --build "${build}" --config "${CONFIGURATION}" --target app)
file(SHA256 "${copy}" restored_hash)
file(TIMESTAMP "${executable}" relinked_at "%s")
if(NOT restored_hash STREQUAL new_hash OR NOT linked_at STREQUAL relinked_at)
    message(FATAL_ERROR "Restoring the DLL failed or unnecessarily relinked the executable")
endif()
