#include "ember/SfxtCustomizeFlow.hxx"

namespace sfxte::costumes {

void CustomizeDriver::Want(EditorTarget target)
{
	if (target_ != target) costumePresses_ = 0;
	target_ = std::move(target);
}

void CustomizeDriver::WantMainMenu()
{
	target_.reset();
}

Progress CustomizeDriver::Step(const Seen& seen, Ask& ask)
{
	if (wait_ > 0) --wait_;
	const bool due = wait_ == 0;
	const auto press = [&](std::uint32_t buttons, int every) {
		if (!due) return;
		ask.press = buttons;
		wait_ = every;
	};
	switch (seen.place) {
	case Place::Elsewhere: wait_ = 0; return Progress::Blocked;
	// Back out of the mode, the main menu is built before it takes input: still on the way there, so whoever drives
	// keeps the game until it is reached (a pass that let go here would hand the shell a fresh arrival at the main menu,
	// which opens it again). Into the mode, the menu is not yet one to enter from.
	case Place::MenuLoading:
		wait_ = 0;
		return target_ ? Progress::Blocked : Progress::Working;
	case Place::Entering: return Progress::Working;
	case Place::MainMenu:
		if (!target_) {
			ask.fighter = std::string();
			return Progress::Reached;
		}
		ask.fighter = target_->fighter;
		if (due) {
			ask.enter = true;
			wait_ = kEnterEvery;
		}
		return Progress::Working;
	case Place::Customizing: break;
	}
	if (!target_) {
		press(kBack, kPressEvery); // out of the editor, then out of the select
		return Progress::Working;
	}
	ask.fighter = target_->fighter;
	if (!seen.editorOpen) {
		if (seen.handedOver != handedOver_) { // the select took a confirm: the editor is loading
			handedOver_ = seen.handedOver;
			wait_ = kLoadFrames;
		}
		press(kConfirm, kPressEvery);
		return Progress::Working;
	}
	handedOver_ = seen.handedOver;
	if (seen.fighter != target_->fighter) {
		press(kBack, kPressEvery); // another fighter's editor: back to the select
		return Progress::Working;
	}
	if (showing_ == Showing::ByCall && (seen.costume != target_->costume || seen.slot != target_->slot)) {
		if (due) {
			ask.costume = target_->costume;
			ask.slot = target_->slot;
			wait_ = kShowEvery;
		}
		return Progress::Working;
	}
	if (showing_ == Showing::ByPresses) {
		if (seen.costume != target_->costume && costumePresses_ < kCostumePresses) {
			if (due) ++costumePresses_;
			press(kNextCostume, kShowEvery);
			return Progress::Working;
		}
		if (seen.slot != target_->slot) {
			press(kNextSlot, kShowEvery);
			return Progress::Working;
		}
	}
	wait_ = 0;
	return Progress::Reached;
}

const char* Describe(EditRefusal refusal)
{
	switch (refusal) {
	case EditRefusal::NotAtMainMenu: return "the game is not at its main menu";
	case EditRefusal::Ready: return "you are Ready: take it back to change your colours";
	case EditRefusal::MatchStarting: return "the match is starting";
	case EditRefusal::Busy: return "the editor is already open";
	}
	return "?";
}

std::optional<EditRefusal> EditorJourney::Start(EditorTarget target, Place place, SeatState seat, std::uint32_t commits)
{
	if (stage_ != Stage::Idle) return EditRefusal::Busy;
	if (seat == SeatState::Ready) return EditRefusal::Ready;
	if (seat == SeatState::MatchStarting) return EditRefusal::MatchStarting;
	// From the main menu, or from where the pass left the mode under the shell: the driver goes on from either.
	if (place == Place::Elsewhere) return EditRefusal::NotAtMainMenu;
	result_ = EditResult{target};
	driver_.Want(std::move(target));
	commits_ = commits;
	frames_ = 0;
	stage_ = Stage::Opening;
	return std::nullopt;
}

void EditorJourney::Leave()
{
	if (stage_ == Stage::Opening || stage_ == Stage::Editing) {
		stage_ = Stage::Returning;
		driver_.WantMainMenu();
	}
}

std::optional<EditResult> EditorJourney::Step(const Seen& seen, std::uint32_t commits, Ask& ask)
{
	if (stage_ == Stage::Idle) return std::nullopt;
	if (seen.editorOpen) {
		result_.editedCostume = seen.costume;
		result_.editedSlot = seen.slot;
	}
	// While the player edits, the game is theirs: the driver asks nothing (it would put back a costume they changed).
	Ask unused;
	const Progress progress = driver_.Step(seen, stage_ == Stage::Editing ? unused : ask);
	switch (stage_) {
	case Stage::Idle: break;
	case Stage::Opening:
		if (progress == Progress::Reached) {
			stage_ = Stage::Editing;
			frames_ = 0;
			ask.editorHandedOver = true;
		} else if (++frames_ > kOpenTimeoutFrames || progress == Progress::Blocked) {
			Leave();
		}
		break;
	case Stage::Editing:
		// The player left the editor (the game saved as it was left), or the mode: back to the main menu.
		frames_ = seen.editorOpen ? 0 : frames_ + 1;
		if (frames_ > kClosedFrames || seen.place != Place::Customizing) Leave();
		break;
	case Stage::Returning:
		if (progress == Progress::Reached || progress == Progress::Blocked) {
			stage_ = Stage::Idle;
			result_.saved = commits != commits_;
			return result_;
		}
		break;
	}
	return std::nullopt;
}

} // namespace sfxte::costumes
