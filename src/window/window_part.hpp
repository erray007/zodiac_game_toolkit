// zodiac::window::WindowPart: the game's one window, the events that come through it, and the clipboard, behind an interface that names no
// library. The core (core/loop/game_host.hpp) drives it and gets it from a factory, so a game that excludes the window links neither
// this library nor SDL. make_window_part, the factory of this library (zodiac_window), makes the part on SDL3 (sdl_window.cpp).
// - Making the part does nothing yet: show() starts what it needs, and close() stops all of it again, except on Windows
//   what the last point below needs. show() works again after close().
// - show() opens the window or changes the title of the open one. title is UTF-8 without a zero character. On failure nothing is open
//   that was not open before, and the error is the reason, one line without a full stop.
// - is_active(): the window has the keyboard focus, as of the last poll() or show().
// - poll() takes in what has happened since the last one and appends it to out, oldest first. Events of a closed window are lost.
// - Keys are told as places on the keyboard, whatever the layout: key is a key_code value (core/loop/keyboard_binding.cpp), or a number from 1
//   to 511 that has no name; a key the system gives no place to is not told. A key that was already held when the window got the focus is not
//   told as pressed when the system repeats it (known on Windows only, see sdl_window.cpp). So a key_repeat or key_up may come for a key
//   whose key_down never came; it means nothing then. When the focus goes, key_up events for all held keys may come before focus_lost.
// - Texts are what the player's layout, its dead keys and input methods make of the keys, without the control characters of Enter, Tab,
//   Backspace and Ctrl with a letter.
// - A close_request is only told: the window stays open whatever asked for it.
// - The clipboard needs the open window; without one the text is empty and set_clipboard_text fails. Texts are UTF-8 without a zero
//   character. What clipboard_text returns comes from other programs and may hold anything else.
// - sleep_until() returns at deadline_us on platform::monotonic_us's clock, as exactly as platform::Sleeper, or at once when an event
//   arrives, is still untaken, or wake() is called. It may also end for something poll() then says nothing about.
// - Where the system has announced that it is about to end the program (Windows shutting down), the part keeps it waiting for about 4
//   seconds from the close_request that tells so, or until the part is destroyed if that comes first. close() does not end that time, so
//   the owner destroys the part only when everything is saved. This holds from the first show() on, also while no window is open; then
//   there is no close_request. The window works as always meanwhile, and goes on doing so when the system calls the end off.
// Threads: everything on the game's thread, the one that calls show() first, except wake().
#pragma once
#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace zodiac::window {
struct InputEvent{
enum class Kind:std::uint8_t{key_down,key_repeat,key_up,text,focus_gained,focus_lost,close_request};
Kind kind;
// The key's key_code value, for the three key kinds.
std::uint16_t key=0;
// UTF-8, Kind::text only.
std::string text;
// On platform::monotonic_us's clock.
std::int64_t time_us=0;
};
class WindowPart{
public:
virtual ~WindowPart()=default;
virtual std::expected<void,std::string> show(std::string_view title)=0;
virtual void close() noexcept=0;
virtual bool is_open() const noexcept=0;
virtual bool is_active() const noexcept=0;
virtual std::string clipboard_text()=0;
virtual bool set_clipboard_text(const std::string& text)=0;
virtual void poll(std::vector<InputEvent>& out)=0;
virtual void sleep_until(std::int64_t deadline_us) noexcept=0;
// From any thread: ends the current sleep, or the next one.
virtual void wake() noexcept=0;
};
using WindowPartFactory=std::unique_ptr<WindowPart>(*)();
std::unique_ptr<WindowPart> make_window_part();
}
