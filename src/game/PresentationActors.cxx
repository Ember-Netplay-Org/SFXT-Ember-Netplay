#include "PresentationActors.hxx"

#include <cstring>

namespace sfxt::game {

#if defined(_WIN32) && defined(_M_IX86)
namespace {
// Set once by BindPresentationHooks: a detour has no other way to reach its owner. The game thread only.
EffectBuild g_build;
ActorUpdate g_update;
bool g_resimulating;
} // namespace

void BindPresentationHooks(const EffectBuild& rebased, ActorUpdate update) {
	g_build = rebased;
	g_update = update;
}

void SetResimulating(bool resimulating) { g_resimulating = resimulating; }

int __fastcall ActorUpdateShim(void* actor, void*, float dt) {
	if (g_resimulating) {
		GameAddress vftable;
		std::memcpy(&vftable, actor, sizeof vftable);
		if (RoleOf(vftable, g_build) == ResimRole::LiveFramesOnly) return 0;
	}
	return g_update(actor, dt);
}
#endif

} // namespace sfxt::game
