#include "SpaceBodyTalkPlay.h"

#include "SpaceBodyTalkMoves.h"
#include "SpaceBodyTape.h"
#include "SpaceDailyLife.h"
#include "SpaceSite.h"
#include "Animation/AnimSequence.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	TStrongObjectPtr<UAnimSequence> Clips[SpaceBody::TalkClips][2];
	struct FMark { FVector At; uint32 Who; double When; };
	TArray<FMark> Marks; // where somebody has just come to the end of a phrase

	bool Load()
	{
		static bool bTried = false, bAll = false;
		if (bTried) { return bAll; }
		bTried = true;
		static const TCHAR* Names[SpaceBody::TalkClips] = {TEXT("MH_Tell_1"), TEXT("MH_Tell_2"), TEXT("MH_Tell_3"), TEXT("MH_Tell_4"), TEXT("MH_Talk_3a"), TEXT("MH_Talk_3b")};
		int32 Has = 0;
		for (int32 I = 0; I < SpaceBody::TalkClips; ++I)
		{
			for (int32 S = 0; S < 2; ++S)
			{
				const FString Name = FString(Names[I])+(S ? TEXT("_L") : TEXT(""));
				Clips[I][S].Reset(LoadObject<UAnimSequence>(nullptr, *FString::Printf(TEXT("/Game/Animation/MetaHuman/Retargeted/Acts/%s.%s"), *Name, *Name), nullptr, LOAD_NoWarn|LOAD_Quiet));
				if (Clips[I][S]) { ++Has; } else { UE_LOG(LogTemp, Display, TEXT("[talks] %s is not in the game"), *Name); }
			}
		}
		// (The phrases are cut by the second: a clip that is shorter than that is another one.)
		for (const SpaceBody::FPhrase& P : SpaceBody::Phrases)
		{
			for (int32 S = 0; S < 2; ++S)
			{
				if (Clips[P.Clip][S] && Clips[P.Clip][S]->GetPlayLength() < P.To) { UE_LOG(LogTemp, Warning, TEXT("[talks] %s ends before its phrase does"), *Clips[P.Clip][S]->GetName()); Clips[P.Clip][S].Reset(); --Has; }
			}
		}
		bAll = Has == SpaceBody::TalkClips*2;
		UE_LOG(LogTemp, Display, TEXT("[talks] %d of %d captured gestures are in the game, %d phrases: %s"), Has, SpaceBody::TalkClips*2, SpaceBody::NumPhrases, bAll ? TEXT("on") : TEXT("off, one is missing"));
		return bAll;
	}
}

// (Without the clips nobody would have anything for their hands, neither these nor the old ones: then it is off as a whole, and they talk as before.)
bool SpaceTalkMoves::On() { static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorTalkMoves")); return !bPrior && IsInGameThread() && Load(); }

uint8 SpaceTalkMoves::Step(SpaceBody::FTalkMoves& Moves, const AActor* Who, const bool bMay, const float Dt)
{
	if (!On() && !SpaceBodyTape::On()) { return 0; }
	const ASpaceNpc* Person = Cast<ASpaceNpc>(Who);
	if (!Person || !IsInGameThread()) { return 0; }
	const FSpaceDailyLife::ETalk Is = FSpaceDailyLife::TalkOf(*Person);
	if (On() && Load())
	{
		const int32 Was = Moves.Which;
		Moves.Step(Is == FSpaceDailyLife::ETalk::Speaks, bMay && FSpaceDailyLife::FreeForTalk(*Person), Person->GetUniqueID(), Dt);
		if (Moves.bMark)
		{
			const double Now = FApp::GetCurrentTime();
			Marks.RemoveAll([Now](const FMark& Each) { return Now-Each.When > .3 || Each.When > Now; });
			Marks.Add({Person->GetActorLocation(), Person->GetUniqueID(), Now});
		}
		static int32 Told = 0;
		if (Was < 0 && Moves.Which >= 0 && Told < 40) { ++Told; UE_LOG(LogTemp, Display, TEXT("[talks] %u begins phrase %d%s"), Person->GetUniqueID(), Moves.Which, Moves.bLeft ? TEXT(" mirrored") : TEXT("")); }
	}
	return Is == FSpaceDailyLife::ETalk::Speaks ? 1 : Is == FSpaceDailyLife::ETalk::Listens ? 2 : 0;
}

void SpaceTalkMoves::Nod(SpaceBody::FNodding& Nods, const AActor* Who, const bool bMay, const bool bGoesOn, const float Dt)
{
	if (!On() || !Who || !IsInGameThread()) { return; }
	const double Now = FApp::GetCurrentTime(); const uint32 Id = Who->GetUniqueID();
	const bool bMark = bMay && Marks.ContainsByPredicate([&](const FMark& Each) { return Each.Who != Id && Now-Each.When >= 0. && Now-Each.When < .3 && FVector::DistSquared(Each.At, Who->GetActorLocation()) < FMath::Square(250.); });
	const int32 Was = Nods.Count;
	Nods.Step(bMay, bGoesOn, bMark, Id, Dt);
	static int32 Told = 0;
	if (Nods.Count != Was && Told < 40) { ++Told; UE_LOG(LogTemp, Display, TEXT("[talks] %u nods"), Id); }
}

const UAnimSequence* SpaceTalkMoves::Clip(const SpaceBody::FTalkMoves& Moves) { return Moves.Which < 0 ? nullptr : Clips[SpaceBody::Phrases[Moves.Which].Clip][Moves.bLeft ? 1 : 0].Get(); }
