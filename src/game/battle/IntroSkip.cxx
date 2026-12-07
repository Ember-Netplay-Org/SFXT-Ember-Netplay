#include "game/battle/IntroSkip.hxx"

#include <cassert>

namespace sfxt::game {

IntroSkip* IntroSkip::s_owner = nullptr;

IntroSkip::~IntroSkip()
{
	if (s_owner == this) s_owner = nullptr;
}

void IntroSkip::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image)
{
	assert(!s_owner && "IntroSkip: one owner per process");
	if (!a.flow.introSkip.Present()) return;
	s_owner = this;
	original_ = Resolve(a.flow.introSkip.va, image);
	hooks.Attach(&original_, reinterpret_cast<void*>(&CheckDetour), "flow.introSkip", a.flow.introSkip.prologue);
}

IntroSkip::FrameScope::FrameScope(IntroSkip& intro, bool skipIntro) : intro_(intro), outside_(intro.skip_)
{
	intro_.skip_ = skipIntro;
}

IntroSkip::FrameScope::~FrameScope()
{
	intro_.skip_ = outside_;
}

// The game's own answer unless the frame's decision skips: the original's side effects (the step's getter and its
// shared_ptr release) stay the game's, and a battle nothing decided keeps the game's own Start.
int __fastcall IntroSkip::CheckDetour(void* self, void*)
{
	IntroSkip& owner = *s_owner;
	const int original = reinterpret_cast<CheckFn>(owner.original_)(self);
	return owner.skip_ ? 1 : original;
}

} // namespace sfxt::game
