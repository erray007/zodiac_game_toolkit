# cmake -DEXE=<bench_types.exe> -DMAP=<its link map> -DOBJDUMP=<llvm-objdump> -P check_find_string.cmake
#
# The layout that find_string (core/types/array_fast_paths.cpp) asks of its six search loops, read from a Windows release link, where it comes
# out of link-time code generation and not of the source alone: each loop starts on a 64-byte boundary, is entered by falling into it, and
# ends with its one jump back, within those 64 bytes. A search whose loop was spread over several lines changed its speed by up to 19 % on
# the EPYC 7763 whenever other code moved it, which only a benchmark on that processor shows.
# A loop that the compiler turned around (its end first, several jumps to it) or moved off its boundary counts as missing. If a new compiler
# does that, look at the code and at the benchmarks: that is a question of speed only.
# A script run with -P has no policy version of its own, and before CMake 4 if() then takes a quoted text for the variable of that name.
cmake_minimum_required(VERSION 3.25)
foreach(variable EXE MAP OBJDUMP)
if(NOT DEFINED ${variable} OR NOT EXISTS "${${variable}}")
message(FATAL_ERROR "check_find_string: ${variable} is not a file: \"${${variable}}\"")
endif()
endforeach()
set(wanted 6)
file(STRINGS "${MAP}" lines REGEX "\\(\\.text\\$_ZN6zodiac12_GLOBAL__N_111find_stringE")
list(LENGTH lines count)
if(NOT count EQUAL 1 OR NOT lines MATCHES "^ *([0-9a-f]+) +([0-9a-f]+) ")
message(FATAL_ERROR "check_find_string: ${MAP} has ${count} sections of find_string, not one")
endif()
# The image is linked for the default base, and the map's addresses are relative to it.
math(EXPR begin "0x140000000+0x${CMAKE_MATCH_1}" OUTPUT_FORMAT HEXADECIMAL)
math(EXPR end "${begin}+0x${CMAKE_MATCH_2}" OUTPUT_FORMAT HEXADECIMAL)
execute_process(COMMAND "${OBJDUMP}" -d --no-show-raw-insn "--start-address=${begin}" "--stop-address=${end}" "${EXE}" OUTPUT_VARIABLE code COMMAND_ERROR_IS_FATAL ANY)
# Every conditional jump back, by its target.
string(REGEX MATCHALL "[0-9a-f]+:[ \t]+j[a-z]+[ \t]+0x[0-9a-f]+" jumps "${code}")
set(targets "")
foreach(jump IN LISTS jumps)
string(REGEX MATCH "^([0-9a-f]+):[ \t]+(j[a-z]+)[ \t]+(0x[0-9a-f]+)$" jump "${jump}")
set(at "0x${CMAKE_MATCH_1}")
set(target "${CMAKE_MATCH_3}")
if(NOT CMAKE_MATCH_2 STREQUAL "jmp" AND target LESS at)
list(APPEND targets "${target}")
set(from_${target} "${at}")
endif()
endforeach()
set(good 0)
set(unique ${targets})
list(REMOVE_DUPLICATES unique)
foreach(target IN LISTS unique)
set(same ${targets})
list(FILTER same INCLUDE REGEX "^${target}$")
list(LENGTH same jumps_to)
math(EXPR offset "${target}%64")
# A conditional jump this short has two bytes.
math(EXPR length "${from_${target}}+2-${target}")
if(offset EQUAL 0 AND jumps_to EQUAL 1 AND length LESS_EQUAL 64)
math(EXPR good "${good}+1")
endif()
endforeach()
if(NOT good EQUAL wanted)
message(FATAL_ERROR "check_find_string: ${good} of ${wanted} search loops of find_string lie within 64 bytes from a 64-byte boundary and have one jump back:\n${code}")
endif()
message(STATUS "check_find_string: the ${good} search loops of find_string lie within 64 bytes from a 64-byte boundary")
