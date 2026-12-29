// SignalsHeld and BrokenPipeHeld on Windows (see platform/signals_held.hpp), which has nothing to hold.
#include <platform/signals_held.hpp>

namespace zodiac::platform {
SignalsHeld::SignalsHeld() noexcept
{
}

SignalsHeld::~SignalsHeld()
{
}

BrokenPipeHeld::BrokenPipeHeld() noexcept
{
}

BrokenPipeHeld::~BrokenPipeHeld()
{
}
}
