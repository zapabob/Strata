# Comparison only. Do not add the official include directory to this target.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(_testdir "${CMAKE_CURRENT_LIST_DIR}/..")
set(_matrix_tables "${CMAKE_CURRENT_BINARY_DIR}/audit")
set(_weights_data "${CMAKE_CURRENT_SOURCE_DIR}/../../include/strata/quant/strata-quant-common.h")
set(_trellis_data "${CMAKE_CURRENT_SOURCE_DIR}/../../../terminal/tests/data/tqp/tq2t_lut_f16.hex")
add_custom_command(
    OUTPUT "${_matrix_tables}/fp64_iq4_levels.inc"
    COMMAND "${Python3_EXECUTABLE}" -B "${_testdir}/fp64_tables.py" "${_matrix_tables}"
    DEPENDS "${_testdir}/fp64_tables.py" "${_weights_data}" "${_trellis_data}"
    BYPRODUCTS
        "${_matrix_tables}/fp64_iq3_grid.inc" "${_matrix_tables}/fp64_iq2xxs_grid.inc"
        "${_matrix_tables}/fp64_iq2xs_grid.inc" "${_matrix_tables}/fp64_iq2s_grid.inc"
        "${_matrix_tables}/fp64_iq3xxs_grid.inc" "${_matrix_tables}/fp64_iq1s_grid.inc"
        "${_matrix_tables}/fp64_tq_grid.inc"
    VERBATIM)
add_executable(hakua_compare "${_testdir}/fp64_samples.cpp" "${_matrix_tables}/fp64_iq4_levels.inc")
target_include_directories(hakua_compare PRIVATE "${_matrix_tables}")
target_link_libraries(hakua_compare PRIVATE hakua_native)
include("${CMAKE_CURRENT_LIST_DIR}/revision.cmake")
target_compile_definitions(hakua_compare PRIVATE NOMINMAX HAKUA_REFERENCE_REV="${oracle_commit}")
if(MSVC)
    target_compile_options(hakua_compare PRIVATE /utf-8 /fp:precise /EHsc)
endif()
