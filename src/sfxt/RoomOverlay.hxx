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
// Between NewFrame and Render. With Ember's xlive.dll (EmberNet) it draws the native room instead, carries out its
// actions itself (NativeRoom.hxx) and hands back none: `view` then only lends its public room list.
std::vector<ui::Action> Draw(const ui::RoomView& view, const std::vector<std::string>& stages);
// The device is going away (the sidecar shuts the DX9 backend down).
void Release();
} }
