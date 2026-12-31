#include "SpaceOneEye.h"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace SpaceOneEye;

// The floors as SpaceGameMode.cpp has them without the rule: a cabin by itself 6.2, 7.3 out of the air; the seat's by the light outside.
struct Hour { const char* Name; double Land, Orbit, HullSun, Weather, Day; };

int main()
{
	const Hour Hours[] = {{"noon", 13.09, 0., 1., 0., 1.}, {"rain at noon", 13.09, 0., 1., 1.4, 1.}, {"dusk", 5.25, 0., .9, 0., 0.}, {"night", 1., 0., 0., 0., 0.},
		{"orbit in the sun", 13.09, 1., 1., 0., 0.}, {"orbit in shadow", 1., 1., 0., 0., 0.}};
	for (const Hour& H : Hours)
	{
		const double Seat = SeatEV(H.Land, H.Orbit, H.HullSun, H.Weather), Own = 6.2 + 1.1 * H.Orbit;
		const double Cabin = CabinEV(Own, Seat, H.Day, 1.), Up = Lift(Seat, H.Day);
		// In exposure, as the eye has it: least brightness less the meter's own.
		const double AtSeat = Seat - Bias(H.Day, 0.), AtCabin = Cabin - Bias(H.Day, 1.);
		std::printf("%-18s seat %5.2f  cabin %5.2f (was %5.2f)  lamps up %.2f\n", H.Name, AtSeat, AtCabin, Own - Bias(H.Day, 1.), Up);
		assert(AtSeat - AtCabin <= Give + 1e-9);
		// The room itself looks the same: what the eye lost against the light it was made for, the lamps have.
		if (AtCabin >= CabinLook) { assert(std::abs(AtCabin - CabinLook - Up) < 1e-9); } else { assert(Up == 0.); }
		// Nothing is ever opened further than before.
		assert(Cabin >= Own);
	}
	assert(Lift(SeatEV(5.25, 0., .9, 0.), 0.) == 0. && Lift(SeatEV(1., 0., 0., 0.), 0.) == 0.);
	assert(CabinEV(6.2, SeatEV(1., 0., 0., 0.), 0., 1.) == 6.2);
	// From night to noon, and from the air into space, neither has a corner or a jump.
	double Was = -1., WasUp = -1.;
	for (int I = 0; I <= 4000; ++I)
	{
		const double T = I / 4000., Seat = SeatEV(1. + 12.09 * T, 0., 1., 0.), Day = std::clamp((T - .3) / .5, 0., 1.);
		const double Now = CabinEV(6.2, Seat, Day, 1.), Up = Lift(Seat, Day);
		if (I) { assert(std::abs(Now - Was) < .01 && std::abs(Up - WasUp) < .01 && Now >= Was - 1e-9); }
		Was = Now; WasUp = Up;
	}
	// Between ramp and room the lens has a roof only in part: no dip under half a stop on the way.
	for (int I = 0; I <= 100; ++I)
	{
		const double Room = I / 100., Seat = SeatEV(13.09, 0., 1., 0.);
		assert(Seat - Bias(1., 0.) - (CabinEV(6.2, Seat, 1., Room) - Bias(1., Room)) <= Give + 1e-9);
	}
	std::puts("one eye aboard: ok");
}
