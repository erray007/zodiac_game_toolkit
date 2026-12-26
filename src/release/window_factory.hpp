// Where a release executable gets its window from. Null in a game that excludes the window: its link leaves out zodiac_window, whose
// release_window.cpp sets this before main() when zodiac build asks the linker for the symbol zodiac_window_part.
#pragma once
#include <window/window_part.hpp>

namespace zodiac::release {
extern window::WindowPartFactory window_factory;
}
