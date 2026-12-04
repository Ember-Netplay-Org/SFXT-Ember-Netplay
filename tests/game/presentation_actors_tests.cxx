// PresentationActors (src/game/battle/PresentationActors): Decor::Detail::Actor and Field::Detail::Actor skip
// re-simulated frames; the stage's effect actors (DecorFx) and every other actor simulate.
#include <doctest/doctest.h>

#include "FakeEva.hxx"
#include "game/battle/PresentationActors.hxx"

using namespace sfxt::game;
using namespace sfxt::game::test;

namespace {
// DecorFx::Detail::Actor's vftables (design 8.g): they must simulate.
constexpr GameAddress kSteamDecorFx = 0xE3BCBC, kCommunityDecorFx = 0xE36C8C;
// Vfx::Impl::Container, an ordinary battle object.
constexpr GameAddress kSteamVfxContainer = 0xE3A3EC;
} // namespace

TEST_CASE("decor models run on live frames only, in both builds") {
	CHECK(RoleOf(0xE38C64, kSteamEffectBuild) == ResimRole::LiveFramesOnly);
	CHECK(RoleOf(0xE33C34, kCommunityEffectBuild) == ResimRole::LiveFramesOnly);
}

TEST_CASE("the stage's own actor runs on live frames only, in both builds") {
	CHECK(RoleOf(0xE377C4, kSteamEffectBuild) == ResimRole::LiveFramesOnly);
	CHECK(RoleOf(0xE32794, kCommunityEffectBuild) == ResimRole::LiveFramesOnly);
}

TEST_CASE("a presentation scope is the calling thread's, and nests") {
	CHECK_FALSE(PresentationScope::Inside());
	{
		const PresentationScope outer;
		{
			const PresentationScope inner;
			CHECK(PresentationScope::Inside());
		}
		CHECK(PresentationScope::Inside());
	}
	CHECK_FALSE(PresentationScope::Inside());
}

// Stage effect actors are presentation since 2026-12-04 (their pool entries are the stage's: EffectState.hxx).
TEST_CASE("stage effect actors run on live frames only; everything else simulates") {
	CHECK(RoleOf(kSteamDecorFx, kSteamEffectBuild) == ResimRole::LiveFramesOnly);
	CHECK(RoleOf(kCommunityDecorFx, kCommunityEffectBuild) == ResimRole::LiveFramesOnly);
	CHECK(RoleOf(kSteamVfxContainer, kSteamEffectBuild) == ResimRole::Simulate);
	CHECK(RoleOf(0xE33C34, kSteamEffectBuild) == ResimRole::Simulate); // another build's decor address means nothing here
}

TEST_CASE("a relocated image moves the table with it") {
	const EffectBuild moved = BuildAt(ExeBuild::Steam, 0x10000);
	CHECK(RoleOf(0xE38C64 + 0x10000, moved) == ResimRole::LiveFramesOnly);
	CHECK(RoleOf(0xE38C64, moved) == ResimRole::Simulate);
}
