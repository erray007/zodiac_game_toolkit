// The engine's context pool (see script_calls.hpp for the contract).
#include <core/types/script_calls.hpp>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <stdexcept>

namespace zodiac {
namespace {
// Engine user data slot of the pool (Zodiac's own slots spell their owner).
constexpr asPWORD context_pool_slot=0x5A435458;
struct ContextPool {
std::mutex lock;
asIScriptContext* idle[context_pool_limit]={};
int count=0;
std::atomic<std::uint64_t> created{0};
};
asIScriptContext* request_context(asIScriptEngine* engine,void* parameter)
{
auto* pool=static_cast<ContextPool*>(parameter);
{
const std::lock_guard<std::mutex> hold(pool->lock);
if(pool->count>0)return pool->idle[--pool->count];
}
asIScriptContext* context=engine->CreateContext();
if(context){
// CreateContext counted the engine for the context; a pooled context must not keep the engine alive (see the contract).
engine->Release();
pool->created.fetch_add(1,std::memory_order_relaxed);
}
return context;
}
// Releases a context the pool made: its destructor releases the engine once more.
void release_context(asIScriptEngine* engine,asIScriptContext* context)
{
engine->AddRef();
context->Release();
}
void return_context(asIScriptEngine* engine,asIScriptContext* context,void* parameter)
{
if(!context)return;
auto* pool=static_cast<ContextPool*>(parameter);
if(context->Unprepare()>=0){
const std::lock_guard<std::mutex> hold(pool->lock);
if(pool->count<context_pool_limit){
pool->idle[pool->count++]=context;
return;
}
}
release_context(engine,context);
}
// The engine's destructor, through its user data cleanup: the idle contexts go, then the pool.
void cleanup_pool(asIScriptEngine* engine)
{
auto* pool=static_cast<ContextPool*>(engine->GetUserData(context_pool_slot));
if(!pool)return;
for(int at=0;at<pool->count;++at)release_context(engine,pool->idle[at]);
delete pool;
}
}

void install_context_pool(asIScriptEngine* engine)
{
if(engine->GetUserData(context_pool_slot))return;
auto* pool=new ContextPool();
engine->SetUserData(pool,context_pool_slot);
engine->SetEngineUserDataCleanupCallback(cleanup_pool,context_pool_slot);
if(engine->SetContextCallbacks(request_context,return_context,pool)<0)throw std::runtime_error("cannot set the context callbacks");
}

std::uint64_t context_pool_created(asIScriptEngine* engine) noexcept
{
const auto* pool=static_cast<const ContextPool*>(engine->GetUserData(context_pool_slot));
return pool?pool->created.load(std::memory_order_relaxed):0;
}
}
