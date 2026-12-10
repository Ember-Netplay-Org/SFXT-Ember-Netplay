// The game's display mode as Ember's Borderless keeps it (DisplayMode.hxx).
#include "DisplayMode.hxx"

#include <cstdint>
#include <cstring>

namespace sfxt::game {

namespace {

using AppFn = int(__stdcall*)(void* app);
AppFn s_update;
AppFn s_save;
RequestRule* s_requested;
SaveRule* s_saved;
PortAddresses::Display s_table; // the app object's words the hooks read, as the table says them

std::int32_t ReadWord(const void* app, std::uint32_t offset)
{
	std::int32_t word = 0;
	std::memcpy(&word, static_cast<const std::uint8_t*>(app) + offset, sizeof word);
	return word;
}

void WriteWord(void* app, std::uint32_t offset, std::int32_t word)
{
	std::memcpy(static_cast<std::uint8_t*>(app) + offset, &word, sizeof word);
}

// The display update's entry: the request it is about to read, as the caller holds it. The words are written only when
// the caller changed the request, so the game's own values stay as they were otherwise.
int __stdcall Update(void* app)
{
	const ModeRequest request{ReadWord(app, s_table.fullScreen) != 0, ReadWord(app, s_table.pending) != 0};
	if (const ModeRequest held = s_requested(request); held != request) {
		WriteWord(app, s_table.fullScreen, held.fullScreen ? 1 : 0);
		WriteWord(app, s_table.pending, held.pending ? 1 : 0);
	}
	return s_update(app);
}

// The config save: DISPLAY/FullScreen from the caller, the mode's word back once the file is written. As in Update, the
// word is written only when the caller's value differs from it.
int __stdcall Save(void* app)
{
	const std::int32_t modes = ReadWord(app, s_table.fullScreen);
	const bool saved = s_saved(modes != 0);
	if (saved == (modes != 0)) return s_save(app);
	WriteWord(app, s_table.fullScreen, saved ? 1 : 0);
	const int result = s_save(app);
	WriteWord(app, s_table.fullScreen, modes);
	return result;
}

} // namespace

void AttachDisplayMode(HookSet& hooks, const PortAddresses::Display& table, RequestRule& requested, SaveRule& saved,
	const void* image)
{
	s_table = table;
	s_requested = &requested;
	s_saved = &saved;
	s_update = reinterpret_cast<AppFn>(Resolve(table.update.va, image));
	s_save = reinterpret_cast<AppFn>(Resolve(table.saveConfig.va, image));
	hooks.Attach(reinterpret_cast<void**>(&s_update), reinterpret_cast<void*>(&Update), "display.update", table.update.prologue);
	hooks.Attach(reinterpret_cast<void**>(&s_save), reinterpret_cast<void*>(&Save), "display.saveConfig", table.saveConfig.prologue);
}

} // namespace sfxt::game
