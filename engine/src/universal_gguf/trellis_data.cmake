# Compile the existing numerical fixture, never executable text from model files.
# Standalone builds can run cmake -DUQ_OUTPUT=<build-dir> -P trellis_data.cmake.
if(CMAKE_SCRIPT_MODE_FILE)
    cmake_minimum_required(VERSION 3.24)
endif()

function(strata_stage_trellis_table output_dir)
    set(source "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../terminal/tests/data/tqp/tq2t_lut_f16.hex")
    if(NOT CMAKE_SCRIPT_MODE_FILE)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    endif()
    file(READ "${source}" words)
    string(REPLACE "\r\n" "\n" words "${words}")
    string(SHA256 digest "${words}")
    if(NOT digest STREQUAL "32d5bcc82952c6e38d0f74bbe1d69a9baa3b95f0f3f1d9ff9a98b2934ed446bb")
        message(FATAL_ERROR "Unexpected Strata trellis data (4096 binary16 words required)")
    endif()
    string(REGEX REPLACE "([0-9a-f]+)\n" "0x\\1,\n" constants "${words}")
    string(STRIP "${constants}" constants)
    file(CONFIGURE OUTPUT "${output_dir}/uq_trellis_f16.inc"
         CONTENT "@constants@" @ONLY NEWLINE_STYLE LF)
endfunction()

if(CMAKE_SCRIPT_MODE_FILE)
    if(NOT UQ_OUTPUT)
        message(FATAL_ERROR "Set UQ_OUTPUT to the build directory")
    endif()
    strata_stage_trellis_table("${UQ_OUTPUT}")
endif()
