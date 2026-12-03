#include "game/battle/HashMasks.hxx"

#include <algorithm>
#include <cassert>

#include "game/battle/FighterTail.hxx"
#include "game/battle/MotionTracks.hxx"
#include "game/battle/ProjectileFacing.hxx"

namespace sfxt::game {
namespace {

// FRaccie's GameplayStates numbered a memento's bytes from its +4 (he dropped its vftable word); one word of his list.
constexpr ByteRange HisWord(std::uint32_t his) {
	return {his + 4, his + 8};
}
constexpr ByteRange HisRange(std::uint32_t begin, std::uint32_t end) {
	return {begin + 4, end + 4};
}

constexpr const char* kPerMachine =
	"heap and image pointers and fields left uninitialised: equal in one process, never between two (FRaccie's PC/Deck "
	"frame-0 diff)";
constexpr ByteRange kWhole[] = {kWholeEntry};

// Chara::Detail::Actor, the fighter (his "Chara@Battle@SFTK@XG@@" rows; the coordinator was excluded from them).
constexpr ByteRange kFighterPose[] = {HisRange(0x12C, 0x1A2C)};
constexpr ByteRange kFighterComponentTable[] = {{0x1BF8, 0x1C10}}; // six words (src/sfxt/Sfxt.hxx kFighterComponentTable)
constexpr ByteRange kFighterPerMachine[] = {
	HisWord(0x128),  HisWord(0x1B00), HisWord(0x1B20), HisWord(0x1B40), HisWord(0x1BD4), HisWord(0x1BDC), HisWord(0x1BE0),
	HisWord(0x1C0C), HisWord(0x1C84), HisWord(0x1C88), HisWord(0x1C8C), HisWord(0x1E98), HisWord(0x1FF0), HisWord(0x203C),
	HisWord(0x2040), HisWord(0x2044), HisWord(0x207C), HisWord(0x2080), HisWord(0x20CC), HisWord(0x20D0), HisWord(0x211C),
	HisWord(0x2120), HisWord(0x216C), HisWord(0x2170), HisWord(0x21BC), HisWord(0x21CC), HisWord(0x257C), HisWord(0x2580),
	HisWord(0x25AC), HisWord(0x260C), HisWord(0x263C), HisWord(0x28CC),
};
constexpr MaskGroup kFighter[] = {
	{MaskScope::Both, MaskWhen::Always, kFighterPose,
	 "the animation pose and bone matrices: render state a resimulation does not reproduce and gameplay does not read "
	 "(FRaccie: 12000 frames, 21 rollbacks; also 1 ULP apart between Windows and Proton)"},
	{MaskScope::Both, MaskWhen::Always, kFighterComponentTable,
	 "the component table: pointers into the memento's own buffer, so an entry's own address"},
	{MaskScope::PeersOnly, MaskWhen::Always, kFighterPerMachine, kPerMachine},
};

// Projectile::Detail::Actor (his "Actor@Detail@Projectile" rows, and SkipCameraRows).
constexpr ByteRange kProjectileCameraRows[] = {HisRange(net::kProjectileRowsBegin, net::kProjectileRowsEnd)};
constexpr ByteRange kProjectilePerMachine[] = {
	HisWord(0xBC),  HisWord(0xC0),  HisWord(0xEC),  HisWord(0x164), HisWord(0x168), HisWord(0x16C),
	HisWord(0x204), HisWord(0x378), HisWord(0x4D0), HisWord(0x51C), HisWord(0x520), HisWord(0x56C),
};
constexpr MaskGroup kProjectile[] = {
	{MaskScope::Both, MaskWhen::FacesCamera, kProjectileCameraRows,
	 "matrix rows 0..2 of a projectile facing the camera: the camera's render product (R26, ProjectileFacing.hxx)"},
	{MaskScope::PeersOnly, MaskWhen::Always, kProjectilePerMachine, kPerMachine},
};

// Team::Detail::Actor and Vfx::PostEffectActor: one word each (his "Team@Battle" and "PostEffectActor@Vfx" rows).
constexpr ByteRange kHisWordC[] = {HisWord(0xC)};
constexpr MaskGroup kOneWordPerMachine[] = {{MaskScope::PeersOnly, MaskWhen::Always, kHisWordC, kPerMachine}};

// Whole classes (his blanked classes, R66, and the input director he never reached).
constexpr MaskGroup kCamera[] = {{MaskScope::Both, MaskWhen::Always, kWhole,
                                  "the camera: render state a resimulation leaves a few ULP off (ROLLBACK_STABILITY 4c)"}};
constexpr MaskGroup kAi[] = {{MaskScope::PeersOnly, MaskWhen::Always, kWhole,
                              "the CPU player's own state, each machine's (FRaccie blanked it between peers)"}};
constexpr MaskGroup kTraining[] = {{MaskScope::PeersOnly, MaskWhen::Always, kWhole,
                                    "the training options, each machine's own (FRaccie blanked it between peers)"}};
constexpr MaskGroup kProjectileManager[] = {
	{MaskScope::PeersOnly, MaskWhen::Always, kWhole,
	 "R66: hashed in one process; between peers once package B5 lists its per-machine words"}};
constexpr MaskGroup kVfxContainer[] = {
	{MaskScope::PeersOnly, MaskWhen::Always, kWhole,
	 "its arena of pooled effects holds heap pointers (FRaccie blanked it); hashed in one process, where R13's kills show"}};
constexpr MaskGroup kInputRings[] = {
	{MaskScope::PeersOnly, MaskWhen::Always, kWhole,
	 "its pad rings were never in FRaccie's proven peer sum (his walk did not reach them): unproven between peers"}};

// The gap regions (BattleExtras.hxx), in their saved bytes.
constexpr auto kTailLive = [] {
	std::array<ByteRange, std::size(net::kFighterTailLive)> live{};
	for (std::size_t i = 0; i < live.size(); ++i) {
		live[i] = {static_cast<std::uint32_t>(net::kFighterTailLive[i].begin - net::kFighterTailBegin),
		           static_cast<std::uint32_t>(net::kFighterTailLive[i].end - net::kFighterTailBegin)};
	}
	return live;
}();
constexpr ByteRange kMotionActionWords[] = {{static_cast<std::uint32_t>(kMotionAction - kMotionBegin),
                                             static_cast<std::uint32_t>(kMotionAction - kMotionBegin + kMotionActionSize)}};
constexpr auto kTrackWords = [] {
	std::array<ByteRange, net::kMotionTracks> tracks{};
	for (std::size_t i = 0; i < tracks.size(); ++i) {
		const auto at = static_cast<std::uint32_t>(net::MotionTrackOffset(i));
		tracks[i] = {at, at + static_cast<std::uint32_t>(sizeof(net::TrackWords))};
	}
	return tracks;
}();
constexpr MaskGroup kTailGroups[] = {
	{MaskScope::Both, MaskWhen::Always, kTailLive,
	 "the live words no restore writes (FighterTail.hxx: vf3's list, the state machine, the hit vector, the memento ring)"}};
constexpr MaskGroup kMotionGroups[] = {
	{MaskScope::Both, MaskWhen::Always, kMotionActionWords, "the current Action shared_ptr, which no restore writes"},
	{MaskScope::PeersOnly, MaskWhen::Always, kTrackWords,
	 "the 80 track shared_ptrs: heap pointers set once per battle (MotionTracks.hxx)"}};
constexpr RegionMask kRegions[] = {{RegionKind::FighterTail, kTailGroups}, {RegionKind::Motion, kMotionGroups}};

} // namespace

std::array<ClassMask, kMaskedClasses> ClassMasks(const BattleAddresses& a) {
	const auto& o = a.objects;
	return {{
		{o.charaActor, "Chara::Detail::Actor", kFighter},
		{o.projectileActor, "Projectile::Detail::Actor", kProjectile},
		{o.teamActor, "Team::Detail::Actor", kOneWordPerMachine},
		{o.postEffectActor, "Vfx::PostEffectActor", kOneWordPerMachine},
		{o.viewDirector, "View::Director", kCamera},
		{o.aiActor, "AI::Detail::Actor", kAi},
		{o.trainingDirector, "Training::Director", kTraining},
		{o.projectileManager, "Projectile::Detail::Manager", kProjectileManager},
		{o.vfxContainer, "Vfx::Impl::Container", kVfxContainer},
		{a.input.detailDirector, "Input::Detail::Director", kInputRings},
		// Hashed whole in both scopes, as FRaccie's sum hashed them.
		{o.charaCoordinator, "Chara::Detail::Coordinator", {}},
		{o.projectileCoordinator, "Projectile::Detail::Coordinator", {}},
		{o.vfxActor, "Vfx::Impl::Actor", {}},
		{o.itemActor, "ItemActor", {}},
		{o.itemBlrMask, "ItemActor_BLR_Mask", {}},
		{o.itemBlrClaw, "ItemActor_BLR_Claw", {}},
		{o.itemCdyKnife, "ItemActor_CDY_Knife", {}},
		{o.timeDirector, "Time::Director", {}},
		{o.matchDirector, "Match::Director", {}},
		{o.rankDirector, "Rank::Director", {}},
		{o.replayDirector, "Replay::Director", {}},
		{o.blackOutDirector, "BlackOut::Director", {}},
	}};
}

std::span<const RegionMask> RegionMasks() {
	return kRegions;
}

std::size_t HashedParts(std::span<const MaskGroup> groups, HashScope scope, bool facesCamera, ByteRange entry,
                        std::span<ByteRange, kMaxHashedParts> parts) {
	// At most one part more than there are masked ranges.
	std::array<ByteRange, kMaxHashedParts - 1> masked;
	std::size_t count = 0;
	for (const MaskGroup& group : groups) {
		if (group.scope == MaskScope::PeersOnly && scope != HashScope::Peers) continue;
		if (group.when == MaskWhen::FacesCamera && !facesCamera) continue;
		for (const ByteRange& r : group.ranges) {
			const ByteRange clipped{std::max(r.begin, entry.begin), std::min(r.end, entry.end)};
			if (clipped.begin >= clipped.end) continue;
			assert(count < masked.size() && "a mask row with more ranges than kMaxHashedParts - 1");
			if (count < masked.size()) masked[count++] = clipped;
		}
	}
	std::sort(masked.begin(), masked.begin() + count, [](ByteRange x, ByteRange y) { return x.begin < y.begin; });
	std::size_t written = 0;
	std::uint32_t at = entry.begin;
	for (std::size_t i = 0; i < count; ++i) {
		if (masked[i].begin > at) parts[written++] = {at, masked[i].begin};
		at = std::max(at, masked[i].end);
	}
	if (at < entry.end) parts[written++] = {at, entry.end};
	return written;
}

} // namespace sfxt::game
