#pragma once

// What the launcher keeps in Ember's settings (the library's SettingsStore beside the launcher, its launcher section,
// SFxTEmber\settings.json): the game folder the player chose (gameDirectory, the library's key, SF4 and SFV Ember's too;
// GameChoice.hxx), the v1.1 folder whose player was told it plays offline (offlineNoted: told once per folder), and the
// answer to the save question (saveQuestion: asked once, FirstStart.hxx). Folders are UTF-8. The conversion is inline
// (the unit test includes this header alone); the launcher reads and writes the store.

#include <string>

#include <nlohmann/json.hpp>

namespace sfxt::launchersettings {

enum class SaveQuestion { Unasked, Copied, StartedFresh };

struct Settings {
	std::string gameDirectory, offlineNoted;
	SaveQuestion saveQuestion = SaveQuestion::Unasked;
};

constexpr const char* kSaveQuestionWords[] = {"unasked", "copied", "fresh"};

inline Settings FromJson(const nlohmann::json& values) {
	Settings s;
	const auto text = [&](const char* key) {
		const auto value = values.is_object() ? values.find(key) : values.end();
		return value != values.end() && value->is_string() ? value->get<std::string>() : std::string();
	};
	s.gameDirectory = text("gameDirectory");
	s.offlineNoted = text("offlineNoted");
	const std::string answer = text("saveQuestion");
	for (int i = 0; i < 3; ++i)
		if (answer == kSaveQuestionWords[i]) s.saveQuestion = static_cast<SaveQuestion>(i);
	return s;
}

inline nlohmann::json ToJson(const Settings& s) {
	return {{"gameDirectory", s.gameDirectory}, {"offlineNoted", s.offlineNoted},
	        {"saveQuestion", kSaveQuestionWords[static_cast<int>(s.saveQuestion)]}};
}

} // namespace sfxt::launchersettings
