# engine/src/universal_gguf/CMakeLists.txt
# Pure-native C11 multi-ISA + C++20 + CUDA 13.5 Universal GGUF Runner (ZERO llama.cpp).
enable_language(C)
find_package(Threads REQUIRED)
include("${CMAKE_CURRENT_SOURCE_DIR}/trellis_data.cmake")
strata_stage_trellis_table("${CMAKE_CURRENT_BINARY_DIR}")

set(_univ_c_srcs
    universal_cpu_isa.c
    universal_cpu_quant.c
)
if(STRATA_CPU_X86)
    list(APPEND _univ_c_srcs universal_cpu_avx2.c universal_cpu_avx512.c)
    if(MSVC)
        set_source_files_properties(universal_cpu_avx2.c   PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
        set_source_files_properties(universal_cpu_avx512.c PROPERTIES COMPILE_OPTIONS "/arch:AVX512")
    else()
        set_source_files_properties(universal_cpu_avx2.c   PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma;-mf16c")
        set_source_files_properties(universal_cpu_avx512.c PROPERTIES COMPILE_OPTIONS "-mavx512f;-mavx512bw;-mavx512vl;-mfma;-mf16c")
    endif()
endif()

add_library(strata_universal_c STATIC ${_univ_c_srcs})
set_target_properties(strata_universal_c PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_compile_definitions(strata_universal_c PRIVATE STRATA_UQ_TRELLIS=1)
target_include_directories(strata_universal_c PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(strata_universal_c PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/include
)
if(MSVC)
    target_compile_options(strata_universal_c PRIVATE /O2 /utf-8)
else()
    target_compile_options(strata_universal_c PRIVATE -O3)
endif()

add_library(strata_universal STATIC universal_main.cpp)
set_target_properties(strata_universal PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(strata_universal PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/include
)
target_link_libraries(strata_universal PUBLIC strata_universal_c strata_artifact Threads::Threads)

if(STRATA_ENABLE_CUDA AND NOT STRATA_HIP_GFX906)
    add_library(strata_universal_cuda STATIC
        universal_quant_cuda.cu
        universal_mla_cuda.cu
        universal_gpu.cu
    )
    set_target_properties(strata_universal_cuda PROPERTIES
        CUDA_STANDARD 20
        CUDA_STANDARD_REQUIRED ON
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
    )
    target_include_directories(strata_universal_cuda PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/include
    )
    target_compile_options(strata_universal_cuda PRIVATE
        $<$<COMPILE_LANGUAGE:CUDA>:--expt-relaxed-constexpr>
    )
    target_link_libraries(strata_universal_cuda PUBLIC
        strata_universal_c
        strata_artifact
        CUDA::cudart
    )
    target_compile_definitions(strata_universal_cuda PUBLIC STRATA_HAVE_UNIVERSAL_CUDA=1)
    target_compile_definitions(strata_universal_cuda PRIVATE STRATA_UQ_TRELLIS=1)
    target_include_directories(strata_universal_cuda PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
    target_link_libraries(strata_universal PUBLIC strata_universal_cuda)
endif()

add_executable(strata-universal universal_cli.cpp)
strata_utf8_manifest(strata-universal)
target_link_libraries(strata-universal PRIVATE strata_universal)
if(MSVC)
    target_compile_options(strata-universal PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/O2;/utf-8>)
endif()

if(STRATA_BUILD_TESTS)
    add_executable(universal_codec_test universal_codec_test.cpp)
    target_compile_features(universal_codec_test PRIVATE cxx_std_20)
    target_link_libraries(universal_codec_test PRIVATE strata_universal_c strata_artifact)
    add_test(NAME universal_codec_test COMMAND universal_codec_test)
    add_test(NAME universal_codec_scalar COMMAND universal_codec_test)
    set_tests_properties(universal_codec_scalar PROPERTIES ENVIRONMENT "STRATA_CPU_ISA=scalar")
endif()
