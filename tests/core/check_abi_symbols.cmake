if(NOT DEFINED NM OR NOT DEFINED LIBRARY OR NOT DEFINED EXPECTED)
    message(FATAL_ERROR "NM, LIBRARY and EXPECTED are required")
endif()

execute_process(
    COMMAND "${NM}" -D --defined-only "${LIBRARY}"
    OUTPUT_VARIABLE nm_output
    ERROR_VARIABLE nm_error
    RESULT_VARIABLE nm_result)
if(NOT nm_result EQUAL 0)
    message(FATAL_ERROR "nm failed (${nm_result}): ${nm_error}")
endif()

set(actual)
string(REPLACE "\n" ";" nm_lines "${nm_output}")
foreach(line IN LISTS nm_lines)
    if(line MATCHES "^[0-9A-Fa-f]+[ \t]+[A-Za-z][ \t]+([^ \t]+)$")
        list(APPEND actual "${CMAKE_MATCH_1}")
    endif()
endforeach()
list(REMOVE_ITEM actual "")
list(SORT actual)

file(STRINGS "${EXPECTED}" expected)
list(REMOVE_ITEM expected "")
list(SORT expected)

if(NOT actual STREQUAL expected)
    set(missing ${expected})
    list(REMOVE_ITEM missing ${actual})
    set(extra ${actual})
    list(REMOVE_ITEM extra ${expected})
    message(FATAL_ERROR
        "core ABI symbol drift\nmissing:\n${missing}\nextra:\n${extra}")
endif()
