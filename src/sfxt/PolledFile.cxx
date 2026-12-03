// A harness's file in the data dir, polled off the game thread (PolledFile.hxx).
#include "PolledFile.hxx"

#include <windows.h>

#include <cstdio>
#include <mutex>

#include "Instance.hxx"

namespace sfxt {

struct PolledFile::Shared {
	std::wstring path;
	std::mutex lock;
	std::optional<std::string> text;
};

PolledFile::PolledFile(const wchar_t* file) : shared_(new Shared{instance::DataPath(file), {}, {}}) {
	CloseHandle(CreateThread(nullptr, 0, [](void* arg) -> DWORD {
		auto* shared = static_cast<Shared*>(arg);
		for (;; Sleep(250)) {
			{
				std::lock_guard<std::mutex> hold(shared->lock);
				if (shared->text) continue;
			}
			FILE* f = _wfopen(shared->path.c_str(), L"rb");
			if (!f) continue;
			std::string text;
			char chunk[256];
			for (size_t n; (n = fread(chunk, 1, sizeof chunk, f)) > 0;) text.append(chunk, n);
			fclose(f);
			DeleteFileW(shared->path.c_str());
			std::lock_guard<std::mutex> hold(shared->lock);
			shared->text = std::move(text);
		}
	}, shared_, 0, nullptr));
}

std::optional<std::string> PolledFile::Take() {
	std::lock_guard<std::mutex> hold(shared_->lock);
	std::optional<std::string> text = std::move(shared_->text);
	shared_->text.reset();
	return text;
}

} // namespace sfxt
