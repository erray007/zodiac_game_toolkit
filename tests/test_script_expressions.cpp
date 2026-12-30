// Tests what expressions of a script give, where AngelScript 2.39.0 gave something else:
// - A function converted to a funcdef and called where it stands (cmake/patches/angelscript-called-function.patch).
// - An object passed by value that comes from a handle or from one of the sides of a condition (cmake/patches/angelscript-by-value.patch).
// - The lowest 64 bit integer and the double -0.0 in a script loaded from bytecode (cmake/patches/angelscript-lowest-integer.patch).
// - Copies that the engine makes of an object of a script loaded from bytecode (cmake/patches/angelscript-loaded-copies.patch).
// - An object of a derived class in an array's list (cmake/patches/angelscript-list-element.patch).
// - An opAssign that a class gets from a mixin class (cmake/patches/angelscript-mixin-assignment.patch).
// Each script runs from source, from bytecode and from bytecode without debug info, as a release has it, with and without the engine's line cues.
// CI also runs this test under AddressSanitizer (ci.yml).
#include "script_fixture.hpp"
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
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
int number_in(const string&in a){for(int n=0;n<10;++n)if(a==text(n))return n;return -1;}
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

TEST_CASE("what a function does to an object it gets by value never reaches an object of its caller")
{
struct Type{
std::string name;
// Functions of the script: make(n) gives a new object and value(object) its n. Then a statement that changes the object @ to 9.
std::string functions;
std::string change;
// Whether a function can return a handle to one.
bool handles;
};
const std::vector<Type> types{
{"thing","class thing{int n;thing(){n=0;}thing(int k){n=k;}thing(const thing&in o){n=o.n;}thing& opAssign(const thing&in o){n=o.n;return this;}thing@ self(){return this;}}thing make(int n){return thing(n);}int value(const thing&in o){return o.n;}","@.n=9;",true},
// With the copies that the engine makes itself.
{"plain","class plain{int n;string s;plain@ self(){return this;}}plain make(int n){plain o;o.n=n;o.s=text(n);return o;}int value(const plain&in o){return o.s==text(o.n)?o.n:-1;}","@.n=9;@.s=text(9);",true},
{"string","string make(int n){return text(n);}int value(const string&in o){return number_in(o);}","@=text(9);",false},
{"array<int>","array<int> make(int n){return {n,n};}int value(const array<int>&in o){return o[1];}","@[1]=9;",true},
{"array<string>","array<string> make(int n){return {text(n)};}int value(const array<string>&in o){return number_in(o[0]);}","@[0]=text(9);",true},
{"dictionary","dictionary make(int n){return {{\"n\",n}};}int value(const dictionary&in o){return int(o[\"n\"]);}","@.set(\"n\",9);",true}
};
struct Expression{
std::string text;
int value;
bool handles=false;
};
const std::vector<Expression> expressions{
{"(yes()?g_a:g_b)",1},{"(no()?g_a:g_b)",2},{"(yes()?g_a:make(3))",1},{"(no()?make(3):g_b)",2},{"(yes()?make(3):g_a)",3},
{"(yes()?(no()?g_a:g_b):make(3))",2},{"(no()?make(3):(yes()?g_a:(yes()?g_b:make(4))))",1},
{"(yes()?g_holder.member:g_list[0])",4},{"(no()?g_holder.member:g_list[0])",5},{"g_holder.member",4},{"g_list[0]",5},{"g_a",1},{"(g_a)",1},
// Whose own temporary objects must not have the copy's place.
{"g_list[value(make(5))-5]",5},{"(yes()?g_list[value(make(5))-5]:make(value(make(3))))",5},{"(no()?g_a:make(value(make(3))))",3},
{"(yes()?local:g_b)",7},{"(no()?make(3):local)",7},{"(yes()?g_const:g_b)",6},{"(yes()?g_const:g_const)",6},{"(yes()?make(3):make(4))",3},
// The type's name stands in place of $.
{"g_const",6},{"$(g_a)",1},{"$(g_const)",6},{"(yes()?$(g_a):make(3))",1},{"(no()?make(3):$(g_const))",6},{"(yes()?$(local):$(g_a))",7},
{"same(g_a)",1,true},{"same(same(local))",7,true},{"(yes()?same(g_a):g_b)",1,true},{"(no()?make(3):same(g_b))",2,true},
{"g_handle",1,true},{"g_handles[0]",2,true},{"(yes()?g_handle:g_handles[0])",1,true},{"(yes()?g_handle:g_b)",1,true},{"same(g_holder.member)",4,true}
};
for(const Type& type:types){
const std::string& name=type.name;
const auto changed=[&](const std::string& object){
std::string all;
for(const char letter:type.change)letter=='@'?all.append(object):all.append(1,letter);
return all;
};
std::string script=type.functions+"\nclass holder{"+name+" member=make(4);void take("+name+" v){g_seen=value(v);"+changed("v")+"}int opIndex("+name+" v){g_seen=value(v);"+changed("v")+"return 0;}}\nint g_seen=0;"+name+" g_a=make(1),g_b=make(2);const "+name+" g_const=make(6);holder g_holder;array<"+name+"> g_list={make(5)};void take("+name+" v){g_seen=value(v);"+changed("v")+"}void take_in("+name+"&in v){g_seen=value(v);"+changed("v")+"}void take_two("+name+" v,"+name+"&in w){g_seen=value(v)==value(w)?value(v):-1;"+changed("v")+changed("w")+"}\nvoid whole(string way,int expected,int local){if(g_seen!=expected||value(g_a)!=1||value(g_b)!=2||value(g_const)!=6||value(g_holder.member)!=4||value(g_list[0])!=5||local!=7)note(way+\": \"+g_seen+\" \"+value(g_a)+value(g_b)+value(g_const)+value(g_holder.member)+value(g_list[0])+local);g_a=make(1);g_b=make(2);g_holder.member=make(4);g_list[0]=make(5);}\n";
if(type.handles)script+=name+"@ same("+name+"@ v){return v;}"+name+"@ g_handle=g_a;array<"+name+"@> g_handles={g_b};\n";
std::string body;
int number=0;
for(const Expression& expression:expressions){
if(expression.handles&&!type.handles)continue;
// An array or a dictionary cannot be constructed from another.
const bool constructs=!name.starts_with("array")&&name!="dictionary";
if(!constructs&&expression.text.contains('$'))continue;
std::string e;
for(const char letter:expression.text)letter=='$'?e.append(name):e.append(1,letter);
++number;
const std::string returning="give"+std::to_string(number);
script+=name+" "+returning+"(){"+name+" local=make(7);return "+e+";}\n";
const std::string c="g_seen=value(c);"+changed("c");
for(const std::string& way:std::vector<std::string>{"take("+e+");","take_in("+e+");","take_two("+e+","+e+");","g_holder.take("+e+");","int i=g_holder["+e+"];",name+" c="+e+";"+c,name+" c("+e+");"+c,name+" c;c="+e+";"+c,name+" c="+returning+"();"+c,"take("+returning+"());","array<"+name+"> l={"+e+",make(8)};g_seen=value(l[0]);"+changed("l[0]"),"array<"+name+"> l;l.insert_last("+e+");g_seen=value(l[0]);"+changed("l[0]")}){
if(!constructs&&way.starts_with(name+" c("))continue;
// The text of the way, as it is written in the script.
std::string quoted;
for(const char letter:way)letter=='"'?quoted.append("\\\""):quoted.append(1,letter);
body+="void t"+std::to_string(body.size())+"(){"+name+" local=make(7);"+way+"whole(\""+quoted+"\","+std::to_string(expression.value)+",value(local));}\n";
}
}
std::string calls;
for(std::size_t at=body.find("void t");at!=std::string::npos;at=body.find("\nvoid t",at+1)){
if(body[at]=='\n')++at;
calls+=body.substr(at+5,body.find('(',at)-at-5)+"();";
}
expect(script+body+"void main(){"+calls+"}","");
}
}

TEST_CASE("an object from a handle to a derived class is copied like any other when it is one side of a condition")
{
// The handle becomes an object of the base class, and that a handle again, which must not pass for one that nothing else has.
const std::string types="class thing{int n;thing(){n=0;}thing(int k){n=k;}}class derived:thing{derived(){n=1;}derived@ self(){return this;}}thing make(int n){return thing(n);}derived g_a;derived@ kept(){return g_a;}derived@ g_handle=g_a;\n"
"void take(thing v){v.n=99;}void take_in(thing&in v){v.n=99;}void unchanged(){note(\"\"+g_a.n);g_a.n=1;}\n";
expect(types+"void main(){take(yes()?g_a.self():make(3));unchanged();take(no()?make(3):kept());unchanged();take(yes()?g_handle:thing(3));unchanged();take_in(yes()?g_a.self():make(3));unchanged();take_in(no()?thing(3):g_a.self());unchanged();thing t=yes()?kept():make(3);t.n=99;unchanged();array<thing> l={yes()?g_a.self():make(3)};l[0].n=99;unchanged();}","1 1 1 1 1 1 1");
}

TEST_CASE("an object that an expression has just made is passed by value without a copy")
{
const std::string thing=R"(
int g_copies=0;
class thing{int n;thing(){n=0;}thing(int k){n=k;}thing(const thing&in o){n=o.n;++g_copies;}thing& opAssign(const thing&in o){n=o.n;++g_copies;return this;}thing opAdd(const thing&in o){return thing(n+o.n);}}
class derived:thing{derived(int k){super(k);}}
thing g_kept(5);
thing make(int n){return thing(n);}
thing@ handle(int n){return thing(n);}
thing@ kept(){return g_kept;}
void change(thing v){v.n=99;}
void change_in(thing&in v){v.n=99;}
int read(const thing&in v){return v.n;}
void copies(){note(""+g_copies);g_copies=0;}
)";
expect(thing+"void main(){change(thing(4));change(thing());change(5);change(make(6));change(thing(4)+make(5));change(derived(4));change_in(thing(4));change_in(make(5));copies();}","0");
expect(thing+"void main(){change(yes()?thing(7):thing(8));change(no()?make(3):thing(7));change(yes()?(no()?make(3):thing(7)):thing(8));change_in(yes()?thing(7):make(8));array<thing> l={thing(1),make(2),yes()?thing(3):make(4)};copies();}","0");
// One that has a handle elsewhere, or may have one, is copied once. A function that cannot change it gets it as it is.
expect(thing+"void main(){change(kept());copies();change(handle(3));copies();change(yes()?g_kept:thing(3));copies();change_in(yes()?thing(3):g_kept);copies();read(kept());read(yes()?g_kept:thing(3));copies();}","1 1 1 1 0");
}

TEST_CASE("an index given by value to a virtual property is a copy, also when the property is an output argument")
{
// The assignment to an output argument leaves the object that was copied to the clean-up of the whole statement, and the copy released it as well.
// Whether it did depended on the constructors of the class.
for(const std::string copies:{"","key(){}","key(){}key& opAssign(const key&in o){k=o.k;return this;}","key(){}key(const key&in o){k=o.k;}","key(){}key(string a){}"})
expect("class key{int k=0;string s=text(1);"+copies+"key@ self(){return this;}}"+R"(
class keyed{
int got=0;
void set_by_value(key x,int v)property{got=x.k*10+v;x.k=99;}
void set_by_in(key&in x,int v)property{got=x.k*10+v;x.k=99;}
}
key ka,kb;
key@ kh(){return ka;}
key made(int n){key a;a.k=n;return a;}
void give(int&out a){a=1;}
void main(){
ka.k=4;kb.k=5;
keyed p;
give(p.by_value[yes()?ka:kb]);note(p.got+"/"+ka.k);give(p.by_in[yes()?ka:kb]);note(p.got+"/"+ka.k);
give(p.by_value[kh()]);note(p.got+"/"+ka.k);give(p.by_in[kh()]);note(p.got+"/"+ka.k);
give(p.by_value[yes()?ka.self():kb]);note(p.got+"/"+ka.k);give(p.by_in[no()?ka:kb.self()]);note(p.got+"/"+kb.k);
give(p.by_value[made(6)]);note(""+p.got);give(p.by_in[yes()?made(7):kb]);note(""+p.got);
})","41/4 41/4 41/4 41/4 41/4 51/5 61 71");
}

TEST_CASE("the engine's own copies of an object are made alike from source and from bytecode")
{
// The bytecode did not say which constructor makes a copy: a game that was built took the default constructor and opAssign instead, and for a
// derived object only the default constructor.
const std::string enemy=R"(
class enemy{int hp;enemy(){hp=0;note("new");}enemy(int k){hp=k;}enemy(const enemy&in o){hp=o.hp;note("copy");}enemy& opAssign(const enemy&in o){hp=o.hp;note("assign");return this;}}
class boss:enemy{boss(){super(5);}}
)";
expect(enemy+"void main(){boss x;array<enemy> l;l.insert_last(x);note(\"\"+l[0].hp);enemy y(7);l.insert_last(y);note(\"\"+l[1].hp);array<enemy> m=l;note(\"\"+m[1].hp);}","copy 5 copy 7 new new assign assign 7");
expect(enemy+"void main(){boss x;dictionary d;d.set(\"x\",x);enemy y(7);d.set(\"y\",y);enemy z(1);d.get(\"y\",z);note(\"\"+z.hp);}","copy copy new assign assign 7");
// A class that has only one of the two, or neither: the compiler gives it the constructor. Then shared and derived classes, and one that is
// copied from a handle.
expect("class only_copied{int n=1;only_copied(){}only_copied(const only_copied&in o){n=o.n;note(\"copy\");}}class only_assigned{int n=1;only_assigned& opAssign(const only_assigned&in o){n=o.n;note(\"assign\");return this;}}class neither{int n=1;string s;}\n"
"void main(){array<only_copied> a;only_copied x;x.n=2;a.insert_last(x);array<only_assigned> b;only_assigned y;y.n=3;b.insert_last(y);array<neither> c;neither z;z.n=4;z.s=text(1);c.insert_last(z);note(\"\"+a[0].n+b[0].n+c[0].n+(c[0].s==text(1)));}","copy 234true");
expect("shared class base{int n=1;base(){}base(const base&in o){n=o.n+10;}}class derived:base{derived(){}derived(const derived&in o){super(o);n+=100;}}shared class of_handle{int n=1;of_handle(){}of_handle(of_handle@ o){n=o.n+20;}}\n"
"void main(){array<base> a;derived x;x.n=2;a.insert_last(x);array<derived> b;b.insert_last(x);array<of_handle> c;of_handle y;y.n=3;c.insert_last(y);note(a[0].n+\" \"+b[0].n+\" \"+c[0].n);}","12 112 23");
}

TEST_CASE("an array's list takes an object of a derived class, whatever its base class has for copies")
{
// Without a copy constructor that the list could use, the engine lost the type of the value: "Can't implicitly convert from '<unrecognized token>'".
for(const std::string members:{"","base(){}","base(int k){n=k;}base(){}","base(){}base(const base&in o){n=o.n;}","base& opAssign(const base&in o){n=o.n;return this;}","base(){}base(int k){n=k;}base& opAssign(const base&in o){n=o.n;return this;}"})
expect("class base{int n=1;string s;"+members+"}class derived:base{derived(){n=5;s=text(5);}}\n"
"derived make(){return derived();}void main(){derived x;base y;y.n=2;array<base> a={x};array<base> b={y,x,make(),derived(),yes()?x:derived()};array<array<base>> c={{x},{y,x}};note(\"\"+a[0].n+\" \"+b[1].n+\" \"+b[2].n+\" \"+b[3].n+\" \"+b[4].n+\" \"+c[1][1].n+\" \"+x.n);a[0].n=8;note(\"\"+x.n);}","5 5 5 5 5 5 5 5");
}

TEST_CASE("a mixin class can bring the opAssign of the class that includes it")
{
// It crashed the compiler, alone and next to an opAssign for another type.
for(const std::string own:{"","counted& opAssign(int k){n=k;return this;}"})
expect("mixin class counting{int n;counted& opAssign(const counted&in o){n=o.n+1;return this;}}class counted:counting{"+own+"}class from_counted:counted{}class holder{counted c;}\n"
"void main(){counted a,b;a.n=1;b=a;from_counted c,d;c.n=3;d=c;holder e,f;e.c.n=6;f=e;array<counted> l(1);l[0]=a;note(\"\"+b.n+d.n+f.c.n+l[0].n);}","2472");
}

TEST_CASE("every number in a script is the same in its bytecode")
{
// Around every power of two, as the bytecode writes a number in one to nine bytes: as integers of 64 and 32 bits, and as the bits of a double
// and a float. The lowest int64 and -0.0, whose bits are the same, came back as 0.
std::vector<std::uint64_t> values;
for(int bit=0;bit<64;++bit)
for(const std::uint64_t near:{(std::uint64_t{1}<<bit)-1,std::uint64_t{1}<<bit,(std::uint64_t{1}<<bit)+1}){
values.push_back(near);
values.push_back(0-near);
}
struct Kind{
std::string name;
std::string literal(std::uint64_t value) const
{
if(name=="uint64")return std::to_string(value);
if(name=="int"){
const auto number=static_cast<std::int32_t>(value);
return number==std::numeric_limits<std::int32_t>::min()?"(-2147483647-1)":std::to_string(number);
}
if(name=="uint")return std::to_string(static_cast<std::uint32_t>(value));
if(name=="int64"){
const auto number=static_cast<std::int64_t>(value);
return number==std::numeric_limits<std::int64_t>::min()?"(-9223372036854775807-1)":std::to_string(number);
}
char text[64];
const auto written=[&](auto number,const char* suffix){
if(!std::isfinite(number))return std::string();
return std::string(text,std::to_chars(text,text+sizeof(text),number,std::chars_format::scientific).ptr)+suffix;
};
return name=="double"?written(std::bit_cast<double>(value),""):written(std::bit_cast<float>(static_cast<std::uint32_t>(value)),"f");
}
};
for(const Kind& kind:{Kind{"int64"},Kind{"uint64"},Kind{"int"},Kind{"uint"},Kind{"double"},Kind{"float"}}){
const bool wide=kind.name=="int64"||kind.name=="uint64"||kind.name=="double";
CAPTURE(kind.name);
std::string body;
std::string globals;
std::vector<std::uint64_t> expected;
for(const std::uint64_t value:values){
const std::string literal=kind.literal(value);
if(literal.empty())continue;
const std::string number=std::to_string(expected.size());
// As an argument, a variable, a global variable, a constant and a default argument.
globals+=kind.name+" g_"+number+"="+literal+";const "+kind.name+" g_const"+number+"="+literal+";void f"+number+"("+kind.name+" a="+literal+"){seen(a);}\nvoid t"+number+"(){seen("+literal+");"+kind.name+" v=0;v="+literal+";seen(v);seen(g_"+number+");seen(g_const"+number+");f"+number+"();}\n";
body+="t"+number+"();";
for(int times=0;times<5;++times)expected.push_back(wide?value:value&0xFFFFFFFFU);
}
ScriptFixture fixture;
static std::vector<std::uint64_t> seen;
const std::string declaration="void seen("+kind.name+")";
// The bits, whatever the type.
REQUIRE(fixture.engine->RegisterGlobalFunction(declaration.c_str(),asFUNCTION(+[](asIScriptGeneric* call){
const bool eight=call->GetEngine()->GetSizeOfPrimitiveType(call->GetArgTypeId(0))==8;
seen.push_back(eight?call->GetArgQWord(0):call->GetArgDWord(0));
}),asCALL_GENERIC)>=0);
for(asIScriptModule* module:zodiac_test::compile_in_every_form(fixture.engine,fixture.messages,globals+"void main(){"+body+"}")){
CAPTURE(std::string(module->GetName()));
seen.clear();
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void main()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
context->Release();
REQUIRE(seen.size()==expected.size());
for(std::size_t place=0;place<seen.size();++place)
if(seen[place]!=expected[place])FAIL_CHECK("number ",place/5," way ",place%5,": ",seen[place]," and not ",expected[place]);
}
}
}
