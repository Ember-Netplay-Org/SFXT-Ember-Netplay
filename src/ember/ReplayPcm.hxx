#pragma once

#include "platform/VideoLinkProtocol.hxx"

namespace sfxte::video {

// Atom's plane order is FL FR FC LFE SL SR, not SF4's. The game's stereo
// matrix mixes centre and surrounds at -3 dB and omits LFE.
inline bool WriteMix(sf4e::platform::videolink::MixerStream& stream, const float* const* planes, unsigned frames)
{
	return stream.Write(frames, [planes](unsigned i, float* stereo) {
		stereo[0] = planes[0][i] + (planes[2][i] + planes[4][i]) * 0.70710677f;
		stereo[1] = planes[1][i] + (planes[2][i] + planes[5][i]) * 0.70710677f;
	});
}

} // namespace sfxte::video
