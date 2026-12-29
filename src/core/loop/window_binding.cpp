// GameHost and the window and clipboard functions of scripts (contract in game_host.hpp).
#include <core/loop/game_host.hpp>
#include <core/diagnostics.hpp>
#include <core/text.hpp>
#include <core/types/script_guard.hpp>
#include <platform/clock.hpp>
#include <angelscript.h>
#include <stdexcept>
#include <utility>

namespace zodiac::loop {
namespace {
// Engine user data slots of the host and its scheduler (Zodiac's own slots spell their owner).
constexpr asPWORD host_slot=0x5A57494E;
constexpr asPWORD scheduler_slot=0x5A574C50;
// How many events the host keeps memory for between two turns.
constexpr std::size_t kept_events=256;

// The control characters of Unicode (general category Cc) and its line and paragraph separators.
bool is_control_or_break(char32_t code) noexcept
{
return code<0x20||(code>=0x7F&&code<0xA0)||code==0x2028||code==0x2029;
}
std::string title_of(const String& text)
{
String title;
const int length=text.length();
for(int i=0;i<length;++i){
const char32_t code=*text.code_at(i);
title.append(is_control_or_break(code)?U' ':code);
}
return std::string(title.bytes());
}
}

String well_formed(std::string_view bytes)
{
String text(bytes);
if(text.is_ascii())return text;
String result;
const int length=text.length();
for(int i=0;i<length;++i)result.append(*text.code_at(i));
return result;
}

std::int64_t GameHost::now_us() noexcept
{
return platform::monotonic_us();
}

void GameHost::begin_turn(std::int64_t now_us) noexcept
{
if(!is_open())return;
if(input_)input_->begin_turn(now_us);
try{
part_->poll(events_);
}
catch(...){
// Out of memory: what was read before it counts.
}
if(events_.empty())return;
for(const window::InputEvent& event:events_){
if(event.kind==window::InputEvent::Kind::close_request)close_requested_=true;
if(!input_)continue;
try{
input_->add(event);
}
catch(...){
// Out of memory: this text is lost, not the events behind it.
}
}
events_.clear();
// A burst, such as the keys of a long stretch without a turn, does not keep its memory.
if(events_.capacity()>kept_events)std::vector<window::InputEvent>().swap(events_);
}

void GameHost::end_turn(bool ran) noexcept
{
if(input_)input_->end_turn(ran);
}

void GameHost::sleep_until(std::int64_t deadline_us) noexcept
{
if(woken_.exchange(false))return;
if(is_open())part_->sleep_until(deadline_us);
else sleeper_.sleep_until(deadline_us);
}

void GameHost::wake() noexcept
{
// The flag first: a sleep that begins without seeing it began after its part was shared, so one of the two below ends it.
woken_.store(true);
sleeper_.wake();
if(window::WindowPart* const part=shared_part_.load())part->wake();
}

bool GameHost::show_window(const String& title,const char* refusal)
{
std::expected<void,std::string> shown;
if(refusal)shown=std::unexpected(std::string(refusal));
else{
if(has_keyboard_&&!input_)input_=std::make_unique<InputState>();
if(!part_){
part_=factory_();
shared_part_.store(part_.get());
}
shown=part_->show(title_of(title));
}
if(shown){
last_failure_.clear();
return true;
}
if(shown.error()!=last_failure_){
diagnostics_.report(ZODIAC_LOG_WARNING,"warning: show_window() cannot open the window: "+shown.error());
last_failure_=std::move(shown.error());
}
return false;
}

void GameHost::close_window() noexcept
{
if(part_)part_->close();
if(input_)input_->release_all();
close_requested_=false;
}

bool GameHost::is_window_active() const noexcept
{
return is_open()&&part_->is_active();
}

bool GameHost::window_close_requested() noexcept
{
return std::exchange(close_requested_,false);
}

String GameHost::clipboard_text()
{
if(!is_open())return String();
std::string text=part_->clipboard_text();
std::size_t kept=0;
for(std::size_t i=0;i<text.size();++i)if(text[i]!='\r'||i+1==text.size()||text[i+1]!='\n')text[kept++]=text[i];
text.resize(kept);
return well_formed(text);
}

bool GameHost::set_clipboard_text(const String& text)
{
if(!is_open())return false;
const std::string_view bytes=text.bytes();
if(bytes.find('\0')!=std::string_view::npos||well_formed(bytes).bytes()!=bytes)return false;
return part_->set_clipboard_text(std::string(bytes));
}

void GameHost::end_game() noexcept
{
close_window();
last_failure_.clear();
}

namespace {
// Only called by scripts, so a context is active.
GameHost& active_host() noexcept
{
return *static_cast<GameHost*>(asGetActiveContext()->GetEngine()->GetUserData(host_slot));
}
bool show_window(const String& title)
{
const Scheduler& scheduler=*static_cast<const Scheduler*>(asGetActiveContext()->GetEngine()->GetUserData(scheduler_slot));
if(scheduler.before_main()){
raise_script_exception("show_window() cannot be used before main() starts");
return false;
}
return active_host().show_window(title,scheduler.is_over()?"the game has ended":nullptr);
}
void close_window() noexcept
{
active_host().close_window();
}
bool is_window_active() noexcept
{
return active_host().is_window_active();
}
bool window_close_requested() noexcept
{
return active_host().window_close_requested();
}
String clipboard_get_text()
{
return active_host().clipboard_text();
}
bool clipboard_set_text(const String& text)
{
return active_host().set_clipboard_text(text);
}
}

void register_window(asIScriptEngine* engine,GameHost& host,Scheduler& scheduler)
{
engine->SetUserData(&host,host_slot);
engine->SetUserData(&scheduler,scheduler_slot);
const auto function=[engine](const char* declaration,const asSFuncPtr& pointer){
const int result=engine->RegisterGlobalFunction(declaration,pointer,asCALL_CDECL);
if(result<0)throw std::runtime_error(std::string("cannot register \"")+declaration+"\" (angelscript error "+std::to_string(result)+")");
};
function("bool show_window(const string &in title)",asFUNCTION(guarded<&show_window>::call));
function("void close_window()",asFUNCTION(close_window));
function("bool is_window_active()",asFUNCTION(is_window_active));
function("bool window_close_requested()",asFUNCTION(window_close_requested));
function("string clipboard_get_text()",asFUNCTION(guarded<&clipboard_get_text>::call));
function("bool clipboard_set_text(const string &in text)",asFUNCTION(guarded<&clipboard_set_text>::call));
}
}
