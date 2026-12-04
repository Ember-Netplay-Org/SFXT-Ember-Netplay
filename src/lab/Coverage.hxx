#pragma once

// lab/Coverage: what a lab battle exercised, read from the game, so a test set can prove what it covered (R2's coverage
// rule, EMBER_ROLLBACK_INGAME.md "Coverage"). A green synctest over battles that never reached a stage transition, a
// Cross Assault or a time-over proves nothing about them.
//
// Three sources, all the game's own:
//   - the scene machine's requests (Battle::Flow, System +0x24, +0x74: an MSVC 2010 std::string): RoundStart, Finish,
//     RoundResultDemo, FloorChangeDemo (a multi-floor stage's transition, the "wall break"), RoundDoubleKODemo,
//     MatchDrawDemo, MatchResultDemo, ...: counted by name as they change;
//   - the signals and messages gameplay posts to the stage on live frames (BattleEffects::SignalWatch; the Match
//     director's handler S 0x81A930 reads the same kind of event by name: Reversal, ThrowThru, QuickStanding,
//     CancelChange, FrontRise, Counter, AssaultStart, PandoraStart, CommandGemStart, Gem, Attack, Change, ...): counted by
//     name where the posted object carries one (a std::string at one of a few offsets, checked printable), else by its
//     first bytes;
//   - the Match director's own per-fighter tallies (S 0x81A930 counts into +0xD8 + 0x38 * fighter, 14 words each, and a
//     bitset at +0xD4), read at every scene change while the director lives (a room's session closes after it is gone)
//     and logged by the name of the event or condition that counts each word (kTallyNames in Coverage.cxx): Attack hits
//     by the attacker's move flags, Gem activations, AssaultStart (Cross Assault), PandoraStart, Reversal, the recovery
//     group (ThrowThru, QuickStanding, CancelChange, FrontRise), Counter, and word 13, the rounds won. They are battle
//     state (in the director's memento), so a replay never counts twice;
//   - the teams themselves (lab/TeamWatch), after each live frame: tags (a side's point index changing in the cockpit's
//     cache), Cross Assault entries, each team's highest Cross Gauge.
// A battle's line and the run's running totals are logged at the battle's end. Game thread only.

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "game/battle/BattleEffects.hxx"
#include "game/battle/BattleObjects.hxx"
#include "lab/TeamWatch.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::lab {

class Coverage final : public game::BattleEffects::SignalWatch {
public:
	explicit Coverage(netplay::LogSink log) : log_(std::move(log)) {}

	void Begin();
	// A room match's frame clock (lab/NetplayCoverage): from the first call on, each event logs one line with the frame
	// it came after ("coverage: frame F: <key>"; a key's first kTracedPerKey of a battle), so a two-copy set can find the
	// frames of a floor change, a tag or a Cross Assault in its streams.
	void At(int frame) { frame_ = frame; }
	static constexpr int kTracedPerKey = 40;
	// The scene machine's request now (its 0x1C bytes): counted when it changes, and the Match director's tallies read.
	void Request(const std::uint8_t* request, const game::BattleSystem& s);
	void Posted(game::BattleEffects::StagePost kind, const void* what) override;
	// After each live frame (`fight`: of the Fight scene): the teams' tags (the cockpit's point indices, `hud`), Cross
	// Assault entries and gauge.
	void Live(const game::BattleSystem& s, const game::HudResync& hud, bool fight) { teams_.Live(s, hud, fight); }
	// The battle's result is final, or the battle ends: its line, the Match director's tallies (read now if the director
	// still lives, else at the last scene change) and the run's totals, once per battle (the counts after the first call
	// stay out of them).
	// `winnerSide`: the match's result when it is final (-1 a draw: neither side won more rounds).
	void End(unsigned battle, const game::BattleSystem& s, std::optional<int> winnerSide);

private:
	using Counts = std::map<std::string, int>;
	static constexpr std::size_t kTallyWords = 14, kTalliedFighters = 4;
	struct Tallies {
		bool read = false;
		std::uint32_t bits = 0;
		std::array<std::array<std::uint32_t, kTallyWords>, kTalliedFighters> words{};
	};
	static std::vector<std::string> Lines(const Counts& counts);
	void Count(std::string key);
	void ReadTallies(const game::BattleSystem& s);
	void CountRoundEnd(const game::BattleSystem& s);
	void LogTallies(unsigned battle);

	netplay::LogSink log_;
	Counts battle_, run_;
	std::string request_;
	Tallies tallies_;
	TeamWatch teams_;
	unsigned battles_ = 0;
	bool ended_ = false;
	bool roundEndCounted_ = false; // the round being fought, or the last, has its end kind counted
	int frame_ = -1; // the newest frame played, when a room match tells it (At)
};

} // namespace sfxt::lab
