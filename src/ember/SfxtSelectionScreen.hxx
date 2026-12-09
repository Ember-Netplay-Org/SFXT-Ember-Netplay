#pragma once

// SFxT's picker for Ember's shell (docs/design/EMBER_PICKER.md). Its pages are SF4 and SFV Ember's, for a team of two:
// the game's own select board with the team pane beside it, the team page's value rows, and the stage cards. What each
// page lists and does is SfxtPickPages, its drawing SfxtPickDraw, its pictures SfxtPictures; the Gems page and the gem editor's
// pages, opened from a fighter's Gems row or the room bar's Gems, are SfxtGemChoice, SfxtGemPages and SfxtGemDraw.
//   - PickScreen: the pages over one stored pick (SfxtPickStore), the player's or Training's dummy's, each with its own
//     looks and what it may hold (RulesOf: the player's Random on the board and the stage where the room lets them choose
//     it, the dummy's neither). Every read and write of the store names its pick.
//   - SfxtPicker: the player's pick at the shell's seams (ember::ShellGame's FillView, StepSelection, AddPick, the
//     runtime's Random roll), so the shell (SfxtShell) only forwards to it; the shell draws a PickScreen of each pick.
//
// Game thread (the overlay draws there), inside the shell's frame.

#include "ember/SfxtGemChoice.hxx"
#include "ember/SfxtPickPages.hxx"
#include "ember/SfxtPickStore.hxx"

#include "sf4e/sf4e__ShellHost.hxx"
#include "ui/GameMenu.hxx"

#include <cstdint>
#include <string>
#include <vector>

namespace sfxte {

using PickSnapshot = ember::ShellGame::RuntimeSnapshot;

// The pick screen of one stored pick.
class PickScreen {
public:
	explicit PickScreen(Whose whose) : whose_(whose) {}
	// The pick screen, one frame.
	void Draw(const PickSnapshot& snapshot);
	// The pick in a line: "Ryu & Ken / Costume 1, Colour 1" (Training select's Dummy row).
	std::string Summary() const;

private:
	// "Customize colours": a visit to the game's editor for a member of the team, or the reason it cannot go.
	void OpenEditor(const picks::SfxtFighter& member);
	// What the last visit saved, into the team.
	void TakeEditedColours();
	// The gem pages (the Gems page, the editor and its list), one frame: drawn with the parent's shortcut `hints` (less
	// its Options), and what the player did stored (the pick, a set, the game save's sets copied in).
	void DrawGems(const std::string& screen, const pickpages::Rights& rights, const std::vector<sf4e::ui::LegendHint>& hints);
	// A line on the status line for a few seconds.
	void Notice(std::string text);
	// What the status line says now: the last notice while it lasts, else `status`.
	std::string StatusNow(std::string status) const;

	Whose whose_;
	sf4e::ui::GameMenu menu_;
	pickpages::PickerState state_;
	gemchoice::Session gems_;
	std::string notice_;
	double noticeUntil_ = 0;
};

// The player's pick, as the shell's seams ask for it.
class SfxtPicker {
public:
	// The pick's part of the shell's view (the team's names and look, the partner as the table page's Ultra row, the
	// stage).
	void FillView(const PickSnapshot& snapshot, sf4e::ui::ShellView& view);
	// Every overlay frame, shown or not: a new roll of the runtime's for a Random point becomes the team's point (once per
	// roll, in its remembered look), and the runtime hears whether the point is Random and the team each roll would make.
	void FollowRandom(const PickSnapshot& snapshot);
	// The table page's Ultra (the partner) and Appearance (the point's colour) steps; false when the pick cannot change.
	bool Step(const sf4e::ui::SelectionStep& step, const PickSnapshot& snapshot) const;
	// The team and stage a Ready carries.
	void AddPick(sf4e::commands::Ready& ready) const;

private:
	// The runtime's last roll taken into the team (RuntimeSnapshot::randomRoll); 0 for none.
	std::uint64_t rollTaken_ = 0;
};

} // namespace sfxte
