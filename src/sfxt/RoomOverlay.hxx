#pragma once
// The room screen (ui/RoomScreen) over the game: Ember's V2 theme and prompt
// art on the sidecar's D3D9 device, and the game's menu pads as the menus'
// pad input. The sidecar owns the ImGui context and frame; this draws one
// RoomView per frame and hands back what the player asked for.
#include "ui/RoomScreen.hxx"
#include <d3d9.h>
#include <string>
#include <vector>

namespace sfxt { namespace overlay {
// Between frames, before ImGui::NewFrame, on every frame the room is open:
// (re)loads the art for `device` and sizes the theme to `height`.
void Prepare(IDirect3DDevice9* device, float height);
// Between NewFrame and Render: the forced room, when the room is not the native one (NativeRoom, Sfxt.hxx).
std::vector<ui::Action> Draw(const ui::RoomView& view, const std::vector<std::string>& stages);
// Between NewFrame and Render, in Draw's place while NativeRoom(): SF4 Ember's Online Play UI (its shell: Online play,
// Create, Join, Public rooms, the room board, Settings) over this machine's Ember room (RoomLink.hxx), the bridge and
// the public room list. It carries out its presses itself, so there is nothing to hand back.
void DrawNative();
// The same screens with no input, over the game's menus while FLOW walks them for the room (roomlink::Curtain): the
// netcode side draws it (overlay closed, the game's menu pads FLOW's) so the player sees Ember's UI only. With `input`
// (BETA3: the room board open over the game's Endless lobby) it is DrawNative, opaque: the player's presses count.
void DrawCurtain(bool input);
// The device is going away (the sidecar shuts the DX9 backend down).
void Release();
} }
