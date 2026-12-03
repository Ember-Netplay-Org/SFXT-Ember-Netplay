#include "lab/LabProbe.hxx"

#include <algorithm>
#include <chrono>

namespace sfxt::lab {
namespace {

// Vfx::Impl::Container's two live lists (EMBER_EFFECTS_ROLLBACK.md 1.3): MSVC std::list<shared_ptr<Object>>, 12 bytes
// each ({allocator word, head node, size}); a node is {next, prev, shared_ptr {object, count}}.
constexpr std::size_t kLiveLists[] = {0x87C, 0x888};
constexpr std::size_t kListHead = 4, kListSize = 8, kNodeNext = 0, kNodePrev = 4, kNodeObject = 8;
constexpr std::uint32_t kMostListed = 1024; // a container holds at most 128; more is not a list
constexpr int kSpawnIdSlot = 13;              // Vfx::Impl::Actor slot 13: the spawn id Container slot 7 compares

template <class T> T At(const void* base, std::size_t offset) {
	return *reinterpret_cast<const T*>(static_cast<const std::uint8_t*>(base) + offset);
}

std::int32_t SpawnId(void* object) {
	using Getter = std::int32_t(__thiscall*)(void*);
	return reinterpret_cast<Getter>((*static_cast<void***>(object))[kSpawnIdSlot])(object);
}

// One list: its objects counted, those above `hi` too. False when it does not walk as a list.
bool CountList(const void* list, std::int32_t hi, VfxCensus& c) {
	const auto* head = At<const std::uint8_t*>(list, kListHead);
	const std::uint32_t size = At<std::uint32_t>(list, kListSize);
	if (!head || size > kMostListed) return false;
	std::uint32_t walked = 0;
	for (const std::uint8_t* node = At<const std::uint8_t*>(head, kNodeNext); node != head; node = At<const std::uint8_t*>(node, kNodeNext)) {
		if (!node || walked > size || At<const std::uint8_t*>(At<const std::uint8_t*>(node, kNodeNext), kNodePrev) != node) return false;
		if (void* object = At<void*>(node, kNodeObject)) {
			++c.listed;
			c.above += SpawnId(object) > hi ? 1 : 0;
		}
		++walked;
	}
	return walked == size;
}

double MsSince(std::chrono::steady_clock::time_point start) {
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

VfxCensus CountVfx(const game::BattleSystem& s, std::int32_t hi) {
	VfxCensus c;
	s.ForEachObject([&](void* object) {
		if (!s.Is(object, s.Addresses().objects.vfxContainer)) return;
		++c.containers;
		for (const std::size_t list : kLiveLists) c.readable = CountList(static_cast<std::uint8_t*>(object) + list, hi, c) && c.readable;
	});
	return c;
}

LabProbe::LabProbe(battle::GameBattle& game, LabClock& clock, netplay::LogSink log, bool x1)
	: game_(game), clock_(clock), log_(std::move(log)), x1_(x1) {}

void LabProbe::Begin(void* system, const game::BattleAddresses& addresses) {
	system_ = system;
	addresses_ = &addresses;
	depths_ = {};
	loads_ = 0;
	replaying_ = -1;
	liveKeys_ = {};
	danglingLogged_ = 0;
	unreadableLogged_ = false;
}

VfxCensus LabProbe::Census(std::int32_t hi) const {
	return CountVfx(View(), hi);
}

bool LabProbe::Save(int slot, int frame) {
	const auto start = std::chrono::steady_clock::now();
	const bool saved = game_.Save(slot, frame);
	clock_.Save(MsSince(start));
	if (saved && replaying_ < 0) liveKeys_ = {liveKeys_[1], game_.SavedKey(slot)};
	if (x1_ && saved) {
		const game::FrameKey key = game_.SavedKey(slot);
		const VfxCensus c = Census(static_cast<std::int32_t>(key.hi));
		netplay::Logf(log_, "x1: save %d key {%u,%d} vfx %d stamped-after %d%s", frame, key.lo, static_cast<std::int32_t>(key.hi),
		              c.listed, c.above, c.readable ? "" : " (a list did not walk)");
	}
	return saved;
}

bool LabProbe::Load(int slot) {
	EndCheck();
	const VfxCensus before = x1_ ? Census(0) : VfxCensus{};
	const auto start = std::chrono::steady_clock::now();
	const bool loaded = game_.Load(slot);
	clock_.Load(MsSince(start));
	++loads_;
	replaying_ = 0;
	if (x1_ && loaded) {
		const game::FrameKey key = game_.SavedKey(slot);
		const VfxCensus after = Census(static_cast<std::int32_t>(key.hi));
		netplay::Logf(log_, "x1: restore %u killed %d kept %d dangling %d", key.lo, before.listed - after.listed, after.listed,
		              after.above);
		if (after.above > 0 && danglingLogged_++ < 20)
			netplay::Logf(log_, "x1: DANGLING: %d live Vfx objects born after the restored frame %u (hi %d)", after.above, key.lo,
			              static_cast<std::int32_t>(key.hi));
		if (!after.readable && !unreadableLogged_) {
			unreadableLogged_ = true;
			netplay::Logf(log_, "x1: a Vfx container's live list did not walk as a std::list: the census is partial");
		}
	}
	return loaded;
}

void LabProbe::Advance(const netplay::FrameInputs& inputs, netplay::FramePass pass) {
	if (pass == netplay::FramePass::Live) EndCheck();
	else if (replaying_ >= 0) ++replaying_;
	game_.Advance(inputs, pass);
}

// A check's replays are over (the next live frame or the next load): one check of that depth.
void LabProbe::EndCheck() {
	if (replaying_ < 0) return;
	Depth& d = depths_[static_cast<std::size_t>(std::clamp(replaying_, 0, kMaxDepth))];
	++d.checks;
	d.frames += static_cast<std::uint64_t>(replaying_);
	replaying_ = -1;
}

} // namespace sfxt::lab
