#pragma once

#include "CoreMinimal.h"

class AActor;
class UAnimSequence;
namespace SpaceBody { class FTalkMoves; class FNodding; }

/** Captured gestures of a talk on whoever speaks (SpaceBodyTalkMoves.h): the clips, and what is asked of the person. Off with -PriorTalkMoves, or if one of the clips is not in the game. */
namespace SpaceTalkMoves
{
	bool On();
	/** On the game thread. bMay: their body is free for it (on the spot, no weapon, not in the air). Gives 0: in no talk, 1: speaks, 2: listens. */
	uint8 Step(SpaceBody::FTalkMoves& Moves, const AActor* Who, bool bMay, float Dt);
	/** The nods of whoever listens, to the end of a phrase of somebody within two and a half metres. bMay: they listen; bGoesOn: eyes on them, standing, nothing at their mouth. */
	void Nod(SpaceBody::FNodding& Nods, const AActor* Who, bool bMay, bool bGoesOn, float Dt);
	const UAnimSequence* Clip(const SpaceBody::FTalkMoves& Moves);
}
