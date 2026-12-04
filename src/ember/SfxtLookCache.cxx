// The costume pictures on disk (SfxtLookCache.hxx).
#include "ember/SfxtLookCache.hxx"

#include "ember/SfxtRoster.hxx"
#include "preview/CutOut.hxx"
#include "preview/LookFit.hxx"
#include "sfxt/GameData.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"

#include <algorithm>
#include <deque>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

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

struct Cache {
	std::set<std::string> looks;   // the keys' file stems whose source is in the folder
	std::set<std::string> cutOuts; // those whose cut-out is too
	std::optional<Bgra> backdrop;
	bool backdropRead = false;     // backdrop.png was looked for
	bool backdropFailed = false;   // the grabs made no backdrop: not tried again this process (each try reads every grab)
	std::deque<std::string> recrop; // stems whose picture is to be framed again
	bool recropAll = false;        // the rule changed, or the backdrop has just been made
	std::uint32_t revision = 0;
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

bool WriteBytes(const fs::path& file, const std::vector<std::uint8_t>& bytes)
{
	std::ofstream out(file, std::ios::binary);
	out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	return !bytes.empty() && out.good();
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
	if (!s_cache.backdrop) return standing;
	const std::optional<sfxt::preview::FigureFound> found = sfxt::preview::FigureBox(grab, *s_cache.backdrop);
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

bool WritePicture(const std::string& stem, const Bgra& walled, const std::optional<Bgra>& cutOut, std::string* why)
{
	if (!WriteBytes(Folder() / (stem + ".png"), Picture(stem, walled, cutOut))) {
		*why = "the picture could not be written";
		return false;
	}
	return true;
}

void ReadBackdrop()
{
	if (s_cache.backdropRead) return;
	s_cache.backdropRead = true;
	s_cache.backdrop = ReadPng(Folder() / L"backdrop.png");
	if (!s_cache.backdrop) return;
	for (std::size_t i = 0; i < s_cache.backdrop->pixels.size(); i += 4) {
		std::uint8_t* p = s_cache.backdrop->pixels.data() + i;
		p[3] = p[0] == kUnknown[0] && p[1] == kUnknown[1] && p[2] == kUnknown[2] ? 0x00 : 0xFF;
	}
}

// The backdrop from up to kBackdropGrabs of the sources, evenly spread over `all`. Pixels no value repeats in stay
// unknown: backdrop.png keeps them as kUnknown.
void MakeBackdrop(const std::vector<LookKey>& all)
{
	std::vector<Bgra> grabs;
	const std::size_t step = std::max<std::size_t>(1, (all.size() + kBackdropGrabs - 1) / kBackdropGrabs);
	for (std::size_t i = 0; i < all.size(); i += step)
		if (std::optional<Bgra> grab = ReadPng(Folder() / (Stem(all[i]) + ".src.png"))) grabs.push_back(std::move(*grab));
	std::vector<const Bgra*> pointers;
	for (const Bgra& grab : grabs) pointers.push_back(&grab);
	s_cache.backdrop = sfxt::preview::Backdrop(pointers);
	if (!s_cache.backdrop) {
		sfxt::Log("costumes: no backdrop from %zu grabs (sizes differ)", grabs.size());
		return;
	}
	std::size_t unknown = 0;
	Bgra file = *s_cache.backdrop;
	for (std::size_t i = 0; i < file.pixels.size(); i += 4)
		if (file.pixels[i + 3] == 0) {
			std::copy(kUnknown, kUnknown + 3, file.pixels.begin() + static_cast<std::ptrdiff_t>(i));
			++unknown;
		}
	WriteBytes(Folder() / L"backdrop.png", sfxt::preview::EncodePng(file, sfxt::preview::PngChannels::Rgb));
	sfxt::Log("costumes: the editor's backdrop from %zu grabs, %zu of %zu pixels unknown", grabs.size(), unknown,
		s_cache.backdrop->pixels.size() / 4);
	s_cache.recropAll = true;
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

bool WriteLook(const LookKey& key, const sfxt::preview::LookSources& sources, std::string* why)
{
	if (FolderBytes() >= kFolderLimit) {
		*why = "the pictures' folder is full";
		return false;
	}
	ReadBackdrop();
	const std::string stem = Stem(key);
	using sfxt::preview::PngChannels;
	if (sources.cutOut && !WriteBytes(Folder() / (stem + ".cut.png"), sfxt::preview::EncodePng(*sources.cutOut, PngChannels::Rgba))) {
		*why = "the cut-out could not be written";
		return false;
	}
	if (!WriteBytes(Folder() / (stem + ".src.png"), sfxt::preview::EncodePng(sources.walled, PngChannels::Rgb))) {
		*why = "the source could not be written";
		return false;
	}
	if (!WritePicture(stem, sources.walled, sources.cutOut, why)) return false;
	s_cache.looks.insert(stem);
	if (sources.cutOut) s_cache.cutOuts.insert(stem);
	return true;
}

std::size_t LookCount()
{
	return s_cache.looks.size();
}

bool FrameLooks(const std::vector<LookKey>& all, int perCall)
{
	ReadBackdrop();
	if (!s_cache.backdrop) {
		if (s_cache.backdropFailed) return false;
		for (const LookKey& key : all)
			if (!HasLook(key)) return false; // the backdrop needs every look's grab
		MakeBackdrop(all);
		s_cache.backdropFailed = !s_cache.backdrop;
		if (!s_cache.backdrop) return false;
	}
	if (s_cache.recropAll) {
		s_cache.recropAll = false;
		s_cache.recrop.assign(s_cache.looks.begin(), s_cache.looks.end());
	}
	for (int i = 0; i < perCall && !s_cache.recrop.empty(); ++i) {
		const std::string stem = s_cache.recrop.front();
		s_cache.recrop.pop_front();
		std::string why;
		const std::optional<Bgra> grab = ReadPng(Folder() / (stem + ".src.png"));
		if (!grab || !WritePicture(stem, *grab, ReadPng(Folder() / (stem + ".cut.png")), &why))
			sfxt::Log("costumes: %s not framed: %s", stem.c_str(), grab ? why.c_str() : "no source");
		if (s_cache.recrop.empty()) {
			++s_cache.revision;
			sfxt::Log("costumes: every picture framed by rule %d", kRule.version);
		}
	}
	return !s_cache.recrop.empty();
}

} // namespace sfxte::costumes
