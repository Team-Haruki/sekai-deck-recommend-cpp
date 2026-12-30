# libFuzzer harnesses (configure with -DSEKAI_FUZZ=ON and clang; see AGENTS.md).
# Each harness links the engine (sekai_engine, built with -fsanitize=fuzzer-no-link
# plus SEKAI_SANITIZE) and compiles the wasm JSON binding natively through the
# emscripten shim in fuzz/shim.
set(SEKAI_FUZZ_HARNESSES fuzz_userdata fuzz_masterdata fuzz_options fuzz_musicmetas fuzz_chart)
foreach(h IN LISTS SEKAI_FUZZ_HARNESSES)
    add_executable(${h} ${h}.cpp)
    target_include_directories(${h} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/shim"
    )
    target_compile_definitions(${h} PRIVATE
        SEKAI_FUZZ_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
        SEKAI_STATIC_DATA_DIR="${PROJECT_SOURCE_DIR}/data"
    )
    target_compile_options(${h} PRIVATE -fsanitize=fuzzer)
    target_link_options(${h} PRIVATE -fsanitize=fuzzer)
    target_link_libraries(${h} PRIVATE sekai_engine)
    sekai_apply_hardening(${h})
endforeach()
