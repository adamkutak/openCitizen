#include "SpaceBodyLivingPlay.h"

#include "Animation/AnimSequence.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	TStrongObjectPtr<UAnimSequence> SeatRing;
}

bool SpaceLiving::Seats()
{
	static const bool bOn = []
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("PriorSeatLives"))) { return false; }
		// (From the CMU motion capture database, mocap.cs.cmu.edu. The clip comes with the asset package.)
		SeatRing.Reset(LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Animation/MetaHuman/Retargeted/Acts/MH_Sit_On.MH_Sit_On"), nullptr, LOAD_NoWarn|LOAD_Quiet));
		UE_LOG(LogTemp, Display, TEXT("[seats] sitting by a recording: %s"), SeatRing ? TEXT("yes") : TEXT("no, MH_Sit_On is not in the game and everybody sits as before"));
		return SeatRing.IsValid();
	}();
	return bOn;
}

const UAnimSequence* SpaceLiving::SeatOn() { return Seats() ? SeatRing.Get() : nullptr; }
