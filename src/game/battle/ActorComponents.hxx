#pragma once

// An actor's components as the game keeps them: XG::SFTK::Actor +0x38 is a std::vector<shared_ptr<Component>>
// {first, last, end} of 8-byte entries {component, control}, which XG::SFTK::Actor::vf1 (the update every actor
// shares) walks. Reads game memory (or a test's copy of it); calls nothing. Includes: the standard library.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sfxt::game::actor_components {

constexpr std::size_t kVector = 0x38, kEntry = 8;
constexpr std::size_t kMostComponents = 64; // more than this is not a component vector

template <class T> T Word(std::uintptr_t base, std::size_t offset) {
	T value;
	std::memcpy(&value, reinterpret_cast<const void*>(base + offset), sizeof value);
	return value;
}

// visit(component) for every component of `actor`. False when the words at +0x38 are not such a vector (nothing visited).
template <class F> bool ForEachComponent(std::uintptr_t actor, F&& visit) {
	const auto first = Word<std::uintptr_t>(actor, kVector), last = Word<std::uintptr_t>(actor, kVector + 4);
	if (last < first || (last - first) % kEntry || (last - first) / kEntry > kMostComponents) return false;
	for (std::uintptr_t entry = first; entry < last; entry += kEntry)
		if (const auto component = Word<std::uintptr_t>(entry, 0)) visit(component);
	return true;
}

// visit(component) for every component of `actor` whose vftable is `vtable`. False when the words at +0x38 are not
// such a vector (nothing visited).
template <class F> bool ForEachOfClass(std::uintptr_t actor, std::uintptr_t vtable, F&& visit) {
	return ForEachComponent(actor, [&](std::uintptr_t component) {
		if (Word<std::uintptr_t>(component, 0) == vtable) visit(component);
	});
}

// The first component of `actor` whose vftable is `vtable`; 0 without one.
inline std::uintptr_t FirstOfClass(std::uintptr_t actor, std::uintptr_t vtable) {
	std::uintptr_t found = 0;
	ForEachOfClass(actor, vtable, [&found](std::uintptr_t component) {
		if (!found) found = component;
	});
	return found;
}

} // namespace sfxt::game::actor_components
