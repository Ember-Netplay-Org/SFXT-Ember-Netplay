#include "EmberSettings.hxx"

#include <common/ButtonLayoutJson.hxx>
#include <netplay/BoolPreferenceJson.hxx>
#include <netplay/ButtonPromptPreference.hxx>
#include <netplay/ControllerMappings.hxx>
#include <netplay/CountryPreferenceJson.hxx>
#include <netplay/InputDelayPreference.hxx>
#include <netplay/JsonFileStore.hxx>
#include <netplay/MatchHudPreference.hxx>
#include <netplay/PublicRoomFilterJson.hxx>
#include <netplay/RoomPreferences.hxx>
#include <netplay/SpeechPreferenceJson.hxx>

#include <algorithm>
#include <utility>

namespace sfxt::ember::settings {
namespace net = sf4e::netplay;
using Json = nlohmann::json;

namespace {

// The player's keys, SF4 Ember's names and encodings (OverlayPrefs::QueuePlayerPreferences writes the same ones).
Json PlayerJson(const net::PlayerPreferences& p) {
	Json j{{"displayName", p.displayName},
	       {"inputDelay", p.inputDelay},
	       {"autoInputDelay", p.autoInputDelay},
	       {"autoDelayStyle", p.autoDelayStyle},
	       {"matchHudSize", p.matchHudSize},
	       {"matchHudAnchor", p.matchHudAnchor},
	       {"matchHudLayout", p.matchHudLayout},
	       {"matchHudNameOffset", p.matchHudNameOffset},
	       {"pictureSpot", p.pictureSpot},
	       {"pictureMode", p.pictureMode},
	       {"roomColumn", p.roomColumn},
	       {"roomSplit", p.roomSplit},
	       {"readySoundVolume", p.readySoundVolume},
	       {"interfaceScale", p.interfaceScale},
	       {"roomDefaults", net::RoomPreferences(p)}};
	net::WriteBoolPreferences(p, j);
	net::WriteButtonPrompts(p, j);
	net::WriteCountryPreference(p, j);
	net::WriteSpeechPreferences(p, j);
	net::WriteRoomFilter(p, j);
	j["controllerMappings"] = p.controllerMappings;
	j["buttonLayouts"] = sf4e::gamepads::LayoutsToJson(p.buttonLayouts);
	return j;
}

// An integer key within [low, high], or `fallback` when the key is missing; false for one of another type or out of
// range (the file is not used then: a value no build of ours wrote).
bool Integer(const Json& j, const char* key, int low, int high, int& out) {
	const auto it = j.find(key);
	if (it == j.end()) return true;
	if (!it->is_number_integer()) return false;
	const std::int64_t v = it->get<std::int64_t>();
	if (v < low || v > high) return false;
	out = static_cast<int>(v);
	return true;
}

bool ReadPlayer(const Json& j, net::PlayerPreferences& p, std::string& why) {
	if (!j.is_object()) { why = "\"player\" is not an object"; return false; }
	if (const auto name = j.find("displayName"); name != j.end()) {
		if (!name->is_string()) { why = "displayName is not text"; return false; }
		p.displayName = name->get<std::string>();
	}
	// SF4 Ember's rules for the delay: a number out of range loads as its default, an odd Auto as Auto.
	if (j.contains("inputDelay") || j.contains("autoInputDelay") || j.contains("autoDelayStyle")) net::ReadInputDelayPreference(j, p);
	struct Range { const char* key; int low, high; int net::PlayerPreferences::*member; };
	static const Range ranges[] = {
	    {"matchHudSize", 0, 2, &net::PlayerPreferences::matchHudSize},
	    {"matchHudAnchor", 0, net::MaxMatchHudAnchor, &net::PlayerPreferences::matchHudAnchor},
	    {"matchHudLayout", 0, 1, &net::PlayerPreferences::matchHudLayout},
	    {"pictureSpot", 0, 11, &net::PlayerPreferences::pictureSpot},
	    {"pictureMode", net::PictureSmall, net::PictureOff, &net::PlayerPreferences::pictureMode},
	    {"roomColumn", net::MinRoomColumn, net::MaxRoomColumn, &net::PlayerPreferences::roomColumn},
	    {"roomSplit", net::MinRoomSplit, net::MaxRoomSplit, &net::PlayerPreferences::roomSplit},
	    {"readySoundVolume", 10, 100, &net::PlayerPreferences::readySoundVolume},
	};
	for (const Range& r : ranges)
		if (!Integer(j, r.key, r.low, r.high, p.*r.member)) { why = std::string(r.key) + " is not a number this build offers"; return false; }
	p.matchHudNameOffset = net::ReadMatchHudNameOffset(j);
	if (const auto scale = j.find("interfaceScale"); scale != j.end()) {
		if (!scale->is_number()) { why = "interfaceScale is not a number"; return false; }
		p.interfaceScale = scale->get<float>();
	}
	try {
		// A value that is not true or false throws, as in SF4 Ember (BoolPreferenceJson.hxx).
		net::ReadBoolPreferences(j, p);
	} catch (const nlohmann::json::exception&) {
		why = "an on/off setting is not true or false";
		return false;
	}
	p.buttonPrompts = net::ReadButtonPrompts(j);
	p.country = net::ReadCountryPreference(j);
	p.speech = net::ReadSpeechPreferences(j);
	p.roomFilter = net::ReadRoomFilter(j);
	if (j.contains("controllerMappings")) p.controllerMappings = net::ReadControllerMappings(j);
	// A layout that cannot be read is left out; the others load (SF4 Ember's rule).
	if (j.contains("buttonLayouts")) p.buttonLayouts = sf4e::gamepads::ReadLayouts(j, [](unsigned, sf4e::gamepads::LayoutLoadError) {});
	// The room defaults (Create's Public, its rules, a public room's rules), read whole or not at all.
	if (j.contains("roomDefaults") && !net::ReadRoomPreferences(j, p)) { why = "roomDefaults cannot be read"; return false; }
	if (!p.Valid()) { why = "a setting is out of range"; return false; }
	return true;
}

} // namespace

bool Saved::operator==(const Saved& o) const { return lastRoom == o.lastRoom && hostedRooms == o.hostedRooms && ToJson(*this) == ToJson(o); }

Json ToJson(const Saved& saved) {
	Json j{{"version", kVersion}, {"player", PlayerJson(saved.preferences)}};
	if (!saved.lastRoom.empty()) j["lastRoom"] = saved.lastRoom;
	if (!saved.hostedRooms.empty()) j["hostedRooms"] = saved.hostedRooms;
	return j;
}

std::optional<Saved> FromJson(const Json& document, const Saved& defaults, std::string& why) {
	if (!document.is_object()) { why = "not a JSON object"; return std::nullopt; }
	const auto version = document.find("version");
	if (version == document.end() || !version->is_number_integer()) { why = "no version"; return std::nullopt; }
	if (version->get<std::int64_t>() != kVersion) {
		why = "version " + std::to_string(version->get<std::int64_t>()) + ", this build reads " + std::to_string(kVersion);
		return std::nullopt;
	}
	Saved out = defaults;
	if (const auto player = document.find("player"); player != document.end() && !ReadPlayer(*player, out.preferences, why))
		return std::nullopt;
	if (const auto room = document.find("lastRoom"); room != document.end()) {
		if (!room->is_string() || room->get<std::string>().size() > kMaxRoomCode) { why = "lastRoom is not a room code"; return std::nullopt; }
		out.lastRoom = room->get<std::string>();
	}
	// Advisory (Join's warning only): what is not a room code is skipped and said in `why`, never the file refused.
	if (const auto hosted = document.find("hostedRooms"); hosted != document.end()) {
		std::size_t skipped = 0;
		if (!hosted->is_array()) why = "hostedRooms ignored: not a list";
		else
			for (const Json& c : *hosted)
				if (c.is_string() && c.get<std::string>().size() <= kMaxRoomCode) out.hostedRooms.push_back(c.get<std::string>());
				else ++skipped;
		if (skipped) why = "hostedRooms ignored: " + std::to_string(skipped) + " of " + std::to_string(hosted->size()) + " not room codes";
	}
	return out;
}

Loaded Load(const std::filesystem::path& directory, const Saved& defaults) {
	Loaded out;
	out.saved = defaults;
	std::string bytes, error;
	bool missing = false;
	std::error_code there;
	if (!std::filesystem::is_directory(directory, there)) return out; // no data dir yet: nothing was ever saved
	if (!net::json_file::ReadBytes(directory / kFileName, bytes, missing, error)) {
		out.status = Loaded::Status::Defaults;
		out.why = error;
		return out;
	}
	if (missing) return out;
	Json document;
	std::optional<Saved> saved;
	if (net::json_file::Parse(bytes, document, error)) saved = FromJson(document, defaults, out.why);
	else out.why = "not a JSON object";
	if (saved) {
		out.status = Loaded::Status::Read;
		out.saved = std::move(*saved);
		return out;
	}
	out.status = Loaded::Status::Defaults;
	// Kept aside: the next save replaces the file, and the player's old one should still be there to look at.
	std::error_code ec;
	std::filesystem::rename(directory / kFileName, directory / kBadFileName, ec);
	if (ec) {
		std::filesystem::remove(directory / kBadFileName, ec);
		std::filesystem::rename(directory / kFileName, directory / kBadFileName, ec);
	}
	if (!ec) out.why += " (kept as " + std::filesystem::path(kBadFileName).string() + ")";
	return out;
}

bool Save(const std::filesystem::path& directory, const Saved& saved, std::string& error) {
	return net::json_file::Publish(directory, kFileName, ToJson(saved), error);
}

bool ReadFasterDisplay(const std::filesystem::path& directory) noexcept {
	const bool fallback = net::PlayerPreferences{}.fasterDisplay;
	if (directory.empty()) return fallback; // no data dir: never a file beside the game
	try {
		std::string bytes, error, why;
		bool missing = false;
		Json document;
		if (!net::json_file::ReadBytes(directory / kFileName, bytes, missing, error) || missing || !net::json_file::Parse(bytes, document, error))
			return fallback;
		const std::optional<Saved> saved = FromJson(document, Saved{}, why);
		return saved ? saved->preferences.fasterDisplay : fallback;
	} catch (...) {
		return fallback; // DllMain: nothing may escape; LoadSettings sees the file later
	}
}

int RoomDelay(const net::PlayerPreferences& preferences) {
	if (preferences.autoInputDelay) return 0;
	return std::clamp(preferences.inputDelay, 1, room::kMaxDelay);
}

Writer::Writer(std::filesystem::path directory) : directory_(std::move(directory)), thread_([this] { Run(); }) {}

Writer::~Writer() { Stop(); }

void Writer::Queue(const Saved& saved) {
	{
		std::lock_guard<std::mutex> hold(mutex_);
		if (stopping_) return;
		pending_ = saved;
	}
	wake_.notify_one();
}

void Writer::Flush() {
	std::unique_lock<std::mutex> hold(mutex_);
	idle_.wait(hold, [&] { return !pending_ && !writing_; });
}

void Writer::Stop() {
	{
		std::lock_guard<std::mutex> hold(mutex_);
		if (stopping_ && !thread_.joinable()) return;
		stopping_ = true;
	}
	wake_.notify_one();
	if (thread_.joinable()) thread_.join();
}

Writer::Status Writer::GetStatus() {
	std::lock_guard<std::mutex> hold(mutex_);
	return status_;
}

void Writer::Run() {
	std::unique_lock<std::mutex> hold(mutex_);
	for (;;) {
		wake_.wait(hold, [&] { return pending_ || stopping_; });
		if (!pending_) break; // stopping, nothing left to write
		const Saved saved = std::move(*pending_);
		pending_.reset();
		writing_ = true;
		hold.unlock();
		std::error_code ec;
		std::filesystem::create_directories(directory_, ec);
		std::string error;
		const bool ok = Save(directory_, saved, error);
		hold.lock();
		writing_ = false;
		if (ok) {
			++status_.written;
			status_.error.clear();
		} else status_.error = error.empty() ? "the settings file could not be written" : error;
		idle_.notify_all();
	}
	idle_.notify_all();
}

} // namespace sfxt::ember::settings
