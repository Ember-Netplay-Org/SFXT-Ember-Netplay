// The game's Customize editor as Ember drives it (CustomizeEditor.hxx).
#include "CustomizeEditor.hxx"

#include <windows.h>

#include <array>
#include <cstring>
#include <mutex>
#include <utility>

#include "GameLog.hxx"
#include "MemoryReader.hxx"
#include "MenuFlow.hxx"
#include "PaletteIds.hxx"

namespace sfxt::game {

namespace {

// The Customize mode: its ModeEvent's slot 1 runs with `this` at the mode + 0x10; the mode's std::string at +0xE0 is the
// fighter the editor opens on (CharaSelect::Finished writes it, CharaCustomize::Created reads it).
constexpr std::size_t kModeEventBase = 0x10, kModeFighter = 0xE0;
// The editor manager (`this` of its per-frame state): its context, its button guide, the costume and slot it shows.
constexpr std::size_t kManagerContext = 0x18, kManagerGuide = 0x38, kManagerCostume = 0x50, kManagerSlot = 0x54;
// The context: the working colours, the fighter's code (std::string).
constexpr std::size_t kContextWork = 0x00, kContextCode = 0x08;
// The working colours: a std::map<int, Entry*> by `costume * 3 + slot` (its head at +0x18), the shown index, and one
// flag per colour cluster that makes the render pulse it.
constexpr std::size_t kWorkMapHead = 0x18, kWorkIndex = 0x24, kWorkClusterFlags = 0x28;
// Its nodes (MemoryReader.hxx msvc): the int key at msvc::kNodeValue, the entry's pointer after it, the "is nil" byte.
constexpr std::size_t kNodeKey = msvc::kNodeValue, kNodeEntry = 0x10, kNodeIsNil = 0x19;
// An entry: the ten ids the player decided (what the commit saves) and the ten the render draws every frame.
constexpr std::size_t kEntryDecided = 0x24, kEntryPreview = 0x4C;
constexpr std::size_t kBlockBytes = kPaletteClusters * sizeof(std::int32_t);
// The button guide's vtbl[13]: thiscall(guide, page), -1 hides every page (as the editor's purchase dialog does).
constexpr int kGuideShowSlot = 13, kGuideHidden = -1;
constexpr int kMaxDepth = 32;

using EditorFrameFn = int(__thiscall*)(void* manager, int arg);
using ModeStartFn = void*(__thiscall*)(void* modeEvent);

struct EditorState {
	std::mutex lock;
	void* frame = nullptr;          // the trampolines
	void* modeStart = nullptr;
	EditorView view;
	std::array<char, 4> fighter{};  // ChooseFighter's
	std::uint8_t* mode = nullptr;   // the Customize mode started while a fighter was chosen, until ClearFighter
	bool fighterWritten = false;    // the mode's fighter is the chosen one
	const HookSet* hooks = nullptr; // the hooks' transaction
	bool installed = false;         // the flow redirect is in
	bool pictureMode = false;
	bool reopen = false;            // ReopenOnBack
	bool reopenCounted = false;     // the reopen this ReopenOnBack asked for is in EditorView::reopens
};
EditorState s_editor;

template <class T> T& At(void* object, std::size_t offset) {
	return *reinterpret_cast<T*>(static_cast<std::uint8_t*>(object) + offset);
}

// Every entry of the working colours, in key order (bounded: a tree of nine entries).
template <class F> void EachEntry(void* work, F&& f) {
	void* head = At<void*>(work, kWorkMapHead);
	if (!head) return;
	struct Walk {
		F& f;
		void Node(void* node, int depth) {
			if (!node || depth > kMaxDepth || At<std::uint8_t>(node, kNodeIsNil)) return;
			Node(At<void*>(node, msvc::kNodeLeft), depth + 1);
			f(At<int>(node, kNodeKey), At<std::uint8_t*>(node, kNodeEntry));
			Node(At<void*>(node, msvc::kNodeRight), depth + 1);
		}
	} walk{f};
	walk.Node(At<void*>(head, msvc::kNodeParent), 0);
}

// The shown slot's entry (none while the editor has not made it).
std::uint8_t* ShownEntry(void* work) {
	const int shown = At<int>(work, kWorkIndex);
	std::uint8_t* found = nullptr;
	EachEntry(work, [shown, &found](int key, std::uint8_t* entry) {
		if (key == shown) found = entry;
	});
	return found;
}

// The picture's presentation: no cluster pulses, the shown slot in its decided colours and, after the editor's frame
// (a costume's load builds the guide again), no button guide.
void Quiet(void* manager, void* work, bool hideGuide) {
	std::memset(static_cast<std::uint8_t*>(work) + kWorkClusterFlags, 0, kPaletteClusters);
	if (std::uint8_t* entry = ShownEntry(work)) std::memcpy(entry + kEntryPreview, entry + kEntryDecided, kBlockBytes);
	if (void* guide = At<void*>(manager, kManagerGuide); guide && hideGuide)
		reinterpret_cast<void(__thiscall*)(void*, int)>((*static_cast<void***>(guide))[kGuideShowSlot])(guide, kGuideHidden);
}

// The shown slot's decided ids, when the editor holds valid ones.
std::optional<Palette> ShownDecided(void* work) {
	const std::uint8_t* entry = work ? ShownEntry(work) : nullptr;
	if (!entry) return std::nullopt;
	std::int32_t ids[kPaletteClusters];
	std::memcpy(ids, entry + kEntryDecided, kBlockBytes);
	Palette palette{};
	for (std::size_t i = 0; i < kPaletteClusters; ++i) {
		if (ids[i] < 0 || ids[i] > kMaxPaletteId) return std::nullopt;
		palette[i] = static_cast<std::uint8_t>(ids[i]);
	}
	return palette;
}

int __fastcall EditorFrameDetour(void* manager, void*, int arg) {
	EditorState& e = s_editor;
	void* context = At<void*>(manager, kManagerContext);
	void* work = context ? At<void*>(context, kContextWork) : nullptr;
	bool picture;
	{
		std::lock_guard<std::mutex> hold(e.lock);
		picture = e.pictureMode;
	}
	if (work && picture) Quiet(manager, work, false);
	const int result = reinterpret_cast<EditorFrameFn>(e.frame)(manager, arg);
	if (work && picture) Quiet(manager, work, true);
	const std::optional<Palette> decided = ShownDecided(work);
	std::lock_guard<std::mutex> hold(e.lock);
	e.view.decided = decided;
	++e.view.frames;
	e.view.fighter = context ? msvc::ReadShortString(ProcessMemory(), reinterpret_cast<std::uintptr_t>(context) + kContextCode).value_or("") : std::string();
	e.view.costume = At<int>(manager, kManagerCostume);
	e.view.slot = At<int>(manager, kManagerSlot);
	return result;
}

// The mode's start: noted while a fighter is chosen, for its first step (EditorRow).
void* __fastcall ModeStartDetour(void* modeEvent, void*) {
	EditorState& e = s_editor;
	{
		std::lock_guard<std::mutex> hold(e.lock);
		e.mode = e.fighter[0] ? static_cast<std::uint8_t*>(modeEvent) - kModeEventBase : nullptr;
		e.fighterWritten = false;
	}
	return reinterpret_cast<ModeStartFn>(e.modeStart)(modeEvent);
}

bool IsModeStart(const FlowRowName& asked) {
	return asked.state == "CustomizeChara" && asked.message == "Init";
}
bool IsEditorBack(const FlowRowName& asked) {
	return asked.state == "CustomizeCharaMenu" && asked.message == "CharaSelect";
}

// A mode started while a fighter is chosen has no select: its first step is the select's way into the editor, and the
// editor's Back is the select's way out of the mode, or its way into the editor again while ReopenOnBack is on. A lookup:
// the game may ask again for the same step.
std::optional<FlowRowName> EditorRow(const FlowRowName& asked) {
	EditorState& e = s_editor;
	std::lock_guard<std::mutex> hold(e.lock);
	if (!e.mode) return std::nullopt;
	if (IsModeStart(asked)) return FlowRowName{"Menu", "CustomizeCharaSelect", "Transit"};
	if (IsEditorBack(asked)) return FlowRowName{e.reopen ? "Menu" : "Terminal", "CustomizeCharaSelect", "Transit"};
	return std::nullopt;
}

// The way into the editor taken: the mode's fighter is the chosen one, as the select's confirm would have left it (the
// mode's std::string, three letters fit its own buffer or the one it holds).
void EditorRowTaken(const FlowRowName& asked) {
	EditorState& e = s_editor;
	if (IsEditorBack(asked)) {
		bool reopened;
		{
			std::lock_guard<std::mutex> hold(e.lock);
			// EditorRow gave the way into the editor (it stays on until Ember turns it off): counted once however often
			// the game is given the row.
			reopened = e.mode && e.reopen && !std::exchange(e.reopenCounted, true);
			if (reopened) ++e.view.reopens;
		}
		if (reopened) GameLog("costumes: the editor's Back opens the editor again (its picture)");
		return;
	}
	if (!IsModeStart(asked)) return;
	std::array<char, 4> fighter;
	std::uint32_t capacity = 0, size = 0;
	bool written = false;
	{
		std::lock_guard<std::mutex> hold(e.lock);
		if (!e.mode || std::exchange(e.fighterWritten, true)) return;
		std::uint8_t* code = e.mode + kModeFighter;
		capacity = At<std::uint32_t>(code, msvc::kStringCapacity);
		size = At<std::uint32_t>(code, msvc::kStringSize);
		char* text = capacity >= msvc::kStringSso ? At<char*>(code, 0) : reinterpret_cast<char*>(code);
		// A std::string as the exe lays one out: at least its own buffer's room, its size within it, its text somewhere.
		written = capacity >= msvc::kStringSso - 1 && size <= capacity && text;
		if (written) {
			std::memcpy(text, e.fighter.data(), 4); // three letters and the end
			At<std::uint32_t>(code, msvc::kStringSize) = 3;
		}
		fighter = e.fighter;
	}
	if (written) GameLog("costumes: Customize opens the editor on %s, no select", fighter.data());
	else GameLog("costumes: the Customize mode's fighter is not a string (size %u, capacity %u): the editor opens as the game left it", size, capacity);
}

} // namespace

void InstallCustomizeEditor(HookSet& hooks, const BattleAddresses& a, const void* image) {
	EditorState& e = s_editor;
	e.frame = Resolve(a.costume.editorFrame.va, image);
	e.modeStart = Resolve(a.costume.modeStart.va, image);
	hooks.Attach(&e.frame, reinterpret_cast<void*>(&EditorFrameDetour), "costume.editorFrame", a.costume.editorFrame.prologue);
	hooks.Attach(&e.modeStart, reinterpret_cast<void*>(&ModeStartDetour), "costume.modeStart", a.costume.modeStart.prologue);
	const bool installed = AddFlowRedirect({&EditorRow, &EditorRowTaken});
	if (!installed) GameLog("costumes: the flow redirect is not in: no visits to the editor");
	std::lock_guard<std::mutex> hold(e.lock);
	e.hooks = &hooks;
	e.installed = installed;
}

bool EditorVisitsAvailable() {
	std::lock_guard<std::mutex> hold(s_editor.lock);
	return s_editor.installed && s_editor.hooks && s_editor.hooks->Committed();
}

void ChooseFighter(std::string_view code) {
	std::lock_guard<std::mutex> hold(s_editor.lock);
	s_editor.fighter = {};
	s_editor.mode = nullptr;
	s_editor.fighterWritten = false;
	if (code.size() == 3) std::memcpy(s_editor.fighter.data(), code.data(), 3);
}

void ClearFighter() {
	ChooseFighter({});
}

EditorView Editor() {
	std::lock_guard<std::mutex> hold(s_editor.lock);
	return s_editor.view;
}

void ReopenOnBack(bool on) {
	std::lock_guard<std::mutex> hold(s_editor.lock);
	s_editor.reopen = on;
	if (!on) s_editor.reopenCounted = false;
}

void SetPictureMode(bool on) {
	std::lock_guard<std::mutex> hold(s_editor.lock);
	s_editor.pictureMode = on;
}

} // namespace sfxt::game
