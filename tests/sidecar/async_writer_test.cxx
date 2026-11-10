// HITCH: the writer thread under the sidecar's log, its state dumps and the bridge's stdin (AsyncWriter.cxx). A
// caller never waits on the sink; the bytes and the jobs come out in the order they were queued, whichever thread
// writes them.
#include "AsyncWriter.hxx"
#include "test_support.hxx"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <future>
#include <mutex>
#include <string>
#include <thread>

using namespace sfxt;
using Clock = std::chrono::steady_clock;

namespace {

// A sink into a string; it can be held (stuck, as a disk or a pipe nobody reads) until released.
struct Collector {
	std::mutex lock;
	std::condition_variable changed;
	std::string text;
	bool held = false;
	bool closed = false;

	AsyncWriter::Sink Sink() {
		return [this](const char* data, size_t size) {
			std::unique_lock<std::mutex> hold(lock);
			changed.wait(hold, [this] { return !held; });
			text.append(data, size);
			changed.notify_all();
			return true;
		};
	}
	std::function<void()> OnClose() {
		return [this] {
			std::lock_guard<std::mutex> hold(lock);
			closed = true;
			changed.notify_all();
		};
	}
	void Hold(bool on) {
		std::lock_guard<std::mutex> hold(lock);
		held = on;
		changed.notify_all();
	}
	bool WaitClosed() {
		std::unique_lock<std::mutex> hold(lock);
		return changed.wait_for(hold, std::chrono::seconds(10), [this] { return closed; });
	}
	std::string Text() {
		std::lock_guard<std::mutex> hold(lock);
		return text;
	}
};

void BytesAndJobsInOrder() {
	Collector c;
	auto writer = AsyncWriter::Start(c.Sink(), 1 << 20, c.OnClose());
	CHECK(writer);
	CHECK(writer->Write("a"));
	writer->Post([&] { c.text += "J"; }); // on the writer's thread, after "a" (the sink's lock is free between items)
	CHECK(writer->Write("b"));
	CHECK(writer->Write("c"));
	writer->Close();
	CHECK(!writer->Write("late")); // closed: refused
	CHECK(c.WaitClosed());
	CHECK_EQ(c.Text(), std::string("aJbc"));
}

void AStuckSinkHoldsNoCaller() {
	Collector c;
	c.Hold(true);
	auto writer = AsyncWriter::Start(c.Sink(), 64, c.OnClose());
	const auto start = Clock::now();
	CHECK(writer->Write("first line\n"));
	CHECK(writer->Write("second line\n"));
	const auto took = Clock::now() - start;
	CHECK(took < std::chrono::milliseconds(50)); // the sink is stuck; the caller is not
	// Full: past the cap a line is refused and counted, never waited for.
	bool refused = false;
	for (int i = 0; i < 10 && !refused; ++i) refused = !writer->Write("0123456789abcdef");
	CHECK(refused);
	CHECK(writer->Dropped() > 0);
	c.Hold(false);
	writer->Close();
	CHECK(c.WaitClosed());
	CHECK_EQ(c.Text().rfind("first line\nsecond line\n", 0), size_t{0});
}

void ABrokenSinkDropsTheRest() {
	std::atomic<int> calls{0};
	std::promise<void> closed;
	auto writer = AsyncWriter::Start([&](const char*, size_t) { return ++calls, false; }, 1 << 20, [&] { closed.set_value(); });
	CHECK(writer->Write("lost"));
	for (int i = 0; i < 200 && writer->Dropped() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
	CHECK_EQ(writer->Dropped(), size_t{4});
	CHECK(!writer->Write("after")); // broken: refused from now on
	writer->Close();
	CHECK(closed.get_future().wait_for(std::chrono::seconds(10)) == std::future_status::ready);
	CHECK_EQ(calls.load(), 1);
}

// Drain on the caller's thread and the writer's own thread take turns; the file still reads in order.
void DrainKeepsTheOrder() {
	Collector c;
	auto writer = AsyncWriter::Start(c.Sink(), 1 << 20, c.OnClose());
	std::string expected;
	for (int i = 0; i < 2000; ++i) {
		const std::string line = std::to_string(i) + "\n";
		expected += line;
		CHECK(writer->Write(line));
		if (i % 7 == 0) CHECK(writer->Drain(true));
		if (i % 11 == 0) writer->Drain(true, false); // may give up, never blocks
	}
	CHECK(writer->Drain(true));
	CHECK_EQ(c.Text(), expected); // all of it written by now, on one thread or the other
	writer->Close();
	CHECK(c.WaitClosed());
	CHECK_EQ(c.Text(), expected);
}

// Without jobs, Drain writes the bytes and leaves each job to the writer's thread: run once, after its bytes.
void DrainWithoutJobsLeavesThemQueued() {
	Collector c;
	c.Hold(true); // the thread cannot write: Drain below finds the items still queued, or the thread holds the first
	auto writer = AsyncWriter::Start(c.Sink(), 1 << 20, c.OnClose());
	std::atomic<int> ran{0};
	std::atomic<DWORD> ranOn{0};
	CHECK(writer->Write("x"));
	writer->Post([&] { ++ran, ranOn = GetCurrentThreadId(); });
	CHECK(writer->Write("y"));
	c.Hold(false);
	writer->Drain(false);
	writer->Close();
	CHECK(c.WaitClosed());
	CHECK_EQ(ran.load(), 1);
	CHECK(ranOn.load() != GetCurrentThreadId());
	CHECK_EQ(c.Text(), std::string("xy"));
}

// A crash handler on the writer's own thread (it holds the batch lock there) gets false, not a deadlock.
void DrainOnTheWritersThreadGivesUp() {
	Collector c;
	auto writer = AsyncWriter::Start(c.Sink(), 1 << 20, c.OnClose());
	std::promise<bool> drained;
	writer->Post([&] { drained.set_value(writer->Drain(true)); });
	auto result = drained.get_future();
	CHECK(result.wait_for(std::chrono::seconds(10)) == std::future_status::ready);
	CHECK(!result.get());
	writer->Close();
	CHECK(c.WaitClosed());
}

void AFileThroughItsHandle() {
	char dir[MAX_PATH], path[MAX_PATH];
	CHECK(GetTempPathA(MAX_PATH, dir));
	CHECK(GetTempFileNameA(dir, "sfx", 0, path));
	const HANDLE file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	CHECK(file != INVALID_HANDLE_VALUE);
	auto writer = AsyncWriter::ForHandle(file, 1 << 20);
	CHECK(writer);
	CHECK(writer->Write("one\r\n"));
	CHECK(writer->Write("two\r\n"));
	CHECK(writer->Drain(false)); // written by now, readable while the writer still has it open
	std::string read;
	if (FILE* f = std::fopen(path, "rb")) {
		char buffer[64];
		read.assign(buffer, std::fread(buffer, 1, sizeof buffer, f));
		std::fclose(f);
	}
	CHECK_EQ(read, std::string("one\r\ntwo\r\n"));
	writer->Close();
	writer.reset();
	// Closed by the writer's thread: the file can then be deleted (it is shared for delete only once nobody has it).
	bool deleted = false;
	for (int i = 0; i < 400 && !(deleted = DeleteFileA(path) != 0); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
	CHECK(deleted);
}

} // namespace

int main() {
	BytesAndJobsInOrder();
	AStuckSinkHoldsNoCaller();
	ABrokenSinkDropsTheRest();
	DrainKeepsTheOrder();
	DrainWithoutJobsLeavesThemQueued();
	DrainOnTheWritersThreadGivesUp();
	AFileThroughItsHandle();
	std::puts("SfxtAsyncWriter: ok");
	return 0;
}
