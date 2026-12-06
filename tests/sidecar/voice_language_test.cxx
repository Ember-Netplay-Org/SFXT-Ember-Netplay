// The voice language the room fingerprint carries (net/VoiceLanguage.hxx): as SFTK.exe 0x7956E0 decides it.
#include "net/VoiceLanguage.hxx"
#include "test_support.hxx"

using sfxt::net::InterfaceLanguage;
using sfxt::net::JapaneseVoices;
using sfxt::net::SeedLanguage;

bool Same(const char* a, const char* b) { return !strcmp(a, b); }

int main() {
	CHECK(JapaneseVoices("JPN", nullptr));
	CHECK(!JapaneseVoices("ENG", "1041"));     // language.cfg wins over the registry
	CHECK(!JapaneseVoices("FRA", nullptr));
	CHECK(JapaneseVoices("jpn", "1041"));      // a name the game does not know (it compares case-sensitively): the registry
	CHECK(!JapaneseVoices("jpn", nullptr));
	CHECK(JapaneseVoices(nullptr, "1041"));    // no language.cfg
	CHECK(!JapaneseVoices(nullptr, "1033"));
	CHECK(!JapaneseVoices(nullptr, nullptr));  // neither: English
	// Ember's own language.cfg, seeded once from the game's choice as it stands, and the seed keeps the voices the same.
	CHECK(Same(SeedLanguage("GER", "1041"), "GER")); // language.cfg wins over the registry
	CHECK(Same(SeedLanguage("jpn", "1041"), "JPN")); // a name the game does not know: the registry
	CHECK(Same(SeedLanguage(nullptr, "1041"), "JPN"));
	CHECK(Same(SeedLanguage(nullptr, "1036"), "FRA"));
	CHECK(Same(SeedLanguage(nullptr, "9999"), "ENG"));
	CHECK(Same(SeedLanguage(nullptr, nullptr), "ENG"));
	for (const char* registry : {"1041", "1033", "1036", static_cast<const char*>(nullptr)})
		CHECK(JapaneseVoices(SeedLanguage(nullptr, registry), nullptr) == JapaneseVoices(nullptr, registry));
	// The game's language as Ember's interface names it: the same three letters where both games have the language.
	CHECK(Same(InterfaceLanguage("JPN"), "JPN"));
	CHECK(Same(InterfaceLanguage("ENG"), "ENG"));
	CHECK(Same(InterfaceLanguage("GER"), "GER"));
	CHECK(Same(InterfaceLanguage("POR"), "BRA")); // Ember's one Portuguese is Brazilian
	CHECK(Same(InterfaceLanguage("CHS"), "CHI")); // Simplified Chinese
	CHECK(Same(InterfaceLanguage("CHT"), ""));    // Ember has no Traditional Chinese: Automatic to Windows
	CHECK(Same(InterfaceLanguage("XYZ"), ""));    // a name the game does not know
	CHECK(Same(InterfaceLanguage(nullptr), ""));
	// The interface language of the seed: a Japanese registry, no language.cfg.
	CHECK(Same(InterfaceLanguage(SeedLanguage(nullptr, "1041")), "JPN"));
	for (const char* name : sfxt::net::kGameLanguages) {
		const char* code = InterfaceLanguage(name);
		CHECK(!code || strlen(code) == 0 || strlen(code) == 3);
	}
	return 0;
}
