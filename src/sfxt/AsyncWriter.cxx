#include "AsyncWriter.hxx"

#include <windows.h>

#include <iterator>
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
		if (closing_ || broken_ || queued_ + bytes.size() > cap_) {
			dropped_ += bytes.size();
			return false;
		}
		if (items_.empty() || items_.back().job) items_.emplace_back();
		items_.back().bytes.append(bytes.data(), bytes.size());
		queued_ += bytes.size();
	}
	wake_.notify_one();
	return true;
}

void AsyncWriter::Post(std::function<void()> job) {
	{
		std::lock_guard<std::mutex> lock(queue_);
		if (closing_) return;
		if (items_.empty() || items_.back().job) items_.emplace_back();
		items_.back().job = std::move(job);
	}
	wake_.notify_one();
}

std::deque<AsyncWriter::Item> AsyncWriter::Write(std::deque<Item>& batch, bool jobs) {
	std::deque<Item> left;
	for (Item& item : batch) {
		bool broken;
		{
			std::lock_guard<std::mutex> lock(queue_);
			queued_ -= item.bytes.size();
			broken = broken_;
		}
		if (!item.bytes.empty()) {
			if (broken || !sink_(item.bytes.data(), item.bytes.size())) {
				std::lock_guard<std::mutex> lock(queue_);
				broken_ = true;
				dropped_ += item.bytes.size();
			}
		}
		if (!item.job) continue;
		if (jobs) item.job();
		else left.push_back({{}, std::move(item.job)});
	}
	return left;
}

bool AsyncWriter::Drain(bool jobs, bool wait) {
	if (GetCurrentThreadId() == thread_) return false; // the writer's own thread, in a crash handler: it holds io_
	std::unique_lock<std::mutex> io(io_, std::defer_lock);
	if (wait) io.lock();
	else if (!io.try_lock()) return false;
	std::deque<Item> batch;
	{
		std::unique_lock<std::mutex> lock(queue_, std::defer_lock);
		if (wait) lock.lock();
		else if (!lock.try_lock()) return false;
		batch.swap(items_);
	}
	std::deque<Item> left = Write(batch, jobs);
	if (left.empty()) return true;
	{
		std::lock_guard<std::mutex> lock(queue_);
		items_.insert(items_.begin(), std::make_move_iterator(left.begin()), std::make_move_iterator(left.end()));
	}
	wake_.notify_one();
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
			wake_.wait(lock, [this] { return !items_.empty() || closing_; });
		}
		// The batch is taken under io_, as Drain takes its own, so the two never write out of order.
		std::lock_guard<std::mutex> io(io_);
		std::deque<Item> batch;
		bool last;
		{
			std::lock_guard<std::mutex> lock(queue_);
			batch.swap(items_);
			last = closing_;
		}
		Write(batch, true);
		// Write and Post refuse once closing, so this batch was the last.
		if (last) {
			if (onClose_) onClose_();
			return;
		}
	}
}

} // namespace sfxt
