#pragma once

// The clock of one dev room step (DevRoom, DevPublicRoom): how long the step has gone on, and a command sent at once and
// then again every so often, since a command sent while the runtime settles may be dropped. Restart begins the next step.

#include <windows.h>

#include <optional>

namespace sfxte {

class DevStepTimer {
public:
	DevStepTimer() { Restart(); }

	void Restart()
	{
		startedMs_ = GetTickCount64();
		sentMs_.reset();
	}

	// More than `seconds` since the step began.
	bool Late(unsigned seconds) const { return GetTickCount64() - startedMs_ > seconds * 1000ull; }

	// True at the step's first ask, then once `seconds` have passed since the last true.
	bool Every(unsigned seconds)
	{
		const ULONGLONG now = GetTickCount64();
		if (sentMs_ && now - *sentMs_ < seconds * 1000ull) return false;
		sentMs_ = now;
		return true;
	}

private:
	ULONGLONG startedMs_ = 0;
	std::optional<ULONGLONG> sentMs_;
};

} // namespace sfxte
