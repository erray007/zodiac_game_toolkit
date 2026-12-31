# bench_types (spec 8.4): Zodiac's string, array<T> and dictionary against AngelScript's sample add-ons, in one process.
# Built with everything so it always compiles, but not a ctest test: CI runs it on the release presets and gates its output with
# tools/check_bench.py. It is the only target that links angelscript_sample_addons; no game, module or kit file gets them.
add_executable(bench_types bench_types.cpp)
# The release configuration of the core: the types exactly as games link them.
target_link_libraries(bench_types PRIVATE zodiac_core_release angelscript_sample_addons)
zodiac_target_warnings(bench_types)
# A link map (bench_types.map beside the executable), so CI can find a function in the stripped, LTO-linked release binary and print
# its disassembly (the byte_at leaf's placement, Task 5b). Nothing ships it: bench_types is not part of the kit.
target_link_options(bench_types PRIVATE "-Wl,-Map=$<TARGET_FILE:bench_types>.map")
# The placement experiment (bench-reference.yml): -DZODIAC_BENCH_PAD=<bytes> links an unused function of that many nop bytes into the
# bench, a no-op relink that only moves code. Never set by a preset.
if(DEFINED ZODIAC_BENCH_PAD AND NOT ZODIAC_BENCH_PAD STREQUAL "0")
target_compile_definitions(bench_types PRIVATE ZODIAC_BENCH_PAD=${ZODIAC_BENCH_PAD})
endif()
# A second pad, inside the release core right after the byte_at leaf (string_binding.cpp), so that pairs of pads move code against other
# code instead of all of it by one shift. It changes the core of this tree only; no preset sets it.
if(DEFINED ZODIAC_BENCH_CORE_PAD AND NOT ZODIAC_BENCH_CORE_PAD STREQUAL "0")
set_property(SOURCE ${PROJECT_SOURCE_DIR}/src/core/types/string_binding.cpp TARGET_DIRECTORY zodiac_core_release APPEND PROPERTY COMPILE_DEFINITIONS ZODIAC_CORE_PLACEMENT_PAD=${ZODIAC_BENCH_CORE_PAD})
endif()
# The String block cache study (placement-study.yml's variants, Task 5c fix round 2): -DZODIAC_BENCH_STRING_CACHE_TOP=<bytes> compiles the
# release core's string.cpp with that largest cached block (256, or a power of two from 512 to 65536) instead of its default. It changes
# the core of this tree only; no preset sets it.
set(ZODIAC_BENCH_STRING_CACHE_TOP "" CACHE STRING "String block cache study: the largest cached block in bytes (empty: the default)")
if(NOT ZODIAC_BENCH_STRING_CACHE_TOP STREQUAL "")
set_property(SOURCE ${PROJECT_SOURCE_DIR}/src/core/types/string.cpp TARGET_DIRECTORY zodiac_core_release APPEND PROPERTY COMPILE_DEFINITIONS ZODIAC_STRING_BLOCK_CACHE_TOP=${ZODIAC_BENCH_STRING_CACHE_TOP})
endif()
# The lookup study (placement-study.yml): why dict_lookup_100000 got slower on the Xeon 6973P-C when native calls got shorter.
# -DZODIAC_BENCH_WIDE_SLOTS=ON gives the dictionary's index slots their old 16 bytes, and -DZODIAC_BENCH_LOOKUP_NOPS=<n> puts that many nops
# into each lookup, which delay no result but keep the processor from looking as far ahead. With -DZODIAC_BENCH_LOOKUP_NOPS_SKIPPED=ON they
# are jumped over: the same addresses without the work. They change the core of this tree only; no preset sets them.
# The order files in tests/bench/order (ZODIAC_RELEASE_ORDER) are this study's too: gap.txt has ZODIAC_BENCH_PAD's function behind
# CallSystemFunction, so that a pad of 4799 bytes puts the interpreter's loop and what follows it back to where they were before
# CallSystemFunction shrank, and callx64_last.txt has CallX64, which no call of the lookup runs any more, behind the others.
option(ZODIAC_BENCH_WIDE_SLOTS "Dictionary index slots of 16 bytes (the lookup study only)" OFF)
if(ZODIAC_BENCH_WIDE_SLOTS)
target_compile_definitions(zodiac_core_release PUBLIC ZODIAC_DICTIONARY_WIDE_SLOTS)
endif()
set(ZODIAC_BENCH_LOOKUP_NOPS "0" CACHE STRING "Nops in each dictionary lookup (the lookup study only)")
if(NOT ZODIAC_BENCH_LOOKUP_NOPS STREQUAL "0")
set_property(SOURCE ${PROJECT_SOURCE_DIR}/src/core/types/dictionary.cpp TARGET_DIRECTORY zodiac_core_release APPEND PROPERTY COMPILE_DEFINITIONS ZODIAC_DICTIONARY_LOOKUP_NOPS=${ZODIAC_BENCH_LOOKUP_NOPS})
endif()
option(ZODIAC_BENCH_LOOKUP_NOPS_SKIPPED "Jump over the lookup's nops (the lookup study only)" OFF)
if(ZODIAC_BENCH_LOOKUP_NOPS_SKIPPED)
set_property(SOURCE ${PROJECT_SOURCE_DIR}/src/core/types/dictionary.cpp TARGET_DIRECTORY zodiac_core_release APPEND PROPERTY COMPILE_DEFINITIONS ZODIAC_DICTIONARY_LOOKUP_NOPS_SKIPPED)
endif()
# The placement study (placement-study.yml, Task 5c): -DZODIAC_BENCH_FIXED_BASE=ON links bench_types without ASLR, so every copy of the
# file loads at its preferred base instead of a base Windows draws per image file. Windows only; never set by a preset.
option(ZODIAC_BENCH_FIXED_BASE "Link bench_types without ASLR (the placement study only)" OFF)
if(ZODIAC_BENCH_FIXED_BASE AND WIN32)
target_link_options(bench_types PRIVATE "-Wl,--disable-dynamicbase")
endif()
# bench_types carries the shipped application manifest (the Segment Heap, asInvoker; src/platform/windows/application.manifest.in), so the gate measures
# the heap every game gets. The allocator experiment's "nt" tree (top-level ZODIAC_BENCH_ALLOCATOR) leaves it out, for the NT heap; its
# mimalloc tree needs nothing here (the core carries it) and keeps the manifest.
if(WIN32 AND NOT ZODIAC_BENCH_ALLOCATOR STREQUAL "nt")
target_sources(bench_types PRIVATE $<TARGET_OBJECTS:zodiac_application_manifest>)
endif()
# bench_files: the pack code's measurements: the pack reads against disk, which CI gates (tools/bench_files_gate.py, Task 13), and the
# report-only crypto_chunk, poly1305_chunk and kdf_open. Built with everything, not a ctest test and not part of the bench_types gate.
# Like bench_types, it links the release core and carries the shipped manifest, so it measures what a game gets.
add_executable(bench_files bench_files.cpp)
target_link_libraries(bench_files PRIVATE zodiac_core_release)
zodiac_target_warnings(bench_files)
if(WIN32)
target_sources(bench_files PRIVATE $<TARGET_OBJECTS:zodiac_application_manifest>)
endif()
