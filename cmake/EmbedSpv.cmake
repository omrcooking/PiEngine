# Generates a C++ header embedding compiled SPIR-V binaries as uint32_t arrays.
# Usage: cmake -DOUT_HEADER=... -DSPIRV_DIR=... -P cmake/EmbedSpv.cmake

file(MAKE_DIRECTORY "${OUT_DIR}")

set(HEADER_CONTENT "#pragma once\n#include <cstdint>\n#include <cstddef>\n\nnamespace Pi::VkSpv {\n\n")

set(SHADER_LIST
    sky_vert
    sky_frag
    pbr_vert
    pbr_frag
    shadow_vert
    shadow_frag
    line_vert
    line_frag
)

foreach(NAME ${SHADER_LIST})
    set(SPV_FILE "${SPIRV_DIR}/${NAME}.spv")
    if(NOT EXISTS "${SPV_FILE}")
        message(FATAL_ERROR "Missing SPIR-V file: ${SPV_FILE}")
    endif()
    file(READ "${SPV_FILE}" HEX_DATA HEX)
    string(LENGTH "${HEX_DATA}" HEX_LEN)
    math(EXPR WORD_COUNT "${HEX_LEN} / 8")
    string(APPEND HEADER_CONTENT "static constexpr uint32_t k_${NAME}[] = {\n")
    set(IDX 0)
    set(LINE_BUF "    ")
    set(PER_LINE 0)
    while(IDX LESS HEX_LEN)
        string(SUBSTRING "${HEX_DATA}" ${IDX} 2 B0)
        math(EXPR I1 "${IDX} + 2")
        string(SUBSTRING "${HEX_DATA}" ${I1} 2 B1)
        math(EXPR I2 "${IDX} + 4")
        string(SUBSTRING "${HEX_DATA}" ${I2} 2 B2)
        math(EXPR I3 "${IDX} + 6")
        string(SUBSTRING "${HEX_DATA}" ${I3} 2 B3)
        # Little-endian uint32_t reconstruction
        string(APPEND LINE_BUF "0x${B3}${B2}${B1}${B0}u, ")
        math(EXPR PER_LINE "${PER_LINE} + 1")
        if(PER_LINE EQUAL 8)
            string(APPEND HEADER_CONTENT "${LINE_BUF}\n")
            set(LINE_BUF "    ")
            set(PER_LINE 0)
        endif()
        math(EXPR IDX "${IDX} + 8")
    endwhile()
    if(PER_LINE GREATER 0)
        string(APPEND HEADER_CONTENT "${LINE_BUF}\n")
    endif()
    string(APPEND HEADER_CONTENT "};\nstatic constexpr size_t k_${NAME}_size = sizeof(k_${NAME});\n\n")
endforeach()

string(APPEND HEADER_CONTENT "} // namespace Pi::VkSpv\n")
file(WRITE "${OUT_HEADER}" "${HEADER_CONTENT}")
