// The instance Documents rules (Documents.hxx, SFXT_DOCUMENTS=instance), no game.
#include <cstdint>
#include <cstdio>
#include <string>

#include "Documents.hxx"
#include "test_support.hxx"

namespace {

void Documents() {
	using namespace sfxt::documents;
	CHECK(Redirects("instance"));
	CHECK(!Redirects(nullptr));
	CHECK(!Redirects(""));
	CHECK(!Redirects("player"));
	CHECK(!Redirects("instance "));
	CHECK(IsPersonal(0x05));
	CHECK(IsPersonal(0x05 | 0x8000)); // CSIDL_FLAG_CREATE
	CHECK(!IsPersonal(0x24));         // CSIDL_WINDOWS: RX3 saw it asked, and it passes through
	CHECK(!IsPersonal(0x8023));       // CSIDL_COMMON_APPDATA | CSIDL_FLAG_CREATE
	CHECK(!IsPersonal(0x0015));       // CSIDL_TEMPLATES: the low byte decides, not a bit of it
	CHECK(Root(L"C:\\d") == std::wstring(L"C:\\d\\documents"));
	CHECK(Root(L"").empty());
}

} // namespace

int main() {
	Documents();
	std::puts("SfxtDocuments: ok");
	return 0;
}
