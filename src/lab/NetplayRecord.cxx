#include "lab/NetplayRecord.hxx"

#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "battle/SessionGame.hxx"
#include "lab/FrameRecord.hxx"
#include "lab/LabOptions.hxx"

namespace sfxt::lab {

namespace {

class NetplayRecord final : public battle::SaveWatch {
public:
	NetplayRecord(battle::GameBattle& game, std::filesystem::path dataDir, int detail, std::vector<std::pair<int, int>> dumps,
	              netplay::LogSink log)
		: record_(game, std::move(dataDir), detail, std::move(dumps), std::move(log)) {}

	void Begin(unsigned battle, int localSide) override {
		char header[96];
		std::snprintf(header, sizeof header, "netplay session %u, this copy P%d", battle, localSide + 1);
		record_.Begin(battle, header);
	}
	void Fed(const netplay::FrameInputs& inputs) override { record_.Fed(inputs); }
	void Saved(int slot, int frame) override { record_.Saved(slot, frame); }
	void End() override { record_.End(); }

private:
	FrameRecord record_;
};

} // namespace

battle::SaveWatch* NetplayRecordFromSwitches(battle::GameBattle& game, std::filesystem::path dataDir, netplay::LogSink log,
                                             std::string* why) {
	int detail = 0;
	std::vector<std::pair<int, int>> dumps;
	if (!ReadFrameRecordSwitches([](const char* name) { return std::getenv(name); }, detail, dumps, why) || !detail) return nullptr;
	static NetplayRecord record(game, std::move(dataDir), detail, std::move(dumps), std::move(log));
	return &record;
}

} // namespace sfxt::lab
