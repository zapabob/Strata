# Test only. Read immutable Git blobs, never the fork's modified quant sources.
find_package(Git REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/revision.cmake")
set(oracle_root "${CMAKE_CURRENT_BINARY_DIR}/official-${oracle_commit}")
function(oracle_file relative sha256)
    set(out "${oracle_root}/${relative}")
    get_filename_component(dir "${out}" DIRECTORY)
    file(MAKE_DIRECTORY "${dir}")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -c core.autocrlf=false cat-file blob "${oracle_commit}:${relative}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_FILE "${out}"
        RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "Strata v0.2.45 Git objects unavailable for ${relative}")
    endif()
    file(SHA256 "${out}" received)
    if(NOT received STREQUAL sha256)
        message(FATAL_ERROR "Mismatched upstream file: ${relative}")
    endif()
endfunction()

oracle_file(engine/src/quant/dequant.cpp ae6e39f1c913f21fc02562bfe8ea953d238e85b21bfff0ad29bcc954ba3737fc)
oracle_file(engine/src/quant/types.cpp 36a951599c2e4075c93c9fe7e5e964aab2accd152f5d3a4fdda5fa7cf72fe0d2)
oracle_file(engine/src/quant/internal.hpp 35a6384207ee13bdeba25bd689f864e7eac3dbc103daeed51d5d75f50972d91c)
oracle_file(engine/include/strata/quant/dequant.hpp 5711598e79b5ddb6f1a5cd3d379640c58105345a657009eff923323cb56cd0ac)
oracle_file(engine/include/strata/quant/types.hpp 9a1391ed4dc0cdd416ef0b83af39d9a9e0d9ac2d7e3c3a8d63ee222e94c7c3fc)
oracle_file(engine/include/strata/quant/fp16.hpp 3daeb0ffa6f119034078a2ad8e1caf32c8a367c622994bc450cb03e6bd267fe4)
oracle_file(engine/include/strata/quant/strata-quant-common.h 4fdfec7553436c5c9e439540b523301c197cc480b23743529a0760c9fd7e95af)
oracle_file(engine/src/glimmer/glimmer_host_dequant.hpp 2f36b136e09c588ccf18c3d28b39f68e3afee7060c4e59f4e1d6c4ad47484ccb)
oracle_file(engine/src/glimmer/nc_iq_tables.hpp 8db2784b12d79c99f78000e57ebc9aa40e5dc6aef17c3b34cb64d44581e74b36)
oracle_file(engine/include/strata/hy4flash_gguf/fp8.hpp eb0cd1834ee5841ef597ebdf0dabfb4852a409a525f138cf12f53f36bd470755)
oracle_file(LICENSE 949b9b0aada7476006469e58ee4ffb0e0f68c2d9137e90a356757b61a09d37f0)
oracle_file(engine/third_party/strata-ggml/LICENSE 94f29bbed6a22c35b992c5c6ebf0e7c92f13b836b90f36f461c9cf2f0f1d010d)
