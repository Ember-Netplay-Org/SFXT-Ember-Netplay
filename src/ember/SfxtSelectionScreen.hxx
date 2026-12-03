#pragma once

// SFxT's picker for Ember's shell: everything of the player's pick that the shell's seams ask of the game
// (ember::ShellGame's FillView, StepSelection, AddPick and DrawSelection), behind one class, so that a later package can
// replace it whole with Ember's full picker (a board with the game's pictures, as SF4 and SFV Ember have it) without
// touching the shell. This one is the smallest that lets a player choose: value rows on the library's GameMenu.
//
// The pick is a team (SfxtPick.hxx): two headings, Point and Partner, each with its fighter, costume and colour; then
// Gems (Off, not offered yet), the stage and Done. Left and Right step a row and keep the change at once; Select lists a
// row's every value. A team never has one fighter twice: the fighter the other row holds is listed but cannot be chosen,
// and stepping skips it. Only P1 chooses the stage in a room. Every change is the stored pick at once (SfxtPickStore).
// The shell opens the screen as an embedded page: Back and Done hand Close to it (GameMenu's EmbeddedReturn), and a page
// it opens for one change starts on that change's row.
//
// Game thread (the overlay draws there), inside the shell's frame.

#include "sf4e/sf4e__ShellHost.hxx"
#include "ui/GameMenu.hxx"

namespace sfxte {

class SfxtPicker {
public:
	using Snapshot = ember::ShellGame::RuntimeSnapshot;
	// The pick's part of the shell's view: the team's names and look, the partner as the table page's Ultra row, the stage.
	void FillView(const Snapshot& snapshot, sf4e::ui::ShellView& view) const;
	// The table page's Ultra (the partner) and Appearance (the point's colour) steps; false when the pick cannot change.
	bool Step(const sf4e::ui::SelectionStep& step, const Snapshot& snapshot) const;
	// The team and stage a Ready carries.
	void AddPick(sf4e::commands::Ready& ready) const;
	// The pick screen, one frame (no dummy: Training is not offered).
	void Draw(bool dummy, const Snapshot& snapshot);

private:
	sf4e::ui::GameMenu menu_;
};

} // namespace sfxte
