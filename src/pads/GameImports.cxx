// The game's pad imports (GameImports.hxx).
#include "pads/GameImports.hxx"

#include "pads/EmptySlots.hxx"
#include "pads/PadRecord.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/XInputLayer.hxx"
#include "sf4e/sf4e__DirectInputFilter.hxx"
#include "sf4e/sf4e__ImportPatch.hxx"

#include <windows.h>

#include <xinput.h>

#include <atomic>
#include <string>

namespace sfxt::pads {

namespace {

namespace layer = sf4e::gamepads::xinput_layer;

using GetState_t = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
using SetState_t = DWORD(WINAPI*)(DWORD, XINPUT_VIBRATION*);
using GetCapabilities_t = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_CAPABILITIES*);

// xinput1_3's exports as SFTK.exe imports them, by ordinal.
constexpr const char* kXInput = "XINPUT1_3.dll";
constexpr WORD kGetState = 2, kSetState = 3, kGetCapabilities = 4;

std::atomic<void*> s_getState{nullptr};
std::atomic<void*> s_setState{nullptr};
std::atomic<void*> s_getCapabilities{nullptr};

EmptySlots s_emptySlots;

// The game polls a connected slot every pad update and an empty one every fourth (S 0x580950, 0x580F80). The layer's
// slot answers first; an empty slot answers "no pad" here while the watch thread asks XInput about it (EmptySlots).
DWORD WINAPI GetState(DWORD user, XINPUT_STATE* state)
{
	const int slot = static_cast<int>(user);
	DWORD result = ERROR_DEVICE_NOT_CONNECTED;
	if (layer::FillState(slot, state)) {
		result = ERROR_SUCCESS;
	} else if (!s_emptySlots.Empty(slot)) {
		result = reinterpret_cast<GetState_t>(s_getState.load())(user, state);
		if (s_emptySlots.Read(slot, result == ERROR_SUCCESS))
			Log("pads: XInput slot %d has no pad: the watch thread looks for one there from now on", slot);
	}
	Record(slot, result == ERROR_SUCCESS && state ? &state->Gamepad : nullptr);
	return result;
}

// The watch thread (EmptySlots): asks XInput, beneath the patch, about each empty slot every kProbeMs, for as long as the
// game runs. A slow answer is logged: it is the stall the game thread no longer takes.
DWORD WINAPI WatchEmptySlots(void*)
{
	const auto original = reinterpret_cast<GetState_t>(s_getState.load());
	for (;; Sleep(EmptySlots::kProbeMs)) {
		for (int slot = 0; slot < EmptySlots::kSlots; ++slot) {
			if (!s_emptySlots.Empty(slot)) continue;
			XINPUT_STATE state{};
			const ULONGLONG asked = GetTickCount64();
			const bool padIn = original(static_cast<DWORD>(slot), &state) == ERROR_SUCCESS;
			const ULONGLONG took = GetTickCount64() - asked;
			if (took > EmptySlots::kSlowProbeMs)
				Log("pads: XInput took %llu ms to look for a pad in empty slot %d (on the watch thread, not the game's)", took, slot);
			if (s_emptySlots.Probed(slot, padIn)) Log("pads: XInput slot %d has a pad: the game reads it again", slot);
		}
	}
}

// Starts the watch; without it the game asks XInput about its empty slots itself, as it would alone. CreateThread, not
// std::thread: this runs under the loader lock (DllMain), and nothing here waits for the thread to start.
void StartWatchingEmptySlots()
{
	const HANDLE thread = CreateThread(nullptr, 0, &WatchEmptySlots, nullptr, 0, nullptr);
	if (!thread) {
		Log("pads: the empty-slot watch could not start (Win32 %lu): the game looks for new XInput pads itself", GetLastError());
		return;
	}
	CloseHandle(thread);
	s_emptySlots.Watched();
}

// The game sets a connected slot's motors when its rumble changes; a slot the layer holds keeps them for the layer's
// thread, which turns its pad's motors.
DWORD WINAPI SetState(DWORD user, XINPUT_VIBRATION* vibration)
{
	if (vibration && layer::SetMotors(static_cast<int>(user), *vibration)) return ERROR_SUCCESS;
	return reinterpret_cast<SetState_t>(s_setState.load())(user, vibration);
}

// Asked when a slot comes or goes (S 0x581330): a slot the layer holds is a wired gamepad.
DWORD WINAPI GetCapabilities(DWORD user, DWORD flags, XINPUT_CAPABILITIES* capabilities)
{
	if (layer::FillCapabilities(static_cast<int>(user), capabilities)) return ERROR_SUCCESS;
	return reinterpret_cast<GetCapabilities_t>(s_getCapabilities.load())(user, flags, capabilities);
}

// The layer's pads, for the log: which DirectInput copies the game will not see.
std::string ServedPads()
{
	std::string names;
	for (const sf4e::gamepads::Pad& pad : layer::PublishedPads()) {
		if (pad.status != sf4e::gamepads::Status::Slotted) continue;
		names += (names.empty() ? "'" : ", '") + pad.identity.name + "'";
	}
	return names.empty() ? "none" : names;
}

// The game's input driver creates its DirectInput once, at its start, and enumerates its game controllers right after:
// the layer's pads must be placed by then for their copies to be left out.
HRESULT WINAPI CreateDirectInput(HINSTANCE instance, DWORD version, REFIID iid, void** out, IUnknown* outer)
{
	const ULONGLONG asked = GetTickCount64();
	layer::WaitUntilSettled();
	Log("pads: the game makes its DirectInput after %llu ms waiting for the controller layer (%s); copies left out: %s",
		GetTickCount64() - asked, layer::Describe(layer::CurrentLayerState()), ServedPads().c_str());
	return sf4e::DirectInputFilter::Create(instance, version, iid, out, outer);
}

} // namespace

bool PatchGameImports()
{
	const bool patched = sf4e::imports::PatchImports(GetModuleHandleW(nullptr),
		{{kXInput, kGetState, reinterpret_cast<void*>(&GetState), s_getState},
			{kXInput, kSetState, reinterpret_cast<void*>(&SetState), s_setState},
			{kXInput, kGetCapabilities, reinterpret_cast<void*>(&GetCapabilities), s_getCapabilities},
			{"DINPUT8.dll", "DirectInput8Create", reinterpret_cast<void*>(&CreateDirectInput), sf4e::DirectInputFilter::originalCreate}});
	Log(patched ? "pads: the game's XInput and DirectInput imports are patched"
	            : "pads: the game's XInput or DirectInput imports were not found: no controller layer, the game reads the pads itself");
	if (patched) StartWatchingEmptySlots();
	return patched;
}

bool PhysicalPadConnected(int slot)
{
	const auto original = reinterpret_cast<GetState_t>(s_getState.load());
	if (!original || slot < 0 || slot >= layer::kSlots) return false;
	XINPUT_STATE state{};
	return original(static_cast<DWORD>(slot), &state) == ERROR_SUCCESS;
}

} // namespace sfxt::pads
