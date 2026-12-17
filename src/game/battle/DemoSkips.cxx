#include "game/battle/DemoSkips.hxx"

#include <cassert>

namespace sfxt::game {

DemoSkips* DemoSkips::s_owner = nullptr;

DemoSkips::~DemoSkips()
{
	if (s_owner == this) s_owner = nullptr;
}

template <DemoSkips::Check which>
int __fastcall DemoSkips::Detour(void* self, void*)
{
	const DemoSkips& owner = *s_owner;
	const int original = reinterpret_cast<CheckFn>(owner.original_[which])(self);
	if (!owner.frame_.played) return original;
	return (which == Intro || which == Floor) && owner.frame_.skipScene;
}

template <DemoSkips::Check which>
void DemoSkips::Attach(HookSet& hooks, const void* image, const Code& code, const char* name)
{
	if (!code.Present()) return;
	s_owner = this;
	original_[which] = Resolve(code.va, image);
	hooks.Attach(&original_[which], reinterpret_cast<void*>(&Detour<which>), name, code.prologue);
}

void DemoSkips::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image)
{
	assert(!s_owner && "DemoSkips: one owner per process");
	Attach<Intro>(hooks, image, a.flow.introSkip, "flow.introSkip");
	Attach<Floor>(hooks, image, a.flow.floorSkip, "flow.floorSkip");
	Attach<RoundResult>(hooks, image, a.flow.roundResultSkip, "flow.roundResultSkip");
	Attach<MatchResult>(hooks, image, a.flow.matchResultSkip, "flow.matchResultSkip");
	Attach<Outro>(hooks, image, a.flow.outroSkip, "flow.outroSkip");
	Attach<OutroStart>(hooks, image, a.flow.outroStart, "flow.outroStart");
}

DemoSkips::FrameScope::FrameScope(DemoSkips& skips, bool skipScene) : skips_(skips), outside_(skips.frame_)
{
	skips_.frame_ = Frame{true, skipScene};
}

DemoSkips::FrameScope::~FrameScope()
{
	skips_.frame_ = outside_;
}

} // namespace sfxt::game
