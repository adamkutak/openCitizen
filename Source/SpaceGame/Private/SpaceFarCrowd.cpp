#include "SpaceFarCrowd.h"
#include "SpaceHeadwear.h"
#include "SpaceMetaHuman.h"
#include "SpaceWalks.h"

#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimRuntimeTransformProviderData.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AttributesRuntime.h"
#include "Async/ParallelFor.h"
#include "BonePose.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
	/** The numbers of a person, in the order of FIELDS in Tools/unreal/import_far_crowd.py. */
	constexpr int32 Numbers = 34, CutAt = 15, HatAt = 25;
	constexpr int32 MostNear = 26;
	constexpr double StripCm = 90.;
	constexpr int32 MostLanes = 24;
	// -FarNear=<m>: the change from this near on, to look at it.
	double NearCm() { static const double Cm = [] { double M = 46.; FParse::Value(FCommandLine::Get(), TEXT("FarNear="), M); return 100.*M; }(); return Cm; }
	/** Nobody turns into somebody else before one's eyes nearer than this. */
	constexpr double OpenlyCm = 2000.;
	/** Where the reduced figures lie. -NoFarFigures, for a test: looked for where there are none, as in a package that came without them. */
	const TCHAR* Reduced_() { static const bool bNone = FParse::Param(FCommandLine::Get(), TEXT("NoFarFigures")); return bNone ? TEXT("/Game/Characters/People/FarCrowdNone/SK_FarMid_") : TEXT("/Game/Characters/People/FarCrowd/SK_FarMid_"); }
	bool Openly() { static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorFarRush")); return bOn; }
	double FarCm() { static const double Cm = NearCm()+FMath::Max(400., NearCm()*.22); return Cm; }
	const TCHAR* const HatIs[] = {TEXT("cap"), TEXT("knit"), TEXT("wrap"), TEXT("brim")}; // (HATS in Tools/blender/build_far_crowd.py)
	FVector Seen(const float* Own, const float* Base) { return FVector(FMath::Sqrt(FMath::Max(0.f, Own[0]*Base[0])), FMath::Sqrt(FMath::Max(0.f, Own[1]*Base[1])), FMath::Sqrt(FMath::Max(0.f, Own[2]*Base[2]))); }
	const TCHAR* const Colours[] = {TEXT("SkinTone"), TEXT("HairTone"), TEXT("OwnDrill"), TEXT("OwnSecond"), TEXT("OwnAccent"), TEXT("BaseDrill"), TEXT("BaseSecond"), TEXT("BaseAccent"), TEXT("OwnTrouser"), TEXT("BaseTrouser")};
	int32 PlaceOf(const int32 Colour) { return 3*Colour+(3*Colour >= CutAt)+(3*Colour+1 >= HatAt ? 3 : 0); } // (the haircut lies in between, and the hat before the trousers)

	template <typename T> T* Asset(const FString& Package)
	{
		return FPackageName::DoesPackageExist(Package) ? LoadObject<T>(nullptr, *(Package+TEXT(".")+FPackageName::GetShortName(Package))) : nullptr;
	}
}

int32 FSpaceFarCrowd::Asked()
{
	static const int32 Many = [] { int32 N = 300; FParse::Value(FCommandLine::Get(), TEXT("FarCrowd="), N); return FMath::Clamp(N, 0, 2000); }();
	return Many;
}

FSpaceFarCrowd::~FSpaceFarCrowd()
{
	FWorldDelegates::OnWorldPostActorTick.Remove(Ticking);
	// (Whoever was still waiting to be seen is one of the town now.)
	for (FPerson& Person : People) { if (AActor* Who = Person.Near.Get(); IsValid(Who) && Person.bCalled && !Person.bLent && Town.Show) { Town.Show(*Who); } }
	if (AActor* Of = Holder.Get()) { Of->Destroy(); }
}

bool FSpaceFarCrowd::Begin(UWorld& World, const FVector& InUp, const TArray<FWay>& InWays, const int32 Asked_, const FString& Region)
{
	Ways = InWays; Up = InUp;
	UMaterialInterface* Skin = Asset<UMaterialInterface>(TEXT("/Game/Characters/People/FarCrowd/M_StreetPeopleFar"));
	// (Without the reduced figures each of them would be drawn as whole as somebody near by, three hundred of nineteen thousand triangles: then only if they are asked for.)
	if (int32 Said = 0; Skin && !FPackageName::DoesPackageExist(FString(Reduced_())+TEXT("broker_tallmale")) && !FParse::Value(FCommandLine::Get(), TEXT("FarCrowd="), Said))
	{
		UE_LOG(LogTemp, Warning, TEXT("[far crowd] nobody: the reduced figures are not in this package"));
		return false;
	}
	if (!Skin || Ways.IsEmpty()) { UE_LOG(LogTemp, Warning, TEXT("[far crowd] nobody: %s"), Skin ? TEXT("no street") : TEXT("its material is not in this package")); return false; }

	// Each walks at the pace its loop was captured at, or the feet slide.
	const auto Add = [this](const UAnimSequence* Loop, const double Speed)
	{
		if (!Loop) { return; }
		FClip& One = Clips.AddDefaulted_GetRef();
		One.Loop = TStrongObjectPtr<const UAnimSequence>(Loop); One.Length = FMath::Max(.2, double(Loop->GetPlayLength())); One.Speed = Speed;
	};
	for (int32 I = 0; I < SpaceWalks::Count; ++I) { const SpaceWalks::FKind& Kind = SpaceWalks::Kind(I); if (Kind.Share > 0) { const int32 Was = Clips.Num(); Add(SpaceWalks::Clip(I), .5*(Kind.From+Kind.To)); if (Clips.Num() > Was) { Clips.Last().Kind = I; } } }
	Add(Asset<UAnimSequence>(TEXT("/Game/Animation/MetaHuman/Retargeted/Locomotion/Walk/MH_M_Relaxed_Walk_Loop_F")), 138.);
	if (Clips.IsEmpty()) { UE_LOG(LogTemp, Warning, TEXT("[far crowd] nobody: no walk in this package")); return false; }
	Walks = Clips.Num();
	for (int32 I = 0; I < SpaceWalks::Count; ++I) { if (SpaceWalks::Kind(I).Share > 0) { Add(SpaceWalks::StandClip(I), 0.); } }
	Add(Asset<UAnimSequence>(TEXT("/Game/Animation/MetaHuman/Retargeted/Locomotion/Walk/MH_M_Relaxed_Stand_Idle_Break_v01")), 0.);
	// Which ways go on where this one ends: those that begin there, and the wider street a side street runs into, up it and down it.
	TArray<int32> Part; // of the net: the ways that hang together
	for (int32 I = 0; I < Ways.Num(); ++I) { Part.Add(I); }
	const auto NetOf = [&Part](int32 I) { while (Part[I] != I) { I = Part[I]; } return I; };
	On.SetNum(2*Ways.Num());
	for (int32 I = 0; I < On.Num(); ++I)
	{
		const FVector End = To({I/2, I%2 == 1});
		for (int32 K = 0; K < On.Num(); ++K)
		{
			const FEnd Next{K/2, K%2 == 1};
			if (Next.Way == I/2) { continue; }
			const FVector Joins = FMath::ClosestPointOnSegment(End, From(Next), To(Next));
			const bool bBegins = FVector::DistSquared(End, From(Next)) < 260.*260. && FMath::Abs((End-From(Next)).Dot(Up)) < 40.;
			const bool bRunsIn = FVector::DistSquared(End, Joins) < FMath::Square(Ways[Next.Way].Half+150.) && FMath::Abs((End-Joins).Dot(Up)) < 40. && FVector::DistSquared(Joins, To(Next)) > 250.*250.;
			if (bBegins || bRunsIn) { On[I].Add(Next); Part[NetOf(Next.Way)] = NetOf(I/2); }
		}
	}
	// On a scrap of pavement by itself they would only go to and fro.
	TMap<int32, double> Hangs;
	for (int32 I = 0; I < Ways.Num(); ++I) { Hangs.FindOrAdd(NetOf(I)) += FVector::Dist(Ways[I].From, Ways[I].To); }
	TArray<double> Share;
	for (int32 I = 0; I < Ways.Num(); ++I) { Share.Add(Hangs[NetOf(I)] >= 6000. ? FVector::Dist(Ways[I].From, Ways[I].To) : 0.); }
	// Several walks lie side by side in a passage: each of them had its full number, and people stood there like a wall. They share it.
	double Before = 0., After = 0.;
	TArray<double> Alone = Share;
	for (int32 I = 0; I < Ways.Num(); ++I)
	{
		if (Share[I] <= 0.) { continue; }
		const FVector Dir = (Ways[I].To-Ways[I].From).GetSafeNormal();
		double Beside = 0.;
		for (const double Part : {.2, .5, .8})
		{
			const FVector At = FMath::Lerp(Ways[I].From, Ways[I].To, Part);
			for (int32 K = 0; K < Ways.Num(); ++K)
			{
				if (K == I || Share[K] <= 0. || FMath::Abs(Dir.Dot((Ways[K].To-Ways[K].From).GetSafeNormal())) < .9) { continue; }
				// (Its full number again only where the two do not share any pavement.)
				const double Off = FVector::Dist(At, FMath::ClosestPointOnSegment(At, Ways[K].From, Ways[K].To)), Both = FMath::Max(1., Ways[I].Half+Ways[K].Half);
				Beside += FMath::Clamp(1.-Off/Both, 0., 1.)/3.;
			}
		}
		Alone[I] = Share[I]/(1.+Beside); Before += Share[I]; After += Alone[I];
	}
	Share = Alone;
	const int32 Many = FMath::Clamp(FMath::RoundToInt32(Asked_*After/FMath::Max(1., Before)), FMath::Min(Asked_, 20), Asked_);
	UE_LOG(LogTemp, Display, TEXT("[far crowd] %d asked for, %d fit: walks side by side share their people"), Asked_, Many);
	if (!Share.ContainsByPredicate([](const double Each) { return Each > 0.; })) { UE_LOG(LogTemp, Warning, TEXT("[far crowd] nobody: no walk of sixty metres here")); return false; }

	FActorSpawnParameters How;
	How.ObjectFlags |= RF_Transient;
	// Near the street: the places of instances are kept in single precision, from here.
	AActor* Of = World.SpawnActor<AActor>(FVector::ZeroVector, FRotator::ZeroRotator, How);
	if (!Of) { return false; }
	Holder = Of;
	USceneComponent* Root = NewObject<USceneComponent>(Of);
	Of->SetRootComponent(Root);
	Root->SetWorldLocation(Ways[0].From);
	Root->RegisterComponent();

	static const TCHAR* const Roles[] = {TEXT("traveller"), TEXT("trader"), TEXT("mechanic"), TEXT("colonist"), TEXT("dock_master"), TEXT("engineer"), TEXT("merchant"), TEXT("pilot")};
	constexpr int32 MostFigures = 96;
	const bool bReduced = FPackageName::DoesPackageExist(FString(Reduced_())+TEXT("broker_tallmale"));
	TMap<FString, int32> Known;
	FRandomStream Dice(7411);
	double Room = 0.;
	for (const double Each : Share) { Room += Each; }
	int32 Whole = 0;
	// Where they are: most on their way, singly, in twos and threes and with gaps between; the others stand in company where there is a reason to.
	TArray<FPerson> Places;
	TArray<FVector> Knots;
	const auto Free = [&Knots](const FVector& At, const double Apart) { return !Knots.ContainsByPredicate([&](const FVector& Each) { return FVector::DistSquared(Each, At) < Apart*Apart; }); };
	TArray<FVector> Stops = Spots;
	for (int32 I = 0; I < On.Num(); ++I)
	{
		// The corners: beside the way, a little before it runs into others.
		const FEnd Mine{I/2, I%2 == 1};
		const FVector Dir = FVector::VectorPlaneProject(To(Mine)-From(Mine), Up).GetSafeNormal();
		if (On[I].Num() > 1 && Share[Mine.Way] > 700. && Ways[Mine.Way].Half > 240.) { Stops.Add(To(Mine)-Dir*190.+FVector::CrossProduct(Up, Dir)*(.78*Ways[Mine.Way].Half)); }
	}
	for (int32 I = Stops.Num()-1; I > 0; --I) { Stops.Swap(I, Dice.RandHelper(I+1)); }
	int32 Standing = 0;
	// (Two stood talking in a flower bed. The nearest way knows how high the pavement is.)
	const auto Barred = [&](const FVector& Stop)
	{
		double Least = 1.e12; FVector On_ = Stop;
		for (const FWay& Way : Ways) { const FVector Next = FMath::ClosestPointOnSegment(Stop, Way.From, Way.To); if (const double D = FVector::DistSquared(Next, Stop); D < Least) { Least = D; On_ = Next; } }
		if (FMath::Abs((Stop-On_).Dot(Up)) > 25.) { return true; }
		const FVector Here = Stop+Up*(On_-Stop).Dot(Up);
		FCollisionResponseParams Scenery; Scenery.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore);
		return World.SweepTestByChannel(Here+Up*200., Here+Up*95., FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(68.f), FCollisionQueryParams(SCENE_QUERY_STAT(FarCrowdStop), false, Of), Scenery);
	};
	for (const FVector& Stop : Stops)
	{
		if (Clips.Num() <= Walks || Standing >= Many/6) { break; }
		if (!Free(Stop, 900.) || Barred(Stop)) { continue; }
		Knots.Add(Stop);
		const int32 Company = Dice.FRand() < .6f ? 2 : 3;
		FVector Out = FVector::VectorPlaneProject(Ways[0].To-Ways[0].From, Up).GetSafeNormal().RotateAngleAxis(Dice.FRandRange(0., 360.), Up);
		for (int32 K = 0; K < Company; ++K)
		{
			// Around a point between them, turned to it, nobody quite exactly.
			FPerson& Person = Places.AddDefaulted_GetRef();
			Person.bStands = true;
			Person.At = Stop+Out*Dice.FRandRange(46., 62.);
			Person.Ahead = (-Out).RotateAngleAxis(Dice.FRandRange(-16., 16.), Up);
			Person.Home = Person.At; Person.HomeAhead = Person.Ahead; Person.bHome = true;
			if (K > 0) { Person.With = Places.Num()-2; Places[Places.Num()-2].With = Places.Num()-1; }
			Out = Out.RotateAngleAxis(Company == 2 ? 180.+Dice.FRandRange(-20., 20.) : 120.+Dice.FRandRange(-12., 12.), Up);
			++Standing;
		}
	}
	while (Places.Num() < Many)
	{
		FPerson Lead;
		double Best = -1.;
		for (int32 Try = 0; Try < 14 && Best < 480.; ++Try)
		{
			// Evenly by length, whichever way that is, and rather where there is a gap.
			FPerson Person;
			double Left = Dice.FRandRange(0., Room);
			while (Person.Way < Ways.Num()-1 && Left > Share[Person.Way]) { Left -= Share[Person.Way]; ++Person.Way; }
			Left *= FVector::Dist(Ways[Person.Way].From, Ways[Person.Way].To)/FMath::Max(1., Share[Person.Way]); // (all along it, however small its share)
			Person.bBack = Dice.FRand() < .5f;
			const FEnd Mine{Person.Way, Person.bBack};
			Person.Ahead = FVector::VectorPlaneProject(To(Mine)-From(Mine), Up).GetSafeNormal();
			// Everybody to the right of the middle, so that those who meet pass each other: two loose streams.
			Person.Side = Dice.FRandRange(.34, .90); // (and the middle stays free to look through)
			Person.At = From(Mine)+(To(Mine)-From(Mine)).GetSafeNormal()*Left+FVector::CrossProduct(Up, Person.Ahead)*(Person.Side*Ways[Person.Way].Half);
			Looks = 5; Person.At = Clear(Person.Way, Person.At);
			double Least = 1.e6;
			for (const FVector& Each : Knots) { Least = FMath::Min(Least, FVector::Dist(Each, Person.At)); }
			if (Least > Best) { Best = Least; Lead = Person; }
		}
		Knots.Add(Lead.At);
		const float Roll = Dice.FRand();
		const int32 Company = FMath::Min(Roll < .56f ? 1 : Roll < .87f ? 2 : 3, Many-Places.Num()), First = Places.Num();
		Places.Add(Lead);
		for (int32 K = 1; K < Company; ++K)
		{
			// The second beside the first, towards the middle; the third behind the gap between them. On a narrow way one behind the other.
			FPerson Person = Lead;
			const bool bNarrow = Ways[Lead.Way].Half < 150.;
			Person.Lead = First;
			Person.Beside = bNarrow ? FVector2D(0., 115.*K) : K == 1 ? FVector2D(-Dice.FRandRange(68., 80.), Dice.FRandRange(-12., 18.)) : FVector2D(-36., Dice.FRandRange(98., 118.));
			Person.At = Lead.At+FVector::CrossProduct(Up, Lead.Ahead)*Person.Beside.X-Lead.Ahead*Person.Beside.Y;
			Places.Add(Person);
		}
	}

	// Who they are: more people than there are places, and each place takes the one who has least in common with those about it.
	struct FOne { FPerson Is; FString Full; float Own[Numbers]; };
	TArray<FOne> Pool;
	const int32 Wide = FMath::Min(Many*4, 900);
	for (int32 Try = 0; Try < Wide*6 && Pool.Num() < Wide; ++Try)
	{
		const TCHAR* const Trade = Roles[Dice.RandHelper(UE_ARRAY_COUNT(Roles))];
		const FString Role = Trade;
		const int32 Seed = Dice.RandRange(1, 1 << 24);
		const FString Full = SpaceMetaHuman::StreetFigure(Role, Seed, Region);
		if (Full.IsEmpty()) { continue; }
		int32* At = Known.Find(Full);
		if (!At)
		{
			if (Figures.Num() >= MostFigures) { continue; }
			// The reduced copy where there is one; else the figure as it is, which is good enough to see whether this works at all.
			const FString Reduced = Full.RightChop(Full.Find(TEXT("SK_StreetWear_"))+14);
			USkeletalMesh* Mesh = Asset<USkeletalMesh>(FString(Reduced_())+Reduced);
			if (!Mesh && !bReduced) { Mesh = Asset<USkeletalMesh>(Full); ++Whole; }
			// One read of a clip is for all of them.
			if (!Mesh || (!Builds.IsEmpty() && Mesh->GetRefSkeleton().GetRawBoneNum() != Builds[0].Joints.Num())) { Known.Add(Full, INDEX_NONE); continue; }
			UInstancedSkinnedMeshComponent* Body = NewObject<UInstancedSkinnedMeshComponent>(Of);
			Body->SetupAttachment(Root);
			Body->SetSkinnedAssetAndUpdate(Mesh);
			Body->SetMaterial(0, Skin);
			Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Body->SetNumCustomDataFloats(Numbers);
			Body->SetHasPerInstancePrevTransforms(true);
			UAnimRuntimeTransformProviderData* Poses = UAnimRuntimeTransformProviderData::CreateAnimRuntimeTransformProviderData(Body);
			Body->SetTransformProvider(Poses);
			Body->RegisterComponent();
			FFigure& Figure = Figures.AddDefaulted_GetRef();
			Figure.Body = Body; Figure.Poses = Poses; Figure.Build = BuildOf(*Mesh);
			Figure.Tracks.Init(INDEX_NONE, Clips.Num()*Phases);
			At = &Known.Add(Full, Figures.Num()-1);
		}
		if (*At == INDEX_NONE) { continue; }

		FOne& One = Pool.AddDefaulted_GetRef();
		One.Full = Full;
		One.Is.Figure = *At; One.Is.Role = Trade; One.Is.Seed = static_cast<uint32>(Seed); One.Is.Tall = SpaceMetaHuman::BodyScale(Role, Seed);
		// The colours come from the painter of the ordinary figures, so nobody changes clothes on the way here.
		const float Plain[Numbers] = {.236f, .105f, .068f, .022f, .013f, .009f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f};
		FMemory::Memcpy(One.Own, Plain, sizeof(Plain));
		FString Cut = Full.RightChop(Full.Find(TEXT("SK_StreetWear_"))+14);
		Cut.RemoveFromEnd(TEXT("_head02"));
		const FString Hat = SpaceHeadwear::Pick(Cut, Role, Region, Seed);
		for (int32 I = 0; I < UE_ARRAY_COUNT(HatIs); ++I) { if (Hat.StartsWith(FString(HatIs[I])+TEXT("_"))) { One.Is.Hat = I+1; } }
		if (const USkeletalMesh* Dressed = Asset<USkeletalMesh>(Full); Dressed && !Dressed->GetMaterials().IsEmpty())
		{
			UMaterialInstanceDynamic* Paint = UMaterialInstanceDynamic::Create(Dressed->GetMaterials()[0].MaterialInterface, Of);
			SpaceMetaHuman::PaintStreetFigure(Paint, Role, Seed, Region);
			for (int32 I = 0; Paint && I < UE_ARRAY_COUNT(Colours); ++I)
			{
				FLinearColor Colour;
				if (Paint->GetVectorParameterValue(FMaterialParameterInfo(Colours[I]), Colour)) { const int32 K = PlaceOf(I); One.Own[K] = Colour.R; One.Own[K+1] = Colour.G; One.Own[K+2] = Colour.B; }
			}
			if (float Worn = 1.f; Paint && Paint->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Cut")), Worn))
			{
				// (16 and 32 on top are a beard and a moustache. Every hat brings the little hair one sees below it, so no other is worn with it.)
				const int32 Is = FMath::RoundToInt32(Worn);
				One.Own[CutAt] = One.Is.Hat ? float(Is-Is%16+64*One.Is.Hat) : Is == 11 ? 7.f : Worn; // (no knot on the crown on these)
			}
		}
		if (One.Is.Hat)
		{
			const SpaceHeadwear::FDye& Dye = SpaceHeadwear::DyeOf(Seed);
			const FLinearColor Cloth(Dye.Cloth);
			One.Is.HatDye = Dye.Cloth.DWColor();
			One.Own[HatAt] = Cloth.R; One.Own[HatAt+1] = Cloth.G; One.Own[HatAt+2] = Cloth.B;
		}
		One.Is.Line = static_cast<int32>(GetTypeHash(Cut.Left(FMath::Max(0, Cut.Find(TEXT("_"))))) & 0x7fffffff);
		One.Is.Drill = Seen(One.Own+PlaceOf(2), One.Own+PlaceOf(5)); One.Is.Second = Seen(One.Own+PlaceOf(3), One.Own+PlaceOf(6));
	}
	if (Pool.IsEmpty()) { UE_LOG(LogTemp, Warning, TEXT("[far crowd] nobody: no figures in this package")); return false; }
	TArray<bool> Taken;
	Taken.Init(false, Pool.Num());
	const auto Alike = [](const FPerson& A, const FPerson& B) { return A.Line == B.Line && FVector::Dist(A.Drill, B.Drill) < .13 && FVector::Dist(A.Second, B.Second) < .13; };
	const auto PaceOf = [this](const FPerson& Each) { return Clips[ClipOf(Each.Seed)].Speed*Each.Tall; };
	int32 Same = 0, SameHat = 0;
	for (int32 I = 0; I < Places.Num(); ++I)
	{
		int32 Who = INDEX_NONE;
		double Least = 1.e12;
		for (int32 K = 0; K < Pool.Num(); ++K)
		{
			if (Taken[K]) { continue; }
			const FPerson& One = Pool[K].Is;
			double Cost = Dice.FRand();
			// (They walk at their own pace, so those who are out together have to be of one pace.)
			if (Places[I].Lead != INDEX_NONE) { Cost += 9.*FMath::Max(0., FMath::Abs(PaceOf(One)/FMath::Max(1., PaceOf(People[Places[I].Lead]))-1.)-.05)*100.; }
			for (int32 N = 0; N < I && Cost < Least; ++N)
			{
				const FPerson& Other = People[N];
				const double Off = FVector::DistSquared(Other.At, Places[I].At);
				const bool bAlike = Alike(One, Other);
				// (They move, so that what is far off now may be beside them in half a minute: seldom the same anywhere.)
				Cost += bAlike ? Off < 1500.*1500. ? 120. : 5. : One.Line == Other.Line && Off < 500.*500. ? 14. : 0.;
				if (One.Hat && One.Hat == Other.Hat) { Cost += Off < 1000.*1000. ? 120. : One.HatDye == Other.HatDye ? 9. : 1.; }
			}
			if (Cost < Least) { Least = Cost; Who = K; }
		}
		if (Who == INDEX_NONE) { break; }
		Taken[Who] = true;
		FPerson Person = Places[I];
		const FPerson& One = Pool[Who].Is;
		Person.Figure = One.Figure; Person.Role = One.Role; Person.Seed = One.Seed; Person.Tall = One.Tall; Person.Line = One.Line; Person.Hat = One.Hat; Person.HatDye = One.HatDye; Person.Drill = One.Drill; Person.Second = One.Second;
		Person.Phase = Dice.RandHelper(Phases);
		Person.Clip = Person.bStands ? Walks+Dice.RandHelper(Clips.Num()-Walks) : ClipOf(Person.Seed);
		for (int32 N = 0; N < I; ++N) { const double Off = FVector::DistSquared(People[N].At, Person.At); Same += Off < 1500.*1500. && Alike(Person, People[N]); SameHat += Off < 1000.*1000. && Person.Hat && Person.Hat == People[N].Hat; }
		FFigure& Figure = Figures[Person.Figure];
		UInstancedSkinnedMeshComponent* Body = Figure.Body.Get();
		if (!Body) { break; }
		const auto Has = [&](const int32 Which)
		{
			if (Figure.Tracks[Which] != INDEX_NONE) { return; }
			const FAnimRuntimeTrackAllocation Made = Figure.Poses->AllocateTrack(EPreviousBoneTransformUpdateMode::DuplicateCurrentToPrevious);
			Figure.Tracks[Which] = Made.Index;
			Builds[Figure.Build].Used[Which] = true;
			for (FCompressedBoneTransform& Bone : Made.Current->GetTransforms()) { StoreCompressedBoneTransform(Bone, FMatrix44f::Identity); }
		};
		Has(Person.Clip*Phases+Person.Phase);
		// (Back from near by they go on with whichever of the three steps is nearest theirs.)
		for (int32 K = 0; K < Phases; ++K) { Has(ClipOf(Person.Seed)*Phases+K); }
		Person.Was = Stand(Person);
		const FPrimitiveInstanceId Id = Body->AddInstance(Person.Was, Figure.Tracks[Person.Clip*Phases+Person.Phase], true);
		Person.Id = Id.Id;
		Body->SetCustomData(Id, MakeArrayView(Pool[Who].Own));
		People.Add(Person);
	}
	Wanted = People.Num();
	UE_LOG(LogTemp, Display, TEXT("[far crowd] chosen from %d; %d pairs within 15 m in the same outfit and colour, %d within 10 m with the same hat; %d with a hat; %d places to stand"),
		Pool.Num(), Same, SameHat, Algo::CountIf(People, [](const FPerson& Each) { return Each.Hat > 0; }), Stops.Num());
	Pose();
	UE_LOG(LogTemp, Display, TEXT("[far crowd] %d of %d people from %d figures (%d of them not reduced) in %d builds, %d walks and %d ways to stand in %d phases, along %.0f m; %d of them stand; %d of %d ends lead on"),
		People.Num(), Many, Figures.Num(), Whole, Builds.Num(), Walks, Clips.Num()-Walks, Phases, Room*.01,
		Algo::CountIf(People, [](const FPerson& Each) { return Each.bStands; }), Algo::CountIf(On, [](const TArray<FEnd>& Each) { return !Each.IsEmpty(); }), On.Num());
	if (People.IsEmpty()) { return false; }
	Ticking = FWorldDelegates::OnWorldPostActorTick.AddLambda([this, Mine = TWeakObjectPtr<UWorld>(&World)](const UWorld* Of, ELevelTick, const float Seconds) { if (Of == Mine.Get() && Holder.IsValid()) { Tick(Seconds); } });
	return true;
}

FTransform FSpaceFarCrowd::Stand(const FPerson& Person) const
{
	// (The figures face their own +Y. Whoever is not shown keeps the place, at no size.)
	return FTransform(FRotationMatrix::MakeFromYZ(Person.Ahead, Up).ToQuat(), Person.At, FVector(Person.bShown ? Person.Tall : 0.));
}

int32 FSpaceFarCrowd::ClipOf(const uint32 Seed) const
{
	const int32 Kind = SpaceWalks::Of(Seed);
	for (int32 I = 0; I < Walks; ++I) { if (Clips[I].Kind == Kind && Kind != INDEX_NONE) { return I; } }
	return Walks-1; // (the walk of those without one of their own)
}

bool FSpaceFarCrowd::InStep(const int32 Track, const FBody& Body, const double Was) const
{
	return FMath::Abs(Body.Split-Split[Track]) < 7. && (Body.Split-Was)*(Split[Track]-SplitWas[Track]) > 0.;
}

double FSpaceFarCrowd::Until(const FVector& At) const
{
	static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorFarRush"));
	if (!bOn || !Eye.IsSet()) { return 1.e6; }
	const FVector To_ = At-Eye.GetValue();
	const double Off = To_.Size();
	// (Their own walk may be towards one too.)
	return (Off-OpenlyCm)/FMath::Max(1., EyeGoes.Dot(To_.GetSafeNormal())+(Off < 2500. ? 120. : 0.));
}

bool FSpaceFarCrowd::Rushes() const
{
	static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorFarRush"));
	return bOn && EyeGoes.Size() > 250.;
}

void FSpaceFarCrowd::Call()
{
	static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("NoFarSwap"));
	if (bOff || !Town.Call || !Eye.IsSet()) { return; }
	int32 Near = 0;
	const bool bOpenly_ = Openly();
	TArray<TPair<double, int32>> Come;
	for (int32 I = 0; I < People.Num(); ++I)
	{
		const FPerson& Person = People[I];
		Near += Person.bCalled;
		if (const double Off = FVector::DistSquared(Person.At, Eye.GetValue()); !Person.bCalled && !Person.bLost)
		{
			// Whoever runs or flies in would be there before anybody has changed: the sooner one gets there, the further off it begins.
			double Soon = Off < FMath::Square(22000.) ? Until(Person.At) : 1.e6;
			if (Rushes() && Off < FMath::Square(3200.)) { Soon = FMath::Min(Soon, (FMath::Sqrt(Off)-OpenlyCm)/(.5*EyeGoes.Size())); }
			// (Nobody changes before one's eyes: so near only those behind one's back, for one may turn round any moment.)
			if (bOpenly_ && Off < OpenlyCm*OpenlyCm && !Town.Hidden(Person.At, false)) { continue; }
			if ((Off < NearCm()*NearCm() && Now >= Person.NotBefore) || Soon < 5.) { Come.Emplace(Soon < 5. ? Soon : Off, I); }
		}
	}
	Come.Sort();
	// (At a run the forty metres round one change every few seconds: whoever is only somewhere about leaves room for those one is about to meet, round the next corner too.)
	const bool bRuns = Rushes();
	const int32 Calmly = bRuns ? MostNear-8 : MostNear;
	bFull = Near >= (bRuns ? MostNear-10 : MostNear-4);
	int32 Now_ = 0;
	for (const auto& One : Come)
	{
		const bool bSoon = One.Key < 2.5;
		if (Near >= (bSoon ? MostNear+(bRuns ? 16 : 10) : Calmly) || Now_ >= (bSoon ? bRuns ? 8 : 5 : 3)) { break; }
		FPerson& Person = People[One.Value];
		if (Person.bCalled) { continue; }
		// (A little ahead: whoever sets off takes a moment to get into their walk.)
		const auto Comes = [&](FPerson& Each)
		{
			AActor* Who = Town.Call(Each.Role, Each.Seed, Each.At+Each.Ahead*(Each.bStands ? 0. : 55.), Each.Ahead, Clips[Each.Clip].Speed*Each.Tall, Each.bStands);
			if (Who) { Each.Near = Who; Each.bCalled = true; Each.bLent = false; Each.Since = 0.; ++Near; ++Now_; }
			return Who;
		};
		AActor* Who = Comes(Person);
		if (Who && Person.bStands && People.IsValidIndex(Person.With) && People[Person.With].bStands && !People[Person.With].bCalled)
		{
			if (AActor* Other = Now < People[Person.With].NotBefore ? nullptr : Comes(People[Person.With])) { Town.Talk(*Who, *Other); }
		}
	}
}

void FSpaceFarCrowd::Say(const TCHAR* What, const FPerson& Person, const double GapCm, const double Step, const double Turned) const
{
	const AActor* Of = Holder.Get();
	const APlayerController* Player = Of ? Of->GetWorld()->GetFirstPlayerController() : nullptr;
	FVector2D In(-1., -1.);
	if (Player) { Player->ProjectWorldLocationToScreen(Person.At+Up*95., In); }
	UE_LOG(LogTemp, Display, TEXT("[far change] %.2f s %s: %.1f m off, gap %.1f cm, feet %.1f cm apart in their step, turned %.0f, %s, in the picture at %.0f %.0f"),
		Now, What, Eye.IsSet() ? .01*FVector::Dist(Person.At, Eye.GetValue()) : 0., GapCm, Step, Turned, Person.bStands ? TEXT("stands") : TEXT("walks"), In.X, In.Y);
}

void FSpaceFarCrowd::Anew(FPerson& Person)
{
	// Whose hour it is not stays at home.
	const int32 Mine_ = static_cast<int32>(&Person-People.GetData());
	if (Mine_ >= Wanted) { return; }
	UInstancedSkinnedMeshComponent* Body = Figures[Person.Figure].Body.Get();
	const auto Goes = [&] { if (Body) { Body->SetInstanceAnimationIndex(FPrimitiveInstanceId{Person.Id}, Figures[Person.Figure].Tracks[Person.Clip*Phases+Person.Phase]); } };
	// Back to their company, if they had one.
	if (Person.bHome && Person.bStands)
	{
		if (FVector::DistSquared(Person.Home, Eye.GetValue()) < FarCm()*FarCm() || !Town.Unseen(Person.Home)) { return; }
		Person.bLost = false; Person.At = Person.Home; Person.Ahead = Person.HomeAhead; Goes();
		return;
	}
	// Somewhere else, a good way off and where nobody looks.
	const int32 Way = Chance.RandHelper(Ways.Num());
	const FVector At = FMath::Lerp(Ways[Way].From, Ways[Way].To, Chance.FRand());
	if (FVector::DistSquared(At, Eye.GetValue()) < FarCm()*FarCm() || !Town.Unseen(At)) { return; }
	Person.bLost = false; Person.bStands = false; Person.With = Person.Lead = INDEX_NONE; Person.Give = 0.; Person.Way = Way; Person.bBack = Chance.FRand() < .5f; Person.Clip = ClipOf(Person.Seed);
	Person.Side = FMath::Clamp(Person.Side, .34, .90);
	const FEnd Mine{Way, Person.bBack};
	Person.Ahead = FVector::VectorPlaneProject(To(Mine)-From(Mine), Up).GetSafeNormal();
	Person.At = At+FVector::CrossProduct(Up, Person.Ahead)*(Person.Side*Ways[Way].Half);
	Goes();
}

bool FSpaceFarCrowd::Swap(FPerson& Person, const double Seconds)
{
	if (Person.bLost) { Anew(Person); return Person.bLost; }
	if (!Person.bCalled)
	{
		// Too many for the hour: home, once nobody sees it.
		if (const int32 Mine_ = static_cast<int32>(&Person-People.GetData()); Mine_ >= Wanted && (Now < 1. || ((Mine_+Ticks)%40 == 0 && Town.Unseen(Person.At)))) { Person.bLost = true; return true; }
		return false;
	}
	AActor* Who = Person.Near.Get();
	if (!IsValid(Who))
	{
		// The town has taken them away, out of sight. (Not here yet: then nothing has happened.)
		Person.bLost = Person.bLent; Person.bCalled = Person.bLent = false; Person.Near.Reset();
		return Person.bLost;
	}
	const FBody Body = Town.See(*Who);
	const double Was = Person.Split;
	Person.Split = Body.Split; Person.Since += Seconds;
	const auto Between = [this](const FVector& A, const FVector& B) { return FMath::RadiansToDegrees(FMath::Atan2(FVector::CrossProduct(A, B).Dot(Up), A.Dot(B))); };
	if (!Person.bLent)
	{
		const FVector Gap = FVector::VectorPlaneProject(Body.At-Person.At, Up);
		// So close so soon that nobody can wait for the right foot: put right in the one place, then changed over as they are.
		const bool bHurry = Until(Person.At) < 1.2;
		if (bHurry && Body.bDressed && Gap.Size() > 2.) { Town.Nudge(*Who, -Gap); }
		const double Turned = Between(Person.Ahead, Body.Facing), Feet = Body.Split-Split[Person.Clip*Phases+Person.Phase];
		bool bNow = Person.bStands && Body.bDressed && Person.Since > .5 && Gap.Size() < 9. && FMath::Abs(Turned) < 12.;
		if (!Person.bStands)
		{
			// Side by side in one place, one of them unseen, until both have the same foot in front. Theirs is a little quicker till then, or that might never be.
			const double Speed = Clips[Person.Clip].Speed*Person.Tall;
			const FVector Want = FVector::VectorPlaneProject(Body.At+Body.Facing*150.-Person.At, Up).GetSafeNormal(UE_SMALL_NUMBER, Person.Ahead);
			const double Off = FMath::Atan2(FVector::CrossProduct(Person.Ahead, Want).Dot(Up), Person.Ahead.Dot(Want)), Most = FMath::DegreesToRadians(95.)*Seconds;
			Person.Ahead = FVector::VectorPlaneProject(Person.Ahead.RotateAngleAxisRad(FMath::Clamp(Off*FMath::Min(1., 4.*Seconds), -Most, Most), Up), Up).GetSafeNormal(UE_SMALL_NUMBER, Person.Ahead);
			Person.At += Person.Ahead*(Speed*(1.+FMath::Clamp(Gap.Dot(Person.Ahead)/250., -.15, .15))*Seconds)+Up*((Body.At-Person.At).Dot(Up)*FMath::Min(1., 5.*Seconds));
			// (Whoever is not seen can be put right: left to themselves they were 79 cm off on the average, and two of five on the other foot.)
			static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorFarGap"));
			Town.Pace(*Who, Speed*(bPrior ? Gap.Size() < 40. ? 1.07 : 1. : 1.12), Seconds);
			const bool bStep = InStep(Person.Clip*Phases+Person.Phase, Body, Was);
			if (!bPrior && Body.bDressed) { Town.Nudge(*Who, -Gap.GetClampedToMaxSize(38.*Seconds)); }
			bNow = Body.bDressed && Body.Speed > 60. && ((Gap.Size() < (bPrior ? 18. : 9.) && bStep && (bPrior || FMath::Abs(Turned) < 12.)) || (bPrior && Person.Since > 8. && Gap.Size() < 60.));
			if (bNow && !bStep) { ++Odd; }
		}
		// (Where nobody looks there is nothing to get right.)
		static const bool bPriorClose = FParse::Param(FCommandLine::Get(), TEXT("PriorFarClose"));
		if (!bNow && !bPriorClose && Body.bDressed && Person.Since > .5 && Town.Unseen(Person.At) && Town.Unseen(Body.At)) { bNow = true; }
		if (!bNow && bHurry && Body.bDressed && Gap.Size() < 25.) { bNow = true; ++Hurried; }
		// A plain figure that stays one is better than two people swapped in the middle of the picture: hair and stance changed at 6 and at 8 m.
		if (Openly() && Body.bDressed && FVector::DistSquared(Person.At, Eye.GetValue()) < FMath::Square(OpenlyCm)) { bNow = Person.Since > .3 && Town.Hidden(Person.At, false) && Town.Hidden(Body.At, false); }
		if (bNow)
		{
			Town.Show(*Who);
			Person.bLent = true; ++Over; OverCm += Gap.Size(); Kmost = FMath::Max(Kmost, Gap.Size());
			Say(TEXT("to near"), Person, Gap.Size(), Feet, Turned);
			// Those who were out together stay so.
			const int32 Mine_ = static_cast<int32>(&Person-People.GetData());
			for (int32 I = 0; I < People.Num(); ++I)
			{
				const FPerson& Other = People[I];
				if (I == Mine_ || !Other.bLent || !Other.Near.IsValid()) { continue; }
				if (Person.Lead == I && Person.Beside.Y < 60.) { Town.Walk(*Other.Near, *Who); }
				else if (Other.Lead == Mine_ && Other.Beside.Y < 60.) { Town.Walk(*Who, *Other.Near); }
			}
		}
		else if (Person.Since > 14.)
		{
			// It is not to be: they stay the figure they are and go on. Somebody seen to jump is worse than somebody a little plain.
			if (!Town.LetGo(*Who)) { return true; }
			Person.bCalled = false; Person.Near.Reset(); Person.NotBefore = Now+6.; ++Person.Tries; ++Kept;
			Say(TEXT("not to near"), Person, Gap.Size(), Feet, Turned);
			return false;
		}
		return true;
	}
	Person.At = Body.At; Person.Ahead = Body.Facing;
	// Whoever runs leaves people behind who still count as near, and those ahead stayed plain for want of room: 36 of 36 were taken, and 30 figures stood nearer than 15 m.
	static const bool bRush = !FParse::Param(FCommandLine::Get(), TEXT("PriorFarRush"));
	const FVector Off_ = Body.At-Eye.GetValue();
	const bool bPassed = bRush && bFull && EyeGoes.Size() > 250. && (EyeGoes.Dot(Off_) < 0. || Off_.SizeSquared() > FMath::Square(3200.)) && Town.Unseen(Body.At) && (!Openly() || Off_.SizeSquared() > FMath::Square(2500.));
	if ((!bPassed && FVector::DistSquared(Body.At, Eye.GetValue()) < FarCm()*FarCm()) || !Body.bFree || Body.Speed < 60.) { return true; }
	const int32 Mine = ClipOf(Person.Seed);
	int32 Phase = INDEX_NONE;
	double Least = 7.;
	for (int32 I = 0; I < Phases; ++I) { if (const double Apart = FMath::Abs(Body.Split-Split[Mine*Phases+I]); Apart < Least && InStep(Mine*Phases+I, Body, Was)) { Phase = I; Least = Apart; } }
	// (Out of step only where nobody looks, however far off that is.)
	if (Phase == INDEX_NONE && !Town.Unseen(Body.At)) { return true; }
	// The way they are on, and in which direction.
	int32 Way = INDEX_NONE;
	double Best = 700.*700.;
	for (int32 I = 0; I < Ways.Num(); ++I) { if (const double D = FMath::PointDistToSegmentSquared(Body.At, Ways[I].From, Ways[I].To); D < Best) { Best = D; Way = I; } }
	if (Way == INDEX_NONE || !Town.LetGo(*Who)) { return true; }
	Person.Way = Way; Person.bBack = (Ways[Way].To-Ways[Way].From).Dot(Body.Facing) < 0.; Person.bStands = false; Person.With = Person.Lead = INDEX_NONE; Person.Give = 0.;
	const FVector Dir = FVector::VectorPlaneProject(To({Way, Person.bBack})-From({Way, Person.bBack}), Up).GetSafeNormal();
	Person.Side = FMath::Clamp((Body.At-Ways[Way].From).Dot(FVector::CrossProduct(Up, Dir))/FMath::Max(1., Ways[Way].Half), -.92, .92);
	Person.Clip = Mine; Person.Phase = FMath::Max(0, Phase);
	Person.bCalled = Person.bLent = false; Person.Near.Reset(); Person.NotBefore = Now+(bPassed ? 12. : 4.); ++Back; Passed += bPassed;
	Say(TEXT("to far"), Person, 0., Phase == INDEX_NONE ? 99. : Least, 0.);
	if (UInstancedSkinnedMeshComponent* Part = Figures[Person.Figure].Body.Get()) { Part->SetInstanceAnimationIndex(FPrimitiveInstanceId{Person.Id}, Figures[Person.Figure].Tracks[Person.Clip*Phases+Person.Phase]); }
	return true;
}

void FSpaceFarCrowd::KeepOff(const double Step_)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorFarClose"));
	const bool bJumped = bCut;
	bCut = false;
	if (bPrior || !Eye.IsSet() || !Town.Call) { return; }
	const double Close = FMath::Min(Openly() ? 2300. : 1500., .6*NearCm());
	// Whoever is still a figure close by and behind a wall goes home: round the next corner stand only people. At a run from further off, for one is there at once.
	// (Never those behind one's back: whoever turns round quickly would find the street empty that they have just come through.)
	const double Clean = Openly() ? Rushes() ? NearCm() : OpenlyCm : 0.;
	int32 Which = 0;
	for (FPerson& Person : People)
	{
		++Which;
		if (Person.bLent || Person.bLost) { continue; }
		if ((Which+Ticks)%6 == 0)
		{
			if (const double Off = FVector::Dist(Person.At, Eye.GetValue()); Off < FMath::Max(Clean, 1500.))
			{
				const bool bHidden = Town.Hidden(Person.At, true);
				if (!bHidden && Off < 1500. && !Town.Hidden(Person.At, false)) { PlainFor += 6.*Step_; Nearest = FMath::Min(Nearest, Off); Say(TEXT("PLAIN and close"), Person, 0., 0., 0.); }
				// (Sent home as soon as a wall hid them, from 46 m on, they had nobody come in their place: at a run the street lay empty for ten seconds. Until one is all but there they can still be relieved. -PriorFarKeeps.)
				static const bool bKeeps = !FParse::Param(FCommandLine::Get(), TEXT("PriorFarKeeps"));
				const bool bWaits = Off >= Clean || (bKeeps && !Person.bCalled && Off > OpenlyCm+1.2*EyeGoes.Size());
				// (Somebody on their way for them is waited for, if there is still the time.)
				if (bHidden && !bWaits && (!Person.bCalled || (Off < OpenlyCm && Person.Since > 1.)))
				{
					if (AActor* Who = Person.bCalled ? Person.Near.Get() : nullptr; IsValid(Who) && !Town.LetGo(*Who)) { continue; }
					Person.bCalled = false; Person.Near.Reset(); Person.bLost = true; ++Cleared;
					continue;
				}
			}
		}
		const FVector To_ = FVector::VectorPlaneProject(Eye.GetValue()-Person.At, Up);
		const double Off = To_.Size();
		if (Off > Close || FMath::Abs((Eye.GetValue()-Person.At).Dot(Up)) > Close) { continue; }
		if (bJumped)
		{
			// (Nobody has seen this place before this frame, so nobody misses them.)
			if (AActor* Who = Person.bCalled ? Person.Near.Get() : nullptr; IsValid(Who) && !Town.LetGo(*Who)) { continue; }
			Person.bCalled = false; Person.Near.Reset(); Person.bLost = true; ++Cleared;
			continue;
		}
		if (Person.bStands || Person.bCalled || Now-Person.TurnedAt < 9. || Person.Ahead.Dot(To_) < .35*Off) { continue; }
		// All who are out together, by whoever leads them.
		FPerson& Lead = People.IsValidIndex(Person.Lead) ? People[Person.Lead] : Person;
		if (Now-Lead.TurnedAt < 9.) { continue; }
		Lead.bBack = !Lead.bBack; Lead.TurnedAt = Person.TurnedAt = Now; ++Turned;
	}
}

FVector FSpaceFarCrowd::Clear(const int32 Way, const FVector& At)
{
	const AActor* Of = Holder.Get();
	const UWorld* World = Of ? Of->GetWorld() : nullptr;
	if (!World || !Ways.IsValidIndex(Way)) { return At; }
	const FWay& Is = Ways[Way];
	const FVector Flat = FVector::VectorPlaneProject(Is.To-Is.From, Up), Dir = Flat.GetSafeNormal(), Right = FVector::CrossProduct(Up, Dir);
	const double Long = Flat.Size(), Gone = (At-Is.From).Dot(Dir), Off = (At-Is.From).Dot(Right), Half = .95*Is.Half;
	if (Long < 1. || Dir.IsNearlyZero()) { return At; }
	const int32 Lanes = FMath::Clamp(FMath::CeilToInt32(2.*Half/45.), 1, MostLanes), Mine = FMath::FloorToInt32(Gone/StripCm);
	const double Wide = 2.*Half/Lanes;
	if (Strips.Num() != Ways.Num()) { Strips.SetNum(Ways.Num()); }
	TArray<FStrip>& Along = Strips[Way];
	if (Along.IsEmpty()) { Along.SetNum(FMath::CeilToInt32(Long/StripCm)+1); }
	uint32 Shut = 0;
	for (int32 K = FMath::Max(0, Mine-2); K <= FMath::Min(Along.Num()-1, Mine+2); ++K)
	{
		FStrip& Strip = Along[K];
		if (!Strip.bKnown && Looks > 0)
		{
			--Looks; Strip.bKnown = true;
			const FCollisionQueryParams Query(SCENE_QUERY_STAT(FarCrowdFloor), false, Of);
			FCollisionResponseParams Scenery; Scenery.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore);
			const FVector Middle = FMath::Lerp(Is.From, Is.To, FMath::Clamp((K+.5)*StripCm/Long, 0., 1.));
			for (int32 L = 0; L < Lanes; ++L)
			{
				// (From above the head down to the knee: a kerb or a step is none of it.)
				const FVector Here = Middle+Right*(-Half+(L+.5)*Wide);
				if (World->SweepTestByChannel(Here+Up*165., Here+Up*52., FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(24.f), Query, Scenery)) { Strip.Shut |= 1u << L; }
			}
		}
		Shut |= Strip.Shut;
	}
	if (!Shut) { return At; }
	int32 Best = INDEX_NONE;
	double Least = 1.e9;
	for (int32 L = 0; L < Lanes; ++L)
	{
		if (const double Far = FMath::Abs(-Half+(L+.5)*Wide-Off); !(Shut & (1u << L)) && Far < Least) { Least = Far; Best = L; }
	}
	return Best == INDEX_NONE || Least <= .5*Wide ? At : At+Right*(-Half+(Best+.5)*Wide-Off);
}

void FSpaceFarCrowd::GiveWay(const int32 Index)
{
	FPerson& Person = People[Index];
	if (Person.bStands || Person.bCalled || Person.bLost) { return; }
	const FVector Right = FVector::CrossProduct(Up, Person.Ahead);
	double Next = 0., Nearest = 380.;
	bool bClose = false;
	for (int32 I = 0; I < People.Num(); ++I)
	{
		const FPerson& Other = People[I];
		// (Company sees to itself.)
		if (I == Index || Other.bLost || Other.Lead == Index || Person.Lead == I || (Person.Lead != INDEX_NONE && Other.Lead == Person.Lead)) { continue; }
		const FVector To_ = Other.At-Person.At;
		const double Along = To_.Dot(Person.Ahead), Off = To_.Dot(Right);
		if (Along < 0. || Along > Nearest || FMath::Abs(Off) > 66. || FMath::Abs(To_.Dot(Up)) > 150.) { continue; }
		const double Same = Other.bStands ? 0. : Other.Ahead.Dot(Person.Ahead);
		bClose |= Same > .7 && Along < 190.;
		// (Whoever goes the same way and no slower is never reached.)
		if (Same > .7 && Clips[Other.Clip].Speed*Other.Tall >= Clips[Person.Clip].Speed*Person.Tall*.98) { continue; }
		Nearest = Along;
		// To one's own right of somebody who comes the other way, else to whichever side is nearer.
		Next = Same < -.5 && FMath::Abs(Off) < 30. ? Off+72. : Off > 0. ? Off-72. : Off+72.;
	}
	Person.Slow = FMath::Clamp(Person.Slow+(bClose ? -.05 : .03), .86, 1.);
	Person.Give = FMath::Clamp(Next != 0. ? Person.Give+.5*Next : Person.Give*.90, -170., 170.);
}

void FSpaceFarCrowd::Step(FPerson& Person, const double Seconds)
{
	const auto Along = [&](const FVector& Start, const FVector& End) { return FVector::VectorPlaneProject(End-Start, Up).GetSafeNormal(); };
	const auto Walk = [&](const FVector& Goal, const FVector& Dir, const double Quick)
	{
		const FVector Want = FVector::VectorPlaneProject(Goal-Person.At, Up).GetSafeNormal(UE_SMALL_NUMBER, Dir);
		const double Off = FMath::Atan2(FVector::CrossProduct(Person.Ahead, Want).Dot(Up), Person.Ahead.Dot(Want)), Most = FMath::DegreesToRadians(95.)*Seconds;
		Person.Ahead = FVector::VectorPlaneProject(Person.Ahead.RotateAngleAxisRad(FMath::Clamp(Off*FMath::Min(1., 4.*Seconds), -Most, Most), Up), Up).GetSafeNormal(UE_SMALL_NUMBER, Dir);
		Person.At += Person.Ahead*(Clips[Person.Clip].Speed*Person.Tall*Quick*Seconds);
	};
	if (People.IsValidIndex(Person.Lead))
	{
		const FPerson& Lead = People[Person.Lead];
		if (!Lead.bLost && !Lead.bStands && FVector::DistSquared(Lead.At, Person.At) < 900.*900.)
		{
			// With whoever they are out with: at their place beside them, a little quicker or slower as that needs.
			Person.Way = Lead.Way; Person.bBack = Lead.bBack; Person.Side = Lead.Side;
			const FVector Right = FVector::CrossProduct(Up, Lead.Ahead), Place = Lead.At+Right*(Person.Beside.X+.5*Person.Give)-Lead.Ahead*Person.Beside.Y;
			Walk(Clear(Lead.Way, Place+Lead.Ahead*190.), Lead.Ahead, 1.+FMath::Clamp((Place-Person.At).Dot(Lead.Ahead)/260., -.12, .12));
			Person.At += Up*((Lead.At-Person.At).Dot(Up)*FMath::Min(1., 5.*Seconds));
			return;
		}
		Person.Lead = INDEX_NONE;
	}
	FEnd Mine{Person.Way, Person.bBack};
	FVector Start = From(Mine), End = To(Mine), Dir = Along(Start, End);
	double Gone = (Person.At-Start).Dot(Dir), Long = (End-Start).Dot(Dir);
	if (Gone > Long-60.)
	{
		// On along any of them, neither straight back nor into a dead end if it can be helped; where nothing goes on, they turn round.
		const TArray<FEnd>& Next = On[2*Mine.Way+Mine.bBack];
		if (Next.IsEmpty()) { Mine.bBack = !Mine.bBack; }
		for (int32 Try = 0; Try < 4 && !Next.IsEmpty(); ++Try)
		{
			Mine = Next[Chance.RandHelper(Next.Num())];
			if (!On[2*Mine.Way+Mine.bBack].IsEmpty() && Along(From(Mine), To(Mine)).Dot(Dir) > -.7) { break; }
		}
		Person.Way = Mine.Way; Person.bBack = Mine.bBack;
		Start = From(Mine); End = To(Mine); Dir = Along(Start, End);
		Gone = (Person.At-Start).Dot(Dir); Long = (End-Start).Dot(Dir);
	}
	const double Half = Ways[Person.Way].Half;
	Walk(Clear(Person.Way, Start+Dir*(FMath::Max(Gone, 0.)+170.)+FVector::CrossProduct(Up, Dir)*FMath::Clamp(Person.Side*Half+Person.Give, -.95*Half, .95*Half)), Dir, Person.Slow);
	// On the pavement, whose height the way itself knows.
	const double High = (FMath::Lerp(Start, End, FMath::Clamp(Gone/FMath::Max(1., Long), 0., 1.))-Person.At).Dot(Up);
	Person.At += Up*(High*FMath::Min(1., 5.*Seconds));
}

void FSpaceFarCrowd::Read(const FClip& Clip, const double At, TArray<FTransform>& Out) const
{
	USkinnedAsset* Mesh = Figures[0].Body.IsValid() ? Figures[0].Body->GetSkinnedAsset() : nullptr; // (hers is the first build)
	if (!Mesh) { Out.Reset(); return; }
	// As the engine's own baker reads them (AnimSequenceTransformProviderCompiler.cpp).
	const int32 Bones = Mesh->GetRefSkeleton().GetRawBoneNum();
	TArray<FBoneIndexType> All;
	for (int32 I = 0; I < Bones; ++I) { All.Add(static_cast<FBoneIndexType>(I)); }
	FMemMark Mark(FMemStack::Get());
	const FBoneContainer Holds(All, UE::Anim::FCurveFilterSettings(), *Mesh);
	FCompactPose Pose;
	Pose.SetBoneContainer(&Holds);
	FBlendedCurve Curve;
	Curve.InitFrom(Holds);
	UE::Anim::FStackAttributeContainer Attributes;
	FAnimationPoseData Data(Pose, Curve, Attributes);
	Clip.Loop->GetAnimationPose(Data, FAnimExtractContext(At, false, {}, true));
	// (Their heads as high as near by, or they come up with a jerk when somebody gets their full body.)
	static const bool bPriorNape = FParse::Param(FCommandLine::Get(), TEXT("PriorFarNape"));
	if (!bPriorNape) { SpaceWalks::Lift(Pose, Clip.Loop.Get()); }
	Out.SetNumUninitialized(Bones);
	for (int32 I = 0; I < Bones; ++I)
	{
		const FCompactPoseBoneIndex Index = Holds.MakeCompactPoseIndex(FMeshPoseBoneIndex(I));
		Out[I] = Index != INDEX_NONE ? Pose[Index] : Mesh->GetRefSkeleton().GetRawRefBonePose()[I];
	}
}

int32 FSpaceFarCrowd::BuildOf(const USkinnedAsset& Mesh)
{
	const FReferenceSkeleton& Frame = Mesh.GetRefSkeleton();
	TArray<FTransform> Whole = Frame.GetRawRefBonePose();
	TArray<FVector> Joints;
	for (int32 B = 0; B < Whole.Num(); ++B)
	{
		if (const int32 Parent = Frame.GetRawParentIndex(B); Parent != INDEX_NONE) { Whole[B] = Whole[B]*Whole[Parent]; }
		Joints.Add(Whole[B].GetTranslation());
	}
	constexpr double Close = 6.;
	const int32 Found = Builds.IndexOfByPredicate([&](const FBuild& Each)
	{
		for (int32 B = 0; B < Joints.Num(); ++B) { if (FVector::DistSquared(Joints[B], Each.Joints[B]) > Close*Close) { return false; } }
		return true;
	});
	if (Found != INDEX_NONE) { return Found; }
	FBuild& New = Builds.AddDefaulted_GetRef();
	New.Model = &Mesh; New.Joints = MoveTemp(Joints);
	New.Used.Init(false, Clips.Num()*Phases); New.Moved.SetNum(Clips.Num()*Phases);
	return Builds.Num()-1;
}

void FSpaceFarCrowd::Pose()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceFarCrowdPose);
	const USkinnedAsset* First = Builds.IsEmpty() ? nullptr : Builds[0].Model.Get();
	if (!First) { return; }
	const TArray<FTransform>& FirstRest = First->GetRefSkeleton().GetRawRefBonePose();
	Locals.SetNum(Clips.Num()*Phases);
	for (int32 I = 0; I < Locals.Num(); ++I)
	{
		if (!Builds.ContainsByPredicate([I](const FBuild& Each) { return Each.Used[I]; })) { continue; }
		const FClip& Clip = Clips[I/Phases];
		Read(Clip, FMath::Fmod(Now+Clip.Length*(I%Phases)/Phases, Clip.Length), Locals[I]);
	}
	// Where they are in their step.
	Split.SetNumZeroed(Locals.Num()); SplitWas = Split;
	const FReferenceSkeleton& Names = First->GetRefSkeleton();
	const int32 Feet[2] = {Names.FindRawBoneIndex(TEXT("foot_l")), Names.FindRawBoneIndex(TEXT("foot_r"))};
	for (int32 I = 0; I < Locals.Num() && Feet[0] != INDEX_NONE && Feet[1] != INDEX_NONE; ++I)
	{
		if (Locals[I].Num() != FirstRest.Num()) { continue; }
		double Ahead[2] = {};
		for (int32 Side = 0; Side < 2; ++Side)
		{
			FTransform At = FTransform::Identity;
			for (int32 B = Feet[Side]; B != INDEX_NONE; B = Names.GetRawParentIndex(B)) { At = At*(Names.GetRawParentIndex(B) == INDEX_NONE ? FirstRest[B] : FTransform(Locals[I][B].GetRotation(), FirstRest[B].GetTranslation())); }
			Ahead[Side] = At.GetTranslation().Y;
		}
		Split[I] = Ahead[0]-Ahead[1];
	}
	ParallelFor(Builds.Num(), [&](const int32 Index)
	{
		FBuild& Build = Builds[Index];
		const USkinnedAsset* Mesh = Build.Model.Get();
		if (!Mesh) { return; }
		const FReferenceSkeleton& Frame = Mesh->GetRefSkeleton();
		const TArray<FTransform>& Rest = Frame.GetRawRefBonePose();
		const TArray<FMatrix44f>& Back = Mesh->GetRefBasesInvMatrix();
		TArray<FTransform> Whole;
		Whole.SetNumUninitialized(Rest.Num());
		for (int32 T = 0; T < Build.Moved.Num(); ++T)
		{
			if (!Build.Used[T] || Locals[T].Num() != Rest.Num() || Back.Num() != Rest.Num()) { continue; }
			Build.Moved[T].SetNumUninitialized(Back.Num());
			for (int32 B = 0; B < Rest.Num(); ++B)
			{
				const int32 Parent = Frame.GetRawParentIndex(B);
				if (Parent == INDEX_NONE) { Whole[B] = Rest[B]; }
				else
				{
					// Turns are everybody's, lengths are those of the build. The hips sway and bob by its height.
					FTransform Local(Locals[T][B].GetRotation(), Rest[B].GetTranslation(), Rest[B].GetScale3D());
					if (Frame.GetRawParentIndex(Parent) == INDEX_NONE)
					{
						Local.SetTranslation(Locals[T][B].GetTranslation()*(Rest[B].GetTranslation().Size()/FMath::Max(1., FirstRest[B].GetTranslation().Size())));
					}
					Whole[B] = Local*Whole[Parent];
				}
				StoreCompressedBoneTransform(Build.Moved[T][B], Back[B]*FMatrix44f(Whole[B].ToMatrixWithScale()));
			}
		}
	});
	for (FFigure& Figure : Figures)
	{
		UAnimRuntimeTransformProviderData* Poses = Figure.Poses.Get();
		if (!Poses) { continue; }
		const FBuild& Build = Builds[Figure.Build];
		for (int32 T = 0; T < Figure.Tracks.Num(); ++T)
		{
			if (Figure.Tracks[T] == INDEX_NONE || Build.Moved[T].IsEmpty()) { continue; }
			const FAnimRuntimeTrackAllocation Into = Poses->UpdateTrack(Figure.Tracks[T], EPreviousBoneTransformUpdateMode::None);
			if (Into.Current && Into.Current->Num() == Build.Moved[T].Num()) { FMemory::Memcpy(Into.Current->GetTransforms().GetData(), Build.Moved[T].GetData(), Build.Moved[T].NumBytes()); }
		}
	}
}

void FSpaceFarCrowd::Tick(const double Seconds)
{
	if (People.IsEmpty() || Seconds <= 0.) { return; }
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceFarCrowdTick);
	const double Since = FPlatformTime::Seconds();
	Now += Seconds;
	Pose();
	if (Openly() && Eye.IsSet() && !EyeWas.IsSet()) { bCut = true; } // (nobody has seen anything yet)
	if (Eye.IsSet())
	{
		const FVector Goes_ = EyeWas.IsSet() && !bCut ? (Eye.GetValue()-EyeWas.GetValue())/Seconds : FVector::ZeroVector;
		EyeGoes = bCut ? FVector::ZeroVector : FMath::Lerp(EyeGoes, Goes_, FMath::Min(1., 6.*Seconds));
		EyeWas = Eye;
	}
	static const double Least = [] { double M = 0.; FParse::Value(FCommandLine::Get(), TEXT("FarCrowdFrom="), M); return 100.*FMath::Max(0., M); }();
	KeepOff(Seconds);
	Looks = 4;
	for (int32 I = Ticks%6; I < People.Num(); I += 6) { GiveWay(I); }
	for (FPerson& Person : People)
	{
		const bool bHeld = Eye.IsSet() && Town.Call && Swap(Person, Seconds);
		// (Not to and fro over the line: two metres further off to come back.)
		const bool bShown = !Person.bLent && !Person.bLost && (!Eye.IsSet() || Least <= 0. || FVector::DistSquared(Person.At, Eye.GetValue()) > FMath::Square(Least+(Person.bShown ? 0. : 200.)));
		const bool bJumps = bShown != Person.bShown;
		Person.bShown = bShown;
		if (!Person.bStands && !bHeld) { Step(Person, Seconds); }
		const FTransform Is = Stand(Person);
		if (Is.Equals(Person.Was, 0.) && !bJumps && Person.bSettled) { continue; }
		// (Once more after somebody has stopped, or the picture smears them for ever.)
		Person.bSettled = Is.Equals(Person.Was, 0.);
		if (UInstancedSkinnedMeshComponent* Body = Figures[Person.Figure].Body.Get()) { Body->SetInstanceTransforms(FPrimitiveInstanceId{Person.Id}, Is, bJumps ? Is : Person.Was, true); }
		Person.Was = Is;
	}
	for (const FFigure& Figure : Figures) { if (UInstancedSkinnedMeshComponent* Body = Figure.Body.Get()) { Body->MarkRenderInstancesDirty(); } }
	Spent += FPlatformTime::Seconds()-Since; ++Ticks;
	if (Now-SaidAt > 10.)
	{
		UE_LOG(LogTemp, Display, TEXT("[far crowd] %d people: %.3f ms a frame on the game's thread"), People.Num(), 1000.*Spent/Ticks);
		UE_LOG(LogTemp, Display, TEXT("[far swap] %d have become people near by, %.1f cm from their place on the average, %.1f at most, %d of them out of step; %d are figures again; %d times it could not be done and they stayed a figure; near now %d"), Over, OverCm/FMath::Max(1, Over), Kmost, Odd, Back, Kept,
			Algo::CountIf(People, [](const FPerson& Each) { return Each.bLent; }));
		const int32 Plain = !Eye.IsSet() ? 0 : Algo::CountIf(People, [this](const FPerson& Each) { return !Each.bLent && !Each.bLost && FVector::DistSquared(Each.At, Eye.GetValue()) < 1500.*1500.; });
		UE_LOG(LogTemp, Display, TEXT("[far close] %d turned back before they came close, %d taken out of a place one had only just come to; %d changed over in a hurry; %d figures nearer than 15 m now; %.1f s of a person to be seen as a figure nearer than 15 m, the nearest %.1f m"), Turned, Cleared, Hurried, Plain, PlainFor, Nearest < 1.e6 ? .01*Nearest : -1.);
		SaidAt = Now; Spent = 0.; Ticks = 0;
	}
}
