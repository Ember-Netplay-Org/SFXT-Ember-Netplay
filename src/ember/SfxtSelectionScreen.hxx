#pragma once

// SFxT's picker for Ember's shell: everything of the player's pick that the shell's seams ask of the game
// (ember::ShellGame's FillView, StepSelection, AddPick and DrawSelection), behind one class, so the shell (SfxtShell)
// only forwards to it. Its pages are SF4 and SFV Ember's, for a team of two (docs/design/EMBER_PICKER.md): the game's own
// select board with the team pane beside it, the team page's value rows, and the stage cards. What each page lists and
// does is SfxtPickPages, its drawing SfxtPickDraw, its pictures SfxtPictures; this class wires them to the shell's menu,
// the stored pick (SfxtPickStore) and the runtime's Random. One picker is the player's, another Training's dummy's
// (Whose::Dummy): the same pages, without Random and without the stage, on the dummy's own stored team.
//
// Game thread (the overlay draws there), inside the shell's frame.

#include "ember/SfxtPickPages.hxx"
#include "ember/SfxtPickStore.hxx"

#include "sf4e/sf4e__ShellHost.hxx"
#include "ui/GameMenu.hxx"

#include <cstdint>
#include <string>

namespace sfxte {

class SfxtPicker {
public:
	using Snapshot = ember::ShellGame::RuntimeSnapshot;
	explicit SfxtPicker(Whose whose = Whose::Player) : whose_(whose) {}
	// The pick's part of the shell's view (the team's names and look, the partner as the table page's Ultra row, the
	// stage). It also tells the runtime whether the point is Random, and takes the runtime's new roll into the team.
	void FillView(const Snapshot& snapshot, sf4e::ui::ShellView& view);
	// The table page's Ultra (the partner) and Appearance (the point's colour) steps; false when the pick cannot change.
	bool Step(const sf4e::ui::SelectionStep& step, const Snapshot& snapshot) const;
	// The team and stage a Ready carries.
	void AddPick(sf4e::commands::Ready& ready) const;
	// The pick screen, one frame.
	void Draw(const Snapshot& snapshot);
	// Training select's Dummy row: "Ryu & Ken / Costume 1, Colour 1", the dummy's team as its summary.
	std::string Summary() const;

private:
	// A new roll of the runtime's for a Random point becomes the team's point (once per roll, in its remembered look), and
	// the runtime hears whether the point is Random and the team each roll would make.
	void FollowRandom(const Snapshot& snapshot);
	// "Customize colours": a visit to the game's editor for a member of the team, or the reason it cannot go.
	void OpenEditor(const picks::SfxtFighter& member);
	// What the last visit saved, into the team.
	void TakeEditedColours();
	// A line on the status line for a few seconds.
	void Notice(std::string text);

	Whose whose_;
	sf4e::ui::GameMenu menu_;
	pickpages::PickerState state_;
	// The runtime's last roll taken into the team (RuntimeSnapshot::randomRoll); 0 for none.
	std::uint64_t rollTaken_ = 0;
	std::string notice_;
	double noticeUntil_ = 0;
};

} // namespace sfxte
