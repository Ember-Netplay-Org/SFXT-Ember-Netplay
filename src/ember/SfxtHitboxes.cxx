// Ember's hitbox viewer over SFxT's Training (SfxtHitboxes.hxx).
#include "ember/SfxtHitboxes.hxx"

#include "training/HitBoxes.hxx"
#include "ui/HitboxOverlay.hxx"

#include <algorithm>

namespace sfxte {

namespace {

namespace training = sf4e::training;

// The last update's boxes as the overlay takes them.
training::BoxView s_view;

// The fight's plane is at the depth z: the overlay projects points of z = 0, so the view is moved by z first (a point is
// multiplied from the left: the translation's row comes first).
void ViewAtDepth(const std::array<float, 16>& view, float z, float (&out)[16]) {
	std::copy(view.begin(), view.end(), out);
	for (int column = 0; column < 4; ++column) out[12 + column] += z * view[8 + column];
}

training::BoxKind KindOf(const sfxt::game::WorldBox& box) {
	if (!box.attack) return training::BoxKind::Hurt;
	return box.kind == sfxt::game::kNoAttackKind ? training::BoxKind::Proximity : training::BoxKind::Hit;
}

} // namespace

void ReadHitboxes(const sfxt::game::FighterFrames& fighters) {
	s_view = {};
	if (!fighters.camera.valid || fighters.boxes.empty()) return;
	s_view.valid = true;
	ViewAtDepth(fighters.camera.view, fighters.boxes.front().z, s_view.view);
	std::copy(fighters.camera.projection.begin(), fighters.camera.projection.end(), s_view.projection);
	for (const sfxt::game::WorldBox& box : fighters.boxes) {
		const float left = box.x, right = box.x + box.width, bottom = box.y, top = box.y + box.height;
		s_view.boxes.push_back({{left, right, right, left}, {bottom, bottom, top, top}, KindOf(box), box.side});
	}
}

void ForgetHitboxes() {
	s_view = {};
}

void DrawHitboxes() {
	sf4e::ui::DrawHitboxOverlay(s_view, sf4e::ui::HitboxOverlayParts{});
}

} // namespace sfxte
