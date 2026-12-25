// zodiac::testing::HookCell: one test hook point (ZODIAC_TEST_HOOKS trees only), a hook and its context armed together and taken
// together by the next call that gets there, which runs the hook once. The pair sits behind one atomic pointer, so a call that takes
// it always runs the hook with the context set with it, never with one a later set() stored (two atomics could pair the old hook
// with a newer context). Whoever takes a pair out of the cell, the call that runs it or a set() that replaces it, frees it.
#pragma once
#include <atomic>
#include <memory>

namespace zodiac::testing {
class HookCell{
public:
using Hook=void(*)(void*);
constexpr HookCell() noexcept=default;
HookCell(const HookCell&)=delete;
HookCell& operator=(const HookCell&)=delete;
~HookCell()
{
delete armed_.load(std::memory_order_relaxed);
}
// Arms hook with context (a null hook disarms), freeing a pair armed before and not yet taken. Allocation failure terminates:
// a test whose hook could not be armed cannot run as written.
void set(Hook hook,void* context) noexcept
{
const std::unique_ptr<const Pair> old(armed_.exchange(hook?new Pair{hook,context}:nullptr,std::memory_order_acq_rel));
}
// Takes the armed pair, if any, and runs its hook with its context.
void run() noexcept
{
if(const std::unique_ptr<const Pair> pair{armed_.exchange(nullptr,std::memory_order_acquire)})pair->hook(pair->context);
}
private:
struct Pair{
Hook hook;
void* context;
};
std::atomic<const Pair*> armed_{nullptr};
};
}
