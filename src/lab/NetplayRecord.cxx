#include "lab/NetplayRecord.hxx"

#include <cstdio>
#include <utility>
#include <vector>

#include "battle/GameBattle.hxx"
#include "lab/FrameRecord.hxx"

namespace sfxt::lab {

namespace {

class NetplayRecord final : public battle::SaveWatch {
public:
	NetplayRecord(battle::GameBattle& game, std::filesystem::path dataDir, int detail, std::vector<std::pair<int, int>> dumps,
	              netplay::LogSink log)
		: record_(game, std::move(dataDir), detail, std::move(dumps), std::move(log)) {}

	void Begin(unsigned battle, const netplay::Seat& seat) override {
		char header[96];
		std::snprintf(header, sizeof header, "netplay session %u, this copy %s", battle, netplay::Label(seat).c_str());
		record_.Begin(battle, header);
	}
	void Fed(const netplay::FrameInputs& inputs) override { record_.Fed(inputs); }
	void Saved(int slot, int frame) override { record_.Saved(slot, frame); }
	void End() override { record_.End(); }

private:
	FrameRecord record_;
};

} // namespace

std::unique_ptr<battle::SaveWatch> MakeNetplayRecord(battle::GameBattle& game, int detail, std::vector<std::pair<int, int>> dumps,
                                                     std::filesystem::path dataDir, netplay::LogSink log) {
	if (!detail) return nullptr;
	return std::make_unique<NetplayRecord>(game, std::move(dataDir), detail, std::move(dumps), std::move(log));
}

} // namespace sfxt::lab
