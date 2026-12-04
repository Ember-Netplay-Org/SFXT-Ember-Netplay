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
//     class (vftable);
//   - the Match director's own per-fighter tallies at the battle's end (S 0x81A930 counts into +0xD8 + 0x38 * fighter,
//     14 words each, and a bitset at +0xD4): logged raw beside the counts until each word is named by a targeted run.
// A battle's line and the run's running totals are logged at the battle's end. Game thread only.

#include <cstdint>
#include <map>
#include <string>
#include <string_view>

#include "game/battle/BattleEffects.hxx"
#include "game/battle/BattleObjects.hxx"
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
	// The scene machine's request now (its 0x1C bytes): counted when it changes.
	void Request(const std::uint8_t* request);
	void Posted(game::BattleEffects::StagePost kind, const void* what) override;
	// The battle's result is final, or the battle ends: its line, the Match director's tallies and the run's totals, once
	// per battle (the counts after the first call stay out of them).
	void End(unsigned battle, const game::BattleSystem& s);

private:
	using Counts = std::map<std::string, int>;
	static std::string Line(const Counts& counts);
	void Count(std::string key);

	netplay::LogSink log_;
	Counts battle_, run_;
	std::string request_;
	unsigned battles_ = 0;
	bool ended_ = false;
	int frame_ = -1; // the newest frame played, when a room match tells it (At)
};

} // namespace sfxt::lab
