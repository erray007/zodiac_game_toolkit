# cmake -DMAP=<a release link's map> -DORDER=<order file> -P check_release_order.cmake
#
# test_release_order runs it on bench_types' map and test_linker on those of the games it links: a Windows release link starts .text with exactly the functions of the order file, in its order
# (ZODIAC_RELEASE_ORDER, cmake/ZodiacReleaseFlags.cmake), so none was renamed, inlined away or left where other code moves it.
# A script run with -P has no policy version of its own, and before CMake 4 if() then takes a quoted text for the variable of that name.
cmake_minimum_required(VERSION 3.25)
foreach(variable MAP ORDER)
if(NOT DEFINED ${variable} OR NOT EXISTS "${${variable}}")
message(FATAL_ERROR "check_release_order: ${variable} is not a file: \"${${variable}}\"")
endif()
endforeach()
file(STRINGS "${ORDER}" wanted REGEX "^[^#]")
list(LENGTH wanted count)
if(count EQUAL 0)
message(FATAL_ERROR "check_release_order: ${ORDER} names no function")
endif()
file(STRINGS "${MAP}" lines LIMIT_COUNT ${count} REGEX "\\(\\.text[^)]*\\)$")
set(found "")
foreach(line IN LISTS lines)
string(REGEX REPLACE "^.*\\(\\.text\\$?([^)]*)\\)$" "\\1" name "${line}")
list(APPEND found "${name}")
endforeach()
if(NOT found STREQUAL wanted)
list(JOIN found "\n" found)
list(JOIN wanted "\n" wanted)
message(FATAL_ERROR "check_release_order: .text of ${MAP} starts with\n${found}\nnot with the functions of ${ORDER}:\n${wanted}")
endif()
message(STATUS "check_release_order: .text of ${MAP} starts with the ${count} functions of ${ORDER}")
