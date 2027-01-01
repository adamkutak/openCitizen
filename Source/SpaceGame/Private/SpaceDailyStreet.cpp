#include "SpaceDailyStreet.h"
#include "SpaceBodyBeside.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "SpaceBodySteps.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SpaceCarryLife.h"
#include "SpaceDailyLife.h"
#include "SpaceQuarterPatrons.h"
#include "SpaceQuarterWalks.h"
#include "SpaceSite.h"
#include "SpaceTownsfolk.h"
#include "SpaceStreetcar.h"

/** What people say to one another in passing (SpaceNpcLife.cpp). */
const TCHAR* SpacePassingWords(int32 Topic, int32 Line);

namespace
{
	constexpr double Apart = 104.; // from one to the other, talking
	constexpr double MeetCm = 330.;
}

TArray<TSharedPtr<FSpaceDailyStreet::FGroup>>& FSpaceDailyStreet::Groups() { static TArray<TSharedPtr<FGroup>> All; return All; }

/** Free to stop: on their way somewhere, on foot, and nobody waiting for them. */
bool FSpaceDailyStreet::May(const ASpaceNpc& Who)
{
	// (Nobody stops for half a minute's talk with a crate in their arms.)
	static const bool bPriorPorters = FParse::Param(FCommandLine::Get(), TEXT("PriorPorters"));
	if (!bPriorPorters && Who.Daily && Who.Daily->Errand && Who.Daily->Errand->Weighs()) { return false; }
	return Who.Daily && !Who.bThere && !Who.bHasSmartClaim && !Who.bFighter && !Who.bGunShown && !Who.bCrew && !Who.bDismissed && !Who.Berth && !Who.bStreetcarDriver && Who.Sitting < .02 && Who.Crouch < .02
		&& Who.Mood == ASpaceNpc::EMood::Calm && !Who.IsOutOfIt() && !Who.InFocus() && !Who.InStreetTalk() && !Who.OnNeighbourWalk() && !Who.ChatWith.IsValid() && Who.Pause <= 0.
		&& (Who.Errand == ASpaceNpc::EErrand::Browse || Who.Errand == ASpaceNpc::EErrand::Stroll) && !Who.Way.IsEmpty() && Who.HasAppearance() && !Who.Daily->OnDuty() && !Who.Daily->Company();
}

/** Close enough to the board to take something up from it. -PriorGoodsReach. */
static bool Reaches()
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorGoodsReach"));
	return !bPrior;
}

/** Whoever finds a stall taken waits behind and steps up. (-GoodsWait, until a film has shown it better.) */
static bool Waits() { static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("GoodsWait")); return bOn; }

bool FSpaceDailyStreet::Clear(const ASpaceNpc& Who, const FVector& From, const FVector& To)
{
	const FVector Up = Who.Up;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(StreetCompany), false, &Who);
	return !Who.GetWorld()->SweepTestByChannel(From+Up*96., To+Up*96., FQuat::FindBetweenNormals(FVector::UpVector, Up), ECC_Visibility, FCollisionShape::MakeCapsule(22.f, 62.f), Query);
}

bool FSpaceDailyStreet::Leans(ASpaceNpc& Who, const double Dt)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorWaitLean"));
	if (bPrior || !Who.Daily || !Who.Site || !Who.bThere) { return false; }
	if (Groups().ContainsByPredicate([&](const TSharedPtr<FGroup>& G) { return G->Kind == EKind::Rest && G->Members.ContainsByPredicate([&](const FMember& M) { return M.Who == &Who && !M.bGone; }); })) { return true; }
	FSpaceDailyLife& Life = *Who.Daily;
	if (Who.bHasSmartClaim || Who.bFighter || Who.bGunShown || Who.bCrew || Who.Berth || Who.bStreetcarDriver || Who.VisitPost != INDEX_NONE || Who.Mood != ASpaceNpc::EMood::Calm || Who.IsOutOfIt() || Who.InFocus() || Who.InStreetTalk()
		|| Who.OnNeighbourWalk() || Who.ChatWith.IsValid() || Who.Sitting > .02 || Who.Crouch > .02 || !Who.HasAppearance() || Life.Company() || Life.OnDuty() || Life.Errand || Who.GetWorld()->GetTimeSeconds() < Life.InLineTill
		|| (Who.Errand != ASpaceNpc::EErrand::Stroll && Who.Errand != ASpaceNpc::EErrand::None) || Who.ErrandFor < 8.) { return false; }
	if ((Life.StreetWait -= Dt) > 0. || FSpaceDailyLife::SeenCm(Who) > 4500.) { return false; }
	Life.StreetWait = 6.+8.*Life.Chance();
	return Life.Chance() < .4 && Seek(Who);
}

bool FSpaceDailyStreet::Together(const ASpaceNpc& A, const ASpaceNpc& B)
{
	if (!A.Daily || !B.Daily || !A.Daily->Company() || !B.Daily->Company()) { return false; }
	return Groups().ContainsByPredicate([&](const TSharedPtr<FGroup>& G)
	{
		return G->Members.ContainsByPredicate([&](const FMember& M) { return M.Who == &A && !M.bGone; }) && G->Members.ContainsByPredicate([&](const FMember& M) { return M.Who == &B && !M.bGone; });
	});
}

uint32 FSpaceDailyStreet::TalkOf(const ASpaceNpc& Who)
{
	for (const TSharedPtr<FGroup>& G : Groups())
	{
		if (G && G->Kind == EKind::Talk && G->Members.ContainsByPredicate([&](const FMember& M) { return M.Who == &Who && !M.bGone; })) { return PointerHash(G.Get())|1u; }
	}
	const AActor* With = Who.ChatWith.Get();
	return With ? FMath::Min(Who.GetUniqueID(), With->GetUniqueID()) : 0u;
}

bool FSpaceDailyStreet::Leads(const ASpaceNpc& Who)
{
	return Groups().ContainsByPredicate([&](const TSharedPtr<FGroup>& G) { return G && G->Kind == EKind::Walk && !G->Members.IsEmpty() && G->Members[0].Who == &Who && !G->Members[0].bGone; });
}

void FSpaceDailyStreet::LetGo(FGroup& Group, FMember& Member)
{
	Member.bGone = true;
	ASpaceNpc* Who = Member.Who.Get();
	if (!Who) { return; }
	// (Only a companion of this group's making: a word they have fallen into since is their own.)
	for (const FMember& Other : Group.Members) { if (Other.Who.IsValid() && Who->ChatWith == Other.Who) { Who->ChatWith = nullptr; } }
	if (Who->Daily) { Who->Daily->Join(false, false, false); }
	if (Group.Kind == EKind::Rest)
	{
		if (Who->Daily) { Who->Daily->RestAt(FSpaceDailyLife::EWhere::None, {}, 0.); Who->Daily->bFriend = false; }
		if (ASpaceNpc* Friend = Group.Friend.Get())
		{
			if (Who->bBentToWork) { Who->bBentToWork = false; }
			if (Friend->ChatWith == Who) { Friend->ChatWith = nullptr; }
			if (Friend->Daily) { Friend->Daily->Join(false, false, false); }
		}
	}
}

void FSpaceDailyStreet::Part(FGroup& Group)
{
	for (FMember& Member : Group.Members) { if (!Member.bGone) { LetGo(Group, Member); } }
}

bool FSpaceDailyStreet::StepOver(ASpaceNpc& Who, const FVector& To)
{
	for (const TSharedPtr<FGroup>& Group : Groups())
	{
		if (!Group || !Group->Base.IsValid() || Group->Kind == EKind::Walk) { continue; }
		FMember* Me = Group->Members.FindByPredicate([&](const FMember& M) { return M.Who == &Who && !M.bGone; });
		if (!Me) { continue; }
		FVector Floor;
		if (!Me->bThere || !Clear(Who, Who.FloorAt, To) || !Who.FloorUnder(To, Floor) || FMath::Abs((Floor-To).Dot(Who.Up)) > 22.) { return false; }
		Me->Spot = Group->Base->GetComponentTransform().InverseTransformPosition(Floor); Me->bThere = false; Me->Stuck = 0.;
		Group->Drawn = 1.6;
		return true;
	}
	return false;
}

void FSpaceDailyStreet::DrawUp(FGroup& Group)
{
	// (One of three had stepped aside for the player and stood between the other two: with their back to a friend who talked to it for eight seconds.)
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorRing"));
	if (bPrior || !Group.Base.IsValid()) { return; }
	TArray<FMember*, TInlineAllocator<3>> Here;
	for (FMember& Each : Group.Members) { if (!Each.bGone && Each.Who.IsValid()) { Here.Add(&Each); } }
	if (Here.Num() < 2 || Here.Num() > 3) { return; }
	const ASpaceNpc& First = *Here[0]->Who;
	const FVector Up = First.Up, X = FVector::VectorPlaneProject(First.Facing, Up).GetSafeNormal(UE_SMALL_NUMBER, First.Facing), Y = Up^X;
	double At[3][2] = {}, To[3][2] = {};
	for (int32 I = 0; I < Here.Num(); ++I) { const FVector Gap = Here[I]->Who->FloorAt-First.FloorAt; At[I][0] = Gap.Dot(X); At[I][1] = Gap.Dot(Y); }
	if (!SpacePassBy::Ring(At, Here.Num(), Apart, To)) { return; }
	const FTransform Ground = Group.Base->GetComponentTransform();
	const APlayerController* PC = First.GetWorld()->GetFirstPlayerController();
	const APawn* Player = PC ? PC->GetPawn() : nullptr;
	FVector Spots[3];
	for (int32 I = 0; I < Here.Num(); ++I)
	{
		const ASpaceNpc& Who = *Here[I]->Who;
		const FVector Goal = First.FloorAt+X*To[I][0]+Y*To[I][1]+Up*(Who.FloorAt-First.FloorAt).Dot(Up);
		// (No room for it, or somebody there: they stay as they are and see again in a while.)
		if (!Who.FloorUnder(Goal, Spots[I]) || FMath::Abs((Spots[I]-Goal).Dot(Up)) > 18. || (Player && FVector::DistSquared(Player->GetActorLocation()-Up*90., Goal) < 140.*140.)) { return; }
		FCollisionQueryParams Query(SCENE_QUERY_STAT(StreetRing), false);
		for (const FMember* Each : Here) { Query.AddIgnoredActor(Each->Who.Get()); }
		if (First.GetWorld()->SweepTestByChannel(Who.FloorAt+Up*96., Spots[I]+Up*96., FQuat::FindBetweenNormals(FVector::UpVector, Up), ECC_Visibility, FCollisionShape::MakeCapsule(22.f, 62.f), Query)) { return; }
		for (const AActor* Actor : First.Site->Folk())
		{
			const ASpaceNpc* Else = Cast<ASpaceNpc>(Actor);
			if (IsValid(Else) && !Else->IsAway() && FVector::DistSquared(Else->FloorAt, Spots[I]) < 78.*78. && !Here.ContainsByPredicate([&](const FMember* M) { return M->Who == Else; })) { return; }
		}
	}
	for (int32 I = 0; I < Here.Num(); ++I)
	{
		if (FVector::DistSquared(Here[I]->Who->FloorAt, Spots[I]) < 12.*12.) { continue; }
		Here[I]->Spot = Ground.InverseTransformPosition(Spots[I]); Here[I]->bThere = false; Here[I]->Stuck = 0.;
	}
	Group.Drawn = 6.;
	UE_LOG(LogTemp, Display, TEXT("[ring] %s and %d with them draw up again"), *First.GetName(), Here.Num()-1);
}

/** Two make room for one more. */
bool FSpaceDailyStreet::Third(FGroup& Two, ASpaceNpc& Who)
{
	if (!Two.Base.IsValid() || Two.Members.Num() != 2) { return false; }
	FSpaceDailyLife& Life = *Who.Daily;
	const FTransform Ground = Two.Base->GetComponentTransform();
	const FVector Up = Who.Up;
	const auto Local = [&](const FVector& At) { return Ground.InverseTransformPosition(At); };
	const FVector A = Ground.TransformPosition(Two.Members[0].Spot), B = Ground.TransformPosition(Two.Members[1].Spot), Middle = .5*(A+B);
	FVector Out = (Up^(B-A)).GetSafeNormal();
	if (Out.Dot(Who.FloorAt-Middle) < 0.) { Out = -Out; }
	const FVector Spot = Middle+Out*(.86*Apart);
	if (!Clear(Who, Who.FloorAt, Spot)) { return false; }
	FMember& New = Two.Members.AddDefaulted_GetRef();
	New.Who = &Who; New.Spot = Local(Spot); New.Leave = 2.4*Life.Chance();
	Two.Left += 4.+6.*Life.Chance();
	Life.Join(true, false, false);
	// The two open up for whoever comes: each a small step back and outwards, and one of the three will go before the others.
	static const bool bPriorOpen = FParse::Param(FCommandLine::Get(), TEXT("PriorOpen"));
	if (!bPriorOpen)
	{
		const FVector Along = (B-A).GetSafeNormal();
		for (int32 I = 0; I < 2; ++I)
		{
			ASpaceNpc* One = Two.Members[I].Who.Get();
			const FVector To = (I ? B : A)-Out*9.+Along*(I ? 9. : -9.);
			if (One && Clear(*One, One->FloorAt, To)) { Two.Members[I].Spot = Local(To); Two.Members[I].bThere = false; Two.Members[I].Stuck = 0.; }
		}
		if (Life.Chance() < .6) { Two.Early = 3.+.4*Two.Left*Life.Chance(); }
	}
	return true;
}

bool FSpaceDailyStreet::Gather(ASpaceNpc& A, ASpaceNpc& B, const double Seconds, const int32 Topic, const bool bOnTogether)
{
	USceneComponent* Base = A.Site ? A.Site->GetRootComponent() : nullptr;
	if (!Base || !A.Daily || !B.Daily) { return false; }
	TSharedPtr<FGroup> Group = MakeShared<FGroup>();
	Group->Base = Base; Group->Left = Seconds; Group->Topic = Topic; Group->bTogether = bOnTogether;
	for (ASpaceNpc* Each : {&A, &B})
	{
		FMember& Member = Group->Members.AddDefaulted_GetRef();
		Member.Who = Each; Member.Spot = Base->GetComponentTransform().InverseTransformPosition(Each->FloorAt); Member.bThere = true;
		Each->Daily->Join(true, false, false);
	}
	A.ChatWith = &B; B.ChatWith = &A;
	Groups().Add(Group);
	return true;
}

bool FSpaceDailyStreet::SideBySide(ASpaceNpc& A, ASpaceNpc& B, const double Seconds)
{
	USceneComponent* Base = A.Site ? A.Site->GetRootComponent() : nullptr;
	if (!Base || !A.Daily || !B.Daily) { return false; }
	TSharedPtr<FGroup> Group = MakeShared<FGroup>();
	Group->Kind = EKind::Walk; Group->Base = Base; Group->Left = Seconds;
	Group->Side = (B.FloorAt-A.FloorAt).Dot(A.Up^A.Facing) > 0. ? 78. : -78.;
	for (ASpaceNpc* Each : {&A, &B})
	{
		FMember& Member = Group->Members.AddDefaulted_GetRef();
		Member.Who = Each; Member.bThere = true;
		Each->Daily->Join(true, false, false);
	}
	Groups().Add(Group);
	return true;
}

bool FSpaceDailyStreet::AThird(ASpaceNpc& Lead, ASpaceNpc& Who)
{
	const TSharedPtr<FGroup>* Walk = Groups().FindByPredicate([&](const TSharedPtr<FGroup>& G) { return G->Kind == EKind::Walk && G->Members.Num() == 2 && G->Members[0].Who == &Lead && !G->Members[0].bGone; });
	if (!Walk || !Who.Daily) { return false; }
	FMember& Member = (*Walk)->Members.AddDefaulted_GetRef();
	Member.Who = &Who; Member.bThere = true;
	Who.Daily->Join(true, false, false);
	return true;
}

bool FSpaceDailyStreet::JoinIn(ASpaceNpc& Who, const ASpaceNpc& With, const double Stays)
{
	const TSharedPtr<FGroup>* Talk = Groups().FindByPredicate([&](const TSharedPtr<FGroup>& G) { return G->Kind == EKind::Talk && G->Members.ContainsByPredicate([&](const FMember& M) { return M.Who == &With; }); });
	if (!Talk || !Who.Daily || !Third(**Talk, Who)) { return false; }
	(*Talk)->Early = 4.6; (*Talk)->Left = Stays+4.6;
	return true;
}

void FSpaceDailyStreet::Form(ASpaceNpc& Who)
{
	FSpaceDailyLife& Life = *Who.Daily;
	ASpaceSite* Site = Who.Site;
	USceneComponent* Base = Site ? Site->GetRootComponent() : nullptr;
	const auto Nodding = [](const ASpaceNpc& Each)
	{
		FSpaceSocialMicroEncounterView View;
		return FSpaceCivilianMicroBehaviorDirector::GetGlobalDirector().QueryMicroEncounterForNpc(Each.SmartClaimantId, View);
	};
	if (!Base || Nodding(Who) || (Site->Streetcars() && !Site->Streetcars()->ClearToPause(Who.FloorAt))) { return; }
	const FTransform Ground = Base->GetComponentTransform();
	const FVector Up = Who.Up;
	const auto Local = [&](const FVector& At) { return Ground.InverseTransformPosition(At); };

	// Somebody coming the other way, or crossing: a word. Not with everybody, and not again for a while.
	const bool bStrolls = FSpaceTownsfolk::Strolls(), bEnough = bStrolls && FSpaceTownsfolk::TalkShare > .26;
	ASpaceNpc* Other = nullptr;
	double Nearest = MeetCm*MeetCm;
	for (AActor* Actor : Site->Folk())
	{
		ASpaceNpc* Each = Cast<ASpaceNpc>(Actor);
		if (!Each || Each == &Who || FMath::Abs((Each->FloorAt-Who.FloorAt).Dot(Up)) > 14.) { continue; }
		const double Gap = FVector::DistSquared(Each->FloorAt, Who.FloorAt);
		if (Gap >= Nearest) { continue; }
		// Three make a company; a fourth walks on.
		const TSharedPtr<FGroup>* Talk = Groups().FindByPredicate([&](const TSharedPtr<FGroup>& G)
			{ return G->Kind == EKind::Talk && G->Members.Num() == 2 && G->Left > 8. && G->Members.ContainsByPredicate([&](const FMember& M) { return M.Who == Each && M.bThere; }); });
		if (Talk && Life.Chance() < .12 && !bEnough)
		{
			Third(**Talk, Who);
			return;
		}
		if (!May(*Each) || Nodding(*Each)) { continue; }
		Nearest = Gap; Other = Each;
	}
	// Once for each meeting, not once a second for as long as they are near.
	const bool bWord = Other && !bEnough && Life.Chance() < .17;
	if (Other && !bWord && !bEnough) { Life.StreetWait = 5.+5.*Life.Chance(); return; }
	if (!bWord) { Other = nullptr; }
	if (Other && (!Site->Streetcars() || Site->Streetcars()->ClearToPause(Other->FloorAt)))
	{
		const FVector Middle = .5*(Who.FloorAt+Other->FloorAt);
		FVector Way = FVector::VectorPlaneProject(Other->FloorAt-Who.FloorAt, Up).GetSafeNormal(UE_SMALL_NUMBER, Who.Facing);
		const FVector Mine = Middle-Way*(.5*Apart), Theirs = Middle+Way*(.5*Apart);
		if (Clear(Who, Who.FloorAt, Mine) && Clear(*Other, Other->FloorAt, Theirs))
		{
			TSharedPtr<FGroup> Group = MakeShared<FGroup>();
			Group->Base = Base;
			Group->Left = 12.+20.*Life.Chance();
			Group->Topic = static_cast<int32>(Life.Chance()*97.);
			Group->Speaker = Life.Chance() < .5;
			// Going the same way, or persuaded to: they walk on together.
			const bool bSame = Who.StreetVelocity.GetSafeNormal().Dot(Other->StreetVelocity.GetSafeNormal()) > .5;
			Group->bTogether = Life.Chance() < (bSame ? .85 : .28);
			for (ASpaceNpc* Each : {&Who, Other})
			{
				FMember& Member = Group->Members.AddDefaulted_GetRef();
				Member.Who = Each; Member.Spot = Local(Each == &Who ? Mine : Theirs); Member.Leave = .2+1.5*Life.Chance();
				Each->Daily->Join(true, false, false);
			}
			Who.ChatWith = Other; Other->ChatWith = &Who;
			Groups().Add(Group);
			return;
		}
	}

	// Or they have had enough of standing.
	if (Life.Chance() < .05 && Seek(Who)) { return; }

	// Goods: up to them, or a step behind whoever is there already. As many as a market has, no more.
	if (FSpaceTownsfolk::Goods() && bStrolls && FSpaceTownsfolk::LookShare < .12 && Life.Chance() < (Reaches() ? .7 : .36))
	{
		FVector Spot, At;
		bool bReach = false;
		FVector Next = FVector::ZeroVector;
		if (Goods(Who, false, Spot, At, &bReach, Waits() ? &Next : nullptr))
		{
			TSharedPtr<FGroup> Group = MakeShared<FGroup>();
			Group->Kind = EKind::Shop; Group->Base = Base; Group->Focus = Local(At);
			Group->Left = 14.+16.*Life.Chance(); Group->Turn = 3.+4.*Life.Chance();
			FMember& Member = Group->Members.AddDefaulted_GetRef();
			Member.Who = &Who; Member.Spot = Local(Spot);
			Life.Join(true, false, true);
			Life.bPicks = bReach && Next.IsZero();
			if (!Next.IsZero()) { Group->Next = Local(Next); Group->bNextReach = bReach; }
			Groups().Add(Group);
			return;
		}
	}

	// Or something in a window. (Where the plan says there is a shop; the old markets have stops of their own.)
	const double Stops = Life.Chance();
	if (!Site->PassageWalks() || Stops > (bStrolls ? .42 : .12)) { return; }
	const FVector AtM = Site->SiteMetersFromLocalCm(Site->GetActorTransform().InverseTransformPositionNoScale(Who.FloorAt), true);
	TArray<int32> Near;
	const FSpaceStallPlaces* Known = Site->Patrons() ? Site->Patrons()->Places() : nullptr;
	if (!Known) { return; }
	Known->Nearby(AtM, 4.2, Near);
	for (const int32 Index : Near)
	{
		const auto& Place = Known->Places()[Index];
		if (Place.Kind == TEXT("repair")) { continue; }
		const auto* Slot = Place.Slots.FindByPredicate([&](const auto& Each) { return Each.Use == FSpaceQuarterActivity::EUse::Customer || Each.Use == FSpaceQuarterActivity::EUse::Stand; });
		if (!Slot || FMath::Abs(Slot->Point.Z-AtM.Z) > .3) { continue; }
		const FVector Goods = Site->ToWorld(Slot->Point+Slot->Facing*.7);
		const FVector To = FVector::VectorPlaneProject(Goods-Who.FloorAt, Up);
		if (Stops > .12)
		{
			// Most only go slower past it with their eyes on it, and on.
			if (To.Size() < 70. || To.Size() > 480. || To.GetSafeNormal().Dot(Who.Facing) < .15) { continue; }
			const double Now = Who.GetWorld()->GetTimeSeconds();
			Life.GlanceAt = Goods-Up*35.; Life.GlanceFrom = Now; Life.GlanceTill = Now+2.2+2.*Life.Chance();
			Life.StreetWait = 6.+9.*Life.Chance();
			return;
		}
		// From the side the customers come from.
		if (To.Size() < 120. || To.Size() > 480. || To.GetSafeNormal().Dot(Site->ToWorldDirection(Slot->Facing)) < .45) { continue; }
		// A step nearer, but out of the way of whoever is buying.
		const FVector Spot = Who.FloorAt+To.GetSafeNormal()*FMath::Clamp(To.Size()-190., 0., 110.);
		const bool bTaken = Groups().ContainsByPredicate([&](const TSharedPtr<FGroup>& G) { return G->Members.ContainsByPredicate([&](const FMember& M) { return FVector::DistSquared(Ground.TransformPosition(M.Spot), Spot) < 85.*85.; }); });
		if (bTaken || !Clear(Who, Who.FloorAt, Spot)) { continue; }
		TSharedPtr<FGroup> Group = MakeShared<FGroup>();
		Group->Kind = EKind::Shop; Group->Base = Base; Group->Focus = Local(Goods);
		Group->Left = 7.+16.*Life.Chance();
		FMember& Member = Group->Members.AddDefaulted_GetRef();
		Member.Who = &Who; Member.Spot = Local(Spot);
		Life.Join(true, false, true);
		Groups().Add(Group);
		return;
	}
}

namespace
{
	/** (-WaitTrace: by what the way to the goods is barred.) */
	void Bars(const AActor& Who, const FVector& From, const FVector& Up, const FVector& To)
	{
		static TMap<FString, int32> By;
		static int32 Told = 0;
		FHitResult Hit;
		FCollisionQueryParams Query(SCENE_QUERY_STAT(StreetGoods), false, &Who);
		const bool bHit = Who.GetWorld()->SweepSingleByChannel(Hit, From+Up*96., To+Up*96., FQuat::FindBetweenNormals(FVector::UpVector, Up), ECC_Visibility, FCollisionShape::MakeCapsule(22.f, 62.f), Query);
		const UStaticMeshComponent* Shape = Cast<UStaticMeshComponent>(Hit.GetComponent());
		++By.FindOrAdd(!bHit ? FString(TEXT("no floor there")) : Shape && Shape->GetStaticMesh() ? Shape->GetStaticMesh()->GetName() : Cast<ASpaceNpc>(Hit.GetActor()) ? FString(TEXT("somebody")) : GetNameSafe(Hit.GetComponent()));
		if (++Told%10 != 0) { return; }
		By.ValueSort(TGreater<int32>());
		FString Say;
		for (const auto& Each : By) { Say += FString::Printf(TEXT(" %s %d,"), *Each.Key, Each.Value); }
		UE_LOG(LogTemp, Display, TEXT("[goods] barred by:%s"), *Say);
	}
}

/** Nothing built between here and there. (Of 139 ways to the goods 52 were barred by somebody who walked there that moment; one goes round people.) */
static bool Built(const UWorld& World, const TArray<TObjectPtr<AActor>>& Folk, const FVector& From, const FVector& To, const FVector& Up)
{
	FCollisionQueryParams Query(SCENE_QUERY_STAT(StreetGoods), false);
	for (const TObjectPtr<AActor>& Each : Folk) { if (IsValid(Each) && FVector::DistSquared(Each->GetActorLocation(), From) < 1500.*1500.) { Query.AddIgnoredActor(Each.Get()); } }
	return World.SweepTestByChannel(From+Up*96., To+Up*96., FQuat::FindBetweenNormals(FVector::UpVector, Up), ECC_Visibility, FCollisionShape::MakeCapsule(22.f, 62.f), Query);
}

void FSpaceDailyStreet::StepUp(FGroup& Group, ASpaceNpc& Who)
{
	FMember& Me = Group.Members[0];
	if (!Group.Next || !Me.bThere || !Who.Daily || !Group.Base.IsValid()) { return; }
	const FTransform Ground = Group.Base->GetComponentTransform();
	const FVector To = Ground.TransformPosition(*Group.Next);
	if (FSpaceDailyLife::WhoStands(Who, To, 74.) || Groups().ContainsByPredicate([&](const TSharedPtr<FGroup>& G)
		{ return G.Get() != &Group && G->Kind != EKind::Walk && G->Members.ContainsByPredicate([&](const FMember& M) { return !M.bGone && FVector::DistSquared(Ground.TransformPosition(M.Spot), To) < 74.*74.; }); })) { return; }
	Me.Spot = *Group.Next; Me.bThere = false; Me.Stuck = 0.; Group.Next.Reset();
	Group.Left = FMath::Max(Group.Left, 11.+10.*Who.Daily->Chance());
	Who.Daily->bPicks = Group.bNextReach;
	static int32 Steps = 0;
	UE_LOG(LogTemp, Display, TEXT("[goods] somebody who waited steps up to the goods (%d so far)"), ++Steps);
}

bool FSpaceDailyStreet::Goods(const ASpaceNpc& Who, const bool bPair, FVector& Spot, FVector& At, bool* bReaches, FVector* Next)
{
	// (-WaitTrace: how many asked, and where it came to nothing.)
	static const bool bTell = FParse::Param(FCommandLine::Get(), TEXT("WaitTrace"));
	static int32 Asked = 0, NoPlace = 0, Behind = 0, Taken = 0, Blocked = 0, NoBoard = 0, Went = 0;
	if (bTell && ++Asked%25 == 0) { UE_LOG(LogTemp, Display, TEXT("[goods] asked %d, nothing near %d; places: behind or far %d, taken %d, blocked %d; went %d, of these no board to reach %d"), Asked, NoPlace, Behind, Taken, Blocked, Went, NoBoard); }
	bool bAny = false, bReach = false;
	ASpaceSite* Site = Who.Site;
	if (!Site || !Site->PassageWalks()) { return false; }
	const FVector Up = Who.Up, AtM = Site->SiteMetersFromLocalCm(Site->GetActorTransform().InverseTransformPositionNoScale(Who.FloorAt), true);
	TArray<int32> Near;
	// (Of 300 who asked, 220 had nothing within six metres, and of each stall only the first place was ever tried. -PriorGoodsFar)
	static const bool bPriorFar = FParse::Param(FCommandLine::Get(), TEXT("PriorGoodsFar"));
	const double Most = bPriorFar ? 560. : 1150.;
	const FSpaceStallPlaces* Known = Site->Patrons() ? Site->Patrons()->Places() : nullptr;
	if (!Known) { return false; }
	Known->Nearby(AtM, bPriorFar ? 6. : 12., Near);
	double Best = Most;
	for (const int32 Index : Near)
	{
		const auto& Place = Known->Places()[Index];
		if (Place.Kind == TEXT("repair")) { continue; }
		int32 Tried = 0;
		for (const auto& Each_ : Place.Slots)
		{
		const auto* Slot = &Each_;
		if ((Slot->Use != FSpaceQuarterActivity::EUse::Customer && Slot->Use != FSpaceQuarterActivity::EUse::Stand) || (bPriorFar && Tried > 0)) { continue; }
		++Tried;
		if (FMath::Abs(Slot->Point.Z-AtM.Z) > .3) { continue; }
		const FVector Stands = Site->ToWorld(Slot->Point), Front = FVector::VectorPlaneProject(Site->ToWorldDirection(Slot->Facing), Up).GetSafeNormal(), There = Stands+Front*70.;
		const FVector To = FVector::VectorPlaneProject(There-Who.FloorAt, Up);
		// From the side the customers come from, and not back the way they came.
		bAny = true;
		if (To.Size() < 90. || To.Size() > Best || To.GetSafeNormal().Dot(Front) < .3 || To.GetSafeNormal().Dot(Who.Facing) < -.2) { ++Behind; continue; }
		const auto Free = [&](const FVector& P)
		{
			const FTransform Ground = Site->GetRootComponent()->GetComponentTransform();
			return !FSpaceDailyLife::WhoStands(Who, P, 78.) && !Groups().ContainsByPredicate([&](const TSharedPtr<FGroup>& G)
				{ return G->Kind != EKind::Walk && G->Members.ContainsByPredicate([&](const FMember& M) { return !M.bGone && FVector::DistSquared(Ground.TransformPosition(M.Spot), P) < 80.*80.; }); });
		};
		// Where the board begins, seen from where a customer stands: a buyer keeps a step from it, and from there nobody reaches the goods.
		double Nearer = 0.; bool bBoard = false;
		FHitResult Top;
		FCollisionQueryParams Query(SCENE_QUERY_STAT(StreetGoods), true, &Who);
		for (double Way = 8.; Reaches() && !bBoard && Way < 110.; Way += 4.)
		{
			const FVector Over = Stands+Up*138.+Front*Way;
			bBoard = Who.GetWorld()->LineTraceSingleByChannel(Top, Over, Over-Up*64., ECC_Visibility, Query) && !Top.bStartPenetrating && Top.ImpactNormal.Dot(Up) > .86 && Top.Distance > 16.;
			if (bBoard) { Nearer = Way-28.; }
		}
		bool bFound = false;
		for (const FVector& P : {Stands+Front*Nearer, Stands-Front*95.})
		{
			if (Next && (P-Stands).Dot(Front) < -90.) { continue; } // (such a one waits, see below)
			const FVector Aside = (Up^Front)*44.;
			if (bPair ? !Free(P+Aside) || !Free(P-Aside) || !Clear(Who, P+Aside, P-Aside) : !Free(P)) { ++Taken; continue; }
			FVector Floor;
			if ((Waits() ? Built(*Who.GetWorld(), Site->Folk(), Who.FloorAt, P, Up) : !Clear(Who, Who.FloorAt, P)) || !Who.FloorUnder(P, Floor) || FMath::Abs((Floor-Who.FloorAt).Dot(Up)) > 25.) { ++Blocked; if (bTell) { Bars(Who, Who.FloorAt, Who.Up, P); } continue; }
			Best = To.Size(); Spot = Floor; At = There; bReach = bBoard && (P-Stands).Dot(Front) > -40.;
			if (Next) { *Next = FVector::ZeroVector; }
			bFound = true;
			break;
		}
		if (Next && !bFound && !bPair && !Free(Stands+Front*Nearer))
		{
			// Somebody is at it: a step behind and half a one aside, until they have gone.
			for (const double Side : {52., -52.})
			{
				const FVector P = Stands+Front*(Nearer-88.)+(Up^Front)*Side;
				FVector Floor;
				if (!Free(P) || Built(*Who.GetWorld(), Site->Folk(), Who.FloorAt, P, Up) || !Who.FloorUnder(P, Floor) || FMath::Abs((Floor-Who.FloorAt).Dot(Up)) > 25.) { continue; }
				Best = To.Size(); Spot = Floor; At = There; bReach = bBoard; *Next = Stands+Front*Nearer;
				if (FVector Step; Who.FloorUnder(*Next, Step)) { *Next = Step; }
				break;
			}
		}
		}
	}
	NoPlace += !bAny; Went += Best < Most; NoBoard += Best < Most && !bReach;
	if (bReaches) { *bReaches = bReach && !bPriorFar; }
	return Best < Most;
}

bool FSpaceDailyStreet::StopAt(FGroup& Group, ASpaceNpc& Lead)
{
	ASpaceNpc* Friend = Group.Members.Num() == 2 && !Group.Members[1].bGone ? Group.Members[1].Who.Get() : nullptr;
	FVector Spot, At; bool bReach = false;
	if (!Friend || !Friend->Daily || Group.Left < 8. || !Group.Base.IsValid() || !Goods(Lead, true, Spot, At, &bReach)) { return false; }
	const FTransform Ground = Group.Base->GetComponentTransform();
	// (Each to the side they are on already.)
	FVector Aside = (Lead.Up^FVector::VectorPlaneProject(At-Spot, Lead.Up).GetSafeNormal())*44.;
	if (Aside.Dot(Friend->FloorAt-Lead.FloorAt) < 0.) { Aside = -Aside; }
	Group.Walked = Group.Left; Group.Kind = EKind::Shop; Group.Focus = Ground.InverseTransformPosition(At);
	Group.Left = 13.+12.*Lead.Daily->Chance(); Group.Turn = 3.+3.*Lead.Daily->Chance();
	Lead.ChatWith = Friend->ChatWith = nullptr;
	for (int32 I = 0; I < 2; ++I)
	{
		FMember& M = Group.Members[I];
		M.Spot = Ground.InverseTransformPosition(Spot+(I ? Aside : -Aside)); M.bThere = false; M.Stuck = M.Behind = M.Halted = 0.;
		M.Who->Daily->Join(true, false, true);
		M.Who->Daily->bPicks = bReach && I == 0;
	}
	return true;
}

void FSpaceDailyStreet::Ask(FGroup& Group, FMember& Me, ASpaceNpc& Who, const double Dt)
{
	if (!Me.bThere || (Group.Turn -= Dt) > 0.) { return; }
	Group.Turn = 3.5+4.*Who.Daily->Chance();
	ASpaceNpc* To = nullptr;
	if (Group.Members.Num() == 2 && Who.Daily->Chance() < .5) { To = Group.Members[&Me == &Group.Members[0] ? 1 : 0].Who.Get(); }
	const FVector Goods_ = Group.Base->GetComponentTransform().TransformPosition(Group.Focus);
	for (AActor* Actor : Who.Site->Folk())
	{
		if (To) { break; }
		ASpaceNpc* Each = Cast<ASpaceNpc>(Actor);
		if (IsValid(Each) && Each != &Who && Each->Daily && !Each->IsAway() && Each->IsArrivedAtSmartSlot() && (Each->GetActiveSmartClaim().SlotKindMask&ESpaceSmartSlotKind::StandVendorCounter) && FVector::DistSquared(Each->FloorAt, Goods_) < 260.*260.) { To = Each; }
	}
	if (!To || !To->Daily) { return; }
	const double Now = Who.GetWorld()->GetTimeSeconds(), Long = 1.6+1.4*Who.Daily->Chance();
	const auto Look = [&](ASpaceNpc& A, const ASpaceNpc& B, const double From) { A.Daily->GlanceAt = B.FloorAt+B.Up*160.; A.Daily->GlanceFrom = From; A.Daily->GlanceTill = From+Long; };
	Look(Who, *To, Now); Look(*To, Who, Now);
	if (Who.Daily->Chance() < .4) { To->Daily->Nod(); }
}

bool FSpaceDailyStreet::Before(const ASpaceNpc& Who, FVector& At, const bool bGoods)
{
	for (const TSharedPtr<FGroup>& Group : Groups())
	{
		if (!Group->Base.IsValid() || (Group->Kind == EKind::Shop) != bGoods || Group->Kind == EKind::Rest) { continue; }
		if (!Group->Members.ContainsByPredicate([&](const FMember& M) { return M.Who == &Who && !M.bGone && (M.bThere || Group->Kind == EKind::Walk); })) { continue; }
		if (bGoods) { At = Group->Base->GetComponentTransform().TransformPosition(Group->Focus); return true; }
		FVector Middle = FVector::ZeroVector;
		int32 Count = 0;
		for (const FMember& Each : Group->Members) { if (Each.Who != &Who && !Each.bGone && Each.Who.IsValid()) { Middle += Each.Who->GetActorLocation(); ++Count; } }
		At = Count ? Middle/Count : At;
		return Count > 0 && Group->Kind == EKind::Talk;
	}
	return false;
}

void FSpaceDailyStreet::OffTheEdge(const FGroup& Group, FMember& Me, const ASpaceNpc& Who)
{
	const FVector Up = Who.Up;
	// (An even slope is as high on one side as it is low on the other. An edge is not.)
	const auto Level = [&](const FVector& At, FVector& Floor)
	{
		if (!Who.FloorUnder(At, Floor)) { return false; }
		for (const FVector& Way : {Who.Facing, Up^Who.Facing})
		{
			FVector A, B;
			if (!Who.FloorUnder(Floor+Way*24., A) || !Who.FloorUnder(Floor-Way*24., B) || FMath::Abs((A+B-2.*Floor).Dot(Up)) > 4.) { return false; }
		}
		return true;
	};
	FVector Floor;
	if (Level(Who.FloorAt, Floor)) { return; }
	for (const double Off : {34., 52., 70.}) for (int32 I = 0; I < 8; ++I)
	{
		const FVector To = Who.FloorAt+Who.Facing.RotateAngleAxis(45.*I, Up)*Off;
		if (Group.Members.ContainsByPredicate([&](const FMember& M) { return M.Who.IsValid() && M.Who != &Who && !M.bGone && FVector::DistSquared(M.Who->FloorAt, To) < 78.*78.; })) { continue; }
		if (!Level(To, Floor) || FMath::Abs((Floor-Who.FloorAt).Dot(Up)) > 22. || !Clear(Who, Who.FloorAt, Floor)) { continue; }
		Me.Spot = Group.Base->GetComponentTransform().InverseTransformPosition(Floor); Me.bThere = false; Me.Stuck = 0.;
		return;
	}
}

void FSpaceDailyStreet::Duet(FGroup& Group)
{
	int Count = 0;
	const SpaceDaily::FTake* All = SpaceDaily::PairTakes(Count);
	if (Group.Members.Num() != 2 || Group.Pair.Deed != EDeed::None || Group.Duet > 0.) { return; }
	ASpaceNpc *Tells = Group.Members[Group.Speaker].Who.Get(), *Hears = Group.Members[1-Group.Speaker].Who.Get();
	if (!Tells || !Hears || !Tells->Daily || !Hears->Daily || !Tells->Daily->FreeHands() || !Hears->Daily->FreeHands()) { return; }
	const double Gap = FVector::VectorPlaneProject(Tells->FloorAt-Hears->FloorAt, Tells->Up).Size();
	if (Gap < 85. || Gap > 140.) { return; }
	const int32 From = Group.Topic%3;
	for (int32 I = 0; I < Count/2; ++I)
	{
		const int32 Which = (From+I)%(Count/2);
		const SpaceDaily::FTake &Listens = All[2*Which], &Speaks = All[2*Which+1];
		// (In the second of them an arm goes over the head and both hands to the face, whatever is being said. Off until filmed: -CalmTalk.)
		static const bool bCalm = !FParse::Param(FCommandLine::Get(), TEXT("PriorCalmTalk"));
		if (bCalm && Which == 1) { continue; }
		if ((Group.Told>>Which)&1 || !Listens.Has || !Speaks.Has || Group.Left < Listens.Length+1.) { continue; }
		Group.Told |= 1<<Which;
		if (Hears->Daily->Follow(&Listens) && Tells->Daily->Follow(&Speaks)) { Group.Turn = Group.Duet = Listens.Length-.3; }
		return;
	}
}

namespace
{
	// (-TalkAlone, for a film of the captured talks: nothing shown, handed over or drawn up to in between.)
	bool JustTalk() { static const bool bJust = FParse::Param(FCommandLine::Get(), TEXT("TalkAlone")); return bJust; }
}

void FSpaceDailyStreet::Tell(FGroup& Group)
{
	ASpaceNpc* Who = Group.Members[Group.Speaker].Who.Get();
	if (!Who || !Who->Daily || Group.Pair.Deed != EDeed::None || Group.Left < 5. || (!JustTalk() && Who->Daily->Chance() > .6)) { return; }
	int32 Count = 0;
	while (SpaceDaily::TakeOf(SpaceDaily::EAct::TalkHands, Count)) { ++Count; }
	if (Count == 0 || !Who->Daily->Follow(SpaceDaily::TakeOf(SpaceDaily::EAct::TalkHands, (Group.Topic+Group.Line)%Count))) { return; }
	Group.Turn = 6.5+4.5*Who->Daily->Chance();
}

bool FSpaceDailyStreet::StandWith(FGroup& Group, FMember& Me, ASpaceNpc& Who, const double Dt, double& Speed, FVector& Look)
{
	static const bool bPriorEdge = FParse::Param(FCommandLine::Get(), TEXT("PriorOnEdge"));
	if (Me.bThere && !Me.bFelt && !bPriorEdge && Group.Kind == EKind::Talk && FSpaceDailyLife::SeenCm(Who) < 4000.) { Me.bFelt = true; OffTheEdge(Group, Me, Who); }
	const FTransform Ground = Group.Base->GetComponentTransform();
	const FVector Up = Who.Up, Spot = Ground.TransformPosition(Me.Spot);
	FVector Middle = FVector::ZeroVector;
	int32 Count = 0;
	for (const FMember& Each : Group.Members) { if (&Each != &Me && !Each.bGone && Each.Who.IsValid()) { Middle += Each.Who->FloorAt; ++Count; } }
	Look = FVector::VectorPlaneProject((Group.Kind == EKind::Shop || !Count ? Ground.TransformPosition(Group.Focus) : Middle/Count)-Who.FloorAt, Up).GetSafeNormal(UE_SMALL_NUMBER, Who.Facing);
	Speed = 0.;
	if (!Me.bThere)
	{
		const FVector To = FVector::VectorPlaneProject(Spot-Who.FloorAt, Up);
		const double Far = To.Size();
		if (const FSpaceBodySteps::EAside Goes = FSpaceBodySteps::Captured(Who, To, Look, Speed, Dt); Goes != FSpaceBodySteps::EAside::None)
		{
			if (Goes == FSpaceBodySteps::EAside::There) { Me.bThere = true; Me.Spot = Ground.InverseTransformPosition(Who.FloorAt); }
			Look = Who.Facing; // (the step brings them round itself)
			return true;
		}
		if (const FSpaceBodySteps::EAside Goes = FSpaceBodySteps::Over(Who, To, Speed, Dt); Goes != FSpaceBodySteps::EAside::None)
		{
			if (Goes == FSpaceBodySteps::EAside::There) { Me.bThere = true; Me.Spot = Ground.InverseTransformPosition(Who.FloorAt); }
			return true;
		}
		FVector Way = Far > 60. ? To/Far : Look; // (-PriorShortStep only)
		const double Pace = FSpaceBodySteps::Short(Who, To, FMath::Min(Who.Pace*Who.GetActorScale3D().X, 26.+1.9*Far), Dt, Way, Look);
		const FVector Was = Who.FloorAt;
		if (Far > 6. && Me.Stuck < .4)
		{
			if (Pace >= 1. && !Who.Advance(To/Far, FMath::Min(Pace, Far/FMath::Max(Dt, .001)), Dt)) { Me.Stuck += Dt; }
			Speed = FVector::VectorPlaneProject(Who.FloorAt-Was, Up).Size()/FMath::Max(Dt, .001);
			Look = Way;
		}
		else
		{
			Me.bThere = true; Me.Spot = Ground.InverseTransformPosition(Who.FloorAt);
			// (How one greets here, now and then.)
			if (!GreetsFaced() && Group.Kind == EKind::Talk && Who.Daily && Group.Members.Num() == 2 && !Group.Pair.bMet && Who.Daily->Chance() < .2) { Who.Daily->Once(SpaceDaily::EAct::HandOnHeart, 1.3); }
		}
	}
	return true;
}

bool FSpaceDailyStreet::InTheWay(const FGroup& Group, const ASpaceNpc& Who, const ASpaceNpc& Lead, const FVector& Way, const FVector& Beside)
{
	// (A way as wide as they are, for the next three steps.)
	if (!Clear(Who, Lead.FloorAt+Beside*1.25, Lead.FloorAt+Beside*1.25+Way*260.)) { return true; }
	const FVector Side = Beside.GetSafeNormal();
	const double Wide = Beside.Size();
	const auto Meets = [&](const FVector& At, const FVector& Moves)
	{
		const FVector Gap = At-Lead.FloorAt;
		const double Ahead = Gap.Dot(Way), Off = Gap.Dot(Side);
		return Ahead > -40. && Ahead < 620. && FMath::Abs(Gap.Dot(Who.Up)) < 150. && Off > .3*Wide && Off < Wide+95. && Moves.Dot(Way) < 40.;
	};
	const APlayerController* PC = Who.GetWorld()->GetFirstPlayerController();
	if (const APawn* Player = PC ? PC->GetPawn() : nullptr; Player && Meets(Player->GetActorLocation()-Who.Up*90., Player->GetVelocity())) { return true; }
	for (const AActor* Actor : Who.Site->Folk())
	{
		const ASpaceNpc* Each = Cast<ASpaceNpc>(Actor);
		if (!IsValid(Each) || Each == &Who || Each == &Lead || Each->IsAway() || Group.Members.ContainsByPredicate([&](const FMember& M) { return M.Who == Each && !M.bGone; })) { continue; }
		if (Meets(Each->FloorAt, Each->StreetVelocity)) { return true; }
	}
	return false;
}

bool FSpaceDailyStreet::WalkWith(FGroup& Group, FMember& Me, ASpaceNpc& Who, const double Dt, double& Speed, FVector& Look)
{
	ASpaceNpc* Lead = Group.Members[0].Who.Get();
	const FVector Up = Who.Up;
	const FVector Way = FVector::VectorPlaneProject(Lead->StreetVelocity.Size() > 20. ? Lead->StreetVelocity : Lead->Facing, Up).GetSafeNormal(UE_SMALL_NUMBER, Lead->Facing);
	const FVector Right = Up^Way;
	const bool bStanding = Lead->StreetVelocity.Size() < 12.;
	Me.Behind = FMath::Max(0., Me.Behind-Dt);
	// Beside them; where that is too narrow, a step behind.
	const bool bThird = Group.Members.Num() > 2 && &Me == &Group.Members[2];
	// Whoever leads turns round, and so do they, on their own spot, and are on the other side then. (Left behind by nearly three metres, they trotted after. -PriorRoundTogether.)
	static const bool bRound = !FParse::Param(FCommandLine::Get(), TEXT("PriorRoundTogether"));
	if (bRound && !bThird)
	{
		Group.Turned = FMath::Max(0., Group.Turned-Dt);
		if (Lead->StreetVelocity.Size() > SpaceBody::FBeside::Walks)
		{
			if (!Group.Went.IsZero() && Group.Went.Dot(Way) < -.3) { Group.Turned = 1.6; SpaceBody::FBeside::Swaps(Group.Went.Dot(Way), (Who.FloorAt-Lead->FloorAt).Dot(Right), Group.Side); }
			Group.Went = Way;
		}
	}
	if (Group.Turned > 0.) { Me.Behind = 0.; }
	const double Beside = bThird ? -Group.Side : Group.Side;
	// (Into file before they get there, not once they have run into somebody. A third takes the whole pavement otherwise.)
	if (!bStanding && Group.Turned <= 0. && FSpaceTownsfolk::Strolls() && (Me.Feels -= Dt) <= 0. && FSpaceDailyLife::SeenCm(Who) < 4500.)
	{
		Me.Feels = .22+.08*Who.Daily->Chance();
		if (InTheWay(Group, Who, *Lead, Way, Right*Beside)) { Me.Behind = FMath::Max(Me.Behind, 1.3); }
	}
	const FVector Goal = Lead->FloorAt+(Me.Behind > 0. ? Way*(bThird ? -150. : -92.)+Right*(.15*Beside) : Right*Beside+Way*(bStanding ? 14. : -4.));
	const FVector To = FVector::VectorPlaneProject(Goal-Who.FloorAt, Up);
	FVector Want = (bStanding ? FVector::ZeroVector : FVector::VectorPlaneProject(Lead->StreetVelocity, Up))+To*(bStanding ? 1.6 : 1.3);
	{
		// (Round the other to their own side, not through them.)
		const FVector Gap = FVector::VectorPlaneProject(Lead->FloorAt-Who.FloorAt, Up);
		const double Off = FMath::Max(Gap.Size(), 1.), Into = (Want-FVector::VectorPlaneProject(Lead->StreetVelocity, Up)).Dot(Gap/Off);
		if (Off < 72. && Into > 0.) { Want -= Gap/Off*Into; }
	}
	double Pace = FMath::Min(Want.Size(), 188.);
	Speed = 0.;
	if (bStanding && To.Size() < 16.) { Pace = 0.; }
	// (A word in passing: whoever was with them went a metre round behind the two, turned to them, and at that moment all walked on. They wait where they are, and look.)
	static const bool bPriorHalt = FParse::Param(FCommandLine::Get(), TEXT("PriorShortHalt"));
	Me.Halted = bStanding ? Me.Halted+Dt : 0.;
	const FVector Between = FVector::VectorPlaneProject(Lead->FloorAt-Who.FloorAt, Up);
	const bool bWaits = !bPriorHalt && bStanding && Me.Halted < 4.5 && Between.Size() > 62. && Between.Size() < 240.;
	if (bWaits) { Pace = 0.; }
	bool bComesRound = false; FVector Turns = Way;
	if (bRound && Pace > 14. && Who.bIsMetaHumanBody && FSpaceDailyLife::SeenCm(Who) < 6500.)
	{
		const FVector Ahead = bStanding ? Want.GetSafeNormal() : Way, Aside = Up^Ahead;
		double Along = Want.Dot(Ahead), Off = Want.Dot(Aside);
		bComesRound = SpaceBody::FBeside::Steps(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Who.Facing.Dot(Ahead), -1., 1.))), Who.Coast.Goes().Size(), Along, Off) && Who.RoundFor < 1.8;
		Who.RoundFor = bComesRound ? Who.RoundFor+Dt : 0.;
		if (Who.RoundFor > 0. || !bStanding) { Want = Ahead*Along+Aside*Off; Pace = FMath::Min(Want.Size(), 188.); }
		if (bComesRound) { Turns = (Ahead+Aside*SpaceBody::FBeside::Over(Off)).GetSafeNormal(); }
	}
	if (Pace > 14.)
	{
		const FVector Was = Who.FloorAt;
		FVector Ahead = Want.GetSafeNormal();
		FSpaceDailyLife::PassBy(Who, Ahead, Pace, Dt);
		Me.Stuck = Who.Advance(Ahead, Pace, Dt) ? 0. : Me.Stuck+Dt;
		if (Me.Stuck > .25) { Me.Behind = 3.; Me.Stuck = 0.; }
		Speed = FVector::VectorPlaneProject(Who.FloorAt-Was, Up).Size()/FMath::Max(Dt, .001);
	}
	const bool bStill = bStanding && Speed < 12.;
	const FVector Toward = (Lead->FloorAt-Who.FloorAt).GetSafeNormal();
	Look = bStill ? (Lead->ChatWith == &Who ? Toward : (Toward+Lead->Facing).GetSafeNormal(UE_SMALL_NUMBER, Lead->Facing)) : Speed > 30. ? Want.GetSafeNormal() : Way;
	if (bComesRound) { Look = Turns; }
	// (Whoever they are with looks at this and that, and they turned along every time. The head goes there; the feet only when it has been a good way off for a moment, and then all the way.)
	if (bRound && bStill && !bWaits)
	{
		const double Off = FMath::Acos(FMath::Clamp(Who.Facing.Dot(Look), -1., 1.));
		Me.Wants = Off > .9 ? Me.Wants+Dt : 0.;
		Me.bComes = Me.bComes ? Off > .12 : Me.Wants > .8;
		if (!Me.bComes) { Who.Daily->Heed = FMath::Clamp(FMath::Atan2(Look.Dot(Up^Who.Facing), Look.Dot(Who.Facing)), -1.1, 1.1); Look = Who.Facing; }
	}
	else { Me.Wants = 0.; Me.bComes = false; }
	if (bWaits)
	{
		Look = Who.Facing;
		if (Me.Halted > .35) { Who.Daily->Heed = FMath::Clamp(FMath::Atan2(Between.Dot(Up^Who.Facing), Between.Dot(Who.Facing)), -1.1, 1.1); }
	}
	return FVector::DistSquared(Who.FloorAt, Lead->FloorAt) < 700.*700.;
}

bool FSpaceDailyStreet::Tick(ASpaceNpc& Who, const double Dt, const bool bMayStop, double& Speed, FVector& Look)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorStreetCompany")) || FParse::Param(FCommandLine::Get(), TEXT("PriorDaily"));
	if (bPrior || !Who.Daily || !Who.Site) { return false; }
	auto& All = Groups();
	int32 At = INDEX_NONE, Mine = INDEX_NONE;
	for (int32 I = All.Num()-1; I >= 0; --I)
	{
		FGroup& Group = *All[I];
		const bool bOver = !Group.Base.IsValid() || !Group.Members.ContainsByPredicate([](const FMember& M) { return !M.bGone && M.Who.IsValid(); });
		if (bOver) { All.RemoveAt(I); if (At > I) { --At; } continue; }
		const int32 Index = Group.Members.IndexOfByPredicate([&](const FMember& M) { return M.Who == &Who && !M.bGone; });
		if (Index != INDEX_NONE) { At = I; Mine = Index; }
	}
	if (At == INDEX_NONE)
	{
		Who.Daily->StreetWait -= Dt;
		if (!bMayStop || Who.Daily->StreetWait > 0. || FSpaceDailyLife::SeenCm(Who) > 7000. || !May(Who)) { return false; }
		Who.Daily->StreetWait = .7+.7*Who.Daily->Chance();
		// (Few stop to talk with the rain coming down on them.)
		if (Who.Daily->Wet() && Who.Daily->Chance() > .2) { Who.Daily->StreetWait = 6.+8.*Who.Daily->Chance(); return false; }
		Form(Who);
		return false;
	}
	const TSharedPtr<FGroup> Kept = All[At];
	FGroup& Group = *Kept;
	FMember& Me = Group.Members[Mine];
	// Whatever is more pressing ends it for everybody: an alarm, the player's word, a hurt.
	for (FMember& Each : Group.Members)
	{
		const ASpaceNpc* Person = Each.Who.Get();
		if (Each.bGone) { continue; }
		if (!Person || Person->Mood != ASpaceNpc::EMood::Calm || Person->IsOutOfIt() || Person->InFocus() || Person->InStreetTalk() || Person->OnNeighbourWalk() || Person->bCrew || Person->bDismissed || Person->IsAway())
		{
			Part(Group);
			return false;
		}
	}
	if (Group.Kind == EKind::Walk)
	{
		ASpaceNpc* Lead = Group.Members[0].Who.Get();
		if (Mine == 0)
		{
			// Whoever leads goes their own way; the other keeps beside them. Now and then something catches their eye.
			if (bMayStop && FSpaceTownsfolk::Goods() && FSpaceTownsfolk::Strolls() && (Who.Daily->StreetWait -= Dt) <= 0. && FSpaceDailyLife::SeenCm(Who) < 7000. && !Who.bThere && !Who.bHasSmartClaim && !Who.Daily->Laden())
			{
				Who.Daily->StreetWait = 1.2+Who.Daily->Chance();
				if (!Who.Daily->Wet() && FSpaceTownsfolk::LookShare < .12 && Who.Daily->Chance() < .4 && StopAt(Group, Who)) { Who.Daily->StreetWait = 45.+40.*Who.Daily->Chance(); }
			}
			return false;
		}
		Group.Left -= Dt;
		if (Group.Left <= 0. || Lead->bHasSmartClaim || Group.Members[0].bGone || !WalkWith(Group, Me, Who, Dt, Speed, Look))
		{
			Part(Group);
			// Their own way again, from where they are.
			Who.Way.Reset(); Who.Errand = ASpaceNpc::EErrand::None; Who.ErrandFor = 0.; Who.VisitRest.Reset(); Who.bThere = false;
			Who.bOnWalks |= Who.VisitHome != INDEX_NONE;
			return false;
		}
		const bool bStill = Speed < 12. && Lead->StreetVelocity.Size() < 12.;
		static const bool bPriorHalt = FParse::Param(FCommandLine::Get(), TEXT("PriorShortHalt"));
		if (bStill && (bPriorHalt || Me.Halted > 4.5) && !Who.ChatWith.IsValid() && !Lead->ChatWith.IsValid()) { Who.ChatWith = Lead; }
		else if (!bStill && Who.ChatWith == Lead) { Who.ChatWith = nullptr; }
		if (Group.Seen != Who.GetWorld()->GetTimeSeconds())
		{
			Group.Seen = Who.GetWorld()->GetTimeSeconds();
			if ((Group.Turn -= Dt) <= 0.) { Group.Turn = 2.2+3.*Who.Daily->Chance(); Group.Speaker = (Group.Speaker+1)%Group.Members.Num(); }
		}
		Who.Daily->Join(true, Group.Speaker == Mine, false);
		Lead->Daily->Join(true, Group.Speaker == 0, false);
		return true;
	}
	if (Group.Kind == EKind::Rest) { return RestWith(Group, Me, Who, Dt, Speed, Look); }
	if (const double Now = Who.GetWorld()->GetTimeSeconds(); Group.Seen != Now)
	{
		// Once a frame, by whoever comes first.
		Group.Seen = Now;
		const bool bAll = !Group.Members.ContainsByPredicate([](const FMember& M) { return !M.bGone && !M.bThere; });
		if (bAll || Group.Left < 3.) { Group.Left -= Dt; }
		else { Group.Left -= .25*Dt; }
		if (Group.Kind == EKind::Talk && bAll && Group.Left > 1. && (Group.Turn -= Dt) <= 0.)
		{
			// (Whoever told something has done with it.)
			if (ASpaceNpc* Told = Group.Members[FMath::Min(Group.Speaker, Group.Members.Num()-1)].Who.Get(); Told && Told->Daily && Told->Daily->ByTale()) { Told->Daily->Enough(.3); }
			do { Group.Speaker = (Group.Speaker+1)%Group.Members.Num(); } while (Group.Members[Group.Speaker].bGone);
			Group.Turn = 3.6+2.4*Who.Daily->Chance();
			if (ASpaceNpc* Speaks = Group.Members[Group.Speaker].Who.Get(); Speaks && Speaks->NearCm < 1200.) { Speaks->Say(SpacePassingWords(Group.Topic+Group.Line/2, Group.Line%2), 700.); }
			++Group.Line;
			Duet(Group);
			if (Group.Duet <= 0.) { Tell(Group); }
		}
		Group.Duet = FMath::Max(0., Group.Duet-Dt);
		if ((Group.Drawn -= Dt) <= 0. && !JustTalk() && Group.Kind == EKind::Talk && bAll && Group.Left > 3. && Group.Duet <= 0. && Group.Pair.Deed == EDeed::None)
		{
			Group.Drawn = 1.5;
			DrawUp(Group);
		}
		int32 Here = 0;
		for (const FMember& Each : Group.Members) { Here += !Each.bGone; }
		if (Group.Kind == EKind::Talk && !JustTalk() && Here == 2 && bAll && Group.Left > 2.5 && Group.Duet <= 0.)
		{
			// (The one who has the word begins it.)
			ASpaceNpc *One = nullptr, *Two = nullptr;
			for (FMember& Each : Group.Members) { if (!Each.bGone) { (One ? Two : One) = Each.Who.Get(); } }
			if (One && Two)
			{
				if (Group.Pair.Deed == EDeed::None) { const bool bSecond = Group.Members[Group.Speaker].Who == Two; Group.Pair.A = bSecond ? Two : One; Group.Pair.B = bSecond ? One : Two; }
				Deeds(Group.Pair, Dt);
				if (Group.Pair.Deed != EDeed::None) { Group.Left = FMath::Max(Group.Left, 3.); }
			}
		}
	}
	if (Group.Kind == EKind::Shop && Group.Next && Group.Members.Num() == 1) { StepUp(Group, Who); }
	if (Group.Kind == EKind::Shop && FSpaceTownsfolk::Goods()) { Ask(Group, Me, Who, Dt); }
	StandWith(Group, Me, Who, Dt, Speed, Look);
	const bool bTalk = Group.Kind == EKind::Talk;
	Who.Daily->Join(true, bTalk && Me.bThere && &Me == &Group.Members[FMath::Min(Group.Speaker, Group.Members.Num()-1)] && Group.Left > 0., !bTalk);
	if (bTalk && !Who.ChatWith.IsValid())
	{
		for (const FMember& Each : Group.Members) { if (&Each != &Me && !Each.bGone && Each.Who.IsValid()) { Who.ChatWith = Each.Who.Get(); break; } }
	}
	if (bTalk && Group.Members.Num() == 3 && &Me == &Group.Members[2] && Me.bThere && Group.Left < Group.Early)
	{
		// This one has somewhere to be. The two close up again and talk on.
		if (!Me.bWaved) { Me.bWaved = true; Me.Leave = 1.3; if (Who.Daily->FreeHands()) { Who.Daily->Once(SpaceDaily::EAct::Wave, 1.5); } else { Who.Daily->Nod(); } }
		if ((Me.Leave -= Dt) > 0.) { return true; }
		LetGo(Group, Me);
		ASpaceNpc *A = Group.Members[0].Who.Get(), *B = Group.Members[1].Who.Get();
		if (A && B && !Group.Members[0].bGone && !Group.Members[1].bGone)
		{
			const FTransform Ground = Group.Base->GetComponentTransform();
			const FVector Middle = .5*(A->FloorAt+B->FloorAt), Way = FVector::VectorPlaneProject(B->FloorAt-A->FloorAt, Who.Up).GetSafeNormal(UE_SMALL_NUMBER, A->Facing);
			Group.Members[0].Spot = Ground.InverseTransformPosition(Middle-Way*(.5*Apart)); Group.Members[1].Spot = Ground.InverseTransformPosition(Middle+Way*(.5*Apart));
			for (int32 I = 0; I < 2; ++I) { Group.Members[I].bThere = false; Group.Members[I].Stuck = 0.; }
			A->ChatWith = B; B->ChatWith = A;
			if (Group.Speaker == 2) { Group.Speaker = 0; }
			Group.Left = FMath::Max(Group.Left, 6.+8.*Who.Daily->Chance());
		}
		Who.Daily->StreetWait = 35.+40.*Who.Daily->Chance();
		return false;
	}
	if (Group.Left > 0.) { return true; }
	// (What they have taken up goes back first.)
	if (!bTalk && Group.Left > -9. && Group.Members.ContainsByPredicate([](const FMember& M) { return !M.bGone && M.Who.IsValid() && M.Who->Daily && M.Who->Daily->Act() == SpaceDaily::EAct::ShopPick && (M.Who->Daily->Thing(0) || M.Who->Daily->Thing(1)); })) { return true; }
	if (!bTalk && Group.Walked > 0. && Group.Members.Num() == 2 && !Group.Members[0].bGone && !Group.Members[1].bGone && Group.Members[0].Who.IsValid() && Group.Members[1].Who.IsValid())
	{
		// On together, as they came.
		const ASpaceNpc &A = *Group.Members[0].Who, &B = *Group.Members[1].Who;
		Group.Kind = EKind::Walk; Group.Left = Group.Walked; Group.Walked = 0.;
		const FVector Ahead = A.Way.IsEmpty() ? A.Facing : FVector::VectorPlaneProject(A.Way[0]-A.FloorAt, Who.Up).GetSafeNormal(UE_SMALL_NUMBER, A.Facing);
		Group.Side = (B.FloorAt-A.FloorAt).Dot(Who.Up^Ahead) > 0. ? 78. : -78.;
		return &Me != &Group.Members[0];
	}
	if (bTalk && Group.bTogether && Group.Members.Num() == 2 && !Group.Members[0].bGone && !Group.Members[1].bGone)
	{
		// On together, side by side: whoever is on the right of the way stays there.
		ASpaceNpc *A = Group.Members[0].Who.Get(), *B = Group.Members[1].Who.Get();
		A->ChatWith = B->ChatWith = nullptr;
		Group.Kind = EKind::Walk; Group.Left = 40.+60.*Who.Daily->Chance();
		const FVector Ahead = A->Way.IsEmpty() ? A->Facing : FVector::VectorPlaneProject(A->Way[0]-A->FloorAt, Who.Up).GetSafeNormal(UE_SMALL_NUMBER, A->Facing);
		Group.Side = (B->FloorAt-A->FloorAt).Dot(Who.Up^Ahead) > 0. ? 78. : -78.;
		return &Me != &Group.Members[0];
	}
	// They take their leave one after the other, some with a lift of the hand.
	Me.Leave -= Dt;
	if (bTalk && !Me.bWaved && Me.bThere)
	{
		Me.bWaved = true;
		if (Who.Daily->Chance() < .55) { Who.Daily->Once(SpaceDaily::EAct::Wave, 1.5); }
	}
	if (Me.Leave > 0.) { return true; }
	LetGo(Group, Me);
	for (FMember& Each : Group.Members) { if (ASpaceNpc* Person = Each.Who.Get(); Person && !Each.bGone && Person->ChatWith == &Who) { Person->ChatWith = nullptr; } }
	Who.Daily->StreetWait = 35.+40.*Who.Daily->Chance();
	return false;
}

void FSpaceDailyStreet::Count(int32& Looking, int32& Talking, int32& Together)
{
	Looking = Talking = Together = 0;
	for (const TSharedPtr<FGroup>& Group : Groups())
	{
		int32 Here = 0;
		for (const FMember& Each : Group->Members) { Here += Each.Who.IsValid() && !Each.bGone && (Each.bThere || Group->Kind == EKind::Walk); }
		if (Group->Kind == EKind::Rest) { continue; }
		(Group->Kind == EKind::Shop ? Looking : Group->Kind == EKind::Talk ? Talking : Together) += Here;
	}
}

void FSpaceDailyStreet::CountMore(int32& Resting, int32& AtOne)
{
	Resting = AtOne = 0;
	for (const TSharedPtr<FGroup>& Group : Groups()) { Resting += Group->Kind == EKind::Rest && Group->Phase == 2; AtOne += Group->Pair.Deed != EDeed::None; }
}
