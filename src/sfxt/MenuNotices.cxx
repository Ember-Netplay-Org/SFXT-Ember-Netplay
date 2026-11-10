#include "MenuNotices.hxx"

#include <cstdio>
#include <utility>

namespace sfxt::notices {
namespace {

bool StartsWith(std::string_view text, std::string_view prefix) { return text.substr(0, prefix.size()) == prefix; }

// The notices by id (texts: patch\ENG\ui\message_box\message_box.m4s and message_box_patch.m4s; where each opens:
// NOTICES.md). Checked in order: the first id or prefix that matches.
struct Known {
	const char* id;
	bool prefix;
	Answer answer;
	const char* what;
};
constexpr Known kKnown[] = {
	// The title, after Start (Advertise::Title, FAST_BOOT.md §5).
	{"ID_DLG_SRG_0102", false, Answer::Confirm, "no save data: create it (Yes)"},
	{"ID_DLG_DLC_0000", false, Answer::Wait, "checking downloadable content"},
	{"ID_DLG_DLC_0003", false, Answer::Wait, "checking downloadable content releases"},
	{"ID_DLG_DLC_0001", false, Answer::Confirm, "downloadable content could not be loaded"},
	{"ID_DLG_DLC_0004", false, Answer::Confirm, "downloadable content not found, Customize reset"},
	{"ID_DLG_DLC_0100", false, Answer::Confirm, "Gem Units formatted"},
	// The main menu's chain (C 0x9F2A80), in its order.
	{"ID_DLG_GAM_0100", false, Answer::Decline, "Start Tutorial mode? (No)"},
	{"ID_DLG_GAM_0101", false, Answer::Confirm, "the tutorial is in the Challenge menu"},
	{"ID_TU1_DLG_", true, Answer::Confirm, "patch notes"},
	{"ID_DLG_UNL_", true, Answer::Confirm, "unlocked"},
	// Notices that close by themselves.
	{"ID_DLG_SRG_0311", false, Answer::Wait, "auto-save notice"},
	{"ID_DLG_SRG_0128", false, Answer::Wait, "checking saved data"},
	{"ID_DLG_SRG_0105", false, Answer::Wait, "saving"},
};

const char* AnswerName(Answer answer) {
	switch (answer) {
	case Answer::Confirm: return "OK";
	case Answer::Decline: return "No";
	case Answer::Wait: return "closes by itself";
	case Answer::Player: return "left to the player";
	}
	return "?";
}

} // namespace

Buttons ButtonsOf(uint32_t type) {
	switch (type & 0xFF) {
	case 0: return Buttons::None;
	case 1: return Buttons::YesNo;
	case 2: return Buttons::Ok;
	default: return Buttons::Other;
	}
}

Rule RuleFor(std::string_view id, uint32_t type) {
	const Buttons buttons = ButtonsOf(type);
	for (const Known& k : kKnown) {
		if (k.prefix ? !StartsWith(id, k.id) : id != k.id) continue;
		// A button answer needs the buttons it presses; one with none closes by itself whatever its id.
		if (buttons == Buttons::None) return {Answer::Wait, k.what};
		if (k.answer == Answer::Wait) return {Answer::Wait, k.what};
		if (buttons == Buttons::Other) return {Answer::Player, k.what};
		if (k.answer == Answer::Decline && buttons != Buttons::YesNo) return {Answer::Player, k.what};
		return {k.answer, k.what};
	}
	if (buttons == Buttons::None) return {Answer::Wait, "no buttons"};
	return {Answer::Player, "not one of the known notices"};
}

uint32_t PressFor(Answer answer) {
	switch (answer) {
	case Answer::Confirm: return menupad::kConfirm;
	case Answer::Decline: return menupad::kBack;
	default: return 0;
	}
}

void Answerer::Opened(std::string id, uint32_t type, uint32_t handle) {
	if (!seen_.empty()) seen_ += ", ";
	seen_ += id;
	current_ = Open{};
	current_.rule = RuleFor(id, type);
	current_.id = std::move(id);
	current_.type = type;
	current_.handle = handle;
	any_ = true;
}

uint32_t Answerer::Frame(const DialogView& view) {
	Open& o = current_;
	// Ours is the one shown, idle (pressing earlier would be lost: the box reads the pads only then).
	if (!any_ || !view.busy || !view.takesInput || view.handle != o.handle) return 0;
	if (!o.noted) {
		o.noted = true;
		char type[16];
		snprintf(type, sizeof type, "0x%x", o.type);
		notes_.push_back("notice: " + o.id + " (" + o.rule.what + ", type " + type + "): " + AnswerName(o.rule.answer));
	}
	const uint32_t press = PressFor(o.rule.answer);
	if (!press || o.gaveUp) return 0;
	if (++o.sincePress < (o.presses ? kRetryFrames : kSettleFrames)) return 0;
	if (o.presses >= kPresses) {
		o.gaveUp = true;
		notes_.push_back("notice: " + o.id + " is still up after " + std::to_string(kPresses) + " presses: left to the player");
		return 0;
	}
	++o.presses;
	o.sincePress = 0;
	return press;
}

std::string Answerer::TakeSeen() {
	std::string seen = seen_.empty() ? "none" : std::move(seen_);
	seen_.clear();
	return seen;
}

std::vector<std::string> Answerer::TakeNotes() { return std::exchange(notes_, {}); }

} // namespace sfxt::notices
