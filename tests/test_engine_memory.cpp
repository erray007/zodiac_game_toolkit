// Tests what Zodiac's AngelScript patch cmake/patches/angelscript-long-format.patch does when memory runs out, without needing much
// of it: the engine gets an allocator that refuses large blocks (asSetGlobalMemoryFunctions). asCString::Format, which writes the
// engine's messages, must not use a buffer it did not get and keeps what its first attempt wrote; and ScriptRuntime still reports
// "Exception '<text>' in '<function>'", the reason of a failed global initializer, when the message was cut and lost its end. And a search
// of the garbage collection (angelscript-paced-collection.patch) that does not get the memory for its lists must leave everything as it is.
// CI also runs this test under AddressSanitizer (ci.yml).
#include "script_fixture.hpp"
#include <core/diagnostics.hpp>
#include <core/project_file.hpp>
#include <core/script_runtime.hpp>
#include <as_string.h>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {
namespace fs=std::filesystem;

// A block above limit bytes is refused, except the first granted ones.
std::size_t limit=0;
int granted=0;
int refused=0;

void* allocate(std::size_t size)
{
if(size>limit&&granted--<=0){
++refused;
return nullptr;
}
return std::malloc(size);
}

// The engine's allocator for the scope's time. Both allocators end in malloc, so blocks may outlive the scope.
class LimitScope{
public:
explicit LimitScope(std::size_t bytes,int exceptions=0)
{
limit=bytes;
granted=exceptions;
refused=0;
asSetGlobalMemoryFunctions(allocate,std::free);
}
~LimitScope(){asResetGlobalMemoryFunctions();}
LimitScope(const LimitScope&)=delete;
LimitScope& operator=(const LimitScope&)=delete;
};

class MemorySink final:public zodiac::DiagnosticSink{
public:
explicit MemorySink(std::vector<std::string>& lines):lines_(lines){}
void write(zodiac_log_level,std::string_view line) noexcept override{lines_.emplace_back(line);}
private:
std::vector<std::string>& lines_;
};

// What the first attempt's buffer holds of a text.
constexpr std::size_t kept=1022;
}

TEST_CASE("asCString::Format keeps the start of a text whose buffer it does not get")
{
const std::string text(10000,'x');
const std::string whole="<"+text+">";
struct Case{
std::size_t limit;
int granted;
int refused;
std::string expected;
};
const Case cases[]{
// Nothing refused.
{20000,0,0,whole},
// The buffer of 2048, the exact one, and the string's own copy of the finished text.
{1500,0,1,whole.substr(0,kept)},
{1500,1,1,whole.substr(0,kept)},
{1500,2,1,whole.substr(0,kept)},
{1500,3,0,whole}};
for(const Case& one:cases){
CAPTURE(one.limit);
CAPTURE(one.granted);
asCString string("old");
std::size_t returned=0;
{
const LimitScope scope(one.limit,one.granted);
returned=string.Format("<%s>",text.c_str());
CHECK(refused==one.refused);
}
CHECK(returned==one.expected.size());
CHECK(std::strlen(string.AddressOf())==returned);
CHECK((string.AddressOf()==one.expected));
}
}

TEST_CASE("asCString::Format survives when not even the start of the text can be kept")
{
const std::string text(10000,'x');
asCString string("old");
const LimitScope scope(500);
const std::size_t returned=string.Format("<%s>",text.c_str());
CHECK(refused==2);
CHECK(returned<=kept);
CHECK(std::strlen(string.AddressOf())==returned);
}

TEST_CASE("asCString::Format ends when vsnprintf reports an error every time")
{
// A lone surrogate has no form in the "C" locale. What vsnprintf leaves in the buffer then is its own affair.
const wchar_t text[]{static_cast<wchar_t>(0xD800),0};
asCString string("old");
const LimitScope scope(1000000);
const std::size_t returned=string.Format("<%ls>",text);
// It tried ever larger buffers up to the one it did not get.
CHECK(refused==1);
CHECK(returned<=kept);
CHECK(std::strlen(string.AddressOf())==returned);
}

TEST_CASE("a search for garbage that does not get its memory leaves everything as it is, and the next one finds it all")
{
// The lists of a search are larger than this, and what the scripts here need is not.
constexpr std::size_t small=10000;
int without=1;
// Refuses every list but the first ones, one more each time.
for(int lists=0;without>0;++lists){
CAPTURE(lists);
REQUIRE(lists<100);
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test","int g_gone=0;int g_wrong=0;array<pair@> g_all;array<pair@> g_lost;pair@ g_kept;\n"
"class pair{pair@ other;string name=\"one of a pair\";~pair(){++g_gone;if(name!=\"one of a pair\")++g_wrong;if(!g_over)@g_kept=other;}}\n"
// A destructor that puts something into a global while the engine shuts down leaves it there.
"bool g_over=false;\nvoid end(){g_over=true;@g_kept=null;}\n"
"void make(){for(int i=0;i<3000;++i){pair a;pair b;@a.other=b;@b.other=a;if(i%2==0)g_all.insert_last(a);else g_lost.insert_last(a);}}\n"
"void lose(){g_lost.clear();}\n"
"void look(){for(int i=0;i<g_all.length();++i)if(g_all[i].other.other !is g_all[i]||g_all[i].other.name!=\"one of a pair\")++g_wrong;if(g_kept !is null&&g_kept.other.other !is g_kept)++g_wrong;}\n")>=0);
REQUIRE(module->Build()>=0);
const auto call=[&](const char* name){
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByName(name))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
};
const auto number=[&](const char* name){return *static_cast<int*>(module->GetAddressOfGlobalVar(module->GetGlobalVarIndexByName(name)));};
const auto search=[&]{while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,1000000)==1){}};
call("make");
for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}
// Only now is there garbage, so the search has none of the lists yet that it needs for destructors.
call("lose");
const int before=number("g_gone");
{
const LimitScope scope(small,lists);
search();
without=refused;
}
if(lists==0)CHECK(number("g_gone")==before);
// There are more lists than these, or the test shows nothing.
if(without==0)CHECK(lists>=5);
call("look");
CHECK(number("g_wrong")==0);
search();
search();
call("look");
CHECK(number("g_wrong")==0);
CHECK(number("g_gone")==3000);
call("end");
}
}

TEST_CASE("an object by value that does not get its memory raises an exception and is not constructed")
{
// The constructor is called with a null object, but not by an instruction whose arguments angelscript-null-object.patch may clean up.
struct Large{
char bytes[40000];
};
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
// One type copied by a native constructor and one by a generic one.
constexpr asQWORD flags=asOBJ_VALUE|asOBJ_POD|asOBJ_APP_CLASS_CK;
REQUIRE(engine->RegisterObjectType("large",sizeof(Large),flags)>=0);
REQUIRE(engine->RegisterObjectBehaviour("large",asBEHAVE_CONSTRUCT,"void f(int)",asFUNCTION(+[](int number,void* place){std::memset(place,number,sizeof(Large));}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("large",asBEHAVE_CONSTRUCT,"void f(const large &in)",asFUNCTION(+[](const Large& other,void* place){std::memcpy(place,&other,sizeof(Large));}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectType("generic_large",sizeof(Large),flags)>=0);
REQUIRE(engine->RegisterObjectBehaviour("generic_large",asBEHAVE_CONSTRUCT,"void f(int)",asFUNCTION(+[](asIScriptGeneric* call){std::memset(call->GetObject(),0,sizeof(Large));}),asCALL_GENERIC)>=0);
REQUIRE(engine->RegisterObjectBehaviour("generic_large",asBEHAVE_CONSTRUCT,"void f(const generic_large &in)",asFUNCTION(+[](asIScriptGeneric* call){std::memcpy(call->GetObject(),call->GetArgAddress(0),sizeof(Large));}),asCALL_GENERIC)>=0);
REQUIRE(engine->RegisterGlobalFunction("void take(large)",asFUNCTION(+[](asIScriptGeneric*){}),asCALL_GENERIC)>=0);
REQUIRE(engine->RegisterGlobalFunction("void take(generic_large)",asFUNCTION(+[](asIScriptGeneric*){}),asCALL_GENERIC)>=0);
const char* const source="int main(){int caught=0;for(int i=0;i<3;++i){try{take(large(1));}catch{++caught;}try{take(generic_large(1));}catch{++caught;}}return caught;}";
// The first run gets all its memory, also for the context's stack, which the second one uses again.
REQUIRE(fixture.run(source,"int main()")==asEXECUTION_FINISHED);
REQUIRE(fixture.context->GetReturnDWord()==0);
const LimitScope scope(sizeof(Large)-1);
REQUIRE(fixture.run(source,"int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==6);
CHECK(refused==6);
}

TEST_CASE("a search for garbage that does not get its memory puts off no later one")
{
// All that is in use was kept by destructors, which does not count at once, so a thousand new objects are enough to begin a search. One that
// gives up has not looked at any of it and must leave that as it is.
zodiac_test::ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
asIScriptModule* const module=engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("test","int g_gone=0;int g_made=0;bool g_over=false;array<item@> g_items;\n"
"class item{item@ next;}\nclass enemy{enemy@ me;item@ carries=item();enemy(){@me=this;}~enemy(){if(!g_over)g_items.insert_last(carries);}}\n"
"class ring{ring@ me;ring(){@me=this;}~ring(){++g_gone;}}\n"
"array<item@> g_junk;\nvoid make_junk(){for(int i=0;i<200000;++i)g_junk.insert_last(item());}\n"
"void make(){g_items.reserve(40000);for(int i=0;i<30000;++i)enemy();g_junk.clear();}\nvoid add(){for(int i=0;i<100;++i)g_items.insert_last(item());}\nvoid until_one_goes(){while(g_gone==0){ring();++g_made;}}\nvoid end(){g_over=true;}\n")>=0);
REQUIRE(module->Build()>=0);
const auto call=[&](const char* name){
asIScriptContext* const context=engine->RequestContext();
REQUIRE(context->Prepare(module->GetFunctionByName(name))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
engine->ReturnContext(context);
};
const auto search=[&]{while(engine->GarbageCollect(asGC_OLD_OBJECTS|asGC_START_SEARCH,1000000)==1){}};
const auto look_at_new=[&]{for(int look=0;look<8;++look)while(engine->GarbageCollect(asGC_NEW_OBJECTS,64)==1){}};
call("make_junk");
look_at_new();
search();
call("make");
look_at_new();
// The first runs the destructors, and the second finds the items alive. It gives back the lists of the first, which were for much more, so
// that they have just the room for what there is now.
search();
search();
call("add");
look_at_new();
{
const LimitScope scope(10000);
search();
CHECK(refused>0);
}
call("until_one_goes");
const int made=*static_cast<int*>(module->GetAddressOfGlobalVar(module->GetGlobalVarIndexByName("g_made")));
CHECK(made<8000);
call("end");
}

TEST_CASE("a failed global initializer reports its exception's text when the engine had to cut the message")
{
constexpr std::string_view before="Exception '";
constexpr std::size_t length=1000000;
const fs::path folder=zodiac_test::unique_temp_folder();
fs::create_directories(folder);
std::ofstream(folder/"main.zs",std::ios::binary)<<"int early()\n{\nthrow(\"<\"+\"x\".repeat("<<length<<")+\">\");\nreturn 1;\n}\nint g_early=early();\nvoid main(){}\n";
std::vector<std::string> lines;
{
// The engine can hold the text itself, but not the message around it.
const LimitScope scope(length+10);
zodiac::Project project;
project.root=folder;
project.main_script=folder/"main.zs";
project.name="memory_test";
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::ScriptRuntime runtime(diagnostics,{});
CHECK(runtime.build(project)==1);
CHECK(refused==1);
}
std::error_code error;
fs::remove_all(folder,error);
REQUIRE(lines.size()==2);
CHECK(lines[0]=="main.zs:6:5: error: Failed to initialize global variable 'g_early'");
CHECK((lines[1]=="main.zs:3: runtime error: <"+std::string(kept-before.size()-1,'x')));
}
