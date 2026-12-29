// The rules of the keyboard (contract in input_state.hpp).
#include <core/loop/input_state.hpp>
#include <algorithm>
#include <utility>

namespace zodiac::loop {
void InputState::begin_turn(std::int64_t now_us) noexcept
{
now_us_=now_us;
if(!pieces_.empty()&&!is_alive(pieces_.front().moment)){
const auto kept=std::ranges::find_if(pieces_,[this](const Piece& piece){return is_alive(piece.moment);});
const std::size_t dropped=(kept-1)->end;
text_.erase(0,dropped);
pieces_.erase(pieces_.begin(),kept);
for(Piece& piece:pieces_)piece.end-=dropped;
}
if(pieces_.empty())text_cut_=false;
}

void InputState::add(const window::InputEvent& event)
{
using Kind=window::InputEvent::Kind;
const Moment moment{std::min(event.time_us,now_us_),turns_run_};
const std::uint16_t key=event.key;
const bool is_key=key!=0&&key<key_count;
const auto note=[&](Unread& unread){
unread.there.set(key);
unread.moments[key]=moment;
};
switch(event.kind){
case Kind::key_down:
if(!is_key)break;
held_.set(key);
note(pressed_);
break;
case Kind::key_repeat:
if(is_key&&held_[key])note(repeated_);
break;
case Kind::key_up:
if(!is_key||!held_[key])break;
held_.reset(key);
note(released_);
break;
case Kind::text:
add_text(event.text,moment);
break;
case Kind::focus_lost:
release_all();
break;
case Kind::focus_gained:
case Kind::close_request:
break;
}
}

void InputState::add_text(std::string_view text,Moment moment)
{
if(text_cut_||text.empty())return;
std::size_t length=std::min(text.size(),text_limit-text_.size());
if(length<text.size()){
text_cut_=true;
// Back to the start of the character that does not fit.
while(length>0&&(static_cast<unsigned char>(text[length])&0xC0)==0x80)--length;
if(length==0)return;
}
pieces_.push_back({moment,text_.size()+length});
try{
text_.append(text.substr(0,length));
}
catch(...){
pieces_.pop_back();
throw;
}
}

bool InputState::take(Unread& unread,std::uint16_t key) noexcept
{
const bool there=is_unread(unread,key);
if(there)unread.there.reset(key);
return there;
}

bool InputState::take_pressed(std::uint16_t key) noexcept
{
if(!take(pressed_,key))return false;
repeated_.there.reset(key);
return true;
}

bool InputState::take_repeating(std::uint16_t key) noexcept
{
return take_pressed(key)||take(repeated_,key);
}

bool InputState::take_released(std::uint16_t key) noexcept
{
return take(released_,key);
}

std::string InputState::take_text() noexcept
{
pieces_.clear();
text_cut_=false;
return std::exchange(text_,{});
}

void InputState::clear() noexcept
{
pressed_.there.reset();
repeated_.there.reset();
released_.there.reset();
text_.clear();
pieces_.clear();
text_cut_=false;
}

void InputState::release_all() noexcept
{
held_.reset();
clear();
}
}
