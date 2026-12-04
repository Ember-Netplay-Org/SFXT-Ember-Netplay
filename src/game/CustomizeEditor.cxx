// The game's Customize editor as Ember drives it (CustomizeEditor.hxx).
#include "CustomizeEditor.hxx"

#include <windows.h>

#include <array>
#include <cstring>
#include <mutex>
#include <utility>

#include "GameLog.hxx"
#include "MemoryReader.hxx"
#include "PaletteIds.hxx"

namespace sfxt::game {

namespace {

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
constexpr int kNoCostume = -1;

using EditorFrameFn = int(__thiscall*)(void* manager, int arg);
using ShowCostumeFn = void(__thiscall*)(void* manager, int costume, int slot);

// The button guide is hidden over this many editor frames after picture mode starts or a costume is shown: the costume's
// load may build it again.
constexpr int kGuideHideFrames = 30;

struct EditorState {
	std::mutex lock;
	void* frame = nullptr;          // the trampoline
	std::uintptr_t showCostume = 0; // the manager's vtbl[0]
	EditorView view;
	std::array<char, 4> fighter{};  // ChooseFighter's
	std::uint32_t handedOver = 0;
	int askedCostume = kNoCostume, askedSlot = 0;
	bool pictureMode = false;
	bool restore = false;           // SetPictureMode(false): put the previews back on the next frame
	int guideFrames = 0;            // frames left to hide the button guide on
};
EditorState s_editor;
void* s_selectedCode = nullptr;     // the trampoline the naked detour calls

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

// The pictures' presentation: no cluster pulses, no button guide, the shown slot in the costume's own colours.
void Quiet(void* manager, void* work, bool hideGuide) {
	std::memset(static_cast<std::uint8_t*>(work) + kWorkClusterFlags, 0, kPaletteClusters);
	const int shown = At<int>(work, kWorkIndex);
	EachEntry(work, [shown](int key, std::uint8_t* entry) {
		if (key == shown && entry) std::memset(entry + kEntryPreview, 0, kBlockBytes);
	});
	if (void* guide = At<void*>(manager, kManagerGuide); guide && hideGuide)
		reinterpret_cast<void(__thiscall*)(void*, int)>((*static_cast<void***>(guide))[kGuideShowSlot])(guide, kGuideHidden);
}

void RestorePreviews(void* work) {
	EachEntry(work, [](int, std::uint8_t* entry) {
		if (entry) std::memcpy(entry + kEntryPreview, entry + kEntryDecided, kBlockBytes);
	});
}

int __fastcall EditorFrameDetour(void* manager, void*, int arg) {
	EditorState& e = s_editor;
	void* context = At<void*>(manager, kManagerContext);
	void* work = context ? At<void*>(context, kContextWork) : nullptr;
	int costume, slot;
	bool picture, restore, hideGuide;
	{
		std::lock_guard<std::mutex> hold(e.lock);
		costume = std::exchange(e.askedCostume, kNoCostume);
		slot = e.askedSlot;
		picture = e.pictureMode;
		restore = std::exchange(e.restore, false);
		if (costume != kNoCostume && picture) e.guideFrames = kGuideHideFrames;
		hideGuide = picture && e.guideFrames > 0;
		if (hideGuide) --e.guideFrames;
	}
	const bool ours = (*static_cast<std::uintptr_t**>(manager))[0] == e.showCostume;
	if (costume != kNoCostume && ours) {
		GameLog("costumes: the editor shows costume %d, slot %d", costume + 1, slot + 1);
		reinterpret_cast<ShowCostumeFn>(e.showCostume)(manager, costume, slot);
	} else if (costume != kNoCostume) {
		GameLog("costumes: the editor's manager is not the one mapped (vtbl[0] %p): no costume shown",
			reinterpret_cast<void*>((*static_cast<std::uintptr_t**>(manager))[0]));
	}
	if (work && restore) RestorePreviews(work);
	if (work && picture) Quiet(manager, work, false);
	const int result = reinterpret_cast<EditorFrameFn>(e.frame)(manager, arg);
	if (work && picture) Quiet(manager, work, hideGuide);
	std::lock_guard<std::mutex> hold(e.lock);
	++e.view.frames;
	e.view.fighter = context ? msvc::ReadShortString(ProcessMemory(), reinterpret_cast<std::uintptr_t>(context) + kContextCode).value_or("") : std::string();
	e.view.costume = At<int>(manager, kManagerCostume);
	e.view.slot = At<int>(manager, kManagerSlot);
	return result;
}

// After the game's own: the std::string at `out` names the chosen fighter instead, while one is chosen.
void __stdcall HandOverFighter(std::uint8_t* out) {
	EditorState& e = s_editor;
	std::lock_guard<std::mutex> hold(e.lock);
	if (!e.fighter[0]) return;
	const std::uint32_t capacity = At<std::uint32_t>(out, msvc::kStringCapacity);
	char* text = capacity >= msvc::kStringSso ? At<char*>(out, 0) : reinterpret_cast<char*>(out);
	std::memcpy(text, e.fighter.data(), 4); // three letters and the end
	At<std::uint32_t>(out, msvc::kStringSize) = 3;
	++e.handedOver;
	GameLog("costumes: the select hands the editor %s", e.fighter.data());
}

// usercall: eax the select's model, esi the std::string the code goes into; the result in eax. The game's own runs first.
__declspec(naked) void SelectedCodeDetour() {
	__asm {
		push esi
		call dword ptr [s_selectedCode]
		pop esi
		push eax
		push ecx
		push edx
		push esi
		call HandOverFighter
		pop edx
		pop ecx
		pop eax
		ret
	}
}

} // namespace

void InstallCustomizeEditor(HookSet& hooks, const BattleAddresses& a, const void* image) {
	EditorState& e = s_editor;
	e.frame = Resolve(a.costume.editorFrame.va, image);
	s_selectedCode = Resolve(a.costume.selectedCode.va, image);
	e.showCostume = reinterpret_cast<std::uintptr_t>(Resolve(a.costume.editorCostume.va, image));
	hooks.Attach(&e.frame, reinterpret_cast<void*>(&EditorFrameDetour), "costume.editorFrame", a.costume.editorFrame.prologue);
	hooks.Attach(&s_selectedCode, reinterpret_cast<void*>(&SelectedCodeDetour), "costume.selectedCode", a.costume.selectedCode.prologue);
}

void ChooseFighter(std::string_view code) {
	std::lock_guard<std::mutex> hold(s_editor.lock);
	s_editor.fighter = {};
	if (code.size() == 3) std::memcpy(s_editor.fighter.data(), code.data(), 3);
}

void ClearFighter() {
	ChooseFighter({});
}

std::uint32_t FightersHandedOver() {
	std::lock_guard<std::mutex> hold(s_editor.lock);
	return s_editor.handedOver;
}

EditorView Editor() {
	std::lock_guard<std::mutex> hold(s_editor.lock);
	return s_editor.view;
}

void ShowCostume(int costume, int slot) {
	std::lock_guard<std::mutex> hold(s_editor.lock);
	s_editor.askedCostume = costume;
	s_editor.askedSlot = slot;
}

void SetPictureMode(bool on) {
	std::lock_guard<std::mutex> hold(s_editor.lock);
	if (s_editor.pictureMode && !on) s_editor.restore = true;
	if (!s_editor.pictureMode && on) s_editor.guideFrames = kGuideHideFrames;
	s_editor.pictureMode = on;
}

} // namespace sfxt::game
