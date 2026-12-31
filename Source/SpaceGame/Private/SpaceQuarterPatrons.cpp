#include "SpaceQuarterPatrons.h"

#include "SpaceDailyLife.h"
#include "SpaceDailyRain.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SpaceQuarterWalks.h"
#include "SpaceSite.h"
#include "SpaceSmartObjectRegistry.h"

namespace SpaceQuarterPatrons
{
	using EUse = FSpaceQuarterActivity::EUse;
	constexpr int32 Limit = 9, Staff = 3;
	constexpr double SeenM = 58., GoneCm = 11000.;

	/** How many may be about: by what there is within sight and how lively it is at this hour. */
	struct FRoom { int32 Guests = Limit, Staffed = Staff, Close = 100; };
	static FRoom RoomFor(const double Lively, const double Open)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorPatronCap"));
		if (bPrior) { return {}; }
		// (Whoever is right beside one has a whole face, hair and cloth, and that is what costs. Further off they are cheap.)
		return {FMath::Clamp(FMath::RoundToInt32(Lively*.62), 6, 30), FMath::Clamp(FMath::RoundToInt32(Open*.8), 2, 8), 7};
	}

	static FName Key(const ASpaceSite& Site) { return FName(*(Site.SiteName() + TEXT(":patrons"))); }
	/** Where to stand to sit down at a table: a step from the stool on the side it is reached from. The plan's own approach is out in the row. */
	static FVector BesideStool(const FVector& Approach, const FVector& Hip, const FVector& Facing, const FVector& Up)
	{
		const FVector Out = FVector::VectorPlaneProject(Approach-Hip, Up);
		const FVector Way = Out.GetSafeNormal();
		return Out.Size() < 100. || Way.Dot(Facing) > .7 ? Approach : Approach-Out+Way*100.;
	}
	static double Roll(const uint32 Seed) { return FRandomStream(static_cast<int32>(Seed*2654435761u)).FRand(); }

	/** The nearest point of a way to somewhere, how far along it is, and on which leg. */
	struct FNear { FVector At = FVector::ZeroVector; double Along = 0., Gap = 1.e9; int32 Leg = INDEX_NONE; };
	static FNear Nearest(const FVector& From, const TArray<FVector>& Way, const FVector& To)
	{
		FNear Best;
		FVector A = From;
		double Along = 0.;
		for (int32 I = 0; I < Way.Num(); ++I)
		{
			const FVector P = FMath::ClosestPointOnSegment(To, A, Way[I]);
			if (const double Gap = FVector::Dist(P, To); Gap < Best.Gap) { Best = {P, Along+FVector::Dist(A, P), Gap, I}; }
			Along += FVector::Dist(A, Way[I]);
			A = Way[I];
		}
		return Best;
	}
}

/** Something to stand on, right there. */
static bool OnFloor(const ASpaceSite& Site, const FVector& At)
{
	const FVector Up = Site.GetActorUpVector();
	FHitResult Hit;
	return Site.GetWorld()->LineTraceSingleByChannel(Hit, At+Up*45., At-Up*25., ECC_Pawn, FCollisionQueryParams(SCENE_QUERY_STAT(PatronFloor), true)) && Hit.ImpactNormal.Dot(Up) > .8;
}

FName FSpaceQuarterPatrons::Holds(const FString& Kind, const bool bSeat, const uint32 Seed)
{
	const double Which = SpaceQuarterPatrons::Roll(Seed ^ 0x51F2u);
	if (Kind == TEXT("supper")) { return Which < .7 ? FName(TEXT("prop_noodle_bowl")) : FName(TEXT("prop_tin_mug")); }
	if (Kind == TEXT("coffee")) { return Which < .75 ? FName(TEXT("prop_tin_mug")) : FName(TEXT("prop_datapad")); }
	if (bSeat) { return Which < .4 ? FName(TEXT("prop_datapad")) : NAME_None; }
	return NAME_None;
}

void FSpaceQuarterPatrons::Open(ASpaceSite& Site)
{
	using namespace SpaceQuarterPatrons;
	static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("PriorPatrons"));
	auto& Slots = Site.SmartObjects();
	Slots.UnregisterSite(Key(Site));
	Stops.Reset();
	StopsOf.Reset(); PlaceOf.Reset(); Filling = 0;
	Here.Reset();
	Shut.Reset();
	Rounds.Reset(); Neighbours.Reset(); NoRound.Reset();
	Lines.Reset(); LineAt = 0.;
	LastEye.Reset();
	Plan = nullptr;
	if (!bOff && Site.PassageWalks()) { Known.Take(Site, Site.PassageWalks()->Activity); Plan = &Known; }
	if (bOff || !Plan || !Site.EnsureSmartObjectDefinitionsLoaded()) { return; }
	const FVector Up = Site.GetActorUpVector();
	int32 Missed = 0;
	StopsOf.SetNum(Plan->Places().Num());
	for (int32 P = 0; P < Plan->Places().Num(); ++P)
	{
		const auto& Place = Plan->Places()[P];
		for (const auto& Slot : Place.Slots)
		{
			const bool bSeat = Slot.Use == EUse::Seat;
			const FVector At = Site.ToWorld(Slot.Point);
			FSpaceSmartObjectRegistry::FFitted Fit;
			Fit.EntryCm = Slot.Use == EUse::Staff ? At : Site.ToWorld(bSeat ? Slot.Approach : Slot.Point);
			Fit.FacingWorld = (Site.ToWorld(Slot.Point+Slot.Facing)-At).GetSafeNormal();
			Fit.bSeat = bSeat;
			// Hips a little above the board they sit on, as at the older benches.
			Fit.HipCm = At + Up*((Slot.SeatHeight+.025)*100.);
			if (bSeat) { Fit.EntryCm = BesideStool(Fit.EntryCm, Fit.HipCm, Fit.FacingWorld, Up); }
			const int32 Id = Slots.RegisterFittedSlot(Key(Site),
				bSeat ? TEXT("mkf_civic_planter_bench_4m") : TEXT("mkf_street_kiosk_counter_4m"),
				bSeat ? TEXT("bench_seat_1") : Slot.Use == EUse::Staff ? TEXT("vendor_post") : TEXT("customer_left"), Fit);
			if (Id == INDEX_NONE) { ++Missed; continue; }
			StopsOf[P].Add(Stops.Num());
			PlaceOf.Add(Id, P);
			Stops.Add({Id, P, Slot.Use == EUse::Staff ? Slot.Point : Slot.Approach, Slot.Use});
		}
	}
	UE_LOG(LogTemp, Display, TEXT("[patrons] %d places to sit, stand or serve, %d not taken up"), Stops.Num(), Missed);
}

const FString* FSpaceQuarterPatrons::KindAt(const int32 SlotId) const
{
	const int32* Place = PlaceOf.Find(SlotId);
	return Place && Plan && Plan->Places().IsValidIndex(*Place) ? &Plan->Places()[*Place].Kind : nullptr;
}

void FSpaceQuarterPatrons::Standing(const ASpaceSite& Site, const TCHAR* Kind, const FVector& Eye, const double Metres, TArray<TPair<int32, FTransform>>& Out) const
{
	if (!Plan || StopsOf.IsEmpty()) { return; }
	TArray<int32> Places;
	Plan->Nearby(ASpaceSite::SiteMetersFromLocalCm(Site.GetActorTransform().InverseTransformPositionNoScale(Eye), Site.bIsModularV2), Metres, Places);
	const double Now = Site.GetWorld()->GetTimeSeconds();
	for (const int32 P : Places)
	{
		if (!StopsOf.IsValidIndex(P) || Plan->Places()[P].Kind != Kind) { continue; }
		for (const int32 I : StopsOf[P])
		{
			FSpaceSmartObjectClaim Info;
			if ((Stops[I].Use != FSpaceQuarterActivity::EUse::Stand && Stops[I].Use != FSpaceQuarterActivity::EUse::Customer) || !Site.SmartObjects().GetSlotInfo(Stops[I].Slot, Info) || Info.ClaimHandle != INDEX_NONE) { continue; }
			if (const double* When = Shut.Find(Stops[I].Slot); When && Now < *When) { continue; }
			Out.Emplace(Stops[I].Slot, FTransform(FRotationMatrix::MakeFromZX(Site.GetActorUpVector(), Info.FacingWorld).ToQuat(), Info.EntryStandWorldCm));
		}
	}
}

double FSpaceQuarterPatrons::Busy(const ASpaceSite& Site, const int32 Place) const
{
	const auto& At = Plan->Places()[Place];
	const double Hour = Site.GetSiteTimeOfDayHours();
	const double Day = FMath::SmoothStep(6., 9., Hour)*(1.-FMath::SmoothStep(18., 21.5, Hour));
	return FMath::Clamp(FMath::Lerp(At.Night, At.Day, Day), .05, .9);
}

bool FSpaceQuarterPatrons::Free(const ASpaceSite& Site, const FStop& Stop) const
{
	FSpaceSmartObjectClaim Info;
	return Site.SmartObjects().GetSlotInfo(Stop.Slot, Info) && Info.ClaimHandle == INDEX_NONE;
}

bool FSpaceQuarterPatrons::Served(const ASpaceSite& Site, const FStop& Stop) const
{
	return Stop.Use != FSpaceQuarterActivity::EUse::Queue || StopsOf[Stop.Place].ContainsByPredicate([&](const int32 I)
		{ return Stops[I].Use == FSpaceQuarterActivity::EUse::Customer && !Free(Site, Stops[I]); });
}

void FSpaceQuarterPatrons::Update(ASpaceSite& Site)
{
	using namespace SpaceQuarterPatrons;
	if (Stops.IsEmpty() || Site.IsHidden() || ASpaceNpc::AreNpcsDisabled() || !Site.GetWorld()) { return; }
	const APlayerController* PC = Site.GetWorld()->GetFirstPlayerController();
	if (!PC || !PC->PlayerCameraManager) { return; }
	const FVector Eye = PC->PlayerCameraManager->GetCameraLocation(), Ahead = PC->PlayerCameraManager->GetCameraRotation().Vector();
	static const bool bPriorCap = FParse::Param(FCommandLine::Get(), TEXT("PriorPatronCap"));
	const bool bJust = !LastEye.IsSet() || FVector::DistSquared(Eye, LastEye.GetValue()) > FMath::Square(8000.);
	// (A full square is too many to make in one go.)
	Filling = bJust ? (bPriorCap ? 1 : 3) : FMath::Max(0, Filling-1);
	const bool bArrived = Filling > 0;
	const double Now = Site.GetWorld()->GetTimeSeconds();
	LastEye = Eye;
	int32 Serving = 0, Guests = 0, Close = 0;
	// (Whoever looks at goods or works on a machine is counted apart: a street full of windows is not a full cafe.)
	int32 Lookers = 0, Workers = 0;
	// (Everybody at a stall is one less who walks: with sixteen sellers and twelve others the street before them stood empty, eight people instead of twenty-six.
	// So few are put there, only on this floor and close by; whoever comes past turns aside to look by themselves.)
	// (-MoreSellers, off until filmed: in a straight row every stall is in plain sight long before it is 32 m off, so nobody could be put there any more
	// and half the row stood without a seller. They are at their stalls from as far off as anybody is put anywhere, and there may be twelve.)
	static const bool bMoreSellers = FParse::Param(FCommandLine::Get(), TEXT("MoreSellers"));
	constexpr int32 MostLook = 3, MostWork = 2;
	// (Enough for those left behind to stay for whoever turns back, too.)
	static const bool bAhead = !FParse::Param(FCommandLine::Get(), TEXT("PriorSellers"));
	const int32 MostSell = bMoreSellers || bAhead ? 12 : 7;
	constexpr double FrontsM = 32., FrontsGoneCm = 4200.;
	const double SellersM = bMoreSellers ? SeenM : FrontsM;
	const auto OnThisFloor = [&](const FVector& AtM) { return FMath::Abs((Site.ToWorld(AtM)-Eye).Dot(Site.GetActorUpVector())) < 330.; };
	const auto Counts = [&](const int32 Place) -> int32* { return !Plan->Ours(Place) ? nullptr : Plan->Places()[Place].Kind == TEXT("repair") ? &Workers : &Lookers; };
	for (int32 I = Here.Num()-1; I >= 0; --I)
	{
		ASpaceNpc* Person = Here[I].Get();
		// Hurt, hired or gone elsewhere: they are no longer ours to look after.
		if (!Person || Person->Site != &Site || Person->bCrew || Person->bDismissed || Person->IsOutOfIt() || Person->ShipAboard())
		{
			if (Person) { Person->VisitPost = INDEX_NONE; }
			Here.RemoveAtSwap(I);
			continue;
		}
		if (FVector::DistSquared(Eye, Person->Feet()) > GoneCm*GoneCm && Person->Mood == ASpaceNpc::EMood::Calm
			&& !Person->InFocus() && !Person->InStreetTalk() && !Person->OnNeighbourWalk() && !Person->IsAway())
		{
			Person->ReleaseActiveSmartClaim();
			Site.People.RemoveSingle(Person);
			Here.RemoveAtSwap(I);
			Person->Destroy();
			continue;
		}
		const double Off = FVector::Dist(Eye, Person->Feet());
		// (Left behind at a stall: their goods are out of sight, and somebody else could be walking here instead.)
		if (const int32* Stall = Off > FrontsGoneCm && Person->bHasSmartClaim && Person->Mood == ASpaceNpc::EMood::Calm && !Person->InFocus() && !Person->InStreetTalk() && !Person->IsAway() ? PlaceOf.Find(Person->ActiveSmartClaim.SlotId) : nullptr;
			Stall && Plan->Ours(*Stall) && (Person->Feet()-Eye).GetSafeNormal().Dot(Ahead) < .3)
		{
			Person->ReleaseActiveSmartClaim();
			Site.People.RemoveSingle(Person);
			Here.RemoveAtSwap(I);
			Person->Destroy();
			continue;
		}
		// (Those left behind on the way here take nobody's room.)
		if (!bPriorCap && Off > (SeenM+12.)*100.) { continue; }
		Serving += Person->VisitPost != INDEX_NONE;
		const int32* Which = Person->bHasSmartClaim ? PlaceOf.Find(Person->ActiveSmartClaim.SlotId) : nullptr;
		if (int32* Sort = Which && Person->VisitPost == INDEX_NONE ? Counts(*Which) : nullptr) { ++*Sort; }
		else { Guests += Person->VisitPost == INDEX_NONE; }
		Close += Off < 1400.;
	}
	struct FNearby { double Rank; int32 Stop; };
	TArray<FNearby> Nearby;
	const uint32 Spell = static_cast<uint32>(Now/420.); // who is out changes every few minutes
	TArray<int32> Places;
	Plan->Nearby(ASpaceSite::SiteMetersFromLocalCm(Site.GetActorTransform().InverseTransformPositionNoScale(Eye), Site.bIsModularV2), SeenM+2.5, Places);
	double Lively = 0., Open = 0.;
	int32 Fronts = 0;
	for (const int32 P : Places)
	{
		if (!StopsOf.IsValidIndex(P) || StopsOf[P].IsEmpty()) { continue; }
		if (Plan->Ours(P))
		{
			const FVector& AtM = Stops[StopsOf[P][0]].EntryM;
			Fronts += Plan->Places()[P].Kind == TEXT("stall") && OnThisFloor(AtM) && FVector::DistSquared(Site.ToWorld(AtM), Eye) < FMath::Square(SellersM*100.);
			continue;
		}
		const double Level = Busy(Site, P);
		int32 Room = 0, Counters = 0;
		for (const int32 I : StopsOf[P]) { Counters += Stops[I].Use == EUse::Staff; Room += Stops[I].Use != EUse::Staff && Stops[I].Use != EUse::Queue; }
		Lively += Level*Room; Open += Counters > 0 ? FMath::Min(1., .35+Level) : 0.;
	}
	FRoom Most = RoomFor(Lively, Open);
	Lent.RemoveAll([Now](const double Until) { return Now > Until; });
	Most.Guests = FMath::Max(4, Most.Guests-Lent.Num());
	// By day nobody leaves their goods alone.
	const double Hour = Site.GetSiteTimeOfDayHours();
	const bool bDay = Hour > 7. && Hour < 21.;
	if (Fronts > 0) { Most.Staffed += FMath::Min(bDay ? Fronts : Fronts/4, bDay ? MostSell : 2); }
	for (const int32 P : Places) for (const int32 I : StopsOf.IsValidIndex(P) ? StopsOf[P] : TArray<int32>())
	{
		const FStop& Stop = Stops[I];
		const FVector Ray = Site.ToWorld(Stop.EntryM)-Eye;
		const double Metres = Ray.Size()*.01;
		if (Metres > SeenM || Metres < (bArrived ? 2.2 : 5.)) { continue; }
		if (Plan->Ours(Stop.Place) && (Metres > (Stop.Use == EUse::Staff ? SellersM : FrontsM) || !OnThisFloor(Stop.EntryM))) { continue; }
		const double Facing = FVector::DotProduct(Ray.GetSafeNormal(), Ahead);
		if (bPriorCap && !bArrived && Metres < 34. && Facing > .3) { continue; }
		if (const double* When = Shut.Find(Stop.Slot); When && Now < *When) { continue; }
		const bool bStaff = Stop.Use == EUse::Staff;
		const int32* Sort = bStaff ? nullptr : Counts(Stop.Place);
		if (bStaff ? Serving >= Most.Staffed : Sort ? *Sort >= (Sort == &Workers ? MostWork : MostLook) : Guests >= Most.Guests) { continue; }
		if (!bStaff && Metres < 14. && Close >= Most.Close+(Sort ? 3 : 0)) { continue; }
		// A place is lively or it is not, so that people sit together rather than one to a table.
		const double Level = Busy(Site, Stop.Place);
		if (!bStaff && (Roll(GetTypeHash(Stop.Place)+Spell*977u) > Level || (Plan->Places()[Stop.Place].Kind != TEXT("chatting") && Roll(static_cast<uint32>(Stop.Slot)*31u+Spell) > .78))) { continue; }
		if (Stop.Use == EUse::Queue && Roll(static_cast<uint32>(Stop.Slot)+Spell*7u) > .45) { continue; }
		if (!Free(Site, Stop) || !Served(Site, Stop)) { continue; }
		if (Lines.ContainsByPredicate([I](const FLine& Each) { return Each.Stop == I && !Each.In.IsEmpty(); })) { continue; } // (the next in line has it)
		Nearby.Add({FMath::Abs(16.-Metres)-Facing*15.-(bStaff ? 8. : 0.), I});
	}
	// (-PriorSellers: the first shops one came to had all the sellers there may be, for those were let go only 110 m further on, and every counter
	// down the street stood empty. They go along: whoever is left behind and out of sight makes room for the counter one is coming to.)
	const FVector Tall_ = Site.GetActorUpVector(), Down_ = FVector::VectorPlaneProject(Ahead, Tall_).GetSafeNormal();
	// What a seller there is worth to somebody who walks this way: on this street and not yet passed, best twenty metres on.
	const auto Worth = [&](const FVector& At)
	{
		const FVector To = At-Eye;
		const double Along = To.Dot(Down_)*.01, Side = FVector::VectorPlaneProject(To-Down_*To.Dot(Down_), Tall_).Size()*.01;
		if (FMath::Abs(To.Dot(Tall_)) > 330.) { return -100.; }
		return (Side < 13. ? 60. : 0.)-(Along < -4. ? 40.-2.*Along : FMath::Abs(Along-20.));
	};
	if (bAhead && bDay && !bArrived && Serving >= Most.Staffed)
	{
		FCollisionQueryParams Sight(FName(TEXT("SellerSight")), false, PC->GetPawn());
		const FStop* Need = nullptr;
		double Best = 20.;
		for (const int32 P : Places) for (const int32 I : StopsOf.IsValidIndex(P) ? StopsOf[P] : TArray<int32>())
		{
			const FStop& Stop = Stops[I];
			if (Stop.Use != EUse::Staff || !Free(Site, Stop) || (Shut.Contains(Stop.Slot) && Now < Shut[Stop.Slot])) { continue; }
			const FVector At = Site.ToWorld(Stop.EntryM);
			// (The cart before a shop is that shop's, see below.)
			if (Here.ContainsByPredicate([&](const TWeakObjectPtr<ASpaceNpc>& Each) { return Each.IsValid() && Each->VisitPost != INDEX_NONE && FVector::DistSquared(Each->FloorAt, At) < 340.*340.; })) { continue; }
			const double Mark = Worth(At), Off = FVector::Dist(At, Eye);
			if (Mark <= Best || Off < 500. || Off > SeenM*100.) { continue; }
			// (Only where they may be put now: nobody appears in plain sight.)
			FSpaceSmartObjectClaim Info;
			if (!Site.SmartObjects().GetSlotInfo(Stop.Slot, Info)) { continue; }
			const auto Sees = [&](const double High) { return !Site.GetWorld()->LineTraceTestByChannel(Eye, Info.EntryStandWorldCm+Tall_*High, ECC_Visibility, Sight); };
			if (Off < 5400. && (At-Eye).GetSafeNormal().Dot(Ahead) > .3 && (Sees(165.) || Sees(60.))) { continue; }
			if (Plan->Ours(P) && !OnFloor(Site, Info.EntryStandWorldCm)) { Shut.Add(Stop.Slot, Now+(Off < 3000. ? 900. : 5.)); continue; }
			Best = Mark; Need = &Stop;
		}
		int32 Goes = INDEX_NONE;
		double Least = Best-30.;
		for (int32 I = 0; Need && I < Here.Num(); ++I)
		{
			ASpaceNpc* Who = Here[I].Get();
			if (!Who || Who->VisitPost == INDEX_NONE || Who->Mood != ASpaceNpc::EMood::Calm || Who->InFocus() || Who->InStreetTalk() || Who->bInDialogue || Who->IsAway()) { continue; }
			const double Mark = Worth(Who->FloorAt), Off = FVector::Dist(Who->FloorAt, Eye);
			if (Mark >= Least || Off < 900.) { continue; }
			// (Whoever turns back after thirty metres finds the first shops as they were: on this street nobody goes nearer than 42 m, elsewhere only from behind a wall.
			//  Nobody goes in plain sight, and nobody leaves a customer standing.)
			const FVector To = Who->FloorAt-Eye;
			const bool bHere = FMath::Abs(To.Dot(Tall_)) < 330. && FVector::VectorPlaneProject(To-Down_*To.Dot(Down_), Tall_).Size() < 1300.;
			if (bHere && Off < 4200.) { continue; }
			const auto Seen = [&](const double High) { return !Site.GetWorld()->LineTraceTestByChannel(Eye, Who->FloorAt+Tall_*High, ECC_Visibility, Sight); };
			if ((Off < 4200. || To.GetSafeNormal().Dot(Ahead) > .3) && (Seen(165.) || Seen(90.))) { continue; }
			const FStop* Has = Stops.FindByPredicate([&](const FStop& Each) { return Each.Slot == Who->VisitPost; });
			if (Has && StopsOf[Has->Place].ContainsByPredicate([&](const int32 K) { return Stops[K].Use != EUse::Staff && !Free(Site, Stops[K]); })) { continue; }
			Least = Mark; Goes = I;
		}
		if (Goes != INDEX_NONE)
		{
			ASpaceNpc* Who = Here[Goes].Get();
			Who->ReleaseActiveSmartClaim();
			Site.People.RemoveSingle(Who);
			Here.RemoveAtSwap(Goes);
			Who->Destroy();
			--Serving;
			// (The room is for that counter, not for whichever comes first by the old order.)
			Nearby.RemoveAll([&](const FNearby& Each) { return Stops[Each.Stop].Use == EUse::Staff; });
			for (const int32 I : StopsOf[Need->Place]) { if (&Stops[I] == Need) { Nearby.Add({-1.e6, I}); } }
		}
	}
	else if (bAhead && !bArrived) { for (FNearby& Each : Nearby) { if (Stops[Each.Stop].Use == EUse::Staff) { Each.Rank = -100.-Worth(Site.ToWorld(Stops[Each.Stop].EntryM)); } } }
	Nearby.Sort([](const FNearby& A, const FNearby& B) { return A.Rank < B.Rank; });
	int32 Allow = bArrived ? 7 : 1, Tried = 0;
	for (const FNearby& Next : Nearby)
	{
		if (Allow <= 0 || ++Tried > (bArrived ? 24 : 12)) { break; }
		const FStop& Stop = Stops[Next.Stop];
		const bool bStaff = Stop.Use == EUse::Staff;
		int32* Sort = bStaff ? nullptr : Counts(Stop.Place);
		if (bStaff ? Serving >= Most.Staffed : Sort ? *Sort >= (Sort == &Workers ? MostWork : MostLook) : Guests >= Most.Guests) { continue; }
		FSpaceSmartObjectClaim Info;
		if (!Site.SmartObjects().GetSlotInfo(Stop.Slot, Info) || Info.ClaimHandle != INDEX_NONE) { continue; }
		const FVector Spot = Info.bHasSeatHip ? Info.SeatHipWorldCm : Info.EntryStandWorldCm;
		const double Off = FVector::Dist(Eye, Spot);
		if (!bStaff && Off < 1400. && Close >= Most.Close+(Sort ? 3 : 0)) { continue; }
		// (A model may hang on a wall with nothing to stand on before it.)
		if (Plan->Ours(Stop.Place) && !OnFloor(Site, Info.EntryStandWorldCm)) { Shut.Add(Stop.Slot, Now+(Off < 3000. ? 900. : 5.)); continue; }
		// (The cart before a shop is that shop's: one of them sees to both.)
		if (bStaff && Plan->Ours(Stop.Place) && Here.ContainsByPredicate([&](const TWeakObjectPtr<ASpaceNpc>& Each) { return Each.IsValid() && Each->VisitPost != INDEX_NONE && FVector::DistSquared(Each->FloorAt, Spot) < 340.*340.; })) { continue; }
		// Nobody appears in plain sight. Behind a wall is not in sight.
		if (!bPriorCap && !bArrived && Off < (bAhead && bStaff ? 5400. : 3400.) && FVector::DotProduct((Spot-Eye).GetSafeNormal(), Ahead) > .3)
		{
			const FVector Tall = Site.GetActorUpVector();
			FCollisionQueryParams Sight(FName(TEXT("PatronSight")), false, PC->GetPawn());
			const auto Seen = [&](const double High) { return !Site.GetWorld()->LineTraceTestByChannel(Eye, Info.EntryStandWorldCm+Tall*High, ECC_Visibility, Sight); };
			if (Seen(165.) || Seen(60.)) { continue; }
		}
		// (In the rain nobody sits down without something overhead. An awning over a stall cannot be felt, so whoever buys there may.)
		if (Info.bHasSeatHip && SpaceDailyRain::Falls() && !SpaceDailyRain::Roofed(*Site.GetWorld(), Spot-Site.GetActorUpVector()*45., Site.GetActorUpVector())) { continue; }
		if (Site.People.ContainsByPredicate([&Spot](const TObjectPtr<AActor>& Actor)
			{
				const ASpaceNpc* Other = Cast<ASpaceNpc>(Actor.Get());
				return IsValid(Other) && FVector::DistSquared(Spot, Other->GetActorLocation()) < 95.*95.;
			})) { continue; }
		// A cafe is full of townspeople and of people off shift. A pilot in a pressure suit is the exception.
		static const TCHAR* Roles[] = {TEXT("citizen"), TEXT("traveller"), TEXT("citizen"), TEXT("worker"), TEXT("traveller"), TEXT("merchant"),
			TEXT("citizen"), TEXT("worker"), TEXT("mechanic"), TEXT("citizen"), TEXT("traveller"), TEXT("pilot")};
		const uint32 Looks = (static_cast<uint32>(Next.Stop)+Spell*7919u+101u)*2654435761u;
		ASpaceNpc* Person = Site.GetWorld()->SpawnActor<ASpaceNpc>();
		if (!Person) { break; }
		// (At a dock cart and at a repair it is those whose work it is.)
		static const TCHAR* Hands[] = {TEXT("worker"), TEXT("cargo_loader"), TEXT("mechanic")};
		const FString& Kind = Plan->Places()[Stop.Place].Kind;
		const bool bWork = !bPriorCap && (Kind == TEXT("haul") || Kind == TEXT("repair"));
		Person->Stand(bStaff ? TEXT("merchant") : bWork ? Hands[Looks%UE_ARRAY_COUNT(Hands)] : Roles[Looks%UE_ARRAY_COUNT(Roles)], Looks, Info.EntryStandWorldCm, Info.FacingWorld, Site.GetActorUpVector(), -1, true);
		Person->Settle(&Site, -1, true);
		if (!Person->OccupySmartSlotImmediate(Stop.Slot, bStaff ? 900. : Sort == &Lookers ? 16.+Person->Chance()*40. : 40.+Person->Chance()*150.))
		{
			UE_LOG(LogTemp, Display, TEXT("[patrons] no room at %s for %s"), *Plan->Places()[Stop.Place].Id, bStaff ? TEXT("staff") : Info.bHasSeatHip ? TEXT("a seat") : TEXT("a customer"));
			Shut.Add(Stop.Slot, Now+600.);
			Person->Destroy();
			continue;
		}
		static const bool bPriorHolds = FParse::Param(FCommandLine::Get(), TEXT("PriorDaily"));
		Person->ActiveScheduleDecision.SuggestedHeldProp = bPriorHolds ? Holds(Plan->Places()[Stop.Place].Kind, Info.bHasSeatHip, Looks) : NAME_None;
		Person->VisitPost = bStaff ? Stop.Slot : INDEX_NONE;
		Person->bOnWalks = !bStaff;
		Serving += bStaff; Close += Off < 1400.;
		if (Sort) { ++*Sort; } else { Guests += !bStaff; }
		Site.People.Add(Person);
		Here.Add(Person);
		--Allow;
	}
	if (!bPriorCap && (bJust || Now > SaidAt+30.))
	{
		SaidAt = Now;
		UE_LOG(LogTemp, Display, TEXT("[patrons] %d places near, liveliness %.1f: %d of %d guests, %d of %d staff, %d close; %d at the goods, %d at work, %d stalls"), Places.Num(), Lively, Guests, Most.Guests, Serving, Most.Staffed, Close, Lookers, Workers, Fronts);
	}
	UpdateRounds(Site, Eye, Ahead, bArrived);
	UpdateLines(Site, Eye, Ahead, bArrived);
}

bool FSpaceQuarterPatrons::Lend(ASpaceSite& Site, const FVector& Eye, TFunctionRef<bool(const FVector&)> Unseen)
{
	// (Twenty sat and stood in rooms nobody looked into, and there was nobody left to send into the street.)
	if (!Site.GetWorld() || Lent.Num() >= 12) { return false; }
	int32 Which = INDEX_NONE;
	double Far = 1000.*1000.;
	for (int32 I = 0; I < Here.Num(); ++I)
	{
		const ASpaceNpc* Who = Here[I].Get();
		if (!Who || Who->VisitPost != INDEX_NONE || Who->bCrew || Who->Mood != ASpaceNpc::EMood::Calm || Who->IsOutOfIt() || Who->IsAway() || Who->bInDialogue || Who->InFocus() || Who->InStreetTalk() || Who->OnNeighbourWalk()
			|| (Who->Daily && (Who->Daily->Company() || Who->Daily->Errand)) || InLine(*Who) || Rounds.ContainsByPredicate([&](const FRound& Each) { return Each.Who.Get() == Who; })) { continue; }
		if (const double D = FVector::DistSquared(Who->Feet(), Eye); D > Far && Unseen(Who->Feet())) { Far = D; Which = I; }
	}
	if (Which == INDEX_NONE) { return false; }
	ASpaceNpc* Who = Here[Which].Get();
	Who->ReleaseActiveSmartClaim();
	Site.People.RemoveSingle(Who);
	Here.RemoveAtSwap(Which);
	Who->Destroy();
	Lent.Add(Site.GetWorld()->GetTimeSeconds()+45.);
	return true;
}

bool FSpaceQuarterPatrons::Resume(ASpaceNpc& Person)
{
	if (!Person.Site) { return false; }
	if (Person.Site->Patrons() && Person.Site->Patrons()->NextRound(Person)) { return true; }
	if (Person.VisitPost != INDEX_NONE)
	{
		FSpaceSmartObjectClaim Info;
		if (Person.Site->SmartObjects().GetSlotInfo(Person.VisitPost, Info)
			&& FVector::DistSquared(Info.EntryStandWorldCm, Person.FloorAt) < 60.*60. && Person.OccupySmartSlotImmediate(Person.VisitPost, 900.)) { return true; }
		Person.VisitPost = INDEX_NONE;
	}
	TArray<FVector> Rest = MoveTemp(Person.VisitRest);
	Person.VisitRest.Reset();
	// Chased off, or called away: the way they were on is no longer theirs.
	if (Rest.IsEmpty() || FVector::DistSquared(Person.FloorAt, Rest[0]) > 260.*260.) { return false; }
	const FVector Goal = Rest.Last();
	Person.Begin(ASpaceNpc::EErrand::Browse, Goal, 2.+Person.Chance()*6., INDEX_NONE, &Rest);
	return true;
}

void FSpaceQuarterPatrons::Divert(ASpaceNpc& Person) const
{
	using namespace SpaceQuarterPatrons;
	ASpaceSite* Site = Person.Site;
	if (Stops.IsEmpty() || !Site || Person.Errand != ASpaceNpc::EErrand::Browse || Person.Way.IsEmpty() || Person.bHasSmartClaim) { return; }
	if (Person.Chance() > .55) { return; }
	const FVector Up = Person.Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	struct FChoice { const FStop* Stop; FNear On; };
	TArray<FChoice> Choices;
	TArray<int32> Around;
	Plan->Nearby(ASpaceSite::SiteMetersFromLocalCm(Site->GetActorTransform().InverseTransformPositionNoScale(Person.FloorAt), Site->bIsModularV2), 88., Around);
	for (const int32 P : Around) for (const int32 I : StopsOf.IsValidIndex(P) ? StopsOf[P] : TArray<int32>())
	{
		const FStop& Stop = Stops[I];
		if (Stop.Use == EUse::Staff) { continue; }
		// (Nor out of turn, where others wait in line.)
		if (Lines.ContainsByPredicate([&](const FLine& Each) { return Stops[Each.Stop].Place == Stop.Place; })) { continue; }
		if (Stop.Use == EUse::Seat && Person.Daily && Person.Daily->Laden()) { continue; }
		const FVector To = Site->ToWorld(Stop.EntryM);
		if (FVector::DistSquared(To, Person.FloorAt) > 8600.*8600.) { continue; }
		const FNear On = Nearest(Person.FloorAt, Person.Way, To);
		// (To a window or a cart it is a few steps across; and a machine is for those whose trade it is.)
		const bool bOurs = Plan->Ours(Stop.Place);
		if (bOurs && Plan->Places()[Stop.Place].Kind == TEXT("repair") && Person.RawRole != TEXT("mechanic") && Person.RawRole != TEXT("worker") && Person.RawRole != TEXT("engineer")) { continue; }
		if (On.Gap > (bOurs ? 420. : 135.) || On.Along < 350. || FMath::Abs((To-On.At).Dot(Up)) > 25. || !Free(*Site, Stop) || !Served(*Site, Stop)) { continue; }
		if (Person.Chance() > Busy(*Site, Stop.Place)) { continue; }
		if (Stop.Use == EUse::Seat && SpaceDailyRain::Falls() && !SpaceDailyRain::Roofed(*Site->GetWorld(), To, Up)) { continue; }
		Choices.Add({&Stop, On});
	}
	if (Choices.IsEmpty()) { return; }
	// (Whoever goes about with a cup would rather sit down with it.)
	if (FSpaceDailyLife::CupToSeat() && Person.Daily && Person.Daily->WithCup() && Choices.ContainsByPredicate([](const FChoice& Each) { return Each.Stop->Use == EUse::Seat; })) { Choices.RemoveAll([](const FChoice& Each) { return Each.Stop->Use != EUse::Seat; }); }
	const FChoice& Pick = Choices[FMath::Min(Choices.Num()-1, static_cast<int32>(Person.Chance()*Choices.Num()))];
	if (Plan->Ours(Pick.Stop->Place) && !OnFloor(*Site, Site->ToWorld(Pick.Stop->EntryM))) { return; }
	FSpaceSmartObjectClaim Claim;
	if (!Site->SmartObjects().ClaimSlotById(Pick.Stop->Slot, Person.SmartClaimantId, Claim, false)) { return; }
	// From the walk to the place itself: a step or two, with nothing standing in it.
	const FVector Centre = Up*94.;
	FCollisionQueryParams Query(FName(TEXT("PatronStep")), false, &Person);
	FVector Floor;
	if (Person.FloorUnder(Claim.EntryStandWorldCm, Floor) && FMath::Abs((Floor-Claim.EntryStandWorldCm).Dot(Up)) < 30.) { Claim.EntryStandWorldCm = Floor; }
	// A stool is come at from the plan's own place in the row, so that the last step is straight towards it.
	FVector Row = Site->ToWorld(Pick.Stop->EntryM);
	Row += Up*(Claim.EntryStandWorldCm-Row).Dot(Up);
	const bool bRow = Claim.bHasSeatHip && FVector::DistSquared(Row, Claim.EntryStandWorldCm) > 25.*25.;
	const auto Blocked = [&](const FVector& From, const FVector& To)
	{
		return FVector::DistSquared(From, To) > 25. && Site->GetWorld()->SweepTestByChannel(From+Centre, To+Centre,
			FQuat::FindBetweenNormals(FVector::UpVector, Up), ECC_Pawn, FCollisionShape::MakeCapsule(22.f, 70.f), Query);
	};
	if (bRow ? Blocked(Pick.On.At, Row) || Blocked(Row, Claim.EntryStandWorldCm) : Blocked(Pick.On.At, Claim.EntryStandWorldCm))
	{
		Site->SmartObjects().ReleaseClaim(Claim.ClaimHandle, Person.SmartClaimantId);
		return;
	}
	TArray<FVector> Route, Rest;
	for (int32 I = 0; I < Pick.On.Leg; ++I) { Route.Add(Person.Way[I]); }
	Route.Add(Pick.On.At);
	if (bRow) { Route.Add(Row); }
	Route.Add(Claim.EntryStandWorldCm);
	Rest.Add(Pick.On.At);
	for (int32 I = Pick.On.Leg; I < Person.Way.Num(); ++I) { Rest.Add(Person.Way[I]); }
	const double Dwell = Claim.bHasSeatHip ? 35.+Person.Chance()*70. : 14.+Person.Chance()*26.;
	Send(Person, *Pick.Stop, MoveTemp(Claim), MoveTemp(Route), MoveTemp(Rest), Dwell);
}

void FSpaceQuarterPatrons::Send(ASpaceNpc& Person, const FStop& Stop, FSpaceSmartObjectClaim&& Claim, TArray<FVector>&& Route, TArray<FVector>&& Rest, const double Dwell) const
{
	Person.Site->ScheduleDirector().EvaluateNpc(Person.RoutineProfile, Person.Site->GetSiteTimeOfDayHours(), Person.ActiveScheduleDecision);
	const FString& Kind = Plan->Places()[Stop.Place].Kind;
	Person.ActiveScheduleDecision.SuggestedHeldProp = Holds(Kind, Claim.bHasSeatHip, static_cast<uint32>(Person.SmartClaimantId));
	Person.SmartDwellLeft = Dwell;
	Person.SmartHandIKBlend = 0.f;
	Person.Errand = ASpaceNpc::EErrand::SmartObject;
	Person.ErrandAt = Claim.EntryStandWorldCm;
	Person.ErrandFace = Claim.FacingWorld;
	Person.ErrandFor = Person.SmartDwellLeft;
	Person.ActiveSmartClaim = MoveTemp(Claim);
	Person.bHasSmartClaim = true;
	Person.bArrivedAtSmartSlot = Person.bThere = false;
	Person.Way = MoveTemp(Route);
	Person.VisitRest = MoveTemp(Rest);
	Person.StuckFor = 0.;
}

ASpaceNpc* FSpaceQuarterPatrons::Bring(ASpaceSite& Site, const FVector& SeatM, const double Dwell)
{
	using namespace SpaceQuarterPatrons;
	const FVector Up = Site.GetActorUpVector(), Want = Site.ToWorld(SeatM);
	const FStop* Stop = nullptr;
	FSpaceSmartObjectClaim Info;
	double Best = 90.*90.;
	for (const FStop& Each : Stops)
	{
		FSpaceSmartObjectClaim Seat;
		if (Each.Use != EUse::Seat || !Site.SmartObjects().GetSlotInfo(Each.Slot, Seat)) { continue; }
		if (const double Gap = FVector::DistSquared(Seat.SeatHipWorldCm, Want); Gap < Best) { Best = Gap; Stop = &Each; Info = Seat; }
	}
	if (!Stop) { UE_LOG(LogTemp, Display, TEXT("[patrons] nobody sent in: no seat known there")); return nullptr; }
	for (int32 I = Here.Num()-1; I >= 0; --I)
	{
		ASpaceNpc* Sitter = Here[I].Get();
		if (!Sitter || !Sitter->bHasSmartClaim || Sitter->ActiveSmartClaim.SlotId != Stop->Slot) { continue; }
		Site.People.Remove(Sitter);
		Here.RemoveAtSwap(I);
		Sitter->Destroy();
	}
	FVector Row = Site.ToWorld(Stop->EntryM);
	Row += Up*(Info.EntryStandWorldCm-Row).Dot(Up);
	const FVector Out = FVector::VectorPlaneProject(Info.EntryStandWorldCm-Info.SeatHipWorldCm, Up).GetSafeNormal();
	const FVector From = Row+Out*190.;
	ASpaceNpc* Person = Site.GetWorld()->SpawnActor<ASpaceNpc>();
	if (!Person) { return nullptr; }
	Person->Stand(TEXT("meridian_citizen_a"), 20261222u, From, Out*-1., Up, -1, true);
	Person->Settle(&Site, -1, true);
	if (Person->SmartClaimantId <= 0) { Person->SmartClaimantId = 50000000+Stop->Slot; } // (clear of the ones handed out)
	FSpaceSmartObjectClaim Claim;
	if (!Site.SmartObjects().ClaimSlotById(Stop->Slot, Person->SmartClaimantId, Claim, false)) { UE_LOG(LogTemp, Display, TEXT("[patrons] nobody sent in: the seat is spoken for")); Person->Destroy(); return nullptr; }
	Site.People.Add(Person);
	Here.Add(Person);
	TArray<FVector> Route{Row, Claim.EntryStandWorldCm}, Rest{Row, From};
	Send(*Person, *Stop, MoveTemp(Claim), MoveTemp(Route), MoveTemp(Rest), Dwell);
	return Person;
}

int32 FSpaceQuarterPatrons::PeopleNear(const ASpaceSite& Site, const FVector& Eye, const double RangeCm, int32& Seated, int32& Serving) const
{
	Seated = Serving = 0;
	int32 Count = 0;
	for (const auto& Actor : Site.People)
	{
		const ASpaceNpc* Person = Cast<ASpaceNpc>(Actor.Get());
		if (!IsValid(Person) || !Person->bHasSmartClaim || !Person->bArrivedAtSmartSlot || FVector::DistSquared(Eye, Person->Feet()) > RangeCm*RangeCm) { continue; }
		const FStop* Stop = Stops.FindByPredicate([&](const FStop& Each) { return Each.Slot == Person->ActiveSmartClaim.SlotId; });
		if (!Stop) { continue; }
		++Count;
		Seated += Stop->Use == FSpaceQuarterActivity::EUse::Seat;
		Serving += Stop->Use == FSpaceQuarterActivity::EUse::Staff;
	}
	return Count;
}
