// The custom fighters' data hash (src/sfxt/CustomFighterData.hxx): it is the same for the same files and another for
// a changed move file of the same size, a resized model, a file more, a regulation's file, another fighter's folder
// being absent; files of fighters not asked for and files elsewhere do not count. On a game folder of the test's own.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "CustomFighterData.hxx"
#include "test_support.hxx"

namespace fs = std::filesystem;
using sfxt::customdata::Hash;

namespace {

void Put(const fs::path& game, const char* relative, const std::string& bytes) {
	const fs::path path = game / relative;
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
}

fs::path FreshGame(const char* name) {
	const fs::path game = fs::temp_directory_path() / "sfxt-custom-fighter-data-test" / name;
	fs::remove_all(game);
	fs::create_directories(game);
	return game;
}

void PutAlex(const fs::path& game) {
	Put(game, "resource/CMN/battle/chara/ALX/ALX.bac", "moves-1");
	Put(game, "resource/CMN/battle/chara/ALX/ALX.bcm", "commands");
	Put(game, "resource/CMN/battle/chara/ALX/ALX_01.obj.emo", "model-bytes");
	Put(game, "resource/CMN/battle/chara/ALX/sound/ALX_CV2_E.acb", "cues");
	Put(game, "patch/CMN/battle/regulation/latest/ALX/ALX.bac", "moves-latest");
	Put(game, "stream/CMN/battle/chara/ALX/sound/ALX_CV2_E.awb", "audio");
}

void TheSameFilesHashTheSame() {
	const fs::path a = FreshGame("same-a"), b = FreshGame("same-b");
	PutAlex(a);
	PutAlex(b);
	CHECK_EQ(Hash(a.wstring(), {"ALX"}), Hash(b.wstring(), {"ALX"}));
	// The game folder's own name and a file name's case are not part of it.
	fs::rename(b / "resource/CMN/battle/chara/ALX/ALX.bcm", b / "resource/CMN/battle/chara/ALX/alx.BCM");
	CHECK_EQ(Hash(a.wstring(), {"ALX"}), Hash(b.wstring(), {"ALX"}));
}

void WhatABattleReadsCountsByItsBytes() {
	const fs::path game = FreshGame("bytes");
	PutAlex(game);
	const std::uint64_t before = Hash(game.wstring(), {"ALX"});
	// Moves, commands and voice cues of the same size but other bytes.
	Put(game, "resource/CMN/battle/chara/ALX/ALX.bac", "moves-2");
	const std::uint64_t moves = Hash(game.wstring(), {"ALX"});
	CHECK(moves != before);
	Put(game, "resource/CMN/battle/chara/ALX/ALX.bcm", "COMMANDS");
	const std::uint64_t commands = Hash(game.wstring(), {"ALX"});
	CHECK(commands != moves);
	Put(game, "resource/CMN/battle/chara/ALX/sound/ALX_CV2_E.acb", "CUES");
	const std::uint64_t cues = Hash(game.wstring(), {"ALX"});
	CHECK(cues != commands);
	Put(game, "patch/CMN/battle/regulation/latest/ALX/ALX.bac", "MOVES-LATEST");
	CHECK(Hash(game.wstring(), {"ALX"}) != cues);
}

void TheRestCountsByItsSize() {
	const fs::path game = FreshGame("sizes");
	PutAlex(game);
	const std::uint64_t before = Hash(game.wstring(), {"ALX"});
	Put(game, "resource/CMN/battle/chara/ALX/ALX_01.obj.emo", "MODEL-BYTES"); // the same size
	CHECK_EQ(Hash(game.wstring(), {"ALX"}), before);
	Put(game, "resource/CMN/battle/chara/ALX/ALX_01.obj.emo", "a longer model");
	const std::uint64_t resized = Hash(game.wstring(), {"ALX"});
	CHECK(resized != before);
	Put(game, "resource/CMN/battle/chara/ALX/ALX_02.obj.emo", "");
	const std::uint64_t added = Hash(game.wstring(), {"ALX"});
	CHECK(added != resized);
	Put(game, "stream/CMN/battle/chara/ALX/sound/ALX_CV2_E.awb", "more audio");
	CHECK(Hash(game.wstring(), {"ALX"}) != added);
}

void OnlyTheFightersAskedForCount() {
	const fs::path game = FreshGame("others");
	PutAlex(game);
	const std::uint64_t alex = Hash(game.wstring(), {"ALX"});
	// Another fighter's files, a regulation of another fighter, a file beside the fighters' folders.
	Put(game, "resource/CMN/battle/chara/RYU/RYU.bac", "ryu");
	Put(game, "patch/CMN/battle/regulation/v4/RYU/RYU.bac", "ryu-v4");
	Put(game, "resource/CMN/battle/chara/readme.txt", "notes");
	Put(game, "resource/CMN/ui/ALX/face.dds", "face");
	CHECK_EQ(Hash(game.wstring(), {"ALX"}), alex);
	// A second custom fighter counts, with files and without; the order is the roster's.
	const std::uint64_t absent = Hash(game.wstring(), {"ALX", "ZZ9"});
	CHECK(absent != alex);
	Put(game, "resource/CMN/battle/chara/ZZ9/ZZ9.bac", "zz9");
	const std::uint64_t both = Hash(game.wstring(), {"ALX", "ZZ9"});
	CHECK(both != absent);
	CHECK(Hash(game.wstring(), {"ZZ9", "ALX"}) != both);
	// A folder that is not there at all is a fighter without files, not an error.
	CHECK_EQ(Hash((game / "nowhere").wstring(), {"ALX"}), Hash(FreshGame("empty").wstring(), {"ALX"}));
}

// A file that cannot be read is named: the hash is of the rest, and the log can say why two copies differ.
void WhatCannotBeReadIsNamed() {
	const fs::path game = FreshGame("unreadable");
	PutAlex(game);
	std::vector<std::string> unreadable;
	const std::uint64_t whole = Hash(game.wstring(), {"ALX"}, &unreadable);
	CHECK(unreadable.empty());
	FILE* held = _wfsopen((game / "resource/CMN/battle/chara/ALX/ALX.bac").c_str(), L"rb", _SH_DENYRW);
	CHECK(held != nullptr);
	CHECK(Hash(game.wstring(), {"ALX"}, &unreadable) != whole);
	CHECK_EQ(unreadable.size(), std::size_t{1});
	if (!unreadable.empty()) CHECK(unreadable[0] == "resource\\cmn\\battle\\chara\\alx\\alx.bac");
	if (held) std::fclose(held);
}

} // namespace

int main() {
	TheSameFilesHashTheSame();
	WhatABattleReadsCountsByItsBytes();
	TheRestCountsByItsSize();
	OnlyTheFightersAskedForCount();
	WhatCannotBeReadIsNamed();
	fs::remove_all(fs::temp_directory_path() / "sfxt-custom-fighter-data-test");
	std::puts("SfxtCustomFighterData: ok");
	return 0;
}
