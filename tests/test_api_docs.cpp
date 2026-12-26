// test_api_docs: the script API reference in docs/api keeps up with the script runtime as shipped, both ways, and its examples work.
// - The runtime is a ScriptRuntime (every core registration, in its order) that has built a project listing every module the kit
//   ships (ZODIAC_SHIPPED_MODULES, from modules/CMakeLists.txt), loaded from the build's modules folder as zodiac run loads them.
// - Every declaration a script can use is read back through the asIScriptEngine API: global functions, global properties, object
//   types, their constructors, factories and list factories, methods (operators and property accessors included), properties and
//   child funcdefs, global funcdefs, enums with each value, and typedefs. Each is written in one form (the engine's own
//   GetDeclaration(true, true, true) for functions; see registered_declarations), the form the pages show.
// - The behaviours a script never writes (kInternalBehaviours) are left out: reference counting, the garbage collector's
//   behaviours, destructors and the template callback.
// - The documented declarations are the lines of the fenced blocks whose info string is "declaration" in docs/api/*.md. The test
//   fails listing every registered declaration no page documents, and every documented one the runtime does not register.
// - A declaration documented twice (on one page or two) is a problem too.
// - An example line "[type] name = expression; // literal" (the whole comment one number, true, false or string literal) gets a check
//   that name holds that value (with_value_check); free-text comments are not checked.
// - Every fenced block whose info string is "angelscript" is a complete example script: it is compiled as a module of its own
//   against the same engine (its messages name the page and the page's line) and must compile without an error or a warning;
//   then its main() runs in the runtime's game loop, on the real clock, with an empty folder of its own mounted read-write at "/" and
//   another at "data:/", and must finish without an exception. Windows open on SDL's dummy driver.
//   restart_as_admin does nothing there: it acts only while ScriptRuntime::run runs main().
#include "scoped_env.hpp"
#include <core/diagnostics.hpp>
#include <core/loop/scheduler.hpp>
#include <core/project_file.hpp>
#include <core/script_runtime.hpp>
#include <core/vfs/vfs.hpp>
#include <doctest/doctest.h>
#include <platform/console.hpp>
#include <platform/entropy.hpp>
#include <window/window_part.hpp>
#include <angelscript.h>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {
namespace fs=std::filesystem;
// Runs before doctest starts so a failing module load can never raise a Windows modal dialog.
const int g_dialogs_disabled=(zodiac::platform::disable_error_dialogs(),0);

fs::path from_utf8(std::string_view text)
{
return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()),text.size()));
}
std::string to_utf8(const fs::path& path)
{
const std::u8string text=path.generic_u8string();
return std::string(reinterpret_cast<const char*>(text.data()),text.size());
}

// Keeps every line the runtime reports while it is cleared and read by the test.
class MemorySink final:public zodiac::DiagnosticSink{
public:
explicit MemorySink(std::vector<std::string>& lines):lines_(lines){}
void write(zodiac_log_level,std::string_view line) noexcept override
{
try{
lines_.emplace_back(line);
}
catch(...){
}
}
private:
std::vector<std::string>& lines_;
};

// A folder of its own under the system temp folder, removed with everything in it when the object goes.
class TempFolder{
public:
TempFolder()
{
std::uint64_t id=0;
REQUIRE(zodiac::platform::fill_entropy(&id,sizeof(id)));
path_=fs::temp_directory_path()/("zodiac_api_docs_"+std::to_string(id));
fs::create_directories(path_);
}
~TempFolder()
{
std::error_code error;
fs::remove_all(path_,error);
}
TempFolder(const TempFolder&)=delete;
TempFolder& operator=(const TempFolder&)=delete;
const fs::path& path() const noexcept{return path_;}
private:
fs::path path_;
};

// The behaviours a script never writes, so no page documents them. Every other behaviour (asBEHAVE_CONSTRUCT, which for a reference
// type also holds its factories, asBEHAVE_LIST_CONSTRUCT and asBEHAVE_LIST_FACTORY) is what a declaration or an initializer list
// calls, and is documented.
constexpr asEBehaviours kInternalBehaviours[]={
asBEHAVE_DESTRUCT, // Runs when a value goes out of scope.
asBEHAVE_ADDREF, // Reference counting of handles.
asBEHAVE_RELEASE,
asBEHAVE_TEMPLATE_CALLBACK, // Decides which array<T> instances may exist.
asBEHAVE_GETREFCOUNT, // The garbage collector's behaviours.
asBEHAVE_SETGCFLAG,
asBEHAVE_GETGCFLAG,
asBEHAVE_ENUMREFS,
asBEHAVE_RELEASEREFS,
asBEHAVE_GET_WEAKREF_FLAG, // Weak references (no type registers one).
};
bool internal_behaviour(asEBehaviours behaviour) noexcept
{
return std::ranges::find(kInternalBehaviours,behaviour)!=std::ranges::end(kInternalBehaviours);
}

std::string type_name(const asIScriptEngine& engine,int type_id)
{
const char* text=engine.GetTypeDeclaration(type_id,true);
return text?std::string(text):std::string("?");
}
std::string with_namespace(const char* space,std::string_view name)
{
std::string text;
if(space&&*space)text.append(space).append("::");
text.append(name);
return text;
}
bool name_character(char c) noexcept
{
return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c==':';
}
// The engine writes array<T> as T[] (array is the default array type, so both spellings name one type); the pages write array<T>,
// as most scripts do: each "<type>[]" becomes "array<type>", the type being a name (namespace included) and its own <...>.
std::string with_array_names(std::string_view text)
{
std::string out;
out.reserve(text.size()+16);
for(std::size_t i=0;i<text.size();++i){
if(text.substr(i,2)!="[]"){
out.push_back(text[i]);
continue;
}
std::size_t start=out.size();
if(start>0&&out[start-1]=='>'){
int depth=0;
while(start>0){
--start;
if(out[start]=='>')++depth;
else if(out[start]=='<'&&--depth==0)break;
}
}
while(start>0&&name_character(out[start-1]))--start;
out.insert(start,"array<");
out.push_back('>');
++i;
}
return out;
}
// A list factory or list constructor, which the engine writes as "<type> $list(<hidden parameters>) <pattern>": the pages write
// what a script writes, "<type> = <pattern>" (array<T> = { repeat T }).
std::string list_declaration(const asIScriptEngine& engine,const asITypeInfo& type,std::string_view declaration)
{
const std::size_t pattern=declaration.find(") {");
return type_name(engine,type.GetTypeId())+" = "+std::string(pattern==std::string_view::npos?std::string_view("?"):declaration.substr(pattern+2));
}
// A template's factory takes the instance's type as a hidden first parameter ("int&in"), which a script never passes: the pages
// leave it out (array<T>@ array(int length)).
std::string without_hidden_type(std::string declaration)
{
if(const std::size_t at=declaration.find("(int&in, ");at!=std::string::npos)declaration.erase(at+1,8);
else if(const std::size_t alone=declaration.find("(int&in)");alone!=std::string::npos)declaration.erase(alone+1,6);
return declaration;
}

// Every declaration a script can use, in the form the pages write them (array<T> for the engine's T[] everywhere, with_array_names):
// - functions, methods, constructors and factories: GetDeclaration(true, true, true), the engine's own text (return type,
//   Type::name or namespace::name, parameter types with &in, &out or &inout, parameter names, default values, const), a
//   template's factory without its hidden type parameter (without_hidden_type);
// - list factories and list constructors: <type> = <pattern> (list_declaration);
// - global properties: [const ]<type> [namespace::]<name>; object properties: [const ]<type> <Type>::<name>;
// - object types: class <Type> (class array<T>); funcdefs: funcdef <declaration>; enums: enum <name>, then one line
//   <name>::<value> = <number> per value; typedefs: typedef <type> <name>.
// A reference type's factories are read with GetFactoryByIndex (GetBehaviourByIndex gives its list factory only).
std::set<std::string> registered_declarations(const asIScriptEngine& engine)
{
std::set<std::string> out;
const auto add=[&out](std::string_view declaration){
out.insert(with_array_names(declaration));
};
const auto function=[&add](const asIScriptFunction* entry){
if(entry)add(entry->GetDeclaration(true,true,true));
};
for(asUINT i=0;i<engine.GetGlobalFunctionCount();++i)function(engine.GetGlobalFunctionByIndex(i));
for(asUINT i=0;i<engine.GetGlobalPropertyCount();++i){
const char* name=nullptr;
const char* space=nullptr;
int type_id=0;
bool constant=false;
if(engine.GetGlobalPropertyByIndex(i,&name,&space,&type_id,&constant)<0||!name)continue;
add((constant?"const ":"")+type_name(engine,type_id)+" "+with_namespace(space,name));
}
for(asUINT i=0;i<engine.GetObjectTypeCount();++i){
const asITypeInfo* type=engine.GetObjectTypeByIndex(i);
if(!type)continue;
const std::string shown=type_name(engine,type->GetTypeId());
add("class "+shown);
const bool template_type=(type->GetFlags()&asOBJ_TEMPLATE)!=0;
for(asUINT b=0;b<type->GetBehaviourCount();++b){
asEBehaviours behaviour{};
const asIScriptFunction* entry=type->GetBehaviourByIndex(b,&behaviour);
if(!entry||internal_behaviour(behaviour))continue;
const std::string declaration=entry->GetDeclaration(true,true,true);
if(behaviour==asBEHAVE_LIST_FACTORY||behaviour==asBEHAVE_LIST_CONSTRUCT)add(list_declaration(engine,*type,declaration));
else add(declaration);
}
for(asUINT f=0;f<type->GetFactoryCount();++f){
const asIScriptFunction* entry=type->GetFactoryByIndex(f);
if(!entry)continue;
const std::string declaration=entry->GetDeclaration(true,true,true);
add(template_type?without_hidden_type(declaration):declaration);
}
for(asUINT m=0;m<type->GetMethodCount();++m)function(type->GetMethodByIndex(m,false));
for(asUINT p=0;p<type->GetPropertyCount();++p){
const char* name=nullptr;
int type_id=0;
bool constant=false;
if(type->GetProperty(p,&name,&type_id,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&constant)<0||!name)continue;
add((constant?"const ":"")+type_name(engine,type_id)+" "+shown+"::"+name);
}
for(asUINT c=0;c<type->GetChildFuncdefCount();++c){
const asITypeInfo* child=type->GetChildFuncdef(c);
if(child&&child->GetFuncdefSignature())add(std::string("funcdef ")+child->GetFuncdefSignature()->GetDeclaration(true,true,true));
}
}
for(asUINT i=0;i<engine.GetFuncdefCount();++i){
const asITypeInfo* funcdef=engine.GetFuncdefByIndex(i);
if(funcdef&&funcdef->GetFuncdefSignature())add(std::string("funcdef ")+funcdef->GetFuncdefSignature()->GetDeclaration(true,true,true));
}
for(asUINT i=0;i<engine.GetEnumCount();++i){
const asITypeInfo* type=engine.GetEnumByIndex(i);
if(!type)continue;
const std::string name=with_namespace(type->GetNamespace(),type->GetName());
add("enum "+name);
for(asUINT v=0;v<type->GetEnumValueCount();++v){
asINT64 value=0;
const char* value_name=type->GetEnumValueByIndex(v,&value);
if(value_name)add(name+"::"+value_name+" = "+std::to_string(value));
}
}
for(asUINT i=0;i<engine.GetTypedefCount();++i){
const asITypeInfo* type=engine.GetTypedefByIndex(i);
if(type)add("typedef "+type_name(engine,type->GetUnderlyingTypeId())+" "+with_namespace(type->GetNamespace(),type->GetName()));
}
return out;
}

// Where a block of a page starts: the page's file name and the line of its opening fence (1-based).
struct Place{
std::string page;
int line=0;
};
std::string where(const Place& place)
{
return "docs/api/"+place.page+":"+std::to_string(place.line);
}
struct Example{
Place place;
std::string code;
};
struct Pages{
// Each documented declaration and where it is written (a second place is a problem).
std::map<std::string,Place> declarations;
std::vector<Example> examples;
std::vector<std::string> problems;
int page_count=0;
// How many example lines got a check of their comment's value (with_value_check).
int value_checks=0;
};
// An example line "[type] name = expression; // literal", whose whole comment is one literal (a number, true, false or a string literal),
// states the value name holds afterwards. The check is added on the same line, before the comment, so line numbers stay the page's:
// a wrong value throws "the comment's value of <name> is wrong". Any other comment ("// about 1", "// 1, 2, 3") is free text, left as is.
std::string with_value_check(const std::string& line,int& checks)
{
static const std::regex statement(R"(^(\s*(?:[A-Za-z_][\w:<>@]*\s+)?([A-Za-z_]\w*)\s*=\s*[^=\s].*;)\s*//\s*(.*?)\s*$)");
static const std::regex literal(R"(^(?:-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?|true|false|"(?:[^"\\]|\\.)*")$)");
std::smatch match;
if(!std::regex_match(line,match,statement))return line;
const std::string value=match[3].str();
if(!std::regex_match(value,literal))return line;
++checks;
const std::string name=match[2].str();
return match[1].str()+" if(!("+name+" == "+value+")){throw(\"the comment's value of "+name+" is wrong\");} // "+value;
}
std::string trimmed(std::string_view text)
{
const std::size_t first=text.find_first_not_of(" \t\r");
if(first==std::string_view::npos)return {};
const std::size_t last=text.find_last_not_of(" \t\r");
return std::string(text.substr(first,last-first+1));
}
// Reads the fenced blocks of every page: a fence is a line starting with ``` at the line's start; the text after the opening one is
// its info string, and the block ends at the next line that is ``` alone.
Pages read_pages(const fs::path& folder)
{
Pages pages;
std::vector<fs::path> files;
for(const fs::directory_entry& entry:fs::directory_iterator(folder))if(entry.is_regular_file()&&entry.path().extension()==".md")files.push_back(entry.path());
std::ranges::sort(files);
for(const fs::path& file:files){
++pages.page_count;
std::ifstream in(file,std::ios::binary);
const std::string page=to_utf8(file.filename());
std::string line;
int number=0;
bool inside=false;
std::string info;
Place start;
std::string code;
while(std::getline(in,line)){
++number;
if(!line.empty()&&line.back()=='\r')line.pop_back();
if(!inside){
if(!line.starts_with("```"))continue;
inside=true;
info=trimmed(std::string_view(line).substr(3));
start={page,number};
code.clear();
continue;
}
if(line!="```"){
if(info=="declaration"){
const std::string declaration=trimmed(line);
if(declaration.empty())continue;
const auto [first,added]=pages.declarations.try_emplace(declaration,Place{page,number});
if(!added)pages.problems.push_back(where({page,number})+": \""+declaration+"\" is documented twice; it is also at "+where(first->second));
}
else if(info=="angelscript")code.append(with_value_check(line,pages.value_checks)).push_back('\n');
else code.append(line).push_back('\n');
continue;
}
inside=false;
if(info=="angelscript")pages.examples.push_back({start,code});
}
if(inside)pages.problems.push_back(where(start)+": the fenced block is not closed");
}
return pages;
}
}

TEST_CASE("a comment that is one literal becomes a check of the value; any other comment stays free text")
{
int checks=0;
CHECK(with_value_check("int a = abs(-7); // 7",checks)=="int a = abs(-7); if(!(a == 7)){throw(\"the comment's value of a is wrong\");} // 7");
CHECK(with_value_check("text = 3; // \"3\"",checks)=="text = 3; if(!(text == \"3\")){throw(\"the comment's value of text is wrong\");} // \"3\"");
CHECK(with_value_check("string r = exception_info(); // \"\\\"x\\\" is not a number\"",checks).contains("if(!(r == \"\\\"x\\\" is not a number\"))"));
CHECK(checks==3);
for(const char* line:{"double d = 20 * log10(0.5); // about -6.02","bool same = a == b; // true: same","slots.resize(5); // 1, 2, 3","later -= 60000; // 5","date_time epoch; // 1970-01-01","bool b = x == y;"}){
CAPTURE(line);
CHECK(with_value_check(line,checks)==line);
}
CHECK(checks==3);
}

TEST_CASE("the script API reference documents exactly the registered declarations, and its examples compile and run")
{
std::vector<std::string> messages;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(messages));
const zodiac_test::ScopedEnv driver("SDL_VIDEO_DRIVER","dummy");
zodiac::ScriptRuntime runtime(diagnostics,zodiac::ModuleSearchPaths{{from_utf8(ZODIAC_TEST_MODULE_DIR)}});
runtime.set_window_part(zodiac::window::make_window_part);
TempFolder folder;
const fs::path main_script=folder.path()/"main.zs";
{
std::ofstream out(main_script,std::ios::binary);
out<<"void main()\n{\n}\n";
}
zodiac::Project project;
project.root=folder.path();
project.main_script=main_script;
project.name="api_docs";
std::istringstream shipped(ZODIAC_SHIPPED_MODULES);
for(std::string name;std::getline(shipped,name,',');)if(!name.empty())project.dynamic_modules.push_back(name);
REQUIRE_FALSE(project.dynamic_modules.empty());
{
const int built=runtime.build(project);
INFO((messages.empty()?std::string():messages.front()));
REQUIRE(built==0);
}
asIScriptEngine* engine=runtime.host().engine();
REQUIRE(engine!=nullptr);
const Pages pages=read_pages(from_utf8(ZODIAC_DOCS_API_DIR));
for(const std::string& problem:pages.problems)FAIL_CHECK(problem);
REQUIRE(pages.page_count>0);

SUBCASE("every registered declaration is documented, and every documented one is registered")
{
const std::set<std::string> registered=registered_declarations(*engine);
std::string missing;
int missing_count=0;
for(const std::string& declaration:registered){
if(pages.declarations.contains(declaration))continue;
missing.append("\n  ").append(declaration);
++missing_count;
}
std::string stale;
int stale_count=0;
for(const auto& [declaration,place]:pages.declarations){
if(registered.contains(declaration))continue;
stale.append("\n  ").append(where(place)).append(": ").append(declaration);
++stale_count;
}
MESSAGE(registered.size()<<" registered declarations, "<<pages.declarations.size()<<" documented");
INFO(missing_count<<" registered declarations no page documents:"<<missing);
INFO(stale_count<<" documented declarations the runtime does not register:"<<stale);
CHECK(missing_count==0);
CHECK(stale_count==0);
}

SUBCASE("every example compiles without a message and runs to the end")
{
REQUIRE_FALSE(pages.examples.empty());
zodiac::loop::Scheduler& loop=runtime.loop();
// As a game runs by default ([files] host_paths on).
runtime.vfs().set_host_paths(true);
int index=0;
for(const Example& example:pages.examples){
const fs::path base=folder.path()/("example_"+std::to_string(++index));
fs::create_directories(base/"root");
fs::create_directories(base/"data");
const char owner=0;
REQUIRE(runtime.vfs().mount_folder("/",base/"root",true,&owner));
REQUIRE(runtime.vfs().mount_folder("data:/",base/"data",true,&owner));
messages.clear();
const std::string section=where(example.place);
asIScriptModule* module=engine->GetModule("docs_example",asGM_ALWAYS_CREATE);
REQUIRE(module!=nullptr);
// The script's first line is the line after the opening fence, so messages give the page's own line numbers.
REQUIRE(module->AddScriptSection(("docs/api/"+example.place.page).c_str(),example.code.data(),example.code.size(),example.place.line)>=0);
const int built=module->Build();
std::string report;
for(const std::string& message:messages)report.append("\n  ").append(message);
if(built<0||!messages.empty()){
FAIL_CHECK("the example at "<<section<<" does not compile cleanly:"<<report);
}
else{
asIScriptFunction* entry=module->GetFunctionByDecl("void main()");
if(!entry)entry=module->GetFunctionByDecl("int main()");
if(!entry)FAIL_CHECK("the example at "<<section<<" has no void main() or int main()");
else{
const zodiac::loop::MainEnd end=loop.run_main(entry);
if(end==zodiac::loop::MainEnd::exception){
asIScriptContext* const context=loop.main_context();
const char* text=context->GetExceptionString();
FAIL_CHECK("the example at "<<section<<" threw at line "<<context->GetExceptionLineNumber()<<": "<<std::string(text?text:""));
}
// An example about exit() ends with it.
else if(end!=zodiac::loop::MainEnd::finished&&!(end==zodiac::loop::MainEnd::exited&&example.code.contains("exit(")))FAIL_CHECK("the example at "<<section<<" did not finish (MainEnd "<<static_cast<int>(end)<<")");
}
}
// Before its module goes; the next example is built as if nothing had run yet.
loop.reset();
module->Discard();
engine->GarbageCollect(asGC_FULL_CYCLE);
runtime.vfs().unmount(&owner);
}
MESSAGE(pages.examples.size()<<" examples compiled and run, with "<<pages.value_checks<<" comment values checked");
// The pages state many values in comments; none checked would mean the pattern no longer sees them.
CHECK(pages.value_checks>100);
}
}
