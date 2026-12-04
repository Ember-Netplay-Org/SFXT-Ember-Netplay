// Ember's hitbox viewer over SFxT's Training (SfxtHitboxes.hxx).
#include "ember/SfxtHitboxes.hxx"

#include <algorithm>

namespace sfxte {

namespace {

namespace training = sf4e::training;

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

training::BoxView HitboxesOf(const sfxt::game::FighterFrames& fighters) {
	training::BoxView view;
	if (!fighters.camera.valid || fighters.boxes.empty()) return view;
	view.valid = true;
	ViewAtDepth(fighters.camera.view, fighters.boxes.front().z, view.view);
	std::copy(fighters.camera.projection.begin(), fighters.camera.projection.end(), view.projection);
	for (const sfxt::game::WorldBox& box : fighters.boxes) {
		const float left = box.x, right = box.x + box.width, bottom = box.y, top = box.y + box.height;
		view.boxes.push_back({{left, right, right, left}, {bottom, bottom, top, top}, KindOf(box), box.side});
	}
	return view;
}

} // namespace sfxte
