// The offline ordinals (package COMPAT, XLIVE_API §10b, BUILD_PLAN D23): what the compat stub sfxt_xlive_compat.dll
// answered until Ember's xlive.dll answered them itself. ApiProfile.cxx has the ones that hold the player's data
// (protected buffers, protected data, profile settings), ApiOffline.cxx the LIVE services and the guide, which all say
// "not available".
//
// The answers are the stub's, return value and writes, because every test run until COMPAT was made with them, except
// where the stub was wrong in a way the game cannot rely on (each is named where it is answered, and §10b lists them):
// its stack cleanup (5376), its unchecked copies, and its bogus sizes. Evidence: the stub's exports disassembled (return
// values and writes only), and every call site in the Community build (Hex-Rays on fix11.i64, C addresses).
#pragma once

#include "XliveTypes.hxx"

namespace xlive::offline {

// The context XLiveCreateProtectedDataContext and XLiveUnprotectData hand out: one fixed value, as the stub's. The game
// only passes it back to 5034, 5037 and 5038, which need no state.
inline HANDLE ProtectedDataContext() { return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(1)); }

// XHVCreateEngine's answer: no voice engine (the stub's -1; the voice code checks the engine pointer before every use).
constexpr HRESULT kNoVoiceEngine = static_cast<HRESULT>(0xFFFFFFFF);
// ERROR_NOT_LOGGED_ON: the stub's answer to the friends query (the callers start from "not friends").
constexpr DWORD kErrorNotLoggedOn = ERROR_NOT_LOGGED_ON;   // 1245 (0x4DD)

// The setting XUserReadProfileSettings answers per id: source XSOURCE_DEFAULT, the user's index, the id, and a zero of
// the id's type (bits 28..31). The region (0x10040005, int32) reads as 0, as under the stub and under XLLN.
constexpr DWORD kSourceDefault = 1;   // XSOURCE_DEFAULT
constexpr BYTE SettingType(DWORD settingId) { return static_cast<BYTE>((settingId >> 28) & 0xF); }

// One line in xlive.log the first time `key` is logged (a later call adds nothing: some are called every frame, 5278
// among them). The key is the ordinal; an ordinal with two answers worth a line each uses its negative for the second.
void LogFirst(int key, _Printf_format_string_ const char* format, ...);

} // namespace xlive::offline
