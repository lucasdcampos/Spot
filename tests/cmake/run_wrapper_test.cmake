cmake_minimum_required(VERSION 3.25)

if(NOT POWERSHELL)
    string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef suffix)
    set(bin "${TEST_DIRECTORY}/run_wrapper_${suffix}")
    file(MAKE_DIRECTORY "${bin}")
    file(WRITE "${bin}/cmake" "#!/bin/sh\necho \"CMAKE $*\"\n[ \"$1\" != --build ] || exit 37\n")
    file(CHMOD "${bin}/cmake" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endif()

function(check expected)
    if(POWERSHELL)
        # Stop at the build, so the test never opens an editor or runs a game.
        set(command "function cmake { Write-Output ('CMAKE ' + ($args -join ' ')); if ($args -contains '--build') { $global:LASTEXITCODE = 37 } else { $global:LASTEXITCODE = 0 } }; & ")
        string(REPLACE "'" "''" script "${RUN_SCRIPT}")
        string(APPEND command "'${script}'")
        foreach(argument IN LISTS ARGN)
            string(REPLACE "'" "''" argument "${argument}")
            string(APPEND command " '${argument}'")
        endforeach()
        string(APPEND command "; exit $LASTEXITCODE")
        execute_process(COMMAND "${POWERSHELL}" -NoProfile -ExecutionPolicy Bypass -Command "${command}"
            RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    else()
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env "PATH=${bin}:$ENV{PATH}" sh "${RUN_SCRIPT}" ${ARGN}
            RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    endif()
    if(NOT result EQUAL 37 OR NOT output MATCHES "${expected}")
        message(FATAL_ERROR "Unexpected wrapper build (${result}):\n${output}\n${error}")
    endif()
endfunction()

check("CMAKE --build --preset [a-z]+-release --target spot_cli spot_editor[\r\n]" editor)
check("CMAKE --build --preset [a-z]+-debug --target spot_cli spot_editor[\r\n]" debug editor "Game With Spaces/Game.spot")
check("CMAKE --build --preset [a-z]+-release --target spot_cli[\r\n]" build)
# Only the command decides the targets; a project named 'editor' does not.
check("CMAKE --build --preset [a-z]+-release --target spot_cli[\r\n]" run editor)
