#include "ember/SfxtCostumePass.hxx"

#include <charconv>

namespace sfxte::costumes {

std::string FileName(const LookKey& key)
{
	return key.fighter + "-" + std::to_string(key.costume + 1) + ".png";
}

std::string WriteStamp(const CacheStamp& stamp)
{
	return stamp.gameData + "\n" + std::to_string(stamp.format) + "\n";
}

std::optional<CacheStamp> ReadStamp(std::string_view text)
{
	const std::size_t first = text.find('\n');
	if (first == std::string_view::npos || first == 0) return std::nullopt;
	const std::string_view rest = text.substr(first + 1);
	const std::string_view number = rest.substr(0, rest.find('\n'));
	CacheStamp stamp{std::string(text.substr(0, first)), 0};
	const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), stamp.format);
	if (error != std::errc() || end != number.data() + number.size() || number.empty()) return std::nullopt;
	return stamp;
}

CostumePass::CostumePass(std::vector<LookKey> todo) : todo_(todo.begin(), todo.end()) {}

void CostumePass::Next(bool taken)
{
	if (!taken) givenUp_.push_back(todo_.front());
	todo_.pop_front();
	captureAsked_ = false;
	settled_ = 0;
	frames_ = 0;
}

CostumePass::Frame CostumePass::Step(bool mayRun, const Seen& seen, Ask& ask)
{
	Frame frame;
	if (!mayRun || todo_.empty()) {
		if (!holds_) return frame;
		driver_.WantMainMenu(); // step aside, or done: back to the main menu
		const Progress progress = driver_.Step(seen, ask);
		holds_ = progress != Progress::Reached && progress != Progress::Blocked;
		settled_ = 0;
		captureAsked_ = false;
		return frame;
	}
	if (captureAsked_) {
		frame.pictureMode = true; // until Captured: the frame being read is the quiet one
		return frame;
	}
	const LookKey& look = todo_.front();
	driver_.Want({look.fighter, look.costume, 0});
	const Progress progress = driver_.Step(seen, ask);
	if (progress == Progress::Blocked) return frame; // a battle or the game's own mode: nothing to hold
	holds_ = true;
	if (progress != Progress::Reached) {
		settled_ = 0;
		if (++frames_ > kLookTimeoutFrames) Next(false);
		return frame;
	}
	frame.pictureMode = true;
	if (++settled_ >= kSettleFrames) {
		captureAsked_ = true;
		frame.capture = look;
	}
	return frame;
}

void CostumePass::Captured(bool ok)
{
	if (captureAsked_ && !todo_.empty()) Next(ok);
}

void CostumePass::Retake()
{
	captureAsked_ = false;
	settled_ = 0;
}

} // namespace sfxte::costumes
