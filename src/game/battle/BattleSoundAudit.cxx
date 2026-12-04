#include "BattleSoundAudit.hxx"

#include <algorithm>

namespace sfxt::game {

void SoundAudit::Reset() {
	heard_.clear();
}

void SoundAudit::AfterSync(const net::SoundStubs& stubs, int frame, bool fight) {
	++syncs_;
	for (auto& entry : heard_) entry.second.seen = false;
	auto look = [&](const net::Sound& real, const char* state) {
		if (!real.handle) return;
		const auto [at, fresh] = heard_.try_emplace(real.handle, Heard{0, 0, syncs_, frame, fight, true, true});
		Heard& heard = at->second;
		heard.seen = true;
		if (fresh || heard.stub != real.stub || heard.stubFrame != real.frame) {
			log_.Detail("sound: real %08x follows stub %08x of frame %d (cat %d a %d b %d), started at %s %d", static_cast<unsigned>(real.handle),
			     static_cast<unsigned>(real.stub), real.frame, real.args.category, real.args.a, real.args.b, heard.startFight ? "frame" : "intro",
			     heard.startFrame);
			heard.stub = real.stub;
			heard.stubFrame = real.frame;
		}
		if (!heard.playing) return;
		// The player's own end, a stop and a steal all leave the handle without its player (the serial is cleared or new).
		if (game_.IsPlaying(real.args.actor, real.handle)) return;
		heard.playing = false;
		log_.Detail("sound: real %08x stopped playing after %d frames (%s)", static_cast<unsigned>(real.handle), syncs_ - heard.since, state);
	};
	for (const net::Sound& real : stubs.RealSounds()) look(real, "followed");
	for (const net::SoundStubs::PlayingOut& out : stubs.PlayingOutSounds())
		look(out.sound, out.why == net::SoundStubs::PlayingOut::Why::Released ? "playing out" : "parked");
	for (auto entry = heard_.begin(); entry != heard_.end();) {
		if (entry->second.seen) {
			++entry;
			continue;
		}
		if (entry->second.playing)
			log_.Detail("sound: real %08x let go after %d frames", static_cast<unsigned>(entry->first), syncs_ - entry->second.since);
		entry = heard_.erase(entry);
	}
}

void SoundAudit::NativePlayed(const net::SoundArgs& args, std::uint32_t handle) {
	native_.push_back({args, handle, nativeFrames_});
}

void SoundAudit::NativeFrame() {
	++nativeFrames_;
	const auto ended = std::remove_if(native_.begin(), native_.end(), [&](const NativeSound& sound) {
		if (game_.IsPlaying(sound.args.actor, sound.handle)) return false;
		log_.Detail("sound: native %08x (cat %d a %d b %d) stopped playing after %d frames of %u ms", static_cast<unsigned>(sound.handle),
		     sound.args.category, sound.args.a, sound.args.b, nativeFrames_ - sound.since, static_cast<unsigned>(game_.CueLengthMs(sound.args.a, sound.args.b)));
		return true;
	});
	native_.erase(ended, native_.end());
}

void SoundAudit::ActorGone(void* actor) {
	native_.erase(std::remove_if(native_.begin(), native_.end(), [&](const NativeSound& sound) { return sound.args.actor == actor; }), native_.end());
}

} // namespace sfxt::game
