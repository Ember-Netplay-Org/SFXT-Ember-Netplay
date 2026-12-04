// Faults on purpose (DevFault.hxx).
#include "lab/DevFault.hxx"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

namespace sfxt::lab {

namespace {

enum class Fault { None, Av, Thread, Heap, Stack, Abort, Terminate, PureCall, Parameter, Hang };

struct Plan {
	Fault fault = Fault::None;
	ULONGLONG dueMs = 0;
};

Plan ReadPlan() {
	const char* value = std::getenv("SFXT_DEV_FAULT");
	if (!value || !*value) return {};
	char name[16] = {};
	int seconds = 20;
	std::sscanf(value, "%15[a-z],%d", name, &seconds);
	static const struct {
		const char* name;
		Fault fault;
	} kinds[] = {{"av", Fault::Av},         {"thread", Fault::Thread},       {"heap", Fault::Heap},
	             {"stack", Fault::Stack},   {"abort", Fault::Abort},         {"terminate", Fault::Terminate},
	             {"purecall", Fault::PureCall}, {"parameter", Fault::Parameter}, {"hang", Fault::Hang}};
	for (const auto& k : kinds)
		if (!std::strcmp(k.name, name)) return {k.fault, static_cast<ULONGLONG>(seconds) * 1000};
	return {};
}

void WriteNowhere() {
	*reinterpret_cast<volatile int*>(static_cast<std::uintptr_t>(0x10)) = 1;
}

int Deeper(volatile int depth) {
	volatile char frame[4096];
	frame[0] = static_cast<char>(depth);
	return Deeper(depth + 1) + frame[0];
}

struct Pure {
	Pure() { Call(); }
	virtual ~Pure() = default;
	virtual void Act() = 0;
	void Call() { Act(); } // from the constructor: the pure slot
};
struct Impure final : Pure {
	void Act() override {}
};

void Raise(Fault fault) {
	switch (fault) {
	case Fault::Av: WriteNowhere(); break;
	case Fault::Thread: CloseHandle(CreateThread(nullptr, 0, [](void*) -> DWORD { return WriteNowhere(), 0; }, nullptr, 0, nullptr)); break;
	case Fault::Heap: {
		// A heap that ends the process on corruption and a block freed twice: ntdll raises 0xC0000374 on Windows. Wine's
		// heap may not notice, so the code is then raised as ntdll raises it.
		const HANDLE heap = HeapCreate(0, 0, 0);
		HeapSetInformation(heap, HeapEnableTerminationOnCorruption, nullptr, 0);
		void* block = HeapAlloc(heap, 0, 64);
		HeapFree(heap, 0, block);
		HeapFree(heap, 0, block);
		RaiseException(0xC0000374u, EXCEPTION_NONCONTINUABLE, 0, nullptr);
		break;
	}
	case Fault::Stack: Deeper(0); break;
	case Fault::Abort: std::abort();
	case Fault::Terminate: std::terminate();
	case Fault::PureCall: {
		Impure impure;
		break;
	}
	case Fault::Parameter: {
		char small[2];
		strcpy_s(small, "too long for it");
		break;
	}
	case Fault::Hang: Sleep(8000); break;
	case Fault::None: break;
	}
}

} // namespace

void DevFaultFrame() {
	static const Plan plan = ReadPlan();
	static const ULONGLONG firstFrame = GetTickCount64();
	static bool raised = false;
	if (plan.fault == Fault::None || raised || GetTickCount64() - firstFrame < plan.dueMs) return;
	raised = true;
	Raise(plan.fault);
}

} // namespace sfxt::lab
