// zodiac::window::KeyOrigins: tells from Windows' key messages whether a key that goes down was pressed in the game's window or is held
// since before the window had the focus. It knows no Windows header, so it is tested everywhere; sdl_window.cpp feeds it.
//
// A message says whether its key was down before (bit 30), but of the virtual key, which two keys can share: both Enter keys, both Shift
// keys. So the keys are told apart by their places, the scan code and the extended bit, as SDL does. An input method also changes a key's
// code in mid-hold (VK_PROCESSKEY for the press, the key's own for the rest), and leaves its place alone.
//
// A key that was down before, and of which no message has come, is
// - a new press if another key of the same code is known to be down. Only the key pressed last repeats, so this one was pressed behind it.
// - otherwise held over. This is wrong in one case, which the messages cannot tell apart: a key is held as the focus comes and does not
//   repeat, because another was pressed behind it or because the pause before the first repeat is not over, and the second key of its code is
//   pressed. That press and its repeats are lost; the key counts when it is pressed again.
// Both rules take it that a code counts as down for Windows as long as one of its keys is held. Should Windows drop the mark when the first
// of two held keys is let go, the other one's next message would say that it was up, and a key held over would count as a press.
//
// A key whose release went to another window stays known until forget(). Threads: the window's.
#pragma once
#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>

namespace zodiac::window {
class KeyOrigins{
public:
struct Key{
// The virtual key.
std::uint8_t code;
std::uint8_t scan_code;
bool extended;
};
// Whether the key is held over; was_down is the message's bit 30.
bool goes_down(Key key,bool was_down) noexcept
{
const std::size_t place=place_of(key);
if(!was_down)held_over_.reset(place);
else if(codes_[place]==0&&std::ranges::find(codes_,key.code)==codes_.end())held_over_.set(place);
codes_[place]=key.code;
return held_over_[place];
}
void comes_up(Key key) noexcept
{
const std::size_t place=place_of(key);
codes_[place]=0;
held_over_.reset(place);
}
// When the focus goes.
void forget() noexcept
{
codes_.fill(0);
held_over_.reset();
}
private:
static constexpr std::size_t places=2*128+256;
// The on-screen keyboard may set the high bit of a scan code. A key without a scan code, which another program sent, goes by its code.
static std::size_t place_of(Key key) noexcept
{
const std::size_t scan_code=key.scan_code&0x7F;
return scan_code!=0?scan_code+(key.extended?128:0):std::size_t{256}+key.code;
}
// The code of each key that is known to be down, else 0, which is no key's.
std::array<std::uint8_t,places> codes_{};
std::bitset<places> held_over_;
};
}
