# cso_to_header.cmake — Convert a compiled shader object (.cso) to a C header
# with an embedded byte array.
#
# Usage: cmake -DINPUT_FILE=<path.cso> -DOUTPUT_FILE=<path.h> -DARRAY_NAME=<name> -P cso_to_header.cmake

if(NOT DEFINED INPUT_FILE OR NOT DEFINED OUTPUT_FILE OR NOT DEFINED ARRAY_NAME)
    message(FATAL_ERROR "Usage: cmake -DINPUT_FILE=... -DOUTPUT_FILE=... -DARRAY_NAME=... -P cso_to_header.cmake")
endif()

file(READ "${INPUT_FILE}" CSO_HEX HEX)
string(LENGTH "${CSO_HEX}" CSO_HEX_LEN)
math(EXPR CSO_BYTE_COUNT "${CSO_HEX_LEN} / 2")

set(HEADER_CONTENT "#pragma once\n// Auto-generated from ${INPUT_FILE} — do not edit\n#include <cstddef>\n\nstatic const unsigned char ${ARRAY_NAME}[] = {\n")

set(LINE "    ")
set(BYTE_INDEX 0)
while(BYTE_INDEX LESS CSO_BYTE_COUNT)
    math(EXPR HEX_POS "${BYTE_INDEX} * 2")
    string(SUBSTRING "${CSO_HEX}" ${HEX_POS} 2 BYTE_HEX)
    string(APPEND LINE "0x${BYTE_HEX}")

    math(EXPR NEXT_INDEX "${BYTE_INDEX} + 1")
    if(NEXT_INDEX LESS CSO_BYTE_COUNT)
        string(APPEND LINE ", ")
    endif()

    # Line break every 16 bytes
    math(EXPR MOD_CHECK "(${BYTE_INDEX} + 1) % 16")
    if(MOD_CHECK EQUAL 0 AND NEXT_INDEX LESS CSO_BYTE_COUNT)
        string(APPEND HEADER_CONTENT "${LINE}\n")
        set(LINE "    ")
    endif()

    set(BYTE_INDEX ${NEXT_INDEX})
endwhile()

string(APPEND HEADER_CONTENT "${LINE}\n};\n\nstatic const size_t ${ARRAY_NAME}_size = sizeof(${ARRAY_NAME});\n")

file(WRITE "${OUTPUT_FILE}" "${HEADER_CONTENT}")
