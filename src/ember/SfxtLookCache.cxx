// The costume pictures on disk (SfxtLookCache.hxx).
#include "ember/SfxtLookCache.hxx"

#include "ember/JobThread.hxx"
#include "ember/SfxtRoster.hxx"
#include "game/ModulePlace.hxx"
#include "preview/CutOut.hxx"
#include "preview/LookFit.hxx"
#include "sfxt/GameData.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <deque>
#include <fstream>
#include <iterator>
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
// Where the model stands in a source grab before the backdrop is known: the reference standing figure, its feet at
// this share of the grab's height, centred where the editor puts the model (the stage's x 0.50 in kSourceBox).
constexpr double kModelFeet = 0.93, kModelCentre = (0.50 - (sfxt::preview::kSourceBox.centreX - sfxt::preview::kSourceBox.width / 2)) /
	sfxt::preview::kSourceBox.width;
// The pictures framed again after a change of rule: one writer job, asked once.
enum class Framing { NotAsked, Running, Done };

// The game thread's index of the folder.
struct Cache {
	std::optional<Opening> opened; // none: not asked yet
	std::set<std::string> looks;   // the keys' file stems whose picture is in the folder
	std::set<std::string> cutOuts; // those whose cut-out is too
	bool ruleChanged = false;      // the pictures were framed by another rule: framed again once the folder is open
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
	std::size_t seeded = 0; // looks the package brought
};

std::uintmax_t FolderBytes();

// Whole or not at all, as WriteBytes: a copy the game's exit cuts short leaves a .part the next opening sweeps.
bool CopyWhole(const fs::path& from, const fs::path& to)
{
	std::error_code error;
	fs::path temporary = to;
	temporary += L".part";
	return fs::copy_file(from, temporary, fs::copy_options::overwrite_existing, error) &&
		MoveFileExW(temporary.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

// The looks the package brings (assets\looks beside the sidecar: each costume's picture and cut-out, taken by the pass
// from this game data and framed by this rule) fill in those the folder lacks; the folder's own stay. A set for other
// game data or another rule is left alone (logged). How many looks it brought.
std::size_t SeedFromPackage(const fs::path& folder, const CacheStamp& stamp)
{
	const fs::path bundled = fs::path(sfxt::game::SidecarFolder()) / L"assets" / L"looks";
	std::error_code error;
	if (!fs::is_directory(bundled, error)) return 0;
	if (ReadStamp(ReadText(bundled / L"stamp.txt")) != stamp || ReadText(bundled / L"crop.txt") != std::to_string(kRule.version)) {
		sfxt::Log("costumes: the package's pictures are for other game data or another framing: not used");
		return 0;
	}
	std::uintmax_t bytes = FolderBytes();
	std::size_t seeded = 0;
	for (const auto& entry : fs::directory_iterator(bundled, error)) {
		const fs::path& picture = entry.path();
		const std::wstring stem = picture.stem().wstring();
		if (picture.extension() != L".png" || stem.find(L'.') != std::wstring::npos || fs::exists(folder / picture.filename(), error)) continue;
		const fs::path cutOut = bundled / (stem + L".cut.png");
		const std::uintmax_t size = entry.file_size(error) + fs::file_size(cutOut, error);
		if (error || bytes + size > kFolderLimit) continue;
		// The cut-out first: a picture in the folder is a look, and its cut-out says how the picker draws it.
		if (!CopyWhole(cutOut, folder / cutOut.filename()) || !CopyWhole(picture, folder / picture.filename())) continue;
		bytes += size;
		++seeded;
	}
	return seeded;
}

// The folder opened for `stamp` (OpenLooks).
Listing OpenFolder(const CacheStamp& stamp)
{
	std::error_code error;
	const fs::path folder = Folder();
	const bool fresh = ReadStamp(ReadText(folder / L"stamp.txt")) != stamp;
	if (fresh) {
		fs::remove_all(folder, error);
		fs::create_directories(folder, error);
		std::ofstream(folder / L"stamp.txt", std::ios::binary) << WriteStamp(stamp);
		sfxt::Log("costumes: the pictures' folder is new for this game data (grab format %d)", stamp.format);
	}
	Listing listing;
	const std::string rule = std::to_string(kRule.version);
	if (ReadText(folder / L"crop.txt") != rule) {
		std::ofstream(folder / L"crop.txt", std::ios::binary) << rule;
		listing.ruleChanged = !fresh; // an empty folder has nothing framed by another rule
		if (listing.ruleChanged) sfxt::Log("costumes: the pictures are framed again by rule %d", kRule.version);
	}
	for (const auto& entry : fs::directory_iterator(folder, error))
		if (entry.path().extension() == L".part") fs::remove(entry.path(), error); // a write the game's exit cut short
	listing.seeded = SeedFromPackage(folder, stamp);
	// <CODE>-<costume>.png is a look's picture, <CODE>-<costume>.cut.png its cut-out (the stems of .src.png, .cut.png
	// and backdrop.png are not a key's).
	for (const auto& entry : fs::directory_iterator(folder, error)) {
		if (entry.path().extension() != L".png") continue;
		const std::string stem = entry.path().stem().string();
		constexpr std::string_view kCut = ".cut";
		if (stem.size() > kCut.size() && stem.compare(stem.size() - kCut.size(), kCut.size(), kCut) == 0)
			listing.cutOuts.insert(stem.substr(0, stem.size() - kCut.size()));
		else if (stem.find('.') == std::string::npos && stem != "backdrop")
			listing.looks.insert(stem);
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

// The picture the picker shows: the cut-out fitted by its coverage when there is one, else the walled source (none: no
// picture).
std::vector<std::uint8_t> Picture(const std::string& stem, const Bgra* walled, const std::optional<Bgra>& cutOut)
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
	if (!walled) return {};
	const sfxt::preview::Fit fit = sfxt::preview::FitFigure(WalledFigure(stem, *walled), walled->width, walled->height, kRule);
	const Bgra fitted = sfxt::preview::Resample(*walled, fit, kRule.width, kRule.height, sfxt::preview::Outside::RepeatEdge);
	return sfxt::preview::EncodePng(fitted, PngChannels::Rgb);
}

// Empty when written, else why not.
std::string WritePicture(const std::string& stem, const Bgra* walled, const std::optional<Bgra>& cutOut)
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
	return WritePicture(stem, &sources.walled, sources.cutOut);
}

// A picture framed again from its cut-out or its source (a look the package brought has no source): empty when written,
// else why not.
std::string Reframe(const std::string& stem)
{
	const std::optional<Bgra> grab = ReadPng(Folder() / (stem + ".src.png"));
	const std::optional<Bgra> cutOut = ReadPng(Folder() / (stem + ".cut.png"));
	if (!grab && !cutOut) return "no source";
	return WritePicture(stem, grab ? &*grab : nullptr, cutOut);
}

// Every picture of `stems` framed again by this rule.
void FrameAll(const std::vector<std::string>& stems)
{
	ReadBackdrop();
	for (const std::string& stem : stems)
		if (const std::string failure = Reframe(stem); !failure.empty()) sfxt::Log("costumes: %s not framed: %s", stem.c_str(), failure.c_str());
}

} // namespace writer

// The folder's writer: every file of the folder is its (JobThread).
JobThread s_writer;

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
	if (s_cache.opened == Opening::Unavailable) return Opening::Unavailable;
	if (!s_cache.opened) {
		if (!s_writer.Start()) {
			sfxt::Log("costumes: the pictures' writer could not start: the picker shows no costume pictures in this run");
			s_cache.opened = Opening::Unavailable;
			return Opening::Unavailable;
		}
		s_cache.opened = Opening::Reading;
		const auto started = std::chrono::steady_clock::now();
		s_writer.Submit([stamp, started] {
			writer::Listing listing = writer::OpenFolder(stamp);
			return [listing = std::move(listing), started]() mutable {
				sfxt::Log("costumes: the pictures' folder opened by the writer in %lld ms: %zu looks (%zu from the package)", MsSince(started),
					listing.looks.size(), listing.seeded);
				s_cache.looks = std::move(listing.looks);
				s_cache.cutOuts = std::move(listing.cutOuts);
				s_cache.ruleChanged = listing.ruleChanged;
				s_cache.opened = Opening::Open;
			};
		});
	}
	s_writer.Pump();
	return *s_cache.opened;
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

void FrameLooks()
{
	s_writer.Pump();
	if (s_cache.opened != Opening::Open || s_cache.framing != Framing::NotAsked || !s_cache.ruleChanged) return;
	s_cache.framing = Framing::Running;
	s_writer.Submit([stems = std::vector<std::string>(s_cache.looks.begin(), s_cache.looks.end())] {
		writer::FrameAll(stems);
		return [] {
			s_cache.framing = Framing::Done;
			s_cache.ruleChanged = false;
			++s_cache.revision;
			sfxt::Log("costumes: every picture framed by rule %d", kRule.version);
		};
	});
}

} // namespace sfxte::costumes
