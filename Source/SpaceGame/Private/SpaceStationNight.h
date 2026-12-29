#pragma once

#include "CoreMinimal.h"

class ASpaceSite;

/**
 * Highport from outside: the windows of the flats and the hotel bright enough to be seen from a ship, and warm floodlights up the tower, small work lights at the
 * docks and under the ring. In space the eye is set for a sunlit hull, beside which lamps made for a room are nothing: the side in shade was black.
 * Both follow the eye, so that from a room of the station they are what they were. -PriorStationNight switches it off;
 * -PaneGain= and -FloodGain= scale the two.
 */
struct FSpaceStationNight
{
	static void Tick(ASpaceSite& Site, double Dt);
};
