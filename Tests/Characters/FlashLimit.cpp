// Ten minutes of storm after storm through the limiter, at every speed of picture: never more than three flashes in a second, never a white picture.
#include "SpaceFlashLimit.h"
#include <cassert>
#include <cstdio>
#include <deque>
#include <random>
#include <utility>

using namespace SpaceFlashLimit;

namespace
{
	struct FBolt { FGlow Glow; double Age = 1.e3, Whole = 0., Fit = 1.; };

	// Flashes as the eye (and the standards) count them: a rise and a fall of a tenth of full white or more.
	struct FCount
	{
		double Low = 1., High = 0.; bool bUp = false; std::deque<double> At; int Most = 0;
		void See(const double T, const double V)
		{
			if (!bUp) { Low = std::min(Low, V); if (V - Low >= .1) { bUp = true; High = V; } }
			else { High = std::max(High, V); if (High - V >= .1) { bUp = false; Low = V; At.push_back(T); } }
			while (!At.empty() && At.front() <= T - 1.) { At.pop_front(); }
			Most = std::max(Most, static_cast<int>(At.size()));
		}
	};
	struct FSeen { double Rise = 0., Step = 0., Tenth = 0.; int Whole = 0, Spot = 0, Begun = 0, Flashes = 0; };

	FSeen Run(const unsigned Seed, const double Fps, const FEye& Eye, const double Strength, const double NearM, const double FarM, const bool bSlow, const double Mps)
	{
		std::mt19937 Dice(Seed); auto Draw = [&](double A, double B) { return std::uniform_real_distribution<double>(A, B)(Dice); };
		FLimiter Limit; FBolt Bolts[2]; std::deque<FBolt> Coming; FCount Whole, Spot; std::deque<double> Begun, Last; FSeen Out;
		double Next = .1, Was = 0.;
		for (double T = 0.; T < 600.; T += 1. / Fps)
		{
			const double Dt = std::min(1. / Fps, .1);
			if ((Next -= Dt) <= 0. && Coming.empty())
			{
				const int Count = bSlow ? 1 : 2 + Dice() % 4; const bool bDeep = Draw(0., 1.) < .34;
				for (int I = 0; I < Count; ++I)
				{
					FBolt B; B.Glow = {Strength * (bDeep ? 30. : 1.) * (I == Count - 1 ? 1. : Draw(.22, .7)), Draw(NearM, FarM), bDeep ? 1. : 0.};
					B.Whole = Lasts(bSlow, I == Count - 1 ? Draw(.8, 1.6) : 0.); Coming.push_back(B);
				}
				Next = .05; // far more often than in the game
			}
			if (!Coming.empty() && Limit.May(bSlow))
			{
				for (FBolt& B : Bolts)
				{
					if (B.Age < B.Whole) { continue; }
					B = Coming.front(); Coming.pop_front(); B.Age = 0.; B.Fit = Part(B.Glow, {}, Eye, CloudMost * (bSlow ? SlowPart : 1.));
					Limit.Began(); Begun.push_back(T); ++Out.Flashes; break;
				}
			}
			FGlow Now[2]; double Brightest = 0.;
			for (int I = 0; I < 2; ++I)
			{
				Now[I] = Bolts[I].Glow; Now[I].AwayM = std::max(50., Now[I].AwayM - Bolts[I].Age * Mps); // (the eye flies at it)
				Now[I].Light *= Shape(Bolts[I].Age, Bolts[I].Whole, Bolts[I].Whole > 3.) * Bolts[I].Fit;
			}
			const double By = Limit.Tick(Now[0], Now[1], Eye, Dt, bSlow);
			// The brightest place of the picture, where the cloud lies open right at the flash.
			for (int I = 0; I < 2; ++I) { Brightest += Now[I].Light * By * Reach(0., Now[I].Over); Bolts[I].Age += Dt; }
			const double Mean = Limit.Held, Bright = Shown(Eye.Base + Brightest * std::exp2(Eye.Stops));
			Whole.See(T, Mean); Spot.See(T, Bright);
			Out.Rise = std::max(Out.Rise, Mean); Out.Step = std::max(Out.Step, Mean - Was); Was = Mean;
			Last.push_back(Mean); if (Last.size() > static_cast<size_t>(std::max(1., .1 * Fps))) { Last.pop_front(); }
			Out.Tenth = std::max(Out.Tenth, Mean - Last.front());
			while (!Begun.empty() && Begun.front() <= T - 1.) { Begun.pop_front(); }
			Out.Begun = std::max(Out.Begun, static_cast<int>(Begun.size()));
		}
		Out.Whole = Whole.Most; Out.Spot = Spot.Most;
		return Out;
	}
}

int main()
{
	// One flash: up in more than a tenth of a second, down in more than four, once.
	double Was = 0.; int Turns = 0; bool bUp = true;
	for (double T = 0.; T < Lasts(false); T += .001) { const double V = Shown(Shape(T, Lasts(false), false)); if (V != Was && (V > Was) != bUp) { ++Turns; bUp = V > Was; } assert(std::abs(V - Was) < .011); Was = V; }
	assert(Turns == 1 && RiseS >= .1 && FallS >= .4 && 1. / GapS <= 3.);
	// The part it gives is the part that fits, near and far, in a dark eye and in a wide awake one.
	for (double Km = .05; Km < 400.; Km *= 1.7) { for (double Stops = -16.; Stops < 4.; Stops += 1.5) { for (const double Over : {0., 1.}) { for (const FEye& Eye : {FEye{Stops, 0., 0.}, FEye{Stops, .01, 1.}, FEye{Stops, .2, .5}}) {
		const FGlow G{35000. * (Over > 0. ? 30. : 1.), Km * 1000., Over}; const double P = Part(G, {}, Eye, CloudMost);
		assert(P > 0. && P <= 1. && Rise(G, Eye, P) <= CloudMost + 1.e-9 && (P == 1. || Rise(G, Eye, P) > CloudMost * .97)); } } } }
	FSeen Worst; int Runs = 0;
	const std::pair<double, double> Places[] = {{100., 2500.}, {2000., 7000.}, {5000., 60000.}, {300000., 900000.}};
	for (const bool bSlow : {false, true}) { for (const double Fps : {7., 30., 60.}) { for (const FEye& Eye : {FEye{-13., .05, 0.}, FEye{-11.5, .01, 1.}, FEye{-4., 0., 0.}, FEye{2., .002, 1.}}) { for (const auto& [Near, Far] : Places)
	{
		const FSeen S = Run(++Runs, Fps, Eye, Eye.Stops < -8. ? 35000. : 260., Near, Far, bSlow, 600.);
		assert(S.Rise <= CloudMost * (bSlow ? SlowPart : 1.) + 1.e-9 && S.Begun <= (bSlow ? 1 : 2) && S.Spot <= (bSlow ? 1 : 3) && S.Whole == 0 && S.Flashes > 30);
		Worst.Rise = std::max(Worst.Rise, S.Rise); Worst.Step = std::max(Worst.Step, S.Step); Worst.Tenth = std::max(Worst.Tenth, S.Tenth);
		Worst.Spot = std::max(Worst.Spot, S.Spot); Worst.Begun = std::max(Worst.Begun, S.Begun); Worst.Flashes += S.Flashes;
	} } } }
	printf("[flash] %d storms of ten minutes, %d flashes: at most %d begin in a second, %d counted at the brightest spot, 0 of the whole picture; mean rises by %.1f%% of white at most, %.1f%% in a tenth of a second, %.1f%% in one picture\n",
		Runs, Worst.Flashes, Worst.Begun, Worst.Spot, Worst.Rise * 100., Worst.Tenth * 100., Worst.Step * 100.);
	// The hard stop: the formula is wrong by a hundred, and the eye reads the picture four frames late. The first flash is cut short, those after it are held.
	{
		FLimiter Limit; const FEye Eye{-10., .0077, 0.}; const double Before = std::log2(.038) + 10.; std::deque<double> Late(4, Before); FBolt B; double Highest = 0., Long = 0., Over = 0.; int Loud = 0;
		for (int I = 0; I < 60 * 60; ++I)
		{
			const double Dt = 1. / 60.; Limit.Watch(Eye.Stops, Late.front(), Dt); Late.pop_front();
			if (Limit.May(false) && B.Age > B.Whole) { B = {{35000., 3000., 0.}, 0., Lasts(false), 1.}; B.Fit = Part(B.Glow, {}, Eye, CloudMost); Limit.Began(); }
			FGlow Now = B.Glow; Now.Light *= Shape(B.Age, B.Whole, false) * B.Fit; B.Age += Dt;
			const double Real = .038 + 100. * std::exp2(Eye.Stops) * Now.Light * Limit.Tick(Now, {}, Eye, Dt, false) * Reach(3., 0.); Late.push_back(std::log2(Real) + 10.);
			const double Rose = Seen(Real) - Seen(.038); Highest = std::max(Highest, Rose); if (Rose > .1 && Over <= 0.) { ++Loud; } Over = Rose > .1 ? Over + Dt : 0.; Long = std::max(Long, Over);
		}
		printf("[flash] hard stop, formula wrong by a hundred, one minute: %.1f%% at worst, over the limit %d times, for %.3f s at most\n", Highest * 100., Loud, Long); assert(Long < .15 && Loud <= 8);
	}
	// An eye that opens is no flash, nor is a way out into the sun; and what was cut comes back.
	{
		FLimiter Limit; const FEye Eye{-12., .01, 0.}; for (int I = 0; I < 600; ++I) { Limit.Held = .01; Limit.Watch(-15. + I * .005, 9.65, 1. / 60.); assert(Limit.Brake == 1.); }
		Limit.Held = 0.; for (int I = 0; I < 300; ++I) { Limit.Watch(-12., I < 100 ? 5. : 10., 1. / 60.); assert(Limit.Brake == 1.); }
		Limit.Brake = .02; Limit.Held = .01; for (int I = 0; I < 60 * 16; ++I) { Limit.Watch(-12., 9., 1. / 60.); } assert(Limit.Brake == 1.); (void)Eye;
	}
	// Light on the land: never more than its share, on a dark night and under a bright sky.
	for (double Stops = -14.; Stops < 4.; Stops += 1.) { for (double Scene = -12.; Scene < 14.; Scene += 1.)
	{
		const double Lux = LandLux(Stops, Scene, LandMost), Base = std::min(.5 * std::exp2(Stops + Scene), .5);
		assert(Lux > 0. && Shown(Base + Lux * .6 / 3.14159 * std::exp2(Stops)) - Shown(Base) < LandMost + 1.e-6);
	} }
	printf("[flash] ok\n");
}
