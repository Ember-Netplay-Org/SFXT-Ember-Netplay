#pragma once

// A thread of its own that runs the jobs the game thread hands it, in order, so file reads, decodes and encodes never cost
// a frame: each job runs there and returns what the game thread then applies (Pump), where the index, the textures and
// the log lines are the game thread's own. The costume pictures' folder writer (SfxtLookCache) and the picture store's
// decoder (SfxtPictures) are one each.
//
// The thread lives as long as the process and is never waited on (the game's exit must not wait for a file): it holds
// the queue with the object, so the object may go first, and a job still queued then is dropped with the process.

#include <functional>
#include <memory>

namespace sfxte {

class JobThread {
public:
	// What a finished job leaves for the game thread; may be empty.
	using Apply = std::function<void()>;
	using Job = std::function<Apply()>;

	JobThread();
	~JobThread();
	JobThread(const JobThread&) = delete;
	JobThread& operator=(const JobThread&) = delete;

	// The thread, once; false when it cannot start (then nothing handed over ever runs).
	bool Start();
	// Every job handed over has been applied.
	bool Idle() const;
	void Submit(Job job);
	// The finished jobs' results, applied here, in the order the jobs ran. Game thread.
	void Pump();

private:
	struct Work;
	std::shared_ptr<Work> work_; // the thread holds it too
	bool started_ = false;
	int pending_ = 0;
};

} // namespace sfxte
