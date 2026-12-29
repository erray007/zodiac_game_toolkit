if(WIN32)
set(ZODIAC_PLATFORM_DIR windows)
else()
set(ZODIAC_PLATFORM_DIR posix)
endif()
set(ZODIAC_PLATFORM_SOURCES
${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/dynamic_library.cpp
${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/console.cpp
${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/executable_path.cpp
${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/run_process.cpp
${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/entropy.cpp
${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/clock.cpp
${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/sleeper.cpp
${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/stop_requests.cpp
${PROJECT_SOURCE_DIR}/src/platform/stop_requests.hpp
${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/file.cpp
${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/elevation.cpp
${PROJECT_SOURCE_DIR}/src/platform/cpu.cpp
${PROJECT_SOURCE_DIR}/src/platform/cpu.hpp
)
set(ZODIAC_CORE_SOURCES host.cpp host.hpp project_file.cpp project_file.hpp text.cpp text.hpp dynamic_library.hpp path_utf8.hpp test_hook.hpp module_registry.cpp module_registry.hpp diagnostics.cpp diagnostics.hpp script_runtime.cpp script_runtime.hpp kit_layout.cpp kit_layout.hpp payload.cpp payload.hpp coff_object.cpp coff_object.hpp static_modules.hpp types/unicode.cpp types/unicode.hpp types/unicode_tables.cpp types/unicode_tables.hpp types/heap.cpp types/heap.hpp types/string.cpp types/string.hpp types/script_guard.hpp types/string_binding.cpp types/string_binding.hpp types/exception_binding.cpp types/script_calls.cpp types/script_calls.hpp types/array.cpp types/array.hpp types/array_fast_paths.cpp types/dictionary.cpp types/dictionary.hpp library/library.hpp library/round.cpp library/round.hpp library/math_binding.cpp library/random.cpp library/random.hpp library/random_binding.cpp library/date_time.cpp library/date_time.hpp library/time_binding.cpp library/system_binding.cpp loop/scheduler.cpp loop/scheduler.hpp loop/coroutine.cpp loop/coroutine.hpp loop/loop_binding.cpp loop/game_host.hpp loop/window_binding.cpp loop/input_state.cpp loop/input_state.hpp loop/keyboard_binding.cpp ${PROJECT_SOURCE_DIR}/src/window/window_part.hpp vfs/path.cpp vfs/path.hpp vfs/vfs.cpp vfs/vfs.hpp vfs/folder_source.cpp vfs/folder_source.hpp vfs/host_source.cpp vfs/host_source.hpp vfs/startup.cpp vfs/startup.hpp vfs/files.hpp vfs/file_binding.cpp ${ZODIAC_PLATFORM_SOURCES} ${PROJECT_SOURCE_DIR}/src/platform/file.hpp ${PROJECT_SOURCE_DIR}/src/platform/entropy.hpp ${PROJECT_SOURCE_DIR}/src/platform/clock.hpp ${PROJECT_SOURCE_DIR}/src/platform/sleeper.hpp ${PROJECT_SOURCE_DIR}/src/platform/local_offset_cache.hpp ${PROJECT_SOURCE_DIR}/src/platform/console.hpp ${PROJECT_SOURCE_DIR}/src/platform/process.hpp ${PROJECT_SOURCE_DIR}/src/platform/elevation.hpp ${PROJECT_SOURCE_DIR}/src/platform/command_line.hpp)
# The pack cryptography (pack/crypto.hpp) on Monocypher's one source file (cmake/Dependencies.cmake), which compiles without Zodiac's warnings.
# On x86-64 the vectorized ChaCha20 (pack/chacha20_simd.cpp, SSE2 and AVX2 chosen at run time) is compiled in too, announced to the core's users
# (test_crypto, bench_files) as ZODIAC_CRYPTO_SIMD.
list(APPEND ZODIAC_CORE_SOURCES pack/crypto.cpp pack/crypto.hpp pack/clear.hpp pack/poly1305.cpp pack/poly1305.hpp pack/pack_format.cpp pack/pack_format.hpp pack/pack_storage.cpp pack/pack_storage.hpp pack/pack_source.cpp pack/pack_source.hpp pack/pack_binding.cpp pack/release_pack.cpp pack/release_pack.hpp "${ZODIAC_MONOCYPHER_DIR}/monocypher.c")
set_source_files_properties("${ZODIAC_MONOCYPHER_DIR}/monocypher.c" PROPERTIES COMPILE_OPTIONS -w)
set(ZODIAC_CRYPTO_SIMD OFF)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
set(ZODIAC_CRYPTO_SIMD ON)
list(APPEND ZODIAC_CORE_SOURCES pack/chacha20_simd.cpp)
# HACL*'s 4-way AVX2 Poly1305 (pack/poly1305_avx2.c includes its source; cmake/Dependencies.cmake pins it), compiled for AVX2 (only
# this file) and run only where platform::cpu_runs_avx2 says so. Its headers stay private to this file; the generated C compiles without
# Zodiac's warnings.
list(APPEND ZODIAC_CORE_SOURCES pack/poly1305_avx2.c pack/poly1305_avx2.hpp)
# _DEFAULT_SOURCE: glibc declares le64toh and the other <endian.h> functions karamel's headers use only with it in strict C.
set_source_files_properties(pack/poly1305_avx2.c PROPERTIES COMPILE_OPTIONS "-mavx;-mavx2;-w" COMPILE_DEFINITIONS "_DEFAULT_SOURCE" INCLUDE_DIRECTORIES "${ZODIAC_HACL_DIR}/src;${ZODIAC_HACL_DIR}/include;${ZODIAC_HACL_DIR}/karamel/include;${ZODIAC_HACL_DIR}/karamel/krmllib/dist/minimal")
endif()
# zodiac_core is the dev configuration (zodiac.exe); zodiac_core_release is the configuration linked into release executables (lib/release in the kit).
# Both come from the same sources; the release one adds the static module record walk and ZODIAC_RELEASE=1, which plan 4's dev-only checks key on.
function(zodiac_core_target name)
add_library(${name} STATIC ${ARGN})
target_include_directories(${name} PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(${name} PRIVATE "ZODIAC_MODULE_SUFFIX=\"${CMAKE_SHARED_LIBRARY_SUFFIX}\"")
target_link_libraries(${name} PUBLIC angelscript zodiac_plugin_abi ${CMAKE_DL_LIBS})
target_link_libraries(${name} PRIVATE tomlplusplus::tomlplusplus)
target_include_directories(${name} SYSTEM PRIVATE "${ZODIAC_MONOCYPHER_DIR}")
if(ZODIAC_CRYPTO_SIMD)
target_compile_definitions(${name} PUBLIC ZODIAC_CRYPTO_SIMD=1)
endif()
if(ZODIAC_TEST_HOOKS)
target_compile_definitions(${name} PUBLIC ZODIAC_TEST_HOOKS=1)
endif()
# The mimalloc arm of the allocator experiment (top-level ZODIAC_BENCH_ALLOCATOR): core/types/heap.hpp calls mimalloc.
if(ZODIAC_BENCH_ALLOCATOR STREQUAL "mimalloc")
target_compile_definitions(${name} PUBLIC ZODIAC_BENCH_MIMALLOC=1)
target_link_libraries(${name} PUBLIC mimalloc-static)
endif()
# shell32 for SHGetKnownFolderIDList, SHGetPathFromIDListEx and ILFree (platform::user_data_folder), ShellExecuteExW and CommandLineToArgvW (platform::restart_elevated); it is in every game's captured link line already.
if(WIN32)
target_link_libraries(${name} PUBLIC shell32)
endif()
zodiac_target_warnings(${name})
endfunction()
# pe_imports is for zodiac build only (shipping the DLLs dynamic modules import) and the watchdog, with signals_held, for zodiac run only, so
# release executables' core leaves them out (test_release_has_no_watchdog).
zodiac_core_target(zodiac_core ${ZODIAC_CORE_SOURCES} pe_imports.cpp pe_imports.hpp loop/watchdog.cpp loop/watchdog.hpp ${PROJECT_SOURCE_DIR}/src/platform/${ZODIAC_PLATFORM_DIR}/signals_held.cpp ${PROJECT_SOURCE_DIR}/src/platform/signals_held.hpp)
zodiac_core_target(zodiac_core_release ${ZODIAC_CORE_SOURCES} static_modules.cpp)
target_compile_definitions(zodiac_core_release PUBLIC ZODIAC_RELEASE=1)
# Like every target, the release core is unoptimized in Debug builds so it stays debuggable; the hello size gate (at most
# 8 MB, test_hello_size_gate) therefore measures Release builds only.
