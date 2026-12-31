#pragma once

#include <algorithm>

/**
 * One setting of the eye for a whole ship. By day the seat is set for the land outside and the cabin behind its door was set for its own lamps,
 * up to four stops apart: whoever walked through that door saw the sun go out. Now the cabin's eye stays within half a stop of the seat's, and
 * what it no longer opens the cabin's lamps are run up instead. Eye and lamps go by the same number, and that knows only the light outside.
 * Plain numbers and no engine (Tests/Characters/OneEye.cpp).
 */
namespace SpaceOneEye
{
	constexpr double Give = .5;			// how much further the cabin's eye may open than the seat's, in stops
	constexpr double CabinLook = 9.;	// the brightness (EV100) her rooms are to look right at. (They were lit for 9.5: by day that left them up to a fifth darker than before.)
	constexpr double MostLift = 4.5;

	// What the meter adds by itself, by day (SpaceGameMode.cpp: AutoExposureBias), under the open canopy and behind the door.
	inline double Bias(double Day, double Room) { return 1. - Day * (.28 - .18 * Room); }

	/** The least brightness the seat's eye is set to. LandEV: that of the ground under this sun. Orbit: 1 out of the air. HullSun: 1 where the sun reaches her there. */
	inline double SeatEV(double LandEV, double Orbit, double HullSun, double Weather)
	{
		return LandEV + (11.8 + 2.9 * HullSun - LandEV) * Orbit - Weather;
	}

	/** The least brightness for an eye aboard, from the one its room would have by itself. */
	inline double CabinEV(double Own, double Seat, double Day, double Room, double Further = Give)
	{
		return std::max(Own, Seat - Further + Bias(Day, Room) - Bias(Day, 0.));
	}

	/** By how many stops the cabin's lamps are run up: what lies between the eye they were made for and the one she has now. */
	inline double Lift(double Seat, double Day, double Look = CabinLook, double Further = Give)
	{
		return std::clamp(Seat - Further - Bias(Day, 0.) - Look, 0., MostLift);
	}
}
