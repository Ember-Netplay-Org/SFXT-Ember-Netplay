#pragma once

// The local Start edge is a request, never a local jump. Everyone sends which
// scene they can skip, so even a player who never presses waits for the real
// words on the deciding frame (ConfirmedPrompts.hxx). No votes during play.

#include "SfxtInput.hxx"

#include <cstdint>

namespace sfxt::netplay {

enum class Scene : std::uint32_t { None = 0, Intro = 1u << 1, Floor = 1u << 2 };
constexpr std::uint32_t kSceneBits = static_cast<std::uint32_t>(Scene::Intro) | static_cast<std::uint32_t>(Scene::Floor);
constexpr std::uint32_t kStartRequest = 1u;

constexpr std::uint32_t SceneWord(Scene scene, bool pressed)
{
	return scene == Scene::None ? 0u : static_cast<std::uint32_t>(scene) | (pressed ? kStartRequest : 0u);
}

// Keep a short tap through stalls and input delay. Leaving the scene (including
// going back to the fight) retires it, even if Start is still held.
class SceneRequest {
public:
	Scene Current() const { return scene_; }
	std::uint32_t Sample(Scene scene, bool pressed) {
		if (scene != scene_) requested_ = false;
		scene_ = scene;
		requested_ = scene != Scene::None && (requested_ || pressed);
		return SceneWord(scene, requested_);
	}
private:
	Scene scene_ = Scene::None;
	bool requested_ = false;
};

// A single player can skip. All machines must be in the same scene, not all
// pressing Start. With any scene word missing, even a stale positive guess
// for the other players cannot decide a skip on that machine.
constexpr Scene RequestedSkip(const FrameInputs& inputs)
{
	const auto scene = static_cast<Scene>(inputs.machine[0].prompt & kSceneBits);
	if (scene != Scene::Intro && scene != Scene::Floor) return Scene::None;
	bool pressed = false;
	for (const auto& machine : Playing(inputs)) {
		if ((machine.prompt & kSceneBits) != static_cast<std::uint32_t>(scene)) return Scene::None;
		pressed |= (machine.prompt & kStartRequest) != 0;
	}
	return pressed ? scene : Scene::None;
}

} // namespace sfxt::netplay
