cmake_minimum_required(VERSION 3.15)

project(sekai-deck-recommend-cpp VERSION 0.3.7 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories(${PROJECT_SOURCE_DIR}/src)
include_directories(${PROJECT_SOURCE_DIR}/3rdparty/yyjson/src)

file(GLOB_RECURSE SRC_FILES "${PROJECT_SOURCE_DIR}/src/*.cpp")
set(YYJSON_SOURCE "${PROJECT_SOURCE_DIR}/3rdparty/yyjson/src/yyjson.c")

# Each binding file owns its own toolchain-specific binding macro
# (PYBIND11_MODULE vs EMSCRIPTEN_BINDINGS). Strip both from the engine glob
# and link the right one per target below.
list(REMOVE_ITEM SRC_FILES
    "${PROJECT_SOURCE_DIR}/src/sekai_deck_recommend.cpp"
    "${PROJECT_SOURCE_DIR}/src/sekai_deck_recommend_wasm.cpp"
)

# 浏览器端引擎内并行（需要站点开启COOP/COEP以获得SharedArrayBuffer）；
# 默认OFF，产物与历史一致
option(SEKAI_WASM_THREADS "Build wasm with pthreads for in-engine parallelism" OFF)
option(SEKAI_ENABLE_COVERAGE "Instrument the native Python module for coverage" OFF)

# 原生构建加固（wasm不受影响），发行wheel经scikit-build-core走同一份默认值。
# 默认开启的项实测开销在噪声内（-fstack-protector-strong、-ftrivial-auto-var-init=zero）；
# 标准库断言实测热路径慢约4-10%（libc++ fast模式，xbb/dfs最明显），因此需显式开启。
option(SEKAI_HARDENING "Harden native builds (stack protector, zero-initialized locals)" ON)
option(SEKAI_HARDENING_STDLIB "Also enable standard-library assertions (libc++ fast mode / _GLIBCXX_ASSERTIONS / MSVC STL hardening; ~4-10% slower)" OFF)
# 消毒器构建：address,undefined 或 thread（只支持GCC/Clang；Release产物勿开）
set(SEKAI_SANITIZE "" CACHE STRING "Sanitizers for native builds, e.g. address,undefined or thread (empty = off)")
# libFuzzer harness（fuzz/，需要clang；未设置SEKAI_SANITIZE时默认address,undefined）
option(SEKAI_FUZZ "Build the libFuzzer harnesses in fuzz/ (clang only)" OFF)
# 消毒器/并发测试驱动（tools/sanitize/），配合SEKAI_SANITIZE使用
option(SEKAI_BUILD_DRIVERS "Build the sanitizer test drivers in tools/sanitize/" OFF)

if (NOT EMSCRIPTEN)
    include(CheckCXXCompilerFlag)
    include(CheckCXXSourceCompiles)

    if (SEKAI_FUZZ)
        if (NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR MSVC)
            message(FATAL_ERROR "SEKAI_FUZZ requires clang (libFuzzer); on macOS use Homebrew llvm: "
                                "-DCMAKE_CXX_COMPILER=$(brew --prefix llvm)/bin/clang++")
        endif()
        if (SEKAI_SANITIZE STREQUAL "")
            set(SEKAI_SANITIZE "address,undefined" CACHE STRING "" FORCE)
        endif()
    endif()

    if (NOT SEKAI_SANITIZE STREQUAL "")
        if (MSVC OR NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            message(FATAL_ERROR "SEKAI_SANITIZE requires GCC or Clang")
        endif()
        # 全局生效：模块、引擎静态库、驱动和harness的插桩必须一致
        add_compile_options(-fsanitize=${SEKAI_SANITIZE} -fno-omit-frame-pointer -g)
        add_link_options(-fsanitize=${SEKAI_SANITIZE})
        # UBSan保持可恢复：运行时用UBSAN_OPTIONS=halt_on_error=1把UB当崩溃（fuzzer据此保存输入），
        # 同时tools/sanitize/ubsan.supp里登记的已知问题可以被抑制（不可恢复模式下抑制无效）
    endif()

    # 标准库探测：加固宏按实际链接的标准库选择
    check_cxx_source_compiles("#include <cstddef>\n#ifndef _LIBCPP_VERSION\n#error\n#endif\nint main(){}" SEKAI_STDLIB_IS_LIBCXX)
    check_cxx_source_compiles("#include <cstddef>\n#ifndef __GLIBCXX__\n#error\n#endif\nint main(){}" SEKAI_STDLIB_IS_LIBSTDCXX)
    check_cxx_source_compiles("#include <cstddef>\n#ifndef _MSVC_STL_VERSION\n#error\n#endif\nint main(){}" SEKAI_STDLIB_IS_MSVC)
    if (NOT MSVC)
        check_cxx_compiler_flag(-fstack-protector-strong SEKAI_HAS_STACK_PROTECTOR_STRONG)
        check_cxx_compiler_flag(-ftrivial-auto-var-init=zero SEKAI_HAS_AUTO_VAR_INIT_ZERO)
    endif()

    set(SEKAI_HARDENING_DEFINITIONS "")
    set(SEKAI_HARDENING_OPTIONS "")
    if (SEKAI_HARDENING)
        # 消毒器/fuzz构建总是带标准库断言（越界下标等在ASan看不到的容器内部也能报出）
        if (SEKAI_HARDENING_STDLIB OR NOT SEKAI_SANITIZE STREQUAL "")
            if (SEKAI_STDLIB_IS_LIBCXX)
                # LLVM 18+ libc++；更老的libc++忽略该宏
                if (SEKAI_SANITIZE STREQUAL "")
                    list(APPEND SEKAI_HARDENING_DEFINITIONS _LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST)
                else()
                    list(APPEND SEKAI_HARDENING_DEFINITIONS _LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_EXTENSIVE)
                endif()
            elseif (SEKAI_STDLIB_IS_LIBSTDCXX)
                list(APPEND SEKAI_HARDENING_DEFINITIONS _GLIBCXX_ASSERTIONS)
            elseif (SEKAI_STDLIB_IS_MSVC)
                # VS 17.14+ STL；更老的STL忽略该宏
                list(APPEND SEKAI_HARDENING_DEFINITIONS _MSVC_STL_HARDENING=1)
            endif()
        endif()
        # MSVC/clang-cl默认已开/GS
        if (SEKAI_HAS_STACK_PROTECTOR_STRONG)
            list(APPEND SEKAI_HARDENING_OPTIONS -fstack-protector-strong)
        endif()
        if (SEKAI_HAS_AUTO_VAR_INIT_ZERO)
            list(APPEND SEKAI_HARDENING_OPTIONS -ftrivial-auto-var-init=zero)
        endif()
    endif()
    message(STATUS "sekai hardening: definitions=[${SEKAI_HARDENING_DEFINITIONS}] options=[${SEKAI_HARDENING_OPTIONS}] sanitize=[${SEKAI_SANITIZE}]")

    function(sekai_apply_hardening target)
        target_compile_definitions(${target} PRIVATE ${SEKAI_HARDENING_DEFINITIONS})
        target_compile_options(${target} PRIVATE ${SEKAI_HARDENING_OPTIONS})
    endfunction()
endif()

if (EMSCRIPTEN)
    add_executable(sekai_deck_recommend
        ${SRC_FILES}
        ${YYJSON_SOURCE}
        "${PROJECT_SOURCE_DIR}/src/sekai_deck_recommend_wasm.cpp"
    )
    target_compile_options(sekai_deck_recommend PRIVATE
        -Wall -Wextra -Wuninitialized
        -fwasm-exceptions
    )
    if (SEKAI_WASM_THREADS)
        target_compile_options(sekai_deck_recommend PRIVATE -pthread)
        target_link_options(sekai_deck_recommend PRIVATE
            -pthread
            "SHELL:-s PTHREAD_POOL_SIZE=navigator.hardwareConcurrency"
        )
    endif()
    target_link_options(sekai_deck_recommend PRIVATE
        -fwasm-exceptions
        -lembind
        "SHELL:-s MODULARIZE=1"
        "SHELL:-s EXPORT_ES6=1"
        "SHELL:-s EXPORT_NAME=createSekaiDeckRecommendModule"
        "SHELL:-s ENVIRONMENT=web,worker"
        "SHELL:-s ALLOW_MEMORY_GROWTH=1"
        "SHELL:-s INITIAL_MEMORY=64MB"
        "SHELL:-s MAXIMUM_MEMORY=2GB"
        "SHELL:-s STACK_SIZE=4MB"
        "SHELL:-s FILESYSTEM=1"
        "SHELL:-s WASM=1"
        "SHELL:-s ALLOW_TABLE_GROWTH=1"
        "SHELL:--embed-file ${PROJECT_SOURCE_DIR}/data@/data"
    )
    set_target_properties(sekai_deck_recommend PROPERTIES
        OUTPUT_NAME "sekai_deck_recommend"
        SUFFIX ".js"
    )
else()
    # 稳定ABI（abi3）：一个模块可被CPython 3.12及之后的所有版本加载，每个平台只需一个wheel。
    # scikit-build-core在 wheel.py-api 生效时（CPython 3.12+、非free-threaded）设置
    # SKBUILD_SABI_COMPONENT；其余解释器和普通cmake构建仍是按版本的模块。
    # 手动验证可传 -DSEKAI_STABLE_ABI=ON（需要CMake 3.26+和CPython 3.12+的头文件）。
    option(SEKAI_STABLE_ABI "Build the Python module against the stable ABI (abi3, CPython 3.12+)" OFF)
    if (SKBUILD_SABI_COMPONENT)
        set(SEKAI_STABLE_ABI ON)
    endif()
    if (SEKAI_STABLE_ABI)
        set(PYBIND11_FINDPYTHON ON)
        set(PYBIND11_STABLE_ABI ON)
        if (SKBUILD_SABI_VERSION)
            set(PYBIND11_STABLE_ABI_VERSION "${SKBUILD_SABI_VERSION}" CACHE STRING "")
        endif()
    endif()
    add_subdirectory(3rdparty/pybind11)

    pybind11_add_module(sekai_deck_recommend
        ${SRC_FILES}
        ${YYJSON_SOURCE}
        "${PROJECT_SOURCE_DIR}/src/sekai_deck_recommend.cpp"
    )

    sekai_apply_hardening(sekai_deck_recommend)

    if (SEKAI_ENABLE_COVERAGE)
        if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            # 原子计数器：多线程测试下普通gcov计数器会竞争出负数，导致gcovr解析失败
            target_compile_options(sekai_deck_recommend PRIVATE --coverage -fprofile-update=atomic -O0 -g)
            target_link_options(sekai_deck_recommend PRIVATE --coverage -fprofile-update=atomic)
        else()
            message(FATAL_ERROR "SEKAI_ENABLE_COVERAGE requires GCC or Clang")
        endif()
    endif()

    if (MSVC)
        target_compile_options(sekai_deck_recommend PRIVATE
            /W4
            /MP
            /Z7
        )
        target_link_options(sekai_deck_recommend PRIVATE
            /DEBUG:NONE
        )
    else()
        target_compile_options(sekai_deck_recommend PRIVATE
            -Wall -Wextra -Wuninitialized
        )
    endif()

    # Release构建启用跨编译单元优化（实测低个位数百分比收益，构建耗时增加可接受）
    if (CMAKE_BUILD_TYPE STREQUAL "Release" AND SEKAI_SANITIZE STREQUAL "")
        include(CheckIPOSupported)
        check_ipo_supported(RESULT ipo_supported OUTPUT ipo_check_output)
        if (ipo_supported)
            set_property(TARGET sekai_deck_recommend PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
        endif()
    endif()

    # 消毒器驱动与fuzz harness共用的引擎静态库（与Python模块同一份源文件和加固/插桩参数）
    if (SEKAI_FUZZ OR SEKAI_BUILD_DRIVERS)
        find_package(Threads REQUIRED)
        add_library(sekai_engine STATIC ${SRC_FILES} ${YYJSON_SOURCE})
        target_include_directories(sekai_engine PUBLIC
            "${PROJECT_SOURCE_DIR}/src"
            "${PROJECT_SOURCE_DIR}/3rdparty/yyjson/src"
        )
        target_link_libraries(sekai_engine PUBLIC Threads::Threads)
        sekai_apply_hardening(sekai_engine)
        if (SEKAI_FUZZ)
            target_compile_options(sekai_engine PRIVATE -fsanitize=fuzzer-no-link)
        endif()
    endif()
    if (SEKAI_FUZZ)
        add_subdirectory(fuzz)
    endif()
    if (SEKAI_BUILD_DRIVERS)
        add_subdirectory(tools/sanitize)
    endif()

    set(INSTALL_DIR "sekai_deck_recommend_cpp")

    install(TARGETS sekai_deck_recommend DESTINATION ${INSTALL_DIR})
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/data" DESTINATION ${INSTALL_DIR})
    install(FILES "${PROJECT_SOURCE_DIR}/src/sekai_deck_recommend.pyi" DESTINATION ${INSTALL_DIR})
    install(FILES "${PROJECT_SOURCE_DIR}/src/__init__.py" DESTINATION ${INSTALL_DIR})
endif()
