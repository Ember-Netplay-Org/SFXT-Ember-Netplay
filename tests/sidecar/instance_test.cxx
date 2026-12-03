// The sidecar's instance environment (BUILD_PLAN I11): the data folder, and the render thread's boot patch on made-up
// code.
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "Instance.hxx"
#include "test_support.hxx"

using namespace sfxt;
using namespace sfxt::instance;

namespace {

void DataDirs() {
	CHECK(ResolveDataDir(L"D:\\e2e\\i1\\data", L"C:\\Users\\p\\AppData\\Roaming") == L"D:\\e2e\\i1\\data");
	CHECK(ResolveDataDir(L"D:\\e2e\\i1\\data\\", nullptr) == L"D:\\e2e\\i1\\data");
	CHECK(ResolveDataDir(L"D:/e2e/data//", nullptr) == L"D:/e2e/data");
	CHECK(ResolveDataDir(L"D:\\", nullptr) == L"D:\\"); // a drive root keeps its slash
	CHECK(ResolveDataDir(nullptr, L"C:\\Users\\p\\AppData\\Roaming") == L"C:\\Users\\p\\AppData\\Roaming\\sfxt");
	CHECK(ResolveDataDir(L"", L"C:\\AppData") == L"C:\\AppData\\sfxt"); // set but empty is unset
	CHECK(ResolveDataDir(nullptr, nullptr).empty());
}

void RenderingThreadCall() {
	std::vector<uint8_t> code(64, 0xCC);
	const uint8_t site[] = {0xB9, 0x78, 0x56, 0x34, 0x12, 0x8D, 0x97, 0xD0, 0, 0, 0, 0xE8, 1, 2, 3, 4,
	                        0xB9, 9, 9, 9, 9, 0x8D, 0x97, 0xD0, 0, 0, 0, 0x89, 0x87, 0x20, 0x01, 0, 0};
	CHECK_EQ(FindRenderingThreadCall(code.data(), code.size(), nullptr), -1L);
	memcpy(&code[10], site, sizeof site);
	uint32_t text = 0;
	CHECK_EQ(FindRenderingThreadCall(code.data(), code.size(), &text), 21L);
	CHECK_EQ(text, 0x12345678u);
	CHECK(PatchRenderingThreadCall(&code[21]));
	const uint8_t patched[] = {0x31, 0xC0, 0x90, 0x90, 0x90};
	CHECK(!memcmp(&code[21], patched, sizeof patched));
	CHECK(!PatchRenderingThreadCall(&code[21])); // already patched: not a call any more
	CHECK_EQ(FindRenderingThreadCall(code.data(), code.size(), nullptr), -1L);
	std::vector<uint8_t> twice(100, 0xCC);
	memcpy(&twice[0], site, sizeof site);
	memcpy(&twice[50], site, sizeof site);
	CHECK_EQ(FindRenderingThreadCall(twice.data(), twice.size(), nullptr), -1L); // ambiguous: left alone
}

} // namespace

int main() {
	RenderingThreadCall();
	DataDirs();
	std::puts("Sidecar instance passed");
	return 0;
}
