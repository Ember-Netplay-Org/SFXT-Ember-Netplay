// The room client's desync check for SFxT (session/BattleVerifier.hxx; docs/design/EMBER_ROLLBACK_CORE.md section 4.9;
// SFV Ember's SfvVerification in SFxT's shape). This player's confirmed checkpoints (NetplayBattle::Checkpoints: every
// 30th GGPO state frame, hashed in the peers' scope and published only once GGPO confirmed it) go to the other players as
// BattleHashV2, with their part sums (NetplayBattle::RecentParts, netplay/CheckpointParts.hxx); each other player's
// hashes are compared on their own (the room client keeps each sender's apart at a table of pairs) once the checkpoint of
// their frame is confirmed here. The first mismatch is logged with both hashes, and the report names the parts whose sums
// differ and carries this copy's hashed bytes of them (SfxtDesyncReporter; NetplayBattle::CheckpointImagesKept); what
// else it comes to is verification::MismatchOf (SfxtVerification.hxx): a fighter sees
// the desync notice and the fight ends (Battle::Fail); a watcher (docs/design/EMBER_SPECTATE.md, "Verification by a
// watcher"), which sends nothing and compares the fighters' hashes too, reports it as a watcher's and its view goes on. A
// lab build's forced desync (ForcedDesync.hxx) changes this copy's hashes, and a named part's sum and reported bytes with
// them, from its frame on, so both players' checks find the mismatch as they would a real one.
#include "ember/SfxtVerification.hxx"
#include "ember/ForcedDesync.hxx"

#include "ember/RoomBattle.hxx"
#include "ember/SfxtDesyncReporter.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/ConfirmedCheckpoint.hxx"
#include "session/BattleVerifier.hxx"
#include "session/sf4e__SessionClient.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"

#include <nlohmann/json.hpp>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using sf4e::SessionProtocol::BattleHashV2;

// A lab build's forced desync: this copy's checkpoint hashes from `from` on, and with a part named, that part's sum and
// its reported bytes too (found by its name in the battle's part list; a name the list lacks changes the hashes alone):
// the first hashed byte of each of the part's entries is flipped, so the other player's report pairs with this one on
// exactly those bytes (tools/desyncpair.py).
struct ForcedDesync {
	int from;
	std::string part;
	std::uint64_t HashOf(const sfxt::netplay::Checkpoint& checkpoint) const {
		static constexpr std::uint64_t kFlip = 0x5346784465737963ull;
		return checkpoint.frame >= from ? checkpoint.hash ^ kFlip : checkpoint.hash;
	}
	void Change(const sfxt::battle::NetplayBattle& battle, int frame, sfxt::netplay::PartSums& parts) const {
		if (frame < from || part.empty()) return;
		for (std::size_t i = 0; i < parts.count; ++i) {
			if (battle.CheckpointPartName(i) == part) parts.sums[i] ^= 0x44657379u;
		}
	}
	// `image`'s parts of the named part get their bytes from `changed`, which it fills (empty before: its room is taken
	// once, so the spans stay valid) and which must outlive them.
	void Change(const sfxt::battle::NetplayBattle& battle, int frame, std::vector<sfxt::battle::ImagePart>& image,
	            std::vector<std::uint8_t>& changed) const {
		if (frame < from || part.empty()) return;
		const auto named = [&](const sfxt::battle::ImagePart& p) { return !p.bytes.empty() && battle.CheckpointPartName(p.part) == part; };
		std::size_t size = 0;
		for (const sfxt::battle::ImagePart& p : image) size += named(p) ? p.bytes.size() : 0;
		assert(changed.empty());
		changed.reserve(size); // the spans below point into it: no reallocation after this
		for (sfxt::battle::ImagePart& p : image) {
			if (!named(p)) continue;
			const std::size_t at = changed.size();
			changed.insert(changed.end(), p.bytes.begin(), p.bytes.end());
			changed[at] ^= 0xFF;
			p.bytes = std::span<const std::uint8_t>(changed).subspan(at, p.bytes.size());
		}
	}
};
// Set once by a lab build's composition root (verification::ForceDesyncFrom), before the check is made.
std::optional<ForcedDesync> s_forced;

class SfxtVerifier final : public sf4e::session::BattleVerifier {
public:
	SfxtVerifier() : forced_(s_forced) {}

	// SFxT sends no legacy snapshot and reads none.
	void OnRemoteSnapshot(sf4e::SessionClient&, const sf4e::SessionProtocol::StateSnapshot&) override {}

	void Step(sf4e::SessionClient& client, std::map<int, BattleHashV2>& remote) override {
		const sfxt::battle::NetplayBattle* battle = sfxte::RoomBattles().Netplay();
		if (!battle || !battle->Session().Live()) return;
		Take(battle->Checkpoints());
		if (client.IsLocalPlayer()) Publish(*battle, client);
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

	// The checkpoints confirmed since the last step. A battle's list starts again with each battle.
	void Take(std::span<const sfxt::netplay::Checkpoint> checkpoints) {
		if (checkpoints.size() < taken_ || (taken_ && !local_.count(checkpoints[taken_ - 1].frame))) Reset();
		for (; taken_ < checkpoints.size(); ++taken_) {
			const sfxt::netplay::Checkpoint& c = checkpoints[taken_];
			local_[c.frame] = Local{c.frame, forced_ ? forced_->HashOf(c) : c.hash};
		}
		while (local_.size() > kKept) local_.erase(local_.begin());
	}

	// This copy's part sums of a recent checkpoint as it sends and compares them, or none once they are no longer kept.
	std::optional<sfxt::netplay::PartSums> PartsOf(const sfxt::battle::NetplayBattle& battle, int frame) const {
		const sfxt::netplay::PartSums* kept = battle.RecentParts(frame);
		if (!kept) return std::nullopt;
		sfxt::netplay::PartSums parts = *kept;
		if (forced_) forced_->Change(battle, frame, parts);
		return parts;
	}

	void Publish(const sfxt::battle::NetplayBattle& battle, sf4e::SessionClient& client) {
		for (auto& [frame, local] : local_) {
			if (local.sent) continue;
			BattleHashV2 message;
			message.frameIdx = frame;
			message.overall = local.overall;
			message.fromPlayer = true;
			if (const std::optional<sfxt::netplay::PartSums> parts = PartsOf(battle, frame))
				message.parts.assign(parts->All().begin(), parts->All().end());
			nlohmann::json json = message;
			if (client.Send(json, nullptr) != sf4e::session::SendResult::Queued) break; // the next step sends it
			local.sent = true;
		}
	}

	void Compare(const sfxt::battle::NetplayBattle& battle, const sf4e::SessionClient& client, std::map<int, BattleHashV2>& remote) {
		const sfxte::verification::Mismatch outcome = sfxte::verification::MismatchOf(battle.Session().Watching(), forced_.has_value());
		sf4e::statehash::ReconcileRemoteHashes(
			remote, battle.Session().LastConfirmedFrame(),
			[this](int frame) -> const Local* {
				const auto it = local_.find(frame);
				return it == local_.end() ? nullptr : &it->second;
			},
			[&](const Local& local, const BattleHashV2& theirs) {
				// A watcher's hash is a diagnostic only.
				if (!theirs.fromPlayer || local.overall == theirs.overall || reported_) return;
				reported_ = true;
				if (outcome.endsFight)
					sfxt::Log("desync: checkpoint %d is %016llx here and %016llx at the other player; the fight ends", local.ggpoStateFrame,
					          static_cast<unsigned long long>(local.overall), static_cast<unsigned long long>(theirs.overall));
				else
					sfxt::Log("desync: checkpoint %d is %016llx in this watcher's view and %016llx at a fighter; the view goes on",
					          local.ggpoStateFrame, static_cast<unsigned long long>(local.overall),
					          static_cast<unsigned long long>(theirs.overall));
				const auto& launched = sfxte::RoomBattles().Launched();
				const std::optional<sfxt::netplay::PartSums> parts = PartsOf(battle, local.ggpoStateFrame);
				{ // the image's spans point into the battle's checkpoint saves, which Fail may give back
					std::vector<std::uint8_t> changed; // a forced desync's bytes, which `image` may point into
					std::vector<sfxt::battle::ImagePart> image = battle.CheckpointImagesKept().Parts(local.ggpoStateFrame);
					if (forced_) forced_->Change(battle, local.ggpoStateFrame, image, changed);
					sfxte::ReportDesync({battle, client, launched ? &*launched : nullptr, outcome.seen},
					                    {local.ggpoStateFrame, local.overall, theirs.overall, parts ? &*parts : nullptr, theirs.parts, image});
				}
				if (!outcome.endsFight) return;
				sf4e::NetplayFacade::PushDesyncNotice(false);
				sfxte::RoomBattles().Fail();
			});
		// Remote hashes older than every kept checkpoint can no longer be compared.
		if (!local_.empty()) remote.erase(remote.begin(), remote.lower_bound(local_.begin()->first));
	}

	const std::optional<ForcedDesync> forced_;
	std::map<int, Local> local_;
	std::size_t taken_ = 0; // of the battle's checkpoints
	bool reported_ = false;
};

} // namespace

void sfxte::verification::ForceDesyncFrom(int from, std::string part) {
	s_forced = ForcedDesync{from, std::move(part)};
}

std::unique_ptr<sf4e::session::BattleVerifier> sf4e::session::MakeBattleVerifier() {
	return std::make_unique<SfxtVerifier>();
}
