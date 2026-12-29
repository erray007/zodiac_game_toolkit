// The keyboard functions of scripts and the enum key_code (contract in game_host.hpp and input_state.hpp). They are bound straight to the
// host, which needs no look at the engine's user data: a game asks for several keys in every pass of its loop.
#include <core/loop/game_host.hpp>
#include <core/types/array.hpp>
#include <core/types/script_guard.hpp>
#include <angelscript.h>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>

namespace zodiac::loop {
namespace {
// The names of NVGT's key codes (src/input.cpp of samtupy/nvgt) without their KEY_, in rows of neighbouring numbers. The numbers are SDL's
// scancodes, most of which are the usage numbers of USB keyboards; test_window compares each with SDL's.
struct Row{
int first;
std::string_view names;
};
constexpr Row rows[]{
{0,"UNKNOWN"},
{4,"A B C D E F G H I J K L M N O P Q R S T U V W X Y Z 1 2 3 4 5 6 7 8 9 0 RETURN ESCAPE BACK TAB SPACE MINUS EQUALS LEFTBRACKET RIGHTBRACKET"
" BACKSLASH NONUSHASH SEMICOLON APOSTROPHE GRAVE COMMA PERIOD SLASH CAPSLOCK F1 F2 F3 F4 F5 F6 F7 F8 F9 F10 F11 F12 PRINTSCREEN SCROLLLOCK"
" PAUSE INSERT HOME PAGEUP DELETE END PAGEDOWN RIGHT LEFT DOWN UP NUMLOCKCLEAR NUMPAD_DIVIDE NUMPAD_MULTIPLY NUMPAD_MINUS NUMPAD_PLUS"
" NUMPAD_ENTER NUMPAD_1 NUMPAD_2 NUMPAD_3 NUMPAD_4 NUMPAD_5 NUMPAD_6 NUMPAD_7 NUMPAD_8 NUMPAD_9 NUMPAD_0 NUMPAD_PERIOD NONUSBACKSLASH"
" APPLICATION POWER NUMPAD_EQUALS F13 F14 F15 F16 F17 F18 F19 F20 F21 F22 F23 F24 EXECUTE HELP MENU SELECT STOP AGAIN UNDO CUT COPY PASTE"
" FIND MUTE VOLUMEUP VOLUMEDOWN"},
{133,"NUMPAD_COMMA NUMPAD_EQUALSAS400 INTERNATIONAL1 INTERNATIONAL2 INTERNATIONAL3 INTERNATIONAL4 INTERNATIONAL5 INTERNATIONAL6 INTERNATIONAL7"
" INTERNATIONAL8 INTERNATIONAL9 LANG1 LANG2 LANG3 LANG4 LANG5 LANG6 LANG7 LANG8 LANG9 ALTERASE SYSREQ CANCEL CLEAR SDL_PRIOR RETURN2"
" SEPARATOR OUT OPER CLEARAGAIN CRSEL EXSEL"},
{176,"NUMPAD_00 NUMPAD_000 THOUSANDSSEPARATOR DECIMALSEPARATOR CURRENCYUNIT CURRENCYSUBUNIT NUMPAD_LEFTPAREN NUMPAD_RIGHTPAREN"
" NUMPAD_LEFTBRACE NUMPAD_RIGHTBRACE NUMPAD_TAB NUMPAD_BACKSPACE NUMPAD_A NUMPAD_B NUMPAD_C NUMPAD_D NUMPAD_E NUMPAD_F NUMPAD_XOR"
" NUMPAD_POWER NUMPAD_PERCENT NUMPAD_LESS NUMPAD_GREATER NUMPAD_AMPERSAND NUMPAD_DBLAMPERSAND NUMPAD_VERTICALBAR NUMPAD_DBLVERTICALBAR"
" NUMPAD_COLON NUMPAD_HASH NUMPAD_SPACE NUMPAD_AT NUMPAD_EXCLAM NUMPAD_MEMSTORE NUMPAD_MEMRECALL NUMPAD_MEMCLEAR NUMPAD_MEMADD"
" NUMPAD_MEMSUBTRACT NUMPAD_MEMMULTIPLY NUMPAD_MEMDIVIDE NUMPAD_PLUSMINUS NUMPAD_CLEAR NUMPAD_CLEARENTRY NUMPAD_BINARY NUMPAD_OCTAL"
" NUMPAD_DECIMAL NUMPAD_HEXADECIMAL"},
{224,"LCTRL LSHIFT LALT LGUI RCTRL RSHIFT RALT RGUI"},
{257,"MODE SLEEP"},
{262,"MEDIA_PLAY"},
{265,"MEDIA_FAST_FORWARD MEDIA_REWIND MEDIA_NEXT_TRACK MEDIA_PREVIOUS_TRACK MEDIA_STOP MEDIA_EJECT"},
{272,"MEDIA_SELECT"},
{280,"AC_SEARCH AC_HOME AC_BACK AC_FORWARD AC_STOP AC_REFRESH AC_BOOKMARKS SOFTLEFT SOFTRIGHT CALL ENDCALL"},
};

void check(int result,const char* declaration)
{
if(result<0)throw std::runtime_error(std::string("cannot register \"")+declaration+"\" (angelscript error "+std::to_string(result)+")");
}
void register_key_codes(asIScriptEngine* engine)
{
check(engine->RegisterEnum("key_code"),"enum key_code");
std::string name;
for(const Row& row:rows){
int value=row.first;
for(std::string_view left=row.names;!left.empty();++value){
const std::size_t length=std::min(left.find(' '),left.size());
name.assign("KEY_").append(left.substr(0,length));
check(engine->RegisterEnumValue("key_code",name.c_str(),value),name.c_str());
left.remove_prefix(std::min(length+1,left.size()));
}
}
}
// key as InputState counts them; 0, which is no key, for a number outside.
std::uint16_t key_number(int key) noexcept
{
return key>0&&key<InputState::key_count?static_cast<std::uint16_t>(key):std::uint16_t{0};
}
}

bool GameHost::key_pressed(int key) noexcept
{
return input_&&input_->take_pressed(key_number(key));
}

bool GameHost::key_repeating(int key) noexcept
{
return input_&&input_->take_repeating(key_number(key));
}

bool GameHost::key_released(int key) noexcept
{
return input_&&input_->take_released(key_number(key));
}

bool GameHost::key_down(int key) const noexcept
{
return input_&&input_->down(key_number(key));
}

bool GameHost::key_up(int key) const noexcept
{
return !key_down(key);
}

ScriptArray* GameHost::keys_that(bool (InputState::*answer)(std::uint16_t) const noexcept,bool (InputState::*take)(std::uint16_t) noexcept) const noexcept
{
if(!input_)return ScriptArray::create(key_array_);
int count=0;
for(std::uint16_t key=1;key<InputState::key_count;++key)count+=((*input_).*answer)(key);
// All the memory first: without it, nothing is used up.
ScriptArray* const keys=ScriptArray::create(key_array_,count);
if(!keys)return nullptr;
int index=0;
for(std::uint16_t key=1;index<count;++key){
if(!((*input_).*answer)(key))continue;
*static_cast<int*>(keys->at(index++))=key;
if(take)((*input_).*take)(key);
}
return keys;
}

ScriptArray* GameHost::keys_pressed() noexcept
{
return keys_that(&InputState::pressed,&InputState::take_pressed);
}

ScriptArray* GameHost::keys_repeating() noexcept
{
return keys_that(&InputState::repeating,&InputState::take_repeating);
}

ScriptArray* GameHost::keys_released() noexcept
{
return keys_that(&InputState::released,&InputState::take_released);
}

ScriptArray* GameHost::keys_down() const noexcept
{
return keys_that(&InputState::down,nullptr);
}

String GameHost::get_characters() noexcept
{
try{
if(input_){
// The memory first, as for the lists.
String text=well_formed(input_->text());
input_->take_text();
return text;
}
}
catch(...){
raise_current_exception();
}
return String();
}

void GameHost::clear_input() noexcept
{
if(input_)input_->clear();
}

void register_keyboard(asIScriptEngine* engine,GameHost& host)
{
register_key_codes(engine);
host.has_keyboard_=true;
const auto function=[&](const char* declaration,const asSFuncPtr& pointer){
check(engine->RegisterGlobalFunction(declaration,pointer,asCALL_THISCALL_ASGLOBAL,&host),declaration);
};
// int as in NVGT, so games brought over from it compile; a key_code becomes one by itself.
function("bool key_pressed(int key)",asMETHOD(GameHost,key_pressed));
function("bool key_repeating(int key)",asMETHOD(GameHost,key_repeating));
function("bool key_released(int key)",asMETHOD(GameHost,key_released));
function("bool key_down(int key)",asMETHOD(GameHost,key_down));
function("bool key_up(int key)",asMETHOD(GameHost,key_up));
function("array<int>@ keys_pressed()",asMETHOD(GameHost,keys_pressed));
function("array<int>@ keys_repeating()",asMETHOD(GameHost,keys_repeating));
function("array<int>@ keys_released()",asMETHOD(GameHost,keys_released));
function("array<int>@ keys_down()",asMETHOD(GameHost,keys_down));
function("string get_characters()",asMETHOD(GameHost,get_characters));
function("void clear_input()",asMETHOD(GameHost,clear_input));
// The functions above keep the type.
host.key_array_=engine->GetTypeInfoByDecl("array<int>");
if(!host.key_array_)throw std::runtime_error("cannot register the keyboard: array<int> is not available");
}
}
