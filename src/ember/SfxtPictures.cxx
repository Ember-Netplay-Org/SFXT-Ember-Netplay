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

struct PictureStore::DecoderState {
	std::filesystem::path archivePath;
	std::optional<art::Emb> archive;
};

PictureStore::PictureStore(std::filesystem::path gameRoot, Logger log) :
	log_(std::move(log)), decoderState_(std::make_shared<DecoderState>())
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
	if (!decoder_.Start() && log_) log_("pictures: the decoder's thread could not start: the pictures stay loading");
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
	Upload();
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

namespace {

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

sf4e::ui::SelectionImage PictureStore::Look(int fighter, int costume, const std::optional<std::filesystem::path>& file,
	std::uint32_t revision)
{
	const Key key{Kind::Look, fighter * roster::kMaxCostumes + costume};
	auto known = pictures_.find(key);
	if (known != pictures_.end() && known->second.revision != revision) {
		if (known->second.texture && uploader_) uploader_->Release(known->second.texture);
		pictures_.erase(known);
		known = pictures_.end();
	}
	if (known == pictures_.end()) {
		if (file) Ask(key, [key, path = *file, revision] {
			Decoded decoded{key, revision};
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
	if (!Art() || !uploader_) return;
	std::vector<Key> wanted;
	for (int fighter = 0; fighter < roster::FighterCount(); ++fighter) wanted.emplace_back(Kind::Face, fighter);
	for (const int stage : catalog::VersusStages()) wanted.emplace_back(Kind::Stage, stage);
	wanted.emplace_back(Kind::RandomStage, 0);
	bool all = true;
	for (const auto& [kind, id] : wanted) {
		if (pictures_.count({kind, id})) continue;
		all = false;
		Image(kind, id);
	}
	if (!all || timing_.reported) return;
	// Every picture is ready: the archive the decoder kept for the next goes.
	decoder_.Submit([state = decoderState_]() -> JobThread::Apply {
		state->archive.reset();
		state->archivePath.clear();
		return {};
	});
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
	const art::ArtRef* ref = kind == Kind::Face ? art->pictures.Fighter(id, art::FighterArt::Face) :
		kind == Kind::Stage ? art->pictures.Stage(id) : art->pictures.RandomStage();
	if (!ref) { // what the game lacks is missing at once
		pictures_[{kind, id}] = Picture{0, 0, 0, true};
		return Shown(0, 0, 0, true);
	}
	Ask({kind, id}, [key = Key{kind, id}, ref = *ref, maxSide = kind == Kind::Stage ? kStageSide : kFaceSide, state = decoderState_] {
		Decoded decoded{key};
		if (!state->archive || state->archivePath != ref.file.path) {
			state->archive.reset();
			state->archivePath = ref.file.path;
			art::Result<art::Emb> read = art::ReadEmb(ref.file.path);
			if (auto* emb = std::get_if<art::Emb>(&read)) state->archive = std::move(*emb);
			else decoded.failure = ref.file.path.filename().string() + ": " + art::Describe(std::get<art::ArchiveError>(read));
		}
		const art::EmbEntry* entry = state->archive ? state->archive->Find(ref.entry) : nullptr;
		std::optional<art::Pixels> pixels = entry ? art::DecodeDds(state->archive->Data(*entry), ref.area, maxSide) : std::nullopt;
		if (pixels) {
			decoded.width = pixels->width;
			decoded.height = pixels->height;
			decoded.bgra = std::move(pixels->bgra);
		} else if (decoded.failure.empty()) {
			decoded.failure = ref.file.path.filename().string() + " " + ref.entry + ": " + (entry ? "not a picture Ember decodes" : "no entry " + ref.entry);
		}
		return decoded;
	});
	return {};
}

void PictureStore::Ask(Key key, std::function<Decoded()> decode)
{
	if (!asked_.insert(key).second) return;
	decoder_.Submit([this, decode = std::move(decode)]() -> JobThread::Apply {
		const Clock::time_point start = Clock::now();
		Decoded decoded = decode();
		decoded.took = Clock::now() - start;
		return [this, decoded = std::move(decoded)]() mutable { decoded_.push_back(std::move(decoded)); };
	});
}

void PictureStore::Upload()
{
	decoder_.Pump();
	if (!uploader_) return;
	const Clock::time_point start = Clock::now();
	bool made = false;
	while (!decoded_.empty() && (!made || Clock::now() - start < kUploadBudget)) {
		Decoded decoded = std::move(decoded_.front());
		decoded_.pop_front();
		asked_.erase(decoded.key);
		made = true;
		std::string failure = decoded.failure;
		const ImTextureID texture = failure.empty() ?
			uploader_->Create(static_cast<unsigned>(decoded.width), static_cast<unsigned>(decoded.height), decoded.bgra.data(), failure) :
			0;
		if (!texture && log_) log_("pictures: " + failure);
		if (decoded.key.first == Kind::Look) ForgetOldestLook();
		Picture& picture = pictures_[decoded.key];
		if (picture.texture) uploader_->Release(picture.texture);
		picture = texture ? Picture{texture, decoded.width, decoded.height, false} : Picture{0, 0, 0, true};
		picture.revision = decoded.revision;
		picture.drawn = frame_;
		++timing_.pictures;
		timing_.decoding += decoded.took;
	}
	if (!made) return;
	const Clock::duration spent = Clock::now() - start;
	++timing_.frames;
	timing_.uploads += spent;
	timing_.busiest = (std::max)(timing_.busiest, spent);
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

void PictureStore::ReleaseAll()
{
	for (auto& [key, picture] : pictures_)
		if (picture.texture && uploader_) uploader_->Release(picture.texture);
	pictures_.clear();
}

} // namespace sfxte
