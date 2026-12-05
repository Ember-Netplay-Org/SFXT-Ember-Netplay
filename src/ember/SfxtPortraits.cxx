#include "ember/SfxtPortraits.hxx"

#include <algorithm>

namespace sfxte::art {

namespace {

constexpr std::string_view kSeatEntries[] = {"ch_face_1p.dds", "ch_face_2p.dds"};
constexpr std::string_view kRandomStageEntry = "stage_icon_RND_fg.dds";

// Where each GemArt is: an icon of gem_icon.emz whole, or a pip of the HUD's gem_cmn.dds (512x128), whose bottom row
// holds them 32 pixels apart from x 7, y 57, 17x13 each, in the icons' category order then grey (empty) and black.
struct GemSource {
	std::string_view file;
	std::string_view entry;
	UvRect area;
};
constexpr UvRect Pip(int place)
{
	const float x = 7.f + 32.f * static_cast<float>(place);
	return {x / 512.f, 57 / 128.f, (x + 17.f) / 512.f, 70 / 128.f};
}
constexpr std::string_view kGemPips = "gem_cmn.dds";
constexpr GemSource kGemSources[kGemArts] = {
	{files::kGemIcons, "gemicon_atk.dds", {}}, {files::kGemIcons, "gemicon_def.dds", {}}, {files::kGemIcons, "gemicon_spe.dds", {}},
	{files::kGemIcons, "gemicon_vit.dds", {}}, {files::kGemIcons, "gemicon_sp.dds", {}}, {files::kGemIcons, "gemicon_ass.dds", {}},
	{files::kGemIcons, "gemicon_slot.dds", {}}, {files::kGemIcons, "gemicon_time.dds", {}}, {files::kGemIcons, "gemicon_up.dds", {}},
	{files::kGemIcons, "gemicon_down.dds", {}},
	{files::kGemHud, kGemPips, Pip(0)}, {files::kGemHud, kGemPips, Pip(1)}, {files::kGemHud, kGemPips, Pip(2)},
	{files::kGemHud, kGemPips, Pip(3)}, {files::kGemHud, kGemPips, Pip(4)}, {files::kGemHud, kGemPips, Pip(5)},
	{files::kGemHud, kGemPips, Pip(6)},
};

// The names of the face archive's entries, and its file; no file when the game has none or it cannot be read.
struct FaceArchive {
	std::optional<GameFile> file;
	std::vector<std::string> names;
};

FaceArchive ReadFaces(const std::filesystem::path& gameRoot, std::vector<std::string>& problems)
{
	auto file = Locate(gameRoot, files::kFaces);
	if (!file) return {};
	auto emb = ReadEmb(file->path);
	if (const auto* error = std::get_if<ArchiveError>(&emb)) {
		problems.push_back(std::string(files::kFaces) + ": " + Describe(*error));
		return {};
	}
	FaceArchive archive{std::move(file), {}};
	for (const auto& entry : std::get<Emb>(emb).Entries()) archive.names.push_back(entry.name);
	return archive;
}

// The entry `entry` of the file at `relative`, shown whole, when the game has the file.
std::optional<ArtRef> Whole(const std::filesystem::path& gameRoot, std::string_view relative, std::string_view entry)
{
	auto file = Locate(gameRoot, relative);
	if (!file) return std::nullopt;
	return ArtRef{std::move(*file), std::string(entry), UvRect{}};
}

const ArtRef* PictureOf(const std::optional<ArtRef>& picture)
{
	return picture ? &*picture : nullptr;
}

bool IsDigit(char c)
{
	return c >= '0' && c <= '9';
}

bool EndsWith(std::string_view text, std::string_view end)
{
	return text.size() >= end.size() && text.substr(text.size() - end.size()) == end;
}

} // namespace

std::string files::HudArchive(std::string_view code)
{
	std::string path = "CMN/battle/chara/";
	path.append(code).append("/").append(code).append(".hud.emz");
	return path;
}

std::string_view StageFileCode(std::string_view code)
{
	// The only stage whose pictures carry another code: GOE is in no const.lua table, the picture numbered 02 shows the
	// elevator's shaft over the Earth, and every other stage has a picture under its own code.
	return code == "ELV" ? std::string_view("GOE") : code;
}

std::optional<std::string> NumberedName(const std::vector<std::string>& names, std::string_view prefix,
	std::string_view code, std::string_view suffix)
{
	const std::size_t length = prefix.size() + 3 + code.size() + suffix.size();
	const auto found = std::find_if(names.begin(), names.end(), [&](std::string_view name) {
		return name.size() == length && name.substr(0, prefix.size()) == prefix && IsDigit(name[prefix.size()]) &&
			IsDigit(name[prefix.size() + 1]) && name[prefix.size() + 2] == '_' &&
			name.substr(prefix.size() + 3, code.size()) == code && EndsWith(name, suffix);
	});
	if (found == names.end()) return std::nullopt;
	return *found;
}

ArtIndex ArtIndex::Read(const std::filesystem::path& gameRoot, const std::vector<std::string>& fighterCodes,
	const std::vector<std::string>& stageCodes, const std::vector<std::string>& emblemEntries)
{
	ArtIndex index;
	const FaceArchive faces = ReadFaces(gameRoot, index.problems_);
	index.fighters_.resize(fighterCodes.size());
	for (std::size_t id = 0; id < fighterCodes.size(); ++id) {
		const std::string& code = fighterCodes[id];
		FighterPictures& pictures = index.fighters_[id];
		// Names come only from an archive that was read, so a name means a file.
		if (auto name = NumberedName(faces.names, "ws_face", code, ".dds"))
			pictures.face = ArtRef{*faces.file, std::move(*name), UvRect{}};
		const std::string hud = files::HudArchive(code);
		pictures.seat1P = Whole(gameRoot, hud, kSeatEntries[0]);
		pictures.seat2P = Whole(gameRoot, hud, kSeatEntries[1]);
	}

	const auto stageFiles = FilesIn(gameRoot, files::kStageFolder);
	std::vector<std::string> stageNames;
	for (const auto& file : stageFiles) stageNames.push_back(file.path.filename().string());
	index.stages_.resize(stageCodes.size());
	for (std::size_t id = 0; id < stageCodes.size(); ++id) {
		const auto name = NumberedName(stageNames, "stage_image_", StageFileCode(stageCodes[id]), ".emz");
		if (!name) continue;
		const auto file = std::find_if(stageFiles.begin(), stageFiles.end(),
			[&](const GameFile& f) { return f.path.filename().string() == *name; });
		// The picture file holds one entry, named as the file with .dds for .emz.
		index.stages_[id] = ArtRef{*file, name->substr(0, name->size() - 4) + ".dds", kStageCard};
	}
	index.randomStage_ = Whole(gameRoot, files::kStageIcons, kRandomStageEntry);
	for (const std::string& entry : emblemEntries) index.classEmblems_.push_back(Whole(gameRoot, files::kClassEmblems, entry));
	for (std::size_t art = 0; art < index.gems_.size(); ++art) {
		const GemSource& source = kGemSources[art];
		if (auto picture = Whole(gameRoot, source.file, source.entry)) {
			picture->area = source.area;
			index.gems_[art] = std::move(*picture);
		}
	}
	return index;
}

const ArtRef* ArtIndex::Fighter(int fighter, FighterArt art) const
{
	if (fighter < 0 || static_cast<std::size_t>(fighter) >= fighters_.size()) return nullptr;
	const FighterPictures& pictures = fighters_[fighter];
	switch (art) {
	case FighterArt::Face: return PictureOf(pictures.face);
	case FighterArt::Seat1P: return PictureOf(pictures.seat1P);
	case FighterArt::Seat2P: return PictureOf(pictures.seat2P);
	}
	return nullptr;
}

const ArtRef* ArtIndex::Stage(int stage) const
{
	if (stage < 0 || static_cast<std::size_t>(stage) >= stages_.size()) return nullptr;
	return PictureOf(stages_[stage]);
}

const ArtRef* ArtIndex::RandomStage() const
{
	return PictureOf(randomStage_);
}

const ArtRef* ArtIndex::Gem(GemArt art) const
{
	const auto at = static_cast<std::size_t>(art);
	return at < gems_.size() ? PictureOf(gems_[at]) : nullptr;
}

const ArtRef* ArtIndex::ClassEmblem(int index) const
{
	if (index < 0 || static_cast<std::size_t>(index) >= classEmblems_.size()) return nullptr;
	return PictureOf(classEmblems_[index]);
}

} // namespace sfxte::art
