// SFxT Ember's replay video concatenation (ReplayVideo.hxx: Combine):
// compatible generated MP4s are remuxed in order through Media Foundation.
// The source reader's native compressed H.264/HEVC and AAC types go
// unchanged to the sink writer; sample times (and decode timestamps when
// present) are shifted so clips join where the previous longest stream
// ended. The temporary output takes its name only after every input and the
// writer succeeded.
#include "ember/ReplayVideo.hxx"

#include "platform/VideoTemporary.hxx"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace link = sf4e::platform::videolink;

namespace {

constexpr LONGLONG kPictureTicks = 10000000 / 60, kSoundTicks = 1024LL * 10000000 / 48000;

bool Fail(const char* what, HRESULT hr)
{
	spdlog::warn("Replay video: {} ({:#x})", what, static_cast<unsigned>(hr));
	return false;
}

bool Note(const char* what)
{
	spdlog::warn("Replay video: {}", what);
	return false;
}

class MediaFoundation {
public:
	MediaFoundation()
	{
		const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		if (SUCCEEDED(com)) com_ = true;
		else if (com != RPC_E_CHANGED_MODE) return;
		plat_ = LoadLibraryW(L"mfplat.dll");
		read_ = LoadLibraryW(L"mfreadwrite.dll");
		if (!plat_ || !read_) return;
		const HRESULT hr = MFStartup(MF_VERSION);
		started_ = SUCCEEDED(hr);
		if (!started_) spdlog::warn("Replay video: Media Foundation did not start ({:#x})", static_cast<unsigned>(hr));
	}
	~MediaFoundation()
	{
		if (started_) MFShutdown();
		if (read_) FreeLibrary(read_);
		if (plat_) FreeLibrary(plat_);
		if (com_) CoUninitialize();
	}
	MediaFoundation(const MediaFoundation&) = delete;
	MediaFoundation& operator=(const MediaFoundation&) = delete;
	bool Ok() const { return started_; }

private:
	bool com_ = false, started_ = false;
	HMODULE plat_ = nullptr, read_ = nullptr;
};

struct Temporary {
	std::wstring path;
	~Temporary() { if (!path.empty()) DeleteFileW(path.c_str()); }
};

std::filesystem::path Absolute(const std::filesystem::path& path)
{
	std::error_code error;
	const std::filesystem::path absolute = std::filesystem::absolute(path, error);
	return error ? path : absolute;
}

bool SameBlob(IMFAttributes* a, IMFAttributes* b, REFGUID key)
{
	UINT32 sa = 0, sb = 0;
	const HRESULT ha = a->GetBlobSize(key, &sa), hb = b->GetBlobSize(key, &sb);
	if (FAILED(ha) || FAILED(hb)) return FAILED(ha) && FAILED(hb);
	if (!sa || !sb) return sa == sb;
	std::vector<BYTE> va(sa), vb(sb);
	UINT32 wa = 0, wb = 0;
	return SUCCEEDED(a->GetBlob(key, va.data(), sa, &wa)) && SUCCEEDED(b->GetBlob(key, vb.data(), sb, &wb)) && wa == wb && va == vb;
}

bool SameUINT32(IMFAttributes* a, IMFAttributes* b, REFGUID key)
{
	UINT32 va = 0, vb = 0;
	const HRESULT ha = a->GetUINT32(key, &va), hb = b->GetUINT32(key, &vb);
	return SUCCEEDED(ha) && SUCCEEDED(hb) ? va == vb : FAILED(ha) && FAILED(hb);
}

bool SameUINT64(IMFAttributes* a, IMFAttributes* b, REFGUID key)
{
	UINT64 va = 0, vb = 0;
	const HRESULT ha = a->GetUINT64(key, &va), hb = b->GetUINT64(key, &vb);
	return SUCCEEDED(ha) && SUCCEEDED(hb) ? va == vb : FAILED(ha) && FAILED(hb);
}

bool SameVideoType(IMFMediaType* a, IMFMediaType* b)
{
	GUID sa = {}, sb = {};
	if (FAILED(a->GetGUID(MF_MT_SUBTYPE, &sa)) || FAILED(b->GetGUID(MF_MT_SUBTYPE, &sb)) || !IsEqualGUID(sa, sb)) return false;
	// MF estimates the rate from each clip's presentation times. Two captures
	// from the same encoder can differ; WriteClip keeps their actual timestamps.
	return SameUINT64(a, b, MF_MT_FRAME_SIZE) && SameBlob(a, b, MF_MT_MPEG_SEQUENCE_HEADER);
}

bool SameAudioType(IMFMediaType* a, IMFMediaType* b)
{
	GUID sa = {}, sb = {};
	if (FAILED(a->GetGUID(MF_MT_SUBTYPE, &sa)) || FAILED(b->GetGUID(MF_MT_SUBTYPE, &sb)) || !IsEqualGUID(sa, sb)) return false;
	return SameUINT32(a, b, MF_MT_AUDIO_SAMPLES_PER_SECOND) && SameUINT32(a, b, MF_MT_AUDIO_NUM_CHANNELS) &&
		SameBlob(a, b, MF_MT_USER_DATA);
}

// Opens a clip's compressed streams once. The native media type of each
// stream is also the source reader's current type, so no decoder is inserted
// and the samples are the generated compressed audio/video units.
bool OpenClip(const std::filesystem::path& path, ComPtr<IMFSourceReader>& reader,
	ComPtr<IMFMediaType>& videoType, ComPtr<IMFMediaType>& audioType, bool& hasAudio)
{
	const std::wstring url = Absolute(path).wstring();
	HRESULT hr = MFCreateSourceReaderFromURL(url.c_str(), nullptr, reader.GetAddressOf());
	if (FAILED(hr)) return Fail("a clip could not be opened", hr);
	GUID major = {};
	hr = reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, videoType.GetAddressOf());
	if (FAILED(hr) || !videoType || FAILED(videoType->GetGUID(MF_MT_MAJOR_TYPE, &major)) || !IsEqualGUID(major, MFMediaType_Video))
		return Note("a clip has no video stream");
	hasAudio = false;
	hr = reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, audioType.GetAddressOf());
	if (SUCCEEDED(hr) && audioType) {
		if (FAILED(audioType->GetGUID(MF_MT_MAJOR_TYPE, &major)) || !IsEqualGUID(major, MFMediaType_Audio))
			return Note("a clip has an unexpected audio stream");
		hasAudio = true;
	}
	else if (hr != MF_E_INVALIDSTREAMNUMBER) return Fail("a clip's audio stream could not be read", hr);
	hr = reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
	if (SUCCEEDED(hr)) hr = reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
	if (SUCCEEDED(hr)) hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, videoType.Get());
	if (SUCCEEDED(hr) && hasAudio) {
		hr = reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
		if (SUCCEEDED(hr)) hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, audioType.Get());
	}
	if (FAILED(hr)) return Fail("a clip's compressed streams could not be selected", hr);
	return true;
}

struct Pending {
	ComPtr<IMFSample> sample;
	LONGLONG time = 0, duration = 0;
	bool valid = false;
};

bool ReadNext(IMFSourceReader* reader, DWORD stream, Pending& out)
{
	out = Pending{};
	for (;;) {
		DWORD flags = 0;
		LONGLONG timestamp = 0;
		ComPtr<IMFSample> sample;
		const HRESULT hr = reader->ReadSample(stream, 0, nullptr, &flags, &timestamp, sample.GetAddressOf());
		if (FAILED(hr)) return Fail("reading a clip failed", hr);
		if (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))
			return Note("a clip changed or failed its stream");
		if (sample) {
			LONGLONG time = timestamp, duration = 0;
			if (FAILED(sample->GetSampleTime(&time))) time = timestamp;
			if (FAILED(sample->GetSampleDuration(&duration))) duration = 0;
			out = {sample, time, duration, true};
			return true;
		}
		if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return true;
		if (!(flags & MF_SOURCE_READERF_STREAMTICK)) return Note("a clip returned no sample");
	}
}

bool WriteClip(IMFSourceReader* reader, bool hasAudio, IMFSinkWriter* writer, DWORD videoStream, DWORD audioStream, LONGLONG& offset)
{
	Pending video, audio;
	if (!ReadNext(reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, video)) return false;
	if (!video.valid) return Note("a clip holds no video pictures");
	if (hasAudio && !ReadNext(reader, MF_SOURCE_READER_FIRST_AUDIO_STREAM, audio)) return false;
	LONGLONG base = video.time, duration = 0;
	if (audio.valid && audio.time < base) base = audio.time;
	while (video.valid || audio.valid) {
		const bool useVideo = video.valid && (!audio.valid || video.time <= audio.time);
		Pending& pending = useVideo ? video : audio;
		const DWORD in = useVideo ? MF_SOURCE_READER_FIRST_VIDEO_STREAM : MF_SOURCE_READER_FIRST_AUDIO_STREAM;
		const DWORD out = useVideo ? videoStream : audioStream;
		const LONGLONG shifted = pending.time - base + offset;
		if (shifted < 0) return Note("a clip has a negative timestamp");
		HRESULT hr = pending.sample->SetSampleTime(shifted);
		if (FAILED(hr)) return false;
		UINT64 dts = 0;
		if (SUCCEEDED(pending.sample->GetUINT64(MFSampleExtension_DecodeTimestamp, &dts))) {
			const LONGLONG shiftedDts = static_cast<LONGLONG>(dts) - base + offset;
			if (shiftedDts < 0 || FAILED(pending.sample->SetUINT64(MFSampleExtension_DecodeTimestamp, static_cast<UINT64>(shiftedDts))))
				return false;
		}
		LONGLONG sampleDuration = pending.duration;
		if (sampleDuration <= 0) {
			sampleDuration = useVideo ? kPictureTicks : kSoundTicks;
			pending.sample->SetSampleDuration(sampleDuration);
		}
		duration = (std::max)(duration, pending.time - base + sampleDuration);
		hr = writer->WriteSample(out, pending.sample.Get());
		if (FAILED(hr)) return Fail("a sample could not be written", hr);
		if (!ReadNext(reader, in, pending)) return false;
	}
	if (duration <= 0) return Note("a clip has no duration");
	offset += duration;
	return true;
}

} // namespace

namespace sfxte::video {

bool Combine(const std::vector<std::filesystem::path>& clips, const std::filesystem::path& output)
{
	static std::mutex combineLock;
	std::lock_guard<std::mutex> serial(combineLock);
	if (clips.empty() || output.empty()) return false;
	MediaFoundation mf;
	if (!mf.Ok()) return false;

	ComPtr<IMFSourceReader> firstReader;
	ComPtr<IMFMediaType> firstVideo, firstAudio;
	bool firstHasAudio = false;
	if (!OpenClip(clips[0], firstReader, firstVideo, firstAudio, firstHasAudio)) return false;

	const std::filesystem::path finalPath = Absolute(output);
	Temporary temp;
	if (!link::ReserveTemporary(finalPath.wstring(), temp.path)) return Note("no temporary file could be reserved beside the output");
	{
		ComPtr<IMFAttributes> attributes;
		HRESULT hr = MFCreateAttributes(attributes.GetAddressOf(), 1u);
		if (SUCCEEDED(hr)) hr = attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
		ComPtr<IMFSinkWriter> writer;
		if (SUCCEEDED(hr)) hr = MFCreateSinkWriterFromURL(temp.path.c_str(), nullptr, attributes.Get(), writer.GetAddressOf());
		if (FAILED(hr)) return Fail("the combined video could not be opened", hr);
		DWORD videoStream = 0, audioStream = 0;
		hr = writer->AddStream(firstVideo.Get(), &videoStream);
		if (SUCCEEDED(hr)) hr = writer->SetInputMediaType(videoStream, firstVideo.Get(), nullptr);
		if (SUCCEEDED(hr) && firstHasAudio) {
			hr = writer->AddStream(firstAudio.Get(), &audioStream);
			if (SUCCEEDED(hr)) hr = writer->SetInputMediaType(audioStream, firstAudio.Get(), nullptr);
		}
		if (SUCCEEDED(hr)) hr = writer->BeginWriting();
		if (FAILED(hr)) return Fail("the combined video stream was refused", hr);
		LONGLONG offset = 0;
		if (!WriteClip(firstReader.Get(), firstHasAudio, writer.Get(), videoStream, audioStream, offset)) return false;
		for (std::size_t i = 1; i < clips.size(); ++i) {
			ComPtr<IMFSourceReader> reader;
			ComPtr<IMFMediaType> video, audio;
			bool hasAudio = false;
			if (!OpenClip(clips[i], reader, video, audio, hasAudio)) return false;
			if (hasAudio != firstHasAudio || !SameVideoType(firstVideo.Get(), video.Get()) ||
				(hasAudio && !SameAudioType(firstAudio.Get(), audio.Get()))) {
				spdlog::warn("Replay video: clip {} is not compatible with the first clip", i);
				return false;
			}
			if (!WriteClip(reader.Get(), hasAudio, writer.Get(), videoStream, audioStream, offset)) return false;
		}
		hr = writer->Finalize();
		if (FAILED(hr)) return Fail("the combined video could not be closed", hr);
	}
	if (!MoveFileExW(temp.path.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
		spdlog::warn("Replay video: the combined file could not take the output's name ({})", GetLastError());
		return false;
	}
	temp.path.clear();
	spdlog::info("Replay video: combined {} clips into one video", clips.size());
	return true;
}

} // namespace sfxte::video
