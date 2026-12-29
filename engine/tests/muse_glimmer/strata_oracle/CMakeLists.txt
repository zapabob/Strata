cmake_minimum_required(VERSION 3.24)
project(HakuaStrataOracle LANGUAGES CXX)
include(pinned.cmake)
add_executable(strata_reference
    strata_reference.cpp
    "${oracle_root}/engine/src/quant/dequant.cpp"
    "${oracle_root}/engine/src/quant/types.cpp")
target_compile_features(strata_reference PRIVATE cxx_std_20)
target_include_directories(strata_reference PRIVATE
    "${oracle_root}/engine/include"
    "${oracle_root}/engine/src/glimmer")
target_compile_definitions(strata_reference PRIVATE HAKUA_REFERENCE_REV="${oracle_commit}")
if(MSVC)
    target_compile_options(strata_reference PRIVATE /utf-8 /fp:precise /EHsc)
endif()
