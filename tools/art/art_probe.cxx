// SfxtArtProbe: runs the picker's art pipeline (src/ember/SfxtArtFiles, SfxtArchive, SfxtPortraits, SfxtSelectLayout)
// against a game folder and writes what it found to a scratch folder, so the mapping can be looked at:
//
//   SfxtArtProbe <game folder> <output folder>
//
//   <output>/manifest.tsv          one row per fighter picture, stage picture, the Random stage and Battle Class
//                                  emblem: what was found (file, layer, entry, the part of it shown, size, format)
//                                  or why not
//   <output>/<kind>/<CODE>.dds     each picture found, the entry's bytes as they are
//   <output>/boards.txt            the fighter and stage boards as the game's layouts place them
//
// tools/art/dump_art.py turns the folder into PNG contact sheets. A developer program: it reads the game folder and
// writes only under the output folder. Each emblem is also decoded and cut to its painted shape as the shell draws it
// (SfxtDds), and the shape printed. The exit code is 0 when every fighter has a face, every Versus stage a picture and
// every Battle Class its emblem, 1 when something is missing, 2 for a usage error.
#include "ember/SfxtArchive.hxx"
#include "ember/SfxtArtFiles.hxx"
#include "ember/SfxtDds.hxx"
#include "ember/SfxtPortraits.hxx"
#include "ember/SfxtRanks.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtSelectLayout.hxx"

#include <cstdio>
#include <fstream>
#include <map>
#include <string>
#include <system_error>
#include <vector>

using namespace sfxte;
using namespace sfxte::art;

namespace {

const char* FormatName(PixelFormat format)
{
	switch (format) {
	case PixelFormat::Dxt1: return "DXT1";
	case PixelFormat::Dxt3: return "DXT3";
	case PixelFormat::Dxt5: return "DXT5";
	case PixelFormat::Bgra32: return "BGRA32";
	case PixelFormat::Other: break;
	}
	return "other";
}

class Probe {
public:
	Probe(std::filesystem::path game, std::filesystem::path out) : game_(std::move(game)), out_(std::move(out))
	{
		manifest_.open(out_ / "manifest.tsv", std::ios::binary);
		manifest_ << "kind\tid\tcode\tname\tstatus\tfile\tentry\tarea\tpicture\n";
	}
	bool Ready() const { return manifest_.good(); }

	// One row: the picture `ref` names, extracted to <kind>/<code>.dds, or why there is none. True when found.
	bool Row(const char* kind, int id, const std::string& code, const std::string& name, const ArtRef* ref)
	{
		std::string status = "missing: the game has no such picture", file = "-", entry = "-", area = "-",
			    picture = "-";
		if (ref) {
			std::error_code error;
			const auto inLayer = std::filesystem::relative(ref->file.path, game_ / LayerFolder(ref->file.layer), error);
			file = std::string(LayerFolder(ref->file.layer)) + ":" + (error ? ref->file.path : inLayer).generic_string();
			entry = ref->entry;
			area = std::to_string(ref->area.u0) + "," + std::to_string(ref->area.v0) + "," +
				std::to_string(ref->area.u1) + "," + std::to_string(ref->area.v1);
			status = Extract(*ref, std::string(kind) + "/" + code + ".dds", picture);
		}
		manifest_ << kind << '\t' << id << '\t' << code << '\t' << name << '\t' << status << '\t' << file << '\t'
			  << entry << '\t' << area << '\t' << picture << '\n';
		return status.rfind("found", 0) == 0;
	}

	// The picture `ref` names, decoded whole and cut to its painted shape: "<width>x<height>", or why it is not.
	std::string Ink(const ArtRef& ref)
	{
		const auto& archive = Archive(ref.file.path);
		if (const auto* error = std::get_if<ArchiveError>(&archive)) return Describe(*error);
		const Emb& emb = std::get<Emb>(archive);
		const EmbEntry* entry = emb.Find(ref.entry);
		const auto pixels = entry ? DecodeDds(emb.Data(*entry), ref.area, 64) : std::nullopt;
		if (!pixels) return "does not decode";
		const Pixels ink = CroppedToInk(*pixels);
		return std::to_string(ink.width) + "x" + std::to_string(ink.height);
	}

private:
	// The archive at `path`, read once.
	const Result<Emb>& Archive(const std::filesystem::path& path)
	{
		const auto key = path.generic_string();
		auto it = archives_.find(key);
		if (it == archives_.end()) it = archives_.emplace(key, ReadEmb(path)).first;
		return it->second;
	}

	std::string Extract(const ArtRef& ref, const std::string& relative, std::string& picture)
	{
		const auto& archive = Archive(ref.file.path);
		if (const auto* error = std::get_if<ArchiveError>(&archive)) return std::string("missing: ") + Describe(*error);
		const Emb& emb = std::get<Emb>(archive);
		const EmbEntry* entry = emb.Find(ref.entry);
		if (!entry) return "missing: no such entry";
		const auto bytes = emb.Data(*entry);
		const auto header = ReadDdsHeader(bytes);
		if (!header) return "missing: not a DDS";
		std::error_code error;
		std::filesystem::create_directories((out_ / relative).parent_path(), error);
		std::ofstream dds(out_ / relative, std::ios::binary);
		dds.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		if (!dds) return "missing: could not write " + relative;
		picture = relative;
		return "found " + std::to_string(header->width) + "x" + std::to_string(header->height) + " " +
			FormatName(header->format);
	}

	std::filesystem::path game_, out_;
	std::ofstream manifest_;
	std::map<std::string, Result<Emb>> archives_;
};

// The board the game's layout at `relative` gives, as text: a code per cell, "..." for none, "RND" for Random.
void WriteBoard(std::ostream& out, const std::filesystem::path& game, std::string_view relative, int count,
	int (*idOf)(const char*), const char* (*codeOf)(int), std::string_view randomToken)
{
	out << relative << ":\n";
	const auto file = Locate(game, relative);
	auto text = file ? ReadGameFile(file->path) : Result<Bytes>(ArchiveError::Missing);
	if (const auto* error = std::get_if<ArchiveError>(&text)) {
		out << "  " << Describe(*error) << "\n\n";
		return;
	}
	const auto layout = ParseSelectLayout(std::get<Bytes>(text));
	if (const auto* error = std::get_if<LayoutError>(&layout)) {
		out << "  " << Describe(*error) << "\n\n";
		return;
	}
	const Board board = PlaceOnBoard(std::get<SelectLayout>(layout), count,
		[&](std::string_view token) { return idOf(std::string(token).c_str()); }, randomToken);
	std::vector<std::string> grid(static_cast<std::size_t>(board.rows * board.columns), "...");
	for (const BoardCell& cell : board.cells)
		grid[static_cast<std::size_t>(cell.row * board.columns + cell.column)] = cell.id == kRandomCell ? "RND" : codeOf(cell.id);
	for (int row = 0; row < board.rows; ++row) {
		out << " ";
		for (int column = 0; column < board.columns; ++column)
			out << ' ' << grid[static_cast<std::size_t>(row * board.columns + column)];
		out << '\n';
	}
	for (const auto& token : board.skipped) out << "  skipped " << token << '\n';
	out << '\n';
}

} // namespace

int main(int argc, char** argv)
{
	if (argc != 3) {
		std::fprintf(stderr, "usage: SfxtArtProbe <game folder> <output folder>\n");
		return 2;
	}
	const std::filesystem::path game = argv[1], out = argv[2];
	std::error_code error;
	std::filesystem::create_directories(out, error);
	Probe probe(game, out);
	if (!probe.Ready()) {
		std::fprintf(stderr, "cannot write %s\n", (out / "manifest.tsv").string().c_str());
		return 2;
	}
	std::vector<std::string> fighterCodes, stageCodes;
	for (int id = 0; id < roster::FighterCount(); ++id) fighterCodes.push_back(roster::FighterAt(id)->code);
	for (int id = 0; id < roster::StageCount(); ++id) stageCodes.push_back(roster::StageAt(id)->code);
	const ArtIndex index = ArtIndex::Read(game, fighterCodes, stageCodes);
	for (const auto& problem : index.Problems()) std::printf("problem: %s\n", problem.c_str());

	static constexpr struct {
		FighterArt art;
		const char* kind;
	} kFighterKinds[] = {{FighterArt::Face, "fighter-face"}, {FighterArt::Seat1P, "fighter-seat-1p"},
		{FighterArt::Seat2P, "fighter-seat-2p"}};
	int faces = 0;
	for (const auto& [art, kind] : kFighterKinds) {
		int found = 0;
		for (int id = 0; id < roster::FighterCount(); ++id) {
			const roster::Fighter& fighter = *roster::FighterAt(id);
			found += probe.Row(kind, id, fighter.code, fighter.name, index.Fighter(id, art));
		}
		if (art == FighterArt::Face) faces = found;
		std::printf("%-16s %d/%d\n", kind, found, roster::FighterCount());
	}
	int stages = 0, versus = 0, versusFound = 0;
	for (int id = 0; id < roster::StageCount(); ++id) {
		const roster::Stage& stage = *roster::StageAt(id);
		const bool found = probe.Row("stage", id, stage.code, stage.name, index.Stage(id));
		stages += found;
		if (stage.versus) {
			++versus;
			versusFound += found;
		}
	}
	const bool random = probe.Row("stage", roster::StageCount(), "RND", "Random", index.RandomStage());
	std::printf("%-16s %d/%d, Random %s\n", "stage", stages, roster::StageCount(), random ? "found" : "missing");
	int emblems = 0;
	for (int band = 1; band <= ember::RankingClassCount; ++band) {
		const ember::RankingClass& shown = ranks::kBattleClasses[band - 1];
		const std::optional<ArtRef> emblem = index.ClassEmblem(shown.emblem);
		const char* name = shown.name ? shown.name : shown.msgid;
		const bool found = probe.Row("class", band, shown.emblem, name, emblem ? &*emblem : nullptr);
		emblems += found;
		const std::string ink = found ? "ink " + probe.Ink(*emblem) : "missing";
		std::printf("  band %2d %-18s %s\n", band, name, ink.c_str());
	}
	std::printf("%-16s %d/%d\n", "class", emblems, ember::RankingClassCount);

	std::ofstream boards(out / "boards.txt", std::ios::binary);
	WriteBoard(boards, game, files::kFighterLayout, roster::FighterCount(), roster::FighterIdOf,
		[](int id) { return roster::FighterAt(id)->code; }, kRandomFighterToken);
	WriteBoard(boards, game, files::kStageLayout, roster::StageCount(), roster::StageIdOf,
		[](int id) { return roster::StageAt(id)->code; }, kRandomStageToken);
	return faces == roster::FighterCount() && versusFound == versus && emblems == ember::RankingClassCount ? 0 : 1;
}
