#pragma once

#include "CoreMinimal.h"

class UAnimSequence;

/** Whoever only sits does it as somebody did: a ring out of recordings of people on a bench, hands on their own thighs, with a back and a head that live. Off with -PriorSeatLives. */
namespace SpaceLiving
{
	/** The recording is in the game. Without it everything stays as it was: the engine's seat, and the hands by their plan. */
	bool Seats();
	const UAnimSequence* SeatOn();
}
