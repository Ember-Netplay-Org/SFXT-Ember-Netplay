// The game's side of xlive.dll: one __stdcall export per I and S row of Ordinals.inc, over the xlive::api function of
// the same name (GFWL's exports are __stdcall; Api.hxx is in the default convention so tests call it directly). The
// F rows never reach this file: the .def forwards them to sfxt_xlive_compat.dll.
//
// Each export is a template thunk, Thunk<ordinal, &api::Name>::Call, whose parameter list is the api function's, so it
// pops exactly what the game pushed. The .def needs a plain symbol to export, and a template instantiation has none:
// the named Ember_<Name> is a naked one-instruction jump to the thunk, which leaves the stack as the caller built it.
#include "Api.hxx"
#include "Context.hxx"
#include "Crash.hxx"
#include "Dll.hxx"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <type_traits>

namespace xlive::dll {
namespace {

constexpr int kOrdinalXCloseHandle = 5251;
constexpr int kOrdinalXEnumerate = 5256;

// The export's name for its ordinal, for the misuse line.
const char* OrdinalName(int ordinal) {
	switch (ordinal) {
#define XLIVE_ORDINAL(ord, Name, argBytes, cls) \
	case ord: return #Name;
#include "Ordinals.inc"
#undef XLIVE_ORDINAL
	}
	return "?";
}

// Once per export: xlive.log's misuse line and the sidecar's report (BindMisuseSink). The game's last error is kept.
void ReportMisuse(int ordinal, uint32_t result) {
	const DWORD error = GetLastError();
	BindMisuseSink();
	Context* context = Context::Current();
	crash::Misuse::Process().Check(context ? &context->log : nullptr, OrdinalName(ordinal), ordinal, result);
	SetLastError(error);
}

// What one argument takes on an x86 stack: a whole number of 4-byte slots (WORD and BYTE widen, XNKID and ULONGLONG
// take two).
template <typename T>
constexpr size_t kStackBytes = (sizeof(T) + 3) & ~size_t{3};

template <int Ordinal, auto Api>
struct Thunk;

template <int Ordinal, typename R, typename... A, R (*Api)(A...)>
struct Thunk<Ordinal, Api> {
	static constexpr size_t kArgBytes = (size_t{0} + ... + kStackBytes<A>);

	static R __stdcall Call(A... args) {
		if constexpr (Ordinal == kOrdinalXCloseHandle || Ordinal == kOrdinalXEnumerate) LoadCompatRoutes();
		// CR: a DWORD or HRESULT answer that says the game passed what the export does not take (Crash.hxx).
		if constexpr (std::is_same_v<R, DWORD> || std::is_same_v<R, HRESULT>) {
			const R result = Api(args...);
			if (crash::IsMisuse(static_cast<uint32_t>(result))) ReportMisuse(Ordinal, static_cast<uint32_t>(result));
			return result;
		} else {
			return Api(args...);
		}
	}
};

// Compile-time checks over the whole table: 114 rows (113 imports plus ordinal 8, D22), 40 of them forwarded, sorted
// by ordinal with no repeats.
#define XLIVE_ORDINAL(ord, Name, argBytes, cls) +1
constexpr int kRows = 0
#include "Ordinals.inc"
	;
#undef XLIVE_ORDINAL
#define XLIVE_ORDINAL(ord, Name, argBytes, cls) +(#cls[0] == 'F' ? 1 : 0)
constexpr int kForwarded = 0
#include "Ordinals.inc"
	;
#undef XLIVE_ORDINAL
#define XLIVE_ORDINAL(ord, Name, argBytes, cls) ord,
constexpr int kOrdinals[] = {
#include "Ordinals.inc"
};
#undef XLIVE_ORDINAL

constexpr bool StrictlyAscending() {
	for (size_t i = 1; i < std::size(kOrdinals); ++i) {
		if (kOrdinals[i - 1] >= kOrdinals[i]) return false;
	}
	return true;
}

static_assert(kRows == 114, "Ordinals.inc: the game imports 113 ordinals, and ordinal 8 is exported too (D22)");
static_assert(kForwarded == 40, "Ordinals.inc: XLIVE_API §10's 44 F ordinals, less XEnumerate (routed by handle) and the three content ordinals (§10a)");
static_assert(StrictlyAscending(), "Ordinals.inc: rows sorted by ordinal, each ordinal once");

} // namespace
} // namespace xlive::dll

namespace xlive::api {

// The I and S rows: the thunk, its byte count checked against the row, and the export the .def names.
#define XLIVE_ORDINAL(ord, Name, argBytes, cls) XLIVE_ROW_##cls(ord, Name, argBytes)
#define XLIVE_ROW_F(ord, Name, argBytes)
#define XLIVE_ROW_S(ord, Name, argBytes) XLIVE_ROW_I(ord, Name, argBytes)
#define XLIVE_ROW_I(ord, Name, argBytes)                                                                       \
	static_assert(::xlive::dll::Thunk<ord, &Name>::kArgBytes == (argBytes),                                    \
		"Ordinals.inc: " #Name " (" #ord ") does not take " #argBytes " bytes of arguments");                   \
	static auto const kThunk##Name = &::xlive::dll::Thunk<ord, &Name>::Call;                                    \
	extern "C" __declspec(naked) void Ember_##Name() { __asm { __asm jmp dword ptr [kThunk##Name] } }
#include "Ordinals.inc"
#undef XLIVE_ROW_I
#undef XLIVE_ROW_S
#undef XLIVE_ROW_F
#undef XLIVE_ORDINAL

} // namespace xlive::api
