// The developer's frame grab (DevGrab.hxx).
#include "DevGrab.hxx"

#include "Instance.hxx"
#include "PolledFile.hxx"
#include "Sfxt.hxx"
#include "preview/PreviewCapture.hxx"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace sfxt::devgrab {

namespace {

// Letters, digits, '-' and '_': the file's name, never a path.
bool PlainName(const std::string& name)
{
	return !name.empty() && name.size() <= 64 && std::all_of(name.begin(), name.end(), [](char c) {
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
	});
}

void Grab(IDirect3DDevice9* device)
{
	static PolledFile requests(L"grab.txt");
	const std::optional<std::string> text = requests.Take();
	if (!text) return;
	const std::string name = text->substr(0, text->find_first_of("\r\n"));
	if (!PlainName(name)) {
		Log("grab: \"%s\" is not a plain name", name.c_str());
		return;
	}
	std::string why;
	const std::optional<preview::Bgra> frame = preview::ReadFrame(device, &why);
	if (!frame) {
		Log("grab: %s: %s", name.c_str(), why.c_str());
		return;
	}
	const std::filesystem::path folder(instance::DataPath(L"grabs"));
	std::error_code ignored;
	std::filesystem::create_directories(folder, ignored);
	const std::vector<std::uint8_t> png = preview::EncodePng(*frame);
	std::ofstream out(folder / (name + ".png"), std::ios::binary);
	out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
	Log("grab: %s %dx%d%s", name.c_str(), frame->width, frame->height, out.good() ? "" : " NOT WRITTEN");
}

} // namespace

FrameDrawn Hook()
{
	const char* on = std::getenv("SFXT_GRAB");
	return on && std::atoi(on) ? &Grab : nullptr;
}

} // namespace sfxt::devgrab
