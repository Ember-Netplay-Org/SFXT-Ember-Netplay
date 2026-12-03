#include "Identity.hxx"

#include "DataDir.hxx"

#include <nlohmann/json.hpp>

#include <fstream>
#include <sstream>

namespace xlive {
namespace {

std::optional<std::string> SavedName() {
	const std::wstring dir = DataDirFromEnvironment();
	if (dir.empty()) return std::nullopt;
	std::ifstream file(DataFile(dir, kSettingsFile), std::ios::binary);
	if (!file) return std::nullopt;
	std::ostringstream text;
	text << file.rdbuf();
	return SavedDisplayName(text.str());
}

} // namespace

std::optional<std::string> SavedDisplayName(const std::string& json) {
	const nlohmann::json document = nlohmann::json::parse(json, nullptr, false);
	if (!document.is_object()) return std::nullopt;
	const auto version = document.find("version");
	if (version == document.end() || !version->is_number_integer() || version->get<int64_t>() != kSettingsVersion) return std::nullopt;
	const auto player = document.find("player");
	if (player == document.end() || !player->is_object()) return std::nullopt;
	const auto name = player->find("displayName");
	if (name == player->end() || !name->is_string()) return std::nullopt;
	// PlayerPreferences::Valid's name rule: a file with another name is one the sidecar does not load.
	const std::string text = name->get<std::string>();
	if (text.empty() || text.size() >= 32) return std::nullopt;
	for (unsigned char c : text)
		if (c < 32 || c == 127) return std::nullopt;
	return text;
}

std::optional<std::string> DisplayName(const std::string& name) {
	std::string out;
	for (char c : name)
		if (c >= 0x20 && c <= 0x7E) out.push_back(c);
	const size_t first = out.find_first_not_of(' ');
	if (first == std::string::npos) return std::nullopt;
	out = out.substr(first, out.find_last_not_of(' ') - first + 1);
	if (out.size() > kMaxUserName) out.resize(kMaxUserName);
	return out;
}

Identity MakeIdentity(const std::optional<std::string>& savedName) {
	Identity id;
	if (savedName) id.name = DisplayName(*savedName).value_or(kDefaultUserName);
	return id;
}

Identity IdentityFromSettings() { return MakeIdentity(SavedName()); }

} // namespace xlive
