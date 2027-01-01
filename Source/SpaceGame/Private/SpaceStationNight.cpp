#include "SpaceStationNight.h"

#include "Algo/AnyOf.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SpaceEyeReading.h"
#include "SpaceSite.h"

namespace
{
	/** In the station's metres; half the cone in degrees; what it gives where it is aimed, in lux (the sun gives a hundred thousand). */
	struct FFlood { FVector AtM, AimM; float Half, Lux; bool bWarm; };

	/**
	 * Where people work outside: small lamps on short brackets that rake along the hull, so that plates and steps show and the dark between the pools
	 * stays dark. Placed on the real surfaces; whoever moves a hull moves these.
	 */
	const FFlood Work[] =
	{
		{FVector(292.0, -44.0, -17.9), FVector(279.0, -44.0, -16.2), 34.f, 36000.f, false},	// belly, south hull, bow
		{FVector(248.0, -44.0, -17.9), FVector(235.0, -44.0, -16.2), 34.f, 36000.f, false},	// belly, south hull, middle
		{FVector(196.0, -44.0, -15.4), FVector(208.0, -44.0, -15.1), 34.f, 36000.f, true},	// belly, south hull, stern
		{FVector(296.0, 44.0, -16.8), FVector(283.0, 44.0, -16.2), 34.f, 36000.f, true},	// belly, north hull, bow
		{FVector(240.0, 44.0, -17.9), FVector(253.0, 44.0, -16.2), 34.f, 36000.f, false},	// belly, north hull, middle
		{FVector(194.0, 44.0, -13.6), FVector(206.0, 44.0, -13.0), 34.f, 36000.f, false},	// belly, north hull, stern
		{FVector(222.0, 63.6, 10.0), FVector(222.0, 63.9, 2.0), 40.f, 30000.f, false},	// hatch, north hull, stern
		{FVector(259.0, 63.0, 10.0), FVector(259.0, 63.9, 2.0), 40.f, 30000.f, true},	// hatch, north hull, middle
		{FVector(296.0, 63.0, 10.0), FVector(296.0, 63.9, 2.0), 40.f, 30000.f, false},	// hatch, north hull, bow
		{FVector(259.0, -63.0, 10.0), FVector(259.0, -63.9, 2.0), 40.f, 30000.f, true},	// hatch, south hull, middle
		{FVector(296.0, -63.0, 10.0), FVector(296.0, -63.9, 2.0), 40.f, 30000.f, false},	// hatch, south hull, bow
		{FVector(272.0, -24.6, -7.0), FVector(253.0, -25.9, -7.0), 30.f, 26000.f, false},	// clamp, south, middle
		{FVector(324.0, 28.7, -7.0), FVector(305.0, 27.2, -7.0), 30.f, 26000.f, false},	// clamp, north, bow
		{FVector(221.0, 24.7, -7.0), FVector(202.0, 27.0, -7.0), 30.f, 26000.f, true},	// clamp, north, stern
		{FVector(228.0, -30.0, 15.5), FVector(228.0, -41.0, 16.2), 34.f, 36000.f, false},	// container deck
		{FVector(318.0, -106.0, 1.6), FVector(318.0, -106.0, -20.8), 42.f, 30000.f, false},	// dry dock, stern
		{FVector(368.0, -106.0, 5.2), FVector(368.0, -106.0, -20.8), 42.f, 30000.f, true},	// dry dock, bow
		{FVector(430.0, 85.1, 11.0), FVector(417.0, 103.0, -1.3), 42.f, 30000.f, false},	// cargo racks
		{FVector(434.0, 86.9, 0.0), FVector(434.0, 82.5, 9.0), 34.f, 26000.f, true},	// tower at the berth
		{FVector(468.0, 71.0, -35.1), FVector(483.0, 71.0, -33.4), 34.f, 36000.f, false},	// under the berth, inner
		{FVector(520.0, 71.0, -35.1), FVector(535.0, 71.0, -33.4), 34.f, 36000.f, true},	// under the berth, middle
		{FVector(590.0, 71.0, -35.1), FVector(575.0, 71.0, -33.4), 34.f, 36000.f, false},	// under the berth, outer
		{FVector(-300.0, -14.0, -19.5), FVector(-300.0, -1.0, -17.8), 34.f, 36000.f, false},	// dock mouth, sill
		{FVector(-190.0, 0.0, 6.6), FVector(-178.0, 0.0, 5.1), 34.f, 36000.f, true},	// west yard
		{FVector(145.9, 156.5, -10.3), FVector(134.7, 166.3, -8.8), 36.f, 34000.f, true},	// under the ring, 47 degrees
		{FVector(100.5, 189.0, -10.3), FVector(87.0, 195.5, -8.8), 36.f, 34000.f, true},	// under the ring, 62 degrees
		{FVector(37.2, 210.7, -12.1), FVector(22.4, 212.8, -8.8), 36.f, 34000.f, false},	// under the ring, 80 degrees
		{FVector(-40.8, 210.1, -12.1), FVector(-55.4, 206.7, -9.8), 36.f, 34000.f, true},	// under the ring, 101 degrees
		{FVector(145.9, -156.5, -10.3), FVector(134.7, -166.3, -8.8), 36.f, 34000.f, true},	// under the ring, -47 degrees
		{FVector(100.5, -189.0, -10.3), FVector(87.0, -195.5, -8.8), 36.f, 34000.f, true},	// under the ring, -62 degrees
		{FVector(37.2, -210.7, -12.1), FVector(22.4, -212.8, -8.8), 36.f, 34000.f, false},	// under the ring, -80 degrees
		{FVector(-40.8, -210.1, -12.1), FVector(-55.4, -206.7, -9.8), 36.f, 34000.f, true},	// under the ring, -101 degrees
	};

	TArray<FFlood> Floods()
	{
		TArray<FFlood> Out;
		// Up the tower from the roof of the hub, one ring low and wide, one high and narrow.
		for (int32 Which = 0; Which < 6; ++Which)
		{
			const double Turn = UE_DOUBLE_TWO_PI*(Which+.5)/6.;
			const FVector Way(FMath::Cos(Turn), FMath::Sin(Turn), 0.);
			Out.Add({Way*60.+FVector(0., 0., 40.), Way*18.+FVector(0., 0., 95.), 30.f, 6000.f, true});
			Out.Add({Way*64.+FVector(0., 0., 40.), Way*18.+FVector(0., 0., 215.), 13.f, 5000.f, true});
		}
		Out.Append(Work, UE_ARRAY_COUNT(Work));
		// Whole fronts out of the sun, so that the station shows its size (-PriorStationFloods: without them).
		static const bool bFronts = !FParse::Param(FCommandLine::Get(), TEXT("PriorStationFloods"));
		if (!bFronts) { return Out; }
		const auto Round = [&](const double R, const double Z, const double AimR, const double AimZ, const float Half, const float Lux, const bool bWarm, std::initializer_list<double> Degrees)
		{
			for (const double Each : Degrees)
			{
				const double Turn = FMath::DegreesToRadians(Each);
				const FVector Way(FMath::Cos(Turn), FMath::Sin(Turn), 0.);
				Out.Add({Way*R+FVector(0., 0., Z), Way*AimR+FVector(0., 0., AimZ), Half, Lux, bWarm});
			}
		};
		Round(158., 16., 46., 92., 17.f, 17000.f, true, {52., 100., 190., 260., 308.});	// the tower's lower tiers, from the inner edge of the ring
		// (The upper tiers from the same edge at half the strength: they are to be there, not to compete.)
		Round(158., 16., 38., 222., 10.f, 8500.f, true, {76., 145., 225., 284., 334.});
		Round(158., 16., 33., 294., 9.f, 8500.f, true, {52., 120., 190., 260., 330.});
		Round(158., 16., 30., 357., 8.f, 7000.f, true, {20., 90., 165., 240., 310.});
		Round(33., 168., 19., 192., 42.f, 26000.f, true, {35., 155., 275.});	// its bare necks, from the roofs under them
		Round(27., 242., 19., 272., 40.f, 26000.f, true, {35., 155., 275.});
		Round(22., 316., 17.5, 332., 42.f, 22000.f, true, {35., 155., 275.});
		Round(166., 13., 204., 24., 50.f, 30000.f, true, {20., 65., 110., 155., 200., 245., 290., 335.});	// the houses on the ring, from its inner edge
		Round(22., -54., 6., -92., 24.f, 40000.f, false, {0., 120., 240.});	// down the mast, from the hub
		Out.Add({FVector(470., 112., -4.), FVector(441., 92., 8.), 34.f, 40000.f, false});	// the control tower, from the landing deck
		Out.Add({FVector(470., 52., -4.), FVector(441., 72., 8.), 34.f, 40000.f, false});
		return Out;
	}

	struct FLit
	{
		TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> Panes;
		TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> Bulbs;
		TArray<TWeakObjectPtr<USpotLightComponent>> Lamps;
		TArray<float> Candela;
		double WaitS = 0.;
		float Told = -1.f;
	};
	TMap<TWeakObjectPtr<ASpaceSite>, FLit> Stations;

	float Given(const TCHAR* Name, float Else) { FParse::Value(FCommandLine::Get(), Name, Else); return Else; }

	/** Under the landing deck: a marker at both ends of each rib and pairs of small lit hatches on the keel between them. Something to see, no lamps. */
	void MarkDeck(ASpaceSite& Site, FLit& Lit, UMaterialInterface* Glow)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		if (!Cube || !Glow) { return; }
		const auto Kind = [&](const FLinearColor& Colour, const float Strength)
		{
			auto* Marks = NewObject<UInstancedStaticMeshComponent>(&Site);
			Marks->SetupAttachment(Site.GetRootComponent());
			Marks->SetMobility(EComponentMobility::Movable);
			Marks->SetStaticMesh(Cube);
			Marks->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Marks->SetCastShadow(false);
			Marks->SetCullDistances(200000, 250000);
			auto* Own = UMaterialInstanceDynamic::Create(Glow, Marks);
			Own->SetVectorParameterValue(TEXT("EmissiveColor"), Colour);
			Own->SetScalarParameterValue(TEXT("EmissiveStrength"), Strength);
			Marks->SetMaterial(0, Own);
			Marks->RegisterComponent();
			Lit.Bulbs.Add(Own);
			return Marks;
		};
		auto* Ribs = Kind(FLinearColor(1.f, .62f, .28f), 9.f);
		auto* Hatches = Kind(FLinearColor(.86f, .93f, 1.f), 7.f);
		const FQuat Way = FRotationMatrix::MakeFromXZ(Site.ToWorld(FVector(1., 0., 0.))-Site.ToWorld(FVector::ZeroVector),
			Site.ToWorld(FVector(0., 0., 1.))-Site.ToWorld(FVector::ZeroVector)).ToQuat();
		const FVector2D Ends[] = {{116., -20.47}, {103.5, -29.72}, {39.5, -30.09}, {27., -20.84}};
		for (int32 Rib = 0; Rib < 10; ++Rib)
		{
			const double X = 457.+15.75*Rib;
			for (const FVector2D& End : Ends) { Ribs->AddInstance(FTransform(Way, Site.ToWorld(FVector(X, End.X, End.Y)), FVector(.35, 1.3, .12)), true); }
			for (const int32 Y : {96, 47})
			{
				for (const int32 Second : {0, 1})
				{
					// (One in seven is shut, or it would be a string of pearls.)
					if (Rib == 9 || (Rib*5+Y+Second)%7 == 0) { continue; }
					Hatches->AddInstance(FTransform(Way, Site.ToWorld(FVector(X+7.9+(Second ? 1.1 : -1.1), Y, -33.46)), FVector(1.3, .7, .12)), true);
				}
			}
		}
		UE_LOG(LogTemp, Display, TEXT("[station night] %d markers and %d hatches under the landing deck"), Ribs->GetInstanceCount(), Hatches->GetInstanceCount());
	}

	void Fit(ASpaceSite& Site, FLit& Lit)
	{
		UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/PBR/M_StationWindow.M_StationWindow"));
		if (!Paint) { UE_LOG(LogTemp, Warning, TEXT("[station night] the paint of the windows is not in this game: they stay as they are")); }
		TInlineComponentArray<UHierarchicalInstancedStaticMeshComponent*> Pieces(&Site);
		for (UHierarchicalInstancedStaticMeshComponent* Piece : Pieces)
		{
			const FString Mesh = GetNameSafe(Piece->GetStaticMesh());
			// (Not the rooms: only what stands outside.)
			const bool bHotel = Mesh == TEXT("SM_od01_hotel"), bFlats = Mesh == TEXT("SM_od01_cabins");
			if (!Paint || !(bHotel || bFlats || Mesh.StartsWith(TEXT("SM_orb6_")))) { continue; }
			UMaterialInstanceDynamic* Own = nullptr;
			for (int32 Slot = 0; Slot < Piece->GetNumMaterials(); ++Slot)
			{
				const FString Look = GetNameSafe(Piece->GetMaterial(Slot));
				if (Look != TEXT("MI_Emissive_WarmWindow") && Look != TEXT("MI_Emissive_WarmLantern")) { continue; }
				if (!Own)
				{
					// (A flat goes dark as a whole only if the paint knows how high the floors of this piece are.)
					Own = UMaterialInstanceDynamic::Create(Paint, Piece);
					Own->SetScalarParameterValue(TEXT("FloorCm"), bHotel ? 393.2f : bFlats ? 254.1f : 420.f);
					Own->SetScalarParameterValue(TEXT("FloorBase"), bHotel ? 503.f : bFlats ? 72.f : 0.f);
					Lit.Panes.Add(Own);
				}
				Piece->SetMaterial(Slot, Own);
			}
		}
		UStaticMesh* Head = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
		UMaterialInterface* Glow = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/PBR/M_SpaceGame_Emissive.M_SpaceGame_Emissive"));
		MarkDeck(Site, Lit, Glow);
		const int32 Tower = 12;
		int32 Number = 0;
		for (const FFlood& Each : Floods())
		{
			const FVector At = Site.ToWorld(Each.AtM), Way = Site.ToWorld(Each.AimM)-At;
			auto* Lamp = NewObject<USpotLightComponent>(&Site);
			Lamp->SetupAttachment(Site.GetRootComponent());
			Lamp->SetMobility(EComponentMobility::Movable);
			Lamp->SetWorldLocationAndRotation(At, Way.Rotation());
			Lamp->SetIntensityUnits(ELightUnits::Candelas);
			Lamp->SetIntensity(0.f);
			Lamp->SetAttenuationRadius(static_cast<float>(Way.Size()*2.2));
			Lamp->SetInnerConeAngle(Each.Half*.05f);
			Lamp->SetOuterConeAngle(Each.Half);
			Lamp->SetSourceRadius(50.f);
			Lamp->SetLightColor(Each.bWarm ? FLinearColor(1.f, .80f, .58f) : FLinearColor(.86f, .93f, 1.f));
			Lamp->SetVolumetricScatteringIntensity(0.f);
			// (Without shadows they came through the hull into the rooms behind it.)
			Lamp->SetCastShadows(true);
			const bool bSmall = Number++ >= Tower;
			Lamp->MaxDrawDistance = bSmall ? 160000.f : 250000.f;
			Lamp->MaxDistanceFadeRange = 40000.f;
			Lamp->RegisterComponent();
			if (bSmall && Head && Glow)
			{
				// The lamp itself: half a metre of glowing glass, or the light would come from nowhere.
				auto* Bulb = NewObject<UStaticMeshComponent>(&Site);
				Bulb->SetupAttachment(Site.GetRootComponent());
				Bulb->SetMobility(EComponentMobility::Movable);
				Bulb->SetStaticMesh(Head);
				Bulb->SetWorldLocation(At);
				Bulb->SetWorldScale3D(FVector(.45));
				Bulb->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Bulb->SetCastShadow(false);
				Bulb->SetCullDistance(160000.f);
				auto* Own = UMaterialInstanceDynamic::Create(Glow, Bulb);
				Own->SetVectorParameterValue(TEXT("EmissiveColor"), Each.bWarm ? FLinearColor(1.f, .80f, .58f) : FLinearColor(.86f, .93f, 1.f));
				Own->SetScalarParameterValue(TEXT("EmissiveStrength"), 60.f);
				Bulb->SetMaterial(0, Own);
				Bulb->RegisterComponent();
				Lit.Bulbs.Add(Own);
			}
			Lit.Lamps.Add(Lamp);
			Lit.Candela.Add(static_cast<float>(Each.Lux*Way.SizeSquared()*1.e-4));
		}
		UE_LOG(LogTemp, Display, TEXT("[station night] %d paints of windows, %d floodlights"), Lit.Panes.Num(), Lit.Lamps.Num());
	}
}

void FSpaceStationNight::Tick(ASpaceSite& Site, const double Dt)
{
	static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorStationNight"));
	// (Highport's own plan only: the lamps stand on its hulls. "station" is the plan from before.)
	if (!bOn || Site.SiteName() != TEXT("orbit_highport") || Site.IsHidden()) { return; }
	FLit* Lit = Stations.Find(&Site);
	if (Lit && (Lit->WaitS -= Dt) > 0.) { return; }
	if (!Lit)
	{
		// (Its pieces come one after another: the windows are looked for once the flats stand.)
		TInlineComponentArray<UHierarchicalInstancedStaticMeshComponent*> Pieces(&Site);
		if (!Algo::AnyOf(Pieces, [](const auto* Piece) { return GetNameSafe(Piece->GetStaticMesh()) == TEXT("SM_od01_cabins"); })) { return; }
		for (auto It = Stations.CreateIterator(); It; ++It) { if (!It.Key().IsValid()) { It.RemoveCurrent(); } }
		Lit = &Stations.Add(&Site);
		Fit(Site, *Lit);
	}
	Lit->WaitS = .1;
	// (The panes give fourteen candela a square metre, as in the rooms: beside a hull in the sun, at twelve thousand, they are black.)
	// How far the eye has closed: nought in a lit room of the station, one for a sunlit hull in space (it stands at -13.2 there).
	FSpaceEyeReading::Begin();
	const double Eye = FSpaceEyeReading::Stops();
	const float Want = Eye < -25. ? 1.f : static_cast<float>(FMath::SmoothStep(10.2, 12.8, -Eye));
	if (FMath::Abs(Want-Lit->Told) < .01f) { return; }
	const float Now = Lit->Told < 0.f ? Want : FMath::FInterpTo(Lit->Told, Want, .1f, 1.4f);
	Lit->Told = Now;
	static const float Panes = Given(TEXT("PaneGain="), 680.f), Flood = Given(TEXT("FloodGain="), 1.f);
	for (const auto& Each : Lit->Panes) { if (auto* Look = Each.Get()) { Look->SetScalarParameterValue(TEXT("SeatLevel"), FMath::Pow(FMath::Max(Panes, .01f), Now)); } }
	for (const auto& Each : Lit->Bulbs) { if (auto* Look = Each.Get()) { Look->SetScalarParameterValue(TEXT("SeatLevel"), FMath::Pow(1000.f, Now)*Flood); } }
	for (int32 Which = 0; Which < Lit->Lamps.Num(); ++Which)
	{
		if (auto* Lamp = Lit->Lamps[Which].Get()) { Lamp->SetIntensity(Lit->Candela[Which]*Flood*FMath::Pow(.01f, 1.f-Now)); }
	}
}
