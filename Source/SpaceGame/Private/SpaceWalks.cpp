#include "SpaceWalks.h"
#include "Algo/Count.h"
#include "Animation/AnimSequence.h"
#include "BonePose.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	const SpaceWalks::FKind Kinds[SpaceWalks::Count] = {
		// About half walk as people do; the others are spread over the rest. A hand at the ear is only for somebody who is in a call.
		{nullptr, 21, 128., 148., false, false, false, nullptr},
		{nullptr, 14, 142., 160., true, false, false, nullptr},
		{TEXT("MH_Walk_Plain_Loop_F"), 17, 106., 130., false, false, false, TEXT("MH_Stand_Plain_Loop")},
		{TEXT("MH_Walk_Proud_Loop_F"), 16, 124., 146., false, false, false, TEXT("MH_Stand_Proud_Loop")},
		{TEXT("MH_Walk_Tired_Loop_F"), 4, 92., 102., false, false, false, TEXT("MH_Stand_Tired_Loop"), .5, 66.},
		{TEXT("MH_Walk_Pockets_Loop_F"), 15, 108., 128., false, true, true, TEXT("MH_Stand_Pockets_Loop")},
		{TEXT("MH_Walk_Folded_Loop_F"), 3, 100., 114., false, true, true, TEXT("MH_Stand_Folded_Loop")},
		{TEXT("MH_Walk_BehindBack_Loop_F"), 10, 95., 112., false, true, true, TEXT("MH_Stand_BehindBack_Loop")},
		{TEXT("MH_Walk_CallLeft_Loop_F"), 0, 104., 122., false, true, false, nullptr},
		{TEXT("MH_Walk_CallRight_Loop_F"), 0, 104., 122., false, true, false, nullptr}};

	/**
	 * Of a hundred people. Nobody walks or stands with folded arms, their hands in their pockets or behind their back by a clip any more: on our bodies the hands
	 * hang in the air before the belly or beside the thighs, and the one with the pockets goes bent forward with stiff arms. Those who do any of it do it as an act
	 * (SpaceDailyActs.h), where the hands really get there. (-PriorManners: 28 of a hundred went so.)
	 */
	int32 Share(const int32 I)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorManners"));
		constexpr int32 Now[SpaceWalks::Count] = {29, 19, 26, 22, 4, 0, 0, 0, 0, 0};
		return bPrior ? Kinds[I].Share : Now[I];
	}

	uint32 Mixed(const uint32 Seed)
	{
		const uint32 Key = Seed*0x85ebca6bu;
		return (Key^(Key>>15))*0xc2b2ae35u;
	}
	int32 Drawn(const uint32 Seed)
	{
		int32 Left = static_cast<int32>((Mixed(Seed)>>8)%100u);
		for (int32 I = 0; I < SpaceWalks::Count; ++I) { if ((Left -= Share(I)) < 0) { return I; } }
		return SpaceWalks::Relaxed;
	}
}

const SpaceWalks::FKind& SpaceWalks::Kind(const int32 I) { return Kinds[I]; }

bool SpaceWalks::On()
{
	static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorWalks"));
	return bOn;
}

int32 SpaceWalks::Of(const uint32 Seed) { return On() ? Drawn(Seed) : INDEX_NONE; }

namespace
{
	struct FSeen { int32 Kind; FVector At; double When; };
	TMap<uint32, FSeen> Walking;
}

int32 SpaceWalks::Choose(const uint32 Id, const uint32 Seed, const FVector& AtCm, const double Now)
{
	check(IsInGameThread());
	int32 Mine = Of(Seed);
	if (Mine == INDEX_NONE) { return Mine; }
	static const bool bPriorFree = FParse::Param(FCommandLine::Get(), TEXT("PriorFreeWalk"));
	uint32 Near = 0; // those that somebody close by has
	for (auto It = Walking.CreateIterator(); It; ++It)
	{
		// (Another world's clock may be ahead of this one's.)
		if (FMath::Abs(Now-It.Value().When) > 1.) { It.RemoveCurrent(); continue; }
		if (It.Key() != Id && FVector::Dist(It.Value().At, AtCm) < 550.) { Near |= 1u<<It.Value().Kind; }
		if (bPriorFree && Kinds[Mine].Clip && It.Key() != Id && It.Value().Kind == Mine && FVector::Dist(It.Value().At, AtCm) < 550.) { Mine = Kinds[Mine].To > 125. ? Relaxed : Plain; }
	}
	if (!bPriorFree && (Near>>Mine)&1u)
	{
		// (Sent back to the ordinary walk, half the market went by it. Of those nobody near has, the one whose pace is most like theirs; tired is nobody for a neighbour's sake.)
		const double Own = .5*(Kinds[Mine].From+Kinds[Mine].To); double Best = 26.; int32 Other = Mine;
		for (const int32 I : {Relaxed, Plain, Proud, Pockets, BehindBack})
		{
			if (!Share(I)) { continue; }
			const double Off = FMath::Abs(.5*(Kinds[I].From+Kinds[I].To)-Own)+(Kinds[I].bArms ? 6. : 0.);
			if (!((Near>>I)&1u) && Off < Best) { Best = Off; Other = I; }
		}
		Mine = Other == Mine && Kinds[Mine].Clip ? Relaxed : Other;
	}
	Walking.Add(Id, {Mine, AtCm, Now});
	return Mine;
}

int32 SpaceWalks::WithHandsFull(const int32 I)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorFreeWalk"));
	return bPrior || I < 0 || !Kinds[I].bArms ? I : I == Pockets ? Plain : Proud;
}

void SpaceWalks::Here(const uint32 Id, const FVector& AtCm, const double Now)
{
	if (FSeen* Mine = Walking.Find(Id)) { Mine->At = AtCm; Mine->When = Now; }
}

uint32 SpaceWalks::SeedOf(const int32 Want, const uint32 From)
{
	uint32 Seed = From;
	for (int32 I = 0; Want >= 0 && I < 4000 && Drawn(Seed) != Want; ++I) { ++Seed; }
	return Seed;
}

namespace
{
	const UAnimSequence* Low[2*SpaceWalks::Count] = {}; // (written once, before anybody can play one of them)

	/** All of them at once, for everybody: small clips, and nobody waits for a file when a stranger comes round the corner. */
	const UAnimSequence* Kept(const int32 I, const bool bStand)
	{
		check(IsInGameThread());
		static TStrongObjectPtr<UAnimSequence> Clips[2][SpaceWalks::Count];
		static bool bTried = false;
		if (!bTried)
		{
			bTried = true;
			for (int32 K = 0; K < 2*SpaceWalks::Count; ++K)
			{
				const SpaceWalks::FKind& Each = Kinds[K/2];
				if (const TCHAR* Name = K%2 ? Each.Stand : Each.Clip)
				{
					Clips[K%2][K/2].Reset(LoadObject<UAnimSequence>(nullptr, *FString::Printf(TEXT("/Game/Animation/MetaHuman/Retargeted/Locomotion/Manners/%s.%s"), Name, Name)));
					if (!Clips[K%2][K/2]) { UE_LOG(LogTemp, Warning, TEXT("[walks] %s is missing: the ordinary clip in its place"), Name); }
					Low[K] = Clips[K%2][K/2].Get();
				}
			}
			if (!FParse::Param(FCommandLine::Get(), TEXT("PriorNape"))) { UE_LOG(LogTemp, Display, TEXT("[walks] heads come up in %d clips"), Algo::CountIf(Low, [](const UAnimSequence* One) { return One != nullptr; })); }
		}
		return Clips[bStand][I].Get();
	}
}

const UAnimSequence* SpaceWalks::Clip(const int32 I) { return On() && I >= 0 && I < Count ? Kept(I, false) : nullptr; }

float SpaceWalks::LiftOf(const UAnimSequence* Clip)
{
	static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorNape"));
	for (int32 K = 0; bOn && Clip && K < 2*Count; ++K) { if (Low[K] == Clip) { return static_cast<float>(FMath::DegreesToRadians(Kinds[K/2].Low)); } }
	return 0.f;
}

float SpaceWalks::LeanOf(const UAnimSequence* Clip)
{
	static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorWalksUpright"));
	// (Not the tired and those with a hand away: they have a back of their own.)
	constexpr uint32 Set = 1u<<Plain | 1u<<Proud | 1u<<Folded | 1u<<CallLeft | 1u<<CallRight;
	// (3.3 degrees from the hips to the neck, and .82 of what the lower back turns arrives there.)
	for (int32 K = 0; bOn && Clip && K < 2*Count; ++K) { if (Low[K] == Clip) { return Set>>(K/2)&1u ? -FMath::DegreesToRadians(3.3f/.817f) : 0.f; } }
	return 0.f;
}

void SpaceWalks::Lift(FCompactPose& Pose, const UAnimSequence* Clip)
{
	const float Rad = LiftOf(Clip);
	if (Rad == 0.f) { return; }
	const FBoneContainer& Bones = Pose.GetBoneContainer();
	for (const TPair<const TCHAR*, float>& Each : {TPair<const TCHAR*, float>{TEXT("neck_01"), .57f}, TPair<const TCHAR*, float>{TEXT("neck_02"), .43f}})
	{
		const int32 Mesh = Bones.GetPoseBoneIndexForBoneName(FName(Each.Key));
		const FCompactPoseBoneIndex Bone = Mesh == INDEX_NONE ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh));
		if (!Bone.IsValid()) { continue; }
		FQuat Above = FQuat::Identity;
		for (FCompactPoseBoneIndex Parent = Pose.GetParentBoneIndex(Bone); Parent.IsValid(); Parent = Pose.GetParentBoneIndex(Parent)) { Above = Pose[Parent].GetRotation()*Above; }
		Pose[Bone].SetRotation((Above.Inverse()*FQuat(FVector::ForwardVector, Rad*Each.Value)*Above*Pose[Bone].GetRotation()).GetNormalized());
	}
}

const UAnimSequence* SpaceWalks::StandClip(const int32 I)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorStands"));
	return On() && !bPrior && I >= 0 && I < Count ? Kept(I, true) : nullptr;
}

double SpaceWalks::Pace(const uint32 Seed, const double Speed, const double Tall, const bool bLaden, const bool bCalmAndAlone, const double Urge)
{
	// (What a place asks of them still counts: told to stroll, they stroll at their own pace. 128: what almost everybody was told, and did.)
	if (!On() || Speed < 80. || Speed > 170. || !bCalmAndAlone) { return 1.; }
	const FKind& Mine = Kinds[Drawn(Seed)];
	const double Own = FMath::Lerp(Mine.From, Mine.To, ((Mixed(Seed^0x5bd1e995u)>>7)&1023u)/1023.);
	return FMath::Clamp(Own*FMath::Sqrt(FMath::Clamp(Tall, .8, 1.2))*(bLaden ? .92 : 1.)*Urge, 90., 162.)/128.;
}

double SpaceWalks::LegShare(const USkeletalMeshComponent* Body)
{
	check(IsInGameThread());
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorLegStride"));
	const USkeletalMesh* Mesh = Body ? Body->GetSkeletalMeshAsset() : nullptr;
	if (bPrior || !Mesh) { return 1.; }
	static TMap<TObjectKey<USkeletalMesh>, double> Known;
	if (const double* Has = Known.Find(Mesh)) { return *Has; }
	const FReferenceSkeleton& Bones = Mesh->GetRefSkeleton();
	const int32 Calf = Bones.FindBoneIndex(TEXT("calf_l")), Foot = Bones.FindBoneIndex(TEXT("foot_l"));
	double Share = Calf == INDEX_NONE || Foot == INDEX_NONE ? 1.
		: (Bones.GetRefBonePose()[Calf].GetTranslation().Size()+Bones.GetRefBonePose()[Foot].GetTranslation().Size())/84.7;
	if (!(Share > .6 && Share < 1.4)) { Share = 1.; }
	UE_LOG(LogTemp, Display, TEXT("[walks] %s: legs %.1f cm"), *Mesh->GetName(), Share*84.7);
	return Known.Add(Mesh, Share);
}

double SpaceWalks::StepShare(const USkeletalMeshComponent* Body)
{
	// (Short legs step a little shorter still and quicker, as people do; long ones would amble at the paces of our streets.)
	const double Legs = LegShare(Body);
	return Legs < 1. ? FMath::Pow(Legs, 1.25) : 1.+.4*(Legs-1.);
}
