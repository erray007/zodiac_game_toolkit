// Tests what expressions of a script give, where AngelScript 2.39.0 gave something else:
// - A function converted to a funcdef and called where it stands (cmake/patches/angelscript-called-function.patch).
// - An object passed by value that comes from a handle or from one of the sides of a condition (cmake/patches/angelscript-by-value.patch).
// - The lowest 64 bit integer and the double -0.0 in a script loaded from bytecode (cmake/patches/angelscript-lowest-integer.patch).
// - Copies that the engine makes of an object of a script loaded from bytecode (cmake/patches/angelscript-loaded-copies.patch).
// - An object of a derived class in an array's list (cmake/patches/angelscript-list-element.patch).
// - An opAssign that a class gets from a mixin class (cmake/patches/angelscript-mixin-assignment.patch).
// - Copies of an object of a class that cannot be copied (cmake/patches/angelscript-not-copyable.patch).
// - Named arguments in another order than the parameters (cmake/patches/angelscript-named-arguments.patch).
// - An output argument that is a virtual property with a handle (cmake/patches/angelscript-property-assignment.patch).
// - Copies made by a copy constructor that takes a handle (cmake/patches/angelscript-handle-constructor.patch).
// - A global variable or a member that starts with a dictionary value a function gives (cmake/patches/angelscript-held-value.patch).
// - An object given to a parameter that is a reference to a handle by its opImplCast (cmake/patches/angelscript-handle-argument.patch).
// - A handle that a dictionary gives by the cast operators of the stored object's class (cmake/patches/angelscript-script-cast.patch).
// - Copies made by an opAssign that takes a reference to a handle (cmake/patches/angelscript-handle-assignment.patch).
// - A script function that takes any number of arguments, which is refused (cmake/patches/angelscript-variadic-script.patch).
// - The engine's own copies of a dictionary_value (cmake/patches/angelscript-auxiliary-copy.patch).
// - What such a copy leaves when the opAssign of a member or an element throws (cmake/patches/angelscript-stopped-copy.patch).
// - An assignment between objects of a class that inherits its opAssign (cmake/patches/angelscript-inherited-assignment.patch).
// - A shared class with a deleted opAssign in several modules (cmake/patches/angelscript-shared-deleted.patch).
// - Copies that only fail at run time, of arrays with objects that cannot be copied (cmake/patches/angelscript-copy-exception.patch).
// - A cast by an operator that returns a reference, or of a reference to a handle (cmake/patches/angelscript-cast-reference.patch).
// - The call of a function handle that is a reference parameter (cmake/patches/angelscript-called-reference.patch).
// - Reading a member that the constructor has not made (cmake/patches/angelscript-missing-member.patch).
// - An object given to a parameter of any type of a function that returns a reference (cmake/patches/angelscript-any-argument.patch).
// - A member declared with an expression in which a name is also a constructor's local variable (cmake/patches/angelscript-member-scope.patch).
// - The order in which a constructor makes the members, and what assigning one there does (cmake/patches/angelscript-member-order.patch).
// - A handle that is set to the object it has, or also by the destructor of that object (cmake/patches/angelscript-handle-copy.patch).
// - A class with a member that only its own class can copy (cmake/patches/angelscript-private-copy.patch).
// - The place of an error in an argument that is an assignment in parentheses (cmake/patches/angelscript-argument-place.patch).
// - A constructor that returns before its call to super(), which is refused (cmake/patches/angelscript-early-return.patch).
// - A copy of an object in which a destructor takes one of the two objects away (cmake/patches/angelscript-copied-objects.patch).
// - An object from a handle given to an &inout parameter of a function that clears the handle (cmake/patches/angelscript-inout-object.patch).
// - A copy from an array's element that the class's own opAssign or copy constructor destroys (cmake/patches/angelscript-copy-source.patch).
// - An output argument that is an object with a handle to it (cmake/patches/angelscript-output-object.patch).
// - The call of what a virtual property gives (cmake/patches/angelscript-called-property.patch).
// - A funcdef that names itself or one declared later (cmake/patches/angelscript-later-funcdef.patch).
// - The use of what a handle assignment gives (cmake/patches/angelscript-used-assignment.patch).
// - An argument that a constructor cannot take, which is one error (cmake/patches/angelscript-constructor-argument.patch).
// - A member that is gone when the destructor of an earlier one reads it (cmake/patches/angelscript-cleared-member.patch).
// - A condition with a handle assignment on both sides (cmake/patches/angelscript-assigned-condition.patch).
// - An object that the destructor of its member keeps (cmake/patches/angelscript-kept-owner.patch).
// - A comparison of a handle with the result of a void function, which is an error (cmake/patches/angelscript-compared-void.patch).
// - A member of an object from a handle in parentheses (cmake/patches/angelscript-handle-member.patch).
// - What the destructor of a member puts into a later handle of the same object (cmake/patches/angelscript-filled-handle.patch).
// - A function handle to a method of an object that a destructor lets go of meanwhile (cmake/patches/angelscript-delegate-object.patch).
// Each script runs from source, from bytecode and from bytecode without debug info, as a release has it, with and without the engine's line cues.
// CI also runs this test under AddressSanitizer (ci.yml).
#include "script_fixture.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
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
// Runs "void main()" of the script in every form and expects these notes. prepare can register more for the script.
void expect(const std::string& body,const std::string& notes,void (*prepare)(asIScriptEngine*)=nullptr)
{
for(const bool line_cues:{true,false}){
ScriptFixture fixture;
REQUIRE(fixture.engine->SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES,!line_cues)>=0);
if(prepare)prepare(fixture.engine);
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

TEST_CASE("a function handle that is a reference parameter can be called where it stands")
{
// The call took the address of the handle for the function: a crash.
expect(R"(
funcdef int number(int);
funcdef number@ passing(number@&in);
funcdef void giving(number@&out);
int twice(int a){return a*2;}
int next(int a){return a+1;}
int bad(int a){throw("no");return a;}
number@ pass(number@&in f){return f;}
void give(number@&out f){@f=next;}
class holder{
int k=3;
int plus(int a){return a+k;}
int run(number@&in f,int a){return f(a)+f(f(a));}
}
int in_brackets(number@&in f){return (f)(5);}
int constant(const number@&in f){return f(5);}
int given(number@&out f){@f=twice;return f(6);}
int from_list(array<number@>&in f){return f[0](5);}
int changed(number@&in f){const int a=f(10);@f=next;return a+f(10)+(yes()?f(1):0);}
int nested(passing@&in p,number@&in f){return p(f)(7);}
int deep(number@&in f,int n){return n==0?f(0):deep(f,n-1)+f(n);}
int copied(number@&in f){number@ g=f;return g(1)+f(1);}
int caught(number@&in f){try{return f(1);}catch{return -1;}}
// The function's last handle goes while the function runs.
class once{int n=8;number@ mine;int run(int a){@mine=null;return a+n;}}
int last(number@&in f){return f(1);}
void main(){
holder h;note(""+h.run(twice,3)+" "+h.run(number(h.plus),3)+" "+in_brackets(twice)+" "+constant(next));
number@ g;note(""+given(g)+g(1));giving@ s=give;s(g);note(""+g(1)+from_list({g}));
note(""+changed(twice)+" "+nested(pass,twice)+" "+deep(next,5)+" "+copied(function(a){return a+50;})+" "+caught(bad)+caught(twice));
once o;@o.mine=number(o.run);note(""+last(o.mine)+(o.mine is null));note(""+last(number(once().run)));
number@ none;note(""+caught(none));
}
)","18 15 10 6 122 26 33 14 21 102 -12 9true 9 -1");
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

TEST_CASE("only a constructor from the class's own type copies its objects, also from bytecode")
{
// A constructor from the base class or from another class would read an object of the wrong class.
expect(R"(
class base{int n=1;}
class other{int n=2;string s=text(2);}
class from_base:base{int m=3;from_base(){}from_base(const base&in o){m=100+o.n;}}
class from_base_handle:base{int m=3;from_base_handle(){}from_base_handle(base@ o){m=100+o.n;}}
class from_other{int m=3;from_other(){}from_other(const other&in o){m=200+o.n;}}
class from_other_handle{int m=3;from_other_handle(){}from_other_handle(other@ o){m=200+o.n;}}
void main(){
from_base a;a.n=6;a.m=5;array<from_base> l;l.insert_last(a);note(""+l[0].n+l[0].m);
from_base_handle b;b.n=6;b.m=5;array<from_base_handle> m;m.insert_last(b);note(""+m[0].n+m[0].m);
from_other c;c.m=5;array<from_other> o;o.insert_last(c);note(""+o[0].m);
from_other_handle d;d.m=5;array<from_other_handle> p;p.insert_last(d);note(""+p[0].m);
}
)","65 65 5 5");
// One that takes its own class by value would need itself for its argument, without end.
expect("class enemy{int m=3;enemy(){}enemy(enemy o){m=100+o.m;}}void main(){enemy a;a.m=5;array<enemy> l;l.insert_last(a);note(\"\"+l[0].m);}","5");
}

TEST_CASE("a script that is compiled later copies the base part with the copy constructor of a shared class loaded from bytecode")
{
// The generated copy constructor of a derived class calls that of its base class, which the bytecode has to name.
for(const std::string parameter:{"const base&in","const base@"})
for(int form=0;form<3;++form){
CAPTURE(parameter);
CAPTURE(form);
const std::string base="shared class base{int n=1;base(){}base("+parameter+" o){n=o.n+10;}}\n";
zodiac_test::ByteCode saved;
if(form>0){
ScriptFixture earlier;
asIScriptModule* const compiled=zodiac_test::compile_in_every_form(earlier.engine,earlier.messages,base).front();
REQUIRE(compiled->SaveByteCode(&saved,form==2)>=0);
}
ScriptFixture fixture;
asIScriptModule* const first=fixture.engine->GetModule("first",asGM_ALWAYS_CREATE);
if(form==0){
REQUIRE(first->AddScriptSection("first",base.c_str())>=0);
REQUIRE(first->Build()>=0);
}else REQUIRE(first->LoadByteCode(&saved)>=0);
asIScriptModule* const second=fixture.engine->GetModule("second",asGM_ALWAYS_CREATE);
REQUIRE(second->AddScriptSection("second","external shared class base;class derived:base{int m=2;}int take(derived d){return 100*d.n+d.m;}int main(){derived a;a.n=5;a.m=7;return take(a);}")>=0);
const int built=second->Build();
CAPTURE(fixture.messages);
REQUIRE(built>=0);
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(second->GetFunctionByDecl("int main()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
CHECK(context->GetReturnDWord()==1507);
context->Release();
}
}

TEST_CASE("a shared class with a deleted opAssign can be declared in several modules")
{
// The second module found no such method and said that its class did not match.
const std::string counter="shared class counter{int n=1;counter(){}counter(const counter&in)delete;counter& opAssign(const counter&in)delete;int more(int a){return a+n;}}\n";
const std::string script=counter+"shared class derived:counter{int m=2;}int main(){counter a;a.n=4;derived b;return 100*a.more(1)+10*b.more(1)+b.m;}";
for(int form=0;form<3;++form)
for(int next=0;next<3;++next){
CAPTURE(form);
CAPTURE(next);
ScriptFixture fixture;
for(const int kind:{form,next}){
zodiac_test::ByteCode saved;
if(kind>0){
ScriptFixture earlier;
asIScriptModule* const compiled=earlier.engine->GetModule("compiled",asGM_ALWAYS_CREATE);
REQUIRE(compiled->AddScriptSection("compiled",script.c_str())>=0);
REQUIRE(compiled->Build()>=0);
REQUIRE(compiled->SaveByteCode(&saved,kind==2)>=0);
}
asIScriptModule* const module=fixture.engine->GetModule(fixture.engine->GetModuleCount()==0?"first":"second",asGM_ALWAYS_CREATE);
int made=0;
if(kind==0){
REQUIRE(module->AddScriptSection("script",script.c_str())>=0);
made=module->Build();
}else made=module->LoadByteCode(&saved);
CAPTURE(fixture.messages);
REQUIRE(made>=0);
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("int main()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
CHECK(context->GetReturnDWord()==522);
context->Release();
}
}
// Another class of the same name still does not match, and nothing can be assigned in the second module either.
const std::string other="Shared type 'counter' doesn't match the declaration in module 'first'";
const std::string with_assignment="shared class counter{int n=1;counter(){}counter(const counter&in)delete;counter& opAssign(const counter&in o){n=o.n;return this;}int more(int a){return a+n;}}\n";
for(const auto& [first,second,message]:std::vector<std::array<std::string,3>>{
{counter,with_assignment,other},
{"shared class counter{int n=1;int more(int a){return a+n;}}",counter,other},
{counter,counter+"void main(){counter a,b;a=b;}","An object of class 'counter' cannot be assigned by value: the opAssign of the class is deleted"+std::string(". Give 'counter' the method 'counter &opAssign(const counter &in)'")}}){
CAPTURE(second);
ScriptFixture fixture;
asIScriptModule* const original=fixture.engine->GetModule("first",asGM_ALWAYS_CREATE);
REQUIRE(original->AddScriptSection("script",first.c_str())>=0);
REQUIRE(original->Build()>=0);
asIScriptModule* const later=fixture.engine->GetModule("second",asGM_ALWAYS_CREATE);
REQUIRE(later->AddScriptSection("script",second.c_str())>=0);
CHECK(later->Build()<0);
CAPTURE(fixture.messages);
CHECK(fixture.messages.contains(message));
}
}

TEST_CASE("a shared class matches that of another module by its opAssign, and whatever the order of its methods, from source and from bytecode")
{
// A module that deleted the opAssign which the class there has used it without a word, or ended in an assertion of the engine when it was loaded.
const auto script=[](const std::string& methods){return "shared class counter{int n=1;counter(){}counter(const counter&in)delete;"+methods+"}int main(){counter a;a.n=4;return 10*a.more(1)+a.less(1);}";};
const std::string more="int more(int a){return n+a;}";
const std::string less="int less(int a){return n-a;}";
const std::string removed="counter& opAssign(const counter&in)delete;";
const std::string assigned="counter& opAssign(const counter&in o){n=o.n;return this;}";
const std::string number="counter& opAssign(int a){n=a;return this;}";
struct Pair{
std::string first,second;
bool match;
};
for(const Pair& pair:std::vector<Pair>{
{assigned+more+less,removed+more+less,false},
{more+less+assigned,removed+more+less,false},
{removed+more+less,assigned+more+less,false},
{removed+more+less,more+less+assigned,false},
{removed+more+less,less+more+removed,true},
{assigned+more+less,less+assigned+more,true},
{more+less,less+more,true},
// The default assignment is not a deleted one, and a module need not name every method of the class.
{more+less,removed+more+less,false},
{removed+more+less,more+less,true},
{assigned+number+more+less,number+more+less,true},
{number+assigned+more+less,assigned+more+less,true},
{assigned+number+more+less,removed+number+more+less,false},
{number+more+less,removed+number+more+less,true},
{number+more+less,assigned+number+more+less,false},
{removed+number+more+less,number+more+less,true}})
for(int form=0;form<3;++form)
for(int next=0;next<3;++next){
CAPTURE(pair.first);
CAPTURE(pair.second);
CAPTURE(form);
CAPTURE(next);
ScriptFixture fixture;
const auto add=[&](const char* name,const std::string& methods,int kind){
asIScriptModule* const module=fixture.engine->GetModule(name,asGM_ALWAYS_CREATE);
if(kind==0){
REQUIRE(module->AddScriptSection("script",script(methods).c_str())>=0);
return module->Build();
}
zodiac_test::ByteCode saved;
ScriptFixture earlier;
asIScriptModule* const compiled=earlier.engine->GetModule("compiled",asGM_ALWAYS_CREATE);
REQUIRE(compiled->AddScriptSection("compiled",script(methods).c_str())>=0);
REQUIRE(compiled->Build()>=0);
REQUIRE(compiled->SaveByteCode(&saved,kind==2)>=0);
return module->LoadByteCode(&saved);
};
const auto run=[&](const char* name){
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(fixture.engine->GetModule(name)->GetFunctionByDecl("int main()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
CHECK(context->GetReturnDWord()==53);
context->Release();
};
REQUIRE(add("first",pair.first,form)>=0);
const int made=add("second",pair.second,next);
CAPTURE(fixture.messages);
if(pair.match){
REQUIRE(made>=0);
run("second");
}else{
CHECK(made<0);
CHECK(fixture.messages.contains("Shared type 'counter' doesn't match the declaration in module 'first'"));
}
run("first");
}
}

TEST_CASE("a module that only names a shared class as external takes the one that is there, whatever its opAssign")
{
// Its bytecode says that the class it was compiled with has a deleted opAssign. That is only compared where the class is declared.
const std::string start="shared class counter{int n=1;counter(){}counter(const counter&in)delete;int more(int a){return n+a;}";
const std::string removed=start+"counter& opAssign(const counter&in)delete;}";
const std::string assigned=start+"counter& opAssign(const counter&in o){n=o.n;return this;}}";
const auto build=[](ScriptFixture& fixture,const char* name,const std::string& script){
asIScriptModule* const module=fixture.engine->GetModule(name,asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("script",script.c_str())>=0);
REQUIRE(module->Build()>=0);
return module;
};
for(const bool strip:{false,true}){
CAPTURE(strip);
zodiac_test::ByteCode saved;
{
ScriptFixture earlier;
build(earlier,"first",removed);
REQUIRE(build(earlier,"second","external shared class counter;int main(){counter a;a.n=4;return a.more(1);}")->SaveByteCode(&saved,strip)>=0);
}
ScriptFixture fixture;
build(fixture,"first",assigned);
asIScriptModule* const module=fixture.engine->GetModule("second",asGM_ALWAYS_CREATE);
const int loaded=module->LoadByteCode(&saved);
CAPTURE(fixture.messages);
REQUIRE(loaded>=0);
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("int main()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
CHECK(context->GetReturnDWord()==5);
context->Release();
}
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

namespace {
// Classes whose objects cannot be assigned, each with an int n: by their own hand, through a base class and through a member. Those of the first
// part can be copied by their copy constructor, which AngelScript makes when the script has none; those of the second cannot be copied at all.
constexpr std::string_view uncopyable=R"(
class holds_other{other f;int get_n()const property{return f.n;}void set_n(int v)property{f.n=v;}}
class other{int n;other& opAssign(int k){n=k;return this;}}
class from_other:other{string s=text(1);}
class unassignable{int n;unassignable& opAssign(const unassignable&in)delete;}
class from_unassignable:unassignable{string s=text(1);}
class holds_unassignable{string s=text(1);unassignable f;int get_n()const property{return f.n;}void set_n(int v)property{f.n=v;}}
class constructed{int n;constructed(){}constructed(const constructed&in o){n=o.n;}constructed& opAssign(const constructed&in)delete;}

class holds_unique{string s=text(1);unique f;int get_n()const property{return f.n;}void set_n(int v)property{f.n=v;}}
class from_holder:holds_unique{int m;}
class unique{int n;string s=text(1);unique(){++g_live;}~unique(){--g_live;}unique(const unique&in)delete;unique& opAssign(const unique&in)delete;}
class from_unique:unique{int m;}
int g_live=0;
)";
const std::vector<std::string> only_constructed{"other","from_other","holds_other","unassignable","from_unassignable","holds_unassignable","constructed"};
const std::vector<std::string> never_copied{"unique","from_unique","holds_unique","from_holder"};
// Puts name in place of $.
std::string with_name(std::string_view text,const std::string& name)
{
std::string all;
for(const char letter:text)letter=='$'?all.append(name):all.append(1,letter);
return all;
}
// The script must not compile, and one of the engine's messages must be this one.
void refuse(const std::string& body,const std::string& message)
{
CAPTURE(body);
ScriptFixture fixture;
asIScriptModule* const module=fixture.engine->GetModule("source",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("source",(std::string(prelude)+body).c_str())>=0);
CHECK(module->Build()<0);
if(!fixture.messages.contains(": "+message+"\n"))CHECK(fixture.messages==message);
}
// The errors of a script that must not compile, one a line, each with its line in the body. Without the lines that say what is being compiled.
std::string errors_of(const std::string& body)
{
CAPTURE(body);
ScriptFixture fixture;
asIScriptModule* const module=fixture.engine->GetModule("source",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("",(std::string(prelude)+body).c_str())>=0);
CHECK(module->Build()<0);
const auto lines_before=static_cast<int>(std::ranges::count(prelude,'\n'));
std::string errors;
for(std::size_t start=0;start<fixture.messages.size();){
const std::size_t end=fixture.messages.find('\n',start);
const std::string line=fixture.messages.substr(start,end-start);
start=end+1;
const std::size_t text=line.find("): ");
if(!line.starts_with(" (")||text==std::string::npos||line.contains("): Compiling "))continue;
errors+=(errors.empty()?"":"\n")+std::to_string(std::stoi(line.substr(2))-lines_before)+line.substr(text+1);
}
return errors;
}
std::string give_assignment(const std::string& name)
{
return with_name(". Give '$' the method '$ &opAssign(const $ &in)'",name);
}
std::string give_copy(const std::string& name)
{
return with_name(". Give '$' the constructor '$(const $ &in)' or the method '$ &opAssign(const $ &in)'",name);
}
}

TEST_CASE("a script that copies an object of a class that cannot be copied does not compile")
{
const std::string classes(uncopyable);
const std::vector<std::pair<std::string,std::string>> reasons{
{"other","no opAssign of the class takes a 'const other &in'"},
{"from_other","its base class 'other' cannot be assigned"},
{"holds_other","its member 'f' of type 'other' cannot be assigned"},
{"unassignable","the opAssign of the class is deleted"},
{"from_unassignable","its base class 'unassignable' cannot be assigned"},
{"holds_unassignable","its member 'f' of type 'unassignable' cannot be assigned"},
{"constructed","the opAssign of the class is deleted"},
{"unique","the opAssign of the class is deleted"},
{"from_unique","its base class 'unique' cannot be assigned"},
{"holds_unique","its member 'f' of type 'unique' cannot be assigned"},
{"from_holder","its base class 'holds_unique' cannot be assigned"}};
for(const auto& [name,reason]:reasons){
const std::string text="An object of class '"+name+"' cannot be assigned by value: "+reason+give_assignment(name);
for(const std::string_view way:{
"void main(){$ a,b;a=b;}",
"void main(){$ a;$@ b=a;a=b;}",
"void main(){array<$> l(2);l[0]=l[1];}",
"void main(){$ a;dictionary d;d.get(\"a\",a);}",
"void give($&out a){}void main(){$ a;give(a);}"})refuse(classes+with_name(way,name),text);
refuse(classes+with_name("class holder{int i;$ part;}void main(){holder a,b;a=b;}",name),"An object of class 'holder' cannot be assigned by value: its member 'part' of type '"+name+"' cannot be assigned"+give_assignment("holder"));
}
for(const std::string& name:never_copied){
std::string reason;
for(const auto& [other,why]:reasons)if(other==name)reason=why;
const std::string text="An object of class '"+name+"' cannot be copied: "+reason;
for(const std::string_view way:{
"void take($ a){}void main(){$ a;take(a);}",
"void take($&in a){}void main(){$ a;take(a);}",
"$ give(){$ a;return a;}void main(){give();}",
"$ g_a;$ give(){return g_a;}void main(){give();}",
"class holder{$ part;$ give(){return part;}}void main(){}",
"funcdef void taking($);void take($ a){}void main(){$ a;taking@ t=take;t(a);}",
"void main(){$ a;array<$> l={a};}",
"void main(){$ a;dictionary d={{\"a\",a}};}"})refuse(classes+with_name(way,name),text+give_copy(name));
refuse(classes+with_name("void main(){$ a;$ b(a);}",name),text+with_name(". Give '$' the constructor '$(const $ &in)'",name));
for(const std::string_view way:{"void main(){$ a;$ b=a;}","void main(){$ a=$();}","void main(){$ a,b;$ c=yes()?a:b;}","void main(){$ a;$@ b=a;$ c=b;}"})refuse(classes+with_name(way,name),"An object of class '"+name+"' cannot be assigned by value: "+reason+give_assignment(name));
}
// Without a constructor for a new object, an opAssign alone would not do.
refuse("class numbered{numbered(int,int){}numbered(const numbered&in)delete;numbered& opAssign(const numbered&in)delete;}void take(numbered a){}void main(){numbered a(1,2);take(a);}","An object of class 'numbered' cannot be copied: the opAssign of the class is deleted. Give 'numbered' the constructor 'numbered(const numbered &in)'");
refuse("class assigned{int n;assigned(){}assigned(const assigned&in)delete;}void main(){assigned a;assigned b(a);}","An object of class 'assigned' cannot be copied: the class has no copy constructor. Give 'assigned' the constructor 'assigned(const assigned &in)'");
// An opAssign that the class inherits would copy the base class's part only. One of its own, for any type, is still called.
const std::string part=classes+"class based{int n;based& opAssign(const based&in o){n=o.n;return this;}}class wider:based{unique u;}\n";
const std::string wider="An object of class 'wider' cannot be assigned by value: its member 'u' of type 'unique' cannot be assigned"+give_assignment("wider");
for(const std::string_view way:{"void main(){wider a,b;a=b;}","void main(){wider a,b;wider@ c=b;a=c;}","void give(wider&out a){}void main(){wider a;give(a);}","class more:wider{}void main(){wider a;more b;a=b;}"})refuse(part+std::string(way),wider);
expect(part+R"(
based g_part;
class own:based{unique u;own& opAssign(own@ o){n=o.n+1;return this;}}
class over:based{unique u;based& opAssign(const based&in o){n=o.n+2;return g_part;}}
class number:based{unique u;number& opAssign(int k){n=k;return this;}}
void main(){own a,b;b.n=1;a=b;over c,d;d.n=1;c=d;number e;e=4;based f;f.n=5;wider g;g=f;based h;h=g;note(""+a.n+c.n+e.n+g.n+h.n);}
)","23455");
// A member of a type of the engine that cannot be copied.
refuse("class logger{file log;}void main(){logger a,b;a=b;}","An object of class 'logger' cannot be assigned by value: its member 'log' of type 'file' cannot be assigned"+give_assignment("logger"));
}

TEST_CASE("an object of a class that cannot be assigned is copied by its copy constructor")
{
const std::string classes(uncopyable);
for(const std::string& name:only_constructed){
CAPTURE(name);
expect(classes+with_name(R"(
class holder{$ part;$ give(){return part;}}
$ make(){$ a;a.n=4;return a;}
int take($ a){int n=a.n;a.n=9;return n;}
int take_in($&in a){int n=a.n;a.n=9;return n;}
void main(){
$ a;a.n=4;holder h;h.part.n=5;
note(""+take(a)+take_in(a)+a.n+take(make())+take(h.give())+h.part.n);
$ b=a;$ c(a);b.n=6;c.n=7;note(""+a.n+b.n+c.n);
array<$> l={a,b};l.insert_last(c);l.insert_at(0,l);l[0].n=8;array<$>@ part=l.slice(2,3);a.n=1;c.n=2;note(""+l[0].n+l[1].n+l[2].n+l[3].n+part[0].n+part.length());
dictionary d;d.set("a",a);d["b"]=a;dictionary e=d;a.n=2;$@ kept;note(""+d.get("a",@kept)+kept.n+e.get("b",@kept)+kept.n);
holder i(h);h.part.n=1;note(""+i.part.n);
// From a returned object, a handle, a condition, a property and an object of a derived class.
$ m=make();@kept=m;$ o=kept;$ p=no()?a:m;$ q=i.give();$ r=l[0];more s;s.n=6;$ t=s;m.n=1;note(""+o.n+p.n+q.n+r.n+t.n+g_first.n+other_holder().first.n);
$@ none;try{$ u=none;note("made");}catch{note(exception_info());}
}
class more:${int extra=1;}
$ g_first=make();
class other_holder{$ first=make();}
)",name),"444455 467 867473 true1true1 5 4458644 Null pointer access");
}
}

TEST_CASE("a copy constructor of a class that cannot be assigned makes its objects")
{
// A class with a file, and a copy constructor that opens nothing: the same calls whatever the object comes from.
expect(R"(
class logger{file log;int n;logger(int k){n=k;}logger(const logger&in o){n=o.n+1;}}
logger make(){logger a(10);return a;}
logger@ made(){return logger(20);}
int take(logger a){return a.n;}
void main(){
logger a(1);logger b=a;logger c(b);logger d=logger(5);logger e=make();logger f=made();logger@ g=a;logger h=g;
note(""+b.n+" "+c.n+" "+d.n+" "+e.n+" "+f.n+" "+h.n+" "+take(a)+" "+take(made()));
}
)","2 3 6 12 21 2 2 21");
}

TEST_CASE("what needs no copy works with a class that cannot be copied")
{
const std::string classes(uncopyable);
std::vector<std::string> names=only_constructed;
names.insert(names.end(),never_copied.begin(),never_copied.end());
for(const std::string& name:names){
CAPTURE(name);
expect(classes+with_name(R"(
class holder{$ part;array<$> parts(2);$@ handle;$& at(int i){return parts[i];}}
int read(const $&in a){return a.n;}
void change($& a){a.n=a.n+1;}
$@ make(int n){$ a;a.n=n;return a;}
void main(){
array<$> l(3);l.resize(5);for(int i=0;i<5;++i)l[i].n=5-i;
l.remove_at(0);l.reverse();change(l[0]);note(""+l.length()+l[0].n+l[3].n);
l.sort(function(a,b){return a.n>b.n;});note(""+l[0].n+l[3].n+read(l[0]));
array<$@> handles={make(7),l[0]};handles.insert_last(make(8));array<$@> more=handles;more.sort(function(a,b){return a.n<b.n;});note(""+more[0].n+more[2].n);
dictionary d;d.set("a",@handles[0]);$@ back;d.get("a",@back);dictionary e=d;note(""+back.n+(back is handles[0]));
holder h;@h.handle=make(3);h.part.n=2;h.at(1).n=1;note(""+h.handle.n+h.part.n+h.parts[1].n);
array<$> none;l=none;note(""+l.length());
holder@ g=holder();$ a;@h.handle=a;note(""+(h.handle is a)+g.parts.length());
}
)",name),"424 424 48 7true 321 0 true2");
}
}

TEST_CASE("a copy that the engine makes of an object that cannot be copied is an exception that names the class, and changes nothing")
{
const std::string script=std::string(uncopyable)+R"(
string kind(const string&in text){return text=="An object of class '$' cannot be copied: "+g_why+". Give '$' the constructor '$(const $ &in)' or the method '$ &opAssign(const $ &in)'"?"copy":text=="An object of class '$' cannot be assigned by value: "+g_why+". Give '$' the method '$ &opAssign(const $ &in)'"?"assign":text;}
string g_why="@";
funcdef void action();
array<$> g_list(2);
array<$> g_other(3);
dictionary g_kept;
class holder{int before=1;array<$> parts;int after=1;}
void run(action@ a)
{
int live=g_live;
try{a();note("done");}catch{note(kind(exception_info()));}
if(g_live!=live)note("live "+(g_live-live));
if(g_list.length()!=2||g_list[0].n!=1||g_list[1].n!=2||g_other.length()!=3||g_other[0].n!=5||g_kept.length()!=1||!g_kept.exists("kept"))note("changed "+g_list.length()+g_list[0].n+g_other.length()+g_kept.length());
}
void main()
{
g_list[0].n=1;g_list[1].n=2;g_other[0].n=5;g_kept.set("kept",1);
CALLS
}
)";
const auto run=[&](const std::string& name,const std::string& why,const std::vector<std::string>& actions,const std::string& notes){
std::string calls;
for(const std::string& action:actions)calls+="run(function(){"+action+"});";
std::string text=with_name(script,name);
text.replace(text.find("CALLS"),5,with_name(calls,name));
text.replace(text.find("\"@\""),3,"\""+why+"\"");
CAPTURE(name);
expect(text,notes);
};
const std::vector<std::string> assignments{"g_list=g_other;","g_other=g_list;","array<$> l=g_list;","array<$> l;l=g_list;","array<array<$>> l(1);l[0]=g_list;"};
const std::string all_assigned="assign assign assign assign assign";
const std::vector<std::string> copies{"$ a;g_list.insert_last(a);","g_list.insert_last(g_list[0]);","$ a;g_list.insert_at(1,a);","g_list.insert_at(1,g_other);","array<$>@ l=g_list.slice(0,2);","array<$>@ l=g_list.slice(1);","$ a;g_kept.set(\"a\",a);","$ a;g_kept[\"kept\"]=a;","$ a;g_kept.set(\"kept\",a);","$ a;array<$> l(2,a);"};
const std::string all_copied="copy copy copy copy copy copy copy copy copy copy";
run("other","no opAssign of the class takes a 'const other &in'",assignments,all_assigned);
run("from_other","its base class 'other' cannot be assigned",assignments,all_assigned);
run("holds_unassignable","its member 'f' of type 'unassignable' cannot be assigned",assignments,all_assigned);
run("constructed","the opAssign of the class is deleted",assignments,all_assigned);
for(const auto& [name,why]:std::vector<std::pair<std::string,std::string>>{{"unique","the opAssign of the class is deleted"},{"from_unique","its base class 'unique' cannot be assigned"},{"holds_unique","its member 'f' of type 'unique' cannot be assigned"},{"from_holder","its base class 'holds_unique' cannot be assigned"}}){
run(name,why,assignments,all_assigned);
run(name,why,copies,all_copied);
// An array in a class is copied with it: an empty one, as every other array, can be.
run(name,why,{"holder a,b;b.after=2;a=b;holder c=b;holder d(b);array<holder> l={b};note(\"\"+a.after+c.after+d.after+l[0].after);","holder a,b;b.parts.resize(1);a=b;"},"2222 done assign");
}
// Types of the engine that cannot be copied, one that a script can have an array of among them.
expect("class logger{file log;device output;}int state(const array<device>&in f){return f.length()*10+f[0].number;}\n"
"void run(int way){array<device> f(1),g(2);f[0].number=7;array<logger> l(1),m;logger a;file b;dictionary d;try{if(way==0)f=g;if(way==1)f.insert_last(g[0]);if(way==2)m=l;if(way==3)m.insert_last(a);if(way==4)d.set(\"a\",b);if(way==5)d.set(\"a\",g[0]);}catch{note(exception_info()+\":\"+state(f)+m.length()+d.length());}}\n"
"void main(){for(int way=0;way<6;++way)run(way);array<device> f,g(2);g=f;note(\"\"+g.length());}",
"An object of type 'device' cannot be assigned by value:1700 An object of type 'device' cannot be copied:1700 An object of class 'logger' cannot be assigned by value: its member 'log' of type 'file' cannot be assigned"+give_assignment("logger")+":1700 An object of class 'logger' cannot be copied: its member 'log' of type 'file' cannot be assigned"+give_copy("logger")+":1700 An object of type 'file' cannot be copied:1700 An object of type 'device' cannot be copied:1700 0",
[](asIScriptEngine* engine){
struct Device{
int number=0;
int references=1;
};
REQUIRE(engine->RegisterObjectType("device",0,asOBJ_REF)>=0);
REQUIRE(engine->RegisterObjectBehaviour("device",asBEHAVE_FACTORY,"device@ f()",asFUNCTION(+[]{return new Device;}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("device",asBEHAVE_ADDREF,"void f()",asFUNCTION(+[](Device* device){++device->references;}),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("device",asBEHAVE_RELEASE,"void f()",asFUNCTION(+[](Device* device){if(--device->references==0)delete device;}),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectProperty("device","int number",asOFFSET(Device,number))>=0);
});
}

TEST_CASE("a class that cannot be copied because of one declared behind it, several steps away, is refused as well")
{
// Each class here is declared before the one that decides about it, so one look at the classes in their order is not enough.
expect(R"(
class c3:c2{int z=3;string s=text(3);}
class c2{int y=2;c1 m;}
class c1:c0{int x=1;}
class c0{int n;c0(){}c0(const c0&in)delete;c0& opAssign(const c0&in)delete;}
class e3:e2{int z=3;string s=text(3);}
class e2{int y=2;e1 m;}
class e1:e0{int x=1;}
class e0{int n;e0& opAssign(const e0&in)delete;}
string kind(){string reason=exception_info();return reason.find("class 'c3' cannot be copied: its base class 'c2' cannot be assigned")>=0?"copy":reason.find("3' cannot be assigned by value: its base class '")>=0?"assign":reason;}
void main()
{
array<c3> a(1),b(2);b[0].m.n=5;
try{a.insert_last(b[0]);note("done");}catch{note(kind());}
try{a=b;note("done");}catch{note(kind());}
note(""+a.length()+a[0].m.n);
array<e3> c(1),d(2);d[0].m.n=5;d[0].z=9;
try{c.insert_last(d[0]);note("done");}catch{note(kind());}
try{c=d;note("done");}catch{note(kind());}
e3 q(c[1]);note(""+c.length()+c[1].m.n+c[1].z+q.m.n+number_in(q.s));
}
)","copy assign 10 done assign 25953");
refuse("class c3:c2{}class c2{c1 m;}class c1:c0{}class c0{c0(){}c0(const c0&in)delete;c0& opAssign(const c0&in)delete;}void take(c3 a){}void main(){c3 a;take(a);}","An object of class 'c3' cannot be copied: its base class 'c2' cannot be assigned"+give_copy("c3"));
refuse("class e3:e2{}class e2{e1 m;}class e1:e0{}class e0{e0& opAssign(const e0&in)delete;}void main(){e3 a,b;b=a;}","An object of class 'e3' cannot be assigned by value: its base class 'e2' cannot be assigned"+give_assignment("e3"));
}

TEST_CASE("a class that cannot be copied is named with its namespace")
{
const std::string classes="namespace a{class p{file f;}namespace b{class p{file f;}class q:a::p{}class r{q m;}}}class s{a::b::r m;}\n";
refuse(classes+"void main(){a::p x,y;x=y;}","An object of class 'a::p' cannot be assigned by value: its member 'f' of type 'file' cannot be assigned. Give 'a::p' the method 'p &opAssign(const p &in)'");
refuse(classes+"void take(a::b::p x){}void main(){a::b::p x;take(x);}","An object of class 'a::b::p' cannot be copied: its member 'f' of type 'file' cannot be assigned. Give 'a::b::p' the constructor 'p(const p &in)' or the method 'p &opAssign(const p &in)'");
refuse(classes+"void main(){a::b::q x,y;x=y;}","An object of class 'a::b::q' cannot be assigned by value: its base class 'a::p' cannot be assigned. Give 'a::b::q' the method 'q &opAssign(const q &in)'");
refuse(classes+"void main(){s x,y;x=y;}","An object of class 's' cannot be assigned by value: its member 'm' of type 'a::b::r' cannot be assigned"+give_assignment("s"));
refuse("namespace a{class n{n(int,int){}n(const n&in)delete;n& opAssign(const n&in)delete;}}void take(a::n x){}void main(){a::n x(1,2);take(x);}","An object of class 'a::n' cannot be copied: the opAssign of the class is deleted. Give 'a::n' the constructor 'n(const n &in)'");
refuse("namespace a{class n{n& opAssign(int i){return this;}}}void main(){a::n x,y;x=y;}","An object of class 'a::n' cannot be assigned by value: no opAssign of the class takes a 'const n &in'. Give 'a::n' the method 'n &opAssign(const n &in)'");
expect(classes+"void main(){array<a::b::p> l(2);try{l.insert_last(l[0]);}catch{note(exception_info());}}","An object of class 'a::b::p' cannot be copied: its member 'f' of type 'file' cannot be assigned. Give 'a::b::p' the constructor 'p(const p &in)' or the method 'p &opAssign(const p &in)'");
}

TEST_CASE("arrays within an array, and arrays in a class, that hold objects that cannot be copied are not copied either")
{
// Whether they can be is only known when the script runs: an empty array can. The exception names the class of the objects, however deep they are.
const std::string script=std::string(uncopyable)+R"(
class holder{int before=1;array<$> parts;int after=1;}
class outer:holder{holder inner;}
class thrower{int n;thrower(){}thrower(const thrower&in)delete;thrower& opAssign(const thrower&in o){n=o.n;if(n==3)throw("three");return this;}}
class holds_thrower{thrower t;}
array<array<$>> g_rows(1);
array<array<$>> g_full(3);
array<array<array<$>>> g_cubes(1);
array<array<array<$>>> g_filled(2);
array<holder> g_holders(1);
holder g_holder;
array<outer> g_outers(1);
outer g_outer;
dictionary g_kept;
array<thrower> g_throwers(1);
array<holds_thrower> g_holds(1);
array<array<thrower>> g_deep(1);
funcdef void action();
string state(){return ""+g_rows.length()+g_rows[0].length()+g_cubes.length()+g_cubes[0].length()+g_holders.length()+g_holders[0].parts.length()+g_outers.length()+g_kept.length()+g_throwers.length()+g_holds.length()+g_deep.length();}
void run(action@ a)
{
const string expected="An object of class '$' cannot be assigned by value: ";
int live=g_live;
string before=state();
try{a();note("done");}catch{string text=exception_info();note(text.starts_with(expected)?"named":text);}
if(g_live!=live)note("live "+(g_live-live));
if(state()!=before)note("changed "+before+" "+state());
}
void main()
{
g_full[1].resize(2);g_filled[1].resize(2);g_filled[1][1].resize(1);g_holder.parts.resize(1);g_outer.inner.parts.resize(1);g_kept.set("kept",1);
CALLS
}
)";
const auto run=[&](const std::vector<std::string>& actions,const std::string& notes){
for(const std::string name:{"unique","holds_unique","from_holder"}){
std::string calls;
for(const std::string& action:actions)calls+="run(function(){"+action+"});";
std::string text=with_name(script,name);
text.replace(text.find("CALLS"),5,with_name(calls,name));
CAPTURE(name);
expect(text,notes);
}
};
run({"g_rows=g_full;","g_rows.insert_last(g_full[1]);","g_rows.insert_at(0,g_full[1]);","g_rows.insert_at(1,g_full);","array<array<$>>@ l=g_full.slice(1);","array<array<$>> l(2,g_full[1]);","array<array<$>> l;l=g_full;"},"named named named named named named named");
run({"g_cubes=g_filled;","g_cubes.insert_last(g_filled[1]);","g_cubes.insert_at(0,g_filled);","g_kept.set(\"a\",g_filled[1]);","g_kept[\"kept\"]=g_full[1];","g_kept.set(\"kept\",g_full);"},"named named named named named named");
run({"g_holders.insert_last(g_holder);","g_holders.insert_at(0,g_holder);","array<holder> l(2,g_holder);","g_kept.set(\"a\",g_holder);","g_outers.insert_last(g_outer);","array<outer> l(2,g_outer);","g_kept.set(\"a\",g_outer);","g_holders[0]=g_holder;"},"named named named named named named named named");
// What can be copied is.
run({"array<array<$>> l;l=g_rows;l.insert_last(g_full[0]);l.insert_at(0,g_rows);note(\"\"+l.length());","array<array<array<$>>> l;l=g_cubes;array<array<array<$>>> m(2);m[1].resize(1);l=m;note(\"\"+l.length()+l[1].length());","array<holder> l;l=g_holders;l.insert_last(holder());note(\"\"+l.length());",
"array<array<$@>> l(1),m;l[0].insert_last($());m=l;note(\"\"+m.length()+m[0].length()+(m[0][0] is l[0][0]));l[0].clear();m[0].clear();","array<array<int>> l(2),m;l[1].insert_last(4);m=l;m.insert_last(l[1]);note(\"\"+m.length()+m[2][0]);"},"3 done 21 done 2 done 11true done 34 done");
// An opAssign that throws makes no element either.
run({"thrower t;t.n=3;g_throwers.insert_last(t);","thrower t;t.n=3;array<thrower> l(2,t);","array<thrower> l(1);l[0].n=3;g_deep.insert_last(l);","array<thrower> l(1);l[0].n=3;g_deep.insert_at(0,l);","holds_thrower t;t.t.n=3;g_holds.insert_last(t);","thrower t;t.n=3;g_kept.set(\"a\",t);","array<thrower> l(1);l[0].n=3;g_kept.set(\"a\",l);","thrower t;t.n=2;g_throwers.insert_last(t);g_throwers.remove_last();"},
"An exception occurred in a nested call An exception occurred in a nested call An exception occurred in a nested call An exception occurred in a nested call An exception occurred in a nested call An exception occurred in a nested call An exception occurred in a nested call done");
}

TEST_CASE("a class with an opAssign or a copy constructor of its own is copied by it, whatever its base class and members are")
{
expect(std::string(uncopyable)+R"(
class assigned:unique{string word;assigned& opAssign(const assigned&in o){n=o.n;return this;}}
class holds_assigned{assigned a;timer t;int k;}
class copied:unique{copied(){}copied(const copied&in o){n=o.n;}}
class either{unique u;either(){}either(const either&in o){u.n=o.u.n;}either& opAssign(const either&in o){u.n=o.u.n;return this;}}
int take(assigned a){return a.n;}int take(holds_assigned a){return a.a.n+a.k;}int take(copied a){return a.n;}int take(either a){return a.u.n;}
void main(){
assigned a,b;a.n=1;b=a;array<assigned> l={a};l.insert_last(b);array<assigned> m=l;note(""+b.n+take(a)+m[1].n);
holds_assigned c,d;c.a.n=2;c.k=3;d=c;holds_assigned e=c;array<holds_assigned> p={c,d};array<holds_assigned> q;q=p;note(""+take(d)+take(e)+q[1].a.n);
copied f;f.n=4;copied g=f;array<copied> r={f};r.insert_last(g);note(""+take(g)+r[1].n);
either h,i;h.u.n=5;i=h;either j=h;array<either> s={h};array<either> t=s;dictionary o;o.set("a",h);o.get("a",i);note(""+take(i)+j.u.n+t[0].u.n);
}
)","111 552 44 555");
}

TEST_CASE("the engine copies the whole object of a class whose base class has an opAssign")
{
expect(R"(
class based{int n;based& opAssign(const based&in o){n=o.n;return this;}}
class wider:based{int m;string s;}
class widest:wider{int k;}
class holder{widest w;}
void main(){
array<wider> l(1),m(2);m[1].n=1;m[1].m=2;m[1].s="s";l=m;note(""+l[1].n+l[1].m+l[1].s);
array<widest> p(1),q(2);q[1].n=1;q[1].m=2;q[1].s="s";q[1].k=3;p=q;note(""+p[1].n+p[1].m+p[1].s+p[1].k);
holder h,i;h.w.n=4;h.w.m=5;h.w.k=6;i=h;note(""+i.w.n+i.w.m+i.w.k);
}
)","12s 12s3 456");
}

TEST_CASE("the generated copy constructor makes the part of a base class that has an opAssign and no copy constructor")
{
// The base class's constructor ran on the script's stack instead of the new object: values of the script overwritten, the members never made.
expect(R"(
class based{int n=1;int m=2;string s=text(3);array<int> l(4);based(){}based(const based&in)delete;based& opAssign(const based&in o){n=o.n;return this;}}
class wider:based{int k;}
class widest:wider{string t=text(5);}
class unique{int n;unique& opAssign(const unique&in)delete;}
class held:based{unique u;int k;}
held make(){held a;a.n=6;a.k=7;return a;}
int take(widest a){return a.n*10+a.k;}
void main(){
int before=8;widest a;a.n=4;a.k=5;widest b(a);int after=9;note(""+b.n+b.m+b.k+b.l.length()+(b.s==text(3))+(b.t==text(5))+before+after);
array<widest> l={a};l.insert_last(b);note(""+take(a)+l[1].k+l[1].l.length());
held c=make();note(""+c.n+c.m+c.k+c.l.length());
}
)","4254truetrue89 4554 6274");
}

TEST_CASE("named arguments in another order than the parameters keep their values")
{
// They are compiled from the last to the first as they are written, and executed from the last parameter to the first.
const std::string script=R"(
class pair{
int n;string s;
pair(){n=0;}
pair(int k){n=k;s=text(k);}
pair(const pair&in o){n=o.n;s=o.s;}
pair& opAssign(const pair&in o){n=o.n;s=o.s;return this;}
int get_twice()const property{return 2*n;}
string get_name()const property{return s;}
pair@ get_self() property{return this;}
int get_plus(int k)const property{return n+k;}
pair opAdd(const pair&in o)const{return pair(n+o.n);}
}
pair make(int n){return pair(n);}
pair@ handle(int n){return pair(n);}
int number(int n){return n;}
string shown(const pair&in o){return o.s==text(o.n)?""+o.n:"wrong";}
string joined(const string&in a,const string&in b,const string&in c){return number_in(a)+" "+number_in(b)+" "+number_in(c);}
string strings(const string&in a,const string&in b,const string&in c){return joined(a,b,c);}
string values(string a,string b=text(8),string c=text(4)+""){return joined(a,b,c);}
string objects(const pair&in a,pair b,pair@ c){return shown(a)+" "+shown(b)+" "+shown(c);}
string defaults(const pair&in a,const pair&in b=make(8),const pair&in c=make(3)+make(6)){return shown(a)+" "+shown(b)+" "+shown(c);}
string numbers(const int&in a,int b,const int&in c){return a+" "+b+" "+c;}
string mixed(const int&in a,const string&in b,const pair&in c,int d=number(3)+number(4)){return a+" "+number_in(b)+" "+shown(c)+" "+d;}
string written(string&out a,const string&in b,pair&out c){a=text(5);c=pair(6);return ""+number_in(b);}
funcdef string joining(const string&in a,const string&in b,const string&in c);
class made{
string s;
made(){}
made(const string&in a,const string&in b,const string&in c){s=joined(a,b,c);}
string method(const string&in a,const string&in b,const string&in c)const{return joined(a,b,c);}
string opCall(const string&in a,const string&in b,const string&in c)const{return joined(a,b,c);}
}
class derived:made{
derived(int k){super(c:text(k),a:text(k+1),b:text(k+2)+"");}
}
)";
struct Call{
std::string before,after;
// The parameters' names and what they get.
std::vector<std::pair<std::string,std::string>> arguments;
std::string notes;
};
const std::vector<std::pair<std::string,std::string>> texts{{"a","text(1)"},{"b","text(2)+\"\""},{"c","make(1+number(2)).name+\"\""}};
const std::vector<Call> calls{
{"strings(","",texts,"1 2 3"},{"values(","",texts,"1 2 3"},{"values(","",{{"a","text(1)"},{"c","\"\"+text(3)"}},"1 8 3"},{"values(","",{{"a","text(1)"},{"b","\"\"+text(3)"}},"1 3 4"},
{"made().method(","",texts,"1 2 3"},{"made()(","",texts,"1 2 3"},{"made(",".s",texts,"1 2 3"},{"joining(strings)(","",texts,"1 2 3"},{"joining(made().method)(","",texts,"1 2 3"},{"h(","",texts,"1 2 3"},{"m.method(","",texts,"1 2 3"},
{"objects(","",{{"a","make(1)"},{"b","make(1)+make(1)"},{"c","handle(3)"}},"1 2 3"},{"objects(","",{{"a","handle(1).self"},{"b","handle(2)"},{"c","(make(1)+make(2)).self"}},"1 2 3"},{"objects(","",{{"a","make(1)+make(3)"},{"b","make(2)"},{"c","make(3)"}},"4 2 3"},
{"defaults(","",{{"a","make(1)+make(3)"},{"c","make(2)"}},"4 8 2"},{"defaults(","",{{"b","make(1)+make(3)"},{"a","make(2)"}},"2 4 9"},{"defaults(","",{{"b","make(1)+make(3)"},{"a","make(1)+make(4)"},{"c","make(2)"}},"5 4 2"},
{"numbers(","",{{"a","number(1)"},{"b","number(2)*number(3)"},{"c","number(4)+number(5)*number(2)"}},"1 6 14"},{"numbers(","",{{"a","make(1).twice+number(1)"},{"b","make(2).twice"},{"c","make(3).plus[number(1)+number(2)]"}},"3 4 6"},
{"numbers(","",{{"a","number(1)+number(2)*number(3)"},{"b","make(make(2).twice).twice"},{"c","number(3)"}},"7 8 3"},
{"mixed(","",{{"a","number(1)*number(2)"},{"b","\"\"+text(3)"},{"c","make(3)+make(1)"}},"2 3 4 7"},{"mixed(","",{{"a","number(1)*number(2)"},{"b","\"\"+text(3)"},{"c","make(3)"},{"d","number(2)*number(3)+number(1)"}},"2 3 3 7"},
{"written(","+number_in(l[1])+shown(p)",{{"a","l[number(3)-number(2)]"},{"b","text(1)+\"\""},{"c","p"}},"156"},{"written(","+number_in(l[1])+shown(q[0])",{{"a","l[make(1).n]"},{"b","make(4).self.name"},{"c","q[number(1)-make(1).n]"}},"456"}
};
std::string body,expected;
for(const Call& call:calls){
std::vector<std::size_t> order(call.arguments.size());
for(std::size_t i=0;i<order.size();++i)order[i]=i;
do{
body+="note("+call.before;
for(std::size_t i=0;i<order.size();++i)body+=(i?",":"")+call.arguments[order[i]].first+":"+call.arguments[order[i]].second;
body+=")"+call.after+");\n";
expected+=(expected.empty()?"":" ")+call.notes;
}while(std::next_permutation(order.begin(),order.end()));
}
expect(script+"void main(){array<string> l(2);array<pair> q(1);pair p;made m;joining@ h=strings;\n"+body+"}",expected);
expect(script+"void main(){note(derived(1).s);made x(c:text(1)+\"\",a:text(2),b:text(3)+\"\");note(x.s);made@ y=made(b:text(1)+\"\",c:text(2),a:text(3)+\"\");note(y.s);pair o(k:number(3)+1);note(shown(o));for(int i=0;i<3;++i)note(strings(text(i),c:text(1)+\"\",b:text(2)));}","2 3 1 2 3 1 3 1 2 4 0 2 1 1 2 1 2 2 1");
// An exception in one of them destroys the others once.
expect(script+"pair@ none;string fails(int n){return none.s+n;}void main(){for(int i=0;i<3;++i)try{note(strings(b:text(1)+\"\",c:text(2),a:i==1?text(3):fails(i)));}catch{note(\"caught\");}}","caught 3 1 2 caught");
}

TEST_CASE("an output argument is copied into the object of a virtual property that gives a handle, and the handle is released")
{
// Each weapon counts itself, and the engine's debug build stops when a temporary variable is left. Without a class derived from it, no player
// waits for the garbage collector.
const std::string script=R"(
int g_alive=0;
final class weapon{
int power=0;string s;
weapon(){++g_alive;}
weapon(int p){++g_alive;power=p;s=text(p);}
weapon(const weapon&in o){++g_alive;power=o.power;s=o.s;}
~weapon(){--g_alive;}
$
}
class player{
weapon@ kept=weapon(1);array<int>@ list=array<int>();array<string> strings;
weapon@ hand{get{return kept;}set{@kept=value;}}
weapon@ fresh{get{return weapon(2);}}
weapon@ get_at(int i)property{return kept;}
weapon@ get_opIndex(const string&in i)property{return kept;}
array<int>@ numbers{get{return list;}set{@list=value;}}
array<string>@ words{get{return strings;}}
}
player@ g_player;
player@ found(){return g_player;}
bool find(weapon&out w,int p){w=weapon(p);return true;}
string& named(weapon&out w,int p){w=weapon(p);return g_notes;}
void fill(array<int>&out a){a={1,2,3};}
void fill(array<string>&out a,int n){a={text(n),text(n)};}
void power(player@ p){note(""+p.kept.power+(p.kept.s==text(p.kept.power)));}
void all(){
player p;@g_player=p;weapon@ first=p.kept;
find(p.hand,3);power(p);
if(find(p.at[2],4))power(p);
find(p[text(1)],5);power(p);
find(found().hand,6);power(p);
int length=named(p.hand,7).length();power(p);
find(p.fresh,8);power(p);
find(found()[text(p.at[1].power)],9);power(p);
for(int i=0;i<3;++i)find(p.hand,i);power(p);
p.hand=weapon(3);power(p);
find(p.kept,4);power(p);
note(""+(first is p.kept));
fill(p.numbers);fill(found().numbers);fill(p.words,2);fill(found().words,3);
note(""+p.list.length()+p.strings.length()+(p.strings[1]==text(3)));
@g_player=null;
}
void main(){all();note(""+g_alive);}
)";
// The class's own opAssign, whatever it returns, and the engine's.
for(const char* const assignment:{"weapon& opAssign(const weapon&in o){power=o.power;s=o.s;return this;}","weapon@ opAssign(const weapon&in o){power=o.power;s=o.s;return this;}","weapon opAssign(const weapon&in o){power=o.power;s=o.s;return this;}","void opAssign(const weapon&in o){power=o.power;s=o.s;}","int opAssign(const weapon&in o){power=o.power;s=o.s;return 5;}",""}){
std::string whole=script;
whole.replace(whole.find('$'),1,assignment);
expect(whole,"3true 4true 5true 6true 7true 7true 9true 2true 3true 4true true 32true 0");
}
// It is released once, too, when the assignment throws.
expect("int g_alive=0;class weapon{weapon(){++g_alive;}~weapon(){--g_alive;}weapon& opAssign(const weapon&in o){throw(\"no\");return this;}}class player{weapon@ hand{get{return weapon();}}}void find(weapon&out w){}\nvoid main(){for(int i=0;i<3;++i)try{player p;find(p.hand);}catch{note(exception_info()+g_alive);}}","no0 no0 no0");
}

TEST_CASE("a copy constructor can take a handle, or a reference to one")
{
// The compiler and the engine's own copies gave it the object in place of the handle, which was released once too often.
const std::string script=R"(
int g_alive=0;
class enemy{
int hp=3;string s=text(3);
enemy(){++g_alive;}
enemy(int h){++g_alive;hp=h;s=text(h);}
enemy($ o){++g_alive;hp=o.hp;s=o.s;if(hp==5)throw("five");%}
~enemy(){--g_alive;}
enemy@ self(){return this;}
}
class boss:enemy{int m=2;boss(){super(6);}}
class holder{enemy e=enemy(4);array<enemy> l={enemy(1)};}
void hit(enemy e){note(""+e.hp+(e.s==text(e.hp)));e.hp=99;}
void hit_in(enemy&in e){note(""+e.hp+(e.s==text(e.hp)));e.hp=99;}
void hit_boss(boss b){note(""+b.hp+b.m);b.hp=99;}
int two(enemy a,enemy b,int c=1){return 100*a.hp+10*b.hp+c;}
enemy given(){enemy q(7);return q;}
enemy given(enemy@ x){return x;}
enemy g_enemy;
enemy kept(){return g_enemy;}
void copies(){
enemy x;hit(x);hit_in(x);hit(enemy(8));hit(x.self());hit(yes()?x:enemy(2));
array<enemy> l={x,enemy(8)};l.insert_last(x);l.insert_last(l[1]);array<enemy> k=l;l.resize(9);
note(""+l[0].hp+l[1].hp+l[2].hp+l[3].hp+k[3].hp+l[8].hp);
enemy a=x,b(x),c=given(),d=given(c),e=kept(),f=x.self();
note(""+a.hp+b.hp+c.hp+d.hp+e.hp+f.hp);
holder h;holder i=h;i.e.hp=9;i.l[0].hp=9;note(""+h.e.hp+h.l[0].hp);
boss t;hit_boss(t);boss u=t;array<boss> m={t};m.insert_last(u);note(""+u.hp+m[0].hp+m[1].hp);
note(""+two(enemy(1),enemy(2))+" "+two(b:x.self(),a:given(enemy(4)),c:5));
dictionary y;y.set("x",x);enemy z;y.get("x",z);note(""+z.hp);
enemy@ none;try{hit(none);}catch{note("null");}
note(""+x.hp+g_enemy.hp);
}
void thrown(){
enemy x(5);boss b;b.hp=5;
try{hit(x);}catch{note("a");}
try{two(enemy(1),x);}catch{note("b");}
try{two(x,enemy(1));}catch{note("c");}
try{array<enemy> l={enemy(1),x};}catch{note("d");}
try{array<enemy> l;l.insert_last(x);}catch{note("e");}
try{enemy y(x);}catch{note("f");}
}
void main(){copies();note(""+g_alive);thrown();note(""+g_alive);}
)";
for(const char* const parameter:{"enemy@","const enemy@","enemy@&in","const enemy@&in","const enemy@ const&in","const enemy&in"})
for(const char* const change:{"","@o=null;","@o=enemy(9);"}){
// A constant handle or object cannot be changed.
if(*change&&(std::string(parameter).ends_with("const&in")||!std::string(parameter).contains('@')))continue;
std::string whole=script;
whole.replace(whole.find('$'),1,parameter);
whole.replace(whole.find('%'),1,change);
expect(whole,"3true 3true 8true 3true 3true 383883 337733 41 62 666 121 435 3 null 33 1 a b c d e f 1");
}
// The variable that holds the handle disturbs no other argument, also when that one is itself a call with such copies.
for(const char* const parameter:{"kept@","kept@&in","const kept&in"})
expect("class kept{int n;string s=text(1);kept(){}kept("+std::string(parameter)+R"( o){n=o.n+1;s=o.s;}kept@ self(){return this;}}
kept made(int i){kept k;k.n=i;return k;}
int four(kept a,kept b,int c,kept d){return a.n+b.n*10+c*100+d.n*1000;}
int two(kept a,kept b){return a.n+b.n*10;}
void main(){
kept a;a.n=1;kept@ h=a;
note(""+four(a,made(2),four(a,a,0,a),made(3))+" "+four(a.self(),a,two(a,made(3)),h)+" "+two(yes()?a:made(4),yes()?h:a)+" "+four(made(1),h,two(h,made(two(a,a))),made(two(h,a))));
array<kept> l={a,made(two(a,h)),h};note(""+l[0].n+l[1].n+l[2].n+a.n);
}
)","206232 6222 22 46222 22321");
// The generated copy constructor of a derived class gives it to the one of the base class, which needs a constant one.
for(const char* const parameter:{"const base@","const base@&in","const base&in"})
expect("class base{int n=5;string s=text(5);base(){}base("+std::string(parameter)+" o){n=o.n+1;s=o.s;}}class derived:base{string t=text(6);}class holder{derived d;}\n"
"void take(derived d){note(\"\"+d.n+(d.s==text(5))+(d.t==text(6)));}void main(){derived d;take(d);take(derived());array<derived> l={d};l.insert_last(d);holder h;holder i=h;note(\"\"+l[0].n+l[1].n+i.d.n+d.n);}","6truetrue 5truetrue 6665");
// One with an output parameter copies nothing: the class is copied as without it, and no object of the caller is changed.
for(const char* const parameter:{"enemy&out","enemy@&out"})
expect("class enemy{int hp=3;enemy(){}enemy("+std::string(parameter)+" o){hp=9;}}void hit(enemy e){note(\"\"+e.hp);e.hp=1;}void main(){enemy x;x.hp=4;hit(x);array<enemy> l;l.insert_last(x);note(\"\"+l[0].hp+x.hp);}","4 44");
}

TEST_CASE("a variable outside a function starts with the dictionary value that a function gives")
{
// Its pointer was stored in place of the value, as for a class, and later freed as part of it: a crash.
expect(R"(
class enemy{int hp;enemy(int h){hp=h;}}
dictionary_value number(){dictionary_value v=5;return v;}
dictionary_value words(int n){dictionary_value v=text(n);return v;}
dictionary_value handle(int hp){dictionary_value v;enemy e(hp);@v=@e;return v;}
dictionary_value g_number=number();
dictionary_value g_words=words(1);
dictionary_value g_handle=handle(3);
dictionary g_stock={{"a",4},{"b",text(2)}};
dictionary_value g_from_key=g_stock["b"];
dictionary_value g_from_side=yes()?words(4):number();
dictionary_value g_empty;
namespace level{dictionary_value start=words(5);}
class holder{
dictionary_value a=number();dictionary_value b=words(6);dictionary_value c=handle(7);dictionary_value d=g_stock["a"];dictionary_value e;
holder(){e=words(7);}
}
class wide_holder:holder{dictionary_value f=words(8);wide_holder(int n){super();a=n;}}
void seen(holder@ h){note(""+int(h.a)+number_in(string(h.b))+cast<enemy>(h.c).hp+int(h.d)+number_in(string(h.e)));}
void run(){
note(""+int(g_number)+number_in(string(g_words))+cast<enemy>(g_handle).hp+number_in(string(g_from_key))+number_in(string(g_from_side))+number_in(string(level::start)));
holder h;seen(h);wide_holder w(3);seen(w);note(""+number_in(string(w.f)));holder copied(w);seen(copied);
g_empty=words(9);w.a=words(0);note(""+number_in(string(g_empty))+number_in(string(w.a))+int(copied.a));
}
void main(){run();run();}
)","513245 56747 36747 8 36747 903 513245 56747 36747 8 36747 903");
}

TEST_CASE("an object is given to a parameter that is a reference to a handle by its opImplCast")
{
// The function got the object itself, taken for a body: wrong values, or a crash. With a const body@&in the script did not compile.
expect(R"(
int g_alive=0;
interface named{int id();}
final class body:named{int k;string s=text(3);body(int n=7){k=n;++g_alive;}~body(){--g_alive;}int id(){return k;}}
class enemy{body@ kept=body(5);enemy(){++g_alive;}~enemy(){--g_alive;}body@ opImplCast(){return body(8);}const body@ opImplCast()const{return kept;}}
class wall{body@ kept=body(6);body@ opImplCast(){return kept;}}
class boss:enemy{}
class nobody{body@ opImplCast(){return null;}}
class broken{body@ opImplCast(){body b;throw("no");return b;}}
void hit(body@&in o){if(o is null){note("null");return;}note(""+o.k+number_in(o.s));o.k=9;@o=body(1);}
void look(const body@&in o){note("c"+o.k);}
void look_only(const body@ const&in o){note("cc"+o.k);}
void both(body@&in a,body@&in b,int c=1){note(""+a.k+b.k+c);}
void ask(named@&in o){note("i"+o.id());}
class camera{camera(body@&in o){note("m"+o.k);}void follow(body@&in o){note("f"+o.k);}}
funcdef void hitting(body@&in);
enemy made(){return enemy();}
void run(){
enemy e;hit(e);hit(made());hit(enemy());enemy@ h=e;hit(h);hit(@h);const enemy@ c=e;look(c);look(e);look_only(e);
wall w;hit(w);hit(w);boss b;hit(b);both(e,w);both(b:e,a:w);both(made(),wall());body z(2);ask(z);hit(z);
camera d(e);d.follow(w);hitting@ f=hit;f(e);array<enemy> l(2);hit(l[1]);
nobody n;hit(n);broken x;try{hit(x);}catch{note("a");}try{both(e,x);}catch{note("b");}try{both(x,e);}catch{note("c");}
}
void main(){run();run();note(""+g_alive);}
)","83 83 83 83 83 c5 c8 cc8 63 93 83 891 981 861 i2 23 m8 f9 83 83 null a b c 83 83 83 83 83 c5 c8 cc8 63 93 83 891 981 861 i2 23 m8 f9 83 83 null a b c 0");
// The same for a function handle.
expect(R"(
funcdef int number(int);
int twice(int a){return a*2;}
int thrice(int a){return a*3;}
class maker{int pad=7;string s=text(3);number@ opImplCast(){return thrice;}}
int use(number@&in f){number@ g=f;return g(5);}
int look(const number@&in f){const number@ g=f;return g(5);}
void main(){maker m;number@ f=twice;note(""+use(m)+look(m)+use(maker())+look(maker())+use(twice)+use(f)+look(f)+m.pad);}
)","151515151010107");
refuse("class body{}class enemy{body@ opCast(){return null;}}void hit(body@&in o){}void main(){enemy e;hit(e);}","No matching signatures to 'hit(enemy&)'");
}

TEST_CASE("a dictionary gives a handle by the cast operators of the stored object's class")
{
// They were called as functions of C++ are: a crash.
expect(R"(
int g_alive=0;
interface named{int id();}
interface bodied{body@ opCast();}
funcdef int counting();
int five(){return 5;}
class body:named{int k;string s=text(3);body(int n=7){k=n;++g_alive;}~body(){--g_alive;}int id(){return k;}}
class enemy{
body kept(3);
body@ opCast(){return kept;}body@ opImplCast(){return body(4);}const body@ opCast()const{return body(5);}
named@ opCast(){return body(6);}counting@ opCast(){return five;}array<int>@ opCast(){array<int> a={1,2};return a;}
}
class ghost:bodied{body@ opCast(){return body(9);}}
class wide:body{wide(){super(1);}body@ opCast(){return body(2);}}
class implicit{body@ opImplCast(){return body(8);}}
class steady{body@ opCast()const{return body(7);}}
class steady_first{body@ opCast()const{return body(5);}body@ opCast(){return body(6);}}
class nobody{body@ opCast(){return null;}}
class other{body@ opCast(int a){return body(1);}}
class boss:enemy{}
class broken{body@ opCast(){body b;throw("no");return b;}}
class deep{int n=0;body@ opCast(){if(n==5)return body(n);++n;dictionary d;@d["a"]=this;body@ o;d.get("a",@o);return o;}}
dictionary g_emptied;
class emptying{string s=text(2);body@ opCast(){g_emptied.clear();return body(number_in(s));}}
void seen(dictionary& d){body@ o;const bool found=d.get("a",@o);body@ p=cast<body>(d["a"]);note((found?"":"no ")+(o is null?"null":""+o.k+number_in(o.s))+(p is null?"null":""+p.k+number_in(p.s)));}
void run(){
dictionary d;
enemy e;@d["a"]=e;seen(d);
named@ n;d.get("a",@n);counting@ c;d.get("a",@c);array<int>@ l;d.get("a",@l);note(""+n.id()+c()+l[1]);
bodied@ b=ghost();d.set("a",@b);seen(d);@d["a"]=ghost();seen(d);
@d["a"]=wide();seen(d);@d["a"]=implicit();seen(d);@d["a"]=steady();seen(d);@d["a"]=steady_first();seen(d);@d["a"]=nobody();seen(d);@d["a"]=other();seen(d);@d["a"]=boss();seen(d);@d["a"]=deep();seen(d);
named@ m=body(0);d.set("a",@m);seen(d);
@d["a"]=broken();body@ o;
for(int i=0;i<2;++i){try{d.get("a",@o);note("bad");}catch{note("a");}try{@o=cast<body>(d["a"]);note("bad");}catch{note("b");}}
@g_emptied["a"]=emptying();g_emptied.get("a",@o);note(""+o.k+g_emptied.length());@g_emptied["a"]=emptying();@o=cast<body>(g_emptied["a"]);note(""+o.k);
dictionary_value v;@v=e;array<dictionary_value> w(2);@w[1]=e;note(""+cast<body>(v).k+cast<body>(w[1]).k);
}
void main(){run();run();note(""+g_alive);}
)","3333 652 9393 9393 1313 8383 7373 6363 no nullnull no nullnull 3333 5353 0303 a b a b 20 2 33 3333 652 9393 9393 1313 8383 7373 6363 no nullnull no nullnull 3333 5353 0303 a b a b 20 2 33 0");
}

TEST_CASE("a cast operator can return a reference, and a parameter that is a reference to a handle can be cast")
{
// The code took what the operator returned to be a handle in a variable: a crash.
expect(R"(
int g_alive=0;
interface named{int id();}
class body:named{int k;string s=text(3);body(){++g_alive;}body(int n){k=n;++g_alive;}~body(){--g_alive;}int id(){return k;}}
class enemy{body kept(3);enemy(){++g_alive;}~enemy(){--g_alive;}body& opCast(){return kept;}const body& opCast()const{return kept;}}
class wall{body@ kept=body(4);body@& opCast(){return kept;}}
class ghost{body kept(5);body& opImplCast(){return kept;}}
class boss:enemy{}
class broken{body kept;body& opCast(){throw("no");return kept;}}
class naming{named@ kept=body(6);named@& opCast(){return kept;}}
class titled{string title=text(2);string& opImplCast(){return title;}}
class holder{enemy@ held=enemy();enemy@ got{get{return enemy();}}enemy opIndex(int i){return enemy();}}
enemy@ made(){return enemy();}
int seen(const body@ o){return o is null?0:o.k*10+number_in(o.s);}
int by_handle(body@ o){return o.k;}
int by_value(body o){o.k=1;return number_in(o.s);}
int by_reference(const body&in o){return o.k;}
int length(const string&in s){return number_in(s);}
int taken(enemy@&in o){return seen(cast<body>(o));}
int taken_const(const enemy@&in o){return seen(cast<const body>(o));}
int out_of(enemy@&out o){@o=enemy();return seen(cast<body>(o));}
int down(enemy@&in o){boss@ b=cast<boss>(o);return b is null?0:seen(cast<body>(b));}
void run(){
enemy e;body@ p=cast<body>(e);p.k=8;note(""+seen(p)+" "+e.kept.k+" "+seen(cast<body>(e))+" "+cast<body>(e).k+(cast<body>(e) is p));
enemy@ none;note(""+(cast<body>(none) is null)+seen(cast<body>(none)));
const enemy@ c=e;note(""+seen(cast<const body>(c)));
@p=cast<body>(made());note(""+seen(p)+seen(cast<body>(enemy())));@p=null;
wall w;@p=cast<body>(w);p.k=9;note(""+seen(cast<body>(w)));@w.kept=null;note(""+seen(cast<body>(w))+seen(p));
ghost g;@p=g;body b=g;b=g;const body@ q=g;note(""+seen(p)+seen(b)+seen(q)+by_handle(g)+by_value(g)+by_reference(g)+seen(g));
boss z;note(""+seen(cast<body>(z))+down(z)+down(e));
broken x;try{@p=cast<body>(x);note("bad");}catch{note(exception_info());}note(""+seen(p));
note(""+cast<named>(naming()).id());
titled t;string s=t;s=t;note(""+number_in(s)+length(t));titled@ u;try{s=u;note("bad");}catch{note(exception_info());}
holder h;note(""+seen(cast<body>(h.held))+seen(cast<body>(h.got))+seen(cast<body>(h[0])));@p=cast<body>(h.held);@h.held=null;note(""+seen(p));
array<enemy@> l={made(),null};@p=cast<body>(l[0]);l.resize(0);note(""+seen(p));
enemy@ r;note(""+taken(e)+taken(made())+taken(null)+taken_const(e)+out_of(r)+seen(cast<body>(r)));
dictionary d;@d["a"]=made();@d["b"]=wall();@d["c"]=broken();note(""+seen(cast<body>(d["a"]))+seen(cast<body>(d["b"])));
try{@p=cast<body>(d["c"]);note("bad");}catch{note("c");}
}
void main(){run();run();note(""+g_alive);}
)","83 8 83 8true true0 83 3333 93 093 53535353553 33330 no 53 6 22 Null pointer access 333333 33 33 83330833333 3343 c 83 8 83 8true true0 83 3333 93 093 53535353553 33330 no 53 6 22 Null pointer access 333333 33 33 83330833333 3343 c 0");
refuse("class body{}class enemy{body kept;const body& opCast()const{return kept;}}void main(){enemy e;body@ p=cast<body>(e);}","No conversion from 'const body@' to 'body@' available.");
// A dictionary gave a const object as one that can be changed, and called a method that is not const for a const object.
expect(R"(
int g_calls=0;
class body{int k;body(int n=3){k=n;}}
class by_reference{body kept;const body& opCast()const{++g_calls;return kept;}}
class by_handle{const body@ opCast(){++g_calls;return body(4);}}
class both{body@ opCast(){return body(5);}const body@ opCast()const{return body(6);}}
class changing{body@ opCast(){++g_calls;return body(7);}}
class steady{body@ opCast()const{return body(8);}}
void seen(dictionary& d){
body@ o;const bool found=d.get("a",@o);body@ p=cast<body>(d["a"]);const body@ q;const bool steadily=d.get("a",@q);const body@ r=cast<const body>(d["a"]);
note((found?""+o.k:"no")+(p is null?"no":""+p.k)+(steadily?""+q.k:"no")+(r is null?"no":""+r.k)+g_calls);g_calls=0;
}
void main(){
dictionary d;@d["a"]=by_reference();seen(d);@d["a"]=by_handle();seen(d);@d["a"]=both();seen(d);@d["a"]=changing();seen(d);@d["a"]=steady();seen(d);
const by_reference@ a=by_reference();d.set("a",@a);seen(d);const both@ b=both();d.set("a",@b);seen(d);const changing@ c=changing();d.set("a",@c);seen(d);const steady@ e=steady();d.set("a",@e);seen(d);
}
)","nono332 nono442 55550 77774 88880 nono332 nono660 nononono0 nono880");
}

TEST_CASE("a member that the constructor has not made is a null pointer access")
{
// As an argument the null pointer reached the function, and as a part of a copied object the opAssign: a crash.
const std::string script=R"(
bool g_throw=true;
body@ g_kept;
int keep(body@ o){if(g_throw)@g_kept=o;return 7;}
string checked(int n){if(g_throw)throw("no");return text(n);}
class part{int n=6;string s=text(2);int more(){return n+1;}}
class body{
int kept=keep(this);
string s=checked(1);
part p=part();
array<int> l={1,2};
dictionary d={{"a",1}};
dictionary_value v=1;
part@ handle=part();
int number=4;
int by_name(){return number_in(s);}
int by_index(int i){return l[i];}
}
class boss:body{string t="b";}
class owner{body b;}
void take_text(const string&in s){}
void take_value(string s){}
void take_part(const part&in o){}
void take_part_value(part o){}
void take_handle(part@ o){}
void take_list(const array<int>&in o){}
void fill(string&out s){s="new";}
void main(){
try{body o;note("made");}catch{note(exception_info());}
body@ g=g_kept;note(""+g.kept+g.number+(g.handle is null)+(g is null));
)";
const std::vector<std::string> uses{"take_text(g.s);","take_value(g.s);","string t=g.s;","string t=\"a\"+g.s;","string t=g.s+\"a\";","g.s=\"a\";","g.s+=\"a\";","bool b=g.s==\"a\";","int n=g.s.length();","int n=number_in(g.s);","fill(g.s);",
"take_part(g.p);","take_part_value(g.p);","take_handle(g.p);","part@ o=g.p;","part o=g.p;","g.p=part();","int n=g.p.n;","g.p.n=1;","int n=g.p.more();","take_text(g.p.s);",
"take_list(g.l);","g.l=array<int>(3);","int n=g.l[0];","foreach(int n:g.l){}","array<int>@ l=g.l;","g.d[\"a\"]=1;","g.v=2;","int n=int(g.v);","dictionary d=g.d;",
"int n=g.by_name();","int n=g.by_index(0);","array<string> l={g.s};","array<string> l;l.insert_last(g.s);","string t=yes()?g.s:g.p.s;","dictionary d;d.set(\"a\",g.s);"};
std::string body=script;
std::string notes="no 70truefalse";
for(const std::string& use:uses){
body+="try{"+use+"note(\"done: "+std::to_string(&use-uses.data())+"\");}catch{note(exception_info());}\n";
notes+=" Null pointer access";
}
// The numbers and the handles of such an object can still be used, and a whole object can take their place.
body+="g.number=5;@g.handle=part();note(\"\"+g.number+g.handle.n);g_throw=false;body w;note(\"\"+w.by_name()+w.p.n+w.l[1]+int(w.v)+w.handle.n);\n";
notes+=" 56 16216";
// Copies that the engine and the compiler make.
for(const std::string use:{"w=g;","g=w;","body c=g;","array<body> l={g};","array<body> l;l.insert_last(g);","array<body> l(2);l[1]=g;","dictionary d;d[\"a\"]=g;","dictionary d;d.set(\"a\",g);"}){
body+="try{"+use+"note(\"done\");}catch{string e=exception_info();note(e==\"Null pointer access\"||e==\"An exception occurred in a nested call\"?\"copy\":e);}\n";
notes+=" copy";
}
body+="note(\"\"+w.by_name());}";
notes+=" 1";
expect(body,notes);
// Also in a base class, in an object that is a member itself, and in a method that the constructor calls too early.
expect(R"(
bool g_throw=true;
string checked(){if(g_throw)throw("no");return text(1);}
class base{string s=checked();int look(){return number_in(s);}}
base@ g_base;holder@ g_holder;
class derived:base{string t=text(2);derived(){@g_base=this;super();}int both(){return number_in(t);}}
class holder{int kept;base b;holder(){@g_holder=this;b=base();}}
class early{
int first=look();string s=text(3);string plain;
int look(){try{return number_in(s);}catch{note(exception_info());}try{s="a";note("done");}catch{note(exception_info());}return plain.length();}
}
void main(){
try{derived d;}catch{note(exception_info());}
if(g_base !is null){try{note(""+g_base.look());}catch{note(exception_info());}try{note(""+cast<derived>(g_base).both());}catch{note(exception_info());}}
g_throw=false;early e;note(""+e.first+number_in(e.s));
}
)","no Null pointer access Null pointer access Null pointer access Null pointer access 03");
}

TEST_CASE("an opAssign can take a reference to a handle")
{
// The compiler and the engine's own copies gave it the object in place of the address of a handle, and it read whatever was there.
const std::string script=R"(
int g_alive=0;
class enemy{
int hp=3;string s=text(3);
enemy(){++g_alive;}
enemy(int h){++g_alive;hp=h;s=text(h);}
!
enemy& opAssign($ o){if(o.hp==5)throw("five");hp=o.hp;s=o.s;%return this;}
~enemy(){--g_alive;}
}
class boss:enemy{int m=2;boss(){super(6);}}
class holder{enemy e=enemy(4);array<enemy> l={enemy(1)};int k=1;}
class player{enemy a=given();enemy b;player(){enemy q(6);b=q;}}
void hit(enemy e){note(""+e.hp+(e.s==text(e.hp)));e.hp=99;}
void hit_in(const enemy&in e){note(""+e.hp+(e.s==text(e.hp)));}
void hit_boss(boss b){note(""+b.hp+b.m+(b.s==text(b.hp)));}
enemy given(){enemy q(7);return q;}
void copies(){
enemy x,y(2);
holder h,i;i.e.hp=9;i.l[0].hp=8;i.k=7;h=i;note(""+h.e.hp+h.l[0].hp+h.k);holder j(h);note(""+j.e.hp+j.l[0].hp+j.k);
array<enemy> l(1),m={x,y};l=m;l.insert_last(y);l[0]=y;l.insert_at(0,enemy(8));note(""+l[0].hp+l[1].hp+l[2].hp+l[3].hp+m[0].hp);
enemy a=x,b=y,c=given(),d;d=y;note(""+a.hp+b.hp+c.hp+d.hp);d=yes()?x:y;note(""+d.hp+(no()?x:enemy(1)).hp);
hit(x);hit(enemy(8));hit(given());hit_in(x);hit_in(given());
const enemy@ k=y;enemy z=k;note(""+z.hp+x.hp+y.hp);
boss t;t.m=8;hit_boss(t);boss u=t;array<boss> v={t};v.insert_last(u);note(""+u.hp+u.m+v[0].hp+v[1].m);
player p;note(""+p.a.hp+p.b.hp);dictionary q;q["a"]=y;enemy r;q.get("a",r);dictionary w=q;w.get("a",a);note(""+r.hp+a.hp);
}
void thrown(){
enemy x,y;y.hp=5;holder h,i;i.e.hp=5;array<enemy> l(2),m(2);m[1].hp=5;
for(int n=0;n<2;++n){try{x=y;note("bad");}catch{note("a");}try{h=i;note("bad");}catch{note("b");}try{l=m;note("bad");}catch{note("c");}}
}
void main(){copies();const int alive=g_alive;copies();thrown();note(""+(g_alive-alive==alive));}
)";
const std::string copied="987 987 82223 3272 31 3true 8true 7true 3true 7true 232 68true 6868 76 22 ";
// A copy constructor of its own keeps the count; the classes with another constructor for one argument, or a deleted one, are made and then assigned.
for(const char* const constructor:{"enemy(const enemy&in o){++g_alive;hp=o.hp;s=o.s;}","","enemy(const enemy&in) delete;"})
for(const char* const parameter:{"enemy@&in","const enemy@&in","const enemy@ const&in","const enemy&in"})
for(const char* const change:{"","@o=null;","@o=enemy(9);"}){
if(*change&&(std::string(parameter).ends_with("const&in")||!std::string(parameter).contains('@')))continue;
// The generated copy constructor of a class with such a member, which has a constant object, needs an opAssign that takes one.
if(!std::string(constructor).ends_with("}")&&!std::string(parameter).starts_with("const"))continue;
std::string whole=script;
whole.replace(whole.find('!'),1,constructor);
whole.replace(whole.find('$'),1,parameter);
whole.replace(whole.find('%'),1,change);
expect(whole,copied+copied+"a b c a b c true");
}
}

TEST_CASE("a script function that takes any number of arguments does not compile")
{
// The compiler read past the end of the parameters: a crash. The message is on the line of the "...".
const std::string message="Variadic arguments are not supported in script functions";
for(const char* const way:{"int f(int a,\nint ...){return a;}void main(){f(1,2,3);}","int g;\nvoid f(const string&in ...){}void main(){}","class c{\nc(int a,int ...){}}void main(){c x(1);}",
"class c{\nint f(int ...){return 1;}}void main(){}","interface i{\nint f(int a,int ...);}void main(){}","funcdef void f(\nint ...);void main(){f@ g;}","mixin class m{\nvoid f(int a=1,int ...){}}class c:m{}void main(){}",
"int g;\nimport void f(int a,int ...) from \"other\";void main(){}","shared void f(\nint ...){}void main(){f();}","namespace n{\nvoid f(int ...){}}void main(){n::f(1);}"}){
CAPTURE(way);
ScriptFixture fixture;
asIScriptModule* const module=fixture.engine->GetModule("source",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("source",way)>=0);
CHECK(module->Build()<0);
CHECK(fixture.messages.contains("source (2): "+message+"\n"));
}
}

TEST_CASE("the engine's own copies copy a dictionary_value")
{
// Its opAssign was called with the wrong object: the member kept its value, or other memory was overwritten.
expect(R"(
class item{dictionary_value a;int n=1;string s=text(1);dictionary_value b;}
class wide:item{dictionary_value c;}
class own{dictionary_value a;own& opAssign(const own&in o){a=o.a;return this;}}
class holder{item i;own o;dictionary_value v;}
item made(int n){item i;i.a=n;i.n=n;i.s=text(n);i.b=text(n);return i;}
void seen(item@ i){note(""+int(i.a)+i.n+number_in(i.s)+number_in(string(i.b)));}
void run(){
item x,y=made(3);x=y;seen(x);item z=y;seen(z);y.b=text(4);seen(x);x=made(5);seen(x);
array<item> l(2),m;l[0]=y;seen(l[0]);m=l;seen(m[0]);m.insert_last(y);seen(m[2]);m.insert_at(0,made(6));seen(m[0]);array<item> k={y,made(7)};seen(k[1]);
dictionary d;d["a"]=y;seen(cast<item>(d["a"]));item w;d.get("a",w);seen(w);dictionary e=d;seen(cast<item>(e["a"]));
wide p,q;p.a=8;p.b=text(8);p.c=text(9);q=p;note(""+int(q.a)+number_in(string(q.b))+number_in(string(q.c)));
holder g,h;g.i=y;g.o.a=6;g.v=text(6);h=g;seen(h.i);note(""+int(h.o.a)+number_in(string(h.v)));
array<dictionary_value> v(1),u(3);v[0]=text(7);u=v;note(""+u.length()+number_in(string(u[0])));
item self=made(2);self=self;seen(self);
}
void main(){run();run();}
)","3333 3333 3333 5555 3334 3334 3334 6666 7777 3334 3334 3334 889 3334 66 17 2222 3333 3333 3333 5555 3334 3334 3334 6666 7777 3334 3334 3334 889 3334 66 17 2222");
}

TEST_CASE("a copy ends at the opAssign that throws")
{
// The members and the elements after it were copied before the exception came.
expect(R"(
class part{int n;part& opAssign(const part&in o){if(o.n==9)throw("nine");n=o.n;return this;}}
class base{part first;int a;}
class derived:base{int b;part second;int c;string s;}
class listed{int a;array<part> l(3);int b;}
class nested{derived d;int a;}
class kept{int a;dictionary d;int b;}
class own{int a;part p;int b;own& opAssign(const own&in o){a=o.a;p=o.p;b=o.b;return this;}}
class holder{int a;own o;int b;}
class copied{int n;copied(){}copied(const copied&in o){if(o.n==9)throw("nine");n=o.n;}copied& opAssign(const copied&in o){n=o.n;return this;}}
bool failed(){return exception_info().length()>0;}
void main(){
derived a,b;b.a=1;b.b=2;b.c=5;b.s="x";b.second.n=9;try{a=b;note("bad");}catch{note(""+a.a+a.b+a.c+(a.s=="")+failed());}
derived c;b.first.n=9;try{c=b;note("bad");}catch{note(""+c.a+c.b+c.c+c.first.n);}
listed d,e;e.a=1;e.b=2;e.l[0].n=3;e.l[1].n=9;e.l[2].n=4;try{d=e;note("bad");}catch{note(""+d.a+d.b+d.l[0].n+d.l[1].n+d.l[2].n);}
nested f,g;g.d.b=2;g.d.second.n=9;g.a=3;try{f=g;note("bad");}catch{note(""+f.d.b+f.a);}
array<nested> h(3),i(3);i[0].a=1;i[1].d.first.n=9;i[2].a=3;try{h=i;note("bad");}catch{note(""+h[0].a+h[2].a);}
array<own> j(3),k(3);k[0].b=1;k[1].a=2;k[1].p.n=9;k[1].b=3;k[2].b=4;try{j=k;note("bad");}catch{note(""+j[0].b+j[1].a+j[1].b+j[2].b);}
holder l,m;m.a=1;m.o.a=2;m.o.p.n=9;m.o.b=3;m.b=4;try{l=m;note("bad");}catch{note(""+l.a+l.o.a+l.o.b+l.b);}
kept n,o;copied q;q.n=9;try{o.d["k"]=q;note("bad");}catch{note("a");}q.n=1;o.d["k"]=q;o.a=o.b=2;n=o;note(""+n.a+n.b+cast<copied>(n.d["k"]).n);
b.first.n=1;b.second.n=2;a=b;e.l[1].n=5;d=e;i[1].d.first.n=6;h=i;note(""+a.a+a.b+a.second.n+a.c+a.s+d.b+d.l[1].n+d.l[2].n+h[1].d.first.n+h[2].a);
}
)","120truetrue 0000 10300 20 10 1200 1200 a 221 1225x25463");
// Also when the array grows for the elements.
expect(R"(
class part{int n;part& opAssign(const part&in o){n=o.n;throw("t");return this;}}
class listed{array<part> l;int k;}
void main(){listed a,b;b.l.resize(1);b.k=5;try{a=b;note("bad");}catch{note("a");}note(""+a.k);}
)","a 0");
}

TEST_CASE("an assignment with an inherited opAssign copies the members that it does not know")
{
// They kept their values, though the engine's own copies of the same objects copied them. Every line of a script ends in ok(), which counts.
const std::string classes=R"(
int g_done=0;
void ok(bool good){++g_done;if(!good)note("bad"+g_done);}
funcdef int number();
int one(){return 1;}
int two(){return 2;}
enum colour{red,green}
class weapon{int damage=1;weapon(){}weapon(int n){damage=n;}weapon& opAssign(const weapon&in o){damage=o.damage;return this;}}
class armour{int strength=1;string name=text(1);}
class enemy{int health=1;int calls=0;enemy& opAssign(const enemy&in o){if(o.health==5)throw("five");health=o.health;++calls;return this;}}
class boss:enemy{
int rage=1;double x=1;bool on;int8 small=1;uint16 middle=1;float f=1;int64 large=1;colour c=red;string name=text(1);
weapon sword;armour coat;weapon@ spare;number@ counted;array<int> list={1};dictionary stock;dictionary_value any=1;private int hidden=1;
void fill(int n){health=n;rage=n;x=n+0.5;on=true;small=int8(-n);middle=uint16(n);f=n;large=n;c=green;name=text(n);sword.damage=n;coat.strength=n;coat.name=text(n);
@spare=weapon(n);@counted=two;list={n,n};stock["k"]=n;any=n;hidden=n;}
bool same(const boss&in o)const{return health==o.health&&rage==o.rage&&x==o.x&&on==o.on&&small==o.small&&middle==o.middle&&f==o.f&&large==o.large&&c==o.c&&name==o.name
&&sword.damage==o.sword.damage&&coat.strength==o.coat.strength&&coat.name==o.coat.name&&spare is o.spare&&counted is o.counted
&&list.length()==o.list.length()&&list[0]==o.list[0]&&list !is o.list&&int(stock["k"])==int(o.stock["k"])&&int(any)==int(o.any)&&hidden==o.hidden;}
void take(const boss&in o){this=o;}boss@ self(){return this;}
}
class giant:boss{int size=1;string cry=text(1);bool same_giant(const giant&in o)const{return same(o)&&size==o.size&&cry==o.cry;}}
boss made(int n){boss b;b.fill(n);return b;}
boss@ handle(int n){boss b;b.fill(n);return b;}
)";
const auto count=[&](const std::string& body,int checks,const std::string& more={}){
const std::string once=std::to_string(checks);
expect(classes+more+"void run(){boss a;a.fill(2);\n"+body+"}\nvoid main(){for(int i=0;i<2;++i){g_done=0;run();note(\"\"+g_done);}}",once+" "+once);
};
// Variables, handles, values of functions, and the assignment as an expression.
count(R"(
boss b;b=a;ok(b.same(a)&&b.calls==1&&a.calls==0);
boss c,d;d=c=a;ok(d.same(a)&&c.same(a));(c=a).rage=7;ok(c.rage==7&&a.rage==2);
const boss@ steady=a;boss e;e=steady;ok(e.same(a));
boss@ h=a;boss f;f=h;ok(f.same(a));boss@ g=f;g=made(3);ok(f.rage==3&&f.name==text(3)&&f.sword.damage==3);
f=handle(4);ok(f.rage==4&&f.name==text(4)&&f.spare.damage==4);
g_boss=a;ok(g_boss.same(a));g_boss=g_other;ok(g_boss.same(g_other)&&g_boss.rage==4);
boss i;i.take(a);ok(i.same(a));i=i;ok(i.rage==2&&i.list[1]==2&&i.name==text(2)&&int(i.any)==2);i=i.self();ok(i.rage==2&&i.list[1]==2);
b=yes()?a:c;ok(b.same(a));b=yes()?made(9):c;ok(b.rage==9&&b.sword.damage==9);(yes()?b:c)=a;ok(b.same(a));b=made(3)=a;ok(b.same(a));
for(int n=0;n<4;++n){b=made(n);ok(b.rage==n&&b.health==n);}
)",20,"boss g_boss;boss g_other=made(4);");
// Members, properties, elements and output arguments.
count(R"(
holder h;h.own=a;ok(h.own.same(a));h.held=a;ok(h.held.same(a));h.hand=a;ok(h.hand.same(a));h[2]=made(8);ok(h[2].rage==8);
h.own=h.got;ok(h.own.rage==3&&h.own.name==text(3));h.own=h.held;ok(h.own.same(a));h.at[1]=made(7);ok(h.hand.rage==7);
array<boss> l(3);l[0]=a;l[1]=l[0];ok(l[1].same(l[0])&&l[0].same(a));l[2]=made(4);ok(l[2].rage==4);
array<boss@> k={a,boss()};k[1]=a;ok(k[1].same(a)&&k[1] !is a);
dictionary d;d.set("k",a);boss b;ok(d.get("k",b)&&b.same(a));d["m"]=a;boss c;d.get("m",c);ok(c.same(a));boss e;e=cast<boss>(d["m"]);ok(e.same(a));
boss o;give(o);ok(o.rage==6&&o.name==text(6)&&o.calls==1);give(l[1]);ok(l[1].rage==6&&l[1].list[0]==6);give(h.own);ok(h.own.rage==6);give(h.hand);ok(h.hand.rage==6);
)",17,R"(
class holder{
boss own;boss@ held=boss();private boss@ kept=boss();
boss@ hand{get{return kept;}set{@kept=value;}}
boss got{get{return made(3);}}
boss@ opIndex(int i){return kept;}
boss@ get_at(int i) property{return kept;}
}
void give(boss&out o){o=made(6);}
)");
// Several levels of inheritance: what is copied is what the class of the variable has. A mixin's opAssign, and classes with other copies.
count(R"(
giant p,q;p.fill(2);p.size=2;p.cry=text(2);q=p;ok(q.same_giant(p));boss b;b=p;ok(b.same(p));boss@ h=q;h=made(7);ok(q.rage==7&&q.health==7&&q.size==2);
enemy e;e.health=9;b=e;ok(b.health==9&&b.rage==2);b.fill(3);b.opAssign(a);ok(b.health==2&&b.rage==3&&b.name==text(3));e=a;ok(e.health==2);
own o,r;o.rage=3;o.health=4;r=o;ok(r.rage==30&&r.health==1);
bare s,t;s.health=4;t=s;ok(t.health==4&&t.calls==1);
over u,v;u.k=2;u.j=3;u.s=text(3);v=u;ok(v.k==2&&v.j==3&&v.s==text(3));
by_handle w,x;w.k=2;w.j=3;w.s=text(3);x=w;ok(x.k==2&&x.j==3&&x.s==text(3));
none y,z;y.k=2;y.j=3;z=y;ok(z.k==0&&z.j==3);
hidden_copy m,n;m.rage=5;m.health=3;n=m;ok(n.rage==5&&n.health==3);
added aa,ab;aa.k=1;aa.j=1;ab.k=2;ab.j=2;aa+=ab;ok(aa.k==3&&aa.j==1);aa=ab;ok(aa.k==2&&aa.j==2);
no_copy ac=given_copy();ok(ac.k==4&&ac.j==5&&ac.s==text(6));ok(g_no_copy.k==4&&g_no_copy.j==5&&g_no_copy.s==text(6));
)",16,R"(
class adding{int k=1;adding& opAssign(const adding&in o){k=o.k;return this;}adding& opAddAssign(const adding&in o){k+=o.k;return this;}}
class added:adding{int j=1;}
// Without a copy constructor, a variable that starts with another object is made and then assigned.
class no_copy:adding{int j=1;string s;no_copy(){}no_copy(const no_copy&in) delete;}
no_copy@ given_copy(){no_copy c;c.k=4;c.j=5;c.s=text(6);return c;}
no_copy g_no_copy=given_copy();
class own:enemy{int rage=1;own& opAssign(const own&in o){rage=o.rage*10;return this;}}
class bare:enemy{void f(){}}
mixin class copying{mixed& opAssign(const mixed&in o){k=o.k;return this;}}
class mixed:copying{int k=1;}
class over:mixed{int j=1;string s;}
class handled{int k=1;handled& opAssign(const handled@&in o){k=o.k;return this;}}
class by_handle:handled{int j=1;string s;}
class nothing_back{int k=0;void opAssign(const nothing_back&in o){}}
class none:nothing_back{int j=1;}
class hidden_copy:enemy{int rage=1;hidden_copy(){}hidden_copy(int n){rage=n;}}
)");
// An exception ends it where it is thrown, in its own words.
count(R"(
array<boss> l(1);boss b;b.fill(3);l[0]=b;a.health=5;
try{b=a;ok(false);}catch{ok(exception_info()=="five"&&b.rage==3&&b.health==3);}
try{l[0]=a;ok(false);}catch{ok(exception_info()=="five"&&l[0].rage==3);}
try{b=handle(5);ok(false);}catch{ok(b.rage==3);}
try{b=made(5);ok(false);}catch{ok(b.rage==3);}
boss@ none;try{b=none;ok(false);}catch{ok(exception_info()=="Null pointer access"&&b.rage==3&&b.calls==0);}try{none=b;ok(false);}catch{ok(exception_info()=="Null pointer access");}
last c,d;c.any.k=9;c.after=2;c.before=2;try{d=c;ok(false);}catch{ok(exception_info()=="nine"&&d.before==2&&d.after==1);}
)",7,R"(
class nine{int k=1;nine& opAssign(const nine&in o){if(o.k==9)throw("nine");k=o.k;return this;}}
class last:enemy{int before=1;nine any;int after=1;}
)");
// Everything made is destroyed once.
expect(R"(
int g_alive=0;
final class part{int n;part(int k=1){n=k;++g_alive;}part(const part&in o){n=o.n;++g_alive;}~part(){--g_alive;}part& opAssign(const part&in o){if(o.n==5)throw("five");n=o.n;return this;}}
class enemy{part first;enemy& opAssign(const enemy&in o){first=o.first;return this;}}
final class boss:enemy{part second;part@ third=part(2);string s=text(1);boss@ self(){return this;}}
boss made(int n){boss b;b.first.n=n;b.second.n=n;@b.third=part(n);return b;}
void change(boss&out o){o=made(4);}
void run(){
boss a,b;b=a;b=made(3);b=b;b=b.self();(b=a)=made(4);array<boss> l(2);l[0]=made(6);l[1]=l[0];change(l[0]);change(a);dictionary d;d["a"]=a;d.get("a",b);b=cast<boss>(d["a"]);
note(""+a.second.n+b.third.n+l[0].second.n+l[1].third.n);
for(int i=0;i<2;++i){try{a=made(5);note("bad");}catch{note("a");}a.first.n=7;try{l[1]=a=made(5);note("bad");}catch{note("b");}boss c;c.second.n=5;try{b=c;note("bad");}catch{note("c");}}
}
void main(){run();note(""+g_alive);run();note(""+g_alive);}
)","4446 a b c a b c 0 4446 a b c a b c 0");
// The opAssign of the nearest class that has one, when classes further up have one too: "Found more than one matching operator".
expect(R"(
class a{int n;a& opAssign(const a&in o){n=o.n;return this;}}
class b:a{int i;b& opAssign(const b&in o){n=o.n;i=o.i;return this;}}
class c:b{int j;}
class nothing_new:b{}
class d:c{string s;}
class e:d{int m;e& opAssign(const e&in o){n=o.n;m=o.m;i=7;return this;}}
class f:e{int z;}
mixin class copying{mixed& opAssign(const mixed&in o){n=o.n;k=o.k;return this;}}
class mixed:copying,a{int k;}
class over:mixed{int j;}
class over_again:over{}
void main(){
c x,y;x.n=1;x.i=2;x.j=3;y=x;note(""+y.n+y.i+y.j);c@ h=x;c made;made=h;note(""+made.n+made.i+made.j);
nothing_new p,q;p.n=1;p.i=2;q=p;note(""+q.n+q.i);
d r,t;r.n=1;r.i=2;r.j=3;r.s=text(1);t=r;note(""+t.n+t.i+t.j+number_in(t.s));
f u,v;u.n=1;u.m=2;u.z=3;u.j=5;v=u;note(""+v.n+v.i+v.j+v.m+v.z);
over g,k;g.n=1;g.k=2;g.j=3;k=g;note(""+k.n+k.k+k.j);over_again l,m;l.n=1;l.k=2;l.j=3;m=l;note(""+m.n+m.k+m.j);
c@ w=f();x.n=8;x.i=9;x.j=4;w=x;note(""+w.n+w.i+w.j);
array<c> o(2);o[0]=x;o[1]=o[0];note(""+o[1].n+o[1].i+o[1].j);
}
)","123 123 12 1231 17023 123 123 894 894");
// The variable that has the object on the right can be one that the left side uses.
expect(R"(
class enemy{int k;enemy& opAssign(const enemy&in o){k=o.k;return this;}}
class boss:enemy{int j;boss(){}boss(int n){k=n;j=n;}boss@ self{get{return this;}}}
int changed(boss&out o){o=boss(9);return 0;}
void main(){boss a;array<boss> l(1);l[changed(a)]=boss(3).self;note(""+l[0].k+l[0].j+a.k+a.j);}
)","3399");
refuse("class enemy{int k;enemy& opAssign(const enemy&in o){return this;}}class boss:enemy{int j;}void main(){boss a;const boss b;b=a;}","Reference is read-only");
// An error before it does not give another one at the assignment.
ScriptFixture fixture;
asIScriptModule* const module=fixture.engine->GetModule("source",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("source",R"(class enemy{int k;enemy& opAssign(const enemy&in o){return this;}}class boss:enemy{int j;}void show(boss@ b){}
void main(){boss a,b;int c="x";show(a=b);})")>=0);
CHECK(module->Build()<0);
CHECK(fixture.messages.contains("'const string' to 'int'"));
CHECK_FALSE(fixture.messages.contains("signatures"));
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

namespace {
// Members, code with an int n and a bool c, and what is noted then: with 3 and true, and with 3 and false. The code runs in a constructor and,
// on an object that is already made, in a method.
struct MemberCode{
std::string members;
std::string code;
std::string value;
std::string with_true;
std::string with_false;
bool only_constructor=false;
};
constexpr std::string_view member_types=R"(
int g_number=4;
class part{int v=1;part(){}part(int n){v=n;}}
class own{int v=1;own(){}own(int n){v=n;}own(const own&in o){v=o.v;}own& opAssign(const own&in o){v=o.v;return this;}own& opAssign(int n){v=n;return this;}own& opAddAssign(int n){v+=n;return this;}int get()const{return v;}}
class odd{int v=1;int opAssign(int n){v=n;return n*2;}}
class made{int v;made(int n){v=n;}made(const made&in o){v=o.v;}made& opAddAssign(int n){v+=n;return this;}}
class fixed{int v=1;fixed(){}fixed(int n){v=n;}fixed& opAssign(const fixed&in)delete;fixed& opAddAssign(int n){v+=n;return this;}}
class kid:own{int w=2;kid(){}kid(int n){v=n;w=n;}}
class hidden{int v=1;hidden(){}hidden(int n){v=n;}private hidden& opAssign(const hidden&in o){v=o.v;return this;}}
class shielded{int v=1;shielded(){}shielded(int n){v=n;}protected shielded& opAssign(const shielded&in o){v=o.v;return this;}}
class shy{int v=1;private shy(){}shy(int n){v=n;}shy& opAssign(const shy&in o){v=o.v;return this;}}
class guarded{int v=1;protected guarded(){}guarded(int n){v=n;}guarded& opAssign(const guarded&in o){v=o.v;return this;}}
class late{int v;late(int n=7){v=n;}}
class bag{int v=1;array<fixed> l;bag(){}bag(int n){v=n;l.resize(n);}}
class copied{int v=1;array<fixed> l;copied(){}copied(int n){v=n;l.resize(n);}copied& opAssign(const copied&in o){v=o.v;return this;}}
class holder{int v=1;fixed@ f;holder(){}holder(int n){v=n;@f=fixed(n);}}
class tree{int v=1;array<tree> l;tree(){}tree(int n){v=n;l.resize(1);}}
enum hue{red,green,blue,grey}
funcdef int op(int);
int twice(int n){return n*2;}
int id(int n){return n;}
string sid(const string&in s){return s;}
int two(int a,int b){return a*10+b;}
int length(const array<int>&in a){return a.length();}
fixed@ give(fixed&out a,int n){a.v=n;return fixed(n+1);}
string say(bool b){return b?"T":"F";}
void check(int place,const string&in way,const string&in value,const string&in expected){if(value!=expected)note("case "+place+" in a "+way+": "+value+" and not "+expected);}
)";
void check_members(const std::vector<MemberCode>& cases)
{
std::string script(member_types);
std::string body;
for(std::size_t place=0;place<cases.size();++place){
const MemberCode& each=cases[place];
const std::string name="box"+std::to_string(place);
const std::string base=each.members.starts_with(":")?each.members.substr(0,each.members.find(' ')):"";
const std::string members=each.members.substr(base.empty()?0:base.size()+1);
script+="class "+name+base+"{"+members+name+"(int n,bool c){"+each.code+"}";
if(!each.only_constructor)script+=name+"(){}void run(int n,bool c){"+each.code+"}";
script+="string value(){return \"\"+("+each.value+");}}\n";
for(const bool c:{true,false}){
const std::string given=c?"(3,true)":"(3,false)";
const std::string expected=",\""+(c?each.with_true:each.with_false)+"\");";
body+="{"+name+" a"+given+";check("+std::to_string(place)+",\"constructor\",a.value()"+expected+"}";
if(!each.only_constructor)body+="{"+name+" a;a.run"+given+";check("+std::to_string(place)+",\"method\",a.value()"+expected+"}";
}
}
expect(script+"void main(){"+body+"}","");
}
}

TEST_CASE("an assignment to a member has the same value in a constructor as elsewhere")
{
// The first assignment in a constructor made the member, and its value was always 0: "k=j=n;" left k at 0. Where the 0 made the code after it
// constant, the assignment itself was gone too.
SUBCASE("numbers"){
check_members({
{"int k;int j;","k=j=n;","k+j*10","33","33"},
{"int k;int j;int l;","k=j=l=n;","k+j*10+l*100","333","333"},
{"int k;int j;","this.k=this.j=n;","k+j*10","33","33"},
{"int k;int j;","k=(j=n);","k+j*10","33","33"},
{"int k;int j;","k=(j=n)+1;","k+j*10","34","34"},
{"int k=5;int j=6;","k=j=n;","k+j*10","33","33"},
{"int k;int j;","j=1;k=j=n;","k+j*10","33","33"},
{"int k;int j;","int x=j=n;k=x;","k+j*10","33","33"},
{"int k;int j;","auto x=(j=n);x+=1;k=x;","k+j*10","34","34"},
{"int k;int j;","k=(j=n)+=2;","k+j*10","55","55"},
{"int k;int j;","k=(j=n)++;","k+j*10","43","43"},
{"int k;int j;","(j=n)=8;k=j;","k+j*10","88","88"},
{"int k;int j;","k=j=4;","k+j*10","44","44"},
{"int j=6;","j=j=n;","j","3","3"},
{"int j=6;","j=(j=n)+1;","j","4","4"},
{"int8 k;int64 j;","k=j=n;","k+j*10","33","33"},
{"int64 k;int8 j;","k=j=300+n;","k+\" \"+j","47 47","47 47"},
{"uint16 k;uint8 j;","k=j=255+n;","k+\" \"+j","2 2","2 2"},
{"int k;float j;","k=j=n+0.5f;","k+\" \"+j","3 3.5","3 3.5"},
{"double k;float j;","k=j=n+0.5;","k+\" \"+j","3.5 3.5","3.5 3.5"},
{"double k;double j;","k=j=n+0.25;","k+\" \"+j","3.25 3.25","3.25 3.25"},
{"float k;int j;","k=j=n;","k+\" \"+j","3 3","3 3"},
{"bool k;bool j;","k=j=n>0;","say(k)+say(j)","TT","TT"},
{"hue k;hue j;","k=j=hue(n);","int(k)+int(j)*10","33","33"},
{"int k;hue j;","k=j=blue;","k+int(j)*10","22","22"},
});
}
SUBCASE("as a part of an expression"){
check_members({
{"int k;int j;","k=id(j=n);","k+j*10","33","33"},
{"int k;int j;","k=-(j=n);","k+\" \"+j","-3 3","-3 3"},
{"int k;int j;","k=int((j=n)*1.5);","k+j*10","34","34"},
{"int k;int j=6;","k=(j=n)*10+j;","k+j*10","63","63"},
{"int k;int j=6;","k=two(j,j=n);","k+j*10","63","63"},
{"int k;int j;","if((j=n)>2)k=1;else k=2;","k+j*10","31","31"},
{"int k;int j;","if((j=n)==0)k=1;else k=2;","k+j*10","32","32"},
{"int k;int j;","int[] a={j=n,2};k=a[0];","k+j*10","33","33"},
{"int k;int j;","int[] a(9);a[j=n]=1;k=a[3];","k+j*10","31","31"},
{"int j;array<int> k={1,2};","k[1]=j=n;","k[1]+j*10","33","33"},
{"int j;own k;","k.v=j=n;","k.v+j*10","33","33"},
{"string k;int j;","k=\"\"+(j=n);","k+j","33","33"},
});
}
SUBCASE("only evaluated in some cases, when the member must be as it is declared otherwise"){
check_members({
{"int k;int j=6;","k=c?(j=n):8;","k+j*10","33","68"},
{"int k;int j=6;int l=7;","k=c?(j=n):(l=n);","k+j*10+l*100","733","363"},
{"int k;int j=6;","k=c?(j=n):(j=4);","k+j*10","33","44"},
{"int j=6;","(c?(j=n):(j=2));","j","3","2"},
{"int k;int j=6;","k=c&&(j=n)>2?1:2;","k+j*10","31","62"},
{"int k;int j=6;","k=(!c or (j=n)>2)?1:2;","k+j*10","31","61"},
{"int k;int j=6;","k=(j=n)>2&&c?1:2;","k+j*10","31","32"},
{"int j=6;int l=7;int k;","k=c?(yes()?(j=1):(l=2)):(l=3);","k+j*10+l*100","711","363"},
{"int k;int j=6;","k=0;for(int i=0;i<3;++i)if(c&&(j=i)>0)k+=j;","k+j*10","23","60"},
{"string j=\"z\";string k;","k=c?(j=\"b\"):\"y\";","k+j","bb","yz"},
{"string j;int k;","k=c&&(j=\"b\"+n)==\"b3\"?1:2;","k+j","1b3","2"},
{"kid j=kid(6);int k;","k=c&&(j=kid(n)).w==3?1:2;","k+j.v*10+j.w*100","331","662"},
{"made j=made(1);int k;","made a(n);k=c?(j=a).v:4;","k+j.v*10","33","14"},
{"array<string> k={text(1)};","k=c?(k=array<string>(2)):k;","k.length()","2","1"},
});
}
SUBCASE("handles"){
check_members({
{"part@ k;part@ j;","@k=@j=part(n);","k.v+say(k is j)","3T","3T"},
{"part@ k;part@ j;part@ l;","@k=@j=@l=part(n);","k.v+say(k is j)+say(l is j)","3TT","3TT"},
{"part@ k;part@ j=part(8);","@k=c?@j=part(n):null;","say(k is null)+j.v","F3","T8"},
{"own@ k;kid@ j;","@k=@j=kid(n);","k.v+j.w*10","33","33"},
{"op@ k;op@ j;","@k=@j=twice;","k(2)+j(2)*10","44","44"},
{"array<int>@ k;array<int>@ j;","@k=@j={n,2};","k[0]+j[0]*10","33","33"},
{"own@ k;own j;","@k=(j=own(n));","k.v+say(k is j)","3T","3T"},
});
}
SUBCASE("strings, arrays and dictionaries"){
check_members({
{"string k;string j;","k=j=n;","k+j","33","33"},
{"string k;string j;string l;","k=j=l=text(n);","number_in(k)+number_in(j)*10+number_in(l)*100","333","333"},
{"string k=\"q\";string j=\"r\";","this.k=this.j=\"b\"+n;","k+j","b3b3","b3b3"},
{"string k;string j;","k=(j=\"b\")+\"c\";","k+j","bcb","bcb"},
{"string k;string j;","k=(j=\"b\")+=\"c\";","k+j","bcbc","bcbc"},
{"string k;string j=\"z\";","k=(j=\"b\")+j;","k+j","bbb","bbb"},
{"string k;string j;","k=sid(j=text(n));","number_in(k)+number_in(j)*10","33","33"},
{"string j;int k;","k=(j=\"b\"+n).length();","k+j","2b3","2b3"},
{"string k;double j;","k=j=n+0.5;","k+j","3.53.5","3.53.5"},
{"array<int> k;array<int> j={8};","array<int> a={n,2};k=j=a;","k[0]+j.length()*10","23","23"},
{"array<string> k;array<string> j;","k=j=array<string>(n);","k.length()+j.length()*10","33","33"},
{"array<int> j;int k;","k=length(j=array<int>(n));","k+j.length()*10","33","33"},
{"dictionary k;dictionary j;","dictionary a={{\"x\",n}};k=j=a;","int(k[\"x\"])+int(j[\"x\"])*10","33","33"},
{"dictionary_value k;dictionary_value j;","k=j=n;","int(k)+int(j)*10","33","33"},
{"dictionary_value k;dictionary_value j;","k=j=text(n);","number_in(string(k))+number_in(string(j))*10","33","33",true},
});
}
SUBCASE("objects"){
check_members({
{"part k;part j;","part a(n);k=j=a;","k.v+j.v*10","33","33"},
{"own k;own j;own l;","k=j=l=own(n);","k.v+j.v*10+l.v*100","333","333"},
{"own k=own(5);own j=own(6);","k=j=n;","k.v+j.v*10","33","33"},
{"own j;int k;","k=(j=own(n)).get();","k+j.v*10","33","33"},
{"odd j;int k;","k=j=n;","k+j.v*10","36","36"},
{"made j=made(1);made k=made(2);","made a(n);k=j=a;","k.v+j.v*10","33","33"},
{"kid k;kid j;","k=j=kid(n);","k.v+j.v*10+k.w*100+j.w*1000","3333","3333"},
{"kid k;kid j;","j=kid(n);k=j;","k.v+j.v*10+k.w*100+j.w*1000","3333","3333"},
{"own k;kid j;","k=j=kid(n);","k.v+j.v*10+j.w*100","333","333"},
});
}
SUBCASE("members of the base class"){
check_members({
{":own int j;","v=j=n;","v+j*10","33","33"},
{":own int j;","j=v=n;","v+j*10","33","33"},
{":own int k;int j;","k=j=v=n;","k+j*10+v*100","333","333"},
{":own int k;int j;","super(8);k=j=n;","k+j*10+v*100","833","833",true},
});
}
}

TEST_CASE("a compound assignment in a constructor starts from the member as it is declared")
{
// It was taken for the initialization of the member: "int health=100;" and then "health+=20;" gave 20.
check_members({
{"int k=5;","k+=n;","k","8","8"},
{"int k=5;","k-=n;","k","2","2"},
{"int k=5;","k*=n;","k","15","15"},
{"int k=5;","k<<=n;","k","40","40"},
{"int k=5;","k**=n;","k","125","125"},
{"int k;","k-=n;","k","-3","-3"},
{"float k=6;","k/=n;","k","2","2"},
{"uint8 k=250;","k+=n+4;","k","1","1"},
{"int k=5;int j=6;","k+=j+=n;","k+j*100","914","914"},
{"int k=5;int j;","k+=j=n;","k+j*10","38","38"},
{"int k=5;","k+=k;","k","10","10"},
{"int k=5;","k+=n;k+=n;","k","11","11"},
{"int k=5;","k+=n;k=9;","k","9","9"},
{"int k=5;","int before=k;k+=before;","k","10","10"},
{"int k=5;","if(c)k+=n;","k","8","5"},
{"int k=5;","if(c)k+=n;else k=9;","k","8","9"},
{"int k=5;","if(c)k=9;else k+=n;","k","9","8"},
{"int k=5;","if(c)return;k+=n;","k","5","8"},
{"int k;","for(int i=0;i<3;++i)k+=i;","k","3","3"},
{"int k=5;","if(c)k=1;else for(int i=0;i<2;++i)k+=1;","k","1","7"},
{"int k=5;","switch(n){case 3:k+=1;break;default:k=0;}","k","6","6"},
{"string k=\"a\";","k+=\"b\"+n;","k","ab3","ab3"},
{"string k;string j=\"a\";","k=j+=\"b\";","k+j","abab","abab"},
{"string k=\"a\";","k+=\"b\";k=\"c\";","k","c","c"},
{"string k=\"a\";","if(c)k+=\"b\";else k=\"c\";","k","ab","c"},
{"string k=\"a\";","if(c)k=\"c\";else k+=\"b\";","k","c","ab"},
{"string k=\"a\";","if(c)k=\"c\";else if(n>2)k+=\"b\";else k=\"e\";","k","c","ab"},
{"string k=\"a\";string l;","if(c){k=\"c\";l=\"d\";}else l=k+=\"b\";","k+l","cd","abab"},
{"string k=\"a\";","for(int i=0;i<3;++i)k+=\"b\";","k","abbb","abbb"},
{"own k=own(5);","if(c)k=own(9);else k+=n;","k.v","9","8"},
{"own k;own j=own(6);","k=j+=n;","k.v+j.v*10","99","99"},
});
}

TEST_CASE("an assignment in a constructor can stand anywhere and after anything that uses the member")
{
// The first one made the member. Before it a string, an array or an object was not there and a number was 0, and one in a loop, in a switch, or in
// only one path of an if was refused.
SUBCASE("the engine's setting"){
// That is mode 1. It is gone, so that no engine can have it, whoever makes it.
ScriptFixture fixture;
CHECK(fixture.engine->GetEngineProperty(asEP_MEMBER_INIT_MODE)==0);
CHECK(fixture.engine->SetEngineProperty(asEP_MEMBER_INIT_MODE,1)==asINVALID_ARG);
CHECK(fixture.engine->SetEngineProperty(asEP_MEMBER_INIT_MODE,0)==asSUCCESS);
}
SUBCASE("loops, conditions and switches"){
check_members({
{"int k;int j;","for(int i=0;i<n;++i)k=j=i;","k+j*10","22","22"},
{"int j=1;","if(c)j=n;","j","3","1"},
{"string k;","if(c)k=\"c\";else for(int i=0;i<n;++i)k=\"b\";","k","c","b"},
{"own k=own(5);string j=\"d\";","while(true){k=own(n);if(c)break;j=\"b\";break;}","j+k.v","d3","b3"},
{"array<int> k={1};","do{k=array<int>(n);}while(no());","k.length()","3","3"},
{"string k=\"d\";part j;","switch(n){case 3:k=\"b\";break;default:j=part(n);}","k+j.v","b1","b1"},
{"part@ k=part(5);op@ j;","if(c)@k=null;else @j=twice;","say(k is null)+say(j is null)","TT","FF"},
{"dictionary k={{\"a\",1}};","for(int i=0;i<n;++i)if(c)k={{\"b\",i}};","k.exists(\"b\")?\"b\":\"a\"","b","a"},
});
}
SUBCASE("a path that ends early"){
check_members({
{"string k=\"d\";int j=5;own l;","if(c)return;k=\"b\";j=n;l=own(n);","k+j+l.v","d51","b33"},
{"string k=\"d\";","if(c){}else{return;}k=\"b\";","k","b","d"},
{"string k;array<int> j;dictionary l;part m;","if(c){return;}else{}k=\"b\";j={1,2};l={{\"a\",1}};m=part(n);","k+j.length()+l.length()+m.v","001","b213"},
{"string k=\"d\";int j=5;","try{if(c)throw(\"stop\");k=\"b\";j=n;}catch{}","k+j","d5","b3"},
{"string k=\"d\";int j=5;","try{if(c)throw(\"stop\");k=\"b\";j=n;}catch{k+=j;j=7;}","k+j","d57","b3"},
{"string k=\"d\";","try{k=\"b\";if(c)throw(\"stop\");}catch{k+=\"e\";}","k","be","b"},
{"string k=\"d\";","for(int i=0;i<n;++i){if(i==1){if(c)return;continue;}k=k+i;}","k","d0","d02"},
});
}
SUBCASE("code before it that uses the member"){
check_members({
{"int j=1;int k;","int i=j;k=j=n;","k+j*10","33","33"},
{"string k=\"d\";","string i=k;k=\"b\"+i;","k","bd","bd"},
{"string k=\"d\";","k=k+k;","k","dd","dd"},
{"string k=\"d\";string j=k+\"e\";","k=\"b\";j+=k;","k+j","bdeb","bdeb"},
{"string k=\"d\";string get(){return k+\"!\";}","k=get();","k","d!","d!"},
{"string k=\"d\";void more(){k+=\"m\";}","more();k=k+1;more();","k","dm1m","dm1m"},
{"array<int> k={4,5};int j;","j=k[1];k={j};","k[0]+k.length()*10","15","15"},
{"int j=5;int get(){return j;}","j=get()+n;","j","8","8"},
{"op@ k=twice;int j;","j=k(n);@k=function(a){return a;};","j+k(1)*10","16","16"},
{"own k=own(5);int j;","j=k.v;k=own(n);","k.v+j*10","53","53"},
{"own@ k=own(5);int j;","j=k.v;@k=own(n);","k.v+j*10","53","53"},
{":own int j;","j=v;v=n;","v+j*10","13","13"},
});
}
SUBCASE("values that read other members"){
check_members({
{"string k=j+\"!\";string j;","j=\"b\";","k+j","!b","!b"},
{"string j;string k=j+\"!\";","j=\"b\";k+=j;","k+j","!bb","!bb"},
{"int k=j+1;int j=5;","j=n;","k+j*10","31","31"},
{":kid int k=v+w;string j=\"d\"+v;","super(n);k=k+1;j=j+v;","j+k","d337","d337",true},
{":kid int k=v+w;string j=\"d\"+v;","k=k+1;j=j+v;","j+k","d114","d114",true},
});
}
}

TEST_CASE("a member that cannot start as it is declared is made by the first assignment in the constructor")
{
// Its class has no default constructor, or cannot be assigned. Two of them in one class, next to others, and arrays of such objects.
check_members({
{"made k;","k=made(n);","k.v","3","3",true},
{"made k;","if(c)k=made(n);else k=made(4);","k.v","3","4",true},
{"made k;string j=\"d\";","j+=n;k=made(n);k=made(k.v+1);j+=k.v;","k.v+j","4d34","4d34",true},
{"made k;made j;","made a(n);k=j=a;k+=1;","k.v*10+j.v","43","43",true},
{"made k=made(5);","k+=n;k=made(k.v+1);","k.v","9","9"},
{"fixed k;","k=fixed(n);k+=1;","k.v","4","4",true},
{"fixed k=fixed(5);","k=fixed(n);k+=1;","k.v","4","4",true},
{"fixed k=fixed(5);","k+=n;","k.v","8","8"},
{"fixed k;fixed j;","j=fixed(n);","k.v*10+j.v","13","13",true},
{"fixed k;string j;","if(c){j=\"a\";k=fixed(n);}else{k=fixed(4);j=\"b\"+k.v;}","j+k.v","a3","b44",true},
{"array<fixed> k;","k=array<fixed>(n);k[1]+=1;","k.length()*10+k[1].v","32","32",true},
{"array<array<fixed>> k;","k=array<array<fixed>>(n);","k.length()","3","3",true},
{"array<fixed@> k;","array<fixed@> a={fixed(n)};k=a;k=a;","k[0].v","3","3"},
{":own made k;int j=v;","super(n);k=made(v);","k.v*10+j","33","33",true},
{":own made k;int j=v;","k=made(n);super(k.v);","k.v*10+j","33","33",true},
// The assignment makes it, so that it is no use before super(), which would be an error as it is declared with a value.
{":own fixed k=fixed(5);","k=fixed(n);super(4);","k.v*10+v","34","34",true},
{":own fixed k=fixed(5);","if(c){k=fixed(n);super(4);}else{super(5);k=fixed(6);}","k.v*10+v","34","65",true},
// The constructor of box may not call what the member needs, and an array has an opAssign that throws for elements that have none.
{"hidden k;","k=hidden(n);","k.v","3","3",true},
{"shielded k;","if(c)k=shielded(n);else k=shielded(4);","k.v","3","4",true},
{"shy k;","k=shy(n);","k.v","3","3",true},
{"guarded k;","k=guarded(n);","k.v","3","3",true},
// What a condition or the left side of 'and' assigns is always evaluated.
{"made k;int j;","j=(k=made(n)).v==3?1:2;","k.v*10+j","31","31",true},
{"fixed k;int j;","j=(k=fixed(n)).v==3&&c?1:2;","k.v*10+j","31","32",true},
// An &out parameter assigns as well.
{"fixed k;","if(c)give(k,n);else give(k,4);","k.v","3","4",true},
{"fixed k;fixed l;int j;","j=give(k,n).v+give(l,5).v;","k.v*100+l.v*10+j","360","360",true},
{"bag k;","k=bag(n);","k.v+k.l.length()*10","33","33",true},
{"array<bag> k;","k=array<bag>(n);","k.length()","3","3",true},
});
// One that looks like those, but can start as it is declared, so that one path can leave it as it is.
check_members({
{":shielded shielded k;","if(c)k=shielded(n);","k.v","3","1"},
{":guarded guarded k;","if(c)k=guarded(n);","k.v","3","1"},
{"late k;","if(c)k=late(n);","k.v","3","7"},
{"copied k;","if(c)k=copied(n);","k.v","3","1"},
{"holder k;","if(c)k=holder(n);","k.v","3","1"},
{"array<fixed@> k;","if(c)k=array<fixed@>(n);","k.length()","3","0"},
{"tree k;","if(c)k=tree(n);","k.v+k.l.length()*10","13","1"},
{"array<tree> k;","if(c)k=array<tree>(n);","k.length()","3","0"},
});
// The same with a class that inherits an opAssign and has an array that cannot be copied.
expect(R"(
class own{int v;own(){}own(int n){v=n;}own& opAssign(const own&in o){v=o.v;return this;}}
class fixed{fixed& opAssign(const fixed&in)delete;}
class kid:own{int w;array<fixed> l;kid(){}kid(int n){super(n);w=n+1;}kid(const kid&in)delete;}
class box{kid k;int j;box(int n){kid a(n);j=(k=a).w;}}
void main(){box b(3);note(""+b.k.v+b.k.w+b.j);}
)","344");
const auto constructor=[](const std::string& members,const std::string& code){return std::string(member_types)+"class box{"+members+"box(int n,bool c){"+code+"}}void main(){}";};
refuse(constructor("made k;","for(int i=0;i<n;++i)k=made(i);"),"Can't initialize the members in loops");
refuse(constructor("made k;","switch(n){case 3:k=made(n);}"),"Can't initialize the members in switch");
refuse(constructor("made k;","if(c)k=made(n);"),"Both conditions must initialize member 'k'");
refuse(constructor("made k;","if(c)return;k=made(n);"),"Initialization after return. All code paths must initialize the members");
refuse(constructor("made k;","note(\"\"+k.v);k=made(n);"),"The member 'k' is accessed before the initialization");
refuse(constructor("made k;",""),"No default constructor for object of type 'made'.");
refuse(constructor("fixed k;","if(c)k=fixed(n);else for(int i=0;i<n;++i)k=fixed(i);"),"Can't initialize the members in loops");
refuse(constructor("fixed k;","k+=1;k=fixed(n);"),"The member 'k' is accessed before the initialization");
// Also when it is only one path that uses it, whichever it is.
refuse(constructor("fixed k;int j;","if(c)j=k.v;k=fixed(n);"),"The member 'k' is accessed before the initialization");
refuse(constructor("fixed k;int j;","if(c)j=k.v;else j=2;k=fixed(n);"),"The member 'k' is accessed before the initialization");
refuse(constructor("fixed k;int j;","if(c)j=2;else j=k.v;k=fixed(n);"),"The member 'k' is accessed before the initialization");
// An assignment that is only evaluated in some cases does not make it.
const std::string deleted="An object of class 'fixed' cannot be assigned by value: the opAssign of the class is deleted"+give_assignment("fixed");
for(const std::string code:{"j=c?(k=$(n)).v:0;","j=c?0:(k=$(n)).v;","j=c&&(k=$(n)).v==3?1:2;","j=c||(k=$(n)).v==3?1:2;","c?(k=$(n)).v:0;"}){
refuse(constructor("fixed k;int j;",with_name(code,"fixed")),deleted);
refuse(constructor("made k;int j;",with_name(code,"made")),"No default constructor for object of type 'made'.");
}
refuse(constructor("fixed k;int j;","j=c&&give(k,n).v==4?1:2;"),deleted);
}

TEST_CASE("a member that is declared with a value gets it right after the constructor of the base class")
{
// With a call of super() in the body it got the value before the base class was there, so that a value that reads the base class read nothing.
SUBCASE("calls of super"){
check_members({
{":own int k=v;","super(n);","k","3","3",true},
{":own string k=\"d\"+v;","super(n);k+=v;","k","d33","d33",true},
{":own string k=\"d\"+get();","super(n);","k","d3","d3",true},
{":own string k=\"d\"+v;","if(c){super(n);k+=\"a\";}else{string i=text(n);super(number_in(i)+1);k+=\"b\";}","k","d3a","d4b",true},
{":own string k=\"d\"+v;","if(c)super(n);else if(n==3)super(5);else super(6);k=k+1;","k","d31","d51",true},
{":own string k=sid(text(v));int j;","string a=text(7);{string b=text(8);super(number_in(b)-number_in(a));}j=number_in(a);","number_in(k)+j*10","71","71",true},
{":own string k=\"d\"+v;","int i=n;super(two(i,id(i)+1));k+=i;","k","d343","d343",true},
{":own string k=\"d\"+v;","try{super(n);}catch{}k+=\"a\";","k","d3a","d3a",true},
{":own own@ k=this;array<int> j={v,2};","super(n);","k.v+j[0]*10","33","33",true},
// A member without a value is there before.
{":own int k;string j;array<int> l;","k=n;j=\"a\";l={k};super(8);k+=1;","j+k+v+l[0]","a483","a483",true},
{":own int k;","this.k=n;super(k);","k+v*10","33","33",true},
});
}
SUBCASE("uses before the call"){
const std::string message="The member 'k' is used before the call to super(), but only gets the value it is declared with after that call";
const auto constructor=[](const std::string& members,const std::string& code){return std::string(member_types)+"class box:own{"+members+"box(int n,bool c){"+code+"}}void main(){}";};
for(const std::string member:{"int k=2;","string k=\"d\";","own k=own(2);","array<int> k={1};","own@ k=own(2);"}){
const std::string use=member.starts_with("own@")?"@k=null;":member.starts_with("array")?"k={2};":member.starts_with("own")?"k=own(n);":"k=n;";
refuse(constructor(member,use+"super(n);"),message);
refuse(constructor(member,"this."+(use[0]=='@'?"k.v=1;":use)+"super(n);"),message);
refuse(constructor(member,"if(c){"+use+"super(n);}else super(4);"),message);
refuse(constructor(member,"if(c)super(4);else{"+use+"super(n);}"),message);
}
refuse(constructor("int k=2;","super(k);"),message);
refuse(constructor("int k=2;","k+=1;super(n);"),message);
refuse(constructor("int k=2;int j;","j=k;super(n);"),message);
refuse(constructor("fixed k=fixed(2);int j;","j=k.v;super(n);"),message);
// It stays that one of the base class cannot be used before either.
refuse(constructor("int k;","k=v;super(n);"),"The member 'v' is accessed before the initialization");
refuse(constructor("string k=\"d\"+v;","if(c){super(2);k=\"a\";}else{for(int i=0;i<2;++i)k+=\"x\";super(3);}"),message);
}
SUBCASE("the whole order"){
// The constructor of the base class calls a method that uses a member without a value.
const std::string classes=R"(
class part{string n;part(){n="default";note("+default");}part(const string&in s){n=s;note("+"+n);}~part(){note("-"+n);}part& opAssign(const part&in o){note(n+"="+o.n);n=o.n;return this;}}
class base{part b=part("b");base(){note("base");look();}base(int n){note("base"+n);look();}void look(){}}
class box:base{
part k;part l=part("l "+b.n);
box(){note("body");k=part("k");}
box(int n){note("before");k=part("k");super(n);note("after");}
void look(){note(k.n);}
}
)";
// What the constructor assigns is made, copied into the member and destroyed. The members go in the reverse order of their declaration.
expect(classes+"void main(){{box b;note(\"made\");}note(\"end\");}","+default +b base default +l b body +k default=k -k made -l b -k -b end");
expect(classes+"void main(){{box b(1);note(\"made\");}note(\"end\");}","+default before +k default=k -k +b base1 k +l b after made -l b -k -b end");
}
}

TEST_CASE("a call to super() is a statement of its own")
{
// The members got their values in the middle of the expression, with variables that the rest of it had in use: p+get(super(1)) was 83 in place of
// 10, and with strings it read memory that was free. In the value that a member is declared with, the compiler did not end.
const auto constructor=[](const std::string& members,const std::string& code){return "funcdef void done();class base{int v;base(int n){v=n;}}int get(int n=0){return n+7;}int two(int a,int b){return a*10+b;}\nclass box:base{"+members+"\nbox(int n,bool c){"+code+"}}void main(){}";};
SUBCASE("a part of another one"){
const std::string message=": The call to super() must be a statement of its own, not a part of another one";
for(const std::string code:{"int l=n+get(super(1));","k=get(super(1));","get(super(1));","get(n:super(1));","two(super(1),2);","two(2,super(1));","super(1)+1;","-super(1);","if(get(super(1))==7)k=1;","c?super(1):super(2);","c&&get(super(1))==7;","(c?get(super(1)):2);","int(super(1));","array<int> l={get(super(1))};","done@ f=super(1);","(get((super(1))));","super(1).v;","super(1)[0];","int l=super(1);"}){
CAPTURE(code);
const std::string errors=errors_of(constructor("int k=5;",code));
CAPTURE(errors);
CHECK(errors.contains("3"+message));
// Not that the call is missing as well, or that a member is used before it.
CHECK(!errors.contains("Base class doesn't have default constructor"));
CHECK(!errors.contains("before"));
}
CHECK(errors_of(constructor("int k=5;","get(super(1));k=1;"))=="3"+message);
CHECK(errors_of(constructor("int k=get(super(1));","")).ends_with("2"+message));
CHECK(errors_of(constructor("int k=get(super(1));","super(n);"))=="2"+message);
}
SUBCASE("a statement"){
check_members({
{":own int k=v*2;","(super(n));","k","6","6",true},
{":own int k=v*2;","{{(((super(n))));}}","k","6","6",true},
// The variables of the constructor, also of blocks that have ended, and what the arguments need are not touched by the values.
{":own string k=text(v)+1;string j;","string a=text(7);{string b=text(8);int i=n;a+=b+i;super(i);a+=b+i;}string e=text(9)+2;j=a+e;","say(k==text(3)+1&&j==text(7)+text(8)+3+text(8)+3+text(9)+2)","T","T",true},
{":own string k=text(v)+text(v+1);int j=two(v,v+1);string l;","int i=two(n,1)+n;string a=text(i-30)+text(2);super(number_in(text(i-31)));l=a+i;","say(k==text(3)+text(4)&&l==text(4)+text(2)+34)+j","T34","T34",true},
{":own string k=text(v)+v;string l;","for(int i=0;i<2;++i)l+=text(i)+i;if(c){string a=text(5)+6;super(n);l+=a;}else{own a(n);super(a.v+1);l+=text(a.v)+a.v;}int i=7;l+=i;","say(k==text(v)+v&&l==text(0)+0+text(1)+1+(v==3?text(5)+6:text(3)+3)+7)+v","T3","T4",true},
});
}
SUBCASE("a call with an error"){
// Only the error, and not that a member is used before the call, which comes from the value of another one.
CHECK(errors_of(constructor("int a=1;int b=a+1;","super(missing);"))=="3: No matching symbol 'missing'");
CHECK(errors_of(constructor("int a=1;int b=a+1;","super(missing);a=2;"))=="3: No matching symbol 'missing'");
CHECK(errors_of(constructor("int a=1;int b=a+1;","if(c)super(missing);else super(1);"))=="3: No matching symbol 'missing'");
CHECK(errors_of(constructor("int a=1;int b=a+1;","super(1,2);")).starts_with("3: No matching signatures to 'box::super(const int, const int)'\n"));
CHECK(!errors_of(constructor("int a=1;int b=a+1;","super(1,2);")).contains("before"));
}
SUBCASE("an error in the value of a member"){
// Once, however often the constructor calls super().
CHECK(errors_of(constructor("int a=missing;","super(1);"))=="2: No matching symbol 'missing'");
CHECK(errors_of(constructor("int a=missing;","if(c)super(1);else if(n==1)super(2);else super(3);"))=="2: No matching symbol 'missing'");
CHECK(errors_of(constructor("int a=missing;int b=absent;","if(c)super(1);else super(2);"))=="2: No matching symbol 'missing'\n2: No matching symbol 'absent'");
}
SUBCASE("a method of that name"){
// It was taken for the constructor of the base class, which then ran on an object of another class.
expect(R"(
class other{void super(){note("other");}void super(int n){note("other"+n);}}
class base{base(){note("base");}base(int n){note("base"+n);}}
class box:base{int k=5;other o;box(){o.super(1);note(""+k);}box(int n){o.super();super(n);o.super(3);note(""+k);}}
class plain{int k=5;other o;plain(){o.super(4);note(""+k);}}
void main(){box a,b(2);plain p;}
)","base other1 5 other base2 other3 5 other4 5");
}
}

TEST_CASE("a constructor cannot return before its call to super()")
{
// The object had neither the members of the base class nor the values that its own are declared with, and the first use of one of them threw.
const auto constructor=[](const std::string& code,const std::string& members="string k=\"k\";"){return "funcdef int call(int n);class base{string v;base(int n){v=n;note(\"base\"+n);}base(){v=\"none\";note(\"base\");}}class box:base{"+members+"box(int n,bool c){\n"+code+"}}";};
const std::string message=": The constructor cannot return before the call to super(), which makes the members of the base class";
SUBCASE("refused"){
for(const std::string code:{"int a=n;\nif(c)return;\nsuper(n);","int a=n;\nif(c){return;}\nsuper(n);","while(c)\nreturn;\nsuper(n);","try{\nreturn;}catch{}\nsuper(n);","try{throw(\"\");}catch{\nreturn;}\nsuper(n);","switch(n){\ncase 1:return;}\nsuper(n);","for(;;){if(c)\nreturn;break;}super(n);","if(c){if(n==1)\nreturn;super(1);}else super(2);","if(c){super(1);return;}else{if(n==1)\nreturn;super(2);return;}","{{if(c)\nreturn;}}super(n);","if(c)\nreturn;super(n);return;"}){
CAPTURE(code);
CHECK(errors_of(constructor(code))=="3"+message);
CHECK(errors_of(constructor(code,"int j;"))=="3"+message);
}
CHECK(errors_of(constructor("if(n==1)return;\nif(n==2)return;\nsuper(n);"))=="2"+message+"\n3"+message);
CHECK(errors_of(constructor("return;\nsuper(n);"))=="3: Unreachable code\n2"+message);
// One path that returns and one that calls super() is refused by the rule that both call it or neither.
CHECK(errors_of(constructor("if(c){\nreturn;}else{super(n);}")).contains("Both conditions must call constructor"));
CHECK(errors_of(constructor("if(c)super(n);"))=="2: Both conditions must call constructor");
}
SUBCASE("allowed"){
// A return behind the call, in a function that the constructor has in it, and in a constructor without a call of its own.
expect(R"(
funcdef int call(int n);
class base{string v;base(int n){v=n;note("base"+n);}base(){v="none";note("base");}}
class after:base{string k="k";after(int n){super(n);if(n==1)return;k="l";for(int i=0;i<3;++i)if(i==n)return;k="m";return;}}
class paths:base{string k="k";paths(int n){if(n==0){super(5);return;}else if(n==1){super(6);if(n==1)return;k="l";}else{super(7);k="m";return;}}}
class inner:base{string k="k";inner(int n){if(n==0){super(5);if(k=="k")return;k="l";}else super(6);k="m";}}
class with_function:base{string k="k";call@ f;with_function(int n){@f=function(a){if(a==1)return 2;return 3;};int i=f(n);super(i);k+=i;}}
class caught:base{string k="k";caught(int n){try{super(n);if(n==1)return;throw("x");}catch{k="l";return;}k="m";}}
class own_call:base{string k="k";own_call(int n){if(n==0)return;k="l";while(n==1)return;k="m";}}
class plain{string k="k";plain(int n){if(n==0)return;k="l";}}
class top:own_call{string t="t";top(int n){super(n);if(n==0)return;t="u";}}
void main(){
for(int n=0;n<3;++n){
after a(n);note(a.v+a.k);
paths b(n);note(b.v+b.k);
inner c(n);note(c.v+c.k);
with_function d(n);note(d.v+d.k);
caught e(n);note(e.v+e.k);
own_call f(n);note(f.v+f.k);
plain g(n);note(g.k);
top h(n);note(h.v+h.k+h.t);
}
}
)","base0 0l base5 5k base5 5k base3 3k3 base0 0l base nonek k base nonekt "
"base1 1k base6 6k base6 6m base2 2k2 base1 1k base nonel l base nonelu "
"base2 2l base7 7m base6 6m base3 3k3 base2 2l base nonem l base nonemu");
}
}

TEST_CASE("the constructors that the engine calls for a copy make the members in the same order")
{
expect(R"(
shared class own{int v=1;string s="d";own(){}own(int n){v=n;s+=n;}}
class box:own{
string k="b"+s;array<own> l={own(v)};string j;
box(){}box(int n){super(n);k+="!";}
box(const box&in o){super(o.v);k+="c"+o.k;j+="j";l.insert_last(o.l[0]);}
}
class plain{string k="d";own o=own(4);plain(){k="e";o.v=5;}plain(int n){if(n==0)return;k=k+n;o=own(n);}}
void take(box b){note(b.k+b.l.length()+b.j);}
void main(){
box a(3);note(a.k+a.l[0].v);
take(a);
array<box> l={a};note(l[0].k);
dictionary d;d["a"]=a;note(cast<box>(d["a"]).k);
plain p,q(0),r(7);plain s=p;array<plain> m(2);m[1]=r;
note(p.k+p.o.v+" "+q.k+q.o.s+" "+r.k+r.o.s+" "+s.k+s.o.v+" "+m[0].k+m[1].k+m[1].o.s);
}
)","bd3!3 bd3cbd3!2j bd3cbd3! bd3cbd3! e5 dd4 d7d7 e5 ed7d7");
}

namespace {
// Objects of a script that are made and destroyed, and a point in the script where something happens.
struct Lives{
std::vector<int> times_destroyed;
int point=0;
int end_at=0;
enum class End{none,exception,abort,suspend} end=End::none;
} the_lives;
int born(){the_lives.times_destroyed.push_back(0);return static_cast<int>(the_lives.times_destroyed.size())-1;}
void died(int id){++the_lives.times_destroyed.at(static_cast<std::size_t>(id));}
void point()
{
if(++the_lives.point!=the_lives.end_at&&the_lives.end!=Lives::End::suspend)return;
asIScriptContext* const context=asGetActiveContext();
if(the_lives.end==Lives::End::exception)context->SetException("here");
if(the_lives.end==Lives::End::abort)context->Abort();
if(the_lives.end==Lives::End::suspend)context->Suspend();
}
}

TEST_CASE("every object that a constructor makes is destroyed once, wherever it ends")
{
const std::string source=std::string(prelude)+R"(
class thing{int id;int v=1;thing(){id=born();point();}thing(int n){id=born();point();v=n;point();}thing(const thing&in o){id=born();point();v=o.v;}~thing(){died(id);}thing& opAssign(const thing&in o){point();v=o.v;return this;}}
class made{int id;int v;made(int n){id=born();point();v=n;}~made(){died(id);}}
class fixed{int id;int v=1;fixed(){id=born();point();}fixed(int n){id=born();point();v=n;}~fixed(){died(id);}fixed& opAssign(const fixed&in)delete;}
class ring{ring@ me;thing t;ring(){@me=this;point();t=thing(2);}}
thing given(int n){point();return thing(n);}
int get(const thing&in o){point();return o.v;}
class base{thing b=thing(1);ring r;base(){point();}base(int n){b=thing(n);point();}}
class box:base{
thing c;string s=text(b.v);thing d=given(2);array<thing> l={thing(3),thing(b.v)};thing@ h=thing(4);dictionary e={{"a",thing(5)}};made m;fixed f=fixed(6);int i=get(thing(7));
box(int n){
thing local(8);
c=thing(9);
if(n==1)super(given(10).v);
else{thing other(11);point();super(get(other));}
m=made(12);f=fixed(13);
try{d=given(14);l={thing(15),d,thing(16)};if(n==2)fail();}catch{d.v+=1;point();}
c=d=given(17);
if(n==2)return;
@h=thing(18);l[0]=c;
string t=s;s="";s=t;
}
}
void fail(){thing a(19);throw("fail");}
void main(){
for(int n=0;n<3;++n){
try{box b(n);note(""+b.b.v+","+b.c.v+","+b.d.v+","+b.l.length()+","+b.h.v+","+b.m.v+","+b.f.v+","+b.i+","+(b.s==text(b.b.v)?4:5));}
catch{note(exception_info());}
}
}
)";
const auto once=[](asIScriptModule* module,Lives::End end,int at){
the_lives={};
the_lives.end=end;
the_lives.end_at=at;
REQUIRE(module->ResetGlobalVars()>=0);
asIScriptEngine* const engine=module->GetEngine();
asIScriptContext* const context=engine->CreateContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void main()"))>=0);
int result=asEXECUTION_SUSPENDED;
while(result==asEXECUTION_SUSPENDED)result=context->Execute();
CHECK(result==(end==Lives::End::abort?asEXECUTION_ABORTED:asEXECUTION_FINISHED));
const std::string notes(static_cast<const zodiac::String*>(module->GetAddressOfGlobalVar(static_cast<asUINT>(module->GetGlobalVarIndexByName("g_notes"))))->bytes());
context->Release();
engine->GarbageCollect(asGC_FULL_CYCLE);
asUINT left=0;
engine->GetGCStatistics(&left);
CHECK(left==0);
CHECK(std::ranges::count(the_lives.times_destroyed,1)==static_cast<std::ptrdiff_t>(the_lives.times_destroyed.size()));
return notes;
};
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("int born()",asFUNCTION(born),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void died(int)",asFUNCTION(died),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void point()",asFUNCTION(point),asCALL_CDECL)>=0);
for(asIScriptModule* module:zodiac_test::compile_in_every_form(fixture.engine,fixture.messages,source)){
CAPTURE(std::string(module->GetName()));
const std::string notes=once(module,Lives::End::none,0);
CHECK(notes=="11,17,17,3,18,12,13,7,4 10,17,17,3,18,12,13,7,4 11,17,17,3,4,12,13,7,4");
const int points=the_lives.point;
CHECK(points>100);
CHECK(once(module,Lives::End::suspend,0)==notes);
int ended=0;
for(int at=1;at<=points;++at){
CAPTURE(at);
ended+=once(module,Lives::End::exception,at).contains("here");
once(module,Lives::End::abort,at);
}
// The others are within the try block of the constructor.
CHECK(ended>points/2);
}
}

namespace {
// What the functions below return. They take an object of any type, which the caller has to destroy after them.
struct Sink{
int number=0;
Sink* self=this;
int taken=0;
};
Sink the_sink;
int string_type=0;
void take(Sink& sink,const void* any,int type){sink.taken+=type==string_type?static_cast<int>(static_cast<const zodiac::String*>(any)->bytes().size()):-1;}
void register_sink(asIScriptEngine* engine)
{
the_sink=Sink{};
the_sink.self=&the_sink;
string_type=engine->GetTypeInfoByName("string")->GetTypeId();
constexpr Sink& (*object)(Sink*,const void*,int)=[](Sink* sink,const void* any,int type)->Sink&{take(*sink,any,type);return *sink;};
constexpr int& (*number)(Sink*,const void*,int)=[](Sink* sink,const void* any,int type)->int&{take(*sink,any,type);return sink->number;};
constexpr Sink*& (*reference)(Sink*,const void*,int)=[](Sink* sink,const void* any,int type)->Sink*&{take(*sink,any,type);return sink->self;};
constexpr Sink* (*handle)(Sink*,const void*,int)=[](Sink* sink,const void* any,int type)->Sink*{take(*sink,any,type);return sink;};
constexpr double (*fraction)(Sink*,const void*,int)=[](Sink* sink,const void* any,int type)->double{take(*sink,any,type);return 2.5;};
constexpr const zodiac::String& (*same)(const void*,int)=[](const void* any,int)->const zodiac::String&{return *static_cast<const zodiac::String*>(any);};
constexpr const zodiac::String& (*last)(int,const void*,int,const zodiac::String&)=[](int,const void*,int,const zodiac::String& text)->const zodiac::String&{return text;};
REQUIRE(engine->RegisterObjectType("sink",0,asOBJ_REF|asOBJ_NOCOUNT)>=0);
REQUIRE(engine->RegisterObjectProperty("sink","int number",asOFFSET(Sink,number))>=0);
REQUIRE(engine->RegisterObjectProperty("sink","int taken",asOFFSET(Sink,taken))>=0);
REQUIRE(engine->RegisterObjectMethod("sink","sink &object(const ?&in)",asFUNCTION(object),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("sink","sink &opShl(const ?&in)",asFUNCTION(object),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("sink","int &number_of(const ?&in)",asFUNCTION(number),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("sink","int &opIndex(const ?&in)",asFUNCTION(number),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("sink","sink@ &reference(const ?&in)",asFUNCTION(reference),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("sink","sink@ handle(const ?&in)",asFUNCTION(handle),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("sink","double fraction(const ?&in)",asFUNCTION(fraction),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("sink","sink &every(const ?&in ...)",asFUNCTION(+[](asIScriptGeneric* call){
Sink* const sink=static_cast<Sink*>(call->GetObject());
for(int n=0;n<call->GetArgCount();++n)take(*sink,call->GetArgAddress(static_cast<asUINT>(n)),call->GetArgTypeId(static_cast<asUINT>(n)));
call->SetReturnAddress(sink);
}),asCALL_GENERIC)>=0);
REQUIRE(engine->RegisterGlobalFunction("const string &same(const ?&in)",asFUNCTION(same),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("const string &last(int,const ?&in,const string &in)",asFUNCTION(last),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalProperty("sink the_sink",&the_sink)>=0);
}
}

TEST_CASE("a function that returns a reference can take an object that the call makes for a parameter of any type")
{
// The object was destroyed before the reference was read, from the register that the call of the destructor uses too: a crash.
SUBCASE("a dictionary's values"){
expect(R"(
class own{int v=1;own(){}own(int n){v=n;}}
string of(const dictionary_value&in a){return string(a);}
void main(){
int n=3;
dictionary d;
d["a"]=d["b"]=d["c"]="x"+n;
note(string(d["a"])+string(d["b"])+string(d["c"]));
dictionary_value i,j;
i=j=text(n);
note(number_in(string(i))+","+number_in(string(j)));
note(string(j="y"+n)+string(j));
note(yes()?string(j="z"+n):"no");
note(of(d["b"]=text(4))==text(4)?"same":"other");
i=(j="v"+n);
note(string(i));
i=j=own(n);
note(""+cast<own>(i).v);
@i=@j=own(n+1);
note(""+cast<own>(i).v);
i=j=array<int>(n);
note(""+cast<array<int>>(i).length());
i=j=n+0.5;
note(""+double(i));
array<dictionary_value> a(2);
a[0]=a[1]="w"+n;
note(string(a[0]));
}
)","x3x3x3 3,3 y3y3 z3 same v3 3 4 3 3.5 w3");
}
SUBCASE("functions of the application"){
expect(R"(
void main(){
string s="ab";
int n=3;
the_sink.taken=0;
note(""+the_sink.object(s+n).taken);
the_sink.object(s+n).object(s+n+n).object(n).number=5;
note(the_sink.taken+","+the_sink.number);
note(""+(the_sink<<s+n<<n+s).taken);
the_sink.number_of(s+n)=7;
note(""+(the_sink.number_of(s+n)+the_sink[s+n]));
the_sink[n+s]+=1;
note(""+the_sink.number);
note(""+the_sink.reference(s+n).number);
sink@ other=the_sink.reference(s+n);
note(""+other.handle(s+n).number);
note(""+the_sink.fraction(s+n));
note(""+the_sink.every(s+n,s+n+n,n).every(s+n).number);
the_sink.object(s+n);
note(""+the_sink.taken);
}
)","3 9,5 15 14 8 8 8 2.5 8 51",register_sink);
}
SUBCASE("a reference to the object itself"){
expect(R"(
void main(){
string s="ab";
note(same(s+1));
note(same(s+1)+same(s+2)+same(same(s+3)+"c"));
note(last(1,s+4,s+5)+last(2,s+6,s));
string kept=same(text(5));
note(""+number_in(kept));
}
)","ab1 ab1ab2ab3c ab5ab 5",register_sink);
}
}

TEST_CASE("the value that a member is declared with does not see the local variables of a constructor")
{
// One with the name of a global variable or a member was taken instead, before it had a value: what the memory happened to hold.
check_members({
{"int x=1;int k=x;","int x=7;","k","1","1"},
{"int x=1;int k=x+n_of();int n_of(){return x;}","int x=7;x+=n;","k","2","2"},
{"int k=g_number;","int g_number=7;","k","4","4"},
{"int x=1;int k=x;","int j=0;for(int x=5;x<7;++x)j+=x;","k","1","1"},
{"int x=1;int k=x;","if(c){int x=7;x+=1;}","k","1","1"},
{"string x=\"m\";string k=x+\"1\";","string x=text(n);","k","m1","m1"},
{"own x=own(5);int k=x.v;","own x(9);","k","5","5"},
{"own x=own(5);own@ k=x;","own@ x=own(9);","k.v","5","5"},
{"array<int> x={4,5};array<int> k={x[1],x.length()};","array<int> x={1};","k[0]+k[1]*10","25","25"},
{"int x=1;int k=x;","int k=7;","k","1","1"},
{"int x=1;op@ k=function(a){return a+twice(2);};","int a=7;","k(2)","6","6"},
{":own int x=2;int k=x;","int x=7;super(x);","k*10+v","27","27",true},
});
refuse("class box{int k=y;box(){int y=7;}}void main(){}","No matching symbol 'y'");
}

TEST_CASE("one path of an if can assign a member and the other change it in a loop or conditionally")
{
// The path that assigned it made the member, which the other path could not do for itself in a loop.
SUBCASE("loops, conditions and switches"){
check_members({
{"string k;","if(c)k=\"a\";else for(int i=0;i<3;i++)k+=\"x\";","k","a","xxx"},
{"string k=\"d\";","if(c)k=\"a\";else for(int i=0;i<3;i++)k+=\"x\";","k","a","dxxx"},
{"string k=\"d\";","if(c)for(int i=0;i<3;i++)k+=\"x\";else k=\"a\";","k","dxxx","a"},
{"string k=\"d\";","if(c)k=\"a\";else{int i=0;while(i<n){k+=\"x\";++i;}}","k","a","dxxx"},
{"string k=\"d\";","if(c)k=\"a\";else{int i=0;do{k+=i;++i;}while(i<n);}","k","a","d012"},
{"string k=\"d\";","if(c)k=\"a\";else switch(n){case 3:k+=\"x\";break;default:k+=\"y\";}","k","a","dx"},
{"string k=\"d\";","if(c)k=\"a\";else if(n==3)k+=\"x\";","k","a","dx"},
{"string k=\"d\";","if(c)k=\"a\";else if(n==4)k+=\"x\";","k","a","d"},
{"string k=\"d\";int j;","if(c){k=\"a\";j=0;}else j=n==3&&(k+=\"x\")==\"dx\"?1:2;","k+j","a0","dx1"},
{"string k=\"d\";int j;","if(c){k=\"a\";j=0;}else j=n==4&&(k=\"x\")==\"x\"?1:2;","k+j","a0","d2"},
{"string k=\"d\";string j;","if(c){k=\"a\";j=k;}else j=n==3?(k=\"b\"):\"e\";","k+j","aa","bb"},
{"string k=\"d\";","if(c)k=\"a\";else{for(int i=0;i<n;++i)k+=\"x\";k=k+\"y\";k=k+\"z\";}k+=\"!\";","k","a!","dxxxyz!"},
{"string k=\"d\";","if(c)k=\"a\";else{string before=k;for(int i=0;i<n;++i)k+=before;}","k","a","dddd"},
{"string k=\"d\";","if(c)k=\"a\";else{string before=k;k+=before+1;}","k","a","dd1"},
{"string k=\"d\";","if(c){k=\"a\";return;}else for(int i=0;i<n;++i)k+=\"x\";k+=\"!\";","k","a","dxxx!"},
});
}
SUBCASE("ifs within ifs"){
check_members({
{"string k=\"d\";","if(c)k=\"a\";else if(n==4)k=\"b\";else for(int i=0;i<n;++i)k+=\"x\";","k","a","dxxx"},
{"string k=\"d\";","if(c)k=\"a\";else if(n==3)for(int i=0;i<n;++i)k+=\"x\";else k=\"b\";","k","a","dxxx"},
{"string k=\"d\";","if(c)k=\"a\";else if(n==4)for(int i=0;i<n;++i)k+=\"x\";else k=\"b\";","k","a","b"},
{"string k=\"d\";","if(c)k=\"a\";else{if(n==4)for(int i=0;i<n;++i)k+=\"x\";k+=\"y\";}","k","a","dy"},
{"string k=\"d\";","if(c)k=\"a\";else{if(n==3){if(n==3)k=\"b\";else for(int i=0;i<n;++i)k+=\"x\";}else k=\"e\";}","k","a","b"},
{"string k=\"d\";","if(!c){if(n==4)k=\"b\";else for(int i=0;i<n;++i)k+=\"x\";}else{for(int i=0;i<n;++i)k+=\"y\";k=k+1;}","k","dyyy1","dxxx"},
{"string k=\"d\";string j=\"e\";","if(c){k=\"a\";j=\"b\";}else for(int i=0;i<n;++i){k+=\"x\";j+=k;}","k+j","ab","dxxxedxdxxdxxx"},
{"string k=\"d\";string j=\"e\";","if(c)k=\"a\";else for(int i=0;i<2;++i)k+=\"x\";if(c)for(int i=0;i<2;++i)j+=k;else j=k;","k+j","aeaa","dxxdxx"},
});
}
SUBCASE("the value that the member is declared with"){
check_members({
{"int x=4;string k=text(x)+x;","int x=n;if(c)k=text(x)+x;else{int y=8;string z=text(y);for(int i=0;i<2;++i)k+=z;}","k.length()","64","190"},
{"string k=sid(sid(\"d\")+sid(\"e\"));","string a=text(1);if(c)k=\"a\";else{string b=text(2);string e=text(3);if(n==3)k+=1;if(number_in(a)+number_in(b)+number_in(e)!=6)k=\"wrong\";}","k","a","de1"},
{":own string k=\"d\"+v;","if(c)k=\"a\";else for(int i=0;i<2;++i)k+=\"x\";","k","a","d1xx"},
{":own string k=\"d\";","if(c){super(n);k=\"a\";}else{super(5);for(int i=0;i<2;++i)k+=\"x\";}","k+v","a3","dxx5",true},
{"dictionary_value k=4;","if(c)k=1;else if(n==3&&int(k=7)==7)n=4;","int(k)","1","7"},
{"dictionary_value k=4;","if(c)k=1;else if(n==4&&int(k=7)==7)n=3;","int(k)","1","4"},
});
}
SUBCASE("a path that throws"){
expect(R"(
class box{
string k=text(1);
string j=text(2);
box(int n){if(n==0)k="a";else{string z=text(n);for(int i=0;i<n;++i){k+=z;if(i==1)throw("stop");}}j=k;}
}
void main(){for(int n=0;n<4;++n)try{box b(n);note(""+b.j.length());}catch{note(exception_info());}}
)","1 126 stop stop");
}
}

TEST_CASE("a handle can be set to the object it has, and by the destructor of the object it loses")
{
// The object that the handle had was released before the new one was counted and set: memory that was free, here without a class that the garbage
// collector knows, which would keep the object.
SUBCASE("the same object"){
expect(R"(
final class part{int n;part(int k){n=k;}~part(){note("-"+n);}}
part@ g=part(3);
part@ same(){return g;}
void set(part@ p){@p=p;note(""+p.n);}
class holder{part@ m;}
void main(){
{part@ l=part(1);@l=l;note(""+l.n);}
set(part(2));
@g=g;@g=same();note(""+g.n);
holder h;@h.m=part(6);@h.m=h.m;h=h;note(""+h.m.n);
array<part@> a={part(7)};@a[0]=a[0];a=a;note(""+a[0].n);
}
)","1 -1 2 -2 3 6 7 -7 -6");
}
SUBCASE("a destructor"){
// It sets the handle again, makes the array of the handle move, and no longer finds in the handle the object that is being destroyed.
expect(R"(
class part{
int n;
part(int k){n=k;}
~part(){note("-"+n);if(n==1)@g=part(9);if(n==2)g_list.resize(40);if(n==3)@g_other=g;if(n==4)@g_holder.m=part(8);}
}
class holder{part@ m;}
part@ g;part@ g_other;array<part@> g_list(1);holder g_holder;
void give(part@&out p){@p=part(5);}
void main(){
@g=part(1);@g=part(5);note(""+g.n);
@g=part(1);give(g);note(""+g.n);
@g_list[0]=part(2);@g_list[0]=part(6);note(g_list[0].n+","+g_list.length());
@g=part(3);@g=null;note(g_other is null?"null":"kept");
@g_holder.m=part(4);holder i;@i.m=part(7);g_holder=i;note(""+g_holder.m.n);
}
)","-1 -5 9 -9 -1 -5 9 -2 6,40 -9 -3 null -4 8");
}
SUBCASE("function handles"){
expect(R"(
funcdef void show();
class part{int n;part(int k){n=k;}void look(){note(""+n);}}
class holder{show@ m;}
void main(){
show@ f=show(part(1).look);@f=f;f();
holder h;@h.m=f;@f=null;@h.m=h.m;h=h;h.m();
}
)","1 1");
}
SUBCASE("a module that ends"){
// The destructor copies and sets the global handle that is being cleared, which is null by then. An object that the handle still has counts twice.
ScriptFixture fixture;
the_lives={};
REQUIRE(fixture.engine->RegisterGlobalFunction("int born()",asFUNCTION(born),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void died(int)",asFUNCTION(died),asCALL_CDECL)>=0);
asIScriptModule* const module=fixture.engine->GetModule("source",asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection("source","class part{int id;part(){id=born();}~part(){died(id);if(g !is null)died(id);@g_other=g;}}part@ g_other;part@ g=part();")>=0);
REQUIRE(module->Build()>=0);
module->Discard();
fixture.engine->GarbageCollect(asGC_FULL_CYCLE);
CHECK(the_lives.times_destroyed==std::vector<int>{1});
}
}

TEST_CASE("what a handle assignment gives lives while it is used, also when a destructor sets the handle again")
{
// The destructor of the object that the handle had sets the handle again. That was the only one to the new object, which the expression went on to use.
const std::string head=R"(
int g_alive=0;
bool g_again=false;
final class part{
int n;string name;
part(int k){n=k;name=text(k);++g_alive;}
~part(){--g_alive;n=-1;name="gone";if(g_again){g_again=false;set_all();}}
int add(int k){return n+k;}
part@ self(){return this;}
int opIndex(int k){return n+k;}
}
final class holder{part@ m;part@ kept;part@ v{get{return kept;}set{@kept=value;}}}
part@ g;part@ g_other;holder g_holder;array<part@> g_list(1);array<int> g_numbers={10,11,12,13,14,15,16};
void set_all(){@g=part(9);@g_holder.m=part(9);@g_holder.kept=part(9);@g_list[0]=part(9);}
part@ made(){return part(5);}
int thrown(){return g_numbers[7];}
int set_now(){set_all();return 1;}
void show(part@ p){note(""+number_in(p.name));}
void show_in(const part@&in p){note(""+number_in(p.name));}
void show_object(const part&in p){note(""+number_in(p.name));}
void change(part&inout p){p.n+=1;note(p.n+","+number_in(p.name));}
void among(int a,part@ p,const string&in t,part@ q){note(a+","+number_in(p.name)+","+number_in(t)+","+number_in(q.name));}
)";
struct Use{std::string code,notes;};
const Use uses[]={
{"show((VALUE));","5"},
{"show_in((VALUE));","5"},
{"show_object((VALUE).self());","5"},
{"change((VALUE));","6,5"},
{"among(1,(VALUE),text(2),part(3));","1,5,2,3"},
{"among(1,part(3),text(2),(VALUE));","1,3,2,5"},
{"among(set_now(),(VALUE),text(2),(VALUE));","1,5,2,5"},
{"note(number_in((VALUE).name)+\",\"+(VALUE).add(1));","5,6"},
{"note(\"\"+(VALUE).add(set_now()));","6"},
// A chain of assignments, each of which gives its value to the next one.
{"@g_other=VALUE;show(g_other);","5"},
{"part@ l;@l=@g_other=VALUE;show(l);show(g_other);","5 5"},
{"part@ l=(VALUE);show(l);","5"},
{"array<part@> l={(VALUE),(VALUE)};show(l[0]);show(l[1]);","5 5"},
{"dictionary l;@l[\"a\"]=(VALUE);show(cast<part>(l[\"a\"]));","5"},
// Conditions.
{"if((VALUE).add(0)==5)note(\"yes\");","yes"},
{"int k=0;while((VALUE) !is null&&k<2)++k;note(\"\"+k);","2"},
{"int k=0;do ++k;while((VALUE).add(0)==5&&k<2);note(\"\"+k);","2"},
{"for(int k=0;(VALUE).add(k)<7;++k)note(\"\"+k);","0 1"},
{"show(yes()?(VALUE):part(3));show(no()?part(3):(VALUE));","5 5"},
// With an assignment on both sides the condition took the new object for the place of a handle: a crash, without any destructor.
{"part@ l=yes()?(VALUE):(VALUE);show(l);show(no()?(VALUE):(VALUE));","5 5"},
{"note(\"\"+(yes()&&(VALUE).add(0)==5)+(no()||(VALUE).add(0)==5));","truetrue"},
{"switch((VALUE).add(0)){case 5:note(\"five\");break;default:note(\"other\");}","five"},
// An index, and an object that is indexed.
{"note(g_numbers[(VALUE).add(0)]+\",\"+(VALUE)[2]);","15,7"},
// What a function returns.
{"show(given());show(given_member());note(\"\"+given_number());","5 5 5"},
// An exception between the assignment and its use, or while the value is used.
{"try{among(thrown(),(VALUE),text(2),part(3));}catch{note(\"caught\");}","caught"},
{"try{among(1,(VALUE),text(thrown()),(VALUE));}catch{note(\"caught\");}","caught"},
{"try{note(\"\"+(VALUE).add(thrown()));}catch{note(\"caught\");}","caught"},
{"try{part@ l=(VALUE).self().self();l.name+=text(l.n+thrown());}catch{note(\"caught\");}","caught"},
{"part@ none;try{(VALUE).self().name=none.name;}catch{note(\"caught\");}","caught"},
};
const auto with=[](std::string text,const std::string& name,const std::string& value){
for(std::size_t at;(at=text.find(name))!=std::string::npos;)text.replace(at,name.size(),value);
return text;
};
for(const std::string place:{"g","g_holder.m","g_list[0]"})for(const std::string right:{"part(5)","made()","(part(5))","@g_other=part(5)"}){
const std::string value="@"+place+"="+right;
std::string body=head+"part@ given(){return (VALUE);}part@ given_member(){return (VALUE).self();}int given_number(){string t=text(1);return (VALUE).n;}\nvoid main(){set_all();\n";
std::string notes;
for(const Use& use:uses){
body+="g_again=true;{"+use.code+"}\n";
notes+=use.notes+" ";
}
// Every object is destroyed once.
body+="g_again=false;set_all();@g_other=null;note(\"alive \"+g_alive);}";
expect(with(body,"VALUE",value),notes+"alive 4");
}
// Assigning a virtual property gives no value.
expect(head+"void main(){set_all();g_again=true;@g_holder.v=part(5);show(g_holder.v);g_again=true;@g_holder.v=@g=part(5);show(g_holder.v);show(g);"
"g_again=true;try{@g_list[thrown()]=@g=part(5);}catch{note(\"caught\");}show(g);set_all();note(\"alive \"+g_alive);}","9 5 9 caught 9 alive 4");
// The object was there before, and the destructor takes away every other handle to it. A local variable keeps it.
for(const std::string right:{"g_other","g_holder.m","g_holder.v","g_list[0]","cast<part>(g_other)","(yes()?g_other:g_holder.m)","l"}){
const std::string script=R"(
bool g_again=false;
final class part{string name;part(int k){name=text(k);}~part(){name="gone";if(g_again){g_again=false;@g=part(9);clear();}}part@ self(){return this;}}
final class holder{part@ m;part@ v{get{return m;}}}
part@ g;part@ g_other;holder g_holder;array<part@> g_list;
void clear(){@g_other=null;@g_holder.m=null;g_list.resize(0);}
void start(){g_again=false;@g=part(1);@g_other=@g_holder.m=part(5);g_list={g_other};g_again=true;}
void show(part@ p){note(""+number_in(p.name));}
void main(){
part@ l=part(5);part@ k;
start();show((VALUE));
start();note(""+number_in((VALUE).name));
start();note(""+number_in((VALUE).self().name));
start();@k=VALUE;show(k);
start();VALUE;show(g);
}
)";
expect(with(script,"VALUE","@g="+right),"5 5 5 5 9");
}
}

TEST_CASE("a destructor can take away the objects of a copy while it is made")
{
// The rest of the copy read or wrote memory that was free. Part 1 is the one whose destructor takes the object away, and part 2 goes with it.
const std::string part="final class part{int n;part(int k){n=k;}~part(){note(\"-\"+n);if(n==1)away();}}\n";
const std::string pair=part+"final class pair{part@ a;part@ b;pair(){}pair(int k,int l){@a=part(k);@b=part(l);}}\n";
const std::string handle="pair@ g;void away(){@g=null;}\n";
const std::string list="array<pair> g(1);void away(){g.resize(0);}\n";
SUBCASE("a variable"){
expect(pair+handle+"void main(){@g=pair(1,2);pair i(3,4);g=i;note(\"\"+(g is null)+i.a.n+i.b.n);}","-1 -2 true34 -4 -3");
expect(pair+handle+"void main(){@g=pair(3,4);pair i(1,2);i=g;note(\"\"+(g is null)+i.a.n+i.b.n);}","-1 -2 true34 -4 -3");
expect(pair+"class holder{pair@ m;}holder g;void away(){@g.m=null;}\nvoid main(){@g.m=pair(1,2);pair i(3,4);g.m=i;note(\"\"+(g.m is null)+i.b.n);}","-1 -2 true4 -4 -3");
}
SUBCASE("an element"){
expect(pair+list+"void main(){g[0]=pair(1,2);pair i(3,4);note(\"set\");g[0]=i;note(g.length()+\",\"+i.b.n);}","set -1 -2 0,4 -4 -3");
expect(pair+list+"void main(){g[0]=pair(3,4);pair i(1,2);note(\"set\");i=g[0];note(g.length()+\",\"+i.b.n);}","set -1 -2 0,4 -4 -3");
expect(pair+list+"void main(){g[0]=pair(1,2);array<pair> i(1);i[0]=pair(3,4);note(\"set\");g=i;note(g.length()+\",\"+i[0].b.n);}","set -1 -2 0,4 -4 -3");
}
SUBCASE("a part of the object"){
// What is destroyed is in a base class, in an object that is a member, in a container, or goes in the opAssign of a member.
expect(pair+"class outer{pair m;part@ b;}outer@ g;void away(){@g=null;}\n"
"void main(){@g=outer();@g.m.a=part(1);@g.b=part(2);outer i;@i.m.a=part(3);@i.b=part(4);g=i;note(\"\"+i.m.a.n+i.b.n);}","-1 -2 34 -4 -3");
expect(part+"class base{part@ a;}final class derived:base{part@ b;}derived@ g;void away(){@g=null;}\n"
"void main(){@g=derived();@g.a=part(1);@g.b=part(2);derived i;@i.a=part(3);@i.b=part(4);g=i;note(\"\"+i.a.n+i.b.n);}","-1 -2 34 -4 -3");
expect(part+"class outer{array<part@> a(1);part@ b;}outer@ g;void away(){@g=null;}\n"
"void main(){@g=outer();@g.a[0]=part(1);@g.b=part(2);outer i;@i.a[0]=part(3);@i.b=part(4);g=i;note(\"\"+i.a[0].n+i.b.n);}","-1 -2 34 -4 -3");
expect(part+"class given{given& opAssign(const given&in o){away();return this;}}class outer{given a;part@ b;}outer@ g;void away(){@g=null;}\n"
"void main(){@g=outer();@g.b=part(2);outer i;@i.b=part(4);g=i;note(\"\"+i.b.n);}","-2 4 -4");
// The opAssign that a member has from its base class.
expect(part+"class base{base& opAssign(const base&in o){away();return this;}}final class derived:base{string t=\"text long enough for the heap\";}\n"
"final class outer{derived a;part@ b;}outer@ g;void away(){@g=null;}\n"
"void main(){@g=outer();@g.b=part(2);outer i;@i.b=part(4);g=i;note(\"\"+i.b.n);}","-2 4 -4");
// Every other way in which a member can hold part 1: a handle to an object that isn't of a script class, an array of objects with a handle, an array
// of arrays, and a type of the engine that isn't a template.
struct Holder{std::string member,fill;};
for(const Holder& holder:{
Holder{"array<part@>@ a;","@g.a=array<part@>={part(1)};"},
Holder{"array<with> a(1);","@g.a[0].p=part(1);"},
Holder{"array<array<part@>> a(1);","g.a[0].insert_last(part(1));"},
Holder{"dictionary a;","@g.a[\"x\"]=part(1);"},
}){
CAPTURE(holder.member);
expect(part+"final class with{part@ p;}final class outer{"+holder.member+"part@ b;}outer@ g;void away(){@g=null;}\n"
"void main(){@g=outer();"+holder.fill+"@g.b=part(2);outer i;@i.b=part(4);g=i;note(\"\"+i.b.n);}","-1 -2 4 -4");
}
}
SUBCASE("the value of the assignment"){
// There is no object that it could refer to.
for(const std::string use:{"note(\"\"+(g=i).b.n);","pair j=g=i;","pair j(g=i);","i=(g=i);","(g=i)=i;","take(g=i);","array<pair> j={g=i};",
"array<pair> j;j.insert_last(g=i);","array<pair> j(2,g=i);","array<pair> j(1);j.find_by_ref(g=i);",
// A parameter of any type, where the engine lets the null reference through to the dictionary.
"dictionary j;j[\"a\"]=(g=i);","dictionary j;j.set(\"a\",g=i);","dictionary j;j.set_sorted(\"a\",g=i);","dictionary j={{\"a\",g=i}};","dictionary_value j=g=i;","array<dictionary_value> j={g=i};"}){
CAPTURE(use);
expect(pair+handle+"void take(const pair&in p){note(\"\"+p.b.n);}\nvoid main(){@g=pair(1,2);pair i(3,4);try{"+use+"note(\"done\");}catch{note(exception_info());}note(\"\"+i.b.n);}","-1 -2 Null pointer access 4 -4 -3");
}
expect(pair+handle+"void main(){@g=pair(1,2);pair i(3,4);pair@ j=g=i;note(\"\"+(j is null));}","-1 -2 true -4 -3");
}
}

TEST_CASE("a class can have a member that only the member's own class can copy")
{
// Such a class did not compile, copied or not, with an error at line 0: the constructor that the engine makes for copies cannot copy the member.
// The class has none now, and is copied as one that has none for another reason.
expect(R"(
class made{int n;made(){}made(int k){n=k;}private made(const made&in o){n=o.n;}}
class shown{int n;shown(){}shown(int k){n=k;}private shown& opAssign(const shown&in o){n=o.n;note("assigned");return this;}}
class started{int n=1;private started(){}started(int k){n=k;}started& opAssign(const started&in o){n=o.n;return this;}}
class kept{int n;kept(){}kept(int k){n=k;}protected kept(const kept&in o){n=o.n;note("kept");}}
class box_made{made a;string s="m";}
class box_shown{shown a;string s="s";}
class box_started{started a=started(2);string s="t";}
class box_kept{kept a;string s="k";}
class box{box_made a;box_shown b;box_started c;box_kept d;}
class lid:kept{kept k;}
class mine{made a;mine(){}mine(const mine&in o){a.n=o.a.n;}}
void main(){
box_made a;a.a.n=1;box_made b=a;note(b.a.n+b.s);
box_shown c;c.a.n=2;box_shown d=c;note(d.a.n+d.s);
box_started e;e.a.n=3;box_started f=e;note(f.a.n+f.s);
box_kept g;g.a.n=4;box_kept h=g;note(h.a.n+h.s);
box x;x.a.a.n=3;x.b.a.n=4;x.c.a.n=5;x.d.a.n=6;box y=x;note(""+y.a.a.n+y.b.a.n+y.c.a.n+y.d.a.n);
lid l;l.n=7;l.k.n=8;lid m=l;note(""+m.n+m.k.n);
mine q;q.a.n=9;mine r=q;note(""+r.a.n);
array<box> list={x};note(""+list[0].b.a.n);
}
)","1m assigned 2s 3t 4k assigned 3456 kept kept 78 9 assigned 4");
CHECK(errors_of("class made{made(){}private made(const made&in o){}}\nclass box{made a;box(int k){}}\nvoid main(){box x(1);box y=x;}")=="3: No default constructor for object of type 'box'.");
// An assignment that the code may not do is an error at its place.
const std::string shown="class shown{shown(){}shown(int k){}private shown& opAssign(const shown&in o){return this;}}\nclass box{shown a;\n";
CHECK(errors_of(shown+"box(){a=3;}}")=="3: Illegal call to private method 'shown& shown::opAssign(const shown&in)'");
CHECK(errors_of(shown+"void change(){a=shown(3);}}")=="3: Illegal call to private method 'shown& shown::opAssign(const shown&in)'");
CHECK(errors_of("class kept{protected kept& opAssign(const kept&in o){return this;}}\nclass box{kept a;\nvoid change(){a=kept();}}")=="3: Illegal call to protected method 'kept& kept::opAssign(const kept&in)'");
// A class can lose its constructor for copies after the class that has it as a member was looked at, so each order of the classes is tried.
struct Case{std::string inner,member;};
const Case cases[]={
{"class inner{inner(){}private inner(const inner&in o){}}","inner m;"},
{"class inner{inner(int k){}inner(const inner&in)delete;}","inner m=inner(1);"},
{"class inner{inner(int k){}}","inner m=inner(1);"},
};
for(const Case& item:cases)for(const std::string access:{"private","protected"}){
std::vector<std::string> classes={"class box{part a;}","class outer{box b;}","class part{int n;"+item.member+access+" part& opAssign(const part&in o){n=o.n;note(\"assigned\");return this;}}",item.inner};
std::ranges::sort(classes);
do{
std::string source;
for(const std::string& text:classes)source+=text+"\n";
CAPTURE(source);
expect(source+"void main(){box x;x.a.n=3;box y=x;note(\"\"+y.a.n);outer z;z.b.a.n=4;outer w=z;note(\"\"+w.b.a.n);}","assigned 3 assigned 4");
}while(std::ranges::next_permutation(classes).found);
}
}

TEST_CASE("an error in an argument that is an assignment in parentheses is at its place")
{
// It was at line 0, and a debug build of the engine stopped.
const std::string types="class thing{thing(int k){}}class user{user(const thing&in t){}}void use(const thing&in t){}\nvoid main(){thing@ h;\n";
const std::string message="3: Can't implicitly convert from 'thing@const' to 'const thing&'.";
for(const std::string code:{"user((@h=thing(1)));","user u((@h=thing(1)));","use((@h=thing(1)));","use(t:(@h=thing(1)));","use(((@h=thing(1))));","use(@h=thing(1));"})CHECK(errors_of(types+code+"}")==message);
}

TEST_CASE("an object whose constructor cannot take the argument is one error")
{
// The expression went on without a type, which gave a second error about an unrecognized token, and stopped a debug build of the engine.
const std::string types="class thing{int n;thing(){}thing(const thing&in t){}thing(int k){}}\nthing@ h;void use(thing@ t){}bool b=true;void main(){thing@ l;\n";
const std::string message="3: Can't implicitly convert from 'thing@const' to 'const thing&'.";
for(const std::string code:{"thing((@l=h));","thing@ m=thing((@l=h));","@l=thing((@l=h));","thing m=thing((@l=h));","thing m(thing((@l=h)));","use(thing((@l=h)));","thing(thing((@l=h)));",
"thing((@l=h)).n=2;","int k=thing((@l=h)).n+1;","if(thing((@l=h)) is null){}","@l=b?thing((@l=h)):thing();","array<thing> m={thing((@l=h))};","thing(t:(@l=h));"})CHECK(errors_of(types+code+"}")==message);
CHECK(errors_of("class thing{thing(const thing&in t){}}\nthing@ h;thing@ give(){thing@ l;\nreturn thing((@l=h));}\nthing@ g=thing((@h=h));void main(){}")==
"4: Can't implicitly convert from 'thing@const' to 'const thing&'.\n"+message);
// Other errors are all there.
CHECK(errors_of(types+"thing m=thing((@l=h));m=missing;\nuse(thing((@l=h)));use(yes());}").starts_with(message+"\n3: No matching symbol 'missing'\n4"+message.substr(1)+"\n4: No matching signatures to 'use(bool)'\n"));
}

TEST_CASE("an object from a handle lives while a function that takes it by &inout runs")
{
// The function ended the object by clearing the handle, and read and wrote free memory afterwards. "gone" comes from the object's destructor.
const std::string head=R"(
final class enemy{string name="goblin";int hp=3;~enemy(){note("gone");}
void meet(enemy&inout e){clear();e.hp-=1;note("met "+e.hp);}
int opIndex(enemy&inout e){clear();return e.hp;}
int opAdd(enemy&inout e){clear();return e.hp+hp;}
}
final class holder{enemy@ e=enemy();enemy@ get_p() property{return e;}enemy@ give(){return e;}}
array<enemy@> enemies;enemy@ boss;holder@ hold;array<array<enemy@>> rows;dictionary@ table;
void clear(){enemies.resize(0);@boss=null;if(!(hold is null))@hold.e=null;@hold=null;rows.resize(0);@table=null;}
void burn(enemy&inout e){clear();e.hp-=1;e.name+="!";note(e.name+e.hp);}
void look(const enemy&inout e){clear();note(e.name+e.hp);}
void later(int k,enemy&inout e){e.name+=k;note(e.name);}
void both(enemy&inout a,enemy&inout b){clear();a.hp+=b.hp;note(""+a.hp+b.hp);}
int cleared(){clear();return 1;}
)";
struct Case{std::string code,notes;};
for(const Case& item:{
Case{"enemies.insert_last(enemy());burn(enemies[0]);","goblin!2 gone"},
Case{"@boss=enemy();burn(boss);","goblin!2 gone"},
Case{"@boss=enemy();look(boss);","goblin3 gone"},
Case{"@hold=holder();burn(hold.e);","goblin!2 gone"},
Case{"@hold=holder();burn(hold.p);","goblin!2 gone"},
Case{"@hold=holder();burn(hold.give());","goblin!2 gone"},
Case{"rows.resize(1);rows[0].insert_last(enemy());burn(rows[0][0]);","goblin!2 gone"},
Case{"@table=dictionary();@table[\"k\"]=enemy();burn(cast<enemy>(table[\"k\"]));","goblin!2 gone"},
Case{"@boss=enemy();burn(yes()?boss:enemies[0]);","goblin!2 gone"},
Case{"burn(@boss=enemy());","goblin!2 gone"},
Case{"@boss=enemy();enemies.insert_last(enemy());both(boss,enemies[0]);","63 gone gone"},
Case{"@boss=enemy();both(boss,boss);","66 gone"},
// Another argument ends it.
Case{"@boss=enemy();later(cleared(),boss);","goblin1 gone"},
Case{"@boss=enemy();enemy e;e.meet(boss);note(\"-\");","met 2 gone - gone"},
Case{"@boss=enemy();enemy e;note(\"\"+e[boss]);","gone 3 gone"},
Case{"@boss=enemy();enemy e;note(\"\"+(e+boss));","gone 6 gone"},
Case{"@boss=enemy();enemy@ e=boss;burn(e);note(\"-\");","goblin!2 - gone"},
// The function gets the object itself.
Case{"@boss=enemy();enemy@ e=boss;burn(boss);note(e.name);","goblin!2 goblin! gone"},
}){
CAPTURE(item.code);
expect(head+"void main(){"+item.code+"}",item.notes);
}
// An array and a dictionary.
expect(head+R"(
void put(dictionary&inout list){clear();list["b"]=2;note("put "+list.length());}
array<array<enemy@>@> groups;
void drop(array<enemy@>&inout list){groups.resize(0);note("dropped "+list.length());list.insert_last(enemy());}
void main(){
@table=dictionary();put(table);
groups.insert_last(array<enemy@>={enemy()});drop(groups[0]);
})","put 1 dropped 1 gone gone");
// A null handle is still an exception before the function runs, and everything is cleaned up after one in the function.
for(const Case& item:{
Case{"burn(boss);","Null pointer access"},
Case{"enemies.resize(1);burn(enemies[0]);","Null pointer access"},
Case{"@boss=enemy();@hold=holder();both(boss,enemies[0]);","index out of range gone gone"},
Case{"@boss=enemy();enemy@ n;both(boss,n);","Null pointer access gone"},
Case{"@boss=enemy();fail(boss);","gone no"},
}){
CAPTURE(item.code);
expect(head+"void fail(enemy&inout e){clear();throw(\"no\");}\nvoid test(){"+item.code+"}\nvoid main(){string error;try{test();}catch{error=exception_info();}note(error);clear();}",item.notes);
}
// A native function.
expect("random_generator@ source;void main(){@source=random_generator(5);array<int> list={7,7};note(\"\"+list.random_choice(source));}","7");
}

TEST_CASE("the source of a copy lives while the script's opAssign or copy constructor runs")
{
// An element of an array of objects went when the function emptied the array, and was read afterwards.
const std::string head=R"(
final class given{string name="new";given& opAssign(const given&in o){clear();note("from "+o.name);name=o.name+"er";return this;}~given(){if(name=="old")note("gone");}}
final class made{string name="new";made(){}made(const made&in o){clear();note("from "+o.name);name=o.name+"er";}~made(){if(name=="old")note("gone");}}
final class holder{given g;made m;}
array<given> gs(1);array<made> ms(1);array<holder> hs(1);array<array<given>> rows={array<given>(1)};array<given@> handles={given()};given one;
void clear(){gs.resize(0);ms.resize(0);hs.resize(0);rows.resize(0);}
)";
struct Case{std::string source,code,result;};
for(const Case& item:{
Case{"gs[0]","given v;v=gs[0];","v"},
Case{"hs[0].g","given v;v=hs[0].g;","v"},
Case{"rows[0][0]","given v;v=rows[0][0];","v"},
Case{"gs[0]","handles[0]=gs[0];","handles[0]"},
Case{"gs[0]","one=gs[0];","one"},
Case{"gs[0]","given v;v.opAssign(gs[0]);","v"},
Case{"ms[0]","made v=ms[0];","v"},
Case{"ms[0]","made v(ms[0]);","v"},
Case{"ms[0]","made@ v=made(ms[0]);","v"},
Case{"hs[0].m","made@ v=made(hs[0].m);","v"},
}){
CAPTURE(item.code);
expect(head+"void main(){"+item.source+".name=\"old\";"+item.code+"note("+item.result+".name);}","from old gone older");
}
// The function can end with an exception, and each assignment of several holds its own source.
expect(R"(
final class given{string name="new";given& opAssign(const given&in o){gs.resize(0);throw("no "+o.name);return this;}~given(){note("-"+name);}}
array<given> gs(1);
void test(){given v;v=gs[0];}
void main(){gs[0].name="old";try{test();}catch{note(exception_info());}}
)","-new -old no old");
expect(head+"void main(){gs[0].name=\"old\";given v;given w;w=v=gs[0];note(v.name+w.name);}","from old gone from older olderolderer");
// An object that is a member of a global one stays there, and is copied without a handle to it. Behind a handle or an element it can go.
const std::string parts=R"(
final class given{string name="new";given& opAssign(const given&in o){if(g_clear){g_clear=false;clear();}name=o.name+"er";return this;}~given(){name="gone";}}
class inner{given g;given@ h=given();}
class outer{int n;inner i;inner@ h=inner();array<given> a(1);given@ get_p() property{return h.g;}}
final class derived:outer{given last;}
bool g_clear=false;derived one;outer@ two=outer();derived other;namespace space{outer one;}
void clear(){one.a.resize(0);@one.h=null;@one.i.h=null;@two=null;if(other.last.name=="other")one=other;}
)";
expect(parts+"void main(){one.last.name=\"old\";other.last.name=\"other\";g_clear=true;given v;v=one.last;note(v.name);}","othererer");
struct Source{std::string text;bool is_held;};
for(const Source& source:{
Source{"one.last",false},Source{"one.i.g",false},Source{"space::one.i.g",false},
Source{"one.i.h",true},Source{"one.h.g",true},Source{"two.i.g",true},Source{"one.a[0]",true},Source{"one.p",true},
}){
CAPTURE(source.text);
const std::string script=parts+"void copy(){given v;v="+source.text+";note(v.name);}\nvoid main(){"+source.text+".name=\"old\";g_clear=true;copy();}";
expect(script,"older");
ScriptFixture fixture;
asIScriptModule* const module=zodiac_test::compile_in_every_form(fixture.engine,fixture.messages,std::string(prelude)+script)[0];
asUINT length=0;
const asDWORD* const code=module->GetFunctionByDecl("void copy()")->GetByteCode(&length);
bool is_held=false;
for(asUINT at=0;at<length;at+=static_cast<asUINT>(asBCTypeSize[asBCInfo[*reinterpret_cast<const asBYTE*>(code+at)].type]))
if(*reinterpret_cast<const asBYTE*>(code+at)==asBC_RefCpyV)is_held=true;
CHECK(is_held==source.is_held);
}
}

TEST_CASE("an output argument with an object that has a handle releases what it held")
{
// A debug build of the engine stopped while it compiled such a call.
expect(R"(
final class given{string name="new";given& opAssign(const given&in o){name=o.name;return this;}~given(){note("-"+name);}}
array<given> gs(1);
void make(given@&out a){@a=given();a.name="made";}
void main(){make(gs[0]);note(gs[0].name);given v;make(v);note(v.name);note("end");}
)","-made made -made made end -made");
}

TEST_CASE("what a virtual property gives can be called")
{
// The call took the object that has the property for the function, and crashed.
const std::string head=R"(
funcdef void action(int);funcdef int damage(int);
void hit(int n){note("hit"+n);}int twice(int n){return n*2;}
final class key{int v=2;}final class lock{string s=text(1);int opCall(const key&in k,int n) const{return k.v*10+n;}}
class box{
array<action@> list={hit};
action@ get_opIndex(int i) const property{note("get"+i);return list[i];}
lock@ get_at(int i) property{note("at"+i);return lock();}
lock@ get_one() property{note("one");return lock();}
damage@ get_cb() property{note("cb");return twice;}
damage@ get_fixed() const property{note("fixed");return twice;}
damage@ get_none() property{return null;}
damage@ get_bad() property{throw("bad");return null;}
void set_only(damage@ d) property{}
int get_number() const property{return 1;}
void own(){note(""+cb(1));note(""+(cb)(2));note(""+this.cb(3));note(""+at[1](k,4));}
}
final class inner{lock@ get_opIndex(int i) const property{note("in"+i);return lock();}}
final class outer{inner y;}
lock@ get_gp(int i) property{note("gp"+i);return lock();}lock@ get_gq() property{note("gq");return lock();}damage@ get_gf() property{note("gf");return twice;}
void set_only_all(damage@ d) property{}
key k;box on;outer x;array<box> boxes(1);box@ none;
box@ make(){return box();}
)";
struct Case{std::string code,notes;};
for(const Case& item:{
Case{"on[0](5);","get0 hit5"},
Case{"boxes[0][0](5);","get0 hit5"},
Case{"note(\"\"+on.at[3](k,2));","at3 22"},
Case{"note(\"\"+x.y[3](k,2));","in3 22"},
Case{"note(\"\"+gp[3](k,2));","gp3 22"},
Case{"note(\"\"+on.one(k,2));","one 22"},
Case{"note(\"\"+(on.one)(k,2));","one 22"},
Case{"note(\"\"+gq(k,2));","gq 22"},
Case{"note(\"\"+(gq)(k,2));","gq 22"},
Case{"note(\"\"+gf(4));","gf 8"},
Case{"note(\"\"+(gf)(4));","gf 8"},
Case{"note(\"\"+on.cb(4));","cb 8"},
Case{"note(\"\"+(on.cb)(4));","cb 8"},
Case{"note(\"\"+boxes[0].cb(4));","cb 8"},
Case{"note(\"\"+(boxes[0].cb)(4));","cb 8"},
Case{"note(\"\"+make().cb(4));","cb 8"},
Case{"note(\"\"+(make().cb)(4));","cb 8"},
Case{"box b;box@ h=b;note(\"\"+b.cb(4)+(b.cb)(5)+h.cb(6)+(h.cb)(7));","cb cb cb cb 8101214"},
Case{"const box@ c=on;note(\"\"+(c.fixed)(4)+c.fixed(5));","fixed fixed 810"},
Case{"on.own();","cb 2 cb 4 cb 6 at1 24"},
Case{"int sum=0;for(int i=0;i<3;++i)sum+=(on.cb)(i);note(\"\"+sum);","cb cb cb 6"},
Case{"int n=(on.cb)(on.cb(3));note(\"\"+n);","cb cb 12"},
}){
CAPTURE(item.code);
expect(head+"void main(){"+item.code+"}",item.notes);
}
// A getter that gives null or throws, and one of a null handle.
for(const Case& item:{
Case{"on.none(1);","Unbound function called"},
Case{"(on.none)(1);","Unbound function called"},
Case{"on.bad(1);","bad"},
Case{"(on.bad)(1);","bad"},
Case{"on[7](1);","get7 index out of range"},
Case{"none.cb(1);","Null pointer access"},
Case{"(none.cb)(1);","Null pointer access"},
Case{"none[0](1);","Null pointer access"},
}){
CAPTURE(item.code);
expect(head+"void main(){try{"+item.code+"}catch{note(exception_info());}}",item.notes);
}
// A mistake is an error at its place.
const auto error_of=[&](const std::string& code){return errors_of(head+"void main(){\n"+code+"}");};
const std::string line=std::to_string(std::ranges::count(head,'\n')+2)+": ";
for(const std::string code:{"(on.only)(1);","on.only(1);","boxes[0].only(1);","make().only(1);","int n=on.only(1)+1;","only_all(1);","(only_all)(1);"})CHECK(error_of(code)==line+"The property has no get accessor");
CHECK(errors_of("funcdef int damage(int);class box{void set_only(damage@ d) property{}\nvoid own(){only(1);}\nvoid own_this() const{this.only(1);}}\nvoid main(){}")==
"2: The property has no get accessor\n3: The property has no get accessor");
CHECK(error_of("(on.number)(1);")==line+"Expression doesn't evaluate to a function");
CHECK(error_of("const box@ c=on;(c.cb)(1);").starts_with(line+"Non-const method call on read-only object reference"));
CHECK(error_of("(on.cb)(1,2);").starts_with(line+"No matching signatures to 'damage(const int, const int)'"));
}

namespace {
// What "void main()" notes in a module made from this script, from source (form 0), from bytecode (1) or from bytecode without debug info (2).
// The bytecode comes from an engine of its own, as in a release, in which the modules of earlier were there before.
std::string notes_of(ScriptFixture& fixture,const char* name,const std::string& body,int form,const std::vector<std::string>& earlier={})
{
CAPTURE(body);
CAPTURE(form);
const auto build=[](ScriptFixture& place,const char* module_name,const std::string& script){
asIScriptModule* const module=place.engine->GetModule(module_name,asGM_ALWAYS_CREATE);
REQUIRE(module->AddScriptSection(module_name,(std::string(prelude)+script).c_str())>=0);
const int built=module->Build();
CAPTURE(place.messages);
REQUIRE(built>=0);
return module;
};
asIScriptModule* module=nullptr;
if(form==0)module=build(fixture,name,body);
else{
zodiac_test::ByteCode saved;
{
ScriptFixture other;
for(std::size_t n=0;n<earlier.size();++n)build(other,("earlier"+std::to_string(n)).c_str(),earlier[n]);
REQUIRE(build(other,name,body)->SaveByteCode(&saved,form==2)>=0);
}
module=fixture.engine->GetModule(name,asGM_ALWAYS_CREATE);
const int loaded=module->LoadByteCode(&saved);
CAPTURE(fixture.messages);
REQUIRE(loaded>=0);
}
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void main()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
context->Release();
return std::string(static_cast<const zodiac::String*>(module->GetAddressOfGlobalVar(static_cast<asUINT>(module->GetGlobalVarIndexByName("g_notes"))))->bytes());
}
}

TEST_CASE("a funcdef can name itself or one that is declared later")
{
// The script compiled and ran, but its bytecode did not load: "Object type 'damage' doesn't exist".
const std::string twice="int twice(int n){return n*2;}";
struct Case{std::string script,notes;};
for(const Case& item:{
// As what it returns, and as each kind of parameter. A handle of a function cannot be an &inout parameter.
Case{"funcdef damage@ maker();funcdef int damage(int);"+twice+"damage@ give(){return @twice;}void main(){maker@ m=give;note(\"\"+m()(4));}","8"},
Case{"funcdef damage@& maker();funcdef int damage(int);"+twice+"damage@ held=twice;damage@& give(){return held;}void main(){maker@ m=give;note(\"\"+m()(4));}","8"},
Case{"funcdef int user(damage@);funcdef int damage(int);"+twice+"int use(damage@ d){return d(5);}void main(){user@ u=use;note(\"\"+u(twice));}","10"},
Case{"funcdef int user(const damage@);funcdef int damage(int);"+twice+"int use(const damage@ d){return d(5);}void main(){user@ u=use;note(\"\"+u(twice));}","10"},
Case{"funcdef int user(damage@&in);funcdef int damage(int);"+twice+"int use(damage@&in d){return d(5);}void main(){user@ u=use;damage@ d=twice;note(\"\"+u(d));}","10"},
Case{"funcdef int user(const damage@&in);funcdef int damage(int);"+twice+"int use(const damage@&in d){return d(5);}void main(){user@ u=use;damage@ d=twice;note(\"\"+u(d));}","10"},
Case{"funcdef void giver(damage@&out);funcdef int damage(int);"+twice+"void give(damage@&out d){@d=twice;}void main(){giver@ g=give;damage@ d;g(@d);note(\"\"+d(5));}","10"},
// Several after one another, two and three that name each other, and one that names itself.
Case{"funcdef second@ first();funcdef third@ second();funcdef int third(int);"+twice+"third@ two(){return @twice;}second@ one(){return @two;}void main(){first@ f=one;note(\"\"+f()()(4));}","8"},
Case{"funcdef second@ first();funcdef first@ second();second@ one(){return @two;}first@ two(){note(\"two\");return @one;}void main(){first@ f=one;note(\"\"+(f()() is f));}","two true"},
Case{"funcdef int first(second@,int);funcdef int second(first@,int);int one(second@ f,int n){return n<=0?0:1+f(one,n-1);}int two(first@ f,int n){return n<=0?0:10+f(two,n-1);}void main(){first@ f=one;note(\"\"+f(two,4));}","22"},
Case{"funcdef second@ first();funcdef third@ second();funcdef first@ third();second@ one(){return @two;}third@ two(){return @three;}first@ three(){note(\"three\");return @one;}void main(){first@ f=one;f()()();}","three"},
Case{"funcdef state@ state(int);state@ one(int n){note(\"one\"+n);return n>0?@two:null;}state@ two(int n){note(\"two\"+n);return @one;}void main(){state@ s=one;int n=2;while(s !is null)@s=s(n--);}","one2 two1 one0"},
Case{"funcdef int step(step@,int);int down(step@ s,int n){return n==0?0:n+s(s,n-1);}void main(){step@ s=down;note(\"\"+s(s,4));}","10"},
// In namespaces, also with the same name in each.
Case{"namespace a{funcdef b::damage@ maker();namespace c{funcdef maker@ outer();}}namespace b{funcdef int damage(int);}"+twice+"b::damage@ give(){return @twice;}a::maker@ more(){return @give;}void main(){a::c::outer@ o=more;note(\"\"+o()()(4));}","8"},
Case{"namespace a{funcdef b::damage@ damage();}namespace b{funcdef int damage(int);}funcdef a::damage@ damage();"+twice+"b::damage@ give(){return @twice;}a::damage@ more(){return @give;}void main(){damage@ d=more;note(\"\"+d()()(4));}","8"},
// In classes, where one of a class can name one outside it and the other way round.
Case{"class door{funcdef damage@ maker();funcdef int damage(int);maker@ m;}"+twice+"door::damage@ give(){return @twice;}void main(){door d;@d.m=give;note(\"\"+d.m()(4));}","8"},
Case{"class door{funcdef damage@ maker();maker@ m;}funcdef int damage(int);"+twice+"damage@ give(){return @twice;}void main(){door d;@d.m=give;note(\"\"+d.m()(4));}","8"},
Case{"funcdef door::damage@ maker();class door{funcdef int damage(int);}"+twice+"door::damage@ give(){return @twice;}void main(){maker@ m=give;note(\"\"+m()(4));}","8"},
Case{"class door{funcdef state@ state(int);state@ s;}door::state@ next(int n){note(\"\"+n);return n>0?@next:null;}void main(){door d;@d.s=next;d.s(1)(0);}","1 0"},
Case{"class door{funcdef gate::opened@ closed();closed@ c;}class gate{funcdef door::closed@ opened();}door::closed@ open(){note(\"open\");return null;}gate::opened@ close(){return @open;}void main(){door d;@d.c=close;d.c()();}","open"},
// In arrays and dictionaries.
Case{"funcdef array<damage@>@ maker(const array<damage@>&in);funcdef int damage(int);"+twice+"array<damage@>@ more(const array<damage@>&in l){array<damage@> r=l;r.insert_last(twice);return r;}void main(){maker@ m=more;array<damage@> e;note(\"\"+m(e)[0](4));}","8"},
Case{"funcdef int user(const array<array<damage@>>&in);funcdef int damage(int);"+twice+"int use(const array<array<damage@>>&in l){damage@ d=l[0][0];return d(3);}void main(){user@ u=use;array<array<damage@>> e={{@twice}};note(\"\"+u(e));}","6"},
Case{"funcdef array<step@>@ step(const array<step@>&in);array<step@>@ more(const array<step@>&in l){array<step@> r=l;r.insert_last(more);return r;}void main(){step@ s=more;array<step@> e;note(\"\"+s(s(e)).length());}","2"},
Case{"funcdef outer@ user();funcdef bool outer(array<damage@>::less@);funcdef int damage(int);bool use(array<damage@>::less@ l){damage@ d;return l(d,d);}outer@ give(){return @use;}void main(){user@ u=give;note(\"\"+u()(function(a,b){return true;}));}","true"},
Case{"funcdef damage@ maker(dictionary@);funcdef int damage(int);"+twice+"damage@ give(dictionary@ d){return cast<damage>(d[\"a\"]);}void main(){dictionary d;maker@ m=give;@d[\"m\"]=m;damage@ t=twice;@d[\"a\"]=t;note(\"\"+cast<maker>(d[\"m\"])(d)(4));}","8"},
// With delegates and lambdas, in a global variable, with overloads, and next to an interface.
Case{"funcdef damage@ maker();funcdef int damage(int);class player{int n=3;int more(int a){return a+n;}}damage@ give(){player p;return damage(p.more);}void main(){maker@ m=give;note(\"\"+m()(4));maker@ l=function(){return function(n){return n*5;};};note(\"\"+l()(2));}","7 10"},
Case{"funcdef damage@ maker();funcdef int damage(int);maker@ m=give;"+twice+"damage@ give(){return @twice;}void main(){note(\"\"+m()(4));}","8"},
Case{"funcdef damage@ maker();funcdef naming@ namer();funcdef int damage(int);funcdef int naming(string);"+twice+"int size(string s){return s.length();}damage@ give(){return @twice;}naming@ name(){return @size;}int use(maker@ m){return m()(4);}int use(namer@ n){return n()(\"abc\");}void main(){note(\"\"+use(maker(give))+use(namer(name)));}","83"},
Case{"funcdef damage@ maker(thing@);funcdef int damage(int);interface thing{damage@ get();}class sword:thing{damage@ get(){return @twice;}}"+twice+"damage@ give(thing@ t){return t.get();}void main(){maker@ m=give;sword s;note(\"\"+m(s)(4));}","8"},
}){
CAPTURE(item.script);
expect(item.script,item.notes);
for(const int form:{1,2}){
ScriptFixture fixture;
CHECK(notes_of(fixture,"script",item.script,form)==item.notes);
}
}
}

TEST_CASE("a module takes the funcdefs of an earlier one also when they name themselves or later ones")
{
// From source, the later module used the type that it had just freed, and an external funcdef was not found.
const std::string twice="int twice(int n){return n*2;}";
const std::string use="damage@ give(){return @twice;}void main(){maker@ m=give;note(\"\"+m()(4));}";
const std::string shared_pair="shared funcdef damage@ maker();shared funcdef int damage(int);shared "+twice+"shared int run(maker@ m){return m()(4);}shared damage@ give(){return @twice;}void main(){maker@ m=give;note(\"\"+run(m));}";
const std::string self="shared funcdef state@ state(int);shared int run(state@ s){return s(1) is null?1:2;}";
struct Case{std::string first,second,notes;};
for(const Case& item:{
Case{shared_pair,shared_pair,"8"},
Case{"funcdef damage@ maker();funcdef int damage(int);void main(){}","funcdef damage@ maker();funcdef int damage(int);"+twice+use,"8"},
Case{"funcdef int damage(int);void main(){}","funcdef damage@ maker();funcdef int damage(int);"+twice+use,"8"},
Case{"funcdef int damage(int);funcdef damage@ maker();void main(){}","funcdef damage@ maker();funcdef int damage(int);"+twice+use,"8"},
// Others of the same name stay apart.
Case{"funcdef string damage(string);funcdef damage@ maker();void main(){}","funcdef damage@ maker();funcdef int damage(int);"+twice+use,"8"},
Case{"funcdef second@ first();funcdef int second();void main(){}","funcdef second@ first();funcdef first@ second();second@ one(){return @two;}first@ two(){note(\"two\");return @one;}void main(){first@ f=one;f()();}","two"},
Case{"class enemy{}funcdef damage@ maker();funcdef int damage(enemy@);void main(){}","class enemy{}funcdef damage@ maker();funcdef int damage(enemy@);int hit(enemy@ e){return 4;}damage@ give(){return @hit;}void main(){maker@ m=give;note(\"\"+m()(null));}","4"},
Case{self+"void main(){}",self+"state@ one(int n){return null;}void main(){note(\"\"+run(one));}","1"},
Case{self+"void main(){}","external shared funcdef state@ state(int);external shared int run(state@ s);state@ one(int n){return null;}void main(){note(\"\"+run(one));}","1"},
Case{"shared funcdef int damage(int);shared funcdef damage@ maker();void main(){}","external shared funcdef damage@ maker();external shared funcdef int damage(int);"+twice+use,"8"},
Case{"funcdef array<damage@>@ maker();funcdef int damage(int);void main(){}","funcdef array<damage@>@ maker();funcdef int damage(int);"+twice+"array<damage@>@ give(){array<damage@> l={twice};return l;}void main(){maker@ m=give;note(\"\"+m()[0](4));}","8"},
Case{"funcdef outer@ user();funcdef bool outer(array<damage@>::less@);funcdef int damage(int);void main(){}","funcdef outer@ user();funcdef bool outer(array<damage@>::less@);funcdef int damage(int);bool use(array<damage@>::less@ l){damage@ d;return l(d,d);}outer@ give(){return @use;}void main(){user@ u=give;note(\"\"+u()(function(a,b){return true;}));}","true"},
Case{"shared class door{funcdef damage@ maker();funcdef int damage(int);maker@ m;int run(){return m()(4);}}void main(){}","shared class door{funcdef damage@ maker();funcdef int damage(int);maker@ m;int run(){return m()(4);}}"+twice+"door::damage@ give(){return @twice;}void main(){door d;@d.m=give;note(\"\"+d.run());}","8"},
})
for(int form=0;form<3;++form)
for(int next=0;next<3;++next){
CAPTURE(item.first);
CAPTURE(item.second);
CAPTURE(form);
CAPTURE(next);
ScriptFixture fixture;
notes_of(fixture,"first",item.first,form);
CHECK(notes_of(fixture,"second",item.second,next,{item.first})==item.notes);
// What the modules share goes on without the first one.
fixture.engine->DiscardModule("first");
asIScriptModule* const second=fixture.engine->GetModule("second");
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(second->GetFunctionByDecl("void main()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
context->Release();
}
// A missing one is an error still.
CHECK(errors_of("external shared funcdef state@ state(int);").contains("External shared entity 'state' not found"));
}

namespace {
std::string g_said;
// What a script says with say(), a function of the test that is there longer than its global variables, in "void main()" and when its module goes.
// It is the same in every form.
std::string said_until_the_end(const std::string& body)
{
std::string first;
for(int form=0;form<3;++form){
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void say(const string&in)",asFUNCTION(+[](const zodiac::String& text){g_said.append(g_said.empty()?"":" ").append(text.bytes());}),asCALL_CDECL)>=0);
asIScriptModule* const module=zodiac_test::compile_in_every_form(fixture.engine,fixture.messages,body)[static_cast<std::size_t>(form)];
g_said.clear();
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void main()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
context->Release();
module->Discard();
if(form==0)first=g_said;
CHECK(g_said==first);
}
return first;
}
}

TEST_CASE("the destructor of a member finds the later members of a global object gone when the game ends")
{
// Only half of the pointer to such a member was cleared, and the destructor used the rest of it: a crash. The members go from the last one to the first.
const std::string types="final class item{string name=\"a name that does not fit into the string itself\";int k=3;void go(){k++;}}void take(item@ i){}void look(const item&in i){}void copy(string s){}\n";
struct Case{std::string member,use;};
for(const Case& item:{
Case{"string late=\"a text that does not fit into the string itself\";","say(one.late);"},
Case{"string late=\"a text that does not fit into the string itself\";","one.late+=\"more\";"},
Case{"string late=\"a text that does not fit into the string itself\";","copy(one.late);"},
Case{"string late=\"a text that does not fit into the string itself\";","say(\"\"+one.late.length());"},
Case{"item late;","say(one.late.name);"},
Case{"item late;","one.late.k++;"},
Case{"item late;","one.late.go();"},
Case{"item late;","item i=one.late;"},
Case{"item late;","one.late=item();"},
Case{"item late;","take(one.late);"},
Case{"item late;","look(one.late);"},
Case{"item@ late=item();","say(one.late.name);"},
Case{"array<string> late={\"a text that does not fit into the string itself\"};","say(one.late[0]);"},
Case{"array<item> late(2);","one.late.resize(5);"},
}){
CAPTURE(item.member);
CAPTURE(item.use);
// From outside, in a method of the object, and one object further in.
CHECK(said_until_the_end(types+"final class first{~first(){say(\"\"+one.number);try{"+item.use+"say(\"used\");}catch{say(exception_info());}}}\n"
"final class owner{first f;"+item.member+"int number=7;}owner one;void main(){}")=="7 Null pointer access");
std::string inner=item.use;
for(std::size_t at;(at=inner.find("one."))!=std::string::npos;)inner.erase(at,4);
CHECK(said_until_the_end(types+"final class first{~first(){one.use();}}\n"
"final class owner{first f;"+item.member+"int number=7;void use(){say(\"\"+number);try{"+inner+"say(\"used\");}catch{say(exception_info());}}}owner one;void main(){}")=="7 Null pointer access");
std::string outer=item.use;
for(std::size_t at=0;(at=outer.find("one.",at))!=std::string::npos;at+=8)outer.insert(at+4,"all.");
CHECK(said_until_the_end(types+"final class first{~first(){try{"+outer+"say(\"used\");}catch{say(exception_info());}}}\n"
"final class owner{first f;"+item.member+"}final class house{owner all;}house one;void main(){}")=="Null pointer access");
}
// A handle is null, and what was declared earlier is still there.
CHECK(said_until_the_end(types+"final class first{~first(){say(one.late is null?\"null\":\"there\");say(one.early);}}\n"
"final class owner{string early=\"early\";first f;item@ late=item();}owner one;void main(){}")=="null early");
}

TEST_CASE("a condition with a handle assignment on both sides gives the object, wherever that comes from")
{
// The compiler took the object for the place of a handle when neither side had made the object for the assignment, and the script crashed.
const std::string head=R"(
final class part{int n;string name;part(int k){n=k;name=text(k);}part@ self(){return this;}int opIndex(int k){return n+k;}}
final class holder{part@ m;part@ v{get{return m;}set{@m=value;}}}
part@ g;part@ g_other=part(4);holder g_holder;array<part@> g_list(2);
funcdef string teller();string one(){return "one";}string two(){return "two";}
void show(part@ p){note(p is null?"null":""+number_in(p.name));}
void show_const(const part@ p){note(""+p.n);}
void among(part@ p,int a,part@ q){note(p.n+","+a+","+q.n);}
part@ given(bool c,part@ l){part@ a;return c?(@a=l):(@g=l);}
string tell(teller@ t){return t();}
)";
const std::string uses=R"(
show(c?(@A=X):(@B=Y));
part@ h=c?(@A=X):(@B=Y);show(h);
@h=c?(@A=X):(@B=Y);show(h);
show_const(c?(@A=X):(@B=Y));
among(c?(@A=X):(@B=Y),1,c?(@B=Y):(@A=X));
note(""+((c?(@A=X):(@B=Y)) is X));
note(""+(c?(@A=X):(@B=Y))[2]);
show((c?(@A=X):(@B=Y)).self());
(c?(@A=X):(@B=Y)).n+=0;
array<part@> made={c?(@A=X):(@B=Y)};show(made[0]);
dictionary kept;@kept["a"]=c?(@A=X):(@B=Y);show(cast<part>(kept["a"]));
show(c?(c?(@A=X):(@B=Y)):(c?(@B=Y):(@A=X)));
show(c?(@A=@B=X):(@B=@A=Y));
c?(@A=X):(@B=Y);show(A);show(B);
)";
const auto with=[](std::string text,const std::string& name,const std::string& value){
for(std::size_t at=0;(at=text.find(name,at))!=std::string::npos;at+=value.size())text.replace(at,name.size(),value);
return text;
};
for(const std::string first:{"a","g","g_holder.m","g_list[0]"})for(const std::string second:{"b","g_list[1]"})for(const std::string left:{"l","g_other"})for(const std::string right:{"k","p","g_other"}){
std::string code=with(with(with(with(uses,"(@A=@B=X)","(@"+first+"=@"+second+"="+left+")"),"(@B=@A=Y)","(@"+second+"=@"+first+"="+right+")"),"@A=X","@"+first+"="+left),"@B=Y","@"+second+"="+right);
code=with(with(with(code,"is X","is "+left),"show(A)","show("+first+")"),"show(B)","show("+second+")");
// Locals, parameters and globals, each with its own number.
const std::string x=left=="l"?"2":"4",y=right=="k"?"3":right=="p"?"5":"4";
const bool is_same=x==y;
const auto plus=[](const std::string& n){return std::to_string(std::stoi(n)+2);};
const std::string body=head+"void run(bool c,part@ p){part@ a=part(1);part@ b=part(1);part@ l=part(2);part@ k=part(3);@g=part(1);@g_holder.m=part(1);@g_list[0]=@g_list[1]=part(1);"+code+"}\nvoid main(){";
expect(body+"run(true,part(5));}",x+" "+x+" "+x+" "+x+" "+x+",1,"+y+" true "+plus(x)+" "+x+" "+x+" "+x+" "+x+" "+x+" "+x+" "+x);
expect(body+"run(false,part(5));}",y+" "+y+" "+y+" "+y+" "+y+",1,"+x+" "+(is_same?"true":"false")+" "+plus(y)+" "+y+" "+y+" "+y+" "+x+" "+y+" "+y+" "+y);
}
// A property, null, funcdefs and arrays. A function gives what it has, and one side alone is as before.
expect(head+"void main(){bool c=true;part@ l=part(5);part@ a;part@ b;show(given(c,l));show(given(!c,l));part@ none;show(c?(@a=none):(@b=l));"
"teller@ x=one;teller@ y=two;teller@ s;teller@ t;note((c?(@s=x):(@t=y))());note(tell(!c?(@s=x):(@t=y)));"
"array<int> i={1};array<int> j={1,2};array<int>@ m;array<int>@ n;note(\"\"+(c?(@m=i):(@n=j)).length()+(!c?(@m=i):(@n=j)).length());"
"show(c?(@a=l):b);show(c?l:(@b=g_other));show(!c?(@a=l):g_other);}","5 5 null one two 12 5 5 4");
// What is a place still is one.
expect(head+"void main(){bool c=true;part@ l=part(5);part@ a=part(1);part@ b=part(2);@(c?a:b)=l;show(a);int i=1;int j=2;(c?i:j)=7;(!c?(i=3):(j=4))=9;note(i+\",\"+j);"
"string s=\"s\";string t=\"t\";(c?s:t)+=\"z\";note(s+t);}","5 7,9 szt");
// The value of such a condition is no place, so nothing can be assigned to it. This compiled, and failed when it ran.
CHECK(errors_of("class part{}\nvoid main(){bool c=true;part@ a;part@ b;part@ l=part();(c?(@a=l):(@b=l))=part();}")=="2: Expression is not an l-value");
}

TEST_CASE("an object that the destructor of its member keeps stays, without its members, as long as it is kept")
{
// It was freed all the same, and the handle led to freed memory. Its own destructor runs once, before those of its members.
const std::string types="final class item{int k=4;~item(){say(\"item\");}}final class member{~member(){say(\"member\");USE}}\n"
"final class owner{string early=\"a text that does not fit into the string itself\";item@ other;MEMBER int number=7;~owner(){say(\"owner\");}string both(){return \"\"+number+early;}}\n";
const auto script=[&](const std::string& member,const std::string& use,const std::string& variables){
std::string text=types;
text.replace(text.find("MEMBER"),6,member);
text.replace(text.find("USE"),3,use);
return said_until_the_end(text+"final class last{~last(){say(keep is null?\"null\":\"\"+keep.number);try{say(keep.both());}catch{say(exception_info());}@keep=null;say(\"gone\");}}\n"+variables+"void main(){}");
};
// Global variables go in the order of their declaration, so the destructor of one_last sees what is left.
const std::string variables="owner one;last one_last;owner@ keep;";
CHECK(script("member m;","@keep=one;",variables)=="owner member 7 Null pointer access gone");
CHECK(script("array<member> m(2);","@keep=one;",variables)=="owner member member 7 Null pointer access gone");
CHECK(script("member@ m=member();","@keep=one;",variables)=="owner member 7 Null pointer access gone");
// A handle that it gets then goes with the members declared before this one, or else with the object.
CHECK(script("member m;","@keep=one;@keep.other=item();",variables)=="owner member item 7 Null pointer access gone");
CHECK(script("member m;item@ later;","@keep=one;@keep.later=item();",variables)=="owner member 7 Null pointer access item gone");
// Kept and let go before the end of the destructor, for a moment only, and by several handles.
CHECK(script("member m;","@keep=one;@keep=null;",variables)=="owner member null Null pointer access gone");
CHECK(script("member m;","owner@ o=one;say(\"\"+o.number);",variables)=="owner member 7 null Null pointer access gone");
CHECK(script("member m;","@keep=one;@more=keep;",variables+"owner@ more;")=="owner member 7 Null pointer access gone");
CHECK(script("member m;","@keep=one;all.insert_last(keep);",variables+"array<owner@> all;")=="owner member 7 Null pointer access gone");
// In a variable that is declared earlier.
CHECK(script("member m;","@keep=one;","owner@ keep;owner one;")=="owner member");
// As a member of another object.
CHECK(script("member m;","@keep=all.one;","final class house{owner one;}house all;last one_last;owner@ keep;")=="owner member 7 Null pointer access gone");
}

TEST_CASE("what the destructor of a member puts into a later handle of the same object goes with the object")
{
// That handle had been released before, and nothing released it again.
const auto script=[](const std::string& members,const std::string& item_use,const std::string& use){
return said_until_the_end("final class item{int k=0;string name=\"a name that does not fit into the string itself\";item(int n=0){k=n;}~item(){say(\"item\"+k);"+item_use+"}}\n"
"final class member{~member(){say(\"member\");"+use+"}}class base{item@ inherited;}\n"
"final class owner:base{"+members+"~owner(){say(\"owner\");}}owner one;void main(){}");
};
CHECK(script("member m;item@ later;","","@one.later=item();")=="owner member item0");
CHECK(script("member@ m=member();item@ later;","","@one.later=item();")=="owner member item0");
CHECK(script("member m;item@ later=item(1);","","@one.later=item(2);")=="owner item1 member item2");
CHECK(script("member m;int between;string text=\"text\";item@ later;item@ last;","","@one.later=item(1);@one.last=item(2);")=="owner member item2 item1");
CHECK(script("array<member> m(2);item@ later;","","@one.later=item();")=="owner member member item0 item0");
CHECK(script("member m;array<item@>@ later;","","array<item@> list={item(1),item(2)};@one.later=list;")=="owner member item1 item2");
// Into an earlier one, and the members of the base class come first.
CHECK(script("item@ early;member m;","","@one.early=item();")=="owner member item0");
CHECK(script("member m;","","@one.inherited=item();")=="owner member item0");
// Each puts the next one there, or into the other one.
CHECK(script("member m;item@ later;","if(k>0)@one.later=item(k-1);","@one.later=item(3);")=="owner member item3 item2 item1 item0");
CHECK(script("member m;item@ later;item@ last;","if(k>0){if(k%2==0)@one.later=item(k-1);else @one.last=item(k-1);}","@one.later=item(3);")=="owner member item3 item2 item1 item0");
}

TEST_CASE("comparing handles with what has none is an error")
{
// A debug build of the engine stopped at the result of a void function, where it has nothing to compare.
const std::string types="class part{void none(){}}funcdef void action();class holder{part@ v{set{}}}void none(){}part@ made(){return part();}\nvoid main(){part@ h=part();holder o;action@ a=none;bool b=true;\n";
const std::string message="3: No conversion from 'void' to 'const part@' available.\n3: Both operands must be handles when comparing identity";
for(const std::string left:{"none()","(none())","h.none()","a()","(b?none():none())"})CHECK(errors_of(types+"bool r="+left+" is h;}")==message);
for(const std::string code:{"bool r=none() !is h;","bool r=h is none();","bool r=made() !is none();","bool r=(@o.v=h) is h;","if(none() is h){}","while(h is none()){}","note((none() is h)?\"y\":\"n\");","bool r=none()==@h;","bool r=@h!=none();","bool r=none() is null;","bool r=none() is none();"}){
CAPTURE(code);
CHECK(errors_of(types+code+"}").starts_with("3: "));
}
// Handles have no order and no sum.
for(const std::string code:{"bool r=@h<@h;","bool r=@h+@h;","bool r=@h&&null;","note((@h<@h)?\"y\":\"n\");"}){
CAPTURE(code);
CHECK(errors_of(types+code+"}").starts_with("3: Illegal operation on this datatype"));
}
}

TEST_CASE("a member of an object from a handle in parentheses is the member, not a handle")
{
// "Both operands must be handles when comparing identity" and "Not a valid reference": the @ went on to the member.
const std::string head=R"(
class size{int w=1;string name="size";size(){}size(int k){w=k;}bool opEquals(const size&in o){return w==o.w;}int opCmp(const size&in o){return w-o.w;}}
class part{int id;double d=1.5;bool b=true;string name="part";size s;size@ h=size(4);array<int> list={1,2};part(int k){id=k;}}
part@ made(int k){return part(k);}
void main(){part@ g=part(1);part@ h=part(2);part@ q=part(3);bool c=true;
)";
for(const std::string left:{"(@g=h)","(@h)","(@g=@h)","(c?@h:@g)","((@h))","(@g=(@h))"}){
std::string code=R"(
note(""+(L.id+q.id)+(L.id + 1)+(1+L.id)+(-L.id)+(L.id+L.id));
L.id=9;note(""+h.id);L.id+=4;L.id++;++L.id;note(""+h.id);L.id=2;
note(""+(L.d*2)+(L.id==2)+(L.id<1)+(L.b&&c)+(!L.b));
L.name="new";L.name+="er";note(h.name+"!"+L.name+(L.name=="newer"));
L.s=size(3);note(""+h.s.w+(L.s.w+1)+(L.s==q.s)+(L.s==size(3))+(L.s<size(4)));
L.s.w=5;note(h.s.w+L.s.name);
L.list[0]=8;L.list[1]++;note(""+(L.list[0]+1)+h.list[1]+L.list.length());
note(""+(L.h.w+1)+(c?L.id:3));
)";
for(std::size_t at;(at=code.find("L."))!=std::string::npos;)code.replace(at,1,left);
expect(head+code+"}","533-24 9 15 3truefalsetruefalse newer!newertrue 34falsetruetrue 5size 932 52");
}
expect(head+"note(\"\"+((@g=made(5)).id+q.id)+((@made(6)).id+1));(@g=made(5)).id=7;note(\"\"+g.id);}","87 7");
}

TEST_CASE("a function handle holds its object from the start, also when a destructor lets go of the object while the handle is made")
{
// The garbage collector does a little of its work when a function handle is made, before that held the object. The handle then led to freed memory.
for(const std::string handle:{"callback(target.hit)","made_by_host()"}){
CAPTURE(handle);
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterFuncdef("void callback()")>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("callback@ made_by_host()",asFUNCTION(+[]{
asIScriptModule* const module=asGetActiveContext()->GetFunction()->GetModule();
void* const target=*static_cast<void**>(module->GetAddressOfGlobalVar(module->GetGlobalVarIndexByName("target")));
return module->GetEngine()->CreateDelegate(module->GetTypeInfoByName("player")->GetMethodByName("hit"),target);
}),asCALL_CDECL)>=0);
for(asIScriptModule* module:zodiac_test::compile_in_every_form(fixture.engine,fixture.messages,R"(
int living=0,let_go=0,lost=0,hits=0;
final class player{string name="a name that does not fit into the string itself";player(){++living;}~player(){--living;}void hit(){if(name.length()==47)++hits;}}
class enemy{enemy@ friend;~enemy(){@target=null;}}
player@ target;
void main()
{
for(int i=0;i<20000;++i){
{enemy a;enemy b;@a.friend=b;@b.friend=a;}
if(target is null)@target=player();
callback@ handle=)"+handle+R"(;
if(target is null)++let_go;
if(living==0)++lost;
else handle();
}
}
)")){
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(module->GetFunctionByDecl("void main()"))>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
context->Release();
const auto value=[&](const char* name){return *static_cast<int*>(module->GetAddressOfGlobalVar(module->GetGlobalVarIndexByName(name)));};
CHECK(value("let_go")>0);
CHECK(value("lost")==0);
CHECK(value("hits")==20000);
}
}
}
