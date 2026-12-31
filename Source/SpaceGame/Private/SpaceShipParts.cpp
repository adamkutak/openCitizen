// What moves on a ship: her landing gear (legs, feet, braces and bay doors) and her ramp. Each is a mesh of
// its own, cut from her model as built (landed, ramp down), and placed every frame from two drives, gear and
// ramp, each 0 (stowed, shut) to 1 (down, open). How each part moves comes from her maker's report (see
// part_motions in Tools/blender/make_ship_v3.py); the rules for when they may move are here.

#include "SpaceShip.h"

#include "PlanetActor.h"
#include "SpaceShipSky.h"
#include "SpaceShrike.h"
#include "SpaceShipStance.h"
#include "SpaceSlopeLanding.h"
#include "SpaceWyvernLanding.h"
#include "PlanetUnreal.h"

#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/PackageName.h"
#include "SpaceCharacter.h"
#include "SpaceElevatorKinematics.h"
#include "SpaceMechAudio.h"
#include "SpaceSite.h"

namespace
{
	constexpr double GearSeconds = 6.0;  // all the way down or up
	constexpr double RampSeconds = 7.5;
	constexpr double AutoGearUpM = 45.0;   // the assist raises the gear this far clear of the ground...
	constexpr double AutoGearDownM = 28.0; // ...and lowers it this near, coming down slowly

	/** A rigid (plus optional telescoping stow scale) move in ship space (metres): scale, turn, then shift. */
	struct FMove
	{
		FQuat Turn = FQuat::Identity;
		FVector Shift = FVector::ZeroVector;
		FVector Scale = FVector::OneVector;
		FVector Apply(const FVector& Point) const { return Turn.RotateVector(Scale * Point) + Shift; }
	};

	/** First one move, then another (Second is rigid; First's local scale propagates). */
	FMove Then(const FMove& First, const FMove& Second)
	{
		return {Second.Turn * First.Turn, Second.Turn.RotateVector(First.Shift) + Second.Shift, First.Scale};
	}

	/** How far a part is from as built (1) to stowed (0)... rather, how stowed it is: 1 at or below the start of its window. */
	double Stowed(const FSpacePartSpec& Part, const double Drive)
	{
		const double Span = FMath::Max(Part.Window.Y - Part.Window.X, 1.0e-3);
		return 1.0 - FMath::SmoothStep(0.0, 1.0, FMath::Clamp((Drive - Part.Window.X) / Span, 0.0, 1.0));
	}

	/** The model's nose points along its +Y; its parts, like its hull, are turned so the ship's forward is +X. */
	const FQuat& ModelTurn()
	{
		static const FQuat Turn = FRotator(0.0, -90.0, 0.0).Quaternion();
		return Turn;
	}

	bool HasDrivePart(const FSpaceShipClass& InKind, const TCHAR* InDriveName)
	{
		for (const FSpacePartSpec& Part : InKind.Parts)
		{
			if (Part.Drive == InDriveName)
			{
				return true;
			}
		}
		return false;
	}

	bool ResolveOptionalStaticMeshPath(const FString& RawPath, FString& OutObjectPath)
	{
		if (!RawPath.StartsWith(TEXT("/Game/")))
		{
			return false;
		}
		auto BuildObjPath = [](const FString& Path) -> FString
		{
			if (Path.Contains(TEXT(".")))
			{
				return Path;
			}
			const FString Asset = FPackageName::GetShortName(Path);
			return Path + TEXT(".") + Asset;
		};
		auto TryCandidate = [&OutObjectPath, &BuildObjPath](const FString& Candidate) -> bool
		{
			const FString ObjPath = BuildObjPath(Candidate);
			const FString PkgPath = FPackageName::ObjectPathToPackageName(ObjPath);
			if (FPackageName::DoesPackageExist(PkgPath))
			{
				OutObjectPath = ObjPath;
				return true;
			}
			return false;
		};
		auto TryWithSmToggle = [&TryCandidate](const FString& Path) -> bool
		{
			if (TryCandidate(Path))
			{
				return true;
			}
			const FString PkgOnly = FPackageName::ObjectPathToPackageName(Path);
			int32 SlashIdx = INDEX_NONE;
			if (PkgOnly.FindLastChar(TEXT('/'), SlashIdx))
			{
				const FString Dir = PkgOnly.Left(SlashIdx + 1);
				const FString Leaf = PkgOnly.Mid(SlashIdx + 1);
				const FString AltLeaf = Leaf.StartsWith(TEXT("SM_")) ? Leaf.Mid(3) : (TEXT("SM_") + Leaf);
				if (TryCandidate(Dir + AltLeaf))
				{
					return true;
				}
			}
			return false;
		};
		if (TryWithSmToggle(RawPath))
		{
			return true;
		}
		static const TPair<const TCHAR*, const TCHAR*> KitFolderAliases[] = {
			{ TEXT("/Game/Art/Modular/outpost_interior_military_kit/"),   TEXT("/Game/Art/Modular/OutpostInteriorMilitaryKit/") },
			{ TEXT("/Game/Art/Modular/outpost_interior_industrial_kit/"), TEXT("/Game/Art/Modular/OutpostInteriorIndustrialKit/") },
			{ TEXT("/Game/Art/Modular/outpost_interior_frontier_kit/"),   TEXT("/Game/Art/Modular/OutpostInteriorFrontierKit/") },
		};
		for (const auto& Alias : KitFolderAliases)
		{
			if (RawPath.StartsWith(Alias.Key))
			{
				const FString Remapped = FString(Alias.Value) + RawPath.Mid(FCString::Strlen(Alias.Key));
				if (TryWithSmToggle(Remapped))
				{
					return true;
				}
			}
		}
		return false;
	}

	FString FormatShipElevatorHeightSuffix(const FString& Label, const double ZLocalM)
	{
		if (Label.Contains(TEXT("M)")) || Label.Contains(TEXT("m)")))
		{
			return FString();
		}
		const double Rounded = FMath::RoundToDouble(ZLocalM * 10.0) * 0.1;
		if (FMath::IsNearlyEqual(Rounded, FMath::RoundToDouble(Rounded), 0.05))
		{
			return FString::Printf(TEXT(" (%.0fm)"), Rounded);
		}
		return FString::Printf(TEXT(" (%.1fm)"), Rounded);
	}
}

void ASpaceShip::BuildParts()
{
	WyvernLanding.Reset(); // All attached shoes and links are removed with their yokes below.
	for (UStaticMeshComponent* Old : Moving)
	{
		if (Old)
		{
			TArray<USceneComponent*> AttachedChildren;
			Old->GetChildrenComponents(false, AttachedChildren);
			for (USceneComponent* Child : AttachedChildren)
			{
				if (IsValid(Child))
				{
					Child->DestroyComponent();
				}
			}
			Old->DestroyComponent();
		}
	}
	Moving.Reset();
	const FSpaceShipClass& Kind = Class();
	for (const FSpacePartSpec& Part : Kind.Parts)
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(this);
		Mesh->SetupAttachment(Frame);
		Mesh->SetMobility(EComponentMobility::Movable);
		UStaticMesh* PartStaticMesh = nullptr;
		FString ResolvedPartObjPath;
		const FString PartPackage = shrike::Fresh(Part.Mesh);
		if (ResolveOptionalStaticMeshPath(PartPackage, ResolvedPartObjPath))
		{
			PartStaticMesh = LoadObject<UStaticMesh>(nullptr, *ResolvedPartObjPath);
		}
		Mesh->SetStaticMesh(PartStaticMesh);
		Mesh->SetCanEverAffectNavigation(false);
		// The ramp's leaves are walked on, and shut they are a door; so are a hangar's doors, a lift's car and its
		// landing doors. The gear only has to be seen.
		const bool bExplicitNone = Part.CollisionMode.Equals(TEXT("none"), ESearchCase::IgnoreCase);
		const bool bExplicitSolid = Part.CollisionMode.Equals(TEXT("walkable_complex"), ESearchCase::IgnoreCase)
			|| Part.CollisionMode.Equals(TEXT("block_simple"), ESearchCase::IgnoreCase)
			|| Part.CollisionMode.Equals(TEXT("blocking_box"), ESearchCase::IgnoreCase);
		if (PartStaticMesh && !bExplicitNone && (bExplicitSolid || Part.bRamp || (!Part.Drive.IsEmpty() && Part.Drive != TEXT("gear"))))
		{
			Mesh->SetCollisionProfileName(TEXT("BlockAll"));
		}
		else
		{
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		Mesh->RegisterComponent();
		if (PartStaticMesh && !PartPackage.EndsWith(TEXT("_glass"), ESearchCase::IgnoreCase))
		{
			FString ResolvedPartGlassPath;
			if (ResolveOptionalStaticMeshPath(PartPackage + TEXT("_glass"), ResolvedPartGlassPath))
			{
				if (UStaticMesh* PartGlassMesh = LoadObject<UStaticMesh>(nullptr, *ResolvedPartGlassPath))
				{
					UStaticMeshComponent* GlassComp = NewObject<UStaticMeshComponent>(this);
					GlassComp->SetupAttachment(Mesh);
					GlassComp->SetMobility(EComponentMobility::Movable);
					GlassComp->SetStaticMesh(PartGlassMesh);
					GlassComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
					GlassComp->SetCastShadow(false);
					GlassComp->SetCanEverAffectNavigation(false);
					GlassComp->RegisterComponent();
				}
			}
		}
		Moving.Add(Mesh);
	}
	// As she leaves the yard: her hangar's doors open, her lifts at their lowest stops, the landing doors there open
	// and every other shut (the shafts are empty above the cars).
	DriveNow.Reset();
	DriveWant.Reset();
	LiftNow.Reset();
	LiftNow.SetNum(Kind.Lifts.Num());
	for (const FSpaceLiftSpec& Lift : Kind.Lifts)
	{
		DriveNow.Add(Lift.Drive, 1.0);
		for (int32 Stop = 0; Stop < Lift.Stops.Num(); ++Stop)
		{
			DriveNow.Add(Lift.Stops[Stop].DoorDrive, Stop == 0 ? 1.0 : 0.0);
			DriveWant.Add(Lift.Stops[Stop].DoorDrive, Stop == 0 ? 1.0 : 0.0);
		}
	}
	if (bWyvernRefit && !bShell)
	{
		WyvernLanding = FSpaceWyvernLanding::Build(Kind,[this](int32 I) { return Moving[I].Get(); },true);
	}
	PlaceParts();
	BuildOutsideLights();
}

void ASpaceShip::BuildOutsideLights()
{
	// Every glowing surface of hers (lamps, lenses, navigation lights) on the hull and on the moving parts: switched by "Lit".
	LightGlows.Reset();
	TArray<UStaticMeshComponent*> Meshes = {Hull};
	for (UStaticMeshComponent* Each : Moving)
	{
		Meshes.Add(Each);
	}
	for (UStaticMeshComponent* Mesh : Meshes)
	{
		if (!Mesh || !Mesh->GetStaticMesh())
		{
			continue;
		}
		const TArray<FName> Slots = Mesh->GetMaterialSlotNames();
		for (int32 Index = 0; Index < Slots.Num(); ++Index)
		{
			if (Slots[Index].ToString().StartsWith(TEXT("light_")))
			{
				if (UMaterialInstanceDynamic* Look = Mesh->CreateDynamicMaterialInstance(Index))
				{
					LightGlows.Add(Look);
				}
			}
		}
	}
	// The landing lamps: down and a little ahead, from the gear legs.
	for (USpotLightComponent* Old : LandingLamps)
	{
		if (Old)
		{
			Old->DestroyComponent();
		}
	}
	LandingLamps.Reset();
	for (const FVector& At : Class().LandingLightsM)
	{
		USpotLightComponent* Lamp = NewObject<USpotLightComponent>(this);
		Lamp->SetupAttachment(Frame);
		Lamp->SetRelativeLocation(At * 100.0);
		Lamp->SetRelativeRotation(FRotator(-70.0, 0.0, 0.0));
		Lamp->SetIntensityUnits(ELightUnits::Candelas);
		Lamp->SetIntensity(60000.f);
		Lamp->SetLightColor(FLinearColor(1.f, 0.95f, 0.85f));
		Lamp->SetAttenuationRadius(6000.f);
		Lamp->SetInnerConeAngle(18.f);
		Lamp->SetOuterConeAngle(34.f);
		Lamp->SetCastShadows(false);
		if (WyvernLanding.IsValid())
		{
			// The replacement yokes have actual lenses ahead of the piston.
			// A source at the old datum illuminated the tread from within.
			const double Scale = At.X>0. ? .91 : 1.;
			const FVector Lens(At.X+.278*Scale,At.Y,-1.45+1.034*Scale);
			Lamp->SetRelativeLocation(Lens*100.);
			Lamp->SetRelativeRotation(FRotator(-43.,0.,0.));
			Lamp->SetSourceRadius(3.1f);
			Lamp->SetInnerConeAngle(14.f);
			Lamp->SetOuterConeAngle(32.f);
			Lamp->SetIntensity(47000.f);
			// The floor inside the innermost ray is in the shade of
			// the sole. Keep the three additional shadow maps optional.
			if (FParse::Param(FCommandLine::Get(),TEXT("WyvernGearShadows")))
			{
				Lamp->SetCastShadows(true);
				Lamp->ShadowResolutionScale = .55f;
				Lamp->ContactShadowLengthInWS = true;
				Lamp->ContactShadowLength = 48.f;
			}
		}
		Lamp->SetVisibility(false);
		Lamp->RegisterComponent();
		LandingLamps.Add(Lamp);
	}
	// Long-range forward prow searchlight / flood beam (180,000 cd reaching 180 m, Track S-FULL).
	if (ForwardBeamLight)
	{
		ForwardBeamLight->DestroyComponent();
		ForwardBeamLight = nullptr;
	}
	if (Class().bHasForwardBeam)
	{
		USpotLightComponent* Searchlight = NewObject<USpotLightComponent>(this);
		Searchlight->SetupAttachment(Frame);
		Searchlight->SetRelativeLocation(Class().ForwardBeamM * 100.0);
		Searchlight->SetRelativeRotation(FRotator(-3.0, 0.0, 0.0));
		Searchlight->SetIntensityUnits(ELightUnits::Candelas);
		Searchlight->SetIntensity(180000.f);
		Searchlight->SetLightColor(FLinearColor(0.92f, 0.96f, 1.0f));
		Searchlight->SetAttenuationRadius(18000.f);
		Searchlight->SetInnerConeAngle(10.f);
		Searchlight->SetOuterConeAngle(24.f);
		Searchlight->SetCastShadows(false);
		Searchlight->SetVisibility(false);
		Searchlight->RegisterComponent();
		ForwardBeamLight = Searchlight;
	}
	bLampsShown = false;
	bForwardBeamShown = false;
	ShowOutsideLights();
}

void ASpaceShip::SetLights(const int32 Mode)
{
	Lights = FMath::Clamp(Mode, 0, 3);
	bNavLightsWant = Lights >= 1;
	bGearFloodsWant = Lights >= 2;
	ForwardBeamWant = Lights >= 3 ? 2 : (Lights == 2 ? 1 : 0);
	ShowOutsideLights();
}

void ASpaceShip::SetLightChannel(const ELightChannel Channel, const int32 Mode)
{
	switch (Channel)
	{
	case ELightChannel::Cabin:
		CabinLights = FMath::Clamp(Mode, 0, 2);
		ApplyCabinLightState();
		return;
	case ELightChannel::NavStrobes:
		bNavLightsWant = Mode > 0;
		break;
	case ELightChannel::GearFloods:
		bGearFloodsWant = Mode > 0;
		break;
	case ELightChannel::ForwardBeam:
		ForwardBeamWant = FMath::Clamp(Mode, 0, 2);
		break;
	}
	if (!bNavLightsWant && !bGearFloodsWant && ForwardBeamWant == 0)
	{
		Lights = 0;
	}
	else if (ForwardBeamWant >= 2 || (bGearFloodsWant && ForwardBeamWant >= 1))
	{
		Lights = ForwardBeamWant >= 2 ? 3 : 2;
	}
	else if (bGearFloodsWant || ForwardBeamWant >= 1)
	{
		Lights = 2;
	}
	else
	{
		Lights = 1;
	}
	ShowOutsideLights();
}

void ASpaceShip::SetLightChannel(const int32 ChannelIndex, const int32 Mode)
{
	const int32 Clamped = FMath::Clamp(ChannelIndex, 0, 3);
	SetLightChannel(static_cast<ELightChannel>(Clamped), Mode);
}

void ASpaceShip::ShowOutsideLights()
{
	const bool bHasPower = bPowerPlantOnline;
	for (UMaterialInstanceDynamic* Look : LightGlows)
	{
		if (Look)
		{
			Look->SetScalarParameterValue(TEXT("Lit"), (bHasPower && bNavLightsWant) ? 1.f : 0.f);
		}
	}
	const bool bLamps = bHasPower && bGearFloodsWant && (IsGearDown() || !HasMovingGear());
	if (bLamps != bLampsShown)
	{
		bLampsShown = bLamps;
		for (USpotLightComponent* Lamp : LandingLamps)
		{
			if (Lamp)
			{
				Lamp->SetVisibility(bLamps);
			}
		}
	}
	const bool bBeam = bHasPower && ForwardBeamWant > 0;
	bForwardBeamShown = bBeam;
	if (ForwardBeamLight)
	{
		ForwardBeamLight->SetIntensity(ForwardBeamWant >= 2 ? 240000.f : 180000.f);
		ForwardBeamLight->SetVisibility(bBeam);
	}
}

TArray<FTransform> ASpaceShip::PartPoses(const FSpaceShipClass& Kind, TFunctionRef<double(const FSpacePartSpec&)> DriveNowOf, const double RampSagDeg)
{
	TArray<FTransform> Poses;
	Poses.SetNum(Kind.Parts.Num());
	TArray<FMove> Moves;
	Moves.SetNum(Kind.Parts.Num());
	// (Parents come before their children in her report; a parent later in the list is placed first all the same.)
	TArray<bool> Done;
	Done.Init(false, Kind.Parts.Num());
	TFunction<const FMove&(int32)> Place = [&](const int32 Index) -> const FMove&
	{
		if (Done[Index])
		{
			return Moves[Index];
		}
		Done[Index] = true;
		const FSpacePartSpec& Part = Kind.Parts[Index];
		const double Drive = DriveNowOf(Part);
		double Amount = Part.bLinear ? 1.0 - FMath::Clamp(Drive, 0.0, 1.0) : Stowed(Part, Drive);
		const double Telescope = Amount;
		if (RampSagDeg != 0.0 && Part.bRamp && Part.Parent < 0 && !Part.bAim && !Part.bLevel && Part.Turns.Num() > 0 && FMath::Abs(Part.Turns[0].Deg) > 1.0)
		{
			// (The leaf on the hinge, and so all that hangs from it: a little further down, or not so far, the more it is let down.)
			Amount -= (1.0 - Amount) * RampSagDeg / Part.Turns[0].Deg;
		}
		const FMove Parent = Kind.Parts.IsValidIndex(Part.Parent) && Part.Parent != Index ? Place(Part.Parent) : FMove();
		FMove Move;
		if (Part.bLevel)
		{
			Move.Shift = Parent.Apply(Part.PivotM) - Part.PivotM;
		}
		else if (!Part.bAim)
		{
			const FVector CurScale = FMath::Lerp(FVector::OneVector, Part.StowScale, Telescope);
			if (!CurScale.Equals(FVector::OneVector, 1.0e-4))
			{
				const FVector Anchor = Part.Turns.Num() > 0 ? Part.Turns[0].PivotM : Part.PivotM;
				Move.Scale = CurScale;
				Move.Shift = Anchor - CurScale * Anchor;
			}
			for (const FSpacePartTurn& Turn : Part.Turns)
			{
				const FQuat Q(Turn.Axis.GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector), FMath::DegreesToRadians(Turn.Deg * Amount));
				Move = Then(Move, FMove{Q, Turn.PivotM - Q.RotateVector(Turn.PivotM)});
			}
			Move.Shift += Part.SlideM * Amount;
			Move = Then(Move, Parent);
		}
		Moves[Index] = Move;
		return Moves[Index];
	};
	for (int32 Index = 0; Index < Kind.Parts.Num(); ++Index)
	{
		const FSpacePartSpec& Part = Kind.Parts[Index];
		const FQuat AssetRot = Part.bXForwardAsset ? FQuat::Identity : ModelTurn();
		if (Part.bAim)
		{
			// A telescopic brace: from its foot on the hull, turned to keep reaching its point on the parent, and
			// drawn out or in to fit. Legacy meshes stretch along model Y; V7 +X-forward meshes stretch along X.
			const FMove Parent = Kind.Parts.IsValidIndex(Part.Parent) ? Place(Part.Parent) : FMove();
			const FVector Was = Part.AimToM - Part.AimFromM;
			const FVector Now = Parent.Apply(Part.AimToM) - Part.AimFromM;
			const FQuat Swing = FQuat::FindBetweenNormals(Was.GetSafeNormal(), Now.GetSafeNormal());
			const FQuat Own(FMatrix(Part.FrameX, Part.FrameY, Part.FrameZ, FVector::ZeroVector));
			const double Stretch = Now.Size() / FMath::Max(Was.Size(), 1.0e-3);
			const FVector StretchScale = Part.bXForwardAsset ? FVector(Stretch, 1.0, 1.0) : FVector(1.0, Stretch, 1.0);
			Poses[Index] = FTransform(Swing * Own * AssetRot, Part.AimFromM * 100.0, StretchScale);
			continue;
		}
		const FMove& Move = Place(Index);
		Poses[Index] = FTransform(Move.Turn * AssetRot, Move.Shift * 100.0, Move.Scale);
	}
	return Poses;
}

void ASpaceShip::PlaceParts()
{
	const FSpaceShipClass& Kind = Class();
	if (WyvernLanding.IsValid()) { WyvernLanding->Deploy(GearNow); }
	const TArray<FTransform> Poses = PartPoses(Kind, [this](const FSpacePartSpec& Part) { return DriveOf(Part); }, RampSagDeg);
	for (int32 Index = 0; Index < Poses.Num() && Index < Moving.Num(); ++Index)
	{
		if (WyvernLanding.IsValid() && WyvernLanding->Owns(Index)) { continue; }
		if (UStaticMeshComponent* Mesh = Moving[Index])
		{
			FTransform Pose = Poses[Index];
			if (bWyvernRefit && GearSuspension.StrokeM > 0.0 && Kind.Parts[Index].Category == TEXT("gear_strut"))
			{
				Pose.AddToTranslation(FVector(0.0, 0.0, GearSuspension.StrokeM * 100.0));
			}
			Mesh->SetRelativeTransform(Pose);
			if (Kind.Parts[Index].Category == TEXT("gear_strut")) { Mesh->SetHiddenInGame(shrike::HidesLeg(Kind.Id, Kind.Parts[Index].Category, GearNow)); }
		}
	}
}

void ASpaceShip::PlaceInFlight(APlanetActor* InPlanet, const FVector& AtCm, const FVector& Nose, const FVector& Up)
{
	Planet = InPlanet;
	SetActorLocationAndRotation(AtCm, FRotationMatrix::MakeFromXZ(Nose, Up).Rotator());
	ResetHelm();
	bLanded = bWasLanded = false;
	const FSpaceShipClass& ShipKind = Class();
	if (HasDrivePart(ShipKind, TEXT("service")))
	{
		DriveNow.Add(TEXT("service"), 0.0);
		DriveWant.Add(TEXT("service"), 0.0);
	}
	if (HasDrivePart(ShipKind, TEXT("canopy")))
	{
		DriveNow.Add(TEXT("canopy"), 1.0);
		DriveWant.Add(TEXT("canopy"), 1.0);
	}
	SnapParts(HasMovingGear() ? 0.0 : 1.0, 0.0);
}

double ASpaceShip::SeenAtM() const
{
	double Far = Lights == 0 ? 14000.0 : bLampsShown ? 50000.0 : 40000.0;
	if (bCruise)
	{
		Far *= 3.0; // (a cruise drive's wake is seen from a long way)
	}
	else if (SinceBurnS < 3.0)
	{
		Far *= 1.4;
	}
	if (SinceFiredS < 20.0)
	{
		Far = FMath::Max(Far * 2.0, 40000.0);
	}
	return Far;
}

double ASpaceShip::StandM() const
{
	const FSpaceShipClass& Kind = Class();
	if (!Kind.HasGear() || Kind.BellyM <= 0.0)
	{
		return Kind.GearM;
	}
	// (The main legs are what she stands on: they come down over the later part of the gear's travel.)
	const double Extended = FMath::SmoothStep(0.0, 1.0, FMath::Clamp((GearNow - 0.3) / 0.7, 0.0, 1.0));
	return FMath::Lerp(Kind.BellyM, Kind.GearM, Extended) - (bWyvernRefit ? GearSuspension.StrokeM : 0.0);
}

FString ASpaceShip::RampBlocked(const bool bOpen) const
{
	if (!HasRampDoor())
	{
		return TEXT("NO RAMP TO WORK");
	}
	if (bOpen)
	{
		if (!bLanded && (SpeedMps() > 3.0 || AltitudeM() > 12.0))
		{
			return TEXT("LAND, OR HOVER LOW AND SLOW, TO LOWER THE RAMP");
		}
		return FString();
	}
	if (NavigatorInTransit())
	{
		return TEXT("WAIT FOR THE NAVIGATOR TO CLEAR THE AISLE");
	}
	if (IsAnyoneOnRamp())
	{
		return TEXT("SOMEONE IS ON THE RAMP");
	}
	return FString();
}

bool ASpaceShip::SetRamp(const bool bOpen, const bool bByHand)
{
	if (!HasRampDoor() || (RampWant > 0.5) == bOpen)
	{
		return HasRampDoor();
	}
	const FString Why = RampBlocked(bOpen);
	if (!Why.IsEmpty())
	{
		if (bByHand)
		{
			Say(Why);
		}
		return false;
	}
	RampWant = bOpen ? 1.0 : 0.0;
	SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::ShipHydraulicActuate, FromShipM(Class().DoorM), 0.72f, bOpen ? 0.92f : 1.08f);
	Say(bOpen ? TEXT("RAMP LOWERING") : TEXT("RAMP RAISING"));
	return true;
}

bool ASpaceShip::SetGear(const bool bDown, const bool bByHand)
{
	if (!HasMovingGear() || (GearWant > 0.5) == bDown)
	{
		return HasMovingGear();
	}
	if (!bDown && bLanded)
	{
		if (bByHand)
		{
			Say(TEXT("THE GEAR IS CARRYING HER"));
		}
		return false;
	}
	GearWant = bDown ? 1.0 : 0.0;
	if (bByHand)
	{
		// The pilot's own say: the assist leaves the gear alone for a while.
		GearHandClock = 20.0;
	}
	SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::ShipHydraulicActuate, GetActorLocation(), 0.78f, bDown ? 0.88f : 1.12f);
	Say(bDown ? TEXT("GEAR DOWN") : TEXT("GEAR UP"));
	return true;
}

void ASpaceShip::SnapParts(const double Gear, const double Ramp)
{
	ResetServiceHatch();
	GearSuspension = spaceflight::Suspension();
	DeckGapM = GroundGapM = 1.e9;
	GearNow = GearWant = FMath::Clamp(Gear, 0.0, 1.0);
	RampNow = RampWant = FMath::Clamp(Ramp, 0.0, 1.0);
	PlaceParts();
	ShowOutsideLights();
}

bool ASpaceShip::IsByRampControl(const FVector& WorldCm) const
{
	if (!HasRampDoor())
	{
		return false;
	}
	const FSpaceShipClass& Kind = Class();
	const FVector At = ToShipM(WorldCm);
	// In the back of the cabin by the doorway, on the ramp, or on the ground about its foot or the shut door.
	const FVector By = Kind.ByRamp(At);
	const double Foot = Kind.ByRamp(Kind.BoardM).X;
	const bool bInside = By.X > -0.3 && By.X < 1.6 && FMath::Abs(By.Y) < Kind.RampHalfM - 0.05 && By.Z > -0.5 && By.Z < 2.6;
	const bool bOutside = By.X > Foot - 2.0 && By.X < 0.0 && FMath::Abs(By.Y) < Kind.RampHalfM + 0.85 && At.Z > -Kind.GearM - 1.2 && By.Z < 1.2;
	return bInside || bOutside;
}

bool ASpaceShip::IsAnyoneOnRamp() const
{
	const FSpaceShipClass& Kind = Class();
	const auto OnIt = [this, &Kind](const FVector& FeetCm)
	{
		const FVector At = ToShipM(FeetCm);
		const FVector By = Kind.ByRamp(At);
		return By.X < -0.15 && By.X > Kind.ByRamp(Kind.BoardM).X + 0.1 && FMath::Abs(By.Y) < Kind.RampHalfM && At.Z > -Kind.GearM + 0.08 && By.Z < 0.4;
	};
	if (const APlayerController* Player = GetWorld()->GetFirstPlayerController())
	{
		if (const APawn* Pawn = Player->GetPawn(); Pawn && Pawn != this && OnIt(Pawn->GetActorLocation() - Pawn->GetActorUpVector() * 90.0))
		{
			return true;
		}
	}
	for (TActorIterator<ASpaceNpc> It(GetWorld()); It; ++It)
	{
		if (It->IsUpright() && OnIt(It->Feet()))
		{
			return true;
		}
	}
	return false;
}

void ASpaceShip::TickParts(const FCommands& Commands, const double Dt)
{
	if (Moving.Num() != Class().Parts.Num())
	{
		BuildParts();
	}
	// Outside navigation, searchlight & landing lamps apply to all ships, including V7 static-gear vessels with empty Moving[].
	if (Commands.bLights)
	{
		SetLights((Lights + 1) % 4);
		Say(Lights == 0 ? TEXT("RUNNING DARK")
			: Lights == 1 ? TEXT("NAVIGATION LIGHTS")
			: Lights == 2 ? TEXT("SEARCHLIGHT & LANDING LAMPS")
			: TEXT("FULL FLOOD BEAMS"));
	}
	if (Moving.IsEmpty())
	{
		return;
	}
	if (Commands.bGear)
	{
		SetGear(GearWant < 0.5);
	}
	if (Commands.bRamp)
	{
		SetRamp(RampWant < 0.5);
	}
	GearHandClock = FMath::Max(GearHandClock - Dt, 0.0);
	const double Slow = Class().HullHalfM.X > 50.0 ? 2.4 : 1.0;
	// The assist: up once well clear, down coming in to land, the ramp shut as she lifts away.
	if (bAutoGear && Jump == EJump::None)
	{
		const double Room = FMath::Min(Clearance, DeckGapM);
		if (HasMovingGear() && GearHandClock <= 0.0)
		{
			const FVector V = GetActorQuat().UnrotateVector(VelocityCm) * 0.01;
			const bool bVerticalDescent = !bLanded && !bCruise && !bDecoupled && Commands.Up < -0.02
				&& FMath::Abs(Commands.Forward) < 0.65 && V.Z < 0.0;
			const bool bApproach = bVerticalDescent && spaceflight::LandingApproach(GroundGapM, -V.Z, V.Size2D(), GearSeconds * Slow);
			if (bAutoLand || bApproach || (!bLanded && Room < AutoGearDownM && SpeedMps() < 40.0))
			{
				SetGear(true, false);
			}
			else if (!bLanded && Room > AutoGearUpM && !(bVerticalDescent && V.Size2D() < 42.0 && GroundGapM < 700.0))
			{
				SetGear(false, false);
			}
		}
		if (HasRampDoor() && RampWant > 0.5 && !bLanded && (Room > 6.0 || SpeedMps() > 4.0) && !IsAnyoneOnRamp())
		{
			SetRamp(false, false);
		}
		if (!bLanded && (Room > 6.0 || SpeedMps() > 4.0))
		{
			const FSpaceShipClass& ShipKind = Class();
			if (HasDrivePart(ShipKind, TEXT("service")))
			{
				SetDrive(TEXT("service"), 0.0);
			}
			if (HasDrivePart(ShipKind, TEXT("canopy")))
			{
				SetDrive(TEXT("canopy"), 1.0);
			}
		}
	}
	// Someone has stepped onto a ramp on its way up: it stops where it is until they are off.
	const bool bHeld = RampWant < RampNow && IsAnyoneOnRamp();
	const double GearWas = GearNow;
	const double RampWas = RampNow;
	// (A capital ship's legs and her great ramp take their time.)
	GearNow = FMath::FInterpConstantTo(GearNow, GearWant, Dt, 1.0 / (GearSeconds * Slow));
	if (!bHeld)
	{
		RampNow = FMath::FInterpConstantTo(RampNow, RampWant, Dt, 1.0 / (RampSeconds * Slow));
	}
	if (GearNow != GearWas || RampNow != RampWas)
	{
		PlaceParts();
		ShowOutsideLights();
		const bool bGearLocked = (GearWas < 0.999 && GearNow >= 0.999) || (GearWas > 0.001 && GearNow <= 0.001);
		const bool bRampLocked = (RampWas < 0.999 && RampNow >= 0.999) || (RampWas > 0.001 && RampNow <= 0.001);
		if (bGearLocked)
		{
			SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::ShipGearLock, GetActorLocation(), 0.85f);
		}
		if (bRampLocked)
		{
			SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::ShipGearLock, FromShipM(Class().DoorM), 0.78f, 0.92f);
		}
	}
}

// --- a big ship's own drives: hangar doors, lifts ---------------------------------------------

double ASpaceShip::DriveOf(const FSpacePartSpec& Part) const
{
	if (Part.bRamp)
	{
		return RampNow;
	}
	if (Part.Drive.IsEmpty() || Part.Drive == TEXT("gear"))
	{
		return GearNow;
	}
	const double* Found = DriveNow.Find(Part.Drive);
	return Found ? *Found : 1.0;
}

void ASpaceShip::SetDrive(const FString& Name, const double Want)
{
	if (!DriveNow.Contains(Name))
	{
		DriveNow.Add(Name, 1.0);
	}
	DriveWant.Add(Name, FMath::Clamp(Want, 0.0, 1.0));
}

double ASpaceShip::Drive(const FString& Name) const
{
	const double* Found = DriveNow.Find(Name);
	return Found ? *Found : 1.0;
}

void ASpaceShip::CallLift(const int32 Lift, const int32 Stop)
{
	if (LiftNow.IsValidIndex(Lift) && Class().Lifts.IsValidIndex(Lift) && Class().Lifts[Lift].Stops.IsValidIndex(Stop))
	{
		LiftNow[Lift].Want = Stop;
	}
}

int32 ASpaceShip::LiftStop(const int32 Lift) const
{
	if (!LiftNow.IsValidIndex(Lift) || !Class().Lifts.IsValidIndex(Lift))
	{
		return -1;
	}
	const TArray<FSpaceLiftStop>& Stops = Class().Lifts[Lift].Stops;
	for (int32 Stop = 0; Stop < Stops.Num(); ++Stop)
	{
		if (FMath::Abs(Stops[Stop].OffsetM - LiftNow[Lift].OffsetM) < 0.005)
		{
			return Stop;
		}
	}
	return -1;
}

double ASpaceShip::LiftOffsetM(const int32 Lift) const
{
	return LiftNow.IsValidIndex(Lift) ? LiftNow[Lift].OffsetM : 0.0;
}

int32 ASpaceShip::LiftAt(const FVector& WorldCm, int32& OutStop, bool& bInside) const
{
	// (Someone's own place is their middle, some ninety centimetres over their feet.)
	const FVector Feet = ToShipM(WorldCm) - FVector(0.0, 0.0, 0.9);
	const TArray<FSpaceLiftSpec>& Lifts = Class().Lifts;
	OutStop = -1;
	bInside = false;
	for (int32 Lift = 0; Lift < Lifts.Num() && Lift < LiftNow.Num(); ++Lift)
	{
		const FBox Car = Lifts[Lift].CarM.ShiftBy(FVector(0.0, 0.0, LiftNow[Lift].OffsetM));
		if (Feet.X > Car.Min.X && Feet.X < Car.Max.X && Feet.Y > Car.Min.Y && Feet.Y < Car.Max.Y && Feet.Z > Car.Min.Z - 0.4 && Feet.Z < Car.Max.Z)
		{
			bInside = true;
			OutStop = LiftStop(Lift);
			return Lift;
		}
		for (int32 Stop = 0; Stop < Lifts[Lift].Stops.Num(); ++Stop)
		{
			const FVector& Call = Lifts[Lift].Stops[Stop].CallM;
			if (FVector::DistSquared2D(Feet, Call) < FMath::Square(1.5) && FMath::Abs(Feet.Z - Call.Z) < 0.9)
			{
				OutStop = Stop;
				return Lift;
			}
		}
	}
	return -1;
}

void ASpaceShip::TickDrives(const double Dt)
{
	const FSpaceShipClass& Kind = Class();
	if (Kind.Lifts.IsEmpty() && DriveWant.IsEmpty())
	{
		return;
	}
	bool bMoved = false;
	// Doors: a hangar's great leaves take eight seconds, a landing door two.
	for (const TPair<FString, double>& Each : DriveWant)
	{
		double& Now = DriveNow.FindOrAdd(Each.Key, 1.0);
		const double Was = Now;
		Now = FMath::FInterpConstantTo(Now, Each.Value, Dt, Each.Key.StartsWith(TEXT("hangar")) ? 1.0 / 8.0 : 1.0 / 2.0);
		bMoved = bMoved || Now != Was;
	}
	// Lifts: every landing door shut before the car moves; it goes at a walking pace and a half; the door where it
	// arrives opens. Whoever stands in the car goes with it.
	for (int32 Index = 0; Index < Kind.Lifts.Num() && Index < LiftNow.Num(); ++Index)
	{
		const FSpaceLiftSpec& Lift = Kind.Lifts[Index];
		FLiftNow& State = LiftNow[Index];
		const double Bound = Lift.Stops[FMath::Clamp(State.Want, 0, Lift.Stops.Num() - 1)].OffsetM;
		if (FMath::Abs(Bound - State.OffsetM) < 0.001)
		{
			State.OffsetM = Bound;
			for (int32 Stop = 0; Stop < Lift.Stops.Num(); ++Stop)
			{
				DriveWant.Add(Lift.Stops[Stop].DoorDrive, Stop == State.Want ? 1.0 : 0.0);
			}
			continue;
		}
		bool bShut = true;
		for (const FSpaceLiftStop& Stop : Lift.Stops)
		{
			DriveWant.Add(Stop.DoorDrive, 0.0);
			bShut = bShut && Drive(Stop.DoorDrive) < 0.02;
		}
		if (!bShut)
		{
			continue;
		}
		const double Was = State.OffsetM;
		State.OffsetM = FMath::FInterpConstantTo(State.OffsetM, Bound, Dt, 2.2);
		const double Rise = State.OffsetM - Was;
		DriveNow.Add(Lift.Drive, 1.0 - State.OffsetM / FMath::Max(Lift.RiseM, 0.01));
		bMoved = true;
		const FBox Car = Lift.CarM.ShiftBy(FVector(0.0, 0.0, Was));
		const auto Carry = [this, &Car, Rise](AActor* Rider)
		{
			const FVector Feet = ToShipM(Rider->GetActorLocation()) - FVector(0.0, 0.0, 0.9);
			if (Feet.X > Car.Min.X && Feet.X < Car.Max.X && Feet.Y > Car.Min.Y && Feet.Y < Car.Max.Y && Feet.Z > Car.Min.Z - 0.4 && Feet.Z < Car.Max.Z)
			{
				Rider->SetActorLocation(Rider->GetActorLocation() + GetActorUpVector() * Rise * 100.0, false, nullptr, ETeleportType::TeleportPhysics);
			}
		};
		for (TActorIterator<ASpaceCharacter> Each(GetWorld()); Each; ++Each)
		{
			Carry(*Each);
		}
		for (TActorIterator<ASpaceNpc> Each(GetWorld()); Each; ++Each)
		{
			Carry(*Each);
		}
	}
	if (bMoved)
	{
		PlaceParts();
	}
}

void ASpaceShip::TickClearing()
{
	const FSpaceShipClass& Kind = Class();
	const bool bWanted = bLanded && Planet && !bShell;
	const FVector At = Planet ? Planet->GetActorTransform().InverseTransformPosition(GetActorLocation()) : FVector::ZeroVector;
	if (!bWanted && RampSagDeg != 0.0)
	{
		RampSagDeg = 0.0;
		PlaceParts();
	}
	if (!Clearings.IsEmpty() && (!bWanted || ClearedOn.Get() != Planet || ClearedAs != Kind.Id || FVector::DistSquared(At, ClearedAt) > 100.0 * 100.0))
	{
		if (APlanetActor* Was = ClearedOn.Get())
		{
			for (const int32 Each : Clearings)
			{
				Was->RemoveClearing(Each);
			}
		}
		Clearings.Reset();
	}
	if (!bWanted || !Clearings.IsEmpty())
	{
		return;
	}
	// Under her hull (and a little about it); and where her ramp comes down.
	const FVector Margin(150.0, 150.0, 0.0);
	FBox Under((Kind.HullMiddleM - Kind.HullHalfM) * 100.0 - Margin, (Kind.HullMiddleM + Kind.HullHalfM) * 100.0 + Margin);
	if (!Kind.bSideRamp)
	{
		Under += Kind.BoardM * 100.0 + FVector(200.0, 200.0, 0.0);
		Under += Kind.BoardM * 100.0 - FVector(200.0, 200.0, 0.0);
	}
	// Only rigid obstacles need clearing under the Wyvern. Flexible
	// cover can remain attached to the ground between the three feet.
	const auto ClearHull = [this](const FBox& Bounds)
	{
		return bWyvernRefit && Planet->HasFlexibleGroundcover()
			? Planet->AddLandingClearance(GetActorTransform(), Bounds)
			: Planet->AddClearing(GetActorTransform(), Bounds);
	};
	Clearings.Add(ClearHull(Under));
	if (Kind.bSideRamp)
	{
		const FVector Out = Kind.RampOut.GetSafeNormal2D();
		const FVector Across = FVector::CrossProduct(FVector::UpVector, Out) * (Kind.RampHalfM + 1.5);
		FBox Strip(ForceInit);
		for (const FVector& Corner : {Kind.DoorM + Across, Kind.DoorM - Across, Kind.BoardM + Out * 2.0 + Across, Kind.BoardM + Out * 2.0 - Across})
		{
			Strip += Corner * 100.0;
		}
		Clearings.Add(ClearHull(Strip));
	}
	ClearedOn = Planet;
	ClearedAt = At;
	ClearedAs = Kind.Id;
	// Her ramp's foot on the ground that is there: the ground is seldom quite where her plans have it.
	RampSagDeg = 0.0;
	if (Kind.bSideRamp)
	{
		const FVector Toe = Kind.BoardM - Kind.RampOut.GetSafeNormal2D() * 0.8;
		const double GroundZ = ToShipM(Planet->GroundUnder(FromShipM(Toe))).Z;
		const double Run = FMath::Max(-Kind.ByRamp(Toe).X, 1.0);
		RampSagDeg = FMath::Clamp(FMath::RadiansToDegrees((Toe.Z - GroundZ) / Run), -6.0, 6.0);
	}
	else if (WyvernLanding.IsValid())
	{
		// The equipment samples the actual walkable lip after suspension travel.
		RampSagDeg = WyvernLanding->RampDeg();
	}
	else if (bWyvernRefit && IsGearDown())
	{
		// Sample the ground at the rear toe as well as under the three feet.
		// On a landing pad, use the actual deck above the procedural surface.
		const FVector Toe = FromShipM(Kind.BoardM);
		double GroundZ = ToShipM(Planet->GroundUnder(Toe)).Z;
		const FVector Reach = GetActorUpVector() * 90.0;
		FCollisionQueryParams Probe(FName(TEXT("RampToe")), false, this);
		Probe.AddIgnoredActor(Planet);
		FHitResult Deck;
		if (GetWorld()->LineTraceSingleByObjectType(Deck, Toe + Reach, Toe - Reach,
			FCollisionObjectQueryParams(ECC_WorldStatic), Probe))
		{
			GroundZ = FMath::Max(GroundZ, ToShipM(Deck.ImpactPoint).Z);
		}
		const double ErrorM = Kind.BoardM.Z - GroundZ + GearSuspension.StrokeM;
		if (FMath::Abs(ErrorM) < 0.9)
		{
			const double RunM = FMath::Max(1.0, -Kind.ByRamp(Kind.BoardM).X);
			RampSagDeg = FMath::Clamp(FMath::RadiansToDegrees(FMath::Atan2(ErrorM, RunM)), -6.0, 6.0);
		}
	}
	PlaceParts();
}

bool ASpaceShip::FeetPlane(const FVector& AtCm, const FQuat& Attitude, double& OutHeightM, FVector& OutUp, double& OutSlopeDeg, double& OutHighM) const
{
	static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorSlopeLanding"));
	if (!bOn || !Planet || !(bLanded || IsGearGoingDown())) { return false; }
	const FSpaceShipClass& Kind = Class();
	const bool bWyvern = bWyvernRefit && Kind.Id.StartsWith(TEXT("wyvern"));
	const SpaceShipStance::FStance* Stance = bWyvern ? nullptr : SpaceShipStance::Of(Kind.Id);
	if (!bWyvern && !Stance) { return false; }
	const planet::Vec3d Here = Planet->ToPlanetM(AtCm);
	const planet::Vec3d Up = planet::normalized(Here);
	const double MiddleM = spaceflight::SurfaceHeightM(*Planet, Up);
	if (planet::length(Here) - Planet->Terrain().radiusM() - MiddleM > 30.0) { return false; }
	const FVector Sky = PlanetUnreal::Direction(Up);
	const FVector Fore = FVector::VectorPlaneProject(Attitude.GetForwardVector(), Sky).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
	const FVector Right = FVector::CrossProduct(Sky, Fore).GetSafeNormal();
	const auto Beneath = [&](const double X, const double Y)
	{
		return spaceflight::SurfaceHeightM(*Planet, planet::normalized(Planet->ToPlanetM(AtCm + (Fore * X + Right * Y) * 100.0)));
	};
	std::array<spaceflight::slope::Foot, 6> Feet{};
	int32 Count = 0;
	const auto Add = [&](const double X, const double Y) { if (Count < 6) { Feet[Count++] = {X, Y, Beneath(X, Y)}; } };
	if (bWyvern) { Add(7.45, 0.0); Add(-2.2, -3.15); Add(-2.2, 3.15); }
	else { for (const FVector& Foot : Stance->Feet) { Add(Foot.X, Foot.Y); } }
	const spaceflight::slope::Plane Plane = spaceflight::slope::Lay(Feet, Count, spaceflight::slope::MostGrade());
	OutSlopeDeg = Plane.SlopeDeg;
	OutHighM = MiddleM;
	for (int32 Index = 0; Index < Count; ++Index) { OutHighM = FMath::Max(OutHighM, Feet[Index].GroundM); }
	for (int32 Index = 0; Index < 4; ++Index)
	{
		OutHighM = FMath::Max(OutHighM, Beneath(Kind.HullMiddleM.X + (Index & 1 ? .85 : -.85) * Kind.HullHalfM.X,
			Kind.HullMiddleM.Y + (Index & 2 ? .85 : -.85) * Kind.HullHalfM.Y));
	}
	const FVector Normal = Sky - Fore * Plane.Fore - Right * Plane.Right;
	// (Not with a knoll between the legs in her belly.)
	OutHeightM = FMath::Max(Plane.HeightM, MiddleM - 0.65) + Kind.GearM * (Normal.Size() - 1.0);
	OutUp = Normal.GetSafeNormal();
	return true;
}

void ASpaceShip::StandPlane(const FVector& AtCm, const FQuat& Attitude, double& OutHeightM, FVector& OutUp) const
{
	// (Put down by one plane and carried by another she hung a few centimetres over her feet, in the air, with her lift jets lit.)
	double SlopeDeg = 0.0, HighM = 0.0;
	if (!FeetPlane(AtCm, Attitude, OutHeightM, OutUp, SlopeDeg, HighM)) { GroundPlane(AtCm, Attitude, OutHeightM, OutUp); }
}

void ASpaceShip::GroundPlane(const FVector& AtCm, const FQuat& Attitude, double& OutHeightM, FVector& OutUp) const
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const planet::Vec3d Up = planet::normalized(Planet->ToPlanetM(AtCm));
	OutHeightM = spaceflight::SurfaceHeightM(*Planet, Up);
	OutUp = PlanetUnreal::Direction(Up);
	const FSpaceShipClass& Kind = Class();
	if (bWyvernRefit && Kind.Id.StartsWith(TEXT("wyvern")) && (bLanded || IsGearGoingDown())
		&& planet::length(Planet->ToPlanetM(AtCm)) - Terrain.radiusM() - OutHeightM < 30.0)
	{
		const FVector Fore = FVector::VectorPlaneProject(Attitude.GetForwardVector(), OutUp).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
		const FVector Right = FVector::CrossProduct(OutUp, Fore).GetSafeNormal();
		const auto Beneath = [this, &AtCm, &Fore, &Right](const double ForwardM, const double RightM)
		{
			const FVector Foot = AtCm + (Fore * ForwardM + Right * RightM) * 100.0;
			return spaceflight::SurfaceHeightM(*Planet, planet::normalized(Planet->ToPlanetM(Foot)));
		};
		const spaceflight::LandingPlane Plane = spaceflight::FitWyvernFeet(
			OutHeightM, Beneath(7.45, 0.0), Beneath(-2.2, -3.15), Beneath(-2.2, 3.15));
		const FVector Normal = OutUp - Fore * Plane.ForwardGrade - Right * Plane.RightGrade;
		OutHeightM = Plane.HeightM + Kind.GearM * (Normal.Size() - 1.0);
		OutUp = Normal.GetSafeNormal();
		return;
	}
	if (Kind.HullHalfM.X < 25.0)
	{
		return;
	}
	const FVector Fore = FVector::VectorPlaneProject(Attitude.GetForwardVector(), OutUp).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
	const FVector Side = FVector::VectorPlaneProject(Attitude.GetRightVector(), OutUp).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);
	const double F = Kind.HullHalfM.X * 0.55;
	const double R = Kind.HullHalfM.Y * 0.7;
	const FVector2D Mid(Kind.HullMiddleM.X, Kind.HullMiddleM.Y);
	const FVector2D SternRef = Kind.BoardM.IsZero() && !Kind.DoorM.IsZero()
		? FVector2D(Kind.DoorM.X, Kind.DoorM.Y)
		: FVector2D(Kind.BoardM.X, Kind.BoardM.Y);
	const FVector2D Places[6] = {Mid + FVector2D(F, R), Mid + FVector2D(F, -R), Mid + FVector2D(-F, R), Mid + FVector2D(-F, -R), SternRef, FVector2D(0.0, 0.0)};
	double High[6];
	for (int32 Index = 0; Index < 6; ++Index)
	{
		const FVector World = AtCm + (Fore * Places[Index].X + Side * Places[Index].Y) * 100.0;
		High[Index] = spaceflight::SurfaceHeightM(*Planet, planet::normalized(Planet->ToPlanetM(World)));
	}
	// (No steeper than a ship would be left standing on: about seven degrees.)
	const double SlopeF = FMath::Clamp(((High[0] + High[1]) - (High[2] + High[3])) / (4.0 * F), -0.12, 0.12);
	const double SlopeR = FMath::Clamp(((High[0] + High[2]) - (High[1] + High[3])) / (4.0 * R), -0.12, 0.12);
	OutUp = (OutUp - Fore * SlopeF - Side * SlopeR).GetSafeNormal();
	const double AtOrigin = (High[0] + High[1] + High[2] + High[3]) / 4.0 - SlopeF * Mid.X - SlopeR * Mid.Y;
	double Raise = 0.0;
	for (int32 Index = 0; Index < 6; ++Index)
	{
		// (Not the foot of a ramp that settles itself onto the ground it finds.)
		if (Index != 4 || !Kind.bSideRamp)
		{
			Raise = FMath::Max(Raise, High[Index] - (AtOrigin + SlopeF * Places[Index].X + SlopeR * Places[Index].Y));
		}
	}
	OutHeightM = AtOrigin + Raise;
}

// --- multi-deck physicalized ship elevators (Track E2 / Track A1 6-phase C^2 S-curve FSM) ----

FTransform ASpaceShip::ShipElevatorCabLocalTransform(const FShipElevatorRuntime& Elev, const double VisualZOffsetCm) const
{
	return FTransform(
		FRotator(0.0, Elev.CurrentYawDeg, 0.0),
		FVector(Elev.CabOriginLocalCm.X, Elev.CabOriginLocalCm.Y, Elev.CurrentZLocalCm + VisualZOffsetCm),
		FVector::OneVector);
}

bool ASpaceShip::IsPointInsideShipElevatorCab(const FShipElevatorRuntime& Elev, const FVector& LocalPosCm) const
{
	const FVector CabLocal = ShipElevatorCabLocalTransform(Elev).InverseTransformPositionNoScale(LocalPosCm);
	const double HalfX = Elev.CabSizeCm.X * 0.5;
	const double HalfY = Elev.CabSizeCm.Y * 0.5;
	return FMath::Abs(CabLocal.X) <= HalfX
		&& FMath::Abs(CabLocal.Y) <= HalfY
		&& CabLocal.Z >= -45.0
		&& CabLocal.Z <= Elev.CabSizeCm.Z;
}

void ASpaceShip::UpdateShipElevatorVisuals(FShipElevatorRuntime& Elev)
{
	const double OpenSlideCm = Elev.CabSizeCm.X * 0.34;
	const double LeafHalfW = Elev.CabSizeCm.X * 0.21;
	const double LeafY = -(Elev.CabSizeCm.Y * 0.45);
	const double LeafCenterZ = Elev.CabSizeCm.Z * 0.44;
	const double OffsetX = LeafHalfW + OpenSlideCm * Elev.InnerDoorAlpha;
	const bool bSolidDoors = Elev.InnerDoorAlpha < 0.72;
	if (Elev.CabDoorL)
	{
		Elev.CabDoorL->SetRelativeLocation(FVector(-OffsetX, LeafY, LeafCenterZ));
		Elev.CabDoorL->SetCollisionEnabled(bSolidDoors ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	}
	if (Elev.CabDoorR)
	{
		Elev.CabDoorR->SetRelativeLocation(FVector(+OffsetX, LeafY, LeafCenterZ));
		Elev.CabDoorR->SetCollisionEnabled(bSolidDoors ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	}
	if (Elev.ProgressBarMesh && !Elev.Stops.IsEmpty())
	{
		const double MinZCm = Elev.Stops[0].ZLocalM * 100.0;
		const double MaxZCm = Elev.Stops.Last().ZLocalM * 100.0;
		const double NormZ = FMath::Clamp((Elev.CurrentZLocalCm - MinZCm) / FMath::Max(MaxZCm - MinZCm, 1.0), 0.08, 1.0);
		const double MaxBarW = Elev.CabSizeCm.X * 0.72;
		Elev.ProgressBarMesh->SetRelativeScale3D(FVector((MaxBarW * NormZ) / 100.0, 0.05, 0.05));
	}
	if (Elev.ProgressBarMat)
	{
		const FLinearColor BarGlow = Elev.Phase == ESpaceElevatorPhase::Moving
			? FLinearColor(1.0f, 0.68f, 0.16f) * 6.0f
			: (Elev.Phase == ESpaceElevatorPhase::ArriveSettle || Elev.Phase == ESpaceElevatorPhase::DoorsOpening)
				? FLinearColor(0.20f, 0.96f, 0.48f) * 7.5f
				: FLinearColor(0.18f, 0.88f, 1.0f) * 5.0f;
		Elev.ProgressBarMat->SetVectorParameterValue(TEXT("Glow"), BarGlow);
	}
}

void ASpaceShip::BuildShipElevators()
{
	PopulateShipElevators(Class().ShipElevators);
}

void ASpaceShip::BuildShipElevatorsFromReport(const TSharedPtr<FJsonObject>& Report)
{
	TArray<FSpaceShipElevatorSpec> Specs;
	SpaceShips::ParseShipElevators(Report, Class(), Specs);
	PopulateShipElevators(Specs);
}

void ASpaceShip::PopulateShipElevators(const TArray<FSpaceShipElevatorSpec>& Specs)
{
	for (UStaticMeshComponent* OldAux : ShipElevatorAuxMeshes)
	{
		if (IsValid(OldAux))
		{
			OldAux->DestroyComponent();
		}
	}
	ShipElevatorAuxMeshes.Reset();
	ShipElevatorAuxMats.Reset();
	for (UStaticMeshComponent* OldCab : ShipElevatorCabMeshes)
	{
		if (IsValid(OldCab))
		{
			OldCab->DestroyComponent();
		}
	}
	ShipElevatorCabMeshes.Reset();
	ShipElevatorRuntimes.Reset();

	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* DoorMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Materials/PBR/Instances/MI_PBR_DarkSlateMetal.MI_PBR_DarkSlateMetal"));
	UMaterialInterface* GlowBaseMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_Prop.M_Prop"));

	for (const FSpaceShipElevatorSpec& Spec : Specs)
	{
		if (Spec.Stops.Num() < 2)
		{
			continue;
		}
		FShipElevatorRuntime Elev;
		Elev.ShaftId = Spec.ShaftId;
		Elev.Domain = Spec.Domain;
		Elev.Style = Spec.Style;
		Elev.SpeedCmPerSec = FMath::Max(Spec.SpeedMps, 0.5) * 100.0;
		Elev.CabSizeCm = FVector(
			FMath::Max(Spec.CabSizeM.X, 1.0),
			FMath::Max(Spec.CabSizeM.Y, 1.0),
			FMath::Max(Spec.CabSizeM.Z, 2.0)) * 100.0;
		Elev.CabYawDeg = Spec.CabYawDeg;
		Elev.CabOriginLocalCm = Spec.CabOriginLocalM * 100.0;
		Elev.bSynthetic = Spec.bSynthetic;

		for (const FSpaceShipElevatorStopSpec& StopSpec : Spec.Stops)
		{
			FShipElevatorStop Stop;
			Stop.FloorIdx = StopSpec.FloorIdx;
			Stop.Label = StopSpec.Label;
			Stop.ZLocalM = StopSpec.ZLocalM;
			Stop.PortalLocalCm = StopSpec.PortalLocalM * 100.0;
			Stop.DoorFacingYawDeg = StopSpec.DoorFacingYawDeg;
			Stop.bHasDoorFacing = StopSpec.bHasDoorFacing;
			Elev.Stops.Add(MoveTemp(Stop));
		}

		int32 StartIdx = 0;
		double BestZDiff = TNumericLimits<double>::Max();
		for (int32 i = 0; i < Elev.Stops.Num(); ++i)
		{
			const double Diff = FMath::Abs(Elev.Stops[i].ZLocalM - Spec.CabOriginLocalM.Z);
			if (Diff < BestZDiff)
			{
				BestZDiff = Diff;
				StartIdx = i;
			}
		}

		Elev.CurrentStopIdx = StartIdx;
		Elev.TargetStopIdx = StartIdx;
		Elev.CurrentZLocalCm = Elev.Stops[StartIdx].ZLocalM * 100.0;
		Elev.StartZLocalCm = Elev.CurrentZLocalCm;
		Elev.CabOriginLocalCm.Z = Elev.CurrentZLocalCm;
		Elev.CurrentYawDeg = Elev.Stops[StartIdx].bHasDoorFacing ? Elev.Stops[StartIdx].DoorFacingYawDeg : Elev.CabYawDeg;
		Elev.StartYawDeg = Elev.CurrentYawDeg;
		Elev.TargetYawDeg = Elev.CurrentYawDeg;
		Elev.bMoving = false;
		Elev.Phase = ESpaceElevatorPhase::IdleOpen;
		Elev.InnerDoorAlpha = 1.0;
		Elev.OuterDoorAlpha = 1.0;
		Elev.TravelProgress01 = 0.0;
		Elev.Fsm.ResetAt(Elev.CurrentZLocalCm);

		const int32 PanelCount = FMath::Min(Spec.CallPanelLocalM.Num(), Spec.CallPanelStopIdx.Num());
		for (int32 i = 0; i < PanelCount; ++i)
		{
			Elev.CallPanelLocalCm.Add(Spec.CallPanelLocalM[i] * 100.0);
			Elev.CallPanelStopIdx.Add(Spec.CallPanelStopIdx[i]);
		}
		if (Elev.CallPanelLocalCm.IsEmpty())
		{
			for (int32 i = 0; i < Elev.Stops.Num(); ++i)
			{
				Elev.CallPanelLocalCm.Add(Elev.Stops[i].PortalLocalCm + FVector(0.0, 0.0, 135.0));
				Elev.CallPanelStopIdx.Add(i);
			}
		}

		UStaticMesh* LoadedCabMesh = nullptr;
		FString ResolvedCabObjPath;
		if (!Spec.CabMeshPath.IsEmpty() && ResolveOptionalStaticMeshPath(Spec.CabMeshPath, ResolvedCabObjPath))
		{
			LoadedCabMesh = LoadObject<UStaticMesh>(nullptr, *ResolvedCabObjPath);
		}

		UStaticMeshComponent* CabComp = NewObject<UStaticMeshComponent>(this);
		CabComp->SetupAttachment(Frame);
		CabComp->SetMobility(EComponentMobility::Movable);
		if (LoadedCabMesh)
		{
			CabComp->SetStaticMesh(LoadedCabMesh);
			CabComp->SetCollisionProfileName(TEXT("BlockAll"));
		}
		else
		{
			CabComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		CabComp->SetCanEverAffectNavigation(false);
		CabComp->SetRelativeTransform(ShipElevatorCabLocalTransform(Elev));
		if (GetWorld())
		{
			CabComp->RegisterComponent();
		}
		Elev.CabMesh = CabComp;
		ShipElevatorCabMeshes.Add(CabComp);

		// Spawn animated bi-parting inner cab door leaves & illuminated header floor progress bar.
		if (CubeMesh && LoadedCabMesh)
		{
			const FVector LeafScale((Elev.CabSizeCm.X * 0.42) / 100.0, 0.06, (Elev.CabSizeCm.Z * 0.84) / 100.0);
			auto MakeDoorLeaf = [&]() -> UStaticMeshComponent*
			{
				UStaticMeshComponent* Leaf = NewObject<UStaticMeshComponent>(this);
				Leaf->SetupAttachment(CabComp);
				Leaf->SetMobility(EComponentMobility::Movable);
				Leaf->SetStaticMesh(CubeMesh);
				if (DoorMat)
				{
					Leaf->SetMaterial(0, DoorMat);
				}
				Leaf->SetRelativeScale3D(LeafScale);
				Leaf->SetCollisionProfileName(TEXT("BlockAll"));
				Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Leaf->SetCastShadow(false);
				Leaf->SetCanEverAffectNavigation(false);
				if (GetWorld())
				{
					Leaf->RegisterComponent();
				}
				ShipElevatorAuxMeshes.Add(Leaf);
				return Leaf;
			};
			Elev.CabDoorL = MakeDoorLeaf();
			Elev.CabDoorR = MakeDoorLeaf();

			UStaticMeshComponent* Bar = NewObject<UStaticMeshComponent>(this);
			Bar->SetupAttachment(CabComp);
			Bar->SetMobility(EComponentMobility::Movable);
			Bar->SetStaticMesh(CubeMesh);
			Bar->SetRelativeLocation(FVector(0.0, -(Elev.CabSizeCm.Y * 0.43), Elev.CabSizeCm.Z * 0.90));
			Bar->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Bar->SetCastShadow(false);
			Bar->SetCanEverAffectNavigation(false);
			if (GlowBaseMat)
			{
				UMaterialInstanceDynamic* BarMat = UMaterialInstanceDynamic::Create(GlowBaseMat, Bar);
				BarMat->SetVectorParameterValue(TEXT("Color"), FLinearColor::Black);
				BarMat->SetVectorParameterValue(TEXT("Glow"), FLinearColor(0.18f, 0.88f, 1.0f) * 5.0f);
				Bar->SetMaterial(0, BarMat);
				Elev.ProgressBarMat = BarMat;
				ShipElevatorAuxMats.Add(BarMat);
			}
			if (GetWorld())
			{
				Bar->RegisterComponent();
			}
			Elev.ProgressBarMesh = Bar;
			ShipElevatorAuxMeshes.Add(Bar);
		}
		UpdateShipElevatorVisuals(Elev);
		ShipElevatorRuntimes.Add(MoveTemp(Elev));
	}
}

bool ASpaceShip::HasMovingShipElevator() const
{
	for (const FShipElevatorRuntime& Elev : ShipElevatorRuntimes)
	{
		if (Elev.bMoving)
		{
			return true;
		}
	}
	return false;
}

bool ASpaceShip::IsInsideShipElevator(const FVector& WorldPosCm) const
{
	if (ShipElevatorRuntimes.IsEmpty())
	{
		return false;
	}
	const FVector LocalPosCm = GetActorTransform().InverseTransformPositionNoScale(WorldPosCm);
	for (const FShipElevatorRuntime& Elev : ShipElevatorRuntimes)
	{
		if (IsPointInsideShipElevatorCab(Elev, LocalPosCm))
		{
			return true;
		}
	}
	return false;
}

bool ASpaceShip::FindNearbyShipElevator(const FVector& WorldPosCm, int32& OutElevIdx, int32& OutNextStopIdx, FString& OutPrompt) const
{
	OutElevIdx = INDEX_NONE;
	OutNextStopIdx = INDEX_NONE;
	OutPrompt.Reset();
	if (ShipElevatorRuntimes.IsEmpty())
	{
		return false;
	}

	const FVector LocalPosCm = GetActorTransform().InverseTransformPositionNoScale(WorldPosCm);

	// Priority 1: Standing inside a ship elevator cab -> cycle to the next deck stop.
	for (int32 ElevIdx = 0; ElevIdx < ShipElevatorRuntimes.Num(); ++ElevIdx)
	{
		const FShipElevatorRuntime& Elev = ShipElevatorRuntimes[ElevIdx];
		if (Elev.Stops.Num() < 2)
		{
			continue;
		}
		if (IsPointInsideShipElevatorCab(Elev, LocalPosCm))
		{
			if (Elev.bMoving)
			{
				return false;
			}
			const int32 CurIdx = FMath::Clamp(Elev.CurrentStopIdx, 0, Elev.Stops.Num() - 1);
			const int32 NextIdx = (CurIdx + 1) % Elev.Stops.Num();
			const FShipElevatorStop& NextStop = Elev.Stops[NextIdx];
			OutElevIdx = ElevIdx;
			OutNextStopIdx = NextIdx;
			OutPrompt = FString::Printf(TEXT("ELEVATOR -> %s%s"),
				*NextStop.Label, *FormatShipElevatorHeightSuffix(NextStop.Label, NextStop.ZLocalM));
			return true;
		}
	}

	// Priority 2: Standing near any deck call panel or landing portal -> summon cab to this deck
	// if elsewhere, or send to the next deck if the cab is already waiting here.
	constexpr double CallReachCm = 240.0;
	double BestDistSq = FMath::Square(CallReachCm);
	for (int32 ElevIdx = 0; ElevIdx < ShipElevatorRuntimes.Num(); ++ElevIdx)
	{
		const FShipElevatorRuntime& Elev = ShipElevatorRuntimes[ElevIdx];
		if (Elev.Stops.Num() < 2 || Elev.bMoving)
		{
			continue;
		}
		const int32 PanelCount = FMath::Min(Elev.CallPanelLocalCm.Num(), Elev.CallPanelStopIdx.Num());
		for (int32 PanelIdx = 0; PanelIdx < PanelCount; ++PanelIdx)
		{
			const int32 StopIdx = Elev.CallPanelStopIdx[PanelIdx];
			if (!Elev.Stops.IsValidIndex(StopIdx))
			{
				continue;
			}
			const FShipElevatorStop& Stop = Elev.Stops[StopIdx];
			const double FloorZCm = Stop.ZLocalM * 100.0;
			const double DzFromFloor = LocalPosCm.Z - FloorZCm;
			if (DzFromFloor < -60.0 || DzFromFloor > 240.0)
			{
				continue;
			}
			const double PanelDistSq = FVector::DistSquared2D(LocalPosCm, Elev.CallPanelLocalCm[PanelIdx]);
			const double PortalDistSq = FVector::DistSquared2D(LocalPosCm, Stop.PortalLocalCm);
			const double DistSq = FMath::Min(PanelDistSq, PortalDistSq);
			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				OutElevIdx = ElevIdx;
				if (Elev.CurrentStopIdx != StopIdx)
				{
					OutNextStopIdx = StopIdx;
					OutPrompt = FString::Printf(TEXT("CALL ELEVATOR -> %s%s"),
						*Stop.Label, *FormatShipElevatorHeightSuffix(Stop.Label, Stop.ZLocalM));
				}
				else
				{
					const int32 NextIdx = (StopIdx + 1) % Elev.Stops.Num();
					const FShipElevatorStop& NextStop = Elev.Stops[NextIdx];
					OutNextStopIdx = NextIdx;
					OutPrompt = FString::Printf(TEXT("ELEVATOR -> %s%s"),
						*NextStop.Label, *FormatShipElevatorHeightSuffix(NextStop.Label, NextStop.ZLocalM));
				}
			}
		}
	}
	return OutElevIdx != INDEX_NONE;
}

bool ASpaceShip::ActivateShipElevator(const int32 ElevIdx, const int32 TargetStopIdx)
{
	if (!ShipElevatorRuntimes.IsValidIndex(ElevIdx))
	{
		return false;
	}
	FShipElevatorRuntime& Elev = ShipElevatorRuntimes[ElevIdx];
	if (!Elev.Stops.IsValidIndex(TargetStopIdx))
	{
		return false;
	}
	const double GoalZCm = Elev.Stops[TargetStopIdx].ZLocalM * 100.0;
	const double GoalYawDeg = Elev.Stops[TargetStopIdx].bHasDoorFacing
		? Elev.Stops[TargetStopIdx].DoorFacingYawDeg
		: Elev.CabYawDeg;
	const double DistCm = FMath::Abs(GoalZCm - Elev.CurrentZLocalCm);

	if (!Elev.bMoving && Elev.CurrentStopIdx == TargetStopIdx && DistCm < 0.5)
	{
		Elev.CurrentZLocalCm = GoalZCm;
		Elev.CurrentYawDeg = GoalYawDeg;
		Elev.Fsm.ResetAt(GoalZCm);
		Elev.Phase = Elev.Fsm.Phase;
		if (Elev.CabMesh)
		{
			Elev.CabMesh->SetRelativeTransform(ShipElevatorCabLocalTransform(Elev), false, nullptr, ETeleportType::TeleportPhysics);
		}
		UpdateShipElevatorVisuals(Elev);
		return false;
	}

	Elev.StartZLocalCm = Elev.CurrentZLocalCm;
	Elev.TargetStopIdx = TargetStopIdx;
	Elev.StartYawDeg = Elev.CurrentYawDeg;
	Elev.TargetYawDeg = GoalYawDeg;
	Elev.TravelElapsedSec = 0.0;
	Elev.Fsm.StartTrip(Elev.CurrentZLocalCm, GoalZCm, Elev.SpeedCmPerSec);
	Elev.TravelDurationSec = Elev.Fsm.TotalCycleDurationSec();
	Elev.Phase = Elev.Fsm.Phase;
	Elev.InnerDoorAlpha = Elev.Fsm.InnerDoorAlpha;
	Elev.OuterDoorAlpha = Elev.Fsm.OuterDoorAlpha;
	Elev.TravelProgress01 = 0.0;
	Elev.bMoving = true;

	const FVector CabWorldCm = GetActorTransform().TransformPositionNoScale(
		FVector(Elev.CabOriginLocalCm.X, Elev.CabOriginLocalCm.Y, Elev.CurrentZLocalCm + 120.0));
	SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::DoorSlideClose, CabWorldCm, 0.72f);

	UE_LOG(LogTemp, Display, TEXT("[ship:elev] %s (%s) -> stop %d (%s, %.1fm -> %.1fm, %.2fs)"),
		*Class().Id, *Elev.ShaftId, TargetStopIdx, *Elev.Stops[TargetStopIdx].Label,
		Elev.StartZLocalCm * 0.01, GoalZCm * 0.01, Elev.TravelDurationSec);
	return true;
}

void ASpaceShip::StepShipElevators(const float DeltaSeconds)
{
	// Zero-cost idle early-out.
	if (DeltaSeconds <= 0.f || ShipElevatorRuntimes.IsEmpty() || !HasMovingShipElevator())
	{
		return;
	}
	const double Dt = FMath::Min(static_cast<double>(DeltaSeconds), 1.0);
	const FTransform ShipTransform = GetActorTransform();
	const FVector ShipUp = GetActorUpVector();

	for (FShipElevatorRuntime& Elev : ShipElevatorRuntimes)
	{
		if (!Elev.bMoving)
		{
			continue;
		}
		if (!Elev.Stops.IsValidIndex(Elev.TargetStopIdx))
		{
			Elev.bMoving = false;
			continue;
		}

		const double PrevZCm = Elev.CurrentZLocalCm;
		const FTransform PrevCabLocal = ShipElevatorCabLocalTransform(Elev);
		const double GoalZCm = Elev.Stops[Elev.TargetStopIdx].ZLocalM * 100.0;
		const bool bAscending = GoalZCm >= Elev.StartZLocalCm;

		Elev.TravelElapsedSec += Dt;
		const SpaceElevatorKinematics::FFsmStepResult Res = Elev.Fsm.Step(Dt);
		Elev.Phase = Elev.Fsm.Phase;
		Elev.CurrentZLocalCm = Res.ZLocalCm;
		Elev.InnerDoorAlpha = Res.InnerDoorAlpha;
		Elev.OuterDoorAlpha = Res.OuterDoorAlpha;
		Elev.TravelProgress01 = Res.TravelProgress01;

		const FVector CabWorldCm = ShipTransform.TransformPositionNoScale(
			FVector(Elev.CabOriginLocalCm.X, Elev.CabOriginLocalCm.Y, Elev.CurrentZLocalCm + 120.0));
		if (Res.bDepartLocked)
		{
			SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::ElevatorLatch, CabWorldCm, 0.75f);
		}
		if (Res.bArrivedAtFloor)
		{
			SpaceMechAudio::PlayOneShot(GetWorld(),
				bAscending ? ESpaceMechSound::ElevatorChimeUp : ESpaceMechSound::ElevatorChimeDown,
				CabWorldCm, 0.85f);
		}
		if (Res.bDoorsStartedOpening)
		{
			SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::DoorSlideOpen, CabWorldCm, 0.72f);
		}

		if (Res.bCycleCompleted)
		{
			Elev.CurrentZLocalCm = GoalZCm;
			Elev.CurrentYawDeg = Elev.TargetYawDeg;
			Elev.CurrentStopIdx = Elev.TargetStopIdx;
			Elev.bMoving = false;
		}
		else
		{
			const double YawAlpha = SpaceElevatorKinematics::QuinticSmoothStep(Res.TravelProgress01);
			const double DeltaYaw = FMath::FindDeltaAngleDegrees(Elev.StartYawDeg, Elev.TargetYawDeg);
			Elev.CurrentYawDeg = Elev.StartYawDeg + DeltaYaw * YawAlpha;
		}

		const double DeltaZCm = Elev.CurrentZLocalCm - PrevZCm;
		const FTransform NewCabLocal = ShipElevatorCabLocalTransform(Elev, Res.VisualSettleZCm);

		TArray<AActor*> Riders;
		if (UWorld* World = GetWorld(); World && FMath::Abs(DeltaZCm) > 1.0e-4)
		{
			const FTransform PrevCabWorld = PrevCabLocal * ShipTransform;
			const double HalfX = Elev.CabSizeCm.X * 0.5;
			const double HalfY = Elev.CabSizeCm.Y * 0.5;
			auto CollectIfInside = [&](AActor* Actor)
			{
				if (!IsValid(Actor))
				{
					return;
				}
				const FVector CabLocal = PrevCabWorld.InverseTransformPositionNoScale(Actor->GetActorLocation());
				if (FMath::Abs(CabLocal.X) <= HalfX
					&& FMath::Abs(CabLocal.Y) <= HalfY
					&& CabLocal.Z >= -20.0
					&& CabLocal.Z <= Elev.CabSizeCm.Z - 10.0)
				{
					Riders.Add(Actor);
				}
			};
			for (TActorIterator<ASpaceCharacter> It(World); It; ++It)
			{
				if (!It->IsRiding())
				{
					CollectIfInside(*It);
				}
			}
			for (TActorIterator<ASpaceNpc> It(World); It; ++It)
			{
				CollectIfInside(*It);
			}
		}

		const FVector WorldDelta = ShipUp * DeltaZCm;
		auto CarryRiders = [&Riders, &WorldDelta]()
		{
			for (AActor* Rider : Riders)
			{
				if (IsValid(Rider))
				{
					Rider->SetActorLocation(Rider->GetActorLocation() + WorldDelta, false, nullptr, ETeleportType::TeleportPhysics);
				}
			}
		};

		if (DeltaZCm > 0.0)
		{
			CarryRiders();
			if (Elev.CabMesh)
			{
				Elev.CabMesh->SetRelativeTransform(NewCabLocal, false, nullptr, ETeleportType::TeleportPhysics);
			}
		}
		else
		{
			if (Elev.CabMesh)
			{
				Elev.CabMesh->SetRelativeTransform(NewCabLocal, false, nullptr, ETeleportType::TeleportPhysics);
			}
			CarryRiders();
		}

		for (AActor* Rider : Riders)
		{
			if (ASpaceCharacter* Char = Cast<ASpaceCharacter>(Rider))
			{
				if (Elev.CabMesh && Char->GetMovementBaseObject() == Elev.CabMesh.Get())
				{
					if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
					{
						Move->SaveBaseLocation();
					}
				}
			}
		}
		UpdateShipElevatorVisuals(Elev);
	}
}

// --- shared manufacturer sliding interior bulkhead doors (Track A1) --------------------------

namespace
{
	const TCHAR* ResolveSharedDoorKitSlug(const FSpaceShipClass& Kind)
	{
		const FString LowerId = Kind.Id.ToLower();
		if (LowerId.StartsWith(TEXT("kestrel"))
			|| LowerId.StartsWith(TEXT("nightjar"))
			|| LowerId.StartsWith(TEXT("shrike"))
			|| Kind.Maker.Contains(TEXT("Varda"), ESearchCase::IgnoreCase))
		{
			return TEXT("varda_chevron");
		}
		if (LowerId.StartsWith(TEXT("sovereign"))
			|| LowerId.StartsWith(TEXT("foundry"))
			|| Kind.Maker.Contains(TEXT("Aurelian"), ESearchCase::IgnoreCase))
		{
			return TEXT("aurelian_blast");
		}
		return TEXT("tessel_leaf");
	}

	bool IsExcludedExteriorOrShaftPassName(const FString& PassName)
	{
		return PassName.Contains(TEXT("ramp"), ESearchCase::IgnoreCase)
			|| PassName.Contains(TEXT("hangar"), ESearchCase::IgnoreCase)
			|| PassName.Contains(TEXT("portal"), ESearchCase::IgnoreCase)
			|| PassName.Contains(TEXT("lift"), ESearchCase::IgnoreCase)
			|| PassName.Contains(TEXT("broadside"), ESearchCase::IgnoreCase);
	}
}

double ASpaceShip::InteriorDoorOpenAlpha(const int32 DoorIndex) const
{
	return InteriorDoors.IsValidIndex(DoorIndex) ? InteriorDoors[DoorIndex].SmoothAlpha : 0.0;
}

void ASpaceShip::SetInteriorDoorAlpha(const int32 DoorIndex, const double Alpha)
{
	if (!InteriorDoors.IsValidIndex(DoorIndex))
	{
		return;
	}
	const double Clamped = FMath::Clamp(Alpha, 0.0, 1.0);
	FShipInteriorDoorRuntime& Door = InteriorDoors[DoorIndex];
	Door.RawAlpha = Clamped;
	Door.SmoothAlpha = Clamped;
	UpdateInteriorDoorVisuals(Door);
}

void ASpaceShip::UpdateInteriorDoorVisuals(FShipInteriorDoorRuntime& Door)
{
	// Shared door leaves are authored in Blender +Y (left leaf) / -Y (right leaf), which UE Interchange
	// imports as local -Y (LeafL) / +Y (LeafR); sliding LeafL along -SlideAxisLocal and LeafR along +SlideAxisLocal
	// separates both leaves cleanly outward from the center meeting seam (Y = 0) into bulkhead pockets.
	const double SlideCm = Door.SlideDistCm * Door.SmoothAlpha;
	const bool bSolid = Door.SmoothAlpha < 0.68;
	const ECollisionEnabled::Type ColState = bSolid ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision;
	if (UStaticMeshComponent* LeftComp = Door.LeafL.Get())
	{
		LeftComp->SetRelativeLocationAndRotation(Door.CenterLocalCm - Door.SlideAxisLocal * SlideCm, Door.ClosedRotLocal);
		LeftComp->SetCollisionEnabled(ColState);
	}
	if (UStaticMeshComponent* RightComp = Door.LeafR.Get())
	{
		RightComp->SetRelativeLocationAndRotation(Door.CenterLocalCm + Door.SlideAxisLocal * SlideCm, Door.ClosedRotLocal);
		RightComp->SetCollisionEnabled(ColState);
	}
}

void ASpaceShip::BuildInteriorDoors()
{
	for (UStaticMeshComponent* OldLeaf : InteriorDoorMeshes)
	{
		if (IsValid(OldLeaf))
		{
			OldLeaf->DestroyComponent();
		}
	}
	InteriorDoorMeshes.Reset();
	InteriorDoors.Reset();

	const FSpaceShipClass& Kind = Class();
	const bool bIsV7Ship = Kind.Id.EndsWith(TEXT("_v7")) || ActiveHullMeshPath.StartsWith(TEXT("/Game/Art/Ships/V7/"));
	if (!bIsV7Ship || !Kind.bWalkIn || Kind.Passes.IsEmpty())
	{
		return;
	}

	const TCHAR* KitSlug = ResolveSharedDoorKitSlug(Kind);
	const FString RawLeftPkg = FString::Printf(TEXT("/Game/Art/Ships/V7/SharedDoors/SM_v7_door_%s_l"), KitSlug);
	const FString RawRightPkg = FString::Printf(TEXT("/Game/Art/Ships/V7/SharedDoors/SM_v7_door_%s_r"), KitSlug);

	FString LeftObjPath;
	FString RightObjPath;
	if (!ResolveOptionalStaticMeshPath(RawLeftPkg, LeftObjPath)
		|| !ResolveOptionalStaticMeshPath(RawRightPkg, RightObjPath))
	{
		// Shared bulkhead door .uassets not yet imported on disk — cleanly keep 0 spawned leaves.
		return;
	}

	UStaticMesh* LeftMesh = LoadObject<UStaticMesh>(nullptr, *LeftObjPath);
	UStaticMesh* RightMesh = LoadObject<UStaticMesh>(nullptr, *RightObjPath);
	if (!LeftMesh || !RightMesh)
	{
		return;
	}

	// Optional companion non-Nanite glass viewport overlays split out during shared-door import.
	UStaticMesh* LeftGlassMesh = nullptr;
	UStaticMesh* RightGlassMesh = nullptr;
	FString LeftGlassObjPath;
	FString RightGlassObjPath;
	if (ResolveOptionalStaticMeshPath(RawLeftPkg + TEXT("_glass"), LeftGlassObjPath))
	{
		LeftGlassMesh = LoadObject<UStaticMesh>(nullptr, *LeftGlassObjPath);
	}
	if (ResolveOptionalStaticMeshPath(RawRightPkg + TEXT("_glass"), RightGlassObjPath))
	{
		RightGlassMesh = LoadObject<UStaticMesh>(nullptr, *RightGlassObjPath);
	}

	for (const FSpacePassSpec& Pass : Kind.Passes)
	{
		if (Pass.bStairs)
		{
			continue;
		}
		// Strictly interior doors connecting two valid same-deck compartments (skips exterior ramp/airlock/hangar mouths).
		if (!Kind.Compartments.IsValidIndex(Pass.Room[0]) || !Kind.Compartments.IsValidIndex(Pass.Room[1]))
		{
			continue;
		}
		if (FMath::Abs(Pass.MouthM[0].Z - Pass.MouthM[1].Z) > 0.6)
		{
			continue;
		}
		if (IsExcludedExteriorOrShaftPassName(Pass.Name))
		{
			continue;
		}
		// Skip open-archway passes synthesized from walk_graph edges in LayOutCompartments().
		const FString SynthName0 = FString::Printf(TEXT("%s_%s"),
			*Kind.Compartments[Pass.Room[0]].Name, *Kind.Compartments[Pass.Room[1]].Name);
		const FString SynthName1 = FString::Printf(TEXT("%s_%s"),
			*Kind.Compartments[Pass.Room[1]].Name, *Kind.Compartments[Pass.Room[0]].Name);
		if (Pass.Name == SynthName0 || Pass.Name == SynthName1)
		{
			continue;
		}

		FShipInteriorDoorRuntime Door;
		Door.Name = Pass.Name;
		Door.CenterLocalCm = ((Pass.MouthM[0] + Pass.MouthM[1]) * 0.5) * 100.0;
		Door.NormalLocal = FVector(Pass.IntoM[0].X, Pass.IntoM[0].Y, 0.0).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
		Door.SlideAxisLocal = FVector::CrossProduct(FVector::UpVector, Door.NormalLocal).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);
		Door.ClosedRotLocal = FRotationMatrix::MakeFromXZ(Door.NormalLocal, FVector::UpVector).ToQuat();
		Door.SlideDistCm = 72.0;

		auto SpawnDoorLeaf = [&](UStaticMesh* LeafMesh, UStaticMesh* GlassOverlayMesh) -> UStaticMeshComponent*
		{
			UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this);
			Comp->SetupAttachment(Frame);
			Comp->SetMobility(EComponentMobility::Movable);
			Comp->SetStaticMesh(LeafMesh);
			Comp->SetCollisionProfileName(TEXT("BlockAll"));
			Comp->SetCanEverAffectNavigation(false);
			if (GetWorld())
			{
				Comp->RegisterComponent();
			}
			InteriorDoorMeshes.Add(Comp);
			if (GlassOverlayMesh)
			{
				UStaticMeshComponent* GlassComp = NewObject<UStaticMeshComponent>(this);
				GlassComp->SetupAttachment(Comp);
				GlassComp->SetMobility(EComponentMobility::Movable);
				GlassComp->SetStaticMesh(GlassOverlayMesh);
				GlassComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				GlassComp->SetCastShadow(false);
				GlassComp->SetCanEverAffectNavigation(false);
				if (GetWorld())
				{
					GlassComp->RegisterComponent();
				}
				InteriorDoorMeshes.Add(GlassComp);
			}
			return Comp;
		};

		Door.LeafL = SpawnDoorLeaf(LeftMesh, LeftGlassMesh);
		Door.LeafR = SpawnDoorLeaf(RightMesh, RightGlassMesh);
		UpdateInteriorDoorVisuals(Door);
		InteriorDoors.Add(MoveTemp(Door));
	}
}

void ASpaceShip::TickInteriorDoors(const double Dt)
{
	if (InteriorDoors.IsEmpty() || Dt <= 0.0)
	{
		return;
	}

	// Collect feet positions (in ship-local cm) of upright characters & NPCs within this ship's expanded hull bounds.
	const FTransform ShipXform = GetActorTransform();
	TArray<FVector> OccupantsLocalCm;
	if (UWorld* World = GetWorld())
	{
		const FSpaceShipClass& Kind = Class();
		const FBox HullCheckCm(
			(Kind.HullMiddleM - Kind.HullHalfM - FVector(3.0, 3.0, 2.0)) * 100.0,
			(Kind.HullMiddleM + Kind.HullHalfM + FVector(3.0, 3.0, 2.0)) * 100.0);

		auto AddIfNearby = [&](const FVector& FeetWorldCm)
		{
			const FVector LocalCm = ShipXform.InverseTransformPositionNoScale(FeetWorldCm);
			if (HullCheckCm.IsInsideOrOn(LocalCm))
			{
				OccupantsLocalCm.Add(LocalCm);
			}
		};

		for (TActorIterator<ASpaceCharacter> CharIt(World); CharIt; ++CharIt)
		{
			if (!CharIt->IsRiding())
			{
				AddIfNearby(CharIt->GetActorLocation() - CharIt->GetActorUpVector() * 90.0);
			}
		}
		for (TActorIterator<ASpaceNpc> NpcIt(World); NpcIt; ++NpcIt)
		{
			if (NpcIt->IsUpright())
			{
				AddIfNearby(NpcIt->Feet());
			}
		}
	}

	constexpr double OpenRadiusSqCm = 240.0 * 240.0;
	constexpr double DeniedRadiusSqCm = 140.0 * 140.0;
	constexpr double PinchHalfNormalCm = 55.0;
	constexpr double PinchHalfWidthCm = 95.0;
	constexpr double HoldOpenDurationSec = 1.1;
	constexpr double OpenSpeedPerSec = 1.0 / 0.55;
	constexpr double CloseSpeedPerSec = 1.0 / 0.70;

	for (FShipInteriorDoorRuntime& Door : InteriorDoors)
	{
		Door.DeniedSoundCooldown = FMath::Max(Door.DeniedSoundCooldown - Dt, 0.0);

		bool bPersonNear = false;
		bool bPersonCloseLocked = false;
		bool bPersonInPinchZone = false;
		for (const FVector& PosCm : OccupantsLocalCm)
		{
			const FVector Delta = PosCm - Door.CenterLocalCm;
			if (Delta.Z < -45.0 || Delta.Z > 235.0)
			{
				continue;
			}
			const double DistSq2D = Delta.X * Delta.X + Delta.Y * Delta.Y;
			if (DistSq2D <= OpenRadiusSqCm)
			{
				bPersonNear = true;
				if (DistSq2D <= DeniedRadiusSqCm)
				{
					bPersonCloseLocked = true;
				}
				const double NormalAbs = FMath::Abs(FVector::DotProduct(Delta, Door.NormalLocal));
				const double SlideAbs = FMath::Abs(FVector::DotProduct(Delta, Door.SlideAxisLocal));
				if (NormalAbs <= PinchHalfNormalCm && SlideAbs <= PinchHalfWidthCm)
				{
					bPersonInPinchZone = true;
					break;
				}
			}
		}

		bool bTargetOpen = false;
		if (bPersonInPinchZone)
		{
			// Anti-pinch safety: anyone standing inside the doorway aperture always re-opens the leaves immediately.
			bTargetOpen = true;
			Door.HoldOpenClock = FMath::Max(Door.HoldOpenClock, 0.45);
		}
		else if (bPersonNear && !bDoorsLocked)
		{
			bTargetOpen = true;
			Door.HoldOpenClock = HoldOpenDurationSec;
		}
		else
		{
			if (bPersonCloseLocked && bDoorsLocked && Door.RawAlpha < 0.05 && Door.DeniedSoundCooldown <= 0.0)
			{
				const FVector DoorWorldCm = ShipXform.TransformPositionNoScale(Door.CenterLocalCm + FVector(0.0, 0.0, 120.0));
				SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::DoorDenied, DoorWorldCm, 0.65f);
				Door.DeniedSoundCooldown = 2.0;
			}
			Door.HoldOpenClock = FMath::Max(Door.HoldOpenClock - Dt, 0.0);
			bTargetOpen = !bDoorsLocked && (Door.HoldOpenClock > 0.0);
		}

		const double PrevRaw = Door.RawAlpha;
		const double GoalRaw = bTargetOpen ? 1.0 : 0.0;
		const double Rate = bTargetOpen ? OpenSpeedPerSec : CloseSpeedPerSec;
		Door.RawAlpha = FMath::FInterpConstantTo(Door.RawAlpha, GoalRaw, Dt, Rate);

		const bool bMovingOpen = bTargetOpen && Door.RawAlpha > PrevRaw + 1.0e-5;
		const bool bMovingClose = !bTargetOpen && Door.RawAlpha < PrevRaw - 1.0e-5;
		if (bMovingOpen && !Door.bWasOpening)
		{
			const FVector DoorWorldCm = ShipXform.TransformPositionNoScale(Door.CenterLocalCm + FVector(0.0, 0.0, 120.0));
			SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::DoorSlideOpen, DoorWorldCm, 0.68f);
		}
		else if (bMovingClose && !Door.bWasClosing)
		{
			const FVector DoorWorldCm = ShipXform.TransformPositionNoScale(Door.CenterLocalCm + FVector(0.0, 0.0, 120.0));
			SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::DoorSlideClose, DoorWorldCm, 0.64f);
		}
		Door.bWasOpening = bMovingOpen;
		Door.bWasClosing = bMovingClose;

		if (Door.RawAlpha != PrevRaw)
		{
			Door.SmoothAlpha = SpaceElevatorKinematics::QuinticSmoothStep(Door.RawAlpha);
			UpdateInteriorDoorVisuals(Door);
		}
	}
}
