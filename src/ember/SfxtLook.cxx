#include "ember/SfxtLook.hxx"

#include <algorithm>

namespace sfxte::looks {

bool ValidPalette(const Palette& palette)
{
	return std::all_of(palette.begin(), palette.end(), [](std::uint8_t id) { return id <= kMaxPaletteId; });
}

bool PaletteFits(int colour, const Palette& palette)
{
	if (CustomSlotOf(colour)) return ValidPalette(palette);
	return palette == Palette{};
}

const char* CostumeName(int costume)
{
	switch (costume) {
	case static_cast<int>(Costume::Original): return "Original";
	case static_cast<int>(Costume::Swap): return "Swap";
	case static_cast<int>(Costume::Alternate): return "Alternate";
	}
	return "?";
}

} // namespace sfxte::looks
