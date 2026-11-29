# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.29)
project(touch_keyboard_plus_swipe VERSION 0.2.0 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Portable binary: no CPU-specific code (XNNPACK picks its kernels at run time)
set(USE_MARCH_NATIVE OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/swipe-library EXCLUDE_FROM_ALL)
# The library's ExecuTorch settings live in its directory scope; target_link_executorch() reads them from ours
foreach(var HAVE_EXECUTORCH ET_INCLUDE_DIRS ET_WHOLE_ARCHIVE_LIBS ET_REGULAR_LIBS)
    get_directory_property(${var} DIRECTORY third_party/swipe-library DEFINITION ${var})
endforeach()
if(NOT HAVE_EXECUTORCH)
    message(FATAL_ERROR "ExecuTorch is not built; run `make` instead of CMake directly")
endif()

# The models and the word list are built into the program
set(MODELS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/models" CACHE PATH "Directory with the files from scripts/fetch-models.sh")
set(EMBED_FILES
    honorable_sturgeon/model_fp32.pte
    honorable_sturgeon/metadata.json
    magic_macaw/model_fp32.pte
    magic_macaw/metadata.json
    chosen_planarian/context_lm.pte
    chosen_planarian/metadata.json
    chosen_planarian/vocab.txt
    scoring.json
    en.combined
)
set(GEN "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GEN}")
set(ASM "")
set(DECL "")
set(TABLE "")
set(ID_INPUT "")
set(i 0)
foreach(f IN LISTS EMBED_FILES)
    set(path "${MODELS_DIR}/${f}")
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "Missing ${path}; run scripts/fetch-models.sh")
    endif()
    file(SHA256 "${path}" sum)
    string(APPEND ID_INPUT "${f}:${sum};")
    string(APPEND ASM "    .global tkp_file_${i}\n    .global tkp_file_${i}_end\n    .balign 64\ntkp_file_${i}:\n    .incbin \"${path}\"\ntkp_file_${i}_end:\n    .byte 0\n")
    string(APPEND DECL "extern const unsigned char tkp_file_${i}[], tkp_file_${i}_end[];\n")
    string(APPEND TABLE "    {\"${f}\", tkp_file_${i}, tkp_file_${i}_end},\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    math(EXPR i "${i} + 1")
endforeach()
string(SHA256 EMBEDDED_ID "${ID_INPUT}")
string(SUBSTRING "${EMBEDDED_ID}" 0 16 EMBEDDED_ID)
file(WRITE "${GEN}/embedded.S" "    .section .rodata\n${ASM}    .section .note.GNU-stack,\"\",@progbits\n")
file(WRITE "${GEN}/embedded.h" "#pragma once\n#include <cstddef>\nextern \"C\" {\n${DECL}}\n"
    "struct EmbeddedFile { const char *name; const unsigned char *data; const unsigned char *end;\n"
    "    size_t size() const { return static_cast<size_t>(end - data); } };\n"
    "static const EmbeddedFile EMBEDDED_FILES[] = {\n${TABLE}};\n"
    "static constexpr size_t EMBEDDED_COUNT = sizeof(EMBEDDED_FILES) / sizeof(EMBEDDED_FILES[0]);\n"
    "static constexpr const char *EMBEDDED_ID = \"${EMBEDDED_ID}\";\n"
    "static constexpr const char *HELPER_VERSION = \"${PROJECT_VERSION}\";\n")

add_executable(touch-keyboard-plus-swipe src/main.cpp "${GEN}/embedded.S")
target_include_directories(touch-keyboard-plus-swipe PRIVATE "${GEN}")
target_link_libraries(touch-keyboard-plus-swipe PRIVATE swipe_decoder)
target_link_executorch(touch-keyboard-plus-swipe)
# Only the C library is needed at run time
target_link_options(touch-keyboard-plus-swipe PRIVATE -static-libstdc++ -static-libgcc -Wl,--gc-sections -s)
install(TARGETS touch-keyboard-plus-swipe RUNTIME DESTINATION bin)
