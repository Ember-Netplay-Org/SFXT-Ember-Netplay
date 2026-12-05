#include "ember/SfxtCustomizeFlow.hxx"

#include <utility>

namespace sfxte::costumes {

const char* Describe(EditRefusal refusal)
{
	switch (refusal) {
	case EditRefusal::NotAtMainMenu: return "the game is not at its main menu";
	case EditRefusal::Ready: return "you are Ready: take it back to change your colours";
	case EditRefusal::MatchStarting: return "the match is starting";
	case EditRefusal::Busy: return "the editor is already open";
	case EditRefusal::Unavailable: return "the game's editor cannot be reached";
	}
	return "?";
}

std::optional<EditRefusal> EditorJourney::Start(EditorTarget target, Place place, SeatState seat, std::uint32_t commits)
{
	if (stage_ != Stage::Idle) return EditRefusal::Busy;
	if (seat == SeatState::Ready) return EditRefusal::Ready;
	if (seat == SeatState::MatchStarting) return EditRefusal::MatchStarting;
	if (place != Place::MainMenu) return EditRefusal::NotAtMainMenu;
	result_ = EditResult{target};
	target_ = std::move(target);
	commits_ = commits;
	pictureDue_ = false;
	pictureWanted_ = false;
	picture_.reset();
	frames_ = 0;
	wait_ = 0;
	costumePresses_ = 0;
	stage_ = Stage::Opening;
	return std::nullopt;
}

void EditorJourney::Leave()
{
	if (stage_ == Stage::Picturing) return EndPicture();
	if (stage_ != Stage::Opening && stage_ != Stage::Editing) return;
	stage_ = Stage::Returning;
	wait_ = 0;
}

void EditorJourney::Press(Ask& ask, std::uint32_t buttons, int every)
{
	if (wait_ > 0) return;
	ask.press = buttons;
	wait_ = every;
}

std::optional<EditResult> EditorJourney::Step(const Seen& seen, std::uint32_t commits, Ask& ask)
{
	if (wait_ > 0) --wait_;
	if (seen.editorOpen) {
		pictureWanted_ = seen.pictureWanted;
		if (!picture_) {
			result_.editedCostume = seen.costume;
			result_.editedSlot = seen.slot;
		}
	}
	switch (stage_) {
	case Stage::Idle: break;
	case Stage::Opening: Open(seen, ask); break;
	case Stage::Editing:
		// The player left the editor (the game saved as it was left, and its Back left the mode), or the mode.
		frames_ = seen.editorOpen ? 0 : frames_ + 1;
		if (frames_ > kClosedFrames || seen.place != Place::Customizing) Leave();
		break;
	case Stage::Picturing: Picture(seen, ask); break;
	case Stage::Returning:
		if (!Returned(seen, ask)) break;
		// Back at the main menu: the picture of the colours the editor was left on, when it has none yet.
		if (pictureDue_ && pictureWanted_ && seen.place == Place::MainMenu) {
			StartPicture();
			Picture(seen, ask);
			break;
		}
		stage_ = Stage::Idle;
		result_.saved = commits != commits_;
		return result_;
	}
	return std::nullopt;
}

// Into the mode from the main menu (straight into the editor on the chosen fighter), then the editor's own pages to the
// target's costume and slot, the editor's windows in step with what it shows.
EditorJourney::Reached EditorJourney::Reach(const EditorTarget& to, const Seen& seen, Ask& ask)
{
	switch (seen.place) {
	case Place::Elsewhere:
	case Place::MenuLoading: return Reached::Lost; // the mode fell back, or the game went elsewhere
	case Place::Entering: return Reached::OnTheWay;
	case Place::MainMenu:
		if (wait_ == 0) {
			ask.enter = true;
			wait_ = kEnterEvery;
		}
		return Reached::OnTheWay;
	case Place::Customizing: break;
	}
	if (!seen.editorOpen) { // the editor's load, then a page once it takes input
		wait_ = kPressEvery;
		return Reached::OnTheWay;
	}
	if (seen.fighter != to.fighter) return Reached::Lost; // not the editor this visit opened
	if (seen.costume != to.costume && costumePresses_ < kCostumePresses) {
		if (wait_ == 0) ++costumePresses_;
		Press(ask, kNextCostume, kShowEvery);
		return Reached::OnTheWay;
	}
	if (seen.slot != to.slot) {
		Press(ask, kNextSlot, kShowEvery);
		return Reached::OnTheWay;
	}
	return seen.costume == to.costume ? Reached::There : Reached::OtherCostume;
}

// The editor is the player's once it shows their costume and slot (or the slot on the costume it shows, when its pages
// do not offer theirs).
void EditorJourney::Open(const Seen& seen, Ask& ask)
{
	if (++frames_ > kOpenTimeoutFrames) return Leave();
	switch (Reach(target_, seen, ask)) {
	case Reached::OnTheWay: return;
	case Reached::Lost: return Leave();
	case Reached::There:
	case Reached::OtherCostume: break;
	}
	stage_ = Stage::Editing;
	pictureDue_ = true;
	frames_ = 0;
}

// The picture of the colours the editor was left on.
void EditorJourney::StartPicture()
{
	stage_ = Stage::Picturing;
	picture_ = PictureVisit{{target_.fighter, result_.editedCostume, result_.editedSlot}};
	frames_ = 0;
	wait_ = 0;
	costumePresses_ = 0;
}

// The mode entered again, its editor brought to the costume and slot it was left on, quiet, settled, pictured; anything
// else (the game elsewhere, another fighter, a costume its pages do not reach, no picture in time) gives the picture up.
void EditorJourney::Picture(const Seen& seen, Ask& ask)
{
	ask.pictureMode = true;
	if (++frames_ > kOpenTimeoutFrames) return EndPicture();
	PictureVisit& picture = *picture_;
	if (picture.grabAsked) {
		if (seen.grabbed || seen.place != Place::Customizing) EndPicture();
		return;
	}
	switch (Reach(picture.at, seen, ask)) {
	case Reached::OnTheWay: picture.settle = 0; return;
	case Reached::Lost:
	case Reached::OtherCostume: return EndPicture();
	case Reached::There: break;
	}
	if (++picture.settle < kSettleFrames) return;
	ask.grab = true;
	picture.grabAsked = true;
}

void EditorJourney::EndPicture()
{
	picture_.reset();
	pictureDue_ = false;
	stage_ = Stage::Returning;
	wait_ = 0;
}

// Out of the mode with the game's Back, until the main menu takes input (or the game is elsewhere: nothing to do there).
bool EditorJourney::Returned(const Seen& seen, Ask& ask)
{
	switch (seen.place) {
	case Place::MainMenu:
	case Place::Elsewhere: return true;
	case Place::MenuLoading:
	case Place::Entering: return false;
	case Place::Customizing: break;
	}
	Press(ask, kBack, kPressEvery);
	return false;
}

} // namespace sfxte::costumes
