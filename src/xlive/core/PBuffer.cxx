// Protected buffers (PBuffer.hxx): a header and zeroed bytes from the CRT heap.
#include "PBuffer.hxx"

#include <cstdlib>
#include <cstring>

namespace xlive::pbuffer {
namespace {

struct Header {
	DWORD tag;
	DWORD size;
	DWORD reserved[2];
};
static_assert(sizeof(Header) == kHeaderSize, "the header is 16 bytes");

Header* HeaderOf(XLIVE_PROTECTED_BUFFER* buffer) {
	auto* header = reinterpret_cast<Header*>(buffer);
	return header && header->tag == kTag ? header : nullptr;
}

BYTE* BytesOf(Header* header) { return reinterpret_cast<BYTE*>(header) + kHeaderSize; }

// [offset, offset + count) inside the buffer, without overflow.
bool InRange(const Header& header, DWORD offset, DWORD count) {
	return offset <= header.size && count <= header.size - offset;
}

} // namespace

HRESULT Allocate(DWORD size, XLIVE_PROTECTED_BUFFER** ppBuffer) {
	if (!ppBuffer) return E_POINTER;
	*ppBuffer = nullptr;
	if (size > 0x7FFFFFFFu - kHeaderSize) return E_OUTOFMEMORY;
	auto* header = static_cast<Header*>(std::calloc(1, kHeaderSize + size));
	if (!header) return E_OUTOFMEMORY;
	header->tag = kTag;
	header->size = size;
	*ppBuffer = reinterpret_cast<XLIVE_PROTECTED_BUFFER*>(header);
	return S_OK;
}

HRESULT Free(XLIVE_PROTECTED_BUFFER* buffer) {
	if (Header* header = HeaderOf(buffer)) {
		header->tag = 0;   // a second Free of the same pointer finds no tag
		std::free(header);
	}
	return S_OK;
}

bool SizeOf(const XLIVE_PROTECTED_BUFFER* buffer, DWORD* size) {
	const Header* header = HeaderOf(const_cast<XLIVE_PROTECTED_BUFFER*>(buffer));
	if (!header) return false;
	if (size) *size = header->size;
	return true;
}

HRESULT GetByte(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, BYTE* value) {
	Header* header = HeaderOf(buffer);
	if (header && value && InRange(*header, offset, 1)) *value = BytesOf(header)[offset];
	return S_OK;
}

HRESULT SetByte(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, BYTE value) {
	Header* header = HeaderOf(buffer);
	if (header && InRange(*header, offset, 1)) BytesOf(header)[offset] = value;
	return S_OK;
}

HRESULT GetDword(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, DWORD* value) {
	Header* header = HeaderOf(buffer);
	if (header && value && InRange(*header, offset, sizeof(DWORD))) std::memcpy(value, BytesOf(header) + offset, sizeof(DWORD));
	return S_OK;
}

HRESULT SetDword(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, DWORD value) {
	Header* header = HeaderOf(buffer);
	if (header && InRange(*header, offset, sizeof(DWORD))) std::memcpy(BytesOf(header) + offset, &value, sizeof(DWORD));
	return S_OK;
}

HRESULT GetBytes(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, BYTE* bytes, DWORD count) {
	Header* header = HeaderOf(buffer);
	if (header && bytes && InRange(*header, offset, count)) std::memcpy(bytes, BytesOf(header) + offset, count);
	return S_OK;
}

HRESULT SetBytes(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, const BYTE* bytes, DWORD count) {
	Header* header = HeaderOf(buffer);
	if (header && bytes && InRange(*header, offset, count)) std::memcpy(BytesOf(header) + offset, bytes, count);
	return S_OK;
}

} // namespace xlive::pbuffer
