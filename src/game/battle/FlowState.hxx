#pragma once

// The battle's flow across a rollback (docs/design/EMBER_ROLLBACK_CORE.md E10, R8, R34; section 5.2): whether a frame is
// in the Fight scene with its round running (the frames GGPO lets players' inputs count on), and the Battle Flow scene
// machine's words a restore must put back. The machine (System +0x24) holds its current scene at +0x20, a pending switch
// at +0x38 and the requested scene's name at +0x74 (an MSVC 2008 std::string, 0x1C bytes); the scene objects live for the
// whole battle. A KO switches Fight to Finish within a frame and a rollback to before it must switch back the machine's
// own way (exit the current scene, request Fight, enter it), which BeforeRestore does; the pending switch and the request
// are then written back by Restore, after the mementos. GGPO never loads a frame outside a running Fight (its inputs are
// ignored there), so a saved frame outside Fight is refused instead of guessed at. No allocation after Bind; game thread.
//
// Re-implemented from FRaccie's src/sfxt/Sidecar.cxx (FlowScene, InFight, RoundRunning, ReturnToFight, the request ring;
// MIT, see LICENSE).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "game/battle/BattleObjects.hxx"
#include "game/battle/EngineCalls.hxx"

namespace sfxt::game {

enum class FlowBind { Bound, NoMachine, NoMatchDirector };
const char* Describe(FlowBind result);

enum class FlowRestore {
	Restored,
	NotSaved,        // the slot holds no save
	NotAFightFrame,  // the slot was saved outside Fight: GGPO never asks for one (its inputs are ignored there)
	NoFightScene,    // the machine is out of Fight and no Fight request was ever seen to switch back with
	SwitchFailed,    // exit and enter ran and the machine is still not in Fight
};
const char* Describe(FlowRestore result);

class FlowState {
public:
	explicit FlowState(EngineCalls& engine);

	FlowBind Bind(const BattleSystem& s, int slots);
	void Unbind();

	// The machine's current scene is Battle::Flow::Main::Fight (by its vftable).
	bool InFight() const;
	// The Match director's round clock runs (+0x9C bit 16: set from the round's first counted frame to its end).
	bool RoundRunning() const;
	// The scene the machine was last asked for is `scene` (its request's text, as "MatchResultDemo"); false unbound.
	bool Requested(std::string_view scene) const;

	void Save(int slot);
	// Before the mementos: the slot must be a Fight frame; puts the machine back into Fight if a KO left it.
	FlowRestore BeforeRestore(int slot);
	// After the mementos and the extras: the pending switch and the request as the save had them. A request whose text
	// is already the saved one is left as it is (a heap string among them: the Fight scene's own request is one, seen in
	// the first in-game synctest, 2026-12-03); another text is put back only when both strings are inline. False when a
	// differing request is a heap string, which is then left live.
	bool Restore(int slot);

private:
	static constexpr std::size_t kRequestSize = 0x1C;
	static constexpr std::size_t kTextMax = 64;
	using Request = std::array<std::uint8_t, kRequestSize>;
	// A request's characters, read where the string keeps them (inline, or through its heap pointer).
	struct RequestText {
		std::array<char, kTextMax> chars{};
		std::uint32_t size = 0;
		bool operator==(const RequestText&) const = default;
	};
	struct Saved {
		bool valid = false;
		bool inFight = false;
		std::uint32_t pending = 0;
		Request request{};
		RequestText text;
	};

	static RequestText TextOf(const std::uint8_t* request);
	bool PutRequest(const Request& request, const RequestText& text);

	EngineCalls* engine_;
	std::uint8_t* machine_ = nullptr;
	const std::uint8_t* match_ = nullptr;
	std::uintptr_t fightScene_ = 0;
	std::vector<Saved> slots_;
	Request fightRequest_{}; // the request while in Fight with no switch pending
	RequestText fightText_;
	bool fightRequestSeen_ = false;
};

} // namespace sfxt::game
