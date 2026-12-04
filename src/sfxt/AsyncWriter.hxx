// A file or pipe written by a thread of its own (HITCH): the game thread only appends to a queue, so a disk that
// stalls (a log flush, a stream of frames) cannot hold a battle frame. The bytes go out in the order they were queued.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

namespace sfxt {

class AsyncWriter {
public:
	using Sink = std::function<bool(const char* data, size_t size)>; // false: the handle is broken, the rest is dropped

	// Writes through sink, keeping at most capBytes queued (past that a Write is refused). Its thread starts here and
	// ends after Close; it never waits on another thread, so the writer can be made under the loader lock.
	static std::shared_ptr<AsyncWriter> Start(Sink sink, size_t capBytes, std::function<void()> onClose = {});
	// A HANDLE (file or pipe) as the sink, closed by Close.
	static std::shared_ptr<AsyncWriter> ForHandle(void* handle, size_t capBytes);

	// False when the queue is full or the writer is closed or broken: the bytes are dropped.
	bool Write(std::string_view bytes);
	// Everything queued so far, written on the calling thread, in order with the writer's own work (before a crash or an
	// exit). wait false: only if the writer is not writing just now (a process going down: its thread may be gone). False
	// on the writer's own thread (a crash handler there: it holds the write) or when it gave up.
	bool Drain(bool wait = true);
	// After what is queued, the sink is closed (onClose) and the thread ends. Write does nothing after.
	void Close();

	size_t Dropped() const;
	~AsyncWriter() = default;

private:
	AsyncWriter(Sink sink, size_t capBytes, std::function<void()> onClose);
	void Run();
	// Writes a batch, the caller holding io_.
	void WriteBatch(const std::string& batch);

	Sink sink_;
	std::function<void()> onClose_;
	const size_t cap_;
	std::mutex io_; // held while a batch is written: keeps Drain's batches and the thread's in order
	mutable std::mutex queue_;
	std::condition_variable wake_;
	std::string pending_; // queued, not yet taken into a batch
	size_t dropped_ = 0;
	bool closing_ = false, broken_ = false;
	std::atomic<unsigned long> thread_{0}; // the writer's thread id, once it runs
};

} // namespace sfxt
