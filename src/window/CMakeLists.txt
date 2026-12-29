# zodiac_window: the game's window on SDL (window_part.hpp), the only code of Zodiac that knows SDL. zodiac links it; a game links the
# archive and SDL's (both staged in lib/release) unless it excludes the window. release_window.cpp is a separate archive member that only
# such a game's link asks for (zodiac_window_part, src/cli/build_command.cpp).
add_library(zodiac_window STATIC window_part.hpp sdl_window.cpp release_window.cpp)
target_link_libraries(zodiac_window PUBLIC zodiac_core)
target_link_libraries(zodiac_window PRIVATE SDL3::SDL3-static)
if(WIN32)
target_sources(zodiac_window PRIVATE key_origins.hpp session_guard.cpp session_guard.hpp)
else()
target_sources(zodiac_window PRIVATE wayland_content.cpp wayland_content.hpp)
endif()
zodiac_target_warnings(zodiac_window)
