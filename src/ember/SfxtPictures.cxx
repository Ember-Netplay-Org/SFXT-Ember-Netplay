// The game's pictures as Ember's textures (SfxtPictures.hxx).
#include "ember/SfxtPictures.hxx"

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtDds.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtRanks.hxx"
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
	const std::vector<std::string> emblems = Codes(ember::RankingClassCount, [](int index) { return ranks::kBattleClasses[index].emblem; });
	GameArt art{art::ArtIndex::Read(gameRoot, fighters, stages, emblems), {}, {}, {}};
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

struct PictureStore::DecoderState {
	std::filesystem::path archivePath;
	std::optional<art::Result<art::Emb>> archive;
};

namespace {

// How a kind of the game's pictures is decoded: at most `maxSide`, cut to its painted shape or not, and from the archive
// the decoder keeps for the next picture or from a read of its own (an emblem's archive is 22 KB: the kept one stays the
// faces').
struct Treatment {
	int maxSide;
	bool toInk;
	bool ownArchive;
};

sf4e::ui::SelectionImage Shown(ImTextureID texture, int width, int height, bool missing)
{
	sf4e::ui::SelectionImage image;
	image.texture = texture;
	image.width = width;
	image.height = height;
	image.missing = missing;
	return image;
}

} // namespace

PictureStore::PictureStore(std::filesystem::path gameRoot, Logger log) :
	log_(std::move(log)), decoderState_(std::make_shared<DecoderState>())
{
	if (!decoder_.Start()) {
		if (log_) log_("pictures: the decoder's thread could not start: the pictures stay loading");
		return;
	}
	decoder_.Submit([this, root = std::move(gameRoot)]() -> JobThread::Apply {
		const Clock::time_point start = Clock::now();
		auto art = std::make_shared<GameArt>(ReadGameArt(root));
		return [this, art, took = Clock::now() - start] {
			char line[96];
			std::snprintf(line, sizeof(line), "pictures: the game's art read in %.1f ms (%zu problems)", Ms(took), art->problems.size());
			if (log_) log_(line);
			for (const std::string& problem : art->problems)
				if (log_) log_("pictures: " + problem);
			art_ = std::move(*art);
		};
	});
}

PictureStore::~PictureStore()
{
	ReleaseAll();
}

void PictureStore::BeginFrame(int frame, unsigned generation, const MakeUploader& make)
{
	if (generation != generation_ || !uploader_) {
		ReleaseAll();
		generation_ = generation;
		uploader_ = make();
	}
	if (frame == frame_) return;
	frame_ = frame;
	const int before = timing_.pictures;
	const Clock::duration spent = decoder_.Pump(kUploadBudget);
	if (timing_.pictures == before) return;
	++timing_.frames;
	timing_.uploads += spent;
	timing_.busiest = (std::max)(timing_.busiest, spent);
}

const GameArt* PictureStore::Art() const
{
	return art_ ? &*art_ : nullptr;
}

sf4e::ui::SelectionImage PictureStore::Face(int fighter)
{
	return Image(Kind::Face, fighter);
}

sf4e::ui::SelectionImage PictureStore::Stage(int stage)
{
	return Image(Kind::Stage, stage);
}

sf4e::ui::SelectionImage PictureStore::RandomStage()
{
	return Image(Kind::RandomStage, 0);
}

sf4e::ui::SelectionImage PictureStore::Gem(art::GemArt art)
{
	return Image(Kind::Gem, static_cast<int>(art));
}

sf4e::ui::SelectionImage PictureStore::Emblem(int classIndex)
{
	return Image(Kind::Emblem, classIndex);
}

sf4e::ui::SelectionImage PictureStore::Look(int fighter, int costume, std::optional<int> customSlot,
	const std::optional<std::filesystem::path>& file, std::uint32_t revision)
{
	constexpr int kColourings = 1 + looks::kCustomSlots; // the costume's own colours, then its custom slots
	const Key key{Kind::Look, (fighter * roster::kMaxCostumes + costume) * kColourings + (customSlot ? *customSlot + 1 : 0)};
	auto known = pictures_.find(key);
	const LookVersion version{revision, file.value_or(std::filesystem::path())};
	if (known != pictures_.end() && !known->second.loading && known->second.version != version) {
		if (known->second.texture && uploader_) uploader_->Release(known->second.texture);
		pictures_.erase(known);
		known = pictures_.end();
	}
	if (known == pictures_.end()) {
		if (file) Ask(key, version, [path = *file] {
			Decoded decoded;
			std::ifstream in(path, std::ios::binary);
			const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			if (std::optional<sfxt::preview::Bgra> picture = sfxt::preview::DecodePng(bytes)) {
				decoded.width = picture->width;
				decoded.height = picture->height;
				decoded.bgra = std::move(picture->pixels);
			} else {
				decoded.failure = path.filename().string() + ": not a picture Ember wrote";
			}
			return decoded;
		});
		return {};
	}
	known->second.drawn = frame_;
	return Shown(known->second.texture, known->second.width, known->second.height, known->second.missing);
}

void PictureStore::Prefetch()
{
	if (warm_ || !Art() || !uploader_) return;
	std::vector<Key> wanted;
	for (int fighter = 0; fighter < roster::FighterCount(); ++fighter) wanted.emplace_back(Kind::Face, fighter);
	for (const int stage : catalog::VersusStages()) wanted.emplace_back(Kind::Stage, stage);
	wanted.emplace_back(Kind::RandomStage, 0);
	bool all = true;
	for (const auto& [kind, id] : wanted) {
		const sf4e::ui::SelectionImage image = Image(kind, id);
		if (!image.texture && !image.missing) all = false;
	}
	if (!all) return;
	// Every picture is ready: the archive the decoder kept for the next goes (again after a new device's warming).
	warm_ = true;
	decoder_.Submit([state = decoderState_]() -> JobThread::Apply {
		state->archive.reset();
		state->archivePath.clear();
		return {};
	});
	if (timing_.reported) return;
	timing_.reported = true;
	char line[224];
	std::snprintf(line, sizeof(line), "pictures: %d pictures ready over %d frames; decoding %.1f ms on the decoder's thread; textures %.1f ms "
		"in all, %.1f ms in the busiest frame", timing_.pictures, timing_.frames, Ms(timing_.decoding), Ms(timing_.uploads), Ms(timing_.busiest));
	if (log_) log_(line);
}

sf4e::ui::SelectionImage PictureStore::Image(Kind kind, int id)
{
	const auto known = pictures_.find({kind, id});
	if (known != pictures_.end()) return Shown(known->second.texture, known->second.width, known->second.height, known->second.missing);
	const GameArt* art = Art();
	if (!art || !uploader_) return {};
	const art::ArtRef* ref = nullptr;
	Treatment treatment{kFaceSide, false, false};
	switch (kind) {
	case Kind::Face: ref = art->pictures.Fighter(id, art::FighterArt::Face); break;
	case Kind::Stage:
		ref = art->pictures.Stage(id);
		treatment.maxSide = kStageSide;
		break;
	case Kind::RandomStage: ref = art->pictures.RandomStage(); break;
	case Kind::Emblem:
		ref = art->pictures.ClassEmblem(id);
		treatment = {art::kClassEmblemSide, true, true};
		break;
	case Kind::Gem:
		ref = art->pictures.Gem(static_cast<art::GemArt>(id));
		treatment.maxSide = art::kGemArtSide;
		break;
	case Kind::Look: break; // Look's own path (a costume picture Ember wrote)
	}
	if (!ref) { // what the game lacks is missing at once
		pictures_[{kind, id}].missing = true;
		return Shown(0, 0, 0, true);
	}
	Ask({kind, id}, {}, [picture = *ref, treatment, state = decoderState_] {
		std::variant<art::Pixels, std::string> read;
		if (treatment.ownArchive) {
			read = art::DecodeRef(art::ReadEmb(picture.file.path), picture, treatment.maxSide, treatment.toInk);
		} else {
			if (!state->archive || state->archivePath != picture.file.path) {
				state->archivePath = picture.file.path;
				state->archive = art::ReadEmb(picture.file.path);
			}
			read = art::DecodeRef(*state->archive, picture, treatment.maxSide, treatment.toInk);
		}
		Decoded decoded;
		if (auto* pixels = std::get_if<art::Pixels>(&read)) {
			decoded.width = pixels->width;
			decoded.height = pixels->height;
			decoded.bgra = std::move(pixels->bgra);
		} else {
			decoded.failure = std::get<std::string>(read);
		}
		return decoded;
	});
	return {};
}

void PictureStore::Ask(Key key, LookVersion version, std::function<Decoded()> decode)
{
	Picture& picture = pictures_[key];
	picture.loading = true;
	picture.version = version;
	decoder_.Submit([this, key, version = std::move(version), decode = std::move(decode)]() -> JobThread::Apply {
		const Clock::time_point start = Clock::now();
		auto decoded = std::make_shared<Decoded>(decode());
		return [this, key, version, decoded, took = Clock::now() - start] { Made(key, version, *decoded, took); };
	});
}

void PictureStore::Made(Key key, const LookVersion& version, const Decoded& decoded, Clock::duration took)
{
	std::string failure = decoded.failure;
	const ImTextureID texture = failure.empty() ?
		uploader_->Create(static_cast<unsigned>(decoded.width), static_cast<unsigned>(decoded.height), decoded.bgra.data(), failure) :
		0;
	if (!texture && log_) log_("pictures: " + failure);
	if (key.first == Kind::Look) ForgetOldestLook();
	Picture& picture = pictures_[key];
	picture = texture ? Picture{texture, decoded.width, decoded.height} : Picture{};
	picture.missing = !texture;
	picture.version = version;
	picture.drawn = frame_;
	++timing_.pictures;
	timing_.decoding += took;
}

void PictureStore::ForgetOldestLook()
{
	std::size_t looks = 0;
	auto oldest = pictures_.end();
	for (auto it = pictures_.begin(); it != pictures_.end(); ++it) {
		if (it->first.first != Kind::Look || it->second.loading) continue;
		++looks;
		if (oldest == pictures_.end() || it->second.drawn < oldest->second.drawn) oldest = it;
	}
	if (looks < kLooksKept || oldest == pictures_.end()) return;
	if (oldest->second.texture && uploader_) uploader_->Release(oldest->second.texture);
	pictures_.erase(oldest);
}

// Every texture of the device goes; the pictures with the decoder stay asked, and get their textures on the new one.
void PictureStore::ReleaseAll()
{
	for (auto it = pictures_.begin(); it != pictures_.end();) {
		if (it->second.loading) {
			++it;
			continue;
		}
		if (it->second.texture && uploader_) uploader_->Release(it->second.texture);
		it = pictures_.erase(it);
	}
	warm_ = false;
}

} // namespace sfxte
