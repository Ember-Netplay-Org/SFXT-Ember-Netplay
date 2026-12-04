// The game's pictures as Ember's textures (SfxtPictures.hxx).
#include "ember/SfxtPictures.hxx"

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtDds.hxx"
#include "ember/SfxtRoster.hxx"
#include "preview/PreviewImage.hxx"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

namespace sfxte {

namespace {

using Clock = std::chrono::steady_clock;
// A face is shown at its own 128 pixels; a stage card at most 320 across (its 624-pixel card, halved once).
constexpr int kFaceSide = 128;
constexpr int kStageSide = 320;
constexpr int kStageCost = 4;

double Ms(Clock::duration d)
{
	return std::chrono::duration<double, std::milli>(d).count();
}

std::vector<std::string> Codes(int count, const char* (*codeAt)(int))
{
	std::vector<std::string> codes;
	for (int id = 0; id < count; ++id) codes.emplace_back(codeAt(id));
	return codes;
}

} // namespace

GameArt ReadGameArt(const std::filesystem::path& gameRoot)
{
	const std::vector<std::string> fighters = Codes(roster::FighterCount(), [](int id) { return roster::FighterAt(id)->code; });
	const std::vector<std::string> stages = Codes(roster::StageCount(), [](int id) { return roster::StageAt(id)->code; });
	GameArt art{art::ArtIndex::Read(gameRoot, fighters, stages), {}, {}, {}};
	art.problems = art.pictures.Problems();
	const auto board = [&](std::string_view file, const std::vector<std::string>& codes, std::string_view random) {
		art::ReadBoardResult read = art::ReadBoard(gameRoot, file, codes, random);
		if (read.problem) art.problems.push_back(std::move(*read.problem));
		return std::move(read.board);
	};
	art.fighters = board(art::files::kFighterLayout, fighters, art::kRandomFighterToken);
	art.stages = board(art::files::kStageLayout, stages, art::kRandomStageToken);
	return art;
}

PictureStore::PictureStore(std::filesystem::path gameRoot, Logger log) : log_(std::move(log))
{
	reading_ = std::async(std::launch::async, [root = std::move(gameRoot), log = log_] {
		const Clock::time_point start = Clock::now();
		GameArt art = ReadGameArt(root);
		char line[96];
		std::snprintf(line, sizeof(line), "pictures: the game's art read in %.1f ms (%zu problems)", Ms(Clock::now() - start),
			art.problems.size());
		if (log) log(line);
		return art;
	});
}

PictureStore::~PictureStore()
{
	ReleaseAll();
}

void PictureStore::BeginFrame(int frame, unsigned generation, const MakeUploader& make)
{
	if (frame != frame_) {
		frame_ = frame;
		spent_ = 0;
	}
	if (generation == generation_ && uploader_) return;
	ReleaseAll();
	generation_ = generation;
	uploader_ = make();
}

const GameArt* PictureStore::Art()
{
	if (!art_ && reading_.valid() && reading_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
		art_ = reading_.get();
		for (const std::string& problem : art_->problems)
			if (log_) log_("pictures: " + problem);
	}
	return art_ ? &*art_ : nullptr;
}

sf4e::ui::SelectionImage PictureStore::Face(int fighter)
{
	return Image(Kind::Face, fighter, kFrameBudget);
}

sf4e::ui::SelectionImage PictureStore::Stage(int stage)
{
	return Image(Kind::Stage, stage, kFrameBudget);
}

sf4e::ui::SelectionImage PictureStore::RandomStage()
{
	return Image(Kind::RandomStage, 0, kFrameBudget);
}

sf4e::ui::SelectionImage PictureStore::Look(int fighter, int costume, const std::optional<std::filesystem::path>& file,
	std::uint32_t revision)
{
	const std::pair<Kind, int> key{Kind::Look, fighter * roster::kMaxCostumes + costume};
	auto known = pictures_.find(key);
	if (known != pictures_.end() && known->second.revision != revision) {
		if (known->second.texture && uploader_) uploader_->Release(known->second.texture);
		pictures_.erase(known);
		known = pictures_.end();
	}
	if (known == pictures_.end()) {
		if (!file || !uploader_ || (spent_ > 0 && spent_ + kLookCost > kFrameBudget)) return {};
		spent_ += kLookCost;
		const Clock::time_point start = Clock::now();
		Picture picture = LoadLook(*file);
		picture.revision = revision;
		Note(Clock::now() - start);
		ForgetOldestLook();
		known = pictures_.emplace(key, picture).first;
	}
	known->second.drawn = frame_;
	sf4e::ui::SelectionImage image;
	image.texture = known->second.texture;
	image.width = known->second.width;
	image.height = known->second.height;
	image.missing = known->second.missing;
	return image;
}

void PictureStore::Prefetch()
{
	if (!Art() || !uploader_) return;
	std::vector<std::pair<Kind, int>> wanted;
	for (int fighter = 0; fighter < roster::FighterCount(); ++fighter) wanted.emplace_back(Kind::Face, fighter);
	for (const int stage : catalog::VersusStages()) wanted.emplace_back(Kind::Stage, stage);
	wanted.emplace_back(Kind::RandomStage, 0);
	bool all = true;
	for (const auto& [kind, id] : wanted) {
		if (pictures_.count({kind, id})) continue;
		all = false;
		if (!Image(kind, id, kPrefetchBudget).missing && spent_ >= kPrefetchBudget) return;
	}
	if (!all) return;
	// Every picture is decoded: the archive kept for the next goes (again after a new device's warming).
	archive_.reset();
	archivePath_.clear();
	if (timing_.reported) return;
	timing_.reported = true;
	char line[192];
	std::snprintf(line, sizeof(line), "pictures: %d pictures ready over %d frames; decoding %.1f ms in all, %.1f ms in the busiest frame",
		timing_.pictures, timing_.frames, Ms(timing_.total), Ms(timing_.busiest));
	if (log_) log_(line);
}

sf4e::ui::SelectionImage PictureStore::Image(Kind kind, int id, int budget)
{
	const auto shown = [](const Picture& picture) {
		sf4e::ui::SelectionImage image;
		image.texture = picture.texture;
		image.width = picture.width;
		image.height = picture.height;
		image.missing = picture.missing;
		return image;
	};
	const auto known = pictures_.find({kind, id});
	if (known != pictures_.end()) return shown(known->second);
	const GameArt* art = Art();
	if (!art || !uploader_) return {};
	const art::ArtRef* ref = kind == Kind::Face ? art->pictures.Fighter(id, art::FighterArt::Face) :
		kind == Kind::Stage ? art->pictures.Stage(id) : art->pictures.RandomStage();
	const int cost = kind == Kind::Stage ? kStageCost : 1;
	if (ref && spent_ > 0 && spent_ + cost > budget) return {};
	spent_ += ref ? cost : 0;
	const Clock::time_point start = Clock::now();
	const Picture picture = ref ? Load(*ref, kind == Kind::Stage ? kStageSide : kFaceSide) : Picture{0, 0, 0, true};
	Note(Clock::now() - start);
	return shown(pictures_[{kind, id}] = picture);
}

PictureStore::Picture PictureStore::Load(const art::ArtRef& ref, int maxSide)
{
	if (!archive_ || archivePath_ != ref.file.path) {
		archive_.reset();
		archivePath_ = ref.file.path;
		art::Result<art::Emb> read = art::ReadEmb(ref.file.path);
		if (auto* emb = std::get_if<art::Emb>(&read)) archive_ = std::move(*emb);
		else if (log_) log_("pictures: " + ref.file.path.filename().string() + ": " + art::Describe(std::get<art::ArchiveError>(read)));
	}
	const art::EmbEntry* entry = archive_ ? archive_->Find(ref.entry) : nullptr;
	const std::optional<art::Pixels> pixels = entry ? art::DecodeDds(archive_->Data(*entry), ref.area, maxSide) : std::nullopt;
	std::string failure = entry ? "not a picture Ember decodes" : "no entry " + ref.entry;
	const ImTextureID texture = pixels ?
		uploader_->Create(static_cast<unsigned>(pixels->width), static_cast<unsigned>(pixels->height), pixels->bgra.data(), failure) :
		0;
	if (!texture) {
		if (log_) log_("pictures: " + ref.file.path.filename().string() + " " + ref.entry + ": " + failure);
		return {0, 0, 0, true};
	}
	return {texture, pixels->width, pixels->height, false};
}

PictureStore::Picture PictureStore::LoadLook(const std::filesystem::path& file)
{
	std::ifstream in(file, std::ios::binary);
	const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	const std::optional<sfxt::preview::Bgra> picture = sfxt::preview::DecodePng(bytes);
	std::string failure = "not a picture Ember wrote";
	const ImTextureID texture = picture ?
		uploader_->Create(static_cast<unsigned>(picture->width), static_cast<unsigned>(picture->height), picture->pixels.data(), failure) :
		0;
	if (!texture) {
		if (log_) log_("pictures: " + file.filename().string() + ": " + failure);
		return {0, 0, 0, true};
	}
	return {texture, picture->width, picture->height, false};
}

void PictureStore::ForgetOldestLook()
{
	std::size_t looks = 0;
	auto oldest = pictures_.end();
	for (auto it = pictures_.begin(); it != pictures_.end(); ++it) {
		if (it->first.first != Kind::Look) continue;
		++looks;
		if (oldest == pictures_.end() || it->second.drawn < oldest->second.drawn) oldest = it;
	}
	if (looks < kLooksKept || oldest == pictures_.end()) return;
	if (oldest->second.texture && uploader_) uploader_->Release(oldest->second.texture);
	pictures_.erase(oldest);
}

void PictureStore::Note(Clock::duration spent)
{
	if (timing_.lastFrame != frame_) {
		timing_.lastFrame = frame_;
		timing_.thisFrame = {};
		++timing_.frames;
	}
	++timing_.pictures;
	timing_.thisFrame += spent;
	timing_.total += spent;
	timing_.busiest = (std::max)(timing_.busiest, timing_.thisFrame);
}

void PictureStore::ReleaseAll()
{
	for (auto& [key, picture] : pictures_)
		if (picture.texture && uploader_) uploader_->Release(picture.texture);
	pictures_.clear();
}

} // namespace sfxte
