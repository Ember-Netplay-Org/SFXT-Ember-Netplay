// SfxtXliveCompatDiff (DEV only): Ember's built xlive.dll against the compat stub it replaced (BUILD_PLAN D23, XLIVE_API
// §10b), ordinal by ordinal, with the arguments the game passes (Community fc1d9604 call sites, Hex-Rays on fix11.i64).
// The stub is the install's sfxt_xlive_compat.dll (b332a5bd), or SFXT_COMPAT_STUB: it is only loaded from there, never
// copied, shipped or committed. Without it the test skips (77).
//
// Each case runs the same calls on both DLLs, each on its own fresh buffers, through a raw __stdcall call that also
// measures what the export popped. It records two transcripts:
//   all:  every result, every byte of every output, and the stack drift;
//   game: only what the game's caller reads or branches on (named per case).
// Verdicts: Same (all equal), SameForGame (all differ, game equal: a stub quirk the game cannot see) and Fixed (the
// game sees the difference: a stub bug Ember does not copy). A verdict that no longer holds fails, so the table below
// stays true. The stub writes no files (it imports nothing but the CRT and a few kernel32 calls), so there are no side
// effects to compare beyond the buffers.
#include "XliveTypes.hxx"
#include "test_support.hxx"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace {

using Transcript = std::vector<uint32_t>;

struct Result {
	DWORD eax = 0;
	int drift = 0;
};

// fn(args...) as __stdcall: EAX and how far ESP moved (0 when the callee popped exactly what was pushed). ESP is put
// back either way, so a stub export with the wrong cleanup cannot hurt the test.
Result CallStd(const void* fn, const DWORD* args, int count) {
	DWORD ret = 0;
	int drift = 0;
	__asm {
		mov esi, args
		mov ecx, count
		mov edi, esp
		lea eax, [esi + ecx * 4]
	push_next:
		test ecx, ecx
		jz call_it
		sub eax, 4
		push dword ptr [eax]
		dec ecx
		jmp push_next
	call_it:
		call fn
		mov ret, eax
		mov eax, esp
		sub eax, edi
		mov drift, eax
		mov esp, edi
	}
	return Result{ret, drift};
}

template <typename T>
DWORD Arg(T* p) {
	return static_cast<DWORD>(reinterpret_cast<uintptr_t>(p));
}

struct Dll {
	HMODULE module = nullptr;
	const char* label = "";
	mutable int wrongCleanups = 0;   // calls after which ESP was not where it started

	Result Call(unsigned ordinal, std::initializer_list<DWORD> args) const {
		const void* fn = reinterpret_cast<const void*>(GetProcAddress(module, MAKEINTRESOURCEA(ordinal)));
		if (!fn) {
			std::fprintf(stderr, "%s has no ordinal %u\n", label, ordinal);
			CHECK(false);
		}
		const std::vector<DWORD> list(args);
		const Result r = CallStd(fn, list.data(), static_cast<int>(list.size()));
		if (r.drift) {
			++wrongCleanups;
			std::printf("  %s: ordinal %u left ESP off by %d bytes\n", label, ordinal, r.drift);
		}
		return r;
	}
};

void Put(Transcript& t, const void* bytes, size_t size) {
	const auto* b = static_cast<const BYTE*>(bytes);
	for (size_t i = 0; i < size; i += 4) {
		uint32_t word = 0;
		std::memcpy(&word, b + i, (std::min)(size_t{4}, size - i));
		t.push_back(word);
	}
}

void Put(Transcript& t, const Result& r) {
	t.push_back(r.eax);
	t.push_back(static_cast<uint32_t>(r.drift));
}

enum class Verdict { Same, SameForGame, Fixed };

struct Case {
	unsigned ordinal;
	const char* name;
	Verdict verdict;
	const char* stub;    // what the stub answers
	const char* ember;   // what Ember answers
	std::function<void(const Dll&, Transcript& all, Transcript& game)> run;
};

constexpr DWORD kFill = 0xCCCCCCCC;   // what an output the callee does not write keeps

// A call whose every output is also what the game reads: both transcripts alike.
void Both(Transcript& all, Transcript& game, const Result& r) {
	Put(all, r);
	Put(game, r);
}

std::vector<Case> Cases() {
	std::vector<Case> cases;
	auto add = [&](unsigned ordinal, const char* name, Verdict verdict, const char* stub, const char* ember,
				   std::function<void(const Dll&, Transcript&, Transcript&)> run) {
		cases.push_back(Case{ordinal, name, verdict, stub, ember, std::move(run)});
	};

	// --- XNet byte order: the policies read the low 16 bits (C 0xAF8E80, 0xAF9560). ---
	for (unsigned ordinal : {38u, 40u}) {
		add(ordinal, ordinal == 38 ? "XSocketNTOHS" : "XSocketHTONS", Verdict::Same, "byte swap", "byte swap",
			[ordinal](const Dll& d, Transcript& all, Transcript& game) {
				for (DWORD v : {0x03E8u, 0x1234u, 0xFFFFu, 0u}) {
					Result r = d.Call(ordinal, {v});
					r.eax &= 0xFFFF;
					Both(all, game, r);
				}
			});
	}

	// --- The guide's hooks. ---
	add(5002, "XLiveRender", Verdict::Same, "0", "0", [](const Dll& d, Transcript& all, Transcript& game) {
		Both(all, game, d.Call(5002, {}));
	});
	add(5003, "XLiveUninitialize", Verdict::Same, "0", "0", [](const Dll& d, Transcript& all, Transcript& game) {
		Both(all, game, d.Call(5003, {}));
	});
	add(5007, "XLiveOnResetDevice", Verdict::Same, "0", "0", [](const Dll& d, Transcript& all, Transcript& game) {
		BYTE params[56] = {};   // C 0x57BF10's D3DPRESENT_PARAMETERS
		Both(all, game, d.Call(5007, {Arg(params)}));
	});
	add(5030, "XLivePreTranslateMessage", Verdict::Same, "FALSE", "FALSE", [](const Dll& d, Transcript& all, Transcript& game) {
		MSG msg{};
		msg.message = WM_KEYDOWN;
		Both(all, game, d.Call(5030, {Arg(&msg)}));
	});
	add(5008, "XHVCreateEngine", Verdict::Same, "-1, *ppEngine 0", "-1, *ppEngine 0",
		[](const Dll& d, Transcript& all, Transcript& game) {
			DWORD params[5] = {7, 1, 0, 1, 0};   // C 0x7A6FD0
			DWORD worker = kFill, engine = kFill;
			Result r = d.Call(5008, {Arg(params), 0, Arg(&engine)});
			Both(all, game, r);
			Put(all, &worker, 4);
			Put(all, &engine, 4);
			Put(game, &engine, 4);
			r = d.Call(5008, {Arg(params), Arg(&worker), Arg(&engine)});
			Put(all, r);
			Put(all, &worker, 4);
		});

	// --- Protected buffers: the DLC flag objects' calls, in order (C 0x7DD340, 0x7DC5D0, 0x7DD620, 0x7DCF00) and the
	// loader's licence read (C 0x5CEFE5). Each DLL works on its own buffer; the transcripts hold what comes back. ---
	add(5016, "XLivePBufferAllocate..SetByteArray", Verdict::Same, "S_OK, values as written", "S_OK, values as written",
		[](const Dll& d, Transcript& all, Transcript& game) {
			// ExpansionPurchasableFlags: 8 bytes, 5 ones, a zero word, byte 7 = 1, then byte 7 |= 2.
			DWORD buffer = 0;
			Result r = d.Call(5016, {8, Arg(&buffer)});
			Both(all, game, r);
			game.push_back(buffer != 0);
			all.push_back(buffer != 0);
			BYTE ones[5] = {1, 1, 1, 1, 1};
			WORD zero = 0;
			Both(all, game, d.Call(5295, {buffer, 0, Arg(ones), 5}));
			Both(all, game, d.Call(5295, {buffer, 5, Arg(&zero), 2}));
			Both(all, game, d.Call(5019, {buffer, 7, 1}));
			DWORD b = kFill;
			Both(all, game, d.Call(5018, {buffer, 7, Arg(&b)}));
			Put(all, &b, 4);
			Put(game, &b, 1);
			Both(all, game, d.Call(5019, {buffer, 7, (b & 0xFF) | 2}));
			BYTE back[8] = {};
			Both(all, game, d.Call(5294, {buffer, 0, Arg(back), 8}));
			Put(all, back, 8);
			Put(game, back, 8);
			// The word at 5 (C 0x7DC620: read 2, set bit 1, write 2).
			WORD word = 0xCCCC;
			Both(all, game, d.Call(5294, {buffer, 5, Arg(&word), 2}));
			word |= 2;
			Both(all, game, d.Call(5295, {buffer, 5, Arg(&word), 2}));
			DWORD dword = kFill;
			Both(all, game, d.Call(5020, {buffer, 4, Arg(&dword)}));
			Put(all, &dword, 4);
			Put(game, &dword, 4);
			Both(all, game, d.Call(5017, {buffer}));

			// ColorPurchasableFlags: 64 bytes of ones (C 0x7DD620).
			buffer = 0;
			Both(all, game, d.Call(5016, {64, Arg(&buffer)}));
			BYTE colors[64];
			std::memset(colors, 1, sizeof colors);
			Both(all, game, d.Call(5295, {buffer, 0, Arg(colors), 64}));
			BYTE colorBack[64] = {};
			Both(all, game, d.Call(5294, {buffer, 0, Arg(colorBack), 64}));
			Put(all, colorBack, 64);
			Put(game, colorBack, 64);
			Both(all, game, d.Call(5017, {buffer}));

			// GemPurchasableFlags: a dword per gem (C 0x7DCF00, 0x7DCC90), then a bit set in the high word (0x7DCD50).
			buffer = 0;
			Both(all, game, d.Call(5016, {4 * 3, Arg(&buffer)}));
			for (DWORD gem = 0; gem < 3; ++gem) Both(all, game, d.Call(5021, {buffer, 4 * gem, 0x100 + gem}));
			DWORD gemValue = kFill;
			Both(all, game, d.Call(5020, {buffer, 8, Arg(&gemValue)}));
			Both(all, game, d.Call(5021, {buffer, 8, gemValue | (1u << 17)}));
			Both(all, game, d.Call(5020, {buffer, 8, Arg(&gemValue)}));
			Put(all, &gemValue, 4);
			Put(game, &gemValue, 4);
			Both(all, game, d.Call(5017, {buffer}));

			// The content licence (C 0x5CEF89, 0x5CEFE5): 28 bytes, the mask at 0x18, read with its result checked.
			buffer = 0;
			Both(all, game, d.Call(5016, {28, Arg(&buffer)}));
			for (DWORD at = 0; at < 28; at += 4) Both(all, game, d.Call(5021, {buffer, at, at == 0x18 ? 0xFFFFFFFFu : 0u}));
			DWORD mask = 0;
			Both(all, game, d.Call(5020, {buffer, 0x18, Arg(&mask)}));
			Put(all, &mask, 4);
			Put(game, &mask, 4);
			Both(all, game, d.Call(5017, {buffer}));
			Both(all, game, d.Call(5017, {0}));   // the flag objects' destructors pass 0 when allocation failed
		});

	// --- Protected data: the save envelope (C 0x5CBDE0 writes, C 0x5CBEE0 reads; SAVES.md §1a). ---
	add(5036, "XLiveCreateProtectedDataContext", Verdict::Same, "0, context 1", "0, context 1",
		[](const Dll& d, Transcript& all, Transcript& game) {
			XLIVE_PROTECTED_DATA_INFORMATION info{8, 0};
			DWORD context = kFill;
			Both(all, game, d.Call(5036, {Arg(&info), Arg(&context)}));
			Put(all, &context, 4);
			Put(game, &context, 4);
			Put(all, &info, sizeof info);
		});
	add(5034, "XLiveProtectData", Verdict::SameForGame, "size question: S_OK; copies unchecked",
		"size question: HRESULT_FROM_WIN32(122) (as XLLN); copies only into a buffer that fits",
		[](const Dll& d, Transcript& all, Transcript& game) {
			// The CRC of the data, protected: first the size (no output, *pcb 0; the result is ignored), then the bytes.
			DWORD crc = 0x09712B78, context = 1, cb = 0;
			const Result question = d.Call(5034, {Arg(&crc), 4, 0, Arg(&cb), context});
			Put(all, question);
			Put(all, &cb, 4);
			Put(game, &cb, 4);
			BYTE out[8];
			std::memset(out, 0xCC, sizeof out);
			const Result r = d.Call(5034, {Arg(&crc), 4, Arg(out), Arg(&cb), context});
			Both(all, game, r);
			Put(all, out, sizeof out);
			Put(game, out, sizeof out);
			Put(all, &cb, 4);
			Both(all, game, d.Call(5038, {context}));
		});
	add(5035, "XLiveUnprotectData", Verdict::SameForGame, "size question: 122 (not an HRESULT)",
		"size question: HRESULT_FROM_WIN32(122) (as XLLN)", [](const Dll& d, Transcript& all, Transcript& game) {
			// The loader: the size (must come back 4), then the bytes, then the flags (bit 0 rejects), then close.
			const DWORD blob = 0x09712B78;
			DWORD cb = 0, context = kFill, out = kFill;
			const Result question = d.Call(5035, {Arg(&blob), 4, 0, Arg(&cb), Arg(&context)});
			Put(all, question);
			Put(all, &cb, 4);
			Put(game, &cb, 4);
			Put(all, &context, 4);
			const Result r = d.Call(5035, {Arg(&blob), 4, Arg(&out), Arg(&cb), Arg(&context)});
			Both(all, game, r);
			Put(all, &out, 4);
			Put(game, &out, 4);
			XLIVE_PROTECTED_DATA_INFORMATION info{8, 0};
			Both(all, game, d.Call(5037, {context, Arg(&info)}));
			Put(all, &info, sizeof info);
			Put(game, &info.dwFlags, 4);
			Both(all, game, d.Call(5038, {context}));
		});
	add(5035, "XLiveUnprotectData (16-byte blob)", Verdict::SameForGame, "cuts the size to 12", "the whole 16",
		[](const Dll& d, Transcript& all, Transcript& game) {
			// A blob the loader must refuse (it needs exactly 4 back): a save made by real GFWL, say.
			const BYTE blob[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
			DWORD cb = 0, context = kFill;
			const Result question = d.Call(5035, {Arg(blob), 16, 0, Arg(&cb), Arg(&context)});
			Put(all, question);
			Put(all, &cb, 4);
			game.push_back(cb == 4);   // C 0x5CBEE0: anything but 4 rejects the file
		});
	add(5037, "XLiveQueryProtectedDataInformation", Verdict::Same, "0, nothing written", "0, flags 0",
		[](const Dll& d, Transcript& all, Transcript& game) {
			XLIVE_PROTECTED_DATA_INFORMATION info{8, 0};   // the loader zeroes the flags first
			Both(all, game, d.Call(5037, {1, Arg(&info)}));
			Put(all, &info, sizeof info);
			Put(game, &info.dwFlags, 4);
		});
	add(5038, "XLiveCloseProtectedDataContext", Verdict::Same, "0", "0", [](const Dll& d, Transcript& all, Transcript& game) {
		Both(all, game, d.Call(5038, {1}));
	});
	add(5349, "XLiveProtectedVerifyFile", Verdict::Same, "0", "0", [](const Dll& d, Transcript& all, Transcript& game) {
		const wchar_t* file = L"C:\\pack\\Content\\dlc_dat_990.cfg";
		Both(all, game, d.Call(5349, {0x1234, 0, Arg(file)}));
	});

	// --- Profile settings: the region (C 0x7A86E0). ---
	add(5331, "XUserReadProfileSettings", Verdict::SameForGame, "size 0x800; 2040 zeroed settings",
		"size 8 + 40 per id; the ids asked, each a zero of its type", [](const Dll& d, Transcript& all, Transcript& game) {
			DWORD id = 0x10040005, cb = 0;
			const Result question = d.Call(5331, {0, 0, 1, Arg(&id), Arg(&cb), 0, 0});
			Both(all, game, question);   // 122: the size comes back
			Put(all, &cb, 4);
			game.push_back(cb != 0);
			std::vector<BYTE> buffer(cb + 16, 0xCC);   // the game mallocs size + 16
			const Result r = d.Call(5331, {0, 0, 1, Arg(&id), Arg(&cb), Arg(buffer.data()), 0});
			Both(all, game, r);
			Put(all, buffer.data(), buffer.size());
			const auto* result = reinterpret_cast<const XUSER_READ_PROFILE_SETTING_RESULT*>(buffer.data());
			const DWORD nData = *reinterpret_cast<const DWORD*>(reinterpret_cast<const BYTE*>(result->pSettings) + 32);
			Put(game, &nData, 4);   // the region, looked up in its table (0: not in it)
		});

	// --- The guide's screens. ---
	for (unsigned ordinal : {5206u, 5215u, 5275u}) {
		add(ordinal, ordinal == 5206 ? "XShowMessagesUI" : ordinal == 5215 ? "XShowGuideUI" : "XShowFriendsUI", Verdict::Same,
			ordinal == 5275 ? "0" : "1", ordinal == 5275 ? "0" : "1", [ordinal](const Dll& d, Transcript& all, Transcript& game) {
				Both(all, game, d.Call(ordinal, {0}));
			});
	}
	add(5216, "XShowKeyboardUI", Verdict::Same, "0, nothing written", "0, nothing written",
		[](const Dll& d, Transcript& all, Transcript& game) {
			wchar_t text[17] = L"Player";   // C 0x5D0550: the default text is also the result buffer
			XOVERLAPPED ov{};
			Both(all, game, d.Call(5216, {0, 0, Arg(text), 0, 0, Arg(text), 17, Arg(&ov)}));
			Put(all, text, sizeof text);
			Put(all, &ov, sizeof ov);
			Put(game, &ov.InternalLow, 4);
		});
	add(5252, "XShowGamerCardUI", Verdict::Same, "0", "0", [](const Dll& d, Transcript& all, Transcript& game) {
		Both(all, game, d.Call(5252, {0, 0xE2E00001, 0x00090000}));
	});
	add(5260, "XShowSigninUI", Verdict::Same, "0", "0", [](const Dll& d, Transcript& all, Transcript& game) {
		Both(all, game, d.Call(5260, {1, 2}));   // C 0x5CDEE0
	});

	// --- Friends and mute. ---
	add(5264, "XUserAreUsersFriends", Verdict::Fixed, "0x4DD, nothing written", "0, FALSE written (no room)",
		[](const Dll& d, Transcript& all, Transcript& game) {
			XUID xuid = 0x00090000E2E00002ull;
			BOOL friends = 0;   // C 0x537640 starts from 0
			Both(all, game, d.Call(5264, {0, Arg(&xuid), 1, Arg(&friends), 0}));
			Put(all, &friends, 4);
			Put(game, &friends, 4);
		});
	add(5314, "XUserMuteListQuery", Verdict::Same, "0, nothing written", "0, FALSE written",
		[](const Dll& d, Transcript& all, Transcript& game) {
			BOOL muted = 0;   // C 0x536B80 starts from 0
			Both(all, game, d.Call(5314, {0, 0xE2E00002, 0x00090000, Arg(&muted)}));
			Put(all, &muted, 4);
			Put(game, &muted, 4);
		});
	add(5312, "XFriendsCreateEnumerator", Verdict::Same, "0, handle -1", "0, handle -1",
		[](const Dll& d, Transcript& all, Transcript& game) {
			DWORD size = 0, handle = kFill;   // C 0x7AE7C0
			Both(all, game, d.Call(5312, {0, 0, 100, Arg(&size), Arg(&handle)}));
			Put(all, &size, 4);
			Put(all, &handle, 4);
			Put(game, &handle, 4);
			// Then XEnumerate on it (must not be 997 for "no friends") and XCloseHandle.
			std::vector<BYTE> items(16, 0xCC);
			XOVERLAPPED ov{};
			Both(all, game, d.Call(5256, {handle, Arg(items.data()), size, 0, Arg(&ov)}));
			Put(all, items.data(), items.size());
			Put(all, &ov, sizeof ov);
			Both(all, game, d.Call(5251, {handle}));
		});

	// --- Achievements. ---
	add(5278, "XUserWriteAchievements", Verdict::Same, "0, XOVERLAPPED untouched", "0, XOVERLAPPED untouched",
		[](const Dll& d, Transcript& all, Transcript& game) {
			DWORD achievement[2] = {0, 3};   // {user index, id}
			XOVERLAPPED ov{};
			Both(all, game, d.Call(5278, {1, Arg(achievement), Arg(&ov)}));
			Put(all, &ov, sizeof ov);
		});
	add(5280, "XUserCreateAchievementEnumerator", Verdict::Same, "1, size 0, handle -1", "1, size 0, handle -1",
		[](const Dll& d, Transcript& all, Transcript& game) {
			DWORD size = kFill, handle = 0xFFFFFFFF;   // C 0x5D0F40
			Both(all, game, d.Call(5280, {0, 0, 0, 0, 1, 0, 50, Arg(&size), Arg(&handle)}));
			Put(all, &size, 4);
			Put(all, &handle, 4);
			Put(game, &handle, 4);
			DWORD items = 0xFFFF;
			std::vector<BYTE> buffer(64, 0xCC);
			Both(all, game, d.Call(5256, {handle, Arg(buffer.data()), 64, Arg(&items), 0}));
			Put(all, &items, 4);
			Both(all, game, d.Call(5251, {handle}));
		});

	// --- Leaderboards. ---
	add(5281, "XUserReadStats", Verdict::Same, "0, size 4", "0, size 4", [](const Dll& d, Transcript& all, Transcript& game) {
		XUID xuids[2] = {0x00090000E2E00001ull, 0x00090000E2E00002ull};
		BYTE spec[140] = {};
		DWORD size = 0;   // C 0x7AD500: wants 122 and a size, else its failure handler
		Both(all, game, d.Call(5281, {0, 2, Arg(xuids), 1, Arg(spec), Arg(&size), 0, 0}));
		Put(all, &size, 4);
		DWORD results[4] = {kFill, kFill, kFill, kFill};
		XOVERLAPPED ov{};
		Put(all, d.Call(5281, {0, 2, Arg(xuids), 1, Arg(spec), Arg(&size), Arg(results), Arg(&ov)}));
		Put(all, results, sizeof results);
		Put(all, &ov, sizeof ov);
	});
	add(5284, "XUserCreateStatsEnumeratorByRank", Verdict::Same, "1, size 0, handle -1", "1, size 0, handle -1",
		[](const Dll& d, Transcript& all, Transcript& game) {
			BYTE spec[140] = {};
			DWORD size = kFill, handle = kFill;   // C 0x7AD720
			Both(all, game, d.Call(5284, {0, 1, 10, 1, Arg(spec), Arg(&size), Arg(&handle)}));
			Put(all, &size, 4);
			Put(all, &handle, 4);
		});
	add(5286, "XUserCreateStatsEnumeratorByXuid", Verdict::Same, "1, handle -1, size untouched",
		"1, handle -1, size untouched", [](const Dll& d, Transcript& all, Transcript& game) {
			BYTE spec[140] = {};
			DWORD size = 0, handle = kFill;   // C 0x7AD5C0
			Both(all, game, d.Call(5286, {0, 0x10001000, 0x10001000, 10, 1, Arg(spec), Arg(&size), Arg(&handle)}));
			Put(all, &size, 4);
			Put(all, &handle, 4);
		});

	// --- Marketplace (the offline DLC store). ---
	add(5365, "XShowMarketplaceUI", Verdict::Same, "1", "1", [](const Dll& d, Transcript& all, Transcript& game) {
		Both(all, game, d.Call(5365, {0, 1, 0x0ECF0990, 0x43430FA5, 0xFFFFFFFF}));   // C 0x9E2FD0
	});
	add(5367, "XContentGetMarketplaceCounts", Verdict::Same, "1", "1", [](const Dll& d, Transcript& all, Transcript& game) {
		DWORD counts[2] = {kFill, kFill};
		XOVERLAPPED ov{};
		Both(all, game, d.Call(5367, {0, 2, 8, Arg(counts), Arg(&ov)}));   // C 0x5CD120 wants 997
		Put(all, counts, sizeof counts);
		Put(all, &ov, sizeof ov);
	});
	add(5372, "XMarketplaceCreateOfferEnumerator", Verdict::Same, "1", "1", [](const Dll& d, Transcript& all, Transcript& game) {
		DWORD size = kFill, handle = kFill;   // C 0x5CD010
		Both(all, game, d.Call(5372, {0, 2, 0xFFFFFFFF, 10, Arg(&size), Arg(&handle)}));
		Put(all, &size, 4);
		Put(all, &handle, 4);
	});
	add(5376, "XMarketplaceCreateOfferEnumeratorByOffering", Verdict::Fixed,
		"0 with no handle written, and pops none of its 6 arguments (the caller's stack breaks)",
		"1 (refused, as 5372), pops all 6", [](const Dll& d, Transcript& all, Transcript& game) {
			ULONGLONG offers[2] = {0x43430FA50ECF0990ull, 0x43430FA50ECF0991ull};
			DWORD size = kFill, handle = kFill;   // C 0x5CD080
			Both(all, game, d.Call(5376, {0, 10, Arg(offers), 2, Arg(&size), Arg(&handle)}));
			Put(all, &size, 4);
			Put(all, &handle, 4);
		});

	// --- Handles that are not Ember's, as the game passes them (C 0x56C7D0 at boot, 0x5D0F40). ---
	add(5251, "XCloseHandle (-1)", Verdict::Same, "FALSE", "FALSE", [](const Dll& d, Transcript& all, Transcript& game) {
		Both(all, game, d.Call(5251, {0xFFFFFFFF}));
	});
	add(5256, "XEnumerate (-1)", Verdict::Same, "18, no items", "18, no items",
		[](const Dll& d, Transcript& all, Transcript& game) {
			DWORD items = 0xFFFF;
			XOVERLAPPED ov{};
			Both(all, game, d.Call(5256, {0xFFFFFFFF, 0, 0, Arg(&items), Arg(&ov)}));
			Put(all, &items, 4);
			Put(all, &ov, sizeof ov);
		});
	return cases;
}

std::wstring StubPath() {
	wchar_t value[MAX_PATH];
	const DWORD n = GetEnvironmentVariableW(L"SFXT_COMPAT_STUB", value, MAX_PATH);
	if (n && n < MAX_PATH) return std::wstring(value, n);
	return L"F:\\Games\\Street Fighter X Tekken PC Fix v1.1\\Street Fighter X Tekken\\sfxt_xlive_compat.dll"; // a lab stub, not game data
}

const char* VerdictText(Verdict v) {
	switch (v) {
	case Verdict::Same: return "same";
	case Verdict::SameForGame: return "same for the game";
	case Verdict::Fixed: return "fixed";
	}
	return "?";
}

} // namespace

int main() {
	const std::wstring stubPath = StubPath();
	if (GetFileAttributesW(stubPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
		std::printf("SfxtXliveCompatDiff: skipped: no compat stub at %ls (set SFXT_COMPAT_STUB to compare)\n", stubPath.c_str());
		return 77;
	}
	Dll stub{LoadLibraryExW(stubPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH), "the compat stub"};
	if (!stub.module) {
		std::printf("SfxtXliveCompatDiff: skipped: %ls does not load (error %lu)\n", stubPath.c_str(), GetLastError());
		return 77;
	}
	Dll ember{LoadLibraryW(L"" SFXT_XLIVE_DLL), "Ember's xlive.dll"};
	CHECK(ember.module != nullptr);

	int failures = 0;
	std::printf("| Ordinal | Name | Stub | Ember | Verdict |\n|---|---|---|---|---|\n");
	for (const Case& c : Cases()) {
		Transcript stubAll, stubGame, emberAll, emberGame;
		c.run(stub, stubAll, stubGame);
		c.run(ember, emberAll, emberGame);
		bool ok = true;
		switch (c.verdict) {
		case Verdict::Same: ok = stubAll == emberAll; break;
		case Verdict::SameForGame: ok = stubAll != emberAll && stubGame == emberGame; break;
		case Verdict::Fixed: ok = stubGame != emberGame; break;
		}
		std::printf("| %u | %s | %s | %s | %s%s |\n", c.ordinal, c.name, c.stub, c.ember, VerdictText(c.verdict), ok ? "" : " (NO LONGER TRUE)");
		if (!ok) {
			++failures;
			std::fprintf(stderr, "%u %s: the verdict '%s' does not hold\n  stub: ", c.ordinal, c.name, VerdictText(c.verdict));
			for (uint32_t w : stubAll) std::fprintf(stderr, "%08x ", w);
			std::fprintf(stderr, "\n  ember:");
			for (uint32_t w : emberAll) std::fprintf(stderr, " %08x", w);
			std::fprintf(stderr, "\n");
		}
	}
	CHECK_EQ(failures, 0);
	CHECK_EQ(ember.wrongCleanups, 0);   // every Ember export pops exactly its arguments
	CHECK_EQ(stub.wrongCleanups, 1);    // the stub's 5376 (the other broken ones are online ordinals, not called here)
	std::puts("SfxtXliveCompatDiff: ok");
	return 0;
}
