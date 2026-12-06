// The file a crash's lines name (CrashNote.hxx): nothing until noted, the text as noted, cleared by an empty note or
// Clear, and a path too long for the buffer keeps its end (the file's name).
#include "CrashNote.hxx"
#include "test_support.hxx"

#include <string>

using sfxt::crash::CrashNote;

int main() {
	CrashNote note;
	CHECK(note.Get() == nullptr);
	const std::wstring path = L"C:\\Users\\player1\\AppData\\Roaming\\sfxt\\replays\\2026-12-05_21-30-15_RYU-KAZ.sfxtreplay";
	note.Set(path);
	CHECK(note.Get() != nullptr);
	CHECK(std::wstring(note.Get()) == path);
	note.Set(L"second.sfxtreplay");
	CHECK(std::wstring(note.Get()) == L"second.sfxtreplay");
	note.Clear();
	CHECK(note.Get() == nullptr);
	note.Set(L"again.sfxtreplay");
	note.Set(L"");
	CHECK(note.Get() == nullptr);

	const std::wstring name = L"\\2026-12-05_21-30-15_RYU-KAZ.sfxtreplay";
	const std::wstring longPath = std::wstring(CrashNote::kChars * 2, L'd') + name;
	note.Set(longPath);
	const std::wstring kept(note.Get());
	CHECK(kept.size() == CrashNote::kChars - 1);
	CHECK(kept.compare(kept.size() - name.size(), name.size(), name) == 0);

	// The one the crash record reads.
	CHECK(sfxt::crash::RecordingReplay().Get() == nullptr);
	sfxt::crash::RecordingReplay().Set(L"match.sfxtreplay");
	CHECK(std::wstring(sfxt::crash::RecordingReplay().Get()) == L"match.sfxtreplay");
	sfxt::crash::RecordingReplay().Clear();
	std::puts("SfxtCrashNote: all passed");
	return 0;
}
