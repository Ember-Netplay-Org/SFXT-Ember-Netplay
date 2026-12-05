// SFxT Ember's menu backdrop pictures (SfxtBackdrop.hxx).
#include "ember/SfxtBackdrop.hxx"

namespace sfxte::backdrop {

namespace {

// The stage paintings fill 1024 by 960 of their 1024 by 1024 texture; the rest is black.
constexpr float kPaintedHeight = 960.f / 1024.f;

} // namespace

const sf4e::movie_frames::Catalog& Catalog()
{
	static const sf4e::movie_frames::Catalog catalog = {
		// The stills: each stage's painting from the battle's comment screen (resource/CMN/ui/battle/comment/bg), read
		// at run time and never repackaged. They hold the screen alone where the movies cannot be decoded (Windows N,
		// Wine without its WMV decoder).
		{
			{"resource/CMN/ui/battle/comment/bg/ANT.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // an Antarctic base, a hovercraft
			{"resource/CMN/ui/battle/comment/bg/BFU.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // a steel mill
			{"resource/CMN/ui/battle/comment/bg/DET.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // a night lot of decorated trucks
			{"resource/CMN/ui/battle/comment/bg/ELV.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // a lift shaft over an aquarium
			{"resource/CMN/ui/battle/comment/bg/HFP.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // a skate ramp in the sun
			{"resource/CMN/ui/battle/comment/bg/JUR.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // dinosaurs in a jungle
			{"resource/CMN/ui/battle/comment/bg/MAD.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // a night street of lanterns
			{"resource/CMN/ui/battle/comment/bg/MSR.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // temple roofs in autumn
			{"resource/CMN/ui/battle/comment/bg/PDB.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // the box's red crater
			{"resource/CMN/ui/battle/comment/bg/TRN.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // the training room
			{"resource/CMN/ui/battle/comment/bg/UWZ.emz", "stage_bg.dds", 1.f, kPaintedHeight}, // a wrecked robot in a ruined street
		},
		// Chosen from contact sheets of every prologue (a frame each 3 s) and the opening (2026-12-05): the painted
		// scenes, the fighters' poses and the pairs; no lettering, no fades, no face filling the screen, half a second
		// past a sheet's time. The prologues open on the same Pandora's box sequence, kept a few times at most. No
		// ending (stream/CMN/movie/ending), ever. Kate may trim it; the tests keep it to the rules.
		{
			{"stream/CMN/movie/opening/xop_01.wmv", 22500}, // a burning tower over a smoky city at night
			{"stream/CMN/movie/opening/xop_01.wmv", 100500}, // a figure on an ice shelf in blue light
			{"stream/CMN/movie/opening/xop_01.wmv", 109500}, // an icy plain, a figure small from behind
			{"stream/CMN/movie/opening/xop_01.wmv", 118500}, // a white glacier wall, a tiny figure on top
			{"stream/CMN/movie/opening/xop_01.wmv", 133500}, // misty cliffs, a figure small
			{"stream/CMN/movie/opening/xop_01.wmv", 148500}, // crystal spires over a ruined city, storm sky
			{"stream/CMN/movie/prologue/xpl_01.wmv", 4500}, // full moon in blue clouds
			{"stream/CMN/movie/prologue/xpl_01.wmv", 16500}, // Ryu under a pale sky
			{"stream/CMN/movie/prologue/xpl_01.wmv", 40500}, // Ken against a night sky
			{"stream/CMN/movie/prologue/xpl_01.wmv", 46500}, // Ryu and Ken in lightning
			{"stream/CMN/movie/prologue/xpl_02.wmv", 7500}, // night skyline under a violet sky
			{"stream/CMN/movie/prologue/xpl_02.wmv", 49500}, // Chun-Li and Cammy over the neon city
			{"stream/CMN/movie/prologue/xpl_03.wmv", 13500}, // snowy mountain range at night
			{"stream/CMN/movie/prologue/xpl_03.wmv", 16500}, // Abel on a dark plain
			{"stream/CMN/movie/prologue/xpl_03.wmv", 52500}, // Guile and Abel in the rain
			{"stream/CMN/movie/prologue/xpl_04.wmv", 19500}, // Sagat in the jungle
			{"stream/CMN/movie/prologue/xpl_04.wmv", 58500}, // Sagat and Dhalsim under a warm sky
			{"stream/CMN/movie/prologue/xpl_05.wmv", 58500}, // a pair leaping through ink streaks
			{"stream/CMN/movie/prologue/xpl_06.wmv", 1500}, // a meteor over snowy mountains
			{"stream/CMN/movie/prologue/xpl_06.wmv", 25500}, // Hugo in the rubble
			{"stream/CMN/movie/prologue/xpl_06.wmv", 40500}, // Hugo and Poison in neon streaks
			{"stream/CMN/movie/prologue/xpl_07.wmv", 31500}, // Zangief in a sunlit container yard
			{"stream/CMN/movie/prologue/xpl_07.wmv", 55500}, // a pair in the container yard at sunset
			{"stream/CMN/movie/prologue/xpl_08.wmv", 16500}, // a fighter in blue light
			{"stream/CMN/movie/prologue/xpl_08.wmv", 22500}, // a figure in pink light
			{"stream/CMN/movie/prologue/xpl_08.wmv", 46500}, // a pair in blue and pink light
			{"stream/CMN/movie/prologue/xpl_09.wmv", 64500}, // Juri against a pink sky
			{"stream/CMN/movie/prologue/xpl_09.wmv", 76500}, // Bison and Juri, screens behind
			{"stream/CMN/movie/prologue/xpl_10.wmv", 31500}, // Akuma on a stormy shore
			{"stream/CMN/movie/prologue/xpl_11.wmv", 10500}, // a pink room, a television
			{"stream/CMN/movie/prologue/xpl_11.wmv", 19500}, // Mega Man under a night moon
			{"stream/CMN/movie/prologue/xpl_11.wmv", 28500}, // a figure over green hills
			{"stream/CMN/movie/prologue/xpl_12.wmv", 34500}, // Blanka by a wooden shack
			{"stream/CMN/movie/prologue/xpl_12.wmv", 46500}, // Sakura and Blanka on a street
			{"stream/CMN/movie/prologue/xpl_13.wmv", 19500}, // a brick alley, a fighter small
			{"stream/CMN/movie/prologue/xpl_13.wmv", 49500}, // a pair in a brick alley
			{"stream/CMN/movie/prologue/xpl_14.wmv", 7500}, // a sunny meadow, petals
			{"stream/CMN/movie/prologue/xpl_14.wmv", 13500}, // Dudley in a garden
			{"stream/CMN/movie/prologue/xpl_14.wmv", 22500}, // Elena with petals
			{"stream/CMN/movie/prologue/xpl_14.wmv", 28500}, // a sunlit forest glade
			{"stream/CMN/movie/prologue/xpl_14.wmv", 49500}, // Dudley and Elena in a garden
			{"stream/CMN/movie/prologue/xpl_15.wmv", 37500}, // Nina in green light
			{"stream/CMN/movie/prologue/xpl_15.wmv", 46500}, // a figure before a screen of waves
			{"stream/CMN/movie/prologue/xpl_15.wmv", 52500}, // a pair before a screen of waves
			{"stream/CMN/movie/prologue/xpl_16.wmv", 43500}, // a bright street of shop signs
			{"stream/CMN/movie/prologue/xpl_16.wmv", 61500}, // a pair running down a shop street
			{"stream/CMN/movie/prologue/xpl_17.wmv", 46500}, // Heihachi over the sea
			{"stream/CMN/movie/prologue/xpl_17.wmv", 52500}, // gulls over a blue sea
			{"stream/CMN/movie/prologue/xpl_17.wmv", 61500}, // a pair on a beach
			{"stream/CMN/movie/prologue/xpl_18.wmv", 31500}, // a neon street at night, crowd small
			{"stream/CMN/movie/prologue/xpl_18.wmv", 43500}, // a pair on a neon street
			{"stream/CMN/movie/prologue/xpl_19.wmv", 31500}, // King in blue light
			{"stream/CMN/movie/prologue/xpl_19.wmv", 46500}, // a pair under ring lights
			{"stream/CMN/movie/prologue/xpl_20.wmv", 13500}, // an empty ring under spotlights
			{"stream/CMN/movie/prologue/xpl_20.wmv", 34500}, // a boxer under a cloudy sky
			{"stream/CMN/movie/prologue/xpl_20.wmv", 40500}, // a boxer in fire
			{"stream/CMN/movie/prologue/xpl_20.wmv", 55500}, // a pair under a bright sky
			{"stream/CMN/movie/prologue/xpl_21.wmv", 64500}, // a pair on a rooftop over the city
			{"stream/CMN/movie/prologue/xpl_22.wmv", 31500}, // Yoshimitsu, smoke and leaves
			{"stream/CMN/movie/prologue/xpl_22.wmv", 49500}, // a pair, smoke and leaves
			{"stream/CMN/movie/prologue/xpl_23.wmv", 31500}, // Xiaoyu in warm light
			{"stream/CMN/movie/prologue/xpl_23.wmv", 58500}, // a pair and the box
			{"stream/CMN/movie/prologue/xpl_24.wmv", 4500}, // a crescent moon in night clouds
			{"stream/CMN/movie/prologue/xpl_24.wmv", 19500}, // a dark figure in violet light
			{"stream/CMN/movie/prologue/xpl_25.wmv", 13500}, // a golden robot in the desert
			{"stream/CMN/movie/prologue/xpl_25.wmv", 22500}, // desert, cacti, a robot small
			{"stream/CMN/movie/prologue/xpl_26.wmv", 1500}, // a night city by the water
			{"stream/CMN/movie/prologue/xpl_26.wmv", 13500}, // Jin in blue light
			{"stream/CMN/movie/prologue/xpl_26.wmv", 34500}, // a pair in blue light
			{"stream/CMN/movie/prologue/xpl_27.wmv", 7500}, // a figure in a green-lit lab
			{"stream/CMN/movie/prologue/xpl_27.wmv", 49500}, // a pair in a green-lit lab
			{"stream/CMN/movie/prologue/xpl_28.wmv", 7500}, // a figure in grey mist
			{"stream/CMN/movie/prologue/xpl_28.wmv", 25500}, // Lei on a red street
			{"stream/CMN/movie/prologue/xpl_28.wmv", 34500}, // Christie on a red street
			{"stream/CMN/movie/prologue/xpl_28.wmv", 43500}, // a pair on a red street
			{"stream/CMN/movie/prologue/xpl_29a.wmv", 7500}, // a meteor past the earth
			{"stream/CMN/movie/prologue/xpl_29a.wmv", 13500}, // a meteor over sepia mountains
			{"stream/CMN/movie/prologue/xpl_29a.wmv", 67500}, // the box in ice crystals
			{"stream/CMN/movie/prologue/xpl_31a.wmv", 19500}, // a meteor in starry space
			{"stream/CMN/movie/prologue/xpl_31c.wmv", 28500}, // the box in green light
			{"stream/CMN/movie/prologue/xpl_31c.wmv", 43500}, // a tank in the snow
		},
	};
	return catalog;
}

} // namespace sfxte::backdrop
