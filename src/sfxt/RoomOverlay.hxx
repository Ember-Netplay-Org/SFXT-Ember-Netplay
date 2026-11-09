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
// Between NewFrame and Render: the room's model (room::Present's view); what the player asked for, for room::Carry.
// The START package calls it in place of Draw and DrawNative once the sidecar runs the room's model.
std::vector<ui::TableAction> DrawTable(const ui::TableView& view);
// Between NewFrame and Render: the legacy forced room, when the room is not the native one (NativeRoom, Sfxt.hxx). Its
// stages are the room model's (room::Stages, which RoomStages returns), so `stages` is not read.
std::vector<ui::Action> Draw(const ui::RoomView& view, const std::vector<std::string>& stages);
// Between NewFrame and Render, in Draw's place while NativeRoom(): the native room (NativeRoom.hxx) from EmberNet, the
// bridge and the public room list (ListedRoomsNow). It carries out its actions itself, so there is nothing to hand back.
void DrawNative();
// The device is going away (the sidecar shuts the DX9 backend down).
void Release();
} }
