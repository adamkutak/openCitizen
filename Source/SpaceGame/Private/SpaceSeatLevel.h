#pragma once

#include "CoreMinimal.h"

class ASpaceShip;

/**
 * Displays, lamps and light lines of the ships are set for the brightness of a day. After dark the camera opens by ten stops for the land,
 * and a dash, or a hold seen up its ramp, burnt out white. As in any aircraft they are turned down with what the eye is used to: by the
 * exposure the camera has really settled on, so that a page or a room looks the same at noon and at night, and one still sees out past it.
 * (It cannot run away: with the lamps down the eye goes by the land, and that has its own least brightness. By day, and in space, nothing
 * is taken off: a dark cabin beside a bright window needs all of it.)
 * With one eye aboard (SpaceOneEye.h; -PriorOneEye: without it) the cabin behind the cockpit door is lit for the eye the seat has: its lamps, lines and displays are
 * run up by what the eye no longer opens, whatever else sets them.
 * -PriorSeatLevel: as before. -SeatRef=, -CabinRef=: the exposures by day, in stops, at which everything has its full strength.
 */
struct FSpaceSeatLevel
{
	/** The least brightness the eye is set to for the land under the sun of this hour (EV100), once a frame. */
	static void Outside(double LeastEV);
	/** Every ship, once a frame. bSeat: the picture is that of the pilot at her stick. */
	static void Tick(ASpaceShip& Ship, double Dt, bool bSeat);
	/** Whether this ship has one eye for seat and cabin. */
	static bool OneEye(const ASpaceShip& Ship);
	/** Once a frame: the least brightness the seat has under this sun (EV100), and whether the picture is taken aboard such a ship. bJump: somewhere else at once. */
	static void Aboard(double SeatEV, double Day, bool bAboard, bool bJump);
	/** How many stops the cabin's eye may open past the seat's (-CabinGive=1: a stop, and as much less for the lamps to make up). */
	static double Give();
	/** What is left of a display's or a lamp's strength. */
	static float Share();
	/** The same for a lamp or a display at this place of the ship, in her metres: behind the cockpit door it is run up with one eye aboard. */
	static float ShareAt(const ASpaceShip& Ship, const FVector& AtM);
	static float ShareInCabin();
	/** A line for the log (-TraceExposure). */
	static void Trace();
	/** The same for what one is meant to see from afar: engines, running lights, the lamps on the ramp. */
	static float Afar();
	/** The fire of the engines. The eye opens eleven stops from noon to a clear night, and with half of that taken off it burnt out to white balls:
	 * by night it now looks about six times as bright as by day, so that only the heart of it is white. (-PriorJets: as Afar.) */
	static float Fire();
	/** In tenths of a stop, cabin and cockpit in one number (below 65536), for those who only write when something changes. */
	static int32 Step();
};
