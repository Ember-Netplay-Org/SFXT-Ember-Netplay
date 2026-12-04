// A thread that runs the game thread's jobs (JobThread.hxx).
#include "ember/JobThread.hxx"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace sfxte {

// The jobs waiting and the results finished: the thread's and the game thread's meeting place.
struct JobThread::Work {
	std::mutex mutex;
	std::condition_variable wake;
	std::deque<Job> jobs;
	std::vector<Apply> applies;

	void Run()
	{
		for (;;) {
			Job job;
			{
				std::unique_lock<std::mutex> lock(mutex);
				wake.wait(lock, [this] { return !jobs.empty(); });
				job = std::move(jobs.front());
				jobs.pop_front();
			}
			Apply apply = job();
			std::lock_guard<std::mutex> lock(mutex);
			applies.push_back(std::move(apply));
		}
	}
};

JobThread::JobThread() : work_(std::make_shared<Work>()) {}

JobThread::~JobThread() = default;

bool JobThread::Start()
{
	if (started_) return true;
	try {
		std::thread([work = work_] { work->Run(); }).detach();
	} catch (const std::system_error&) {
		return false;
	}
	started_ = true;
	return true;
}

bool JobThread::Idle() const
{
	return pending_ == 0;
}

void JobThread::Submit(Job job)
{
	++pending_;
	{
		std::lock_guard<std::mutex> lock(work_->mutex);
		work_->jobs.push_back(std::move(job));
	}
	work_->wake.notify_one();
}

std::chrono::steady_clock::duration JobThread::Pump(std::optional<std::chrono::steady_clock::duration> budget)
{
	{
		std::lock_guard<std::mutex> lock(work_->mutex);
		for (Apply& apply : work_->applies) ready_.push_back(std::move(apply));
		work_->applies.clear();
	}
	const auto start = std::chrono::steady_clock::now();
	for (bool first = true; !ready_.empty() && (first || !budget || std::chrono::steady_clock::now() - start < *budget); first = false) {
		Apply apply = std::move(ready_.front());
		ready_.pop_front();
		--pending_;
		if (apply) apply();
	}
	return std::chrono::steady_clock::now() - start;
}

} // namespace sfxte
