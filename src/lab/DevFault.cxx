// Faults on purpose (DevFault.hxx).
#include "lab/DevFault.hxx"

#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <exception>

namespace sfxt::lab {

namespace {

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

void Raise(DevFault fault) {
	switch (fault) {
	case DevFault::Av: WriteNowhere(); break;
	case DevFault::Thread: CloseHandle(CreateThread(nullptr, 0, [](void*) -> DWORD { return WriteNowhere(), 0; }, nullptr, 0, nullptr)); break;
	case DevFault::Heap: {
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
	case DevFault::Stack: Deeper(0); break;
	case DevFault::Abort: std::abort();
	case DevFault::Terminate: std::terminate();
	case DevFault::PureCall: {
		Impure impure;
		break;
	}
	case DevFault::Parameter: {
		char small[2];
		strcpy_s(small, "too long for it");
		break;
	}
	case DevFault::Hang: Sleep(8000); break;
	}
}

} // namespace

void DevFaultFrame(const std::optional<DevFaultPlan>& plan) {
	static const ULONGLONG firstFrame = GetTickCount64();
	static bool raised = false;
	if (!plan || raised || GetTickCount64() - firstFrame < static_cast<ULONGLONG>(plan->seconds) * 1000) return;
	raised = true;
	Raise(plan->fault);
}

} // namespace sfxt::lab
