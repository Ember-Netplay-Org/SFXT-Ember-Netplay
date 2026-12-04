// The costume pictures on disk (SfxtLookCache.hxx).
#include "ember/SfxtLookCache.hxx"

#include "ember/SfxtRoster.hxx"
#include "preview/CutOut.hxx"
#include "preview/LookFit.hxx"
#include "sfxt/GameData.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>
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
// The framing after the pass: one writer job, asked once. The folder's opening likewise.
enum class Framing { NotAsked, Running, Done };
enum class Opened { NotAsked, Reading, Open };

// The game thread's index of the folder.
struct Cache {
	Opened opened = Opened::NotAsked;
	std::set<std::string> looks;   // the keys' file stems whose source is in the folder
	std::set<std::string> cutOuts; // those whose cut-out is too
	bool ruleChanged = false;      // the pictures were framed by another rule: framed again after the pass
	Framing framing = Framing::NotAsked;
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
// folder's files and the decoded backdrop.
namespace writer {

// What the folder holds, for the game thread's index.
struct Listing {
	std::set<std::string> looks, cutOuts;
	bool ruleChanged = false;
};

// The folder opened for `stamp` (OpenLooks).
Listing OpenFolder(const CacheStamp& stamp)
{
	std::error_code error;
	const fs::path folder = Folder();
	if (ReadStamp(ReadText(folder / L"stamp.txt")) != stamp) {
		fs::remove_all(folder, error);
		fs::create_directories(folder, error);
		std::ofstream(folder / L"stamp.txt", std::ios::binary) << WriteStamp(stamp);
		sfxt::Log("costumes: the pictures' folder is new for this game data (grab format %d)", stamp.format);
	}
	Listing listing;
	const std::string rule = std::to_string(kRule.version);
	if (ReadText(folder / L"crop.txt") != rule) {
		std::ofstream(folder / L"crop.txt", std::ios::binary) << rule;
		listing.ruleChanged = true;
		sfxt::Log("costumes: the pictures are framed again by rule %d", kRule.version);
	}
	for (const auto& entry : fs::directory_iterator(folder, error)) {
		const std::string name = entry.path().filename().string();
		if (entry.path().extension() == L".part") fs::remove(entry.path(), error); // a write the game's exit cut short
		for (auto [ending, stems] : {std::pair{std::string_view(".src.png"), &listing.looks}, std::pair{std::string_view(".cut.png"), &listing.cutOuts}})
			if (name.size() > ending.size() && name.compare(name.size() - ending.size(), ending.size(), ending) == 0)
				stems->insert(name.substr(0, name.size() - ending.size()));
	}
	return listing;
}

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

// After the pass: the backdrop read, or made from every look's grab (`stems`, when every look is taken); then every
// picture framed again when the rule changed or the backdrop was just made (a picture framed before the backdrop was
// known used the reference standing figure). Whether the pictures were framed again.
bool FrameAll(const std::vector<std::string>& stems, bool everyLookTaken, bool ruleChanged)
{
	const bool made = !ReadBackdrop() && everyLookTaken && MakeBackdrop(stems);
	if (!made && !ruleChanged) return false;
	for (const std::string& stem : stems) {
		if (const std::string failure = Reframe(stem); !failure.empty()) sfxt::Log("costumes: %s not framed: %s", stem.c_str(), failure.c_str());
	}
	return true;
}

} // namespace writer

// The folder's writer: one thread of its own that runs the jobs handed to it, in order. A job runs there and returns
// what the game thread then applies to the index, in Pump. The thread lives as long as the process (the writer is a
// static: the process's end takes both).
class FolderWriter {
public:
	using Apply = std::function<void()>;
	using Job = std::function<Apply()>;

	// Once; false when its thread cannot start.
	bool Start()
	{
		if (started_) return true;
		try {
			std::thread([work = work_] { Run(*work); }).detach();
		} catch (const std::system_error&) {
			return false;
		}
		started_ = true;
		return true;
	}
	// Every job handed over has been applied.
	bool Idle() const { return pending_ == 0; }

	void Submit(Job job)
	{
		++pending_;
		{
			std::lock_guard<std::mutex> lock(work_->mutex);
			work_->jobs.push_back(std::move(job));
		}
		work_->wake.notify_one();
	}

	// The finished jobs' results, applied on the game thread.
	void Pump()
	{
		std::vector<Apply> done;
		{
			std::lock_guard<std::mutex> lock(work_->mutex);
			done.swap(work_->applies);
		}
		for (Apply& apply : done) {
			--pending_;
			apply();
		}
	}

private:
	// The jobs waiting and the results finished: the thread's and the game thread's meeting place.
	struct Work {
		std::mutex mutex;
		std::condition_variable wake;
		std::deque<Job> jobs;
		std::vector<Apply> applies;
	};
	static void Run(Work& work)
	{
		for (;;) {
			Job job;
			{
				std::unique_lock<std::mutex> lock(work.mutex);
				work.wake.wait(lock, [&work] { return !work.jobs.empty(); });
				job = std::move(work.jobs.front());
				work.jobs.pop_front();
			}
			Apply apply = job();
			std::lock_guard<std::mutex> lock(work.mutex);
			work.applies.push_back(std::move(apply));
		}
	}

	std::shared_ptr<Work> work_ = std::make_shared<Work>(); // the thread holds it too
	bool started_ = false;
	int pending_ = 0;
};
FolderWriter s_writer;

long long MsSince(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

std::optional<CacheStamp> GameStamp()
{
	const std::string* data = sfxt::ReadDataFingerprint();
	if (!data) return std::nullopt;
	return CacheStamp{*data + "|" + roster::Fingerprint(), GrabFormat(kLookStyle)};
}

Opening OpenLooks(const CacheStamp& stamp)
{
	if (s_cache.opened == Opened::NotAsked) {
		if (!s_writer.Start()) {
			sfxt::Log("costumes: the pictures' writer could not start: no costume pictures are taken in this run");
			return Opening::Unavailable;
		}
		s_cache.opened = Opened::Reading;
		const auto started = std::chrono::steady_clock::now();
		s_writer.Submit([stamp, started] {
			writer::Listing listing = writer::OpenFolder(stamp);
			return [listing = std::move(listing), started] {
				s_cache.looks = listing.looks;
				s_cache.cutOuts = listing.cutOuts;
				s_cache.ruleChanged = listing.ruleChanged;
				s_cache.opened = Opened::Open;
				sfxt::Log("costumes: the pictures' folder opened by the writer in %lld ms: %zu looks", MsSince(started), listing.looks.size());
			};
		});
	}
	s_writer.Pump();
	return s_cache.opened == Opened::Open ? Opening::Open : Opening::Reading;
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

void WriteLook(const LookKey& key, sfxt::preview::LookSources sources, std::string note)
{
	s_writer.Submit([key, sources = std::move(sources), note = std::move(note)] {
		const auto started = std::chrono::steady_clock::now();
		const std::string stem = Stem(key);
		std::string failure = writer::WriteLookFiles(stem, sources);
		const bool cutOut = sources.cutOut.has_value();
		return [key, stem, cutOut, note, failure = std::move(failure), ms = MsSince(started)] {
			if (failure.empty()) {
				s_cache.looks.insert(stem);
				if (cutOut) s_cache.cutOuts.insert(stem);
			}
			s_cache.written.push_back({key, note, failure, ms});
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

void FrameLooks(const std::vector<LookKey>& all, bool everyLookTaken)
{
	s_writer.Pump();
	if (s_cache.framing != Framing::NotAsked || !s_writer.Idle()) return; // the pass's last looks into the index first
	s_cache.framing = Framing::Running;
	std::vector<std::string> stems;
	for (const LookKey& key : all)
		if (HasLook(key)) stems.push_back(Stem(key));
	s_writer.Submit([stems = std::move(stems), everyLookTaken, ruleChanged = s_cache.ruleChanged] {
		const bool framed = writer::FrameAll(stems, everyLookTaken, ruleChanged);
		return [framed] {
			s_cache.framing = Framing::Done;
			s_cache.ruleChanged = false;
			if (!framed) return;
			++s_cache.revision;
			sfxt::Log("costumes: every picture framed by rule %d", kRule.version);
		};
	});
}

} // namespace sfxte::costumes
