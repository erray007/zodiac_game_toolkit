// zodiac::loop::GameHost: the LoopHost of a running game, on the system's clock. It sleeps with platform::Sleeper, and through the window
// part once there is one. register_window gives scripts the window and clipboard functions on it.
//
// The window part comes from a factory (window/window_part.hpp), called by the first show_window and never before, so a game that opens
// no window pays nothing for being able to. The part then stays until the host goes; the window itself opens and closes.
//
// The script functions:
// - show_window opens the window, or renames the open one. When that fails it returns false and reports
//   "warning: show_window() cannot open the window: <reason>", but the same reason only once in a row, since a loop may try again and again.
//   Before main() starts it raises "show_window() cannot be used before main() starts"; once the game is over it fails like that, with the
//   reason "the game has ended".
// - A title keeps to one line: control characters (U+0000 to U+001F and U+007F to U+009F) and the separators U+2028 and U+2029 become
//   spaces, and bytes that are no UTF-8 become U+FFFD.
// - window_close_requested is true once after the player asked to close the window, however often they asked since the last call. Nothing
//   else happens. Closing the window forgets a request nobody has read.
// - The clipboard works while the window is open, but not while Windows is shutting down (window_part.hpp).
//   clipboard_get_text gives line breaks as "\n" and U+FFFD for bytes that are no UTF-8; clipboard_set_text refuses text that is no UTF-8
//   or holds a zero character, and then leaves the clipboard as it was.
//
// end_game() closes the window: a game's window does not outlive its run, however it ends. When Windows is shutting down it keeps Windows
// waiting nevertheless until the host is destroyed (window_part.hpp), so the host goes behind everything a game may still save in.
// Threads: the game's thread, except wake().
#pragma once
#include <core/loop/scheduler.hpp>
#include <core/types/string.hpp>
#include <platform/sleeper.hpp>
#include <window/window_part.hpp>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class asIScriptEngine;

namespace zodiac {
class Diagnostics;
}
namespace zodiac::loop {
class GameHost final:public LoopHost{
public:
explicit GameHost(Diagnostics& diagnostics) noexcept:diagnostics_(diagnostics){}
// Before the first show_window; null means there is no window.
void set_window_part(window::WindowPartFactory factory) noexcept{factory_=factory;}

std::int64_t now_us() noexcept override;
void begin_turn(std::int64_t now_us) noexcept override;
void end_turn(bool) noexcept override{}
void sleep_until(std::int64_t deadline_us) noexcept override;
void wake() noexcept override;

// refusal: why no window may open now, or null.
bool show_window(const String& title,const char* refusal);
void close_window() noexcept;
bool is_window_active() const noexcept;
bool window_close_requested() noexcept;
String clipboard_text();
bool set_clipboard_text(const String& text);

void end_game() noexcept;
private:
bool is_open() const noexcept{return part_&&part_->is_open();}
Diagnostics& diagnostics_;
platform::Sleeper sleeper_;
window::WindowPartFactory factory_=nullptr;
std::unique_ptr<window::WindowPart> part_;
// part_ for wake(), which may run while the first show_window makes it.
std::atomic<window::WindowPart*> shared_part_{nullptr};
// A wake() no sleep has begun after. The sleep that takes it ends at once, so none is lost between the two ways to sleep.
std::atomic<bool> woken_{false};
bool close_requested_=false;
std::string last_failure_;
std::vector<window::InputEvent> events_;
};
// Registers show_window, close_window, is_window_active, window_close_requested, clipboard_get_text and clipboard_set_text on host.
// scheduler says whether main() has started. After register_loop. Throws std::runtime_error naming the declaration when the engine
// refuses one.
void register_window(asIScriptEngine* engine,GameHost& host,Scheduler& scheduler);
}
