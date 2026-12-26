// zodiac::window::WindowPart: the game's one window, the events that come through it, and the clipboard, behind an interface that names no
// library. The core (core/loop/game_host.hpp) drives it and gets it from a factory, so a game that excludes the window links neither
// this library nor SDL. make_window_part, the factory of this library (zodiac_window), makes the part on SDL3 (sdl_window.cpp).
// - Making the part does nothing yet: show() starts what it needs, and close() stops all of it again (at a shutdown later, see below).
//   show() works again after close().
// - show() opens the window or changes the title of the open one. title is UTF-8 without a zero character. On failure nothing is open
//   that was not open before, and the error is the reason, one line without a full stop.
// - is_active(): the window has the keyboard focus, as of the last poll() or show().
// - poll() takes in what has happened since the last one and appends it to out, oldest first. Events of a closed window are lost.
// - A close_request is only told: the window stays open whatever asked for it.
// - The clipboard needs the open window; without one the text is empty and set_clipboard_text fails. Texts are UTF-8 without a zero
//   character. What clipboard_text returns comes from other programs and may hold anything else.
// - sleep_until() returns at deadline_us on platform::monotonic_us's clock, as exactly as platform::Sleeper, or at once when an event
//   arrives, is still untaken, or wake() is called. It may also end for something poll() then says nothing about.
// - Where the system has announced that it is about to end the program (Windows shutting down), the part keeps it waiting for about 4
//   seconds from the close_request that tells so, or until the part is destroyed if that comes first. close() does not end that time: a
//   window closed meanwhile may stay on the screen, though is_open() is false, so the owner destroys the part only when everything is
//   saved. poll() and sleep_until() are for a closed window too: they let such a window go once the time is over. Until then the
//   clipboard is as without a window. Very rarely the system does not wait (sdl_window.cpp, answer_sent_messages).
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
