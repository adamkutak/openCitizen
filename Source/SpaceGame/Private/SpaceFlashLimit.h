#pragma once

#include <algorithm>
#include <cmath>

/**
 * Lightning that nobody has to fear: fast flashes that fill the picture can set off a seizure in people with photosensitive epilepsy.
 * At most two flashes begin in any second, over all bolts together; each goes up and down once and softly; and the whole picture never grows
 * brighter by more than a small part of full white, wherever the eye stands. Worked out on the finished picture, from the eye's own exposure.
 * Plain numbers, no engine: Tests/Characters/FlashLimit.cpp rolls the dice through it.
 */
namespace SpaceFlashLimit
{
	constexpr double RiseS = .16, FallS = .6, GapS = .5;               // seconds; the gap runs from one beginning to the next
	constexpr double SlowRiseS = 1.2, SlowFallS = 2.6, SlowGapS = 4.5; // "Reduce flashing": a glow that comes and goes
	constexpr double CloudMost = .055, LandMost = .025, SlowPart = .5; // mean rise of the picture, of full white, as the screen shows it
	constexpr double BoltMost = 6.;                                    // the channel itself: this many times white, or its halo fills the picture

	inline double Smooth(const double X) { const double T = std::clamp(X, 0., 1.); return T * T * (3. - 2. * T); }
	// What the screen makes of light. A plain curve that never shows less than the renderer's own does.
	inline double Shown(const double Light) { return std::pow(std::clamp(Light, 0., 1.), 1. / 2.2); }
	inline double Lit(const double Picture) { return std::pow(std::max(Picture, 0.), 2.2); }

	inline double Gap(const bool bSlow) { return bSlow ? SlowGapS : GapS; }
	inline double Lasts(const bool bSlow, const double Fall = FallS) { return bSlow ? SlowRiseS + SlowFallS : RiseS + std::max(Fall, FallS); }
	/** Its light at this age, 0..1: even steps on the screen, not in the light, or the first picture would take most of the way. */
	inline double Shape(const double Age, const double Whole, const bool bSlow)
	{
		const double Up = bSlow ? SlowRiseS : RiseS;
		if (Age <= 0. || Age >= Whole) { return 0.; }
		return Lit(Smooth(Age / Up) * (1. - Smooth((Age - Up) / std::max(Whole - Up, .1))));
	}

	/** One flash as the cloud material draws it (cloud_density.hlsl, cloudform_density.hlsl): its strength, how far off, and 1 for one deep in the tower. */
	struct FGlow
	{
		double Light = 0., AwayM = 1.e6, Over = 0.;
	};
	/** The eye: its exposure in stops, how bright the picture is without the flash (0..1, light), and 1 where it stands in thick rain or cloud. */
	struct FEye
	{
		double Stops = 0., Base = 0., Murk = 0.;
	};
	constexpr double SightKm = 1.2;  // in rain and cloud: from there most of the light comes
	// (Scene: the mean the eye measured, in stops. The renderer shows dark places darker than a plain curve does: a fifth of it fits its pictures.)
	inline double BaseOf(const double Stops, const double Scene) { return std::min(.2 * std::exp2(Stops + Scene), .3); }
	inline double Reach(const double Km, const double Over)
	{
		const double Gone = Km * (1. - .25 * Over); // (thick and thin places: it comes nearer through the thin ones)
		return (1. - .90 * Over) * std::exp(-Gone / (2.4 + 3.6 * Over)) / (1. + Gone * Gone * (.8 - .70 * Over));
	}
	/** Mean rise of a picture that looks straight at it, 0..1. In clear air each ray takes the light of the place where it passes nearest: no cloud
		shows more. In rain and cloud it ends long before that. */
	inline double Rise(const FGlow& Glow, const FEye& Eye, const double Part = 1.)
	{
		if (Glow.Light <= 0. || Part <= 0.) { return 0.; }
		const double Scale = Glow.Light * Part * std::exp2(Eye.Stops), Km = std::max(Glow.AwayM, 1.) * .001, Dark = Shown(Eye.Base);
		double Sum = 0.;
		constexpr int Wide = 11, High = 7;
		for (int I = 0; I < Wide; ++I)
		{
			for (int J = 0; J < High; ++J)
			{
				const double X = (2. * (I + .5) / Wide - 1.), Y = (2. * (J + .5) / High - 1.) * .5625, Off = X * X + Y * Y;
				const double Open = Km * std::sqrt(Off / (1. + Off)), Goes = std::min(SightKm, Km / std::sqrt(1. + Off));
				const double Shut = std::sqrt(std::max(0., Km * Km + Goes * Goes - 2. * Km * Goes / std::sqrt(1. + Off)));
				Sum += Shown(Eye.Base + Scale * Reach(Open + (Shut - Open) * Eye.Murk, Glow.Over)) - Dark;
			}
		}
		return Sum / (Wide * High);
	}
	/** What part of its light may be shown, so that both flashes together raise the picture by no more than this. */
	inline double Part(const FGlow& A, const FGlow& B, const FEye& Eye, const double Most)
	{
		if (Rise(A, Eye) + Rise(B, Eye) <= Most) { return 1.; }
		double Low = -40., High = 0.; // in powers of two
		for (int Step = 0; Step < 16; ++Step)
		{
			const double Mid = (Low + High) * .5, By = std::exp2(Mid);
			(Rise(A, Eye, By) + Rise(B, Eye, By) <= Most ? Low : High) = Mid;
		}
		return std::exp2(Low);
	}
	/** The strongest light on the land, in lux: pale ground that fills the picture. Scene: the picture's mean before, in stops. */
	inline double LandLux(const double Stops, const double Scene, const double Most)
	{
		const double Base = std::min(.5 * std::exp2(Stops + Scene), .5);
		return (Lit(Shown(Base) + Most) - Base) * 3.14159 / (.6 * std::exp2(Stops));
	}

	// What the eye itself reads, as the picture shows it: dark places darker than a plain curve would, bright ones not. (Fitted to films.)
	inline double Seen(const double Read) { return Shown(Read * std::min(1.2, .2 * std::pow(std::max(Read / .038, 1.), 1.2))); }

	/** Keeps the time between the flashes and the brightness of all of them together. */
	struct FLimiter
	{
		static constexpr double StopAt = .07; // of full white: the reading is a few pictures late, and the limit is a tenth
		double Since = 1.e3, Held = 0., Quiet = -99., Brake = 1., Calm = 1.e3;
		/** A hard stop that trusts no formula. Scene: how bright the eye measures the world, in stops; Stops: its exposure now, the same for both sides
			of the comparison, or an eye that opens would be taken for a flash. Rises the picture faster in a flash than it may, for whatever reason, the
			flashes are cut from the next picture on, and come back within some fifteen seconds. Gives the scene from before the flash. */
		double Watch(const double Stops, const double Scene, const double Seconds)
		{
			Calm = Held > 1.e-5 ? 0. : Calm + Seconds;
			// (One flash after another leaves no calm: then it follows slowly by itself, or a brighter place would be a flash for ever.)
			Quiet = Quiet < -90. || Calm > .3 ? Scene : std::min(Scene, Quiet + .5 * Seconds);
			const double Rose = Seen(std::exp2(Stops + Scene)) - Seen(std::exp2(Stops + Quiet));
			if (Calm <= .3 && Rose > StopAt) { Brake = std::max(.02, Brake * std::min(.5, std::pow(StopAt / Rose, 2.2))); }
			else { Brake = std::min(1., Brake * std::exp(Seconds / 4.)); }
			return Quiet;
		}
		bool May(const bool bSlow) const { return Since >= Gap(bSlow); }
		void Began() { Since = 0.; }
		/** Every picture, with what the two flashes ask for now: the part of it that they get. */
		double Tick(const FGlow& A, const FGlow& B, const FEye& Eye, const double Seconds, const bool bSlow)
		{
			Since += Seconds;
			const double Most = CloudMost * (bSlow ? SlowPart : 1.);
			// (However fast the eye flies into the light, or the light into the eye: never faster than a flash of its own.)
			const double Now = std::min(Most, Held + Most * 1.6 * Seconds / (bSlow ? SlowRiseS : RiseS));
			const double By = Part(A, B, Eye, Now);
			Held = Rise(A, Eye, By) + Rise(B, Eye, By);
			return By * Brake;
		}
	};
}
