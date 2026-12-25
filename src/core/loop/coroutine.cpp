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
if(!scheduler_)return;
// The destructors of what it held may let go of the last handle.
add_ref();
scheduler_->cancel(*this);
release();
}
}
