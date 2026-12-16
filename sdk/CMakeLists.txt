# NES (nofrendo) as an emulator-SDK core: one file, nes.core, that runs on
# any firmware with the SDK (esp-cpp/emu-sdk). ../port is the glue for the
# firmwares that link the core in instead.
#
#   cmake -S sdk -B build-sdk -G Ninja -DEMU_SDK_DIR=<emu-sdk> \
#         -DCMAKE_TOOLCHAIN_FILE=<emu-sdk>/cmake/toolchain-esp32p4.cmake
#   cmake --build build-sdk        # -> build-sdk/nes.core
cmake_minimum_required(VERSION 3.20)
project(nes-core C CXX ASM)

if(NOT EMU_SDK_DIR)
  message(FATAL_ERROR "-DEMU_SDK_DIR=<the emu-sdk checkout>")
endif()
include("${EMU_SDK_DIR}/cmake/emu_core.cmake")

set(NF "${CMAKE_CURRENT_LIST_DIR}/../nofrendo")
file(GLOB core_sources "${NF}/*.c" "${NF}/cpu/*.c" "${NF}/libsnss/*.c" "${NF}/nes/*.c" "${NF}/sndhrdw/*.c"
     "${NF}/mappers/*.c")
execute_process(COMMAND git describe --always --dirty --tags WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
                OUTPUT_VARIABLE version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

emu_sdk_add_core(nes
  VERSION "${version}"
  SOURCES ${core_sources} "${CMAKE_CURRENT_LIST_DIR}/../port/nes_shared_memory.c"
          "${CMAKE_CURRENT_LIST_DIR}/nes_core.cpp" "${CMAKE_CURRENT_LIST_DIR}/osd.cpp"
  DEFINITIONS "NES_CORE_VERSION=\"${version}\""
  INCLUDE_DIRS "${CMAKE_CURRENT_LIST_DIR}/include" "${CMAKE_CURRENT_LIST_DIR}/../port/include"
               "${NF}/cpu" "${NF}/libsnss" "${NF}/nes" "${NF}/sndhrdw" "${NF}"
  OPTIONS -Wall -Wno-char-subscripts -Wno-attributes -Wno-implicit-fallthrough -Wno-unused-function
          -Wno-unused-variable -Wno-sign-compare -Wno-unused-but-set-variable
          $<$<COMPILE_LANGUAGE:C>:-std=gnu17> $<$<COMPILE_LANGUAGE:C>:-Wno-discarded-qualifiers>
          # the interpreter's opcode dispatch as jump tables (the firmwares'
          # build measured 2% less CPU per frame on the Tab5)
          -fjump-tables -ftree-switch-conversion)
