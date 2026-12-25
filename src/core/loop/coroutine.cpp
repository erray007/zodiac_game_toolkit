// The coroutine object (contract in coroutine.hpp).
#include <core/loop/coroutine.hpp>
#include <core/loop/scheduler.hpp>
#include <core/types/dictionary.hpp>
#include <angelscript.h>

namespace zodiac::loop {
Coroutine::~Coroutine()
{
// Only one that was never started still has them.
if(function_)function_->Release();
if(args_)args_->release();
}

void Coroutine::cancel() noexcept
{
// The last handle may go meanwhile, in a destructor of something the coroutine held. The scheduler's own reference goes last.
if(scheduler_)scheduler_->cancel(*this);
}
}
