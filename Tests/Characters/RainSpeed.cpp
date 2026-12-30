// A storm is the same storm at rest and in flight: what hides the distance knows no speed, and the haze goes only where a veil stands for it.
#include "SpaceRainSpeed.h"
#include <cassert>
#include <cstdio>

int main()
{
	using namespace SpaceRainSpeed;
	// The usual haze and the veil are never both gone: whatever part of the haze is left out, a veil at least as strong is drawn.
	for (double Storm = 0.; Storm <= 1.; Storm += .05)
	{
		for (double Pour = 0.; Pour <= 1.; Pour += .05)
		{
			for (double High = 0.; High <= 2000.; High += 50.)
			{
				const double Drawn = Veil(Pour, 1., High);
				assert(Drawn >= 0. && Drawn <= 1.);
				assert(HazeTaken(Storm, Drawn) <= Drawn + 1.e-12 && HazeTaken(Storm, Drawn) <= Storm + 1.e-12);
			}
		}
	}
	assert(HazeTaken(1., 0.) == 0. && HazeTaken(1., 1.) == 1.);
	assert(Veil(1., 1., 100.) == 1. && Veil(1., 1., 1500.) == 0. && Veil(0., 1., 0.) == 0.);
	// Drops: fainter with speed, never gone, never in a step; longer, and the longer the fainter.
	double Was = Drops(0.), Long = Trail(.97, 0.);
	assert(Was == 1. && Long == .97 && Thinned(.97, .5) == 1.);
	for (double Mps = 1.; Mps <= 4000.; Mps += 1.)
	{
		const double Now = Drops(Mps), Line = Trail(.97, Mps);
		assert(Now >= .37 && Now <= Was && Was - Now < .01);
		assert(Line >= Long && Line <= .97 * 2.81);
		// (A line's whole light: at most a quarter more than the slow one's, so no white wall before the glass.)
		assert(Now * Thinned(.97, Line) * Line <= .97 * 1.25);
		Was = Now; Long = Line;
	}
	// The engine's order of work: first the rain, about the eye's last place, then the eye moves, then the field goes along or not. The veil must
	// stand before the lens at every speed and rate of pictures, with frames of uneven length, and in the first picture after a cut.
	for (double Rate : {5., 17., 25., 60., 144.})
	{
		for (double Mps : {0., 1.5, 8., 11.9, 12.1, 50., 200., 600., 4000.})
		{
			double Eye = 0., Last = 0.; int Wrong = 0, Behind = 0;
			for (int I = 0; I < 400; ++I)
			{
				const double Dt = 1. / Rate * (I % 7 == 3 ? 1.35 : 1.), Step = Eye - Last, Speed = std::abs(Step) / Dt;
				const double Laid = Eye, Glass = Sheet + (Goes(Speed, 0.) ? 0. : Step);
				Last = Eye; Eye += Mps * Dt + (I == 200 ? 5000. : 0.); // (one leap)
				const double Off = Eye - Laid;
				const bool Go = Goes(Speed, std::abs(Off - Step));
				Wrong += !SheetStands(Go ? (Goes(Speed, 0.) ? Glass : Sheet) : Glass - Off); // (laid out afresh where it stood a step ahead)
				Behind += Sheet - Off < 0.; // as it was before
			}
			assert(Wrong == 0);
			if (Mps / Rate > .7) { assert(Behind > 300); }
		}
	}
	// The lowest layer, counted the way the material counts it (floats, build_precipitation.py): seen from any height it is as thick as it truly is.
	auto Layer = [](double HighM, double Slope, double DeepM)
	{
		const float Rise = float(-Slope), Off = float(std::max(HighM, .01) / Slope), Up = float(LayerHeight(HighM, DeepM) / DeepM), Fall = Rise * Off / float(DeepM);
		return double(Off * std::exp(-Up) * (std::abs(Fall) > .001f ? (1.f - std::exp(std::min(-Fall, Up))) / Fall : 1.f));
	};
	for (double DeepM : {SprayM, SnowM, SandM})
	{
		for (double HighM : {1.72, 10., 27., 28., 29., 36., 37., 96., 98., 100., 200., 1000., 10000.})
		{
			for (double Slope : {.02, .1, .24, .7, 1.})
			{
				const double True = DeepM / Slope * (1. - std::exp(-HighM / DeepM)), Got = Layer(HighM, Slope, DeepM);
				assert(std::isfinite(Got) && std::abs(Got - True) < .01 * True + 1.e-4);
			}
		}
		// (Without the limit it is no number from some height on: that was the fault.)
		const float Up = float(100. / DeepM);
		assert(!std::isfinite(std::exp(-Up) * (1.f - std::exp(Up))));
	}
	// An uneven frame rate must not show: at 200 m/s, every other picture twice as long, the step the gusts are drawn for stays within a tenth.
	double Even = 0., Least = 1.e9, Most = 0.;
	for (int I = 0; I < 240; ++I)
	{
		const double Dt = I % 2 ? 1./60. : 1./30.;
		Even = Stride(Even, 200.*Dt, Dt);
		if (I > 120) { Least = std::min(Least, Even); Most = std::max(Most, Even); }
	}
	assert(Least > 200./60. && Most < 200./30. && Most/Least < 1.1 && Stride(0., 0., .1) == 0.);
	// How far one sees: in light rain as before, without a step, about 730 m from half strength on, 600 m in the heaviest.
	for (double Pour = 0.; Pour <= 1.0001; Pour += .001)
	{
		const double Now = SightM(Pour, Downpour), Before = 1100. - 950. * std::min(Pour, 1.);
		assert(std::abs(SightM(Pour, PriorDownpour) - Before) < 1.e-6 && Now >= Before - 1.e-6 && (Pour > .3 || std::abs(Now - Before) < 1.e-6));
		assert(std::abs(SightM(Pour + .001, Downpour) - Now) < 2.);
	}
	assert(SightM(0., Downpour) == 1100. && std::abs(SightM(1., Downpour) - 600.) < 1.e-6);
	// Never more than eight metres of gusts in one picture, and at a walk all of the way.
	for (double Step : {0., .02, 3., 8., 10., 35., 200.}) { assert(Step * Crossed(Step) <= GustStep + 1.e-9 && (Step > GustStep || Crossed(Step) == 1.)); }
	// Rain in flight: none of it lost, never a step on the way up, and short lines beside the point one flies towards.
	for (double Mps = 0.; Mps < 900.; Mps += .5)
	{
		assert(DropsKept(Mps, 1.) == 1. && std::abs(DropsKept(Mps + .5, .6) - DropsKept(Mps, .6)) < .01);
		for (double Aside : {0., .3, 1.}) { assert(std::abs(Lines(Mps + .5, Aside) - Lines(Mps, Aside)) < .02 && Lines(Mps, Aside) > .1); }
	}
	assert(Lines(0., 0.) == 1. && Lines(600., 0.) < .3 && Lines(600., 1.) > 1.8);
	std::puts("rain and speed: ok");
}
