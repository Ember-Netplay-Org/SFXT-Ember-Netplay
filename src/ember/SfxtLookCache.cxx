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
#include <string_view>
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
// The game thread's index of the folder.
struct Cache {
	std::optional<Opening> opened; // none: not asked yet
	std::set<std::string> looks;   // the keys' file stems whose picture is in the folder
	std::set<std::string> cutOuts; // those whose cut-out is too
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
	return name.substr(0, name.size() - 4); // "RYU-1", "RYU-1-c2-0a0b..."
}

std::string ReadText(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), {});
}

// The writer's side: everything below up to the writer itself runs on its thread only, and only it touches the
// folder's files and the decoded backdrop.
namespace writer {

std::optional<Bgra> s_backdrop;
bool s_backdropRead = false;

// Whole or not at all: a file is made as <name>.part, which then takes the name (a game closed mid-write leaves no half
// file behind, only a .part the next opening sweeps). `make` fills the temporary file.
template <class Make>
bool Whole(const fs::path& file, Make make)
{
	fs::path temporary = file;
	temporary += L".part";
	std::error_code error;
	if (make(temporary) && MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != 0) return true;
	fs::remove(temporary, error);
	return false;
}

bool WriteBytes(const fs::path& file, const std::vector<std::uint8_t>& bytes)
{
	return !bytes.empty() && Whole(file, [&](const fs::path& temporary) {
		std::ofstream out(temporary, std::ios::binary);
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		return out.good();
	});
}

bool WriteText(const fs::path& file, const std::string& text)
{
	return WriteBytes(file, std::vector<std::uint8_t>(text.begin(), text.end()));
}

bool CopyWhole(const fs::path& from, const fs::path& to)
{
	return Whole(to, [&](const fs::path& temporary) {
		std::error_code error;
		return fs::copy_file(from, temporary, fs::copy_options::overwrite_existing, error);
	});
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
		sfxt::Log("costumes: %s: the cut-out covers nothing%s", stem.c_str(), walled ? ": the walled picture instead" : ", and there is no source");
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

// What the folder holds, for the game thread's index.
struct Listing {
	std::set<std::string> looks, cutOuts;
	std::size_t seeded = 0; // looks the package brought
};

// A look's file: <stem>.png its picture, <stem>.cut.png its cut-out, the stem a key's (SfxtLookStamp KeyOfStem), named
// in ASCII; none for any other file (a source, the backdrop, the stamps, a name no key has).
struct LookFile {
	std::string stem; // "RYU-1", "RYU-1-c2-0a0b..."
	bool cutOut = false;
};
std::optional<LookFile> LookFileOf(const fs::path& file)
{
	if (file.extension() != L".png") return std::nullopt;
	const std::wstring wide = file.stem().wstring();
	if (std::any_of(wide.begin(), wide.end(), [](wchar_t c) { return c > 0x7F; })) return std::nullopt;
	LookFile look{std::string(wide.begin(), wide.end())}; // ASCII, checked above
	constexpr std::string_view kCut = ".cut";
	if (look.stem.size() > kCut.size() && look.stem.compare(look.stem.size() - kCut.size(), kCut.size(), kCut) == 0) {
		look.cutOut = true;
		look.stem.resize(look.stem.size() - kCut.size());
	}
	if (!KeyOfStem(look.stem)) return std::nullopt;
	return look;
}

// A custom slot keeps one picture: the others of `key`'s slot (other ids: colours the save no longer holds there) go,
// with their cut-outs and sources. The stems whose picture is gone (one the decoder holds open stays, and is tried again
// at the slot's next picture).
std::vector<std::string> RemoveSlotSiblings(const LookKey& key, const std::string& stem)
{
	std::vector<std::string> removed;
	const std::optional<std::string> prefix = SlotPrefix(key);
	if (!prefix) return removed;
	std::vector<std::string> siblings;
	std::error_code error;
	for (const auto& entry : fs::directory_iterator(Folder(), error)) {
		const std::optional<LookFile> look = LookFileOf(entry.path());
		if (look && !look->cutOut && look->stem != stem && look->stem.rfind(*prefix, 0) == 0) siblings.push_back(look->stem);
	}
	for (const std::string& sibling : siblings) {
		if (!fs::remove(Folder() / (sibling + ".png"), error)) continue; // the picture first: without it there is no look
		for (const char* suffix : {".cut.png", ".src.png"}) fs::remove(Folder() / (sibling + suffix), error);
		removed.push_back(sibling);
	}
	return removed;
}

// The looks in `folder`; files a write left unfinished swept.
Listing ListFolder(const fs::path& folder)
{
	Listing listing;
	std::error_code error;
	for (const auto& entry : fs::directory_iterator(folder, error)) {
		if (entry.path().extension() == L".part") fs::remove(entry.path(), error); // a write the game's exit cut short
		else if (const std::optional<LookFile> look = LookFileOf(entry.path()))
			(look->cutOut ? listing.cutOuts : listing.looks).insert(look->stem);
	}
	return listing;
}

// The looks the package brings (assets\looks beside the sidecar: each costume's picture and cut-out from a pass over
// this game data, framed by this rule) fill in those `listing` lacks; the folder's own stay. A set for other game data or
// another rule is left alone (logged). How many looks it brought.
std::size_t SeedFromPackage(const fs::path& folder, const CacheStamp& stamp, Listing& listing)
{
	const fs::path bundled = fs::path(sfxt::game::SidecarFolder()) / L"assets" / L"looks";
	std::error_code error;
	if (!fs::is_directory(bundled, error)) {
		sfxt::Log("costumes: the package brings no pictures (%ls missing)", bundled.c_str());
		return 0;
	}
	if (ReadStamp(ReadText(bundled / L"stamp.txt")) != stamp || ReadText(bundled / L"crop.txt") != std::to_string(kRule.version)) {
		sfxt::Log("costumes: the package's pictures are for other game data or another framing: not used");
		return 0;
	}
	std::uintmax_t bytes = FolderBytes();
	std::size_t seeded = 0;
	for (const auto& entry : fs::directory_iterator(bundled, error)) {
		const std::optional<LookFile> look = LookFileOf(entry.path());
		if (!look || look->cutOut || listing.looks.count(look->stem)) continue;
		const fs::path picture = entry.path(), cutOut = bundled / (look->stem + ".cut.png");
		const std::uintmax_t pictureBytes = fs::file_size(picture, error);
		if (error) continue;
		const std::uintmax_t cutOutBytes = fs::file_size(cutOut, error);
		if (error || pictureBytes + cutOutBytes > kFolderLimit - std::min(bytes, kFolderLimit)) continue;
		// The cut-out first: a picture in the folder is a look, and its cut-out says how the picker draws it.
		if (!CopyWhole(cutOut, folder / cutOut.filename())) continue;
		if (!CopyWhole(picture, folder / picture.filename())) {
			fs::remove(folder / cutOut.filename(), error);
			continue;
		}
		bytes += pictureBytes + cutOutBytes;
		listing.looks.insert(look->stem);
		listing.cutOuts.insert(look->stem);
		++seeded;
	}
	return seeded;
}

// The folder opened for `stamp` (OpenLooks): emptied for other game data; the pictures another rule framed framed again
// (crop.txt names the rule once they are, so an opening the game's exit cut short frames them again); then the package's
// looks fill in what it lacks.
Listing OpenFolder(const CacheStamp& stamp)
{
	std::error_code error;
	const fs::path folder = Folder();
	const std::string rule = std::to_string(kRule.version);
	if (ReadStamp(ReadText(folder / L"stamp.txt")) != stamp) {
		fs::remove_all(folder, error);
		fs::create_directories(folder, error);
		// An empty folder holds nothing another rule framed.
		if (!WriteText(folder / L"stamp.txt", WriteStamp(stamp)) || !WriteText(folder / L"crop.txt", rule))
			sfxt::Log("costumes: the pictures' folder %ls cannot be written", folder.c_str());
		sfxt::Log("costumes: the pictures' folder is new for this game data (grab format %d)", stamp.format);
	}
	Listing listing = ListFolder(folder);
	if (ReadText(folder / L"crop.txt") != rule) {
		sfxt::Log("costumes: %zu pictures framed again by rule %d", listing.looks.size(), kRule.version);
		ReadBackdrop();
		for (const std::string& stem : listing.looks)
			if (const std::string failure = Reframe(stem); !failure.empty()) sfxt::Log("costumes: %s not framed: %s", stem.c_str(), failure.c_str());
		WriteText(folder / L"crop.txt", rule);
	}
	listing.seeded = SeedFromPackage(folder, stamp, listing);
	return listing;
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
	const std::string* data = sfxt::ReadDrawnDataFingerprint();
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

std::optional<LookPicture> PictureFile(const LookKey& key)
{
	if (!HasLook(key)) return std::nullopt;
	return LookPicture{Folder() / FileName(key), s_cache.cutOuts.count(Stem(key)) != 0,
		key.custom ? std::optional(key.custom->slot) : std::nullopt};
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
		const std::vector<std::string> replaced = failure.empty() ? writer::RemoveSlotSiblings(key, stem) : std::vector<std::string>{};
		const bool cutOut = sources.cutOut.has_value();
		return [key, stem, cutOut, note, replaced, failure = std::move(failure), ms = MsSince(started)] {
			if (failure.empty()) {
				for (const std::string& gone : replaced) {
					s_cache.looks.erase(gone);
					s_cache.cutOuts.erase(gone);
				}
				s_cache.looks.insert(stem);
				if (cutOut) s_cache.cutOuts.insert(stem);
				++s_cache.revision; // a picture written again is decoded again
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

} // namespace sfxte::costumes
