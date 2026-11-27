# glslc emits little-endian SPIR-V. Generate native, aligned 32-bit words.
file(READ "${INPUT}" bytes HEX)
string(LENGTH "${bytes}" digits)
math(EXPR remainder "${digits} % 8")
if(digits LESS 40 OR NOT remainder EQUAL 0 OR NOT bytes MATCHES "^03022307")
    message(FATAL_ERROR "Invalid SPIR-V word stream: ${INPUT}")
endif()

string(REGEX REPLACE "([0-9a-f][0-9a-f])([0-9a-f][0-9a-f])([0-9a-f][0-9a-f])([0-9a-f][0-9a-f])"
    "    0x\\4\\3\\2\\1u,\n" words "${bytes}")
file(WRITE "${OUTPUT}" "#pragma once\n#include <cstdint>\n\nnamespace mosaic::shaders {\ninline constexpr std::uint32_t ${NAME}[] = {\n${words}};\n}\n")
