// A file or pipe written by a thread of its own (HITCH): the game thread only appends to a queue, so a disk that
// stalls (a log flush, a state dump) or a bridge that stops reading its stdin cannot hold a battle frame. The bytes
// and the jobs go out in the order they were queued.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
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
	// job runs on the writer's thread once everything queued before it is written.
	void Post(std::function<void()> job);
	// Everything queued so far, written on the calling thread, in order with the writer's own work. jobs: their jobs
	// run here too; otherwise they stay queued for the writer's thread (a crash handler only wants the bytes on disk).
	// wait false: only if the writer is not writing just now (a process going down: its thread may be gone).
	bool Drain(bool jobs, bool wait = true);
	// After what is queued, the sink is closed (onClose) and the thread ends. Write and Post do nothing after.
	void Close();

	size_t Dropped() const;
	~AsyncWriter() = default;

private:
	struct Item {
		std::string bytes;
		std::function<void()> job; // after the bytes
	};
	AsyncWriter(Sink sink, size_t capBytes, std::function<void()> onClose);
	void Run();
	// Writes a batch, the caller holding io_; the jobs it does not run are handed back.
	std::deque<Item> Write(std::deque<Item>& batch, bool jobs);

	Sink sink_;
	std::function<void()> onClose_;
	const size_t cap_;
	std::mutex io_; // held while a batch is written: keeps Drain's batches and the thread's in order
	mutable std::mutex queue_;
	std::condition_variable wake_;
	std::deque<Item> items_;
	size_t queued_ = 0, dropped_ = 0;
	bool closing_ = false, broken_ = false;
	std::atomic<unsigned long> thread_{0}; // the writer's thread id, once it runs
};

} // namespace sfxt
