// The developer's frame grab (DevGrab.hxx).
#include "DevGrab.hxx"

#include "AsyncWriter.hxx"
#include "Instance.hxx"
#include "PolledFile.hxx"
#include "Sfxt.hxx"
#include "preview/Com.hxx"
#include "preview/PreviewCapture.hxx"

#include <windows.h>
#include <d3d9.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>

namespace sfxt::devgrab {

namespace {

constexpr int kStreamWidth = 640;
constexpr std::size_t kStreamQueueBytes = 96u << 20; // about four seconds of 640x360 frames waiting for the disk

// Letters, digits, '-' and '_': the file's name, never a path.
bool PlainName(const std::string& name)
{
	return !name.empty() && name.size() <= 64 && std::all_of(name.begin(), name.end(), [](char c) {
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
	});
}

std::filesystem::path GrabFolder()
{
	const std::filesystem::path folder(instance::DataPath(L"grabs"));
	std::error_code ignored;
	std::filesystem::create_directories(folder, ignored);
	return folder;
}

void WritePng(IDirect3DDevice9* device, const std::string& name)
{
	std::string why;
	const std::optional<preview::Bgra> frame = preview::ReadFrame(device, &why);
	if (!frame) {
		Log("grab: %s: %s", name.c_str(), why.c_str());
		return;
	}
	const std::vector<std::uint8_t> png = preview::EncodePng(*frame, preview::PngChannels::Rgb);
	std::ofstream out(GrabFolder() / (name + ".png"), std::ios::binary);
	out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
	Log("grab: %s %dx%d%s", name.c_str(), frame->width, frame->height, out.good() ? "" : " NOT WRITTEN");
}

// A stream of presented frames into one file. The back buffer is copied into a system-memory surface kept for the stream
// (it survives a device reset; a new back buffer size makes a new one), then shrunk by a box filter into the record.
class Stream {
public:
	Stream(std::string name, int frames, int width) : name_(std::move(name)), left_(frames), width_(width) {}
	Stream(const Stream&) = delete;
	Stream& operator=(const Stream&) = delete;
	// A stream not closed: the process is going down with it open (its writer's thread may be gone already), so what is
	// queued is written here if no one is writing just now; the system closes the file.
	~Stream()
	{
		if (writer_) writer_->Drain(false, false);
	}

	bool Open()
	{
		const std::filesystem::path path = GrabFolder() / (name_ + ".frames");
		const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE) return false;
		writer_ = AsyncWriter::ForHandle(file, kStreamQueueBytes);
		writer_->Write("SFXTFRM1");
		QueryPerformanceFrequency(&frequency_);
		return true;
	}

	// One presented frame; false once the stream has its frames.
	bool Frame(IDirect3DDevice9* device, const FrameTag& tag)
	{
		if (const char* why = Read(device, tag)) {
			if (failures_++ < 5) Log("grab: stream %s: frame %u not read: %s", name_.c_str(), tag.present, why);
		}
		return --left_ > 0;
	}

	void Close()
	{
		writer_->Close();
		Log("grab: stream %s: %d frames written, %zu dropped (the disk fell behind), %d not read", name_.c_str(), written_, writer_->Dropped(),
		    failures_);
		writer_.reset();
	}

private:
	const char* Read(IDirect3DDevice9* device, const FrameTag& tag)
	{
		IDirect3DSurface9* raw = nullptr;
		if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &raw))) return "GetBackBuffer failed";
		preview::Com<IDirect3DSurface9> back(raw);
		D3DSURFACE_DESC desc;
		back->GetDesc(&desc);
		if (desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8) return "the back buffer is not 32-bit RGB";
		preview::Com<IDirect3DSurface9> resolved;
		IDirect3DSurface9* source = back.get();
		if (desc.MultiSampleType != D3DMULTISAMPLE_NONE) {
			if (FAILED(device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &raw, nullptr)))
				return "CreateRenderTarget failed";
			resolved.reset(raw);
			if (FAILED(device->StretchRect(back.get(), nullptr, resolved.get(), nullptr, D3DTEXF_NONE))) return "StretchRect failed";
			source = resolved.get();
		}
		if (!copy_ || copyWidth_ != desc.Width || copyHeight_ != desc.Height) {
			copy_.reset();
			if (FAILED(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &raw, nullptr)))
				return "CreateOffscreenPlainSurface failed";
			copy_.reset(raw);
			copyWidth_ = desc.Width, copyHeight_ = desc.Height;
		}
		if (FAILED(device->GetRenderTargetData(source, copy_.get()))) return "GetRenderTargetData failed";
		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);
		D3DLOCKED_RECT locked;
		if (FAILED(copy_->LockRect(&locked, nullptr, D3DLOCK_READONLY))) return "LockRect failed";
		const int factor = std::max(1, static_cast<int>(desc.Width) / width_);
		const int w = static_cast<int>(desc.Width) / factor, h = static_cast<int>(desc.Height) / factor;
		const FrameRecord header{tag.present, tag.shown, tag.spawnClock, static_cast<std::uint16_t>(w), static_cast<std::uint16_t>(h),
		                         now.QuadPart, frequency_.QuadPart};
		record_.resize(sizeof header + static_cast<std::size_t>(w) * h * 3);
		std::memcpy(record_.data(), &header, sizeof header);
		std::uint8_t* out = reinterpret_cast<std::uint8_t*>(record_.data()) + sizeof header;
		const unsigned area = static_cast<unsigned>(factor * factor);
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x, out += 3) {
				unsigned sum[3] = {};
				for (int dy = 0; dy < factor; ++dy) {
					const std::uint8_t* p = static_cast<const std::uint8_t*>(locked.pBits) + (y * factor + dy) * locked.Pitch + x * factor * 4;
					for (int dx = 0; dx < factor; ++dx, p += 4) sum[0] += p[2], sum[1] += p[1], sum[2] += p[0];
				}
				for (int c = 0; c < 3; ++c) out[c] = static_cast<std::uint8_t>(sum[c] / area);
			}
		}
		copy_->UnlockRect();
		if (writer_->Write(record_)) ++written_;
		return nullptr;
	}

	std::string name_;
	int left_, width_;
	std::shared_ptr<AsyncWriter> writer_;
	LARGE_INTEGER frequency_{};
	preview::Com<IDirect3DSurface9> copy_;
	UINT copyWidth_ = 0, copyHeight_ = 0;
	std::string record_;
	int written_ = 0, failures_ = 0;
};

std::optional<Stream> s_stream;

// "stream <name> <frames> [width]": the stream opened, or why not.
void StartStream(const std::string& request)
{
	std::istringstream words(request);
	std::string verb, name;
	int frames = 0, width = kStreamWidth;
	words >> verb >> name >> frames;
	if (!(words >> width)) width = kStreamWidth;
	if (!PlainName(name) || frames <= 0 || width < 64) {
		Log("grab: \"%s\" is not a stream request (stream <name> <frames> [width])", request.c_str());
		return;
	}
	if (s_stream) s_stream->Close();
	s_stream.emplace(name, frames, width);
	if (!s_stream->Open()) {
		Log("grab: stream %s: the file could not be made", name.c_str());
		s_stream.reset();
		return;
	}
	Log("grab: stream %s: %d frames, %d wide", name.c_str(), frames, width);
}

} // namespace

bool On()
{
	static const bool on = [] {
		const char* value = std::getenv("SFXT_GRAB");
		return value && std::atoi(value) != 0;
	}();
	return on;
}

void Frame(IDirect3DDevice9* device, const FrameTag& tag)
{
	static PolledFile requests(L"grab.txt");
	if (const std::optional<std::string> text = requests.Take()) {
		const std::string request = text->substr(0, text->find_first_of("\r\n"));
		if (request.rfind("stream ", 0) == 0) StartStream(request);
		else if (PlainName(request)) WritePng(device, request);
		else Log("grab: \"%s\" is not a plain name", request.c_str());
	}
	if (s_stream && !s_stream->Frame(device, tag)) {
		s_stream->Close();
		s_stream.reset();
	}
}

} // namespace sfxt::devgrab
