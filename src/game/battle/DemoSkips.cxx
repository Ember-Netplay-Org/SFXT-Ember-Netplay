#include "game/battle/DemoSkips.hxx"

#include <cassert>

namespace sfxt::game {

DemoSkips* DemoSkips::s_owner = nullptr;

DemoSkips::~DemoSkips()
{
	if (s_owner == this) s_owner = nullptr;
}

void DemoSkips::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image)
{
	assert(!s_owner && "DemoSkips: one owner per process");
	if (!a.flow.introSkip.Present() && !a.flow.outroSkip.Present()) return;
	s_owner = this;
	if (a.flow.introSkip.Present()) {
		intro_ = Resolve(a.flow.introSkip.va, image);
		hooks.Attach(&intro_, reinterpret_cast<void*>(&IntroDetour), "flow.introSkip", a.flow.introSkip.prologue);
	}
	if (a.flow.outroSkip.Present()) {
		outro_ = Resolve(a.flow.outroSkip.va, image);
		hooks.Attach(&outro_, reinterpret_cast<void*>(&OutroDetour), "flow.outroSkip", a.flow.outroSkip.prologue);
	}
}

DemoSkips::FrameScope::FrameScope(DemoSkips& skips, bool skipIntro) : skips_(skips), outside_(skips.frame_)
{
	skips_.frame_ = Frame{true, skipIntro};
}

DemoSkips::FrameScope::~FrameScope()
{
	skips_.frame_ = outside_;
}

// The game's own answer unless the frame's decision skips: a battle nothing decided keeps the game's own Start.
int __fastcall DemoSkips::IntroDetour(void* self, void*)
{
	DemoSkips& owner = *s_owner;
	const int original = reinterpret_cast<CheckFn>(owner.intro_)(self);
	return owner.frame_.skipIntro ? 1 : original;
}

// Never one machine's LK on a frame GGPO plays; the game's own answer outside one.
int __fastcall DemoSkips::OutroDetour(void* self, void*)
{
	DemoSkips& owner = *s_owner;
	const int original = reinterpret_cast<CheckFn>(owner.outro_)(self);
	return owner.frame_.played ? 0 : original;
}

} // namespace sfxt::game
