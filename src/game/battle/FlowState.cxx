#include "game/battle/FlowState.hxx"

#include <algorithm>
#include <cstring>

namespace sfxt::game {
namespace {

constexpr std::size_t kScene = 0x20, kPending = 0x38, kRequest = 0x74;
constexpr std::size_t kRoundFlags = 0x9C;
constexpr std::uint32_t kRoundRunning = 0x10000;
// The request is an MSVC std::string of that era: allocator word, the text inline at +4 while the capacity (+0x18) is
// 15, else a heap pointer there. Scene names are short, so the text is always inline; a heap one is never copied.
constexpr std::size_t kRequestCapacity = 0x18;
constexpr std::uint32_t kInlineCapacity = 15;

template <class T> T Read(const std::uint8_t* at) {
	T value;
	std::memcpy(&value, at, sizeof value);
	return value;
}

bool Inline(const std::uint8_t* request) {
	return Read<std::uint32_t>(request + kRequestCapacity) == kInlineCapacity;
}

} // namespace

const char* Describe(FlowBind result) {
	switch (result) {
	case FlowBind::Bound: return "bound";
	case FlowBind::NoMachine: return "the battle has no scene machine";
	case FlowBind::NoMatchDirector: return "the battle has no match director";
	}
	return "";
}

const char* Describe(FlowRestore result) {
	switch (result) {
	case FlowRestore::Restored: return "restored";
	case FlowRestore::NotSaved: return "the slot holds no save";
	case FlowRestore::NotAFightFrame: return "the slot was saved outside the Fight scene";
	case FlowRestore::NoFightScene: return "out of Fight with no Fight request to switch back with";
	case FlowRestore::SwitchFailed: return "the scene machine did not return to Fight";
	}
	return "";
}

FlowState::FlowState(EngineCalls& engine) : engine_(&engine) {}

FlowBind FlowState::Bind(const BattleSystem& s, int slots) {
	Unbind();
	machine_ = s.FlowMachine();
	match_ = static_cast<const std::uint8_t*>(s.Find(s.Addresses().objects.matchDirector));
	fightScene_ = s.Resolved(s.Addresses().flow.fightScene);
	if (!machine_) return FlowBind::NoMachine;
	if (!match_) return FlowBind::NoMatchDirector;
	slots_.assign(static_cast<std::size_t>(std::max(slots, 0)), Saved{});
	return FlowBind::Bound;
}

void FlowState::Unbind() {
	machine_ = nullptr;
	match_ = nullptr;
	slots_.clear();
	fightRequestSeen_ = false;
}

bool FlowState::InFight() const {
	const auto* scene = Read<const std::uint8_t*>(machine_ + kScene);
	return scene && BattleSystem::VtableOf(scene) == fightScene_;
}

bool FlowState::RoundRunning() const {
	return (Read<std::uint32_t>(match_ + kRoundFlags) & kRoundRunning) != 0;
}

void FlowState::Save(int slot) {
	Saved& saved = slots_.at(static_cast<std::size_t>(slot));
	saved.valid = true;
	saved.inFight = InFight();
	saved.pending = Read<std::uint32_t>(machine_ + kPending);
	std::memcpy(saved.request.data(), machine_ + kRequest, kRequestSize);
	if (saved.inFight && saved.pending == 0 && Inline(saved.request.data())) {
		fightRequest_ = saved.request;
		fightRequestSeen_ = true;
	}
}

FlowRestore FlowState::BeforeRestore(int slot) {
	const Saved& saved = slots_.at(static_cast<std::size_t>(slot));
	if (!saved.valid) return FlowRestore::NotSaved;
	if (!saved.inFight) return FlowRestore::NotAFightFrame;
	if (InFight()) return FlowRestore::Restored;
	if (!fightRequestSeen_) return FlowRestore::NoFightScene;
	engine_->ExitScene(machine_);
	PutRequest(fightRequest_); // whether it took shows in InFight below
	const std::uint32_t none = 0;
	std::memcpy(machine_ + kPending, &none, sizeof none);
	engine_->EnterScene(machine_);
	return InFight() ? FlowRestore::Restored : FlowRestore::SwitchFailed;
}

bool FlowState::Restore(int slot) {
	const Saved& saved = slots_.at(static_cast<std::size_t>(slot));
	if (!saved.valid) return false;
	std::memcpy(machine_ + kPending, &saved.pending, sizeof saved.pending);
	return PutRequest(saved.request);
}

bool FlowState::PutRequest(const Request& request) {
	std::uint8_t* live = machine_ + kRequest;
	if (!Inline(live) || !Inline(request.data())) return false;
	std::memcpy(live, request.data(), kRequestSize);
	return true;
}

} // namespace sfxt::game
