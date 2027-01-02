function(zodiac_add_test name)
cmake_parse_arguments(ZT "" "" "SOURCES;LIBRARIES" ${ARGN})
add_executable(${name} ${ZT_SOURCES})
target_link_libraries(${name} PRIVATE doctest::doctest_with_main ${ZT_LIBRARIES})
zodiac_target_warnings(${name})
add_test(NAME ${name} COMMAND ${name})
endfunction()
zodiac_add_test(test_angelscript_smoke SOURCES test_angelscript_smoke.cpp LIBRARIES angelscript)
# The archives games link hold no sample add-on (spec 8.4): on Windows every archive the kit stages in lib/release
# (zodiac_kit_stage, built with zodiac), elsewhere the angelscript and release core archives themselves.
if(WIN32)
set(ZODIAC_GAME_ARCHIVES "-DARCHIVE_DIR=${CMAKE_BINARY_DIR}/lib/release")
else()
set(ZODIAC_GAME_ARCHIVES "-DARCHIVES=$<TARGET_FILE:angelscript>|$<TARGET_FILE:zodiac_core_release>")
endif()
add_test(NAME test_angelscript_has_no_sample_addons COMMAND "${CMAKE_COMMAND}" "-DNM=${CMAKE_NM}" "${ZODIAC_GAME_ARCHIVES}" -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_sample_addons.cmake")
# The speed gate against the sample add-ons (spec 8.4): built with everything, run by CI on release presets, not by ctest.
add_subdirectory(bench)
# The test hooks (ZODIAC_TEST_HOOKS, platform/entropy.hpp) are in both cores and in the executables linking them iff the tree enables them:
# absent from every normal tree (the debug and release presets, the kit), present in a hooks tree so the check is seen to work.
if(ZODIAC_TEST_HOOKS)
set(ZODIAC_HOOKS_EXPECTED ON)
else()
set(ZODIAC_HOOKS_EXPECTED OFF)
endif()
if(WIN32)
set(ZODIAC_PRIVATE_HEAP_CHECKED ON)
else()
set(ZODIAC_PRIVATE_HEAP_CHECKED OFF)
endif()
add_test(NAME test_no_test_hooks COMMAND "${CMAKE_COMMAND}" "-DNM=${CMAKE_NM}" "-DHOOKS=${ZODIAC_HOOKS_EXPECTED}" "-DPRIVATE_HEAP=${ZODIAC_PRIVATE_HEAP_CHECKED}" "-DARCHIVES=$<TARGET_FILE:zodiac_core>|$<TARGET_FILE:zodiac_core_release>" "-DBINARIES=$<TARGET_FILE:zodiac>|$<TARGET_FILE:bench_types>" -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_test_hooks.cmake")
# The watchdog is for zodiac run only. bench_types and, where there is one, stub_game link the release core.
if(WIN32)
set(ZODIAC_WATCHDOG_GAMES "$<TARGET_FILE:bench_types>")
else()
set(ZODIAC_WATCHDOG_GAMES "$<TARGET_FILE:bench_types>|$<TARGET_FILE:stub_game>")
endif()
add_test(NAME test_release_has_no_watchdog COMMAND "${CMAKE_COMMAND}" "-DNM=${CMAKE_NM}" "-DDEVELOPMENT=$<TARGET_FILE:zodiac_core>" "-DRELEASE=$<TARGET_FILE:zodiac_core_release>" "-DGAMES=${ZODIAC_WATCHDOG_GAMES}" "-DTOOL=$<TARGET_FILE:zodiac>" -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_watchdog.cmake")
# A Windows release link starts with the functions of cmake/release_order.txt (ZODIAC_RELEASE_ORDER), read from bench_types' map; test_linker
# runs the same check on the maps of the games it links.
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT ZODIAC_RELEASE_ORDER_FILE STREQUAL "")
add_test(NAME test_release_order COMMAND "${CMAKE_COMMAND}" "-DMAP=$<TARGET_FILE:bench_types>.map" "-DORDER=${ZODIAC_RELEASE_ORDER_FILE}" -P "${CMAKE_CURRENT_SOURCE_DIR}/check_release_order.cmake")
endif()
# The string search's loops lie where array_fast_paths.cpp asks for them, read from bench_types' machine code: link-time optimization places them.
if(WIN32 AND CMAKE_BUILD_TYPE STREQUAL "Release" AND ZODIAC_RELEASE_CODE_ALIGN STREQUAL "blocks")
add_test(NAME test_find_string_layout COMMAND "${CMAKE_COMMAND}" "-DEXE=$<TARGET_FILE:bench_types>" "-DMAP=$<TARGET_FILE:bench_types>.map" "-DOBJDUMP=${CMAKE_OBJDUMP}" -P "${CMAKE_CURRENT_SOURCE_DIR}/check_find_string.cmake")
# It takes a tenth of a second, and would take 40 if the disassembler printed the whole program.
set_tests_properties(test_find_string_layout PROPERTIES TIMEOUT 60)
endif()
add_library(test_plugin_header_c STATIC test_plugin_header_c.c)
set_target_properties(test_plugin_header_c PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
zodiac_target_warnings(test_plugin_header_c)
target_compile_options(test_plugin_header_c PRIVATE -pedantic-errors)
target_link_libraries(test_plugin_header_c PUBLIC zodiac_plugin_abi)
zodiac_add_test(test_plugin_header SOURCES test_plugin_header.cpp LIBRARIES zodiac_plugin_abi test_plugin_header_c)
zodiac_add_test(test_host SOURCES test_host.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_plugin_hpp SOURCES test_plugin_hpp.cpp script_fixture.hpp LIBRARIES zodiac_core)
set(ZODIAC_TEST_MODULE_DIR "${CMAKE_BINARY_DIR}/test_modules")
function(zodiac_fixture_module name)
cmake_parse_arguments(ZF "LOG_ERROR;BAD_DECL" "DEP;REPORTED;ABI;STRUCT_SIZE;RESULT;EXTRA_BYTES;LICENSE;LINK_MODES" "" ${ARGN})
set(definitions "ZODIAC_FIXTURE_NAME=\"${name}\"")
if(ZF_DEP)
list(APPEND definitions "ZODIAC_FIXTURE_DEP=\"${ZF_DEP}\"")
endif()
if(ZF_REPORTED)
list(APPEND definitions "ZODIAC_FIXTURE_REPORTED=\"${ZF_REPORTED}\"")
endif()
if(DEFINED ZF_ABI)
list(APPEND definitions "ZODIAC_FIXTURE_ABI=${ZF_ABI}u")
endif()
if(DEFINED ZF_STRUCT_SIZE)
list(APPEND definitions "ZODIAC_FIXTURE_STRUCT_SIZE=${ZF_STRUCT_SIZE}u")
endif()
if(DEFINED ZF_EXTRA_BYTES)
list(APPEND definitions "ZODIAC_FIXTURE_EXTRA_BYTES=${ZF_EXTRA_BYTES}")
endif()
if(ZF_RESULT)
list(APPEND definitions "ZODIAC_FIXTURE_RESULT=${ZF_RESULT}")
endif()
if(ZF_BAD_DECL)
list(APPEND definitions "ZODIAC_FIXTURE_BAD_DECL=1")
endif()
if(ZF_LICENSE)
list(APPEND definitions "ZODIAC_FIXTURE_LICENSE=\"${ZF_LICENSE}\"")
endif()
if(ZF_LINK_MODES)
list(APPEND definitions "ZODIAC_FIXTURE_LINK_MODES=${ZF_LINK_MODES}u")
endif()
if(ZF_LOG_ERROR)
list(APPEND definitions "ZODIAC_FIXTURE_LOG_ERROR=\"fixture refuses to register\"")
endif()
zodiac_add_module(${name} SOURCES fixtures/modules/chain.cpp NO_STATIC OUTPUT_DIRECTORY "${ZODIAC_TEST_MODULE_DIR}" DEFINITIONS ${definitions})
endfunction()
zodiac_fixture_module(needs_abi_99 ABI 99)
zodiac_fixture_module(abi_zero ABI 0)
zodiac_fixture_module(small_info STRUCT_SIZE 8)
zodiac_fixture_module(larger_info STRUCT_SIZE 80 EXTRA_BYTES 8)
zodiac_fixture_module(wrong_name REPORTED other)
zodiac_fixture_module(dep_child DEP example)
zodiac_fixture_module(dep_grandchild DEP dep_child)
zodiac_fixture_module(cycle_a DEP cycle_b)
zodiac_fixture_module(cycle_b DEP cycle_a)
zodiac_fixture_module(logs_error LOG_ERROR)
zodiac_fixture_module(bad_decl BAD_DECL)
zodiac_fixture_module(fails_code RESULT -2)
# zodiac build's static link checks: a module that only allows dynamic linking, and one whose license draws a warning when linked statically.
zodiac_fixture_module(lgpl_dynamic LICENSE LGPL-2.1-only LINK_MODES 2)
zodiac_fixture_module(gpl_static LICENSE GPL-3.0-only)
zodiac_add_module(no_entry SOURCES fixtures/modules/no_entry.cpp NO_STATIC OUTPUT_DIRECTORY "${ZODIAC_TEST_MODULE_DIR}")
zodiac_add_module(ref_object SOURCES fixtures/modules/ref_object.cpp NO_STATIC OUTPUT_DIRECTORY "${ZODIAC_TEST_MODULE_DIR}")
zodiac_add_module(cwd_probe SOURCES fixtures/modules/cwd_probe.cpp NO_STATIC OUTPUT_DIRECTORY "${ZODIAC_TEST_MODULE_DIR}")
zodiac_add_module(writer SOURCES fixtures/modules/writer.cpp NO_STATIC OUTPUT_DIRECTORY "${ZODIAC_TEST_MODULE_DIR}")
target_link_libraries(zodiac_mod_writer PRIVATE Threads::Threads)
# The plugin VFS fixture, and the same source built as a module made before the VFS entries (an ABI v1 size info, no VFS use).
zodiac_add_module(vfs_reader SOURCES fixtures/modules/vfs_reader.cpp NO_STATIC OUTPUT_DIRECTORY "${ZODIAC_TEST_MODULE_DIR}" DEFINITIONS "ZODIAC_FIXTURE_NAME=\"vfs_reader\"")
target_link_libraries(zodiac_mod_vfs_reader PRIVATE Threads::Threads)
zodiac_add_module(vfs_reader_old SOURCES fixtures/modules/vfs_reader.cpp NO_STATIC OUTPUT_DIRECTORY "${ZODIAC_TEST_MODULE_DIR}" DEFINITIONS "ZODIAC_FIXTURE_NAME=\"vfs_reader_old\"" ZODIAC_FIXTURE_OLD_ABI)
zodiac_add_test(test_plugin_vfs SOURCES test_plugin_vfs.cpp script_fixture.hpp LIBRARIES zodiac_core)
target_compile_definitions(test_plugin_vfs PRIVATE "ZODIAC_TEST_FIXTURE_DIR=\"${ZODIAC_TEST_MODULE_DIR}\"")
add_dependencies(test_plugin_vfs zodiac_mod_vfs_reader zodiac_mod_vfs_reader_old)
configure_file(fixtures/modules/corrupt_module.txt "${ZODIAC_TEST_MODULE_DIR}/zodiac_mod_corrupt${CMAKE_SHARED_LIBRARY_SUFFIX}" COPYONLY)
if(WIN32)
# Third-party DLLs of a dynamic module, in a folder of their own (zodiac build ships what sits next to a module DLL):
# vendor_dep delay-imports vendor_lib.dll, vendor_direct imports it normally, and vendor_lib.dll imports vendor_base.dll; neither of those two is a Zodiac module.
set(ZODIAC_VENDOR_MODULE_DIR "${CMAKE_BINARY_DIR}/vendor_modules")
foreach(vendor IN ITEMS vendor_base vendor_lib)
add_library(${vendor} SHARED fixtures/modules/vendor_lib.cpp)
set_target_properties(${vendor} PROPERTIES PREFIX "" OUTPUT_NAME ${vendor} RUNTIME_OUTPUT_DIRECTORY "${ZODIAC_VENDOR_MODULE_DIR}" ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/module_import_libs")
zodiac_target_warnings(${vendor})
endforeach()
target_compile_definitions(vendor_base PRIVATE VENDOR_BASE)
target_link_libraries(vendor_lib PRIVATE vendor_base)
zodiac_add_module(vendor_dep SOURCES fixtures/modules/vendor_dep.cpp NO_STATIC OUTPUT_DIRECTORY "${ZODIAC_VENDOR_MODULE_DIR}")
target_link_libraries(zodiac_mod_vendor_dep PRIVATE vendor_lib)
target_link_options(zodiac_mod_vendor_dep PRIVATE -Wl,--delayload=vendor_lib.dll)
zodiac_add_module(vendor_direct SOURCES fixtures/modules/vendor_dep.cpp NO_STATIC OUTPUT_DIRECTORY "${ZODIAC_VENDOR_MODULE_DIR}" DEFINITIONS VENDOR_DIRECT)
target_link_libraries(zodiac_mod_vendor_direct PRIVATE vendor_lib)
endif()
zodiac_add_test(test_project_file SOURCES test_project_file.cpp LIBRARIES zodiac_core)
zodiac_add_test(test_vfs SOURCES test_vfs.cpp scoped_env.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_platform_file SOURCES test_platform_file.cpp scoped_env.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_text SOURCES test_text.cpp LIBRARIES zodiac_core)
# NFC vectors are generated from the pinned NormalizationTest.txt by tools/gen_unicode.py and committed.
zodiac_add_test(test_unicode SOURCES test_unicode.cpp LIBRARIES zodiac_core)
target_compile_definitions(test_unicode PRIVATE "ZODIAC_TEST_UNICODE_VECTORS=\"${CMAKE_CURRENT_SOURCE_DIR}/fixtures/unicode/nfc_vectors.txt\"")
zodiac_add_test(test_string SOURCES test_string.cpp LIBRARIES zodiac_core)
# Replaces the global operator new to fail chosen allocations, so it is an executable of its own.
zodiac_add_test(test_string_allocation SOURCES test_string_allocation.cpp LIBRARIES zodiac_core)
zodiac_add_test(test_string_binding SOURCES test_string_binding.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_array SOURCES test_array.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_dictionary SOURCES test_dictionary.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_nested_exceptions SOURCES test_nested_exceptions.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_caught_exceptions SOURCES test_caught_exceptions.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_script_expressions SOURCES test_script_expressions.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_stopped_scripts SOURCES test_stopped_scripts.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_native_calls SOURCES test_native_calls.cpp script_fixture.hpp LIBRARIES zodiac_core)
# Reads the engine's private header as_string.h.
zodiac_add_test(test_engine_memory SOURCES test_engine_memory.cpp script_fixture.hpp LIBRARIES zodiac_core)
target_include_directories(test_engine_memory SYSTEM PRIVATE "${AS_SRC}")
zodiac_add_test(test_math SOURCES test_math.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_random SOURCES test_random.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_time SOURCES test_time.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_files SOURCES test_files.cpp scoped_env.hpp script_fixture.hpp sparse_file.cpp sparse_file.hpp LIBRARIES zodiac_core)
# The RFC 8439 vectors are transcribed by hand from the RFC into tests/fixtures/crypto/rfc8439.txt.
zodiac_add_test(test_crypto SOURCES test_crypto.cpp LIBRARIES zodiac_core)
target_compile_definitions(test_crypto PRIVATE "ZODIAC_TEST_CRYPTO_VECTORS=\"${CMAKE_CURRENT_SOURCE_DIR}/fixtures/crypto/rfc8439.txt\"")
# The nonce stress test inside needs a ZODIAC_TEST_HOOKS tree; CI builds test_pack in one too (ci.yml).
zodiac_add_test(test_pack SOURCES test_pack.cpp script_fixture.hpp LIBRARIES zodiac_core)
# Creates a pack in a process of its own, so test_pack can race two creates of one pack in two programs.
add_executable(pack_create_probe fixtures/tools/pack_create_probe.cpp)
target_link_libraries(pack_create_probe PRIVATE zodiac_core)
if(WIN32)
target_link_options(pack_create_probe PRIVATE -municode)
endif()
zodiac_target_warnings(pack_create_probe)
target_compile_definitions(test_pack PRIVATE "ZODIAC_TEST_PACK_CREATE_PROBE=\"$<TARGET_FILE:pack_create_probe>\"")
add_dependencies(test_pack pack_create_probe)
zodiac_add_test(test_pack_mount SOURCES test_pack_mount.cpp held_page.hpp script_fixture.hpp sparse_file.cpp sparse_file.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_release_pack SOURCES test_release_pack.cpp LIBRARIES zodiac_cli)
zodiac_add_test(test_literal_paths SOURCES test_literal_paths.cpp LIBRARIES zodiac_cli)
# Replaces the global operator new to see the largest allocation, so it is an executable of its own.
zodiac_add_test(test_release_packing SOURCES test_release_packing.cpp sparse_file.cpp sparse_file.hpp LIBRARIES zodiac_cli)
zodiac_add_test(test_script_literals SOURCES test_script_literals.cpp script_fixture.hpp LIBRARIES zodiac_core angelscript_literal_scanner)
zodiac_add_test(test_module_registry SOURCES test_module_registry.cpp script_fixture.hpp LIBRARIES zodiac_core)
target_compile_definitions(test_module_registry PRIVATE
"ZODIAC_TEST_MODULE_DIR=\"${CMAKE_BINARY_DIR}/modules\""
"ZODIAC_TEST_FIXTURE_DIR=\"${ZODIAC_TEST_MODULE_DIR}\""
"ZODIAC_TEST_MODULE_SUFFIX=\"${CMAKE_SHARED_LIBRARY_SUFFIX}\""
)
add_dependencies(test_module_registry zodiac_mod_example zodiac_mod_needs_abi_99 zodiac_mod_abi_zero zodiac_mod_small_info zodiac_mod_larger_info zodiac_mod_wrong_name zodiac_mod_dep_child zodiac_mod_dep_grandchild zodiac_mod_cycle_a zodiac_mod_cycle_b zodiac_mod_logs_error zodiac_mod_bad_decl zodiac_mod_fails_code zodiac_mod_no_entry)
zodiac_add_test(test_script_runtime SOURCES test_script_runtime.cpp LIBRARIES zodiac_core)
target_compile_definitions(test_script_runtime PRIVATE
"ZODIAC_TEST_SCRIPT_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/fixtures/scripts\""
"ZODIAC_TEST_MODULE_DIR=\"${CMAKE_BINARY_DIR}/modules\""
"ZODIAC_TEST_FIXTURE_DIR=\"${ZODIAC_TEST_MODULE_DIR}\""
)
add_dependencies(test_script_runtime zodiac_mod_example zodiac_mod_ref_object)
zodiac_add_test(test_loop SOURCES test_loop.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_watchdog SOURCES test_watchdog.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_on_exit SOURCES test_on_exit.cpp script_fixture.hpp LIBRARIES zodiac_core)
zodiac_add_test(test_input SOURCES test_input.cpp script_fixture.hpp LIBRARIES zodiac_core)
# Opens windows of SDL's dummy driver, and on Windows a real one.
zodiac_add_test(test_window SOURCES test_window.cpp scoped_env.hpp script_fixture.hpp LIBRARIES zodiac_window SDL3::SDL3-static)
target_compile_definitions(test_window PRIVATE
"ZODIAC_TEST_FIXTURE_DIR=\"${ZODIAC_TEST_MODULE_DIR}\""
"ZODIAC_TEST_MODULE_SUFFIX=\"${CMAKE_SHARED_LIBRARY_SUFFIX}\""
"ZODIAC_LOOP_DEMO=\"${PROJECT_SOURCE_DIR}/examples/loop_demo/main.zs\""
)
add_dependencies(test_window zodiac_mod_larger_info)
# The script API reference (docs/api) against the runtime as shipped: the core and every module the kit ships (modules/CMakeLists.txt,
# zodiac_ship_module), joined with commas since a list's semicolons would split the definition.
get_property(zodiac_api_docs_modules GLOBAL PROPERTY ZODIAC_SHIPPED_MODULES)
list(JOIN zodiac_api_docs_modules "," zodiac_api_docs_module_text)
zodiac_add_test(test_api_docs SOURCES test_api_docs.cpp scoped_env.hpp LIBRARIES zodiac_window)
target_compile_definitions(test_api_docs PRIVATE
"ZODIAC_TEST_MODULE_DIR=\"${CMAKE_BINARY_DIR}/modules\""
"ZODIAC_DOCS_API_DIR=\"${PROJECT_SOURCE_DIR}/docs/api\""
"ZODIAC_SHIPPED_MODULES=\"${zodiac_api_docs_module_text}\""
)
foreach(name IN LISTS zodiac_api_docs_modules)
add_dependencies(test_api_docs zodiac_mod_${name})
endforeach()
add_executable(echo_args fixtures/tools/echo_args.cpp)
zodiac_target_warnings(echo_args)
if(WIN32)
target_link_options(echo_args PRIVATE -municode)
endif()
zodiac_add_test(test_elevation SOURCES test_elevation.cpp LIBRARIES zodiac_core)
target_compile_definitions(test_elevation PRIVATE "ZODIAC_TEST_MODULE_DIR=\"${ZODIAC_TEST_MODULE_DIR}\"")
add_dependencies(test_elevation zodiac_mod_ref_object)
if(WIN32)
# Holds a restart guard in a process of its own, and prints the arguments an elevated copy would get from its wide argv.
add_executable(restart_guard_probe fixtures/tools/restart_guard_probe.cpp)
target_link_libraries(restart_guard_probe PRIVATE zodiac_core)
target_link_options(restart_guard_probe PRIVATE -municode)
zodiac_target_warnings(restart_guard_probe)
target_compile_definitions(test_elevation PRIVATE "ZODIAC_TEST_RESTART_GUARD_PROBE=\"$<TARGET_FILE:restart_guard_probe>\"")
add_dependencies(test_elevation restart_guard_probe)
endif()
zodiac_add_test(test_process SOURCES test_process.cpp LIBRARIES zodiac_core)
target_compile_definitions(test_process PRIVATE "ZODIAC_TEST_ECHO_ARGS=\"$<TARGET_FILE:echo_args>\"")
add_dependencies(test_process echo_args)
if(WIN32)
add_executable(attach_probe WIN32 fixtures/tools/attach_probe.cpp)
target_link_libraries(attach_probe PRIVATE zodiac_core)
target_link_options(attach_probe PRIVATE -municode)
zodiac_target_warnings(attach_probe)
target_compile_definitions(test_process PRIVATE "ZODIAC_TEST_ATTACH_PROBE=\"$<TARGET_FILE:attach_probe>\"")
add_dependencies(test_process attach_probe)
# The shipped application manifest at run time: zodiac.exe's process heap is the Segment Heap on Windows 10 2004 and later (report-only on
# older Windows). kit-clean-machine runs the same probe on the kit's zodiac.exe and on a built game.
add_executable(heap_kind_probe fixtures/tools/heap_kind_probe.cpp)
target_link_options(heap_kind_probe PRIVATE -municode)
zodiac_target_warnings(heap_kind_probe)
add_test(NAME test_segment_heap COMMAND heap_kind_probe --require-segment "$<TARGET_FILE:zodiac>" --version)
# The probe's negative control: echo_args carries no manifest, so its process heap is the NT heap, and the probe must say so.
add_test(NAME test_heap_probe_sees_the_nt_heap COMMAND heap_kind_probe "$<TARGET_FILE:echo_args>" probe)
set_tests_properties(test_heap_probe_sees_the_nt_heap PROPERTIES PASS_REGULAR_EXPRESSION ": heap nt ffeeffee")
endif()
zodiac_add_test(test_build_report SOURCES test_build_report.cpp LIBRARIES zodiac_cli)
zodiac_add_test(test_kit_layout SOURCES test_kit_layout.cpp LIBRARIES zodiac_core)
zodiac_add_test(test_payload SOURCES test_payload.cpp LIBRARIES zodiac_core)
zodiac_add_test(test_coff_object SOURCES test_coff_object.cpp LIBRARIES zodiac_core)
# Portable: generates its PE images; on Windows it also reads the vendor_dep fixture module.
zodiac_add_test(test_pe_imports SOURCES test_pe_imports.cpp LIBRARIES zodiac_core)
if(WIN32)
target_compile_definitions(test_pe_imports PRIVATE "ZODIAC_TEST_VENDOR_DEP=\"$<TARGET_FILE:zodiac_mod_vendor_dep>\"")
add_dependencies(test_pe_imports zodiac_mod_vendor_dep)
endif()
# Portable: links the release stub's start-up path, not its Windows entry point (a separate archive member, see src/release/CMakeLists.txt).
zodiac_add_test(test_release_stub SOURCES test_release_stub.cpp scoped_env.hpp LIBRARIES zodiac_release_stub)
target_compile_definitions(test_release_stub PRIVATE
"ZODIAC_TEST_SCRIPT_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/fixtures/scripts\""
"ZODIAC_TEST_MODULE_DIR=\"${CMAKE_BINARY_DIR}/modules\""
"ZODIAC_TEST_FIXTURE_DIR=\"${ZODIAC_TEST_MODULE_DIR}\""
"ZODIAC_TEST_MODULE_SUFFIX=\"${CMAKE_SHARED_LIBRARY_SUFFIX}\""
)
add_dependencies(test_release_stub zodiac_mod_example zodiac_mod_dep_child zodiac_mod_cwd_probe)
if(WIN32)
# The record walk is COFF-only for now (see test_static_modules): link example statically to cover a release's static registration.
target_link_libraries(test_release_stub PRIVATE zodiac_mod_example_static)
target_link_options(test_release_stub PRIVATE -Wl,-u,zodiac_static_module_example)
target_compile_definitions(test_release_stub PRIVATE ZODIAC_TEST_STATIC_EXAMPLE)
endif()
# Compile-only check that the static ZODIAC_DEFINE_MODULE variant is valid C on every platform.
add_library(test_plugin_header_c_static OBJECT test_plugin_header_c.c)
set_target_properties(test_plugin_header_c_static PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
zodiac_target_warnings(test_plugin_header_c_static)
target_compile_options(test_plugin_header_c_static PRIVATE -pedantic-errors)
target_compile_definitions(test_plugin_header_c_static PRIVATE ZODIAC_MODULE_STATIC ZODIAC_MODULE_ID=plugin_header_c)
target_link_libraries(test_plugin_header_c_static PRIVATE zodiac_plugin_abi)
if(WIN32)
# The record walk relies on COFF grouped sections (.zodmod$a/$m/$z); ELF support comes with the Linux release core.
# "near" is a windows.h macro: the fixture proves its record keeps the name zodiac_static_module_near. NO_KIT keeps it out of the kit.
zodiac_add_module(near SOURCES fixtures/modules/near.cpp NO_KIT OUTPUT_DIRECTORY "${ZODIAC_TEST_MODULE_DIR}")
zodiac_add_test(test_static_modules SOURCES test_static_modules.cpp ${PROJECT_SOURCE_DIR}/src/core/static_modules.cpp ${PROJECT_SOURCE_DIR}/src/core/static_modules.hpp LIBRARIES zodiac_mod_example_static zodiac_mod_near_static)
target_include_directories(test_static_modules PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_options(test_static_modules PRIVATE -Wl,-u,zodiac_static_module_example -Wl,-u,zodiac_static_module_near)
else()
# Compile-only: keeps static_modules.cpp building on non-Windows until its record walk exists there.
add_library(test_static_modules_compile OBJECT ${PROJECT_SOURCE_DIR}/src/core/static_modules.cpp)
target_include_directories(test_static_modules_compile PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(test_static_modules_compile PRIVATE zodiac_plugin_abi)
zodiac_target_warnings(test_static_modules_compile)
endif()
if(WIN32)
# Links and runs real release executables from the build tree's kit layout, so it needs everything zodiac_kit_stage puts there.
zodiac_add_test(test_linker SOURCES test_linker.cpp LIBRARIES zodiac_cli_linker)
if(ZODIAC_RELEASE_ORDER_FILE STREQUAL "")
set(ZODIAC_HAS_RELEASE_ORDER 0)
else()
set(ZODIAC_HAS_RELEASE_ORDER 1)
endif()
target_compile_definitions(test_linker PRIVATE
"ZODIAC_TEST_KIT_EXE=\"$<TARGET_FILE:zodiac>\""
"ZODIAC_TEST_SCRIPT_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/fixtures/scripts\""
"ZODIAC_TEST_MODULE_DIR=\"${CMAKE_BINARY_DIR}/modules\""
"ZODIAC_TEST_RELEASE_ORDER=${ZODIAC_HAS_RELEASE_ORDER}"
"ZODIAC_TEST_RELEASE_TREE=$<CONFIG:Release>"
"ZODIAC_TEST_MAP_DIR=\"${CMAKE_CURRENT_BINARY_DIR}\""
"ZODIAC_TEST_CMAKE=\"${CMAKE_COMMAND}\""
"ZODIAC_TEST_ORDER_CHECK=\"${CMAKE_CURRENT_SOURCE_DIR}/check_release_order.cmake\""
)
add_dependencies(test_linker zodiac_kit_stage zodiac_mod_example)
endif()
find_package(Python3 3.9 COMPONENTS Interpreter)
if(NOT Python3_FOUND)
message(FATAL_ERROR "Python 3.9 or newer is required for the end-to-end tests: install Python 3.9+ and make it findable.")
endif()
# The user reference (docs/api): links, anchors, page shape and the Markdown subset, a heading for every zodiac.toml section and key of
# project_file_keys (core/project_file.hpp), and the plugin page's quoted declarations against plugin.h and plugin.hpp (tools/check_docs.py
# check); then the rendered manual (zodiac_docs_html): every page there, lang and title, every href and id (check-html). test_api_docs
# checks the script declarations and examples, cli_e2e the help text.
add_test(NAME docs_check COMMAND ${Python3_EXECUTABLE} -I "${PROJECT_SOURCE_DIR}/tools/check_docs.py" check "${PROJECT_SOURCE_DIR}/docs/api" --project-file "${PROJECT_SOURCE_DIR}/src/core/project_file.hpp" --plugin-headers "${PROJECT_SOURCE_DIR}/include/zodiac")
add_test(NAME docs_html_check COMMAND ${Python3_EXECUTABLE} -I "${PROJECT_SOURCE_DIR}/tools/check_docs.py" check-html "${CMAKE_BINARY_DIR}/docs_html" --pages "${PROJECT_SOURCE_DIR}/docs/api")
# The C and C++ examples of docs/api (the plugin page), extracted when CMake configures (a changed page configures again) and compiled
# against the plugin headers with warnings as errors, so none can rot. Compile only: each one is a module's whole source file.
file(GLOB zodiac_doc_pages CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/docs/api/*.md")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${zodiac_doc_pages} "${PROJECT_SOURCE_DIR}/tools/check_docs.py")
execute_process(COMMAND ${Python3_EXECUTABLE} -I "${PROJECT_SOURCE_DIR}/tools/check_docs.py" extract "${PROJECT_SOURCE_DIR}/docs/api" "${CMAKE_CURRENT_BINARY_DIR}/doc_examples" RESULT_VARIABLE zodiac_doc_result OUTPUT_VARIABLE zodiac_doc_output ERROR_VARIABLE zodiac_doc_error)
if(NOT zodiac_doc_result EQUAL 0)
message(FATAL_ERROR "cannot extract the examples of docs/api: ${zodiac_doc_error}")
endif()
string(REGEX MATCHALL "[^\r\n]+" zodiac_doc_examples "${zodiac_doc_output}")
set(zodiac_doc_c_examples ${zodiac_doc_examples})
list(FILTER zodiac_doc_c_examples INCLUDE REGEX "\\.c$")
set(zodiac_doc_cpp_examples ${zodiac_doc_examples})
list(FILTER zodiac_doc_cpp_examples INCLUDE REGEX "\\.cpp$")
if(zodiac_doc_cpp_examples)
add_library(docs_cpp_examples OBJECT ${zodiac_doc_cpp_examples})
target_link_libraries(docs_cpp_examples PRIVATE zodiac_plugin_abi)
zodiac_target_warnings(docs_cpp_examples)
target_compile_options(docs_cpp_examples PRIVATE -Werror)
endif()
if(zodiac_doc_c_examples)
add_library(docs_c_examples OBJECT ${zodiac_doc_c_examples})
set_target_properties(docs_c_examples PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_link_libraries(docs_c_examples PRIVATE zodiac_plugin_abi)
zodiac_target_warnings(docs_c_examples)
target_compile_options(docs_c_examples PRIVATE -Werror -pedantic-errors)
endif()
add_test(NAME cli_e2e COMMAND ${Python3_EXECUTABLE} -I -m unittest discover -v -s ${CMAKE_CURRENT_SOURCE_DIR}/e2e -p "test_cli.py")
set_tests_properties(cli_e2e PROPERTIES ENVIRONMENT "ZODIAC_EXE=$<TARGET_FILE:zodiac>;ZODIAC_MODULE_DIR=${CMAKE_BINARY_DIR}/modules;ZODIAC_TEST_MODULE_DIR=${ZODIAC_TEST_MODULE_DIR};ZODIAC_VERSION=${PROJECT_VERSION};PYTHONIOENCODING=utf-8")
# Games that are stopped from outside. stub_game stands in for a built game where zodiac build makes none.
set(ZODIAC_STUB_GAME "")
if(NOT WIN32)
add_executable(stub_game stub_game.cpp)
# The window as a release links it (src/cli/build_command.cpp): the archive and the symbol that brings it in, without the development core that
# the target zodiac_window stands on.
target_link_libraries(stub_game PRIVATE "$<TARGET_FILE:zodiac_window>" SDL3::SDL3-static zodiac_release_stub)
target_link_options(stub_game PRIVATE "LINKER:-u,zodiac_window_part")
add_dependencies(stub_game zodiac_window)
zodiac_target_warnings(stub_game)
set(ZODIAC_STUB_GAME "$<TARGET_FILE:stub_game>")
endif()
add_test(NAME stop_e2e COMMAND ${Python3_EXECUTABLE} -I -m unittest discover -v -s ${CMAKE_CURRENT_SOURCE_DIR}/e2e -p "test_stop.py")
set_tests_properties(stop_e2e PROPERTIES ENVIRONMENT "ZODIAC_EXE=$<TARGET_FILE:zodiac>;ZODIAC_STUB_GAME=${ZODIAC_STUB_GAME};ZODIAC_TEST_WRITER=$<TARGET_FILE:zodiac_mod_writer>;PYTHONIOENCODING=utf-8")
# The example game with a game loop, in zodiac run and as a release (on Windows a real one, from the build tree's kit layout).
add_test(NAME loop_demo_e2e COMMAND ${Python3_EXECUTABLE} -I -m unittest discover -v -s ${CMAKE_CURRENT_SOURCE_DIR}/e2e -p "test_loop_demo.py")
set_tests_properties(loop_demo_e2e PROPERTIES ENVIRONMENT "ZODIAC_EXE=$<TARGET_FILE:zodiac>;ZODIAC_MODULE_DIR=${CMAKE_BINARY_DIR}/modules;ZODIAC_STUB_GAME=${ZODIAC_STUB_GAME};PYTHONIOENCODING=utf-8")
if(WIN32)
# Builds real releases with the build tree's kit layout (zodiac_kit_stage); echo_args stands in for a signing tool.
add_test(NAME build_e2e COMMAND ${Python3_EXECUTABLE} -I -m unittest discover -v -s ${CMAKE_CURRENT_SOURCE_DIR}/e2e -p "test_build.py")
# Every Release build of a game runs the full LTO backend in the kit's ld.lld (cmake/ZodiacReleaseFlags.cmake), about 21 s per link on a 4-core
# machine, and build_e2e builds a few dozen games (about 17 minutes estimated locally), too close to CTest's default 1500 s. kit_e2e builds one game
# and keeps the default.
set_tests_properties(build_e2e PROPERTIES TIMEOUT 3600)
set_tests_properties(build_e2e PROPERTIES ENVIRONMENT "ZODIAC_EXE=$<TARGET_FILE:zodiac>;ZODIACW_EXE=$<TARGET_FILE:zodiacw>;ZODIAC_MODULE_DIR=${CMAKE_BINARY_DIR}/modules;ZODIAC_TEST_MODULE_DIR=${ZODIAC_TEST_MODULE_DIR};ZODIAC_VERSION=${PROJECT_VERSION};ZODIAC_ECHO_ARGS=$<TARGET_FILE:echo_args>;ZODIAC_VENDOR_MODULE_DIR=${ZODIAC_VENDOR_MODULE_DIR};ZODIAC_BUILD_CONFIG=$<CONFIG>;PYTHONIOENCODING=utf-8")
# The installed kit: a fresh "cmake --install" into build/<preset>/kit-test/Zodiac (the folder is emptied first, so nothing stale survives),
# then kit_e2e checks the layout and builds games with a copy of it in a folder of its own, with only the Windows system folders on PATH.
set(ZODIAC_KIT_TEST_DIR "${CMAKE_BINARY_DIR}/kit-test/Zodiac")
add_test(NAME kit_clean COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_BINARY_DIR}/kit-test")
set_tests_properties(kit_clean PROPERTIES FIXTURES_SETUP zodiac_kit_clean)
add_test(NAME kit_install COMMAND "${CMAKE_COMMAND}" --install "${CMAKE_BINARY_DIR}" --prefix "${ZODIAC_KIT_TEST_DIR}")
set_tests_properties(kit_install PROPERTIES FIXTURES_REQUIRED zodiac_kit_clean FIXTURES_SETUP zodiac_kit)
add_test(NAME kit_e2e COMMAND ${Python3_EXECUTABLE} -I -m unittest discover -v -s ${CMAKE_CURRENT_SOURCE_DIR}/e2e -p "test_kit.py")
set_tests_properties(kit_e2e PROPERTIES FIXTURES_REQUIRED zodiac_kit ENVIRONMENT "ZODIAC_KIT_DIR=${ZODIAC_KIT_TEST_DIR};ZODIAC_RELEASE_ORDER=${ZODIAC_RELEASE_ORDER};ZODIAC_MODULE_DIR=${CMAKE_BINARY_DIR}/modules;ZODIAC_TEST_MODULE_DIR=${ZODIAC_TEST_MODULE_DIR};PYTHONIOENCODING=utf-8")
endif()
