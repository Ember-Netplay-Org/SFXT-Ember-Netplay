#include "ember/SfxtLook.hxx"

namespace sfxte::looks {

bool PaletteFits(int colour, const Palette& palette)
{
	if (CustomSlotOf(colour)) return sfxt::game::ValidPalette(palette);
	return palette == Palette{};
}

std::string ColourName(int colour)
{
	if (const std::optional<int> slot = CustomSlotOf(colour)) return "Custom " + std::to_string(*slot + 1);
	return colour == static_cast<int>(Colour::Second) ? "Second colours" : "Own colours";
}

} // namespace sfxte::looks
