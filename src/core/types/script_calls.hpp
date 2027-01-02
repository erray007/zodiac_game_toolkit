// Native code calling script functions back (array<T>'s callback sort, find and opEquals; dictionary's sort), and the engine's
// context pool.
// Contract:
// - ScriptCalls(engine, unfinished) runs script functions on the active context, nested with PushState, when it belongs to
//   engine (the scriptarray add-on's way, no context made), otherwise on a context of the engine's pool (RequestContext). The
//   first call that does not finish stops the work (ok() false, prepare() and execute() refuse) and is passed on when the object
//   goes away, after the nested state is popped or the context given back:
//   - an exception is raised again on the active context with the same text, byte for byte (newlines included);
//   - an abort aborts the caller: the same context when nested, otherwise the active one;
//   - a suspended call is aborted and its function prepared again, which cleans its frames up and clears the suspend and abort
//     requests (PopState and Unprepare refuse a suspended context, and the requests would stop the caller), and raises
//     unfinished;
//   - a function that cannot be prepared raises "the script function cannot be called"; no context at all "out of memory".
//   A crash is raised again right behind the nested call. Native code that makes nested calls of its own must do the same: until the
//   exception is raised, the engine takes a request to abort from a destructor for one that came before it, and the script then ends
//   as aborted, its crash unreported. Only a request that already came behind the crash, out of its clean-up, keeps its place. The
//   same holds for native code that runs a script on a context of its own: it may give the context back, which cleans the crashed
//   stack up, before it raises the exception again, and an exit() or a cancel out of that clean-up does not hide the crash.
//   An exception in a nested call is caught by the caller only, and its frame is cleaned up once: Zodiac's AngelScript patch
//   (cmake/patches/angelscript-nested-exception.patch) makes FindExceptionTryCatch stop at the nested call's marker; before
//   it, a try block in the caller made AngelScript clean the nested call's frame up twice (heap corruption). So
//   asIScriptContext::WillExceptionBeCaught reports false for an exception in a nested call that only the outer caller will
//   catch (Zodiac never asks it; an exception callback or a debugger built on it must expect that).
// - install_context_pool(engine) gives the engine a context pool through SetContextCallbacks, so RequestContext (ScriptCalls
//   without a nestable active context, AngelScript's own calls of script constructors, destructors and opAssign, dictionary
//   sort from C++) reuses a context instead of creating and destroying one per call. Per engine (engine user data), at most
//   context_pool_limit idle contexts, behind a mutex: a context is handed to one caller at a time, whichever thread asks, and
//   AngelScript ties a context to a thread only while it executes. A context is given back unprepared; one that cannot be
//   unprepared, or above the limit, is released. Pooled contexts do not keep the engine alive (the pool gives back the
//   reference CreateContext adds, and takes it again around each release), so ShutDownAndRelease destroys the engine, whose user
//   data cleanup then releases the idle contexts. ShutDownAndRelease clears the callbacks first: a pooled context still in use
//   then must not be given back afterwards (nothing does: shutdown runs with no script call active).
//   Pairing rule: a context from RequestContext goes back through ReturnContext, never Release: with the pool's reference trick,
//   a Release of one releases the engine one time too many and destroys it early. Every caller pairs them (ScriptCalls, and
//   AngelScript's own as_module.cpp, as_scriptobject.cpp and as_scriptengine.cpp); the plugin ABI hands out no engine.
// - context_pool_created(engine) counts the contexts the pool has made (for tests); 0 without a pool.
#pragma once
#include <angelscript.h>
#include <core/types/script_guard.hpp>
#include <cstdint>
#include <string>

namespace zodiac {
constexpr int context_pool_limit=8;
// Throws std::runtime_error when the engine refuses the callbacks.
void install_context_pool(asIScriptEngine* engine);
std::uint64_t context_pool_created(asIScriptEngine* engine) noexcept;

// Keeps a counted object alive in a function that uses it again after script code has run: a constructor, a destructor or a comparison can
// drop the last handle to the array or dictionary whose method runs it. AngelScript holds the object of a method only for script classes.
template<class T> class Held{
public:
explicit Held(const T* object) noexcept:object_(object)
{
if(object_)object_->add_ref();
}
~Held()
{
if(object_)object_->release();
}
Held(const Held&)=delete;
Held& operator=(const Held&)=delete;
private:
const T* object_;
};

class ScriptCalls {
public:
ScriptCalls(asIScriptEngine* engine,const char* unfinished) noexcept:engine_(engine),unfinished_(unfinished)
{
asIScriptContext* active=asGetActiveContext();
if(active&&active->GetEngine()==engine&&active->PushState()>=0){
context_=active;
nested_=true;
}else{
context_=engine->RequestContext();
if(!context_)fail("out of memory");
}
}
~ScriptCalls()
{
if(context_){
if(nested_)context_->PopState();
else engine_->ReturnContext(context_);
}
if(aborted_){
if(asIScriptContext* caller=nested_?context_:asGetActiveContext())caller->Abort();
}else if(failed_){
raise_script_exception(error_.empty()&&lost_text_?"out of memory":error_.c_str());
}
}
ScriptCalls(const ScriptCalls&)=delete;
ScriptCalls& operator=(const ScriptCalls&)=delete;
bool ok() const noexcept {return !failed_&&!aborted_;}
asIScriptContext* context() const noexcept {return context_;}
bool prepare(asIScriptFunction* function) noexcept
{
if(!ok())return false;
if(context_->Prepare(function)>=0){
function_=function;
return true;
}
fail("the script function cannot be called");
return false;
}
bool execute() noexcept
{
const int result=context_->Execute();
if(result==asEXECUTION_FINISHED)return true;
if(result==asEXECUTION_ABORTED){
aborted_=true;
}else if(result==asEXECUTION_EXCEPTION){
const char* text=context_->GetExceptionString();
fail(text?text:"");
}else{
if(result==asEXECUTION_SUSPENDED){
context_->Abort();
if(context_->Prepare(function_)<0)context_->Unprepare();
}
fail(unfinished_);
}
return false;
}
private:
void fail(const char* text) noexcept
{
if(!ok())return;
failed_=true;
try{
error_=text;
}
catch(...){
lost_text_=true;
}
}
asIScriptEngine* engine_;
const char* unfinished_;
asIScriptContext* context_=nullptr;
// The function prepared last.
asIScriptFunction* function_=nullptr;
bool nested_=false;
bool failed_=false;
bool aborted_=false;
bool lost_text_=false;
std::string error_;
};
}
