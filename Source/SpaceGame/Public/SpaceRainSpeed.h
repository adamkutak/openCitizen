#pragma once

#include <algorithm>
#include <cmath>

// What speed may change about falling rain, snow and dust, and what it may not. Until 25 December everything faded from 75 m/s on and was gone at
// 185, the grey veil that ends one's sight as well: a storm seen from a ship in flight was another one than from the same ship at rest.
namespace SpaceRainSpeed
{
	inline double Ramp(double From, double To, double X)
	{
		const double U = std::clamp((X-From) / (To-From), 0., 1.);
		return U*U*(3.-2.*U);
	}

	// Single drops and sheets of them: long faint lines in fast flight, never nothing.
	inline double Drops(double Mps) { return 1. - .62*Ramp(75., 260., Mps); }

	// How long a drop's line may be, metres, and what is left of its brightness then: the same light on more of the picture.
	inline double Trail(double Slowest, double Mps) { return Slowest * (1. + 1.8*Ramp(60., 420., Mps)); }
	inline double Thinned(double Slowest, double Drawn, double Power = .8) { return Drawn > Slowest ? std::pow(Slowest / Drawn, Power) : 1.; }

	// Both together left a sixth of the rain at 600 m/s: one who stood saw bright lines all over the view, one who flew saw none. Instead, this much of it
	// is left (Kept), and a sheet's lines grow with the speed. Beside the point one flies towards they are seen from their ends and are short (Aside: the
	// sine of the angle to it).
	inline double DropsKept(double Mps, double Kept) { return 1. - (1. - Kept)*Ramp(75., 260., Mps); }
	inline double Lines(double Mps, double Aside) { const double Fast = Ramp(20., 200., Mps); return (1. + .9*Fast) * std::lerp(1., std::clamp(.12 + 1.6*Aside, 0., 1.), Fast); }

	// The veil that ends the sight in a downpour: by its density and the height over the land. Speed is no part of it, on purpose.
	inline double Veil(double Pour, double Gain, double HighM) { return Ramp(.05, .6, Pour) * Gain * (1. - Ramp(900., 1400., HighM)); }

	// How far one sees through the rain, metres: 1100 where it only just falls, and this far in the heaviest. At 150 a pilot a hundred metres up had no
	// land at all. It enters above a pour of .3, so drizzle and steady rain keep their view. Speed is no part of it either.
	constexpr double Downpour = 600., PriorDownpour = 150.;
	inline double SightM(double Pour, double Heaviest)
	{
		return std::lerp(1100., std::lerp(PriorDownpour, Heaviest, Ramp(.3, .75, Pour)), std::clamp(Pour, 0., 1.));
	}

	// The eye moves after the rain was laid out about its last place. In flight, and after a cut, the whole field goes along to where the eye is now.
	// At a walk it stays, for splashes lie on the ground, and only the veil is put down one step ahead. (Off: how far the eye is now from
	// where it was; Due: from where its last step would have brought it; metres.)
	constexpr double Strolls = 12., Sheet = .6;
	inline bool Goes(double Mps, double Due) { return Mps > Strolls || Due > .25; }
	inline bool SheetStands(double BeforeM) { return BeforeM > .05 && BeforeM < 1.; }

	// The lowest layer of spray, snow or dust, this deep: the material raises e to height over depth, which past e^88 is no number any more, and it then
	// took the thickest there is: from 28 metres up the spray hid all the land in every downpour. So far above a layer more height changes nothing.
	constexpr double SprayM = .32, SnowM = .42, SandM = 1.1; // as in build_precipitation.py
	inline double LayerHeight(double HighM, double DeepM) { return std::clamp(HighM, 0., 78.*DeepM); }

	// How far the eye goes from one picture to the next, metres, evened out over a quarter of a second. (Quicker where it grows, or the storm flickers
	// as long as a ship speeds up.)
	inline double Stride(double Before, double StepM, double Dt) { return Before + (StepM - Before) * (1. - std::exp(-std::max(Dt, 0.)/(StepM > Before ? .08 : .25))); }

	// The gusts go along with a fast ship: the eye never crosses more of them in one picture than it can follow. Before, a slow frame rate had
	// new ones in every picture, or, once those were taken out, none at all. (The share of its way that the eye goes through them.)
	constexpr double GustStep = 8.;
	inline double Crossed(double StrideM) { return GustStep / std::max(StrideM, GustStep); }

	// The usual haze is left out of the picture where a veil hides what is far, and only as much as that veil really hides.
	inline double HazeTaken(double Storm, double VeilDrawn) { return std::clamp(Storm, 0., 1.) * std::clamp(VeilDrawn, 0., 1.); }
}
