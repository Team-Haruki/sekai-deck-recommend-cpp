# Sanitizer drivers (configure with -DSEKAI_BUILD_DRIVERS=ON, usually together
# with -DSEKAI_SANITIZE=address,undefined or thread; see AGENTS.md).
add_executable(engine_stress engine_stress.cpp)
target_include_directories(engine_stress PRIVATE
    "${PROJECT_SOURCE_DIR}/fuzz"
    "${PROJECT_SOURCE_DIR}/fuzz/shim"
)
target_compile_definitions(engine_stress PRIVATE
    SEKAI_FUZZ_DATA_DIR="${PROJECT_SOURCE_DIR}/fuzz/data"
    SEKAI_STATIC_DATA_DIR="${PROJECT_SOURCE_DIR}/data"
)
target_link_libraries(engine_stress PRIVATE sekai_engine)
sekai_apply_hardening(engine_stress)
