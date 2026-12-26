// Gives a release executable its window (release/window_factory.hpp). Only in a link that asks for zodiac_window_part.
#include <release/window_factory.hpp>

extern "C" {
extern const bool zodiac_window_part;
const bool zodiac_window_part=(zodiac::release::window_factory=&zodiac::window::make_window_part,true);
}
