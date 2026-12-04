#include "AsyncWriter.hxx"

#include <windows.h>

#include <utility>

namespace sfxt {

std::shared_ptr<AsyncWriter> AsyncWriter::Start(Sink sink, size_t capBytes, std::function<void()> onClose) {
	std::shared_ptr<AsyncWriter> writer(new AsyncWriter(std::move(sink), capBytes, std::move(onClose)));
	// The thread holds the writer until it is closed, so an owner may let go of it right after Close. CreateThread,
	// not std::thread: nothing here waits for the thread to start, which under the loader lock (the sidecar's log is
	// opened in DllMain) it only does once DllMain has returned.
	auto* held = new std::shared_ptr<AsyncWriter>(writer);
	const HANDLE thread = CreateThread(
	    nullptr, 0,
	    [](void* arg) -> DWORD {
		    std::unique_ptr<std::shared_ptr<AsyncWriter>> self(static_cast<std::shared_ptr<AsyncWriter>*>(arg));
		    (*self)->Run();
		    return 0;
	    },
	    held, 0, nullptr);
	if (!thread) {
		delete held;
		return nullptr;
	}
	CloseHandle(thread);
	return writer;
}

std::shared_ptr<AsyncWriter> AsyncWriter::ForHandle(void* handle, size_t capBytes) {
	return Start(
	    [handle](const char* data, size_t size) {
		    while (size) {
			    DWORD wrote = 0;
			    if (!WriteFile(handle, data, static_cast<DWORD>(size), &wrote, nullptr) || !wrote) return false;
			    data += wrote;
			    size -= wrote;
		    }
		    return true;
	    },
	    capBytes, [handle] { CloseHandle(handle); });
}

AsyncWriter::AsyncWriter(Sink sink, size_t capBytes, std::function<void()> onClose)
    : sink_(std::move(sink)), onClose_(std::move(onClose)), cap_(capBytes) {}

bool AsyncWriter::Write(std::string_view bytes) {
	{
		std::lock_guard<std::mutex> lock(queue_);
		if (closing_ || broken_ || pending_.size() + bytes.size() > cap_) {
			dropped_ += bytes.size();
			return false;
		}
		pending_.append(bytes.data(), bytes.size());
	}
	wake_.notify_one();
	return true;
}

void AsyncWriter::WriteBatch(const std::string& batch) {
	if (batch.empty()) return;
	bool broken;
	{
		std::lock_guard<std::mutex> lock(queue_);
		broken = broken_;
	}
	if (broken || !sink_(batch.data(), batch.size())) {
		std::lock_guard<std::mutex> lock(queue_);
		broken_ = true;
		dropped_ += batch.size();
	}
}

bool AsyncWriter::Drain(bool wait) {
	if (GetCurrentThreadId() == thread_) return false; // the writer's own thread, in a crash handler: it holds io_
	std::unique_lock<std::mutex> io(io_, std::defer_lock);
	if (wait) io.lock();
	else if (!io.try_lock()) return false;
	std::string batch;
	{
		std::unique_lock<std::mutex> lock(queue_, std::defer_lock);
		if (wait) lock.lock();
		else if (!lock.try_lock()) return false;
		batch.swap(pending_);
	}
	WriteBatch(batch);
	return true;
}

void AsyncWriter::Close() {
	{
		std::lock_guard<std::mutex> lock(queue_);
		closing_ = true;
	}
	wake_.notify_one();
}

size_t AsyncWriter::Dropped() const {
	std::lock_guard<std::mutex> lock(queue_);
	return dropped_;
}

void AsyncWriter::Run() {
	thread_ = GetCurrentThreadId();
	for (;;) {
		{
			std::unique_lock<std::mutex> lock(queue_);
			wake_.wait(lock, [this] { return !pending_.empty() || closing_; });
		}
		// The batch is taken under io_, as Drain takes its own, so the two never write out of order.
		std::lock_guard<std::mutex> io(io_);
		std::string batch;
		bool last;
		{
			std::lock_guard<std::mutex> lock(queue_);
			batch.swap(pending_);
			last = closing_;
		}
		WriteBatch(batch);
		// Write refuses once closing, so this batch was the last.
		if (last) {
			if (onClose_) onClose_();
			return;
		}
	}
}

} // namespace sfxt
