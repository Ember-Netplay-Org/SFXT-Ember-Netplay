#include "game/battle/FlowState.hxx"

#include <algorithm>
#include <cstring>

namespace sfxt::game {
namespace {

constexpr std::size_t kScene = 0x20, kPending = 0x38, kRequest = 0x74;
constexpr std::size_t kRoundFlags = 0x9C;
constexpr std::uint32_t kRoundRunning = 0x10000;
// The request is an MSVC std::string: its 16-byte buffer at +0 (the text while the capacity is under 16, else a heap
// pointer in its first word), its size at +0x10, its capacity at +0x14 (read off the game, 2026-12-03: the first
// version placed an allocator word first, as an older MSVC did, read the capacity from the next field and so took every
// request for a heap string). The saved 0x1C bytes run four past it. Its raw bytes are copied only while both strings
// are inline (a heap pointer saved is a buffer the string may have freed since).
constexpr std::size_t kRequestText = 0, kRequestLength = 0x10, kRequestCapacity = 0x14;
constexpr std::uint32_t kInlineCapacity = 15;
constexpr std::uint32_t kMostText = 255; // past it the size word is not a scene name's

template <class T> T Read(const std::uint8_t* at) {
	T value;
	std::memcpy(&value, at, sizeof value);
	return value;
}

bool Inline(const std::uint8_t* request) {
	return Read<std::uint32_t>(request + kRequestCapacity) <= kInlineCapacity;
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

bool FlowState::Requested(std::string_view scene) const {
	if (!machine_) return false;
	const RequestText text = TextOf(machine_ + kRequest);
	return std::string_view(text.chars.data(), std::min<std::size_t>(text.size, kTextMax)) == scene;
}

bool FlowState::RoundRunning() const {
	return (Read<std::uint32_t>(match_ + kRoundFlags) & kRoundRunning) != 0;
}

void FlowState::Save(int slot) {
	Saved& saved = slots_.at(static_cast<std::size_t>(slot));
	saved.valid = true;
	saved.inFight = InFight();
	saved.pending = Read<std::uint32_t>(machine_ + kPending);
	std::memcpy(saved.request.data(), machine_ + kRequest, sizeof saved.request);
	saved.text = TextOf(machine_ + kRequest);
	if (saved.inFight && saved.pending == 0) {
		fightRequest_ = saved.request;
		fightText_ = saved.text;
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
	PutRequest(fightRequest_, fightText_); // whether it took shows in InFight below
	const std::uint32_t none = 0;
	std::memcpy(machine_ + kPending, &none, sizeof none);
	engine_->EnterScene(machine_);
	return InFight() ? FlowRestore::Restored : FlowRestore::SwitchFailed;
}

bool FlowState::Restore(int slot) {
	const Saved& saved = slots_.at(static_cast<std::size_t>(slot));
	if (!saved.valid) return false;
	std::memcpy(machine_ + kPending, &saved.pending, sizeof saved.pending);
	return PutRequest(saved.request, saved.text);
}

FlowState::RequestText FlowState::TextOf(const std::uint8_t* request) {
	RequestText text;
	text.size = Read<std::uint32_t>(request + kRequestLength);
	if (text.size > kMostText) return text;
	const char* chars = Inline(request) ? reinterpret_cast<const char*>(request + kRequestText)
	                                    : Read<const char*>(request + kRequestText);
	if (chars) std::memcpy(text.chars.data(), chars, std::min<std::size_t>(text.size, kTextMax));
	return text;
}

// The request's text put back into the live std::string. Both inline: the saved bytes as they were (the hash reads the
// inline buffer whole). Otherwise the text goes into the live string's own buffer: once a request longer than 15
// characters ("RoundDoubleKODemo", 17) moved the string to the heap it stays there for the battle (capacity 31), and the
// saved bytes then hold a pointer the restore must not write back (E15: every later load across a scene change failed
// with "the scene machine did not return to Fight").
bool FlowState::PutRequest(const Request& request, const RequestText& text) {
	std::uint8_t* live = machine_ + kRequest;
	if (TextOf(live) == text) return true; // the live string already says it
	if (Inline(live) && Inline(request.data())) {
		std::memcpy(live, request.data(), request.size());
		return true;
	}
	if (text.size >= kTextMax || text.size > Read<std::uint32_t>(live + kRequestCapacity)) return false;
	char* chars = Inline(live) ? reinterpret_cast<char*>(live + kRequestText) : Read<char*>(live + kRequestText);
	if (!chars) return false;
	std::memcpy(chars, text.chars.data(), text.size);
	chars[text.size] = 0;
	std::memcpy(live + kRequestLength, &text.size, sizeof text.size);
	return true;
}

} // namespace sfxt::game
