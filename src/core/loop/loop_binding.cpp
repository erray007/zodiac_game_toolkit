// The script functions of the game loop (contract in scheduler.hpp): wait and yield. Native asCALL_CDECL functions, which find their
// scheduler through the engine's user data.
#include <core/loop/scheduler.hpp>
#include <angelscript.h>
#include <stdexcept>
#include <string>

namespace zodiac::loop {
namespace {
// Engine user data slot of the scheduler (Zodiac's own slots spell their owner).
constexpr asPWORD scheduler_slot=0x5A4C4F50;

// Only called by scripts, so a context is active.
Scheduler& active_scheduler() noexcept
{
return *static_cast<Scheduler*>(asGetActiveContext()->GetEngine()->GetUserData(scheduler_slot));
}
void wait(int milliseconds) noexcept
{
active_scheduler().wait(milliseconds,"wait");
}
void yield() noexcept
{
active_scheduler().wait(0,"yield");
}

void check(int result,const char* declaration)
{
if(result<0)throw std::runtime_error(std::string("cannot register \"")+declaration+"\" (angelscript error "+std::to_string(result)+")");
}
}

void register_loop(asIScriptEngine* engine,Scheduler& scheduler)
{
engine->SetUserData(&scheduler,scheduler_slot);
check(engine->RegisterGlobalFunction("void wait(int ms)",asFUNCTION(wait),asCALL_CDECL),"void wait(int ms)");
check(engine->RegisterGlobalFunction("void yield()",asFUNCTION(yield),asCALL_CDECL),"void yield()");
}
}
