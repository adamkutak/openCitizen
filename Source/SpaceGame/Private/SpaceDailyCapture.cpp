#include "SpaceDailyCapture.h"

#include "Animation/AnimSequence.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "SpaceDailyPose.h"
#include "UObject/StrongObjectPtr.h"

using namespace SpaceDaily;

namespace
{
	enum EHas : unsigned { HasStand = 1, HasWalk = 2, HasStandLeft = 4, HasWalkLeft = 8 };
	struct FClips { TStrongObjectPtr<UAnimSequence> Of[4]; };
	TMap<int32, FClips>& Loads() { static TMap<int32, FClips> All; return All; } // lift, walk, set down, stand with it
	TMap<const FTake*, FClips>& Clips() { static TMap<const FTake*, FClips> All; return All; }

	UAnimSequence* Named(const char* Name)
	{
		const FString Path = FString(TEXT("/Game/Animation/MetaHuman/Retargeted/"))+ANSI_TO_TCHAR(Name);
		UAnimSequence* Found = LoadObject<UAnimSequence>(nullptr, *(Path+TEXT(".")+FPaths::GetBaseFilename(Path)), nullptr, LOAD_NoWarn|LOAD_Quiet);
		if (!Found) { UE_LOG(LogTemp, Display, TEXT("[capture] %s is not in the game: that goes by its plan"), *Path); }
		return Found;
	}

	/** A load's clip, if it is one of this kind. */
	const UAnimSequence* LoadClip(const FSpaceDailyPose& Pose, const bool bWalk, const bool bOld = false)
	{
		const auto& Now = bOld ? Pose.Carry.Old : Pose.Carry.Clip;
		if (!Now.Kind || Now.Share <= .001 || (bWalk && Now.Kind != 2)) { return nullptr; }
		const FClips* Mine = Loads().Find(static_cast<int32>(Pose.Carry.Load));
		return Mine ? Mine->Of[Now.Kind == 2 && !bWalk ? 3 : Now.Kind-1].Get() : nullptr;
	}

	const UAnimSequence* Clip(const FTake* Of, const bool bWalk, const bool bLeft)
	{
		const FClips* Mine = Clips().Find(Of);
		return Mine ? Mine->Of[(bWalk ? 1 : 0)+(bLeft ? 2 : 0)].Get() : nullptr;
	}
}

void SpaceDailyCapture::Load()
{
	check(IsInGameThread());
	static bool bTried = false;
	if (bTried) { return; }
	bTried = true;
	// (Acts a film has shown better by their recording go by it unless -PriorRecorded says no; the others only with -CaptureActs.)
	const bool bAll = FParse::Param(FCommandLine::Get(), TEXT("CaptureActs")), bWon = !FParse::Param(FCommandLine::Get(), TEXT("PriorRecorded"));
	const bool bHeavy = !FParse::Param(FCommandLine::Get(), TEXT("PriorHeavyCase")) && (bAll || bWon); // (up with the knees, and not only with the back)
	bLooksFirst = !FParse::Param(FCommandLine::Get(), TEXT("PriorLooksFirst")); SpaceCarry::bParcelLow = !FParse::Param(FCommandLine::Get(), TEXT("PriorParcelLow"));
	if (!bAll && !bWon) { return; }
	int Count = 0, Pairs = 0;
	SpaceCarry::FLoadTake* Heavy = SpaceCarry::LoadTakes(Count);
	for (int32 I = 0; bAll && I < Count; ++I)
	{
		SpaceCarry::FLoadTake& Take = Heavy[I];
		FClips& Mine = Loads().Add(static_cast<int32>(Take.Load));
		const char* Names[4] = {Take.Lift, Take.Walk, Take.Set, Take.Hold};
		unsigned Has = 0;
		for (int32 K = 0; K < 4; ++K) { if (Names[K]) { Mine.Of[K].Reset(Named(Names[K])); if (Mine.Of[K]) { Has |= 1u<<K; } } }
		if (Mine.Of[0]) { Take.LiftLong = Mine.Of[0]->GetPlayLength(); }
		if (Mine.Of[2]) { Take.SetLong = Mine.Of[2]->GetPlayLength(); }
		Take.Has = Has;
		if (Has) { UE_LOG(LogTemp, Display, TEXT("[capture] load %s: lift %.1f s, walk %d, set down %.1f s, stand %d"), ANSI_TO_TCHAR(SpaceCarry::LoadOf(Take.Load).Words), Take.LiftLong, (Has&2u) != 0, Take.SetLong, (Has&8u) != 0); }
	}
	const auto Fill = [](FTake& Take)
	{
		FClips& Mine = Clips().Add(&Take);
		const char* Names[4] = {Take.Stand, Take.Walk, Take.StandLeft, Take.WalkLeft};
		unsigned Has = 0;
		for (int32 K = 0; K < 4; ++K)
		{
			if (!Names[K]) { continue; }
			Mine.Of[K].Reset(Named(Names[K]));
			if (Mine.Of[K]) { Has |= 1u<<K; }
		}
		if (Mine.Of[0]) { Take.Length = Mine.Of[0]->GetPlayLength(); }
		Take.Has = Has;
		UE_LOG(LogTemp, Display, TEXT("[capture] %s: standing %d, walking %d, left-handed %d, %.1f s, %d touches, %d beats"), ANSI_TO_TCHAR(ActOf(Take.Act).Words), (Has&HasStand) != 0, (Has&HasWalk) != 0, (Has&(HasStandLeft|HasWalkLeft)) != 0, Take.Length, Take.NumTouches, Take.NumBeats);
	};
	for (FTake* All : {TakesToLoad(Count), PairTakes(Pairs)}) { for (int32 I = 0; I < (All == TakesToLoad(Count) ? Count : Pairs); ++I) { if (All[I].Stand && FCStringAnsi::Strstr(All[I].Stand, "MH_Heavy") ? bHeavy : bAll || All[I].bWon) { Fill(All[I]); } } }
}

const UAnimSequence* SpaceDailyCapture::Stand(const FSpaceDailyPose& Pose, float& Share, float& At, const bool bOld)
{
	const auto& Load = bOld ? Pose.Carry.Old : Pose.Carry.Clip;
	if (const UAnimSequence* Lifts = LoadClip(Pose, false, bOld)) { Share = static_cast<float>(Ease(Load.Share)); At = static_cast<float>(Load.At); return Lifts; }
	if (bOld) { return nullptr; }
	const auto& Now = Pose.Shown.Clip;
	Share = static_cast<float>(Ease(Now.Share)); At = static_cast<float>(Now.At);
	return Share > .001f ? Clip(Now.Of, false, Now.bLeft) : nullptr;
}

const UAnimSequence* SpaceDailyCapture::Walk(const FSpaceDailyPose& Pose)
{
	if (const UAnimSequence* Load = LoadClip(Pose, true)) { return Load; }
	const auto& Now = Pose.Shown.Clip;
	return Now.Share > .001 ? Clip(Now.Of, true, Now.bLeft) : nullptr;
}

bool SpaceDailyCapture::OfLoad(const FSpaceDailyPose& Pose, const UAnimSequence* Clip) { return Clip && (LoadClip(Pose, false) == Clip || LoadClip(Pose, true) == Clip || LoadClip(Pose, false, true) == Clip || LoadClip(Pose, true, true) == Clip); }

bool SpaceDailyCapture::OnBody(const FSpaceDailyPose& Pose)
{
	const FTake* Take = Pose.Shown.Clip.Share > .001 ? Pose.Shown.Clip.Of : nullptr;
	return Take && Take->bOnBody;
}
