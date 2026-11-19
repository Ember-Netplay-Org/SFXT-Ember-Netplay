// The voice language the room fingerprint carries (net/VoiceLanguage.hxx): as SFTK.exe 0x7956E0 decides it.
#include "net/VoiceLanguage.hxx"
#include "test_support.hxx"

using sfxt::net::JapaneseVoices;

int main() {
	CHECK(JapaneseVoices("JPN", nullptr));
	CHECK(!JapaneseVoices("ENG", "1041"));     // language.cfg wins over the registry
	CHECK(!JapaneseVoices("FRA", nullptr));
	CHECK(JapaneseVoices("jpn", "1041"));      // a name the game does not know (it compares case-sensitively): the registry
	CHECK(!JapaneseVoices("jpn", nullptr));
	CHECK(JapaneseVoices(nullptr, "1041"));    // no language.cfg
	CHECK(!JapaneseVoices(nullptr, "1033"));
	CHECK(!JapaneseVoices(nullptr, nullptr));  // neither: English
	return 0;
}
