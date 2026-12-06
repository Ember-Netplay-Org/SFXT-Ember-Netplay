// The game's error box, made visible and logged (GameErrorBox.hxx).
#include "GameErrorBox.hxx"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace sfxt::game {

namespace {

using ErrorBoxFn = int(__thiscall*)(void* game);
ErrorBoxFn s_errorBox;
ErrorLog s_log;
// The app object's offsets the box's own code reads (PortAddresses errors).
std::uint32_t s_window, s_text, s_caption, s_code;

// The game's text is UTF-16 and short ("Failed resetting the Direct3D device."): one line, cut if it is longer.
void Note(long code, const wchar_t* text)
{
	char utf8[512] = "";
	WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, static_cast<int>(sizeof utf8), nullptr, nullptr);
	char line[640];
	std::snprintf(line, sizeof line, "game: error %ld: %s", code, utf8);
	if (s_log) s_log(line);
}

// The game's box as Ember shows it: the same text, without an owner (a minimised game cannot hide it) and in front of
// everything, after minimising the game's own window so the error is what the player sees. The game's method is thiscall:
// the app object arrives in ecx (the first argument of a fastcall), and its one stack argument list is empty.
int __fastcall ErrorBox(void* game, void*)
{
	const auto at = static_cast<const std::uint8_t*>(game);
	HWND window = nullptr;
	std::memcpy(&window, at + s_window, sizeof window);
	const auto* text = reinterpret_cast<const wchar_t*>(at + s_text);
	const auto* caption = reinterpret_cast<const wchar_t*>(at + s_caption);
	long code = 0;
	std::memcpy(&code, at + s_code, sizeof code);
	Note(code, text);
	if (window) ShowWindow(window, SW_MINIMIZE);
	return MessageBoxW(nullptr, text, caption, MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
}

} // namespace

void AttachErrorBox(HookSet& hooks, const PortAddresses::Errors& table, ErrorLog log, const void* image)
{
	s_log = log;
	s_window = table.window;
	s_text = table.text;
	s_caption = table.caption;
	s_code = table.code;
	s_errorBox = reinterpret_cast<ErrorBoxFn>(Resolve(table.errorBox.va, image));
	hooks.Attach(reinterpret_cast<void**>(&s_errorBox), reinterpret_cast<void*>(&ErrorBox), "errors.errorBox",
		table.errorBox.prologue);
}

} // namespace sfxt::game
