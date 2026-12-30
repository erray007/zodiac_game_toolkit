// Tests what expressions of a script give, where AngelScript 2.39.0 gave something else:
// - A function converted to a funcdef and called where it stands (cmake/patches/angelscript-called-function.patch).
// Each script runs from source, from bytecode and from bytecode without debug info, as a release has it, with and without the engine's line cues.
// CI also runs this test under AddressSanitizer (ci.yml).
#include "script_fixture.hpp"
#include <string>
#include <string_view>
#include <vector>

using zodiac_test::ScriptFixture;

namespace {
// What every script here can use. note() writes down what the test compares.
constexpr std::string_view prelude=R"(
string g_notes;
void note(const string&in text){g_notes+=g_notes==""?text:" "+text;}
string text(int n){return "text "+n+", long enough that it does not fit into the string itself";}
bool yes(){return true;}
bool no(){return false;}
)";
// Runs "void main()" of the script in every form and expects these notes.
void expect(const std::string& body,const std::string& notes)
{
for(const bool line_cues:{true,false}){
ScriptFixture fixture;
REQUIRE(fixture.engine->SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES,!line_cues)>=0);
for(asIScriptModule* module:zodiac_test::compile_in_every_form(fixture.engine,fixture.messages,std::string(prelude)+body)){
CAPTURE(body);
CAPTURE(line_cues);
CAPTURE(std::string(module->GetName()));
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void main()"))>=0);
const int result=context->Execute();
CHECK(result==asEXECUTION_FINISHED);
if(result==asEXECUTION_EXCEPTION)CHECK(std::string(context->GetExceptionString())=="");
context->Release();
const int place=module->GetGlobalVarIndexByName("g_notes");
REQUIRE(place>=0);
CHECK(std::string(static_cast<const zodiac::String*>(module->GetAddressOfGlobalVar(static_cast<asUINT>(place)))->bytes())==notes);
}
}
}
}

TEST_CASE("a function converted to a funcdef can be called where it stands")
{
// The call took the function to be in a variable, and called whatever was in the first one: a crash, or "Null pointer access".
const std::string functions=R"(
funcdef int number(int,string);
funcdef int other_number(int,string);
funcdef void nothing();
funcdef string joining(const string&in,int&out);
funcdef number@ giving(int);
funcdef array<string> listing(string);
int twice(int a,string b){return a*2;}
void noted(){note("noted");}
string joined(const string&in a,int&out b){b=9;return a+"!";}
number@ given(int a){return twice;}
array<string> listed(string a){return {a,a};}
int factorial(int n,string b){return n<=1?1:n*number(factorial)(n-1,b);}
namespace space{
int more(int a,string b){return a+1000;}
funcdef int number(int,string);
}
class holder{
int k=3;
number@ handle;
holder(){@handle=number(twice);}
int plus(int a,string b){return a+k;}
int both(){return number(this.plus)(1,"")+number(plus)(2,"");}
holder@ self(){return this;}
number@ get_from() property{return number(twice);}
}
)";
expect(functions+"void main(){note(\"\"+number(twice)(4,\"x\"));nothing(noted)();int b=0;note(joining(joined)(\"a\",b)+b);}","8 noted a!9");
expect(functions+"void main(){int a=5;string s=text(1);number(twice)(4,s);note(\"\"+(number(twice)(a,s)+number(twice)(number(twice)(a,\"\"),s))+(s==text(1)));}","30true");
expect(functions+"void main(){note(\"\"+giving(given)(1)(21,\"\")+\" \"+listing(listed)(text(1))[1].length()+\" \"+space::number(space::more)(4,\"\")+\" \"+number(factorial)(5,\"\"));}","42 "+std::to_string(std::string_view("text 1, long enough that it does not fit into the string itself").size())+" 1004 120");
// Delegates, also of an object that nothing else holds, and lambdas.
expect(functions+"void main(){holder h;note(\"\"+number(h.plus)(1,\"\")+\" \"+h.both()+\" \"+number(h.self().plus)(2,\"\")+\" \"+number(holder().plus)(4,\"\")+\" \"+h.from(6,\"\")+\" \"+h.handle(5,\"\"));}","4 9 5 7 12 10");
expect(functions+"void main(){note(\"\"+number(function(a,b){return a+100;})(number(twice)(3,\"\"),text(1)));nothing(function(){note(\"lambda\");})();}","106 lambda");
// Next to handles, which were called as they should before, in conditions, loops and comparisons.
expect(functions+"void main(){number@ h=twice;note(\"\"+other_number(h)(4,\"\")+\" \"+(yes()?number(twice):h)(3,\"\")+\" \"+(yes()?h:number(twice))(5,\"\"));array<number@> l={number(twice),h,twice};note(\"\"+(l[0](1,\"\")+l[1](2,\"\")+l[2](3,\"\")));int all=0;for(int i=0;i<number(twice)(3,\"\");++i)all+=number(twice)(i,\"\");note(\"\"+all+(number(twice) is h)+(number(twice) !is null));}","8 6 10 12 30truetrue");
expect(functions+"void main(){number@ none;try{note(\"\"+other_number(none)(1,\"\"));}catch{note(exception_info());}}","Null pointer access");
}
