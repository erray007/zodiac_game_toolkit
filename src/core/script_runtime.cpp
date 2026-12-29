#include <core/script_runtime.hpp>
#include <core/diagnostics.hpp>
#include <core/path_utf8.hpp>
#include <core/project_file.hpp>
#include <core/text.hpp>
#include <core/library/library.hpp>
#if !defined(ZODIAC_RELEASE)
#include <core/loop/watchdog.hpp>
#include <optional>
#endif
#include <core/types/array.hpp>
#include <core/types/dictionary.hpp>
#include <core/types/string_binding.hpp>
#include <core/vfs/files.hpp>
#include <platform/stop_requests.hpp>
#include <angelscript.h>
#include <scriptbuilder/scriptbuilder.h>
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <fstream>
#include <ios>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace zodiac {
namespace {
namespace fs=std::filesystem;
constexpr const char* kModuleName="main";
// Ends a runtime error from stripped bytecode, which names no line.
constexpr std::string_view line_unknown=" (line unknown)";
fs::path from_utf8(std::string_view text)
{
return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()),text.size()));
}
void append_number(std::string& text,int value)
{
char digits[16];
const auto end=std::to_chars(digits,digits+sizeof digits,value).ptr;
text.append(digits,end);
}
// Reads a whole file in one allocation. The error is the system's reason.
std::expected<std::string,std::string> read_file(const fs::path& path)
{
std::error_code error;
const std::uintmax_t size=fs::file_size(path,error);
if(error)return std::unexpected(error_text(error));
errno=0;
std::ifstream in(path,std::ios::binary);
if(!in.is_open()){
const int code=errno;
return std::unexpected(code?error_text(std::error_code(code,std::generic_category())):std::string("the file cannot be opened"));
}
std::string text;
text.resize_and_overwrite(static_cast<std::size_t>(size),[&in](char* buffer,std::size_t count){
in.read(buffer,static_cast<std::streamsize>(count));
return static_cast<std::size_t>(in.gcount());
});
if(in.bad())return std::unexpected(std::string("the file cannot be read"));
return text;
}
std::string_view without_bom(std::string_view text) noexcept
{
if(text.starts_with("\xEF\xBB\xBF"))text.remove_prefix(3);
return text;
}
asIScriptEngine* create_engine()
{
// Must precede engine creation so script threads can be used later; paired with asUnprepareMultithread in the destructor.
asPrepareMultithread();
asIScriptEngine* engine=asCreateScriptEngine();
if(!engine){
asUnprepareMultithread();
throw std::runtime_error("cannot create the AngelScript engine");
}
return engine;
}
// Collects SaveByteCode output in a string.
class StringWriteStream final:public asIBinaryStream{
public:
explicit StringWriteStream(std::string& out) noexcept:out_(out){}
int Write(const void* ptr,asUINT size) override
{
if(!size)return 0;
try{
out_.append(static_cast<const char*>(ptr),size);
return 0;
}
catch(...){
return -1;
}
}
int Read(void*,asUINT) override{return -1;}
private:
std::string& out_;
};
// Feeds LoadByteCode from a view. A read past the end zero-fills the destination and fails, which makes the load fail instead of reading outside the view.
class StringReadStream final:public asIBinaryStream{
public:
explicit StringReadStream(std::string_view bytes) noexcept:rest_(bytes){}
int Read(void* ptr,asUINT size) override
{
if(size>rest_.size()){
std::memset(ptr,0,size);
rest_={};
return -1;
}
if(size){
std::memcpy(ptr,rest_.data(),size);
rest_.remove_prefix(size);
}
return 0;
}
int Write(const void*,asUINT) override{return -1;}
private:
std::string_view rest_;
};
// Appends "namespace::Object::name" of a script function.
void append_function_name(std::string& text,const asIScriptFunction& function)
{
const char* space=function.GetNamespace();
if(space&&*space)text.append(space).append("::");
if(const char* object=function.GetObjectName())text.append(object).append("::");
text.append(function.GetName());
}
}

struct RuntimeCallbacks{
static void message(const asSMessageInfo* info,void* runtime)
{
static_cast<ScriptRuntime*>(runtime)->on_message(*info);
}
static int include(const char* include,const char* from,CScriptBuilder* builder,void* runtime)
{
try{
return static_cast<ScriptRuntime*>(runtime)->on_include(include,from,*builder);
}
catch(...){
return -1;
}
}
};

ScriptRuntime::ScriptRuntime(Diagnostics& diagnostics,ModuleSearchPaths search_paths)
:diagnostics_(diagnostics),search_paths_(std::move(search_paths)),loop_host_(diagnostics),engine_(create_engine()),host_(engine_),loop_(engine_,diagnostics,loop_host_)
{
engine_->SetMessageCallback(asFUNCTION(RuntimeCallbacks::message),this,asCALL_CDECL);
// Zodiac's array first: string's split and join use array<string>; the dictionary after both, since keys() returns
// array<string>. The sample dictionary add-on is not registered (it keys on std::string; Zodiac's dictionary replaces it).
// The random numbers right after the array: they add random_choice to array<T>, which the engine only allows before the
// first instance (string's array<string>) exists. Then the rest of the library (the sample maths add-on is not registered
// either; register_math replaces it), and the time library, whose date_time.to_string returns a string. The files come after
// time: file_modified returns a date_time, and the lists array<string>.
register_array(engine_);
register_random(engine_);
register_string(engine_);
register_dictionary(engine_);
register_math(engine_);
register_time(engine_);
register_files(engine_,vfs_);
register_pack(engine_,vfs_);
register_system(engine_,system_);
register_exception_helpers(engine_);
loop::register_loop(engine_,loop_);
loop_.set_exception_report([this](asIScriptContext& context){report_exception(context);});
host_.set_log_handler([this](zodiac_log_level level,std::string_view message){diagnostics_.report(level,message);});
// Plugins read the game's files through the same Vfs as scripts (plugin.h, VFS rules); vfs_ outlives host_.
host_.set_vfs(&vfs_);
vfs_.set_log([this](zodiac_log_level level,std::string_view message){diagnostics_.report(level,message);});
}

void ScriptRuntime::set_release_pack(std::shared_ptr<pack::PackStorage> storage,std::string name)
{
zodiac::set_release_pack(engine_,std::move(storage),std::move(name));
}

ScriptRuntime::~ScriptRuntime()
{
// Release every script-held object before shutdown_module runs (plugin.h lifetime rules): the context, then the script module
// with its global variables, then a full garbage collection for objects kept alive only by reference cycles.
loop_.release();
main_=nullptr;
if(asIScriptModule* module=engine_->GetModule(kModuleName,asGM_ONLY_IF_EXISTS))module->Discard();
engine_->GarbageCollect(asGC_FULL_CYCLE);
registry_.shutdown_all();
engine_->ShutDownAndRelease();
asUnprepareMultithread();
}

void ScriptRuntime::on_message(const asSMessageInfo& info) noexcept
{
const std::string_view section=info.section?info.section:"";
const std::string_view message=info.message?info.message:"";
const auto report=[this](zodiac_log_level level,std::string line,bool without_line){
if(held_messages_)held_messages_->push_back({level,std::move(line),without_line});
else diagnostics_.report(level,line);
};
try{
if(info.type==asMSGTYPE_INFORMATION){
// Compiler information messages ("Compiling void main()") are noise for screen-reader users, so they are not reported. One is not
// noise: "Exception '<text>' in '<function>'", the reason after "Failed to initialize global variable".
constexpr std::string_view before="Exception '";
if(!message.starts_with(before))return;
std::string_view text=message.substr(before.size());
// A message too long for the engine is cut and may have lost its end (cmake/patches/angelscript-long-format.patch).
if(const std::size_t end=text.rfind("' in '");end!=std::string_view::npos)text=text.substr(0,end);
// The functions the engine generates to create an array's objects have no place in a script, so what fails in them is reported at the
// variable whose first value they were called for.
const bool placed=!section.empty();
const int row=placed?info.row:failed_variable_row_;
report(ZODIAC_LOG_ERROR,runtime_error_line(placed?info.section:failed_variable_section_.c_str(),row,text),row<=0);
return;
}
if(message.starts_with("Failed to initialize global variable '")){
failed_variable_section_=section;
failed_variable_row_=info.row;
}
const bool error=info.type==asMSGTYPE_ERROR;
std::string line;
line.reserve(section.size()+message.size()+32);
if(!section.empty()){
line.append(section);
if(info.row>0){
line.push_back(':');
append_number(line,info.row);
if(info.col>0){
line.push_back(':');
append_number(line,info.col);
}
}
line.append(": ");
}
line.append(error?"error":"warning").append(": ").append(message);
report(error?ZODIAC_LOG_ERROR:ZODIAC_LOG_WARNING,std::move(line),false);
}
catch(...){
}
}

std::string ScriptRuntime::runtime_error_line(const char* section,int row,std::string_view text) const
{
std::string line;
line.reserve(text.size()+128);
line.append(section&&*section?std::string_view(section):std::string_view(main_section_));
if(row>0){
line.push_back(':');
append_number(line,row);
}
line.append(": runtime error: ").append(text.empty()?std::string_view("unknown exception"):text);
return line;
}

std::string ScriptRuntime::section_name(const fs::path& file) const
{
const fs::path relative=file.lexically_relative(root_);
const bool inside=!relative.empty()&&*relative.begin()!=fs::path("..");
const std::u8string text=(inside?relative:file).generic_u8string();
return std::string(reinterpret_cast<const char*>(text.data()),text.size());
}

int ScriptRuntime::add_section(const fs::path& file,const std::string& section,CScriptBuilder& builder,std::string_view requested_by,std::string_view requested_name)
{
// Already part of the module (CScriptBuilder would skip it too, but only after the file was read).
if(!included_.insert(section).second)return 0;
const auto code=read_file(file);
if(!code){
std::string line;
line.reserve(requested_by.size()+requested_name.size()+code.error().size()+40);
line.append(requested_by).append(": error: cannot read ");
if(requested_name.empty())line.append("script");
else line.append("included file \"").append(requested_name).push_back('"');
line.append(": ").append(code.error());
diagnostics_.report(ZODIAC_LOG_ERROR,line);
return -1;
}
const std::string_view text=without_bom(*code);
// Before the section is added: its #include directives are followed inside AddSectionFromMemory, so the list is depth first.
script_files_.push_back({file,section});
return builder.AddSectionFromMemory(section.c_str(),text.data(),static_cast<unsigned>(text.size()),0)<0?-1:0;
}

int ScriptRuntime::on_include(const char* include,const char* from,CScriptBuilder& builder)
{
const std::string_view requested(include);
const fs::path file=((root_/from_utf8(from)).parent_path()/from_utf8(requested)).lexically_normal();
return add_section(file,section_name(file),builder,from,requested);
}

int ScriptRuntime::load_modules(const Project& project,std::span<const zodiac_module_info* const> linked,const ModuleCheck& check)
{
std::vector<std::string> names;
names.reserve(project.static_modules.size()+project.dynamic_modules.size());
names.insert(names.end(),project.static_modules.begin(),project.static_modules.end());
for(const std::string& name:project.dynamic_modules)if(std::ranges::find(names,name)==names.end())names.push_back(name);
if(names.empty())return check?check(registry_.ordered()):0;
ModuleSearchPaths search=search_paths_;
#if !defined(ZODIAC_RELEASE)
// Dev only: a release loads dynamic modules from the executable's folder (its search path) and nowhere else, so plugins/ is never searched there.
fs::path plugins=project.root/"plugins";
if(std::ranges::find(search.dirs,plugins)==search.dirs.end())search.dirs.push_back(std::move(plugins));
#endif
if(auto loaded=registry_.load(names,search,linked);!loaded){
diagnostics_.report(ZODIAC_LOG_ERROR,loaded.error());
return 2;
}
if(const int checked=check?check(registry_.ordered()):0)return checked;
if(auto registered=registry_.register_all(host_);!registered){
diagnostics_.report(ZODIAC_LOG_ERROR,registered.error());
return 2;
}
return 0;
}

int ScriptRuntime::prepare(const Project& project,std::span<const zodiac_module_info* const> linked,const ModuleCheck& check)
{
main_=nullptr;
debug_info_stripped_=false;
script_files_.clear();
loop_.reset();
root_=project.root;
// Before the modules, so a module's function of the same name is the one refused, as with the rest of the core.
if(!window_decided_){
window_decided_=true;
if(window_part_&&project.has_window()){
loop_host_.set_window_part(window_part_);
loop::register_window(engine_,loop_host_,loop_);
if(project.has_keyboard())loop::register_keyboard(engine_,loop_host_);
}
}
if(const int modules=load_modules(project,linked,check))return modules;
main_section_=section_name(project.main_script);
included_.clear();
return 0;
}

int ScriptRuntime::build(const Project& project,const ModuleCheck& check,bool* compile_failed)
{
if(compile_failed)*compile_failed=false;
if(const int prepared=prepare(project,{},check))return prepared;
CScriptBuilder builder;
builder.SetIncludeCallback(&RuntimeCallbacks::include,this);
if(builder.StartNewModule(engine_,kModuleName)<0){
diagnostics_.report(ZODIAC_LOG_ERROR,"error: cannot create the script module");
return 1;
}
if(add_section(project.main_script,main_section_,builder,main_section_,{})<0){
if(compile_failed)*compile_failed=true;
return 1;
}
if(const int built=builder.BuildModule();built<0){
// A global initializer that failed at run time is no compile error; the engine has described it.
if(compile_failed)*compile_failed=built!=asINIT_GLOBAL_VARS_FAILED;
return 1;
}
return find_main();
}

std::expected<std::string,std::string> ScriptRuntime::save_bytecode(bool strip_debug_info) const
{
if(!main_)return std::unexpected(std::string("error: no script has been built"));
const asIScriptModule* module=engine_->GetModule(kModuleName,asGM_ONLY_IF_EXISTS);
std::string bytecode;
StringWriteStream stream(bytecode);
if(!module||module->SaveByteCode(&stream,strip_debug_info)<0)return std::unexpected(std::string("error: cannot save the compiled scripts"));
return bytecode;
}

int ScriptRuntime::load_bytecode(const Project& project,std::string_view bytecode,std::span<const zodiac_module_info* const> linked,const ModuleCheck& check)
{
if(const int prepared=prepare(project,linked,check))return prepared;
asIScriptModule* module=engine_->GetModule(kModuleName,asGM_ALWAYS_CREATE);
if(!module){
diagnostics_.report(ZODIAC_LOG_ERROR,"error: cannot create the script module");
return 1;
}
StringReadStream stream(bytecode);
std::vector<HeldMessage> held;
bool stripped=false;
int loaded=0;
{
// Points the message callback at held for exactly the LoadByteCode call, and back at diagnostics on every exit (an
// exception from the engine or a module included), so no later message can land in the destroyed vector.
struct HeldMessagesScope{
std::vector<HeldMessage>*& target;
~HeldMessagesScope(){target=nullptr;}
};
const HeldMessagesScope scope{held_messages_};
held_messages_=&held;
loaded=module->LoadByteCode(&stream,&stripped);
}
if(loaded==asINIT_GLOBAL_VARS_FAILED){
// The interface matched; a global variable initializer failed, which the engine has described like build() would. Only now, after
// the initializers ran, is it known whether the bytecode is stripped.
for(HeldMessage& message:held){
if(message.without_line&&stripped)message.line.append(line_unknown);
diagnostics_.report(message.level,message.line);
}
return 1;
}
if(loaded<0){
// The reader's own messages ("LoadByteCode failed...", missing registered functions) mean nothing to a player; the cause is always a mismatched or incomplete build.
diagnostics_.report(ZODIAC_LOG_ERROR,"error: the game data does not match the modules it was built with");
// A module mismatch (exit 2), unlike a global initializer failure (a script error, exit 1).
return 2;
}
for(const HeldMessage& message:held)diagnostics_.report(message.level,message.line);
debug_info_stripped_=stripped;
return find_main();
}

int ScriptRuntime::find_main()
{
asIScriptModule* module=engine_->GetModule(kModuleName);
asIScriptFunction* entry=module->GetFunctionByDecl("int main()");
if(!entry)entry=module->GetFunctionByDecl("void main()");
if(!entry){
if(const asIScriptFunction* const other=global_function("main"))report_declaration(*other,"main() must be declared as \"void main()\" or \"int main()\"");
else diagnostics_.report(ZODIAC_LOG_ERROR,main_section_+": error: no main() function");
return 1;
}
asIScriptFunction* const last=module->GetFunctionByDecl("void on_exit()");
if(!last){
// Otherwise nobody would notice that it never runs.
if(const asIScriptFunction* const other=global_function("on_exit")){
report_declaration(*other,"on_exit() must be declared as \"void on_exit()\"");
return 1;
}
}
main_=entry;
on_exit_=last;
return 0;
}

const asIScriptFunction* ScriptRuntime::global_function(std::string_view name) const
{
const asIScriptModule* const module=engine_->GetModule(kModuleName);
for(asUINT i=0;i<module->GetFunctionCount();++i){
const asIScriptFunction* const function=module->GetFunctionByIndex(i);
if(function->GetName()==name&&!*function->GetNamespace())return function;
}
return nullptr;
}

void ScriptRuntime::report_declaration(const asIScriptFunction& function,std::string_view text)
{
const char* section=nullptr;
int row=0;
int col=0;
function.GetDeclaredAt(&section,&row,&col);
std::string line(section?section:main_section_);
if(row>0){
line.push_back(':');
append_number(line,row);
line.push_back(':');
append_number(line,col);
}
line.append(": error: ").append(text);
diagnostics_.report(ZODIAC_LOG_ERROR,line);
}

void ScriptRuntime::report_exception(asIScriptContext& context)
{
const char* section=nullptr;
int row=0;
// A native function a coroutine runs directly has no place in a script; the engine would answer with the first section it ever met.
const asIScriptFunction* const thrower=context.GetExceptionFunction();
if(thrower&&thrower->GetFuncType()==asFUNC_SCRIPT)row=context.GetExceptionLineNumber(nullptr,&section);
const char* exception=context.GetExceptionString();
std::string line=runtime_error_line(section,row,exception?exception:"");
if(row<=0&&debug_info_stripped_)line.append(line_unknown);
diagnostics_.report(ZODIAC_LOG_ERROR,line);
const asUINT frames=context.GetCallstackSize();
for(asUINT i=0;i<frames;++i){
const asIScriptFunction* function=context.GetFunction(i);
if(!function)continue;
line.assign("  at ");
append_function_name(line,*function);
const char* frame_section=nullptr;
const int frame_row=context.GetLineNumber(i,nullptr,&frame_section);
if(frame_section){
line.append(" (").append(frame_section);
if(frame_row>0){
line.push_back(':');
append_number(line,frame_row);
}
line.push_back(')');
}
diagnostics_.report(ZODIAC_LOG_ERROR,line);
}
}

int ScriptRuntime::run(platform::StopRequests* stops)
{
stopped_=false;
if(!main_){
diagnostics_.report(ZODIAC_LOG_ERROR,"error: no script has been built");
return 1;
}
struct StopScope{
platform::StopRequests* stops;
~StopScope(){if(stops)stops->let_go();}
};
const StopScope listening{stops};
if(stops)stops->listen([](void* scheduler) noexcept{static_cast<loop::Scheduler*>(scheduler)->request_stop();},&loop_);
// Behind everything of the game's own, main()'s local objects included, and also when an exception leaves this function.
struct WindowScope{
loop::GameHost& host;
~WindowScope(){host.end_game();}
};
const WindowScope window{loop_host_};
// restart_as_admin may end the game while main() runs here, and at no other time.
system_.main_context=loop_.main_context_slot();
loop::MainEnd end;
{
#if !defined(ZODIAC_RELEASE)
std::optional<loop::Watchdog> watchdog;
std::optional<loop::WatchdogThread> watching;
if(watchdog_ms_>0){
watchdog.emplace(loop_,diagnostics_,watchdog_ms_);
watching.emplace(*watchdog,diagnostics_);
}
#endif
end=loop_.run_main(main_);
}
system_.main_context=nullptr;
asIScriptContext* const context=loop_.main_context();
int result=1;
switch(end){
case loop::MainEnd::finished:
result=main_->GetReturnTypeId()==asTYPEID_INT32?static_cast<int>(context->GetReturnDWord()):0;
break;
case loop::MainEnd::exception:
// report_exception has had it, before the coroutines were cancelled.
break;
case loop::MainEnd::exited:
// restart_as_admin stopped main() first when the garbage collection right behind it destroyed an object that calls exit().
result=system_.restarting?0:loop_.exit_code();
break;
case loop::MainEnd::stopped:
result=0;
stopped_=!system_.restarting;
break;
case loop::MainEnd::aborted:
// Never prepared: the scheduler has reported why.
if(!context||context->GetState()==asEXECUTION_UNINITIALIZED)return 1;
// restart_as_admin started the elevated copy and stopped main(): this game ends normally, its copy carries on.
if(system_.restarting){
result=0;
break;
}
std::string line=main_section_;
line.append(": runtime error: main() did not finish (execution state ");
append_number(line,loop_.main_state());
line.push_back(')');
diagnostics_.report(ZODIAC_LOG_ERROR,line);
break;
}
// A stop can come before main() has begun. The global variables then hold their first values, which on_exit() must not save.
const bool begun=context->GetState()!=asEXECUTION_PREPARED;
// main()'s local objects go before on_exit(), which finds the same whether main() returned or was stopped.
context->Unprepare();
if(on_exit_&&begun)loop_.run_on_exit(on_exit_);
return result;
}

int enter_root(const fs::path& root,Diagnostics& diagnostics)
{
std::error_code error;
fs::current_path(root,error);
if(!error)return 0;
diagnostics.report(ZODIAC_LOG_ERROR,"error: cannot use \""+path_to_utf8(root)+"\" as the working directory: "+error_text(error));
return 2;
}

int exit_code_of(int result,Diagnostics& diagnostics)
{
if(result>=0&&result<=255)return result;
std::string line="warning: main() returned ";
append_number(line,result);
line.append("; exit codes must be 0-255, using 1");
diagnostics.report(ZODIAC_LOG_WARNING,line);
return 1;
}
}
