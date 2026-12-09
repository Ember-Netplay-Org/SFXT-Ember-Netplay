#include "MockBattle.hxx"

#include "sf4e__StateHash.hxx"

#include <cstddef>
#include <cstdio>

namespace sfxt::netplay::testbed {

namespace {

constexpr std::int32_t kGround = 0;
constexpr std::int32_t kStageHalfWidth = 30000;
constexpr std::int32_t kWalkSpeed = 300;
constexpr std::int32_t kJumpSpeed = 1200;
constexpr std::int32_t kGravity = 80;
constexpr std::int32_t kReach = 2500;
constexpr std::int32_t kPushbox = 1500;
constexpr std::int32_t kHealth = 1000;

std::uint32_t NextRandom(std::uint32_t& state)
{
	state = state * 1664525u + 1013904223u;
	return state >> 8;
}

void HashBytes(sf4e::statehash::Hasher& hasher, const void* bytes, std::size_t size)
{
	const auto* p = static_cast<const std::uint8_t*>(bytes);
	for (std::size_t i = 0; i < size; ++i) hasher.U8(p[i]);
}

// Byte ranges of the world a scope leaves out of its hash.
struct Skip {
	std::size_t offset, size;
};

} // namespace

MockBattle::MockBattle(unsigned bugs) : bugs_(bugs), heapMarker_(std::make_unique<int>(0))
{
	world_.rng = 0x5eed1234u;
	world_.owner = reinterpret_cast<std::uintptr_t>(heapMarker_.get());
	// Like a clock read as the process starts: two copies never share one.
	static std::int32_t constructed = 0;
	world_.clock = ++constructed;
	StartRound();
}

void MockBattle::StartRound()
{
	world_.roundTimer = 99 * 60;
	world_.koAt = -1;
	world_.fightFrom = world_.frame + kIntroFrames;
	for (int p = 0; p < kFighters; ++p) {
		Fighter& f = world_.fighters[p];
		f = {};
		f.x = p % 2 == 0 ? -8000 : 8000;
		f.health = kHealth;
		f.facing = p % 2 == 0 ? 1 : -1;
	}
	flowKoFrame_ = -1;
}

bool MockBattle::PrepareSlots(int slots, std::string* why)
{
	if (slots <= 0) {
		if (why) *why = "no save slots asked for";
		return false;
	}
	slots_.assign(static_cast<std::size_t>(slots), Image{});
	return true;
}

MockBattle::Image MockBattle::Capture() const
{
	Image image;
	image.world = world_;
	image.flowKoFrame = flowKoFrame_;
	image.presentation = presentation_;
	return image;
}

bool MockBattle::Save(int slot, int frame)
{
	++calls_.saves;
	if (stateFailure_) return false;
	if (frame == refuseSaveOf_) {
		stateFailure_ = kSaveRefused;
		return false;
	}
	slots_.at(static_cast<std::size_t>(slot)) = Capture();
	return true;
}

bool MockBattle::Load(int slot)
{
	++calls_.loads;
	if (stateFailure_) return false;
	if (failLoadAfter_ >= 0 && world_.frame > failLoadAfter_) {
		stateFailure_ = kLoadFailed;
		return false;
	}
	const Image& image = slots_.at(static_cast<std::size_t>(slot));
	world_ = image.world;
	if (!(bugs_ & kBugFlowOutsideSave)) flowKoFrame_ = image.flowKoFrame;
	presentation_ = image.presentation;
	return true;
}

std::uint64_t MockBattle::Hash(const Image& image, HashScope scope) const
{
	Skip skips[2];
	int count = 0;
	if (!(bugs_ & kBugUnmaskedPointer)) skips[count++] = {offsetof(World, owner), sizeof(World::owner)};
	if (scope == HashScope::Peers && !(bugs_ & kBugUnmaskedClock)) {
		skips[count++] = {offsetof(World, clock), sizeof(World::clock)};
	}
	sf4e::statehash::Hasher hasher;
	const auto* world = reinterpret_cast<const std::uint8_t*>(&image.world);
	std::size_t at = 0;
	for (int i = 0; i < count; ++i) {
		HashBytes(hasher, world + at, skips[i].offset - at);
		at = skips[i].offset + skips[i].size;
	}
	HashBytes(hasher, world + at, sizeof(World) - at);
	if (!(bugs_ & kBugFlowOutsideSave)) hasher.I32(image.flowKoFrame);
	return hasher.Value();
}

std::uint64_t MockBattle::HashSlot(int slot, HashScope scope) const
{
	return Hash(slots_.at(static_cast<std::size_t>(slot)), scope);
}

std::uint64_t MockBattle::LiveHash(HashScope scope) const
{
	return Hash(Capture(), scope);
}

void MockBattle::Advance(const BattleFrame& frame, FramePass pass)
{
	if (onAdvance_) onAdvance_(world_.frame, pass);
	++calls_.advances;
	if (pass != FramePass::Live) ++calls_.resimulated;
	++callsSinceStart_;
	if (played_.size() <= static_cast<std::size_t>(world_.frame)) played_.resize(static_cast<std::size_t>(world_.frame) + 1);
	played_[static_cast<std::size_t>(world_.frame)] = frame.inputs;
	for (const SfxtInput& machine : frame.inputs.machine) {
		const bool padsGiven = machine.pad[0] != 0 || machine.pad[1] != 0;
		if (machine.prompt != 0 || (InputsIgnored() && padsGiven)) ++inputViolations_;
	}
	if (frame.decisions.introSkip) introSkips_.Note(world_.frame, pass);
	switch (frame.decisions.rematch) {
	case sf4e::rematch::Win::Run: break;
	case sf4e::rematch::Win::Hold:
		rematchHolds_.Note(world_.frame, pass);
		++world_.roundTimer; // the held frame does not count down
		break;
	case sf4e::rematch::Win::End:
		rematchEnds_.Note(world_.frame, pass);
		StartRound();
		break;
	}
	Simulate(frame.inputs);
}

void MockBattle::Decided::Note(int frame, FramePass pass)
{
	if (first < 0) first = frame;
	if (pass == FramePass::Live) ++live;
}

void MockBattle::Simulate(const FrameInputs& inputs)
{
	for (int p = 0; p < kFighters; ++p) {
		Fighter& f = world_.fighters[p];
		const std::uint16_t in = p < inputs.machines ? inputs.machine[p].pad[0] : 0;
		if (f.hitstun > 0) {
			--f.hitstun;
			f.vx = 0;
		} else {
			f.vx = ((in & kForward ? kWalkSpeed : 0) - (in & kBack ? kWalkSpeed : 0)) * f.facing;
			if ((in & kUp) && f.y == kGround) f.vy = kJumpSpeed;
			if ((in & kPunch) && f.attackFrames == 0) f.attackFrames = 12;
		}
		f.x += f.vx;
		if (f.x > kStageHalfWidth) f.x = kStageHalfWidth;
		if (f.x < -kStageHalfWidth) f.x = -kStageHalfWidth;
		f.y += f.vy;
		if (f.y > kGround) {
			f.vy -= kGravity;
		} else {
			f.y = kGround;
			f.vy = 0;
		}
	}

	// Grounded fighters cannot walk through their opponent.
	for (int duel = 0; duel < kFighters; duel += 2) {
		Fighter& f0 = world_.fighters[duel];
		Fighter& f1 = world_.fighters[duel + 1];
		const std::int32_t gap = f1.x - f0.x;
		if (f0.y == kGround && f1.y == kGround && gap < kPushbox && gap > -kPushbox) {
			const std::int32_t center = f0.x + gap / 2;
			const std::int32_t half = gap >= 0 ? kPushbox / 2 : -kPushbox / 2;
			f0.x = center - half;
			f1.x = center + half;
		}
	}

	for (int p = 0; p < kFighters; ++p) {
		Fighter& attacker = world_.fighters[p];
		Fighter& defender = world_.fighters[p ^ 1];
		attacker.facing = defender.x >= attacker.x ? 1 : -1;
		if (attacker.attackFrames == 0) continue;
		--attacker.attackFrames;
		const std::int32_t distance = defender.x > attacker.x ? defender.x - attacker.x : attacker.x - defender.x;
		if (attacker.attackFrames == 8 && distance < kReach && defender.hitstun == 0 && world_.koAt < 0) {
			std::int32_t damage = 40 + static_cast<std::int32_t>(NextRandom(world_.rng) % 20);
			if (bugs_ & kBugStateOutsideSave) damage += comboCounter_++ * 5;
			if (bugs_ & kBugReadsNonInput) damage += callsSinceStart_ % 3;
			defender.health = defender.health > damage ? defender.health - damage : 0;
			defender.hitstun = 18;
		}
	}

	if (desyncFrom_ >= 0 && world_.frame >= desyncFrom_ && world_.fighters[0].health > 1) --world_.fighters[0].health;
	if (world_.roundTimer > 0) --world_.roundTimer;
	++world_.frame;
	presentation_.animationClock += 1.0f / 60.0f;

	std::int32_t sideHealth[kSides] = {};
	bool knockedOut = false;
	for (int p = 0; p < kFighters; ++p) {
		sideHealth[p % kSides] += world_.fighters[p].health;
		knockedOut = knockedOut || world_.fighters[p].health == 0;
	}
	if (world_.koAt < 0 && (knockedOut || world_.roundTimer == 0)) {
		world_.koAt = world_.frame;
		++world_.roundsWon[sideHealth[0] >= sideHealth[1] ? 0 : 1];
	}
	// The round flow reacts to the battle's KO a little later, as SFxT's does.
	if (flowKoFrame_ < 0 && world_.koAt >= 0 && world_.frame - world_.koAt >= 2) flowKoFrame_ = world_.koAt;
	if (world_.koAt >= 0 && world_.frame - world_.koAt >= kKoBreakFrames) StartRound();
}

std::string MockBattle::DescribeDifference(int tagA, int tagB) const
{
	const auto a = kept_.find(tagA), b = kept_.find(tagB);
	if (a == kept_.end() || b == kept_.end()) return "no kept image";
	struct Region {
		const char* name;
		const void* left;
		const void* right;
		std::size_t size;
	};
	const Region regions[] = {
		{"world", &a->second.world, &b->second.world, sizeof(World)},
		{"flow", &a->second.flowKoFrame, &b->second.flowKoFrame, sizeof(std::int32_t)},
		{"presentation", &a->second.presentation, &b->second.presentation, sizeof(Presentation)},
	};
	std::string out;
	for (const Region& region : regions) {
		const auto* left = static_cast<const std::uint8_t*>(region.left);
		const auto* right = static_cast<const std::uint8_t*>(region.right);
		for (std::size_t i = 0; i < region.size;) {
			if (left[i] == right[i]) {
				++i;
				continue;
			}
			std::size_t end = i;
			while (end < region.size && left[end] != right[end]) ++end;
			char range[64];
			std::snprintf(range, sizeof(range), "%s%s+0x%zx..0x%zx", out.empty() ? "" : " ", region.name, i, end);
			out += range;
			i = end;
		}
	}
	return out;
}

} // namespace sfxt::netplay::testbed
