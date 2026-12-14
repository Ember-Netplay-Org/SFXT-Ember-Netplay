#pragma once

// One recorder on the game thread. A separate export rotates at a native
// Restart. A combined export keeps one private clip per recording and
// publishes only when the whole ordered batch has been remuxed.
#include "common/ReplayExport.hxx"
#include "common/ReplayRequest.hxx"
#include "ember/JobThread.hxx"
#include "ember/ReplayVideo.hxx"

#include <windows.h>
#include <objbase.h>
#include <filesystem>
#include <string>
#include <vector>

namespace sfxte {

class ReplayRender {
	using Path = std::filesystem::path;
	using Stage = sf4e::replay::ExportStage;
	enum class Phase { Idle, Armed, Recording, Rotate, Close, Discard, Combine, Saved };
public:
	~ReplayRender() { ResetBatch(); }

	void Begin(const Path& source, const Path& folder, sf4e::replay::Batch batch, std::size_t games)
	{
		phase_ = Phase::Idle;
		output_.clear();
		base_ = folder / source.stem();
		game_ = 1;
		games_ = games;
		if (!batch.id || !batch.index) ResetBatch();
		if (folder.empty() || !games) return;
		if (batch.id) {
			if (batch.index >= batch.count) return ResetBatch();
			if (!batch.index) {
				GUID id{};
				wchar_t name[40]{};
				if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, 40)) return;
				std::error_code error;
				const auto dir = folder / (std::wstring(L".sfxte-export-") + name);
				if (!std::filesystem::create_directory(dir, error)) return;
				dir_ = dir;
				playlist_ = video::PlaylistFile(base_);
				batch_ = batch;
			}
			if (batch.id != batch_.id || batch.count != batch_.count || batch.index != clips_.size())
				return ResetBatch();
		}
		phase_ = Phase::Armed;
	}

	void Tick(bool running, bool ended, std::size_t game)
	{
		switch (phase_) {
		case Phase::Armed:
			if (ended) return Finish(false);
			if (running) StartSegment();
			return;
		case Phase::Recording:
			if (video::Failed()) return Cancel();
			if (ended) return Close(game_ != games_ ? Phase::Discard : Phase::Close);
			if (game != game_) {
				if (game != game_ + 1 || game > games_) return Cancel();
				game_ = game;
				if (!batch_.id) Close(Phase::Rotate);
			}
			return;
		case Phase::Rotate:
		case Phase::Close:
		case Phase::Discard: {
			const auto result = video::Poll();
			if (result == video::Result::Pending) return;
			if (result != video::Result::Done || phase_ == Phase::Discard) return Finish(false);
			if (phase_ == Phase::Rotate) return StartSegment();
			if (!batch_.id) return Finish(true);
			if (clips_.size() < batch_.count) {
				phase_ = Phase::Saved; // Advances the queue, but no public file until the last clip.
				output_.clear();
				return;
			}
			if (!worker_.Start()) return Finish(false);
			phase_ = Phase::Combine;
			output_ = playlist_;
			worker_.Submit([this, clips = clips_, output = output_]() -> JobThread::Apply {
				const bool ok = video::Combine(clips, output);
				return [this, ok] { Finish(ok); };
			});
			return;
		}
		case Phase::Combine: worker_.Pump(); return;
		case Phase::Idle:
		case Phase::Saved: return;
		}
	}

	void Cancel()
	{
		if (phase_ == Phase::Armed) Finish(false);
		else if (Recording()) Close(Phase::Discard);
		else if (phase_ == Phase::Rotate) phase_ = Phase::Discard; // keep the closing file, do not start the next
	}

	void ResetBatch()
	{
		std::error_code error;
		for (const auto& clip : clips_) std::filesystem::remove(clip, error);
		if (!dir_.empty()) std::filesystem::remove(dir_, error);
		clips_.clear();
		dir_.clear();
		batch_ = {};
	}

	std::uint64_t BatchId() const { return batch_.id; }
	bool Hold() const { return phase_ == Phase::Rotate; }
	bool Recording() const { return phase_ == Phase::Recording; }
	bool Busy() const { return phase_ != Phase::Idle && !Saved(); }
	bool Saved() const { return phase_ == Phase::Saved; }
	const Path& Output() const { return output_; }
	Stage StageOf() const
	{
		if (!Busy()) return Stage::None;
		if (phase_ == Phase::Armed || phase_ == Phase::Rotate) return Stage::Starting;
		if (Recording()) return Stage::Recording;
		return phase_ == Phase::Discard ? Stage::Cancelling : Stage::Finishing;
	}

private:
	void StartSegment()
	{
		if (batch_.id) {
			output_ = dir_ / (std::to_wstring(clips_.size()) + L".mp4");
			clips_.push_back(output_);
		} else {
			output_ = video::GameFile(base_, games_ > 1 ? game_ : 0);
		}
		if (!video::Start(output_)) return Finish(false);
		phase_ = Phase::Recording;
	}

	void Close(Phase next)
	{
		video::Stop(next == Phase::Discard);
		phase_ = next;
	}

	void Finish(bool saved)
	{
		// VideoLink alone owns partial files. Never delete a previous export.
		ResetBatch();
		phase_ = saved ? Phase::Saved : Phase::Idle;
	}

	JobThread worker_;
	Phase phase_ = Phase::Idle;
	sf4e::replay::Batch batch_;
	std::size_t game_ = 1, games_ = 0;
	Path base_, output_, dir_, playlist_;
	std::vector<Path> clips_;
};

} // namespace sfxte
