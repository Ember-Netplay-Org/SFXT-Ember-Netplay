// The room client's desync check for SFxT (session/BattleVerifier.hxx; docs/design/EMBER_ROLLBACK_CORE.md section 4.9;
// SFV Ember's SfvVerification in SFxT's shape). This player's confirmed checkpoints (NetplayBattle::Checkpoints: every
// 30th GGPO state frame, hashed in the peers' scope and published only once GGPO confirmed it) go to the other player as
// BattleHashV2; each of the other player's hashes is compared once the checkpoint of its frame is confirmed here. The
// first mismatch is logged with both hashes, written down for the launcher to report (SfxtDesyncReporter), the player sees
// the desync notice and the fight ends (Battle::Fail). A lab build's forced desync (SFXT_DEV_DESYNC) changes this copy's
// hashes from its frame on, so both players' checks find the mismatch as they would a real one. A watcher
// (docs/design/EMBER_SPECTATE.md, "Verification by a watcher") sends nothing and compares the fighters' hashes too, as a
// diagnostic only: its first mismatch is logged, nothing is reported and the view goes on.
#include "ember/RoomBattle.hxx"
#include "ember/SfxtDesyncReporter.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/ConfirmedCheckpoint.hxx"
#include "session/BattleVerifier.hxx"
#include "session/sf4e__SessionClient.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>

namespace {

using sf4e::SessionProtocol::BattleHashV2;

class SfxtVerifier final : public sf4e::session::BattleVerifier {
public:
	// SFxT sends no legacy snapshot and reads none.
	void OnRemoteSnapshot(sf4e::SessionClient&, const sf4e::SessionProtocol::StateSnapshot&) override {}

	void Step(sf4e::SessionClient& client, std::map<int, BattleHashV2>& remote) override {
		const sfxt::battle::NetplayBattle* battle = sfxte::RoomBattles().Netplay();
		if (!battle || !battle->Session().Live()) return;
		Take(battle->Checkpoints());
		if (client.IsLocalPlayer()) Publish(client);
		Compare(*battle, client, remote);
	}

	void Reset() override {
		local_.clear();
		taken_ = 0;
		reported_ = false;
	}

private:
	// What ReconcileRemoteHashes reads of a local checkpoint.
	struct Local {
		int ggpoStateFrame;
		std::uint64_t overall;
		bool sent = false;
	};
	// Ten minutes of checkpoints is far more than the remote hashes can lag behind.
	static constexpr std::size_t kKept = 1200;
	// What a forced desync does to this copy's hashes.
	static constexpr std::uint64_t kForcedFlip = 0x5346784465737963ull;

	// The checkpoints confirmed since the last step. A battle's list starts again with each battle.
	void Take(std::span<const sfxt::netplay::Checkpoint> checkpoints) {
		if (checkpoints.size() < taken_ || (taken_ && !local_.count(checkpoints[taken_ - 1].frame))) Reset();
		const int forcedFrom = sfxte::RoomBattles().ForcedDesyncFrom();
		for (; taken_ < checkpoints.size(); ++taken_) {
			const sfxt::netplay::Checkpoint& c = checkpoints[taken_];
			const bool forced = forcedFrom >= 0 && c.frame >= forcedFrom;
			local_[c.frame] = Local{c.frame, forced ? c.hash ^ kForcedFlip : c.hash};
		}
		while (local_.size() > kKept) local_.erase(local_.begin());
	}

	void Publish(sf4e::SessionClient& client) {
		for (auto& [frame, local] : local_) {
			if (local.sent) continue;
			BattleHashV2 message;
			message.frameIdx = frame;
			message.overall = local.overall;
			message.fromPlayer = true;
			nlohmann::json json = message;
			if (client.Send(json, nullptr) != sf4e::session::SendResult::Queued) break; // the next step sends it
			local.sent = true;
		}
	}

	void Compare(const sfxt::battle::NetplayBattle& battle, const sf4e::SessionClient& client, std::map<int, BattleHashV2>& remote) {
		const bool watching = battle.Session().Watching();
		sf4e::statehash::ReconcileRemoteHashes(
			remote, battle.Session().LastConfirmedFrame(),
			[this](int frame) -> const Local* {
				const auto it = local_.find(frame);
				return it == local_.end() ? nullptr : &it->second;
			},
			[&, watching](const Local& local, const BattleHashV2& theirs) {
				// A watcher's hash is a diagnostic only.
				if (!theirs.fromPlayer || local.overall == theirs.overall || reported_) return;
				reported_ = true;
				if (watching) {
					sfxt::Log("desync: checkpoint %d is %016llx in this watcher's view and %016llx at a fighter; the view goes on",
					          local.ggpoStateFrame, static_cast<unsigned long long>(local.overall),
					          static_cast<unsigned long long>(theirs.overall));
					return;
				}
				sfxt::Log("desync: checkpoint %d is %016llx here and %016llx at the other player; the fight ends", local.ggpoStateFrame,
				          static_cast<unsigned long long>(local.overall), static_cast<unsigned long long>(theirs.overall));
				sfxte::ReportDesync(battle, client, local.ggpoStateFrame, local.overall, theirs.overall);
				sf4e::NetplayFacade::PushDesyncNotice(false);
				sfxte::RoomBattles().Fail();
			});
		// Remote hashes older than every kept checkpoint can no longer be compared.
		if (!local_.empty()) remote.erase(remote.begin(), remote.lower_bound(local_.begin()->first));
	}

	std::map<int, Local> local_;
	std::size_t taken_ = 0; // of the battle's checkpoints
	bool reported_ = false;
};

} // namespace

std::unique_ptr<sf4e::session::BattleVerifier> sf4e::session::MakeBattleVerifier() {
	return std::make_unique<SfxtVerifier>();
}
