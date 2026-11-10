// Protected buffers (XLivePBuffer*, 5016-5021, 5294, 5295; XLIVE_API §10b, package COMPAT). The game keeps its DLC
// purchase flags in them (DLC::GemPurchasableFlags, ExpansionPurchasableFlags, ColorPurchasableFlags,
// CharaCostumePurchasableFlags: C 0x7DCF00, 0x7DD340, 0x7DD620, 0x7DDD10) and gets the licence mask of each content
// package through one (the DLC loader, C 0x5CEEA0; Content.hxx). The game never looks inside: it only passes the pointer
// back, so the layout is Ember's.
//
// Layout: a 16-byte header (a tag, the size, two reserved words) and the bytes, zeroed. The compat stub Ember replaced
// had the same header but left the bytes as malloc gave them; every buffer the game makes is written in full before it
// is read (the four constructors above), so zeroing changes nothing it can see and keeps the bytes deterministic.
//
// Answers follow that stub (the behaviour every test run was made with): S_OK whether or not the access was in range,
// and nothing touched when it was not. The game checks only XLivePBufferGetDWORD's result (C 0x5CEFE5: nonzero skips
// the package) and only on an in-range read. Out-of-range accesses are bounded correctly here (the stub let a byte
// access at offset == size through).
#pragma once

#include "XliveTypes.hxx"

namespace xlive::pbuffer {

constexpr DWORD kTag = 0xDEADBEEF;   // the stub's tag, kept so a buffer reads the same in a memory dump
constexpr size_t kHeaderSize = 16;

// 5016. *ppBuffer null and E_OUTOFMEMORY when there is no memory (or ppBuffer is null: E_POINTER).
HRESULT Allocate(DWORD size, XLIVE_PROTECTED_BUFFER** ppBuffer);
// 5017. Frees a buffer Allocate made; anything else (null, a foreign pointer) is left alone.
HRESULT Free(XLIVE_PROTECTED_BUFFER* buffer);

// The byte count of a buffer Allocate made, or false.
bool SizeOf(const XLIVE_PROTECTED_BUFFER* buffer, DWORD* size);

HRESULT GetByte(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, BYTE* value);                         // 5018
HRESULT SetByte(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, BYTE value);                          // 5019
HRESULT GetDword(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, DWORD* value);                       // 5020
HRESULT SetDword(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, DWORD value);                        // 5021
HRESULT GetBytes(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, BYTE* bytes, DWORD count);           // 5294
HRESULT SetBytes(XLIVE_PROTECTED_BUFFER* buffer, DWORD offset, const BYTE* bytes, DWORD count);     // 5295

} // namespace xlive::pbuffer
