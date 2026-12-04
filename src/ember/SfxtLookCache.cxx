// The costume pictures on disk (SfxtLookCache.hxx).
#include "ember/SfxtLookCache.hxx"

#include "ember/SfxtRoster.hxx"
#include "preview/CutOut.hxx"
#include "preview/LookFit.hxx"
#include "sfxt/AsyncWriter.hxx"
#include "sfxt/GameData.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <deque>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <system_error>
#include <utility>

namespace sfxte::costumes {

namespace {

namespace fs = std::filesystem;
using sfxt::preview::Bgra;
using sfxt::preview::Rect;

// An unknown backdrop pixel in backdrop.png (a PNG has no alpha): a colour the brick wall does not have.
constexpr std::uint8_t kUnknown[3] = {0xFF, 0x00, 0xFF}; // B, G, R: magenta

constexpr sfxt::preview::FitRule kRule{};
// The most grabs the backdrop is taken from (evenly spread over the roster): enough for every backdrop pixel to show in
// several, few enough to hold in memory at once.
constexpr std::size_t kBackdropGrabs = 48;
// Where the model stands in a source grab before the backdrop is known: the reference standing figure, its feet at
// this share of the grab's height, centred where the editor puts the model (the stage's x 0.50 in kSourceBox).
constexpr double kModelFeet = 0.93, kModelCentre = (0.50 - (sfxt::preview::kSourceBox.centreX - sfxt::preview::kSourceBox.width / 2)) /
	sfxt::preview::kSourceBox.width;
// Jobs the writer holds at once (queued or running): a look's sources are a few MB, and a recrop keeps it busy.
constexpr int kJobsInFlight = 2;

// The editor's backdrop as the game thread knows it (the writer holds the pixels).
enum class Backdrop {
	Unknown, // backdrop.png not looked for yet
	Looking, // a job reads it
	Missing, // there is none: it is made once every look is taken
	Making,  // a job makes it from the sources
	Held,    // the writer has it
	Unmade,  // it could not be made (logged): the pictures stay framed without it
};

// The game thread's index of the folder.
struct Cache {
	std::set<std::string> looks;   // the keys' file stems whose source is in the folder
	std::set<std::string> cutOuts; // those whose cut-out is too
	Backdrop backdrop = Backdrop::Unknown;
	std::deque<std::string> recrop; // stems whose picture is to be framed again
	int reframing = 0;              // recrops handed to the writer and not yet back
	bool recropAll = false;        // the rule changed, or the backdrop has just been made
	std::uint32_t revision = 0;
	std::deque<LookWritten> written; // looks the writer is done with, for TakeWrittenLook
};
Cache s_cache;

fs::path Folder()
{
	return fs::path(sf4e::netplay::SettingsStore::DefaultDirectory()) / L"looks";
}

std::string Stem(const LookKey& key)
{
	const std::string name = FileName(key);
	return name.substr(0, name.size() - 4); // "RYU-1"
}

std::string ReadText(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), {});
}

// The writer's side: everything below up to the writer itself runs on its thread only, and only it touches the
// folder's PNGs and the decoded backdrop.
namespace writer {

std::optional<Bgra> s_backdrop;
bool s_backdropRead = false;

// Whole or not at all: the bytes go to a temporary file that then takes the name (a game closed mid-write leaves no
// half picture behind).
bool WriteBytes(const fs::path& file, const std::vector<std::uint8_t>& bytes)
{
	if (bytes.empty()) return false;
	fs::path temporary = file;
	temporary += L".part";
	{
		std::ofstream out(temporary, std::ios::binary);
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		if (!out.good()) return false;
	}
	return MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

std::optional<Bgra> ReadPng(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	return sfxt::preview::DecodePng(bytes);
}

std::uintmax_t FolderBytes()
{
	std::uintmax_t bytes = 0;
	std::error_code error;
	for (const auto& entry : fs::directory_iterator(Folder(), error)) bytes += entry.is_regular_file(error) ? entry.file_size(error) : 0;
	return bytes;
}

// A box at the grab's edge is fitted as found, and logged.
void LogEdge(const std::string& stem, const sfxt::preview::FigureFound& found, const Bgra& grab)
{
	if (found.doubt == sfxt::preview::BoxDoubt::TouchesEdge)
		sfxt::Log("costumes: %s: the figure reaches the grab's edge (%d,%d %dx%d of %dx%d)", stem.c_str(), found.box.x, found.box.y,
			found.box.width, found.box.height, grab.width, grab.height);
}

// The figure's box in a walled `grab`: what differs from the backdrop, or the reference standing figure at the model's
// place while there is no backdrop or the box found is not to be trusted (logged).
Rect WalledFigure(const std::string& stem, const Bgra& grab)
{
	const Rect standing{static_cast<int>(grab.width * kModelCentre - grab.height * kRule.standingHeight * 0.25),
		static_cast<int>(grab.height * (kModelFeet - kRule.standingHeight)), static_cast<int>(grab.height * kRule.standingHeight * 0.5),
		static_cast<int>(grab.height * kRule.standingHeight)};
	if (!s_backdrop) return standing;
	const std::optional<sfxt::preview::FigureFound> found = sfxt::preview::FigureBox(grab, *s_backdrop);
	if (!found || found->doubt == sfxt::preview::BoxDoubt::TooSmall || found->doubt == sfxt::preview::BoxDoubt::TooLarge) {
		sfxt::Log("costumes: %s: no figure the rule trusts (%s): framed as a standing figure", stem.c_str(),
			!found ? "nothing differs from the backdrop" : found->doubt == sfxt::preview::BoxDoubt::TooSmall ? "too small" : "too large");
		return standing;
	}
	LogEdge(stem, *found, grab);
	return found->box;
}

// The picture the picker shows: the cut-out fitted by its coverage when there is one, else the walled source.
std::vector<std::uint8_t> Picture(const std::string& stem, const Bgra& walled, const std::optional<Bgra>& cutOut)
{
	using sfxt::preview::PngChannels;
	if (cutOut) {
		if (const std::optional<sfxt::preview::FigureFound> found = sfxt::preview::CoverageBox(*cutOut)) {
			LogEdge(stem, *found, *cutOut);
			const sfxt::preview::Fit fit = sfxt::preview::FitFigure(found->box, cutOut->width, cutOut->height, kRule);
			const Bgra fitted = sfxt::preview::Resample(*cutOut, fit, kRule.width, kRule.height, sfxt::preview::Outside::Clear);
			return sfxt::preview::EncodePng(sfxt::preview::Straighten(fitted), PngChannels::Rgba);
		}
		sfxt::Log("costumes: %s: the cut-out covers nothing: the walled picture instead", stem.c_str());
	}
	const sfxt::preview::Fit fit = sfxt::preview::FitFigure(WalledFigure(stem, walled), walled.width, walled.height, kRule);
	const Bgra fitted = sfxt::preview::Resample(walled, fit, kRule.width, kRule.height, sfxt::preview::Outside::RepeatEdge);
	return sfxt::preview::EncodePng(fitted, PngChannels::Rgb);
}

// Empty when written, else why not.
std::string WritePicture(const std::string& stem, const Bgra& walled, const std::optional<Bgra>& cutOut)
{
	return WriteBytes(Folder() / (stem + ".png"), Picture(stem, walled, cutOut)) ? "" : "the picture could not be written";
}

// Whether there is a backdrop, from backdrop.png the first time.
bool ReadBackdrop()
{
	if (s_backdropRead) return s_backdrop.has_value();
	s_backdropRead = true;
	s_backdrop = ReadPng(Folder() / L"backdrop.png");
	if (!s_backdrop) return false;
	for (std::size_t i = 0; i < s_backdrop->pixels.size(); i += 4) {
		std::uint8_t* p = s_backdrop->pixels.data() + i;
		p[3] = p[0] == kUnknown[0] && p[1] == kUnknown[1] && p[2] == kUnknown[2] ? 0x00 : 0xFF;
	}
	return true;
}

// The backdrop from up to kBackdropGrabs of the sources (`stems`, evenly spread over the roster). Pixels no value
// repeats in stay unknown: backdrop.png keeps them as kUnknown. Whether there is one now.
bool MakeBackdrop(const std::vector<std::string>& stems)
{
	std::vector<Bgra> grabs;
	const std::size_t step = std::max<std::size_t>(1, (stems.size() + kBackdropGrabs - 1) / kBackdropGrabs);
	for (std::size_t i = 0; i < stems.size(); i += step)
		if (std::optional<Bgra> grab = ReadPng(Folder() / (stems[i] + ".src.png"))) grabs.push_back(std::move(*grab));
	std::vector<const Bgra*> pointers;
	for (const Bgra& grab : grabs) pointers.push_back(&grab);
	s_backdropRead = true;
	s_backdrop = sfxt::preview::Backdrop(pointers);
	if (!s_backdrop) {
		sfxt::Log("costumes: no backdrop from %zu grabs (sizes differ)", grabs.size());
		return false;
	}
	std::size_t unknown = 0;
	Bgra file = *s_backdrop;
	for (std::size_t i = 0; i < file.pixels.size(); i += 4)
		if (file.pixels[i + 3] == 0) {
			std::copy(kUnknown, kUnknown + 3, file.pixels.begin() + static_cast<std::ptrdiff_t>(i));
			++unknown;
		}
	WriteBytes(Folder() / L"backdrop.png", sfxt::preview::EncodePng(file, sfxt::preview::PngChannels::Rgb));
	sfxt::Log("costumes: the editor's backdrop from %zu grabs, %zu of %zu pixels unknown", grabs.size(), unknown, s_backdrop->pixels.size() / 4);
	return true;
}

// A look's files: empty when all are written, else why not.
std::string WriteLookFiles(const std::string& stem, const sfxt::preview::LookSources& sources)
{
	if (FolderBytes() >= kFolderLimit) return "the pictures' folder is full";
	ReadBackdrop();
	using sfxt::preview::PngChannels;
	if (sources.cutOut && !WriteBytes(Folder() / (stem + ".cut.png"), sfxt::preview::EncodePng(*sources.cutOut, PngChannels::Rgba)))
		return "the cut-out could not be written";
	if (!WriteBytes(Folder() / (stem + ".src.png"), sfxt::preview::EncodePng(sources.walled, PngChannels::Rgb)))
		return "the source could not be written";
	return WritePicture(stem, sources.walled, sources.cutOut);
}

// A picture framed again from its sources: empty when written, else why not.
std::string Reframe(const std::string& stem)
{
	const std::optional<Bgra> grab = ReadPng(Folder() / (stem + ".src.png"));
	return grab ? WritePicture(stem, *grab, ReadPng(Folder() / (stem + ".cut.png"))) : "no source";
}

} // namespace writer

// The folder's writer: one thread (an AsyncWriter used for its jobs, in order). A job runs there and returns what the
// game thread then applies to the index, in Pump; at most kJobsInFlight are queued or running.
class FolderWriter {
public:
	using Apply = std::function<void()>;

	bool HasRoom() const { return inFlight_ < kJobsInFlight; }

	void Submit(std::function<Apply()> job)
	{
		if (!thread_) thread_ = sfxt::AsyncWriter::Start([](const char*, size_t) { return true; }, 0);
		++inFlight_;
		auto run = [finished = finished_, job = std::move(job)] { // the list, not the writer: a job may outlive it
			Apply apply = job();
			std::lock_guard<std::mutex> lock(finished->mutex);
			finished->applies.push_back(std::move(apply));
		};
		if (thread_) {
			thread_->Post(std::move(run));
			return;
		}
		if (!warned_) sfxt::Log("costumes: the pictures' writer has no thread: the pictures are written on the game thread");
		warned_ = true;
		run();
	}

	// The finished jobs' results, applied on the game thread.
	void Pump()
	{
		std::vector<Apply> done;
		{
			std::lock_guard<std::mutex> lock(finished_->mutex);
			done.swap(finished_->applies);
		}
		for (Apply& apply : done) {
			--inFlight_;
			apply();
		}
	}

private:
	struct Finished {
		std::mutex mutex;
		std::vector<Apply> applies;
	};
	std::shared_ptr<sfxt::AsyncWriter> thread_;
	std::shared_ptr<Finished> finished_ = std::make_shared<Finished>();
	int inFlight_ = 0;
	bool warned_ = false;
};
FolderWriter s_writer;

long long MsSince(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

// A job that reads or makes the backdrop; `found` says whether the writer holds one after it.
void AskForBackdrop(Backdrop meanwhile, Backdrop otherwise, std::function<bool()> found)
{
	s_cache.backdrop = meanwhile;
	s_writer.Submit([otherwise, found = std::move(found)] {
		const bool held = found();
		return [held, otherwise] { s_cache.backdrop = held ? Backdrop::Held : otherwise; };
	});
}

} // namespace

std::optional<CacheStamp> GameStamp()
{
	const std::string* data = sfxt::ReadDataFingerprint();
	if (!data) return std::nullopt;
	return CacheStamp{*data + "|" + roster::Fingerprint(), GrabFormat(kLookStyle)};
}

void OpenLooks(const CacheStamp& stamp)
{
	std::error_code error;
	const fs::path folder = Folder();
	if (ReadStamp(ReadText(folder / L"stamp.txt")) != stamp) {
		fs::remove_all(folder, error);
		fs::create_directories(folder, error);
		std::ofstream(folder / L"stamp.txt", std::ios::binary) << WriteStamp(stamp);
		sfxt::Log("costumes: the pictures' folder is new for this game data (grab format %d)", stamp.format);
	}
	const std::string rule = std::to_string(kRule.version);
	if (ReadText(folder / L"crop.txt") != rule) {
		std::ofstream(folder / L"crop.txt", std::ios::binary) << rule;
		s_cache.recropAll = true;
		sfxt::Log("costumes: the pictures are framed again by rule %d", kRule.version);
	}
	s_cache.looks.clear();
	s_cache.cutOuts.clear();
	for (const auto& entry : fs::directory_iterator(folder, error)) {
		const std::string name = entry.path().filename().string();
		for (auto [ending, stems] : {std::pair{std::string_view(".src.png"), &s_cache.looks}, std::pair{std::string_view(".cut.png"), &s_cache.cutOuts}})
			if (name.size() > ending.size() && name.compare(name.size() - ending.size(), ending.size(), ending) == 0)
				stems->insert(name.substr(0, name.size() - ending.size()));
	}
}

bool HasLook(const LookKey& key)
{
	return s_cache.looks.count(Stem(key)) != 0;
}

std::optional<LookPicture> PictureFile(int fighter, int costume)
{
	const roster::Fighter* entry = roster::FighterAt(fighter);
	if (!entry || !HasLook({entry->code, costume})) return std::nullopt;
	return LookPicture{Folder() / FileName({entry->code, costume}), s_cache.cutOuts.count(Stem({entry->code, costume})) != 0};
}

std::uint32_t PicturesRevision()
{
	return s_cache.revision;
}

bool WriterHasRoom()
{
	return s_writer.HasRoom();
}

void WriteLook(const LookKey& key, sfxt::preview::LookSources sources)
{
	s_writer.Submit([key, sources = std::move(sources)] {
		const auto started = std::chrono::steady_clock::now();
		const std::string stem = Stem(key);
		std::string failure = writer::WriteLookFiles(stem, sources);
		const bool cutOut = sources.cutOut.has_value();
		return [key, stem, cutOut, failure = std::move(failure), ms = MsSince(started)] {
			if (failure.empty()) {
				s_cache.looks.insert(stem);
				if (cutOut) s_cache.cutOuts.insert(stem);
			}
			s_cache.written.push_back({key, failure, ms});
		};
	});
}

std::optional<LookWritten> TakeWrittenLook()
{
	s_writer.Pump();
	if (s_cache.written.empty()) return std::nullopt;
	LookWritten written = std::move(s_cache.written.front());
	s_cache.written.pop_front();
	return written;
}

std::size_t LookCount()
{
	return s_cache.looks.size();
}

bool FrameLooks(const std::vector<LookKey>& all)
{
	s_writer.Pump();
	switch (s_cache.backdrop) {
	case Backdrop::Unknown: AskForBackdrop(Backdrop::Looking, Backdrop::Missing, writer::ReadBackdrop); return true;
	case Backdrop::Looking:
	case Backdrop::Making: return true;
	case Backdrop::Unmade: return false;
	case Backdrop::Missing: {
		std::vector<std::string> stems;
		for (const LookKey& key : all) {
			if (!HasLook(key)) return false; // the backdrop needs every look's grab
			stems.push_back(Stem(key));
		}
		s_cache.recropAll = true; // every picture so far was framed without it
		AskForBackdrop(Backdrop::Making, Backdrop::Unmade, [stems = std::move(stems)] { return writer::MakeBackdrop(stems); });
		return true;
	}
	case Backdrop::Held: break;
	}
	if (s_cache.recropAll) {
		s_cache.recropAll = false;
		s_cache.recrop.assign(s_cache.looks.begin(), s_cache.looks.end());
	}
	while (!s_cache.recrop.empty() && s_writer.HasRoom()) {
		std::string stem = std::move(s_cache.recrop.front());
		s_cache.recrop.pop_front();
		++s_cache.reframing;
		s_writer.Submit([stem = std::move(stem)] {
			std::string failure = writer::Reframe(stem);
			return [stem, failure = std::move(failure)] {
				if (!failure.empty()) sfxt::Log("costumes: %s not framed: %s", stem.c_str(), failure.c_str());
				if (--s_cache.reframing == 0 && s_cache.recrop.empty()) {
					++s_cache.revision;
					sfxt::Log("costumes: every picture framed by rule %d", kRule.version);
				}
			};
		});
	}
	return !s_cache.recrop.empty() || s_cache.reframing > 0;
}

} // namespace sfxte::costumes
