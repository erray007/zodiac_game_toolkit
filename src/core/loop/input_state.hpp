// zodiac::loop::InputState: which keys are held, and the presses, repeats, releases and typed text no script has read yet. It knows no
// window and no clock: GameHost (game_host.hpp) hands it the window's events and the times of the loop's turns.
//
// Two rules decide how long an unread press, repeat, release or character lives, for the game as a whole and not for each coroutine:
// - Reading uses it up (the take_ functions). A press counts once, however often the key went down since it was last read.
// - Unread, it is gone lifetime_us after it happened, but never before a turn in which a coroutine ran since it was added.
// It happened at its event's time, or at the turn's own time if the event claims to be later than that.
//
// Keys:
// - A key is held from its key_down to its key_up. A repeat or a release of a key that is not held says nothing: it was pressed in another
//   window, or before the focus was lost.
// - Reading a press takes the key's unread repeats with it, so the key that closed a menu does not act again behind it.
// - focus_lost lets go of every key, drops all that is unread and reports no release: the player did not let go of a key to do something.
// - A key is a key_code value from 1 to key_count-1. Any other number is never held, pressed, repeated or released.
//
// Text: the first text_limit bytes that nobody has read are kept, up to a whole character. What follows is lost until the text is read or
// all of it has got old, so what is read never has a hole. Nothing else grows, whatever comes and however long nobody reads.
//
// Costs: a turn and a question about a key are a few instructions and no allocation. The object is some 25 KB, so a game has one only once
// it opens a window. Threads: the game's thread.
#pragma once
#include <window/window_part.hpp>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace zodiac::loop {
class InputState{
public:
static constexpr std::int64_t lifetime_us=500000;
static constexpr std::size_t text_limit=4096;
static constexpr std::uint16_t key_count=512;
// The start of a turn, before its events are added; now_us is on the clock of the events' times.
void begin_turn(std::int64_t now_us) noexcept;
// ran: whether a coroutine ran in the turn, so it could have read what is there.
void end_turn(bool ran) noexcept{turns_run_+=ran;}
// Close requests and the return of the focus change nothing. Throws std::bad_alloc for a text, and that text is lost.
void add(const window::InputEvent& event);
// Whether there was one, which is then used up. take_repeating takes a press as well as repeats.
bool take_pressed(std::uint16_t key) noexcept;
bool take_repeating(std::uint16_t key) noexcept;
bool take_released(std::uint16_t key) noexcept;
// The same questions without using anything up.
bool pressed(std::uint16_t key) const noexcept{return is_unread(pressed_,key);}
bool repeating(std::uint16_t key) const noexcept{return is_unread(pressed_,key)||is_unread(repeated_,key);}
bool released(std::uint16_t key) const noexcept{return is_unread(released_,key);}
bool down(std::uint16_t key) const noexcept{return key<key_count&&held_[key];}
// The text without using it up, valid until the next call of another kind.
std::string_view text() const noexcept{return text_;}
// Reads the text and empties it.
std::string take_text() noexcept;
// Drops all that is unread; held keys stay held.
void clear() noexcept;
// As focus_lost: also when the window closes.
void release_all() noexcept;
private:
// When something unread happened, and how many turns had run a coroutine by then.
struct Moment{
std::int64_t time_us;
std::uint64_t turns_run;
};
// Of one kind, for every key.
struct Unread{
std::bitset<key_count> there;
std::array<Moment,key_count> moments;
};
// A part of the text, up to the byte end of it.
struct Piece{
Moment moment;
std::size_t end;
};
bool is_alive(const Moment& moment) const noexcept{return moment.turns_run==turns_run_||now_us_<=moment.time_us+lifetime_us;}
bool is_unread(const Unread& unread,std::uint16_t key) const noexcept{return key<key_count&&unread.there[key]&&is_alive(unread.moments[key]);}
bool take(Unread& unread,std::uint16_t key) noexcept;
void add_text(std::string_view text,Moment moment);
std::int64_t now_us_=0;
std::uint64_t turns_run_=0;
std::bitset<key_count> held_;
Unread pressed_{};
Unread repeated_{};
Unread released_{};
std::string text_;
// In the order of the text. A turn drops those in front of the first that is alive.
std::vector<Piece> pieces_;
// A text did not fit whole, so none is added behind it while any of the text before it is there.
bool text_cut_=false;
};
}
