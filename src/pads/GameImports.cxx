// The game's pad imports (GameImports.hxx).
#include "pads/GameImports.hxx"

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

// The game polls a connected slot every pad update (S 0x580F80); the layer's slot answers first.
DWORD WINAPI GetState(DWORD user, XINPUT_STATE* state)
{
	const auto original = reinterpret_cast<GetState_t>(s_getState.load());
	const DWORD result = layer::FillState(static_cast<int>(user), state) ? ERROR_SUCCESS : original(user, state);
	Record(static_cast<int>(user), result == ERROR_SUCCESS && state ? &state->Gamepad : nullptr);
	return result;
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
