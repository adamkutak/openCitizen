#include "SpaceShip.h"

#include "SpaceEffects.h"
#include "SpaceShipCourse.h"
#include "SpaceShipReturn.h"
#include "SpaceShrike.h"
#include "SpaceFighterSeat.h"
#include "SpaceSeatLevel.h"
#include "SpaceIntakeLight.h"
#include "SpaceShipStance.h"
#include "SpaceSlopeLanding.h"
#include "SpaceWyvernSecond.h"
#include "SpaceWyvernCabin.h"
#include "SpaceWyvernGlass.h"
#include "SpaceWyvernHelm.h"
#include "SpaceWyvernView.h"
#include "SpaceWyvernTransferRig.h"

#include "SpaceOptions.h"

#include "Algo/Sort.h"
#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "CanvasTypes.h"
#include "RHIUtilities.h"
#include "RenderingThread.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TextureResource.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PlanetActor.h"
#include "SpaceShipSky.h"
#include "PlanetUnreal.h"
#include "SpaceAnimInstance.h"
#include "SpaceCharacter.h"
#include "SpaceDiegeticScreen.h"
#include "SpaceGameMode.h"
#include "SpaceMechAudio.h"
#include "SpaceSite.h"
#include "SpaceInstruments.h"
#include "SpacePaint.h"
#include "SpaceSky.h"
#include "SpaceSystem.h"

namespace
{
	// (Where everything of a ship is, and how she handles, is her class's: see FSpaceShipClass.)
	constexpr double MouseRadPerCount = 0.0016;
	constexpr double RollRadPerSecond = 1.1;
	constexpr float RestView = 88.f; // the pilot's angle of view, degrees across

	constexpr double BoltSpeedCm = 180000.0; // 1.8 km a second, on top of the ship's own speed
	constexpr double BoltSeconds = 2.4;      // how long a bolt flies before it fades
	constexpr double BurstSeconds = 0.32;
	constexpr double ShotGapSeconds = 0.085;
	constexpr double ShotCharge = 0.03;      // of the capacitor, per shot
	constexpr double ConvergeCm = 90000.0;   // the guns are set to cross 900 m ahead of the pilot's eye

	// Hyperspace: the room it needs, and how long each stage of a jump lasts.
	constexpr double JumpFloorM = 60000.0;
	constexpr double SpoolSeconds = 3.2;
	constexpr double TunnelSeconds = 2.6;
	constexpr double ArriveSeconds = 1.3;
	constexpr double DriveRechargeSeconds = 14.0;

	// Cruise: the room it needs to engage, the room at which it drops out, how much of the
	// room it will cover in a second, and the fastest it goes at all (3,000 km a second).
	constexpr double CruiseFloorM = 50000.0;
	constexpr double CruiseDropM = 35000.0;
	constexpr double CruisePerSecond = 0.1;
	constexpr double CruiseTopCm = 3.0e8;


	const TCHAR* DisplaySlots[] = {TEXT("display_left"), TEXT("display_centre"), TEXT("display_right")};

	constexpr int32 MaxActiveCabinLamps = 24;

	bool HasRepairTool(const FSpaceInventory& Pack)
	{
		const int32 Tool = Pack.Best(ESpaceItemKind::Tool);
		return Tool >= 0 && SpaceItems::Type(Pack.Stacks()[Tool].Type).Power > 0.0;
	}

	struct FLampSlotMeta
	{
		int32 LampIndex = -1;
		float Lumens = 190000.f;
		FLinearColor Color = FLinearColor(1.f, 0.93f, 0.82f);
	};

	struct FShipLampPool
	{
		FString ClassId;
		bool bDynamic = false;
		bool bInitialized = false;
		FVector LastViewerM = FVector::ZeroVector;
		double RefreshClock = 0.0;
		TArray<FLampSlotMeta> Slots;
	};

	TMap<TWeakObjectPtr<const ASpaceShip>, FShipLampPool>& LampPools()
	{
		static TMap<TWeakObjectPtr<const ASpaceShip>, FShipLampPool> Pools;
		return Pools;
	}

	void PruneLampPools()
	{
		TMap<TWeakObjectPtr<const ASpaceShip>, FShipLampPool>& Pools = LampPools();
		for (auto It = Pools.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid())
			{
				It.RemoveCurrent();
			}
		}
	}

	void BindLampSlot(UPointLightComponent* Light, const FString& ClassId, const int32 LampIndex, FLampSlotMeta& OutSlot)
	{
		if (!Light)
		{
			return;
		}
		FVector PosM = FVector::ZeroVector;
		float RadiusCm = 1150.f;
		float Lumens = 190000.f;
		float SourceRadiusCm = 16.f;
		bool bCockpit = false;
		bool bHangar = false;
		bool bFlood = false;
		FLinearColor Color(1.f, 0.93f, 0.82f);
		if (!SpaceShips::InteriorLamp(ClassId, LampIndex, PosM, RadiusCm, Lumens, SourceRadiusCm, bCockpit, bHangar, bFlood, Color))
		{
			return;
		}
		Light->SetRelativeLocation(PosM * 100.0);
		Light->SetAttenuationRadius(RadiusCm);
		Light->SetSourceRadius(SourceRadiusCm);
		Light->SetIntensity(Lumens);
		Light->SetLightColor(Color);
		// Keep inner-canopy specular glare low on cockpit lights so crystal-clear windshield glass never washes out.
		Light->SetSpecularScale(bCockpit ? 0.12f : 0.65f);
		OutSlot.LampIndex = LampIndex;
		OutSlot.Lumens = Lumens;
		OutSlot.Color = Color;
	}

	void RefreshDynamicLamps(const ASpaceShip* ShipActor, TArray<TObjectPtr<UPointLightComponent>>& PoolLights, FShipLampPool& Pool, const double Dt, const bool bForce)
	{
		if (!ShipActor || !Pool.bDynamic || PoolLights.IsEmpty())
		{
			return;
		}
		const int32 TotalLamps = SpaceShips::InteriorLampCount(Pool.ClassId);
		if (TotalLamps <= 0)
		{
			return;
		}
		Pool.RefreshClock -= Dt;
		FVector ViewerWorldCm = ShipActor->FromShipM(ShipActor->Class().SeatM);
		if (const UWorld* WorldPtr = ShipActor->GetWorld())
		{
			if (const APlayerController* PC = WorldPtr->GetFirstPlayerController())
			{
				if (PC->PlayerCameraManager)
				{
					ViewerWorldCm = PC->PlayerCameraManager->GetCameraLocation();
				}
				else if (const APawn* ViewPawn = PC->GetPawn())
				{
					ViewerWorldCm = ViewPawn->GetActorLocation();
				}
			}
		}
		const FVector ViewerM = ShipActor->ToShipM(ViewerWorldCm);
		if (!bForce && Pool.bInitialized && Pool.RefreshClock > 0.0 && FVector::DistSquared(ViewerM, Pool.LastViewerM) < 1.0)
		{
			return;
		}
		Pool.LastViewerM = ViewerM;
		Pool.RefreshClock = 0.2;
		Pool.bInitialized = true;

		struct FLampRank
		{
			int32 Index;
			double Score;
		};
		TArray<FLampRank> Ranked;
		Ranked.Reserve(TotalLamps);
		for (int32 LampIdx = 0; LampIdx < TotalLamps; ++LampIdx)
		{
			FVector PosM = FVector::ZeroVector;
			float RadiusCm = 0.f;
			float Lumens = 0.f;
			float SourceRadiusCm = 0.f;
			bool bCockpit = false;
			bool bHangar = false;
			bool bFlood = false;
			FLinearColor Color;
			if (!SpaceShips::InteriorLamp(Pool.ClassId, LampIdx, PosM, RadiusCm, Lumens, SourceRadiusCm, bCockpit, bHangar, bFlood, Color))
			{
				continue;
			}
			const double Dx = PosM.X - ViewerM.X;
			const double Dy = PosM.Y - ViewerM.Y;
			const double Dz = FMath::Abs(PosM.Z - ViewerM.Z);
			// Weight vertical separation strongly for standard decks so lights on the viewer's deck take priority,
			// while keeping tall hangar & vehicle hall floods active across their 9 m height.
			const double ZWeight = (bHangar || bFlood) ? 1.1 : 3.0;
			double Score = Dx * Dx + Dy * Dy + (Dz * ZWeight) * (Dz * ZWeight);
			if ((bHangar || bFlood) && ViewerM.Z < 9.5)
			{
				Score *= 0.72;
			}
			Ranked.Add({LampIdx, Score});
		}
		Algo::Sort(Ranked, [](const FLampRank& A, const FLampRank& B) { return A.Score < B.Score; });

		const int32 ActiveCount = FMath::Min(PoolLights.Num(), Ranked.Num());
		TSet<int32> Wanted;
		Wanted.Reserve(ActiveCount);
		for (int32 RankIdx = 0; RankIdx < ActiveCount; ++RankIdx)
		{
			Wanted.Add(Ranked[RankIdx].Index);
		}
		// Keep already-bound lamps in their existing slots to avoid light hopping/flicker while walking.
		Pool.Slots.SetNum(PoolLights.Num());
		TSet<int32> AlreadyBound;
		TArray<int32> FreeSlots;
		for (int32 SlotIdx = 0; SlotIdx < ActiveCount; ++SlotIdx)
		{
			const int32 PrevLamp = Pool.Slots[SlotIdx].LampIndex;
			if (PrevLamp >= 0 && Wanted.Contains(PrevLamp) && !AlreadyBound.Contains(PrevLamp))
			{
				AlreadyBound.Add(PrevLamp);
			}
			else
			{
				FreeSlots.Add(SlotIdx);
			}
		}
		int32 FreeCursor = 0;
		for (int32 RankIdx = 0; RankIdx < ActiveCount && FreeCursor < FreeSlots.Num(); ++RankIdx)
		{
			const int32 Candidate = Ranked[RankIdx].Index;
			if (AlreadyBound.Contains(Candidate))
			{
				continue;
			}
			const int32 SlotIdx = FreeSlots[FreeCursor++];
			BindLampSlot(PoolLights[SlotIdx], Pool.ClassId, Candidate, Pool.Slots[SlotIdx]);
		}
	}
}

ASpaceShip::ASpaceShip()
{
	PrimaryActorTick.bCanEverTick = true;
	const FString DefaultShipClassId = SpaceShips::Has(TEXT("wyvern_v7"))
		? FString(TEXT("wyvern_v7"))
		: FString(TEXT("wyvern"));
	Systems.Fit(SpaceShips::Class(DefaultShipClassId));
	Frame = CreateDefaultSubobject<USceneComponent>(TEXT("Frame"));
	Frame->SetMobility(EComponentMobility::Movable);
	SetRootComponent(Frame);

	Hull = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Hull"));
	Hull->SetupAttachment(Frame);
	Hull->SetMobility(EComponentMobility::Movable);
	// The model's nose points along its +Y; turned so the ship's forward is the actor's +X.
	Hull->SetRelativeRotation(FRotator(0.0, -90.0, 0.0));
	Hull->SetCollisionProfileName(TEXT("BlockAll"));
	Hull->SetCanEverAffectNavigation(false);

	Eye = CreateDefaultSubobject<UCameraComponent>(TEXT("Eye"));
	Eye->SetupAttachment(Frame);
	Eye->SetRelativeLocation(Class().EyeM * 100.0);
	Eye->SetFieldOfView(RestView);
	Eye->SetConstraintAspectRatio(false);
	Eye->bUsePawnControlRotation = false;
}

void ASpaceShip::SetClass(const FString& Id)
{
	const double WasGearM = Class().GearM;
	Systems.Fit(SpaceShips::Class(Id));
	// Standing where the other stood, on gear of her own height.
	// When landed on open ground (not on a pad), seat her solidly on the ground plane so a newly bought
	// large ship like the Citadel matches sloped terrain cleanly.
	const FPad* NearPad = PadInReach();
	const bool bOnPad = NearPad && FVector::Dist(NearPad->CentreCm, GetActorLocation()) < NearPad->SizeM * 80.0;
	if (bLanded && Planet && !bOnPad)
	{
		const planet::TerrainModel& Terrain = Planet->Terrain();
		const FVector Here = GetActorLocation();
		const planet::Vec3d Up = planet::normalized(Planet->ToPlanetM(Here));
		const FQuat Attitude = GetActorQuat();
		double GroundM = 0.0;
		FVector GroundUp = PlanetUnreal::Direction(Up);
		StandPlane(Here, Attitude, GroundM, GroundUp);
		const FVector Ahead = FVector::VectorPlaneProject(Attitude.GetForwardVector(), GroundUp).GetSafeNormal(UE_SMALL_NUMBER, Attitude.GetForwardVector());
		const FVector SeatedLoc = Planet->FromPlanetM(Up * (Terrain.radiusM() + GroundM + Class().GearM));
		SetActorLocationAndRotation(SeatedLoc, FRotationMatrix::MakeFromXZ(Ahead, GroundUp).Rotator());
	}
	else
	{
		SetActorLocation(GetActorLocation() + GetActorUpVector() * (Class().GearM - WasGearM) * 100.0);
	}
	bMending = false;
	bMineMode = false;
	PartsOwed.Reset();
	NextMuzzle = 0;
	Integrity = 1.0;
	ShieldLevel = 1.0;
	for (int32 i = 0; i < 4; ++i)
	{
		ShieldFace[i] = 1.0;
	}
	bPowerPlantOnline = true;
	bEnginesOnline = true;
	bShieldsOnline = true;
	bWeaponsOnline = true;
	PowerBootAlpha = 1.0;
	EngineSpoolAlpha = 1.0;
	Flight = spaceflight::State();
	Induction = {};
	ShipCoreHeat = 0.0;
	HeatVentClock = 0.0;
	SeatPhase = EShipSeatPhase::None;
	Dress(true);
	if (bLanded)
	{
		SnapParts(1.0, RampNow);
		TickClearing();
	}
	// Another hull stands before the eye at once: what the last one hid must not count as hidden for a picture longer (a tile of land was missing).
	if (const APlayerController* Eyes = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr; Eyes && Eyes->PlayerCameraManager)
	{
		Eyes->PlayerCameraManager->SetGameCameraCutThisFrame();
	}
}

void ASpaceShip::Dress(const bool bAfresh)
{
	if (Hull->GetStaticMesh() && !bAfresh)
	{
		return;
	}
	const FSpaceShipClass& Kind = Class();
	// Loaded here, not when the actor's class is set up: anything loaded that early stays pinned
	// in memory for the whole session, and the content build could then never replace it.
	// Resolves V6 (/Game/Art/Ships/V6/...) -> V5 -> Legacy (/Game/Ships/...) with automatic fallback.
	FString ResolvedHullObjPath;
	bWyvernRefit = false;
	if (SpaceShips::ResolveHullStaticMeshObjectPath(Kind, ResolvedHullObjPath))
	{
		ActiveHullMeshPath = shrike::Fresh(FPackageName::ObjectPathToPackageName(ResolvedHullObjPath));
		if (shrike::IsFresh(ActiveHullMeshPath))
		{
			ResolvedHullObjPath = ActiveHullMeshPath + TEXT(".") + FPackageName::GetShortName(ActiveHullMeshPath);
		}
		// The canopy and articulated meshes retain their original package names.
		UStaticMesh* Refit = ResolveWyvernRefit(ActiveHullMeshPath);
		bWyvernRefit = Refit != nullptr;
		Hull->SetStaticMesh(Refit ? Refit : LoadObject<UStaticMesh>(nullptr, *ResolvedHullObjPath));
		// V6/V5 GLBs imported via UE 5.8 Interchange align +X forward; legacy Blender exports align +Y forward.
		Hull->SetRelativeRotation(ActiveHullMeshPath.StartsWith(TEXT("/Game/Art/Ships/"))
			? FRotator::ZeroRotator
			: FRotator(0.0, -90.0, 0.0));
	}
	else
	{
		ActiveHullMeshPath = Kind.Mesh;
		Hull->SetStaticMesh(nullptr);
		Hull->SetRelativeRotation(Kind.bPreferV6Mesh ? FRotator::ZeroRotator : FRotator(0.0, -90.0, 0.0));
	}
	Hull->EmptyOverrideMaterials();
	// Optional companion non-Nanite translucent glass overlay (SM_<ship>_v7_glass): keeps main Hull 100% opaque Nanite!
	// Strip `_hull_static` when split-hull auto-swap is active so glass ALWAYS resolves to `SM_<ship>_glass` (never `*_hull_static_glass`).
	if (HullGlassOverlay)
	{
		HullGlassOverlay->DestroyComponent();
		HullGlassOverlay = nullptr;
	}
	if (!ActiveHullMeshPath.IsEmpty() && ActiveHullMeshPath.StartsWith(TEXT("/Game/Art/Ships/")))
	{
		FString GlassBasePath = ActiveHullMeshPath;
		static const FString SplitHullSuffix(TEXT("_hull_static"));
		if (GlassBasePath.EndsWith(SplitHullSuffix))
		{
			GlassBasePath.LeftChopInline(SplitHullSuffix.Len());
		}
		const FString GlassPkgPath = wyvern2::Glass(GlassBasePath + TEXT("_glass"));
		if (FPackageName::DoesPackageExist(GlassPkgPath))
		{
			const FString GlassObjPath = GlassPkgPath + TEXT(".") + FPaths::GetBaseFilename(GlassPkgPath);
			if (UStaticMesh* GlassMesh = LoadObject<UStaticMesh>(nullptr, *GlassObjPath))
			{
				HullGlassOverlay = NewObject<UStaticMeshComponent>(this);
				HullGlassOverlay->SetupAttachment(Hull);
				HullGlassOverlay->SetMobility(EComponentMobility::Movable);
				HullGlassOverlay->SetStaticMesh(GlassMesh);
				HullGlassOverlay->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				HullGlassOverlay->SetCastShadow(false);
				// Ensure cockpit canopy slots always use crystal-clear aerospace glass (zero murky tint/glare).
				static const FString CanopyClearPkg(TEXT("/Game/Materials/PBR/Instances/MI_Glass_CanopyClear"));
				if (FPackageName::DoesPackageExist(CanopyClearPkg))
				{
					if (UMaterialInterface* CanopyClearMat = LoadObject<UMaterialInterface>(nullptr, *(CanopyClearPkg + TEXT(".MI_Glass_CanopyClear"))))
					{
						const int32 NumGlassSlots = HullGlassOverlay->GetNumMaterials();
						for (int32 SlotIdx = 0; SlotIdx < NumGlassSlots; ++SlotIdx)
						{
							const FName SlotName = HullGlassOverlay->GetMaterialSlotNames().IsValidIndex(SlotIdx)
								? HullGlassOverlay->GetMaterialSlotNames()[SlotIdx]
								: NAME_None;
							const FString SlotLower = SlotName.ToString().ToLower();
							if (SlotLower.Contains(TEXT("canopy"))
								|| SlotLower.Contains(TEXT("windshield"))
								|| SlotLower.Contains(TEXT("cockpit"))
								|| SlotLower.Contains(TEXT("glass_clear"))
								|| SlotLower.Contains(TEXT("clear_glass")))
							{
								HullGlassOverlay->SetMaterial(SlotIdx, CanopyClearMat);
							}
						}
					}
				}
				HullGlassOverlay->RegisterComponent();
			}
		}
	}
	// What moves on her (ramp, gear), each its own mesh.
	BuildParts();
	BuildWyvernRefit();
	// Multi-deck physicalized ship elevators (Track E2).
	BuildShipElevators();
	// Physicalized shared manufacturer interior sliding bulkhead doors (Track A1).
	BuildInteriorDoors();
	// A ship too big to be stood on by her own triangles has a plain model for that.
	const bool bHasSolidPackage = !Kind.Solid.IsEmpty() && FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(Kind.Solid));
	if (bHasSolidPackage)
	{
		if (!Shell)
		{
			Shell = NewObject<UStaticMeshComponent>(this);
			Shell->SetupAttachment(Frame);
			Shell->SetMobility(EComponentMobility::Movable);
			Shell->SetRelativeRotation(FRotator(0.0, -90.0, 0.0));
			Shell->SetCollisionProfileName(TEXT("BlockAll"));
			Shell->SetCanEverAffectNavigation(false);
			Shell->SetVisibility(false);
			Shell->SetCastShadow(false);
			Shell->RegisterComponent();
		}
		Shell->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, *(Kind.Solid + TEXT(".") + FPaths::GetBaseFilename(Kind.Solid))));
		Shell->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Hull->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	else
	{
		Hull->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		if (Shell)
		{
			Shell->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
	}
	Eye->SetRelativeLocation(CockpitEyeLocalM() * 100.0);
	// Interior lamps: small ships get a static light per lamp; large multi-deck ships (Citadel, Bastion, Halcyon)
	// use a dynamic pool of up to 24 active point lights bound to the nearest lamps around the viewer.
	for (UPointLightComponent* Old : CabinLamps)
	{
		if (Old)
		{
			Old->DestroyComponent();
		}
	}
	CabinLamps.Reset();
	PruneLampPools();
	FShipLampPool& Pool = LampPools().FindOrAdd(this);
	Pool = FShipLampPool();
	Pool.ClassId = Kind.Id;
	const int32 FixtureCount = WyvernCabin.IsValid() ? WyvernCabin->FixtureCount() : 0;
	const int32 TotalInteriorLamps = FixtureCount > 0 ? FixtureCount : SpaceShips::InteriorLampCount(Kind.Id);
	const int32 SpawnCount = FMath::Min(TotalInteriorLamps, MaxActiveCabinLamps);
	Pool.bDynamic = TotalInteriorLamps > MaxActiveCabinLamps;
	Pool.Slots.SetNum(SpawnCount);
	for (int32 Index = 0; Index < SpawnCount; ++Index)
	{
		if (FixtureCount > 0)
		{
			// The same cabin bus controls the power, alarm and red level
			// of these directional lights and the regular ship lamps.
			FLampSlotMeta& Slot = Pool.Slots[Index];
			Slot.LampIndex = Index;
			CabinLamps.Add(WyvernCabin->MountFixture(Index,Slot.Lumens,Slot.Color));
			continue;
		}
		UPointLightComponent* Lamp = NewObject<UPointLightComponent>(this);
		Lamp->SetupAttachment(Frame);
		Lamp->SetIntensityUnits(ELightUnits::Lumens);
		Lamp->SetCastShadows(false);
		Lamp->MaxDrawDistance = 30000.f;
		Lamp->RegisterComponent();
		CabinLamps.Add(Lamp);
		if (!Pool.bDynamic)
		{
			BindLampSlot(Lamp, Kind.Id, Index, Pool.Slots[Index]);
		}
	}
	if (Pool.bDynamic)
	{
		RefreshDynamicLamps(this, CabinLamps, Pool, 0.0, true);
	}
	ApplyCabinLightState();
	BuildGuns();
	// The displays' pictures are kept; the new model's own display surfaces are given them.
	BuildDisplays();
	for (int32 Index = 0; Index < Displays.Num() && Index < UE_ARRAY_COUNT(DisplaySlots); ++Index)
	{
		const int32 Slot = Hull->GetMaterialIndex(FName(DisplaySlots[Index]));
		if (Slot != INDEX_NONE)
		{
			if (UMaterialInstanceDynamic* Look = Hull->CreateDynamicMaterialInstance(Slot))
			{
				Look->SetTextureParameterValue(TEXT("Picture"), Displays[Index]);
			}
		}
	}
	// Seam A: Twin interactive 3D Star-Citizen cockpit MFDs (Left=Power, Right=SelfStatus).
	BuildCockpitMfds();
	// Her turrets: a ring that turns and guns that rise, on each mount her plans give.
	// Always initialize pivot components for every declared turret so V7 turrets can be entered,
	// aimed, and fired immediately (binding split V7 StaticMeshes whenever imported).
	const auto DestroyWithAttached = [](UStaticMeshComponent* Comp)
	{
		if (!Comp)
		{
			return;
		}
		TArray<USceneComponent*> AttachedChildren;
		Comp->GetChildrenComponents(false, AttachedChildren);
		for (USceneComponent* Child : AttachedChildren)
		{
			if (IsValid(Child))
			{
				Child->DestroyComponent();
			}
		}
		Comp->DestroyComponent();
	};
	for (UStaticMeshComponent* Old : TurretBases)
	{
		DestroyWithAttached(Old);
	}
	for (UStaticMeshComponent* Old : TurretGuns)
	{
		DestroyWithAttached(Old);
	}
	TurretBases.Reset();
	TurretGuns.Reset();
	TurretAim.Reset();
	TurretClocks.Reset();
	TurretRecoilM.Reset();
	TurretRecoilVel.Reset();
	TurretNextMuzzle.Reset();
	const auto LoadOptionalTurretMesh = [](const FString& RawPkgPath) -> UStaticMesh*
	{
		if (RawPkgPath.IsEmpty())
		{
			return nullptr;
		}
		const FString Named = FPackageName::ObjectPathToPackageName(RawPkgPath);
		const FString PkgPath = wyvern2::Newer(Named);
		if (!FPackageName::DoesPackageExist(PkgPath))
		{
			return nullptr;
		}
		const FString ObjPath = PkgPath == Named && RawPkgPath.Contains(TEXT("."))
			? RawPkgPath
			: (PkgPath + TEXT(".") + FPaths::GetBaseFilename(PkgPath));
		return LoadObject<UStaticMesh>(nullptr, *ObjPath);
	};
	UStaticMesh* ClassBaseMesh = LoadOptionalTurretMesh(Kind.TurretBase);
	UStaticMesh* ClassGunsMesh = LoadOptionalTurretMesh(Kind.TurretGuns);
	for (int32 Index = 0; Index < Kind.Turrets.Num(); ++Index)
	{
		const FSpaceTurretSpec& TurSpec = Kind.Turrets[Index];
		UStaticMesh* BaseMesh = LoadOptionalTurretMesh(TurSpec.BaseMesh);
		UStaticMesh* GunsMesh = LoadOptionalTurretMesh(TurSpec.GunsMesh);
		const FString ActiveBasePath = BaseMesh ? TurSpec.BaseMesh : Kind.TurretBase;
		const FString ActiveGunsPath = GunsMesh ? TurSpec.GunsMesh : Kind.TurretGuns;
		if (!BaseMesh)
		{
			BaseMesh = ClassBaseMesh;
		}
		if (!GunsMesh)
		{
			GunsMesh = ClassGunsMesh;
		}
		UStaticMesh* BaseGlassMesh = (!ActiveBasePath.IsEmpty() && !ActiveBasePath.EndsWith(TEXT("_glass"), ESearchCase::IgnoreCase))
			? LoadOptionalTurretMesh(FPackageName::ObjectPathToPackageName(ActiveBasePath) + TEXT("_glass"))
			: nullptr;
		UStaticMesh* GunsGlassMesh = (!ActiveGunsPath.IsEmpty() && !ActiveGunsPath.EndsWith(TEXT("_glass"), ESearchCase::IgnoreCase))
			? LoadOptionalTurretMesh(FPackageName::ObjectPathToPackageName(ActiveGunsPath) + TEXT("_glass"))
			: nullptr;
		const auto MakeTurretPart = [this](UStaticMesh* PartMesh, UStaticMesh* GlassMesh)
		{
			UStaticMeshComponent* Out = NewObject<UStaticMeshComponent>(this);
			Out->SetupAttachment(Frame);
			Out->SetMobility(EComponentMobility::Movable);
			if (PartMesh)
			{
				Out->SetStaticMesh(PartMesh);
			}
			Out->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Out->RegisterComponent();
			if (GlassMesh)
			{
				UStaticMeshComponent* GlassComp = NewObject<UStaticMeshComponent>(this);
				GlassComp->SetupAttachment(Out);
				GlassComp->SetMobility(EComponentMobility::Movable);
				GlassComp->SetStaticMesh(GlassMesh);
				GlassComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				GlassComp->SetCastShadow(false);
				GlassComp->SetCanEverAffectNavigation(false);
				GlassComp->RegisterComponent();
			}
			return Out;
		};
		TurretBases.Add(MakeTurretPart(BaseMesh, BaseGlassMesh));
		TurretGuns.Add(MakeTurretPart(GunsMesh, GunsGlassMesh));
		TurretAim.Add(FVector2D::ZeroVector);
		TurretClocks.Add(0.0);
		TurretRecoilM.Add(0.0);
		TurretRecoilVel.Add(0.0);
		TurretNextMuzzle.Add(0);
	}
	TickTurrets(0.0);
	// And the lamps at her machinery's panels are hers alone.
	for (UStaticMeshComponent* Old : Plates)
	{
		if (Old)
		{
			Old->DestroyComponent();
		}
	}
	Plates.Reset();
	Lamps.Reset();
	LampLooks.Reset();
	BuildLamps();
	RebuildShipSmartObjects();
}

FVector ASpaceShip::ToShipM(const FVector& WorldCm) const
{
	return GetActorTransform().InverseTransformPositionNoScale(WorldCm) * 0.01;
}

FVector ASpaceShip::FromShipM(const FVector& ShipM) const
{
	return GetActorTransform().TransformPositionNoScale(ShipM * 100.0);
}

bool ASpaceShip::IsBelowDecks(const FVector& WorldCm) const
{
	const FSpaceShipClass& Kind = Class();
	const FVector Local = ToShipM(WorldCm);
	const int32 Room = Kind.Compartments.IsEmpty() ? INDEX_NONE : Kind.RoomOf(Local);
	return Room >= 0 && Room != Kind.RoomNamed(TEXT("bridge")) && (RampNow < .1 || Room != Kind.RoomOf(Kind.DoorM + FVector(1.2, 0., .6)));
}

bool ASpaceShip::IsInCabin(const FVector& WorldCm) const
{
	const FSpaceShipClass& Kind = Class();
	const FVector Local = ToShipM(WorldCm);
	if (!bWyvernRefit || Kind.Compartments.IsEmpty())
	{
		return Kind.IsInside(Local);
	}
	// The generic multi-deck fallback includes the entire flight envelope. The
	// single-deck courier's actual rooms meet across both doorways. Outside them,
	// only the surface of the extended ramp should carry a walker or parked bike.
	if (Kind.RoomOf(Local) >= 0)
	{
		return true;
	}
	if (RampNow < 0.72 || FMath::Abs(Local.Y - Kind.DoorM.Y) > Kind.RampHalfM + 0.12 || Local.X > Kind.DoorM.X)
	{
		return false;
	}
	FVector Toe = Kind.BoardM;
	for (int32 Index = 0; Index < Kind.Parts.Num() && Index < Moving.Num(); ++Index)
	{
		if (Kind.Parts[Index].bRamp && Moving[Index])
		{
			Toe = Moving[Index]->GetRelativeTransform().TransformPosition(Toe * 100.0) * 0.01;
			break;
		}
	}
	const double Run = Kind.DoorM.X - Toe.X;
	if (Run < 0.5 || Local.X < Toe.X - 0.12)
	{
		return false;
	}
	const double T = FMath::Clamp((Kind.DoorM.X - Local.X) / Run, 0.0, 1.0);
	const double Height = Local.Z - FMath::Lerp(Kind.DoorM.Z, Toe.Z, T);
	return Height > -0.18 && Height < 2.55;
}

bool ASpaceShip::IsBySeat(const FVector& WorldCm) const
{
	const FSpaceShipClass& Kind = Class();
	const FVector Local = ToShipM(WorldCm);
	if (!Kind.bWalkIn)
	{
		// Climbed into from the ground, at the foot of her ladder, when she is down.
		return bLanded && FVector2D(Local.X - Kind.BoardM.X, Local.Y - Kind.BoardM.Y).Size() < 2.4 && FMath::Abs(Local.Z - Kind.BoardM.Z) < 2.6;
	}
	return FVector2D(Local.X - Kind.SeatM.X, Local.Y - Kind.SeatM.Y).Size() < 1.7
		&& Local.Z >= Kind.SeatM.Z - 0.6
		&& Local.Z <= Kind.SeatM.Z + 2.2
		&& IsInCabin(WorldCm);
}

planet::Vec3d ASpaceShip::EyePositionM() const
{
	return PlanetUnreal::ToPlanetPosition(Eye->GetComponentLocation());
}

double ASpaceShip::AltitudeM() const
{
	const planet::Vec3d Position = Planet->ToPlanetM(GetActorLocation());
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Height = planet::length(Position) - Terrain.radiusM();
	// (Far out the ground's own ups and downs are neither here nor there, and are not asked for.)
	return Height > 100000.0 ? Height : Height - spaceflight::SurfaceHeightM(*Planet, planet::normalized(Position));
}

void ASpaceShip::Park(APlanetActor* InPlanet, const planet::Vec3d& GroundDir, const planet::Vec3d& Heading)
{
	Planet = InPlanet;
	Dress(false);
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const planet::Vec3d Up = planet::normalized(GroundDir);
	const planet::Vec3d Ahead = planet::normalized(Heading - Up * planet::dot(Heading, Up));
	// (A long ship stands on the ground under all of her, tilted as it is tilted, not on what is under her middle.)
	const FQuat Upright = FRotationMatrix::MakeFromXZ(PlanetUnreal::Direction(Ahead), PlanetUnreal::Direction(Up)).ToQuat();
	double GroundM = 0.0;
	FVector GroundUp;
	bLanded = bWasLanded = true;
	StandPlane(Planet->FromPlanetM(Up * (Terrain.radiusM() + spaceflight::SurfaceHeightM(*Planet, Up))), Upright, GroundM, GroundUp);
	const FVector Location = Planet->FromPlanetM(Up * (Terrain.radiusM() + GroundM + Class().GearM));
	SetActorLocationAndRotation(Location, FRotationMatrix::MakeFromXZ(PlanetUnreal::Direction(Ahead), GroundUp).Rotator());
	ResetHelm();
	SnapParts(1.0, RampNow);
	RefreshShipSmartObjectTransforms();
}

void ASpaceShip::ParkOnPad(APlanetActor* InPlanet, const FPad& Pad)
{
	Planet = InPlanet;
	Dress(false);
	SetActorLocationAndRotation(Pad.CentreCm + Pad.Up * (Class().GearM * 100.0 + 1.0), FRotationMatrix::MakeFromXZ(Pad.Nose, Pad.Up).Rotator());
	ResetHelm();
	bLanded = bWasLanded = true;
	SnapParts(1.0, RampNow);
	RefreshShipSmartObjectTransforms();
}

void ASpaceShip::BeginSeatTransition(
	const EShipSeatPhase NewPhase,
	const FVector& StartEyeM,
	const FVector& GoalEyeM,
	const FQuat& StartRot,
	const FQuat& GoalRot,
	const double DurationSec,
	const bool bForTurret)
{
	SeatPhase = NewPhase;
	SeatStartEyeM = StartEyeM;
	SeatGoalEyeM = GoalEyeM;
	SeatStartQuat = StartRot.GetNormalized();
	SeatGoalQuat = GoalRot.GetNormalized();
	SeatPhaseClock = 0.0;
	SeatPhaseDuration = FMath::Max(DurationSec, 0.05);
	bSeatTargetIsTurret = bForTurret;
	Eye->SetRelativeLocation(StartEyeM * 100.0);
	Eye->SetRelativeRotation(SeatStartQuat.Rotator());
}

double ASpaceShip::SeatTransitionProgress() const
{
	if (SeatPhase == EShipSeatPhase::Seated)
	{
		return 1.0;
	}
	if (SeatPhase == EShipSeatPhase::None)
	{
		return 0.0;
	}
	return FMath::Clamp(SeatPhaseClock / FMath::Max(SeatPhaseDuration, 0.01), 0.0, 1.0);
}

void ASpaceShip::StepSeatTransition(const double Dt)
{
	if (!IsSeatTransitioning() || Dt <= 0.0)
	{
		return;
	}
	SeatPhaseClock += FMath::Min(Dt, bMovingChair ? .083 : .05);
	if (bMovingChair)
	{
		StepPilotChair();
		return;
	}
	const double RawAlpha = FMath::Clamp(SeatPhaseClock / FMath::Max(SeatPhaseDuration, 0.01), 0.0, 1.0);
	const double Smooth = SpaceElevatorKinematics::QuinticSmoothStep(RawAlpha);
	const FVector ArcLift(0.0, 0.0, 0.08 * FMath::Sin(Smooth * UE_PI));
	const FVector CurEyeM = FMath::Lerp(SeatStartEyeM, SeatGoalEyeM, Smooth) + ArcLift;
	const FQuat CurQuat = FQuat::Slerp(SeatStartQuat, SeatGoalQuat, Smooth).GetNormalized();
	Eye->SetRelativeLocation(CurEyeM * 100.0);
	Eye->SetRelativeRotation(CurQuat.Rotator());
	if (RawAlpha >= 1.0 - 1.0e-5)
	{
		Eye->SetRelativeLocation(SeatGoalEyeM * 100.0);
		Eye->SetRelativeRotation(SeatGoalQuat.Rotator());
		SeatPhase = (SeatPhase == EShipSeatPhase::ExitingStand || SeatPhase == EShipSeatPhase::OpticLinkOut)
			? EShipSeatPhase::None
			: EShipSeatPhase::Seated;
	}
}

FVector ASpaceShip::CockpitEyeLocalM() const
{
	const FSpaceShipClass& Kind = Class();
	FVector EyeLocalM = Kind.EyeM;
	// The seated pilot capsule sits at SeatM.X + 0.14 m; place the 1P cockpit camera cleanly
	// forward of the pilot's head center (+14 cm forward = SeatM.X + 0.28 m) so the view clears
	// the pilot's head with full view of the cockpit MFDs and crystal-clear windshield.
	EyeLocalM.X = FMath::Max(EyeLocalM.X, Kind.SeatM.X + 0.28);
	if (bWyvernRefit)
	{
		// This pilot sits back against the pad, which leaves both displays whole in the view.
		EyeLocalM.X = wyvern::chair::ForwardX + wyvern::chair::SeatedForward + wyvern::chair::EyeAhead;
	}
	else if (fighter::seat::Fits(ActiveHullMeshPath))
	{
		// (Her cockpit is drawn round the eye in her report. .28 m ahead of the seat the displays stood under the pilot's nose.)
		EyeLocalM.X = Kind.EyeM.X;
	}
	return EyeLocalM;
}

void ASpaceShip::ComputeChaseCameraParamsM(const FVector& HullHalfM, double& OutBackM, double& OutUpM)
{
	const double HullLenM = FMath::Max(HullHalfM.X * 2.0, 12.0);
	const double HullHeightHalfM = FMath::Max(HullHalfM.Z, 2.0);
	// Scales cleanly across fighters (~16 m), Wyvern V7 (~25-27 m back, +6.5-7.2 m up), and capital hulls.
	OutBackM = FMath::Clamp(HullLenM * 1.05, 16.0, 125.0);
	OutUpM = FMath::Clamp(HullHeightHalfM * 1.65 + 2.0, 4.5, 28.0);
}

void ASpaceShip::ResetShipCameraState()
{
	ResetCockpitInput();
	PortLook.Cancel();
	ChaseReturnSec = 0.;
	ViewSettleSec = 1.;
	LastShipCameraFrame = 0;
	bShipCameraCached = false;
	ChaseOcclusionFraction = 1.0;
	ChaseUnblockHoldSec = 0.0;
	LastBlockedChaseFraction = 1.0;
	SmoothedGroundLiftCm = 0.0;
}

bool ASpaceShip::UsesWyvernView() const
{
	static const bool bEnabled=!FParse::Param(FCommandLine::Get(),TEXT("NoWyvernView"));
	return bEnabled && bWyvernRefit && !bShell;
}

void ASpaceShip::SetThirdPersonCamera(const bool bInThirdPerson)
{
	if (bMovingChair || bThirdPersonCamera == bInThirdPerson)
	{
		return;
	}
	bThirdPersonCamera = bInThirdPerson;
	if (IsSeatTransitioning() && !bSeatTargetIsTurret)
	{
		SeatPhase = EShipSeatPhase::Seated;
	}
	if (UsesWyvernView() && Pilot && !Gunner)
	{
		// A straight blend between these eyes crosses the headrest and
		// the solid roof. Cut to the selected side, clear view history
		// and let the framing settle entirely on that side of the hull.
		ResetShipCameraState();
		ThirdPersonCameraBlend01 = bThirdPersonCamera ? 1.f : 0.f;
		ViewSettleSec = 0.;
		ChaseOrbitRad = FVector2D::ZeroVector;
		Head = FVector2D::ZeroVector;
		bShipFovInitialized = false;
		SmoothedShipFovDeg = RestView;
		const auto* Observer=Cast<APlayerController>(GetController());
		if (Observer && Observer->GetViewTarget()==this && Observer->PlayerCameraManager)
		{
			Observer->PlayerCameraManager->SetGameCameraCutThisFrame();
		}
	}
	if (!bThirdPersonCamera)
	{
		ChaseOrbitRad = FVector2D::ZeroVector;
	}
	else
	{
		double BackM = 24.0;
		double UpM = 6.5;
		ComputeChaseCameraParamsM(Class().HullHalfM, BackM, UpM);
		CurrentChaseDistCm = BackM * 100.0;
		ChaseOcclusionFraction = 1.0;
		ChaseUnblockHoldSec = 0.0;
		LastBlockedChaseFraction = 1.0;
		SmoothedGroundLiftCm = 0.0;
	}
	LastShipCameraFrame = 0;
	bShipCameraCached = false;
	if (Pilot)
	{
		// Hide head/face/hair/neck immediately in 1P cockpit; reveal in 3P chase once camera pulls out.
		Pilot->SetPilotHeadHidden(!bThirdPersonCamera && ThirdPersonCameraBlend01 <= 0.12f);
	}
	Say(bThirdPersonCamera ? TEXT("EXTERNAL CHASE CAMERA") : TEXT("COCKPIT VIEW"));
}

void ASpaceShip::SeatPilot(ASpaceCharacter* Character, const bool bWalkUp)
{
	if (!Character || Pilot)
	{
		return;
	}
	Pilot = Character;
	bThirdPersonCamera = false;
	ThirdPersonCameraBlend01 = 0.0f;
	ChaseOrbitRad = FVector2D::ZeroVector;
	SmoothedChaseLagLocalCm = FVector::ZeroVector;
	SmoothedChaseRollDeg = 0.0;
	bShipFovInitialized = false;
	ResetShipCameraState();
	double InitBackM = 24.0;
	double InitUpM = 6.5;
	ComputeChaseCameraParamsM(Class().HullHalfM, InitBackM, InitUpM);
	CurrentChaseDistCm = InitBackM * 100.0;

	const FVector StartEyeShipM = Class().bWalkIn
		? ToShipM(Character->GetActorLocation() + GetActorUpVector() * 78.0)
		: (Class().BoardM + FVector(0.0, 0.0, 1.65));
	APlayerController* Player = Cast<APlayerController>(Character->GetController());
	// Seat the playable MetaHuman visibly at the helm with 1P head/face/hair/neck hidden via
	// SetHiddenInGame + SetOwnerNoSee so torso, arms, HOTAS hands, legs, and shadows stay live
	// inside the cockpit and the pilot's own head NEVER obstructs 1P flight even after Possess(this).
	Character->EnsureBodyBuilt();
	if (bWalkUp && CanMovePilotChair())
	{
		BeginPilotWalkUp(*Character);
	}
	else
	{
		ResetPilotChair();
	}
	Character->ReleaseClaimsForShipSeat();
	Character->SetSeatedInShip(true);
	Character->SetPilotHeadHidden(true);
	Character->SetActorHiddenInGame(false);
	Character->GetCharacterMovement()->DisableMovement();
	Character->SetActorEnableCollision(false);
	Character->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
	const double HalfHeightM = Character->GetCapsuleComponent()
		? (Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 0.01)
		: 0.88;
	const double HipForwardM = bWyvernRefit ? wyvern::chair::SeatedForward : fighter::seat::Fits(ActiveHullMeshPath) ? fighter::seat::BodyForward : 0.14;
	Character->SetActorRelativeLocation((Class().SeatM + FVector(HipForwardM, 0.0, HalfHeightM)) * 100.0);
	Character->SetActorRelativeRotation(FRotator::ZeroRotator);
	if (bMovingChair) { StepPilotChair(); }
	if (USpaceAnimInstance* PilotAnim = Character->Animation())
	{
		PilotAnim->bIsPlayerControlled = true;
		PilotAnim->Ride.bOn = false;
		PilotAnim->GroundVelocity = FVector2D::ZeroVector;
		PilotAnim->bInAir = false;
		PilotAnim->Stance = ESpaceStance::Unarmed;
		PilotAnim->HeadYawRad = 0.0f;
		PilotAnim->HeadPitchRad = 0.0f;
		const FVector ViewerWorldCm = Eye ? Eye->GetComponentLocation() : GetActorLocation();
		SyncSeatedCrewAnimBridge(PilotAnim, 0, ViewerWorldCm);
		PilotAnim->Bridge.bHasLookAtTarget = false;
		PilotAnim->LeftHandIKTargetWorld = PilotAnim->Bridge.LeftHandIKWorldCm;
		PilotAnim->LeftHandIKAlpha = PilotAnim->Bridge.HandIKAlpha;
		PilotAnim->SeatPelvisOffsetZ = 10.0f;
	}
	if (!bMovingChair)
	{
		BeginSeatTransition(EShipSeatPhase::EnteringSit, StartEyeShipM, CockpitEyeLocalM(), FQuat::Identity, FQuat::Identity, 0.65, false);
	}
	if (Player)
	{
		Player->Possess(this);
	}
}

int32 ASpaceShip::TurretPostAt(const FVector& WorldCm) const
{
	const FSpaceShipClass& Kind = Class();
	const FVector AtM = ToShipM(WorldCm) - FVector(0.0, 0.0, 0.9);
	for (int32 Index = 0; Index < Kind.Turrets.Num() && Index < TurretBases.Num(); ++Index)
	{
		for (const FSpacePostSpec& Post : Kind.Posts)
		{
			if (Post.Name == Kind.Turrets[Index].Post && FVector::Dist2D(Post.AtM, AtM) < 0.9 &&
				FMath::Abs(Post.AtM.Z - AtM.Z) < 0.8 && PortPostOpen(Post.Name))
			{
				return Index;
			}
		}
	}
	return -1;
}

void ASpaceShip::TakeTurret(ASpaceCharacter* Character, const int32 Turret)
{
	if (!Character || Gunner || Pilot || !TurretAim.IsValidIndex(Turret) || !Class().Turrets.IsValidIndex(Turret))
	{
		return;
	}
	if (!TakePortPost(Class().Turrets[Turret].Post)) { return; }
	Gunner = Character;
	MannedTurret = Turret;
	GunnerAim = TurretAim[Turret];
	const FSpaceShipClass& Kind = Class();
	const FSpaceTurretSpec& Spec = Kind.Turrets[Turret];
	const FQuat Mount = FRotationMatrix::MakeFromXZ(Spec.Forward, Spec.Up).ToQuat();
	const FQuat Laid = Mount * FRotator(0.0, FMath::RadiansToDegrees(GunnerAim.X), 0.0).Quaternion()
		* FRotator(FMath::RadiansToDegrees(GunnerAim.Y), 0.0, 0.0).Quaternion();
	const FVector StartEyeShipM = ToShipM(Character->GetActorLocation() + GetActorUpVector() * 78.0);
	const FVector GoalEyeShipM = Spec.MountM + Spec.Up.GetSafeNormal() * 1.6 - Laid.GetForwardVector() * 2.2;
	APlayerController* Player = Cast<APlayerController>(Character->GetController());

	FVector TurretSeatM = Kind.SeatM;
	FVector TurretFacing = FVector::ForwardVector;
	int32 TurretStationIdx = 0;
	for (int32 PostIdx = 0; PostIdx < Kind.Posts.Num(); ++PostIdx)
	{
		const FSpacePostSpec& Post = Kind.Posts[PostIdx];
		if (Post.Name == Spec.Post)
		{
			TurretSeatM = Post.bSeat ? Post.SeatM : Post.AtM;
			TurretFacing = Post.Faces.GetSafeNormal2D(UE_SMALL_NUMBER, FVector::ForwardVector);
			TurretStationIdx = PostIdx + 1;
			break;
		}
	}
	for (int32 StationIdx = 0; StationIdx < ShipSmartStations.Num(); ++StationIdx)
	{
		if (ShipSmartStations[StationIdx].Name == Spec.Post)
		{
			TurretStationIdx = StationIdx;
			break;
		}
	}

	Character->EnsureBodyBuilt();
	Character->ReleaseClaimsForShipSeat();
	Character->SetSeatedInShip(true);
	Character->SetActorHiddenInGame(false);
	Character->GetCharacterMovement()->DisableMovement();
	Character->SetActorEnableCollision(false);
	Character->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
	const double HalfHeightM = Character->GetCapsuleComponent()
		? (Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 0.01)
		: 0.88;
	Character->SetActorRelativeLocation((TurretSeatM + TurretFacing * 0.14 + FVector(0.0, 0.0, HalfHeightM)) * 100.0);
	Character->SetActorRelativeRotation(FRotationMatrix::MakeFromXZ(TurretFacing, FVector::UpVector).Rotator());
	if (USpaceAnimInstance* GunnerAnim = Character->Animation())
	{
		GunnerAnim->Ride.bOn = false;
		GunnerAnim->GroundVelocity = FVector2D::ZeroVector;
		GunnerAnim->bInAir = false;
		GunnerAnim->Stance = ESpaceStance::Unarmed;
		const FVector ViewerWorldCm = Eye ? Eye->GetComponentLocation() : GetActorLocation();
		SyncSeatedCrewAnimBridge(GunnerAnim, TurretStationIdx, ViewerWorldCm);
		GunnerAnim->LeftHandIKTargetWorld = GunnerAnim->Bridge.LeftHandIKWorldCm;
		GunnerAnim->LeftHandIKAlpha = GunnerAnim->Bridge.HandIKAlpha;
		GunnerAnim->SeatPelvisOffsetZ = 10.0f;
	}
	BeginSeatTransition(EShipSeatPhase::OpticLinkIn, StartEyeShipM, GoalEyeShipM, FQuat::Identity, Laid, 0.45, true);
	if (Player)
	{
		Player->Possess(this);
	}
	Say(FString::Printf(TEXT("%s TURRET: YOURS"), *Spec.Name.Replace(TEXT("_"), TEXT(" ")).ToUpper()));
}

void ASpaceShip::LeaveTurret()
{
	if (!Gunner)
	{
		return;
	}
	ASpaceCharacter* Character = Gunner;
	const FSpaceShipClass& Kind = Class();
	FVector StandM = Kind.StandBySeatM;
	for (const FSpacePostSpec& Post : Kind.Posts)
	{
		StandM = Kind.Turrets.IsValidIndex(MannedTurret) && Post.Name == Kind.Turrets[MannedTurret].Post ? Post.AtM : StandM;
	}
	ReturnPortPost(StandM);
	Gunner = nullptr;
	MannedTurret = -1;
	bGunnerFiring = false;
	SeatPhase = EShipSeatPhase::None;
	Eye->SetRelativeLocation(CockpitEyeLocalM() * 100.0);
	Eye->SetRelativeRotation(FRotator::ZeroRotator);
	APlayerController* Player = Cast<APlayerController>(GetController());
	Character->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	const double HalfHeightM = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 0.01;
	Character->SetSeatedInShip(false);
	Character->SetActorHiddenInGame(false);
	Character->SetActorEnableCollision(true);
	Character->SetActorLocation(FromShipM(StandM + FVector(0.0, 0.0, HalfHeightM + 0.03)));
	Character->StandUpAboard(GetActorForwardVector());
	if (Player)
	{
		Player->Possess(Character);
	}
}

void ASpaceShip::TickGunner(const double Dt)
{
	if (!Gunner || !TurretAim.IsValidIndex(MannedTurret))
	{
		return;
	}
	const FSpaceShipClass& Kind = Class();
	const FSpaceTurretSpec& Spec = Kind.Turrets[MannedTurret];
	const APlayerController* Player = Cast<APlayerController>(GetController());
	if (Player && !ASpaceGameMode::IsMenuOpen(this))
	{
		// The mouse lays the guns (round, and up from just below the hull's line to near overhead); the left button fires.
		float MouseX = 0.f;
		float MouseY = 0.f;
		Player->GetInputMouseDelta(MouseX, MouseY);
		GunnerAim.X = FMath::UnwindRadians(GunnerAim.X + MouseX * 0.0035);
		const double MinPitch = FMath::DegreesToRadians(Spec.PitchLimitsDeg.X);
		const double MaxPitch = FMath::DegreesToRadians(Spec.PitchLimitsDeg.Y);
		GunnerAim.Y = FMath::Clamp(GunnerAim.Y + MouseY * 0.0035, MinPitch, MaxPitch);
		bGunnerFiring = Player->IsInputKeyDown(EKeys::LeftMouseButton);
		if (Player->WasInputKeyJustPressed(EKeys::F))
		{
			LeaveTurret();
			return;
		}
	}
	if (USpaceAnimInstance* GunnerAnim = Gunner->Animation())
	{
		int32 TurretStationIdx = 0;
		for (int32 StationIdx = 0; StationIdx < ShipSmartStations.Num(); ++StationIdx)
		{
			if (ShipSmartStations[StationIdx].Name == Spec.Post)
			{
				TurretStationIdx = StationIdx;
				break;
			}
		}
		if (TurretStationIdx == 0)
		{
			for (int32 PostIdx = 0; PostIdx < Kind.Posts.Num(); ++PostIdx)
			{
				if (Kind.Posts[PostIdx].Name == Spec.Post)
				{
					TurretStationIdx = PostIdx + 1;
					break;
				}
			}
		}
		GunnerAnim->Ride.bOn = false;
		GunnerAnim->GroundVelocity = FVector2D::ZeroVector;
		GunnerAnim->bInAir = false;
		GunnerAnim->Stance = ESpaceStance::Unarmed;
		const FVector ViewerWorldCm = Eye ? Eye->GetComponentLocation() : GetActorLocation();
		SyncSeatedCrewAnimBridge(GunnerAnim, TurretStationIdx, ViewerWorldCm);
		GunnerAnim->LeftHandIKTargetWorld = GunnerAnim->Bridge.LeftHandIKWorldCm;
		GunnerAnim->LeftHandIKAlpha = GunnerAnim->Bridge.HandIKAlpha;
		GunnerAnim->SeatPelvisOffsetZ = 10.0f;
	}
	// The view from the turret: over the guns, looking along them (after smooth C^2 optic link transition finishes).
	const FQuat Mount = FRotationMatrix::MakeFromXZ(Spec.Forward, Spec.Up).ToQuat();
	const FQuat Laid = Mount * FRotator(0.0, FMath::RadiansToDegrees(GunnerAim.X), 0.0).Quaternion() * FRotator(FMath::RadiansToDegrees(GunnerAim.Y), 0.0, 0.0).Quaternion();
	const FVector GoalEyeShipM = Spec.MountM + Spec.Up.GetSafeNormal() * 1.6 - Laid.GetForwardVector() * 2.2;
	if (IsSeatTransitioning() && bSeatTargetIsTurret)
	{
		SeatGoalEyeM = GoalEyeShipM;
		SeatGoalQuat = Laid;
		return;
	}
	Eye->SetRelativeLocation(GoalEyeShipM * 100.0);
	Eye->SetRelativeRotation(Laid.Rotator());
}

void ASpaceShip::UnseatPilot()
{
	if (!Pilot)
	{
		return;
	}
	ASpaceCharacter* Character = Pilot;
	const bool bWalkOut = bMovingChair && SeatPhase == EShipSeatPhase::ExitingStand && SeatTransitionProgress() >= .999;
	const FVector AisleM = ToShipM(Character->GetActorLocation());
	const FVector AisleForward = Character->GetActorForwardVector();
	if (USpaceAnimInstance* Anim = Character->Animation()) { Anim->PilotChair = {}; }
	Pilot = nullptr;
	ResetPilotChair();
	SeatPhase = EShipSeatPhase::None;
	bThirdPersonCamera = false;
	ThirdPersonCameraBlend01 = 0.0f;
	ChaseOrbitRad = FVector2D::ZeroVector;
	SmoothedChaseLagLocalCm = FVector::ZeroVector;
	SmoothedChaseRollDeg = 0.0;
	ResetShipCameraState();
	bCruise = false;
	bAutoLand = false;
	Flight.CancelAssist();
	Circuit.Reset();
	// (The assist lowers the ramp for a pilot getting up from a landing: they are going out.)
	if (bLanded && bAutoGear)
	{
		SetRamp(true, false);
	}
	Head = FVector2D::ZeroVector;
	Eye->SetRelativeLocation(CockpitEyeLocalM() * 100.0);
	Eye->SetRelativeRotation(FRotator::ZeroRotator);
	APlayerController* Player = Cast<APlayerController>(GetController());
	Character->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	const double HalfHeightM = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 0.01;
	Character->SetSeatedInShip(false);
	Character->SetActorHiddenInGame(false);
	Character->SetActorEnableCollision(true);
	if (Class().bWalkIn)
	{
		const FVector FootM = bWalkOut ? FVector(AisleM.X, AisleM.Y, Class().SeatM.Z) : StandBySeatM();
		Character->SetActorLocation(FromShipM(FootM + FVector(0.0, 0.0, HalfHeightM + 0.03)));
		Character->StandUpAboard(bWalkOut ? AisleForward : GetActorForwardVector());
	}
	else
	{
		// Down the ladder to the ground beside her.
		// (The ground is looked for from waist height: from higher, the first thing found would be her wing.)
		const FVector Foot = FromShipM(Class().BoardM + FVector(0.0, -0.3, 0.0));
		const FVector UpCm = GetActorUpVector();
		FHitResult Ground;
		FCollisionQueryParams Query(FName(TEXT("ClimbDown")), false, this);
		Query.AddIgnoredActor(Character);
		const bool bFound = GetWorld()->LineTraceSingleByChannel(Ground, Foot + UpCm * 110.0, Foot - UpCm * 400.0, ECC_WorldStatic, Query);
		Character->StandAt((bFound ? Ground.ImpactPoint : Foot) + UpCm * (HalfHeightM * 100.0 + 4.0));
		Character->bGroundFound = bFound;
		Character->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
		Character->FaceAlong(GetActorForwardVector());
	}
	if (Player)
	{
		Player->Possess(Character);
	}
}

ASpaceShip::FCommands ASpaceShip::ReadInput()
{
	FCommands Commands;
	const APlayerController* Player = Cast<APlayerController>(GetController());
	const bool bPrimaryDown = Player && Player->IsInputKeyDown(EKeys::LeftMouseButton);
	if (!bPrimaryDown)
	{
		bHoldPrimaryUntilRelease = false;
	}
	if (!Player || ASpaceGameMode::IsMenuOpen(this) || bTacticalMap)
	{
		bHoldPrimaryUntilRelease = bPrimaryDown;
		return Commands; // (in the command view the helm holds her as she is: the keys and the mouse are the camera's)
	}
	float MouseX = 0.f;
	float MouseY = 0.f;
	Player->GetInputMouseDelta(MouseX, MouseY);
	const auto Held = [Player](const FKey& Key) { return Player->IsInputKeyDown(Key) ? 1.0 : 0.0; };
	const auto Pressed = [Player](const FKey& Key) { return Player->WasInputKeyJustPressed(Key); };
	Commands.bPilotMouse = !bMapOpen && !Gunner;
	Commands.bStickThumb = Player->IsInputKeyDown(EKeys::ThumbMouseButton);
	Commands.bToggleStick = Pressed(EKeys::Backslash);
	Commands.RollRad = (Held(EKeys::E) - Held(EKeys::Q)) * RollRadPerSecond * GetWorld()->GetDeltaSeconds();
	Commands.Forward = Held(EKeys::W) - Held(EKeys::S);
	Commands.Right = Held(EKeys::D) - Held(EKeys::A);
	Commands.Up = Held(EKeys::SpaceBar) - Held(EKeys::LeftControl);
	Commands.bBurn = Player->IsInputKeyDown(EKeys::LeftShift);
	Commands.bLeave = Pressed(EKeys::F);
	Commands.bJump = Pressed(EKeys::J);
	Commands.bMap = Pressed(EKeys::M);
	Commands.bCruise = Pressed(EKeys::C);
	Commands.bDecouple = Pressed(EKeys::Z);
	Commands.bAutoLand = Pressed(EKeys::L);
	Commands.bGear = Pressed(EKeys::G);
	Commands.bRamp = Pressed(EKeys::K);
	Commands.bLights = Pressed(EKeys::N);
	Commands.bSwapView = Pressed(EKeys::V);
	if (bMapOpen)
	{
		// The mouse is on the map, not on the stick, and the arrows step through its places.
		bHoldPrimaryUntilRelease = bPrimaryDown;
		Commands.MapMove = FVector2D(MouseX, MouseY) * 0.0045;
		Commands.bMapPick = Pressed(EKeys::LeftMouseButton) || Pressed(EKeys::Enter);
		Commands.MapView = Pressed(EKeys::One) ? 1 : Pressed(EKeys::Two) ? 2 : Pressed(EKeys::Three) ? 3 : Pressed(EKeys::Four) ? 4 : Pressed(EKeys::Tab) ? 5 : 0;
		Commands.MapStep = Pressed(EKeys::Down) ? 1 : Pressed(EKeys::Up) ? -1 : 0;
	}
	else
	{
		Commands.bBrake = Player->IsInputKeyDown(EKeys::LeftAlt);
		Commands.bRestartPower = Pressed(EKeys::P);
		Commands.bToggleHints = !bTacticalMap && !Gunner && Pressed(EKeys::Slash);
		Commands.bToggleHold = Pressed(EKeys::MiddleMouseButton);
		Commands.GovernorStep = (Pressed(EKeys::MouseScrollUp) ? 1 : 0) - (Pressed(EKeys::MouseScrollDown) ? 1 : 0);
		Commands.bNextTarget = Pressed(EKeys::T);
		Commands.bNextHostile = Pressed(EKeys::R);
		Commands.bMineMode = Pressed(EKeys::B);
		Commands.Power = Pressed(EKeys::Up) ? 1 : Pressed(EKeys::Left) ? 2 : Pressed(EKeys::Right) ? 3 : Pressed(EKeys::Down) ? 4 : 0;
		Commands.bGlancePort = WyvernNavigator && !Gunner && !bThirdPersonCamera && Player->IsInputKeyDown(EKeys::Comma);
		Commands.bLook = !bTacticalMap && (Commands.bGlancePort || Player->IsInputKeyDown(EKeys::RightMouseButton));
		if (Commands.bLook)
		{
			// An instrument press stays captured until LMB itself is released.
			// Releasing RMB first must never let this click reach the flight trigger.
			bHoldPrimaryUntilRelease = bPrimaryDown;
			Commands.bPanelClick = !bThirdPersonCamera && !Commands.bGlancePort && Pressed(EKeys::LeftMouseButton);
			Commands.Look = FVector2D(MouseX, FSpaceOptions::Get().Pitch(MouseY)) * MouseRadPerCount * FSpaceOptions::Get().LookSpeed;
		}
		else
		{
			Commands.YawRad = static_cast<double>(MouseX) * MouseRadPerCount * FSpaceOptions::Get().LookSpeed;
			Commands.PitchRad = FSpaceOptions::Get().Pitch(static_cast<double>(MouseY)) * MouseRadPerCount * FSpaceOptions::Get().LookSpeed;
			Commands.bFire = bPrimaryDown && !bHoldPrimaryUntilRelease;
		}
	}
	return Commands;
}

void ASpaceShip::Say(const FString& Words)
{
	if (Words.IsEmpty())
	{
		return;
	}
	NoticeText = Words;
	NoticeClock = 3.5;
}

void ASpaceShip::SetFireGlow(const int32 Index, const FVector& AtM, const double Level)
{
	if (Index < 0)
	{
		return;
	}
	if (FireLamps.Num() <= Index)
	{
		FireLamps.SetNum(Index + 1);
		FireLevels.SetNumZeroed(Index + 1);
	}
	FireLevels[Index] = Level;
	if (Level > 0.0 && !FireLamps[Index])
	{
		UPointLightComponent* Glow = NewObject<UPointLightComponent>(this);
		Glow->SetupAttachment(GetRootComponent());
		Glow->SetIntensityUnits(ELightUnits::Lumens);
		Glow->SetLightColor(FLinearColor(1.f, 0.42f, 0.12f));
		Glow->SetAttenuationRadius(900.f);
		Glow->SetSourceRadius(40.f);
		Glow->SetCastShadows(false);
		Glow->RegisterComponent();
		FireLamps[Index] = Glow;
	}
	if (UPointLightComponent* Glow = FireLamps[Index])
	{
		Glow->SetRelativeLocation(AtM * 100.0);
		Glow->SetVisibility(Level > 0.0);
	}
}

void ASpaceShip::ApplyCabinLightState()
{
	FShipLampPool* PoolPtr = LampPools().Find(this);
	const bool bOff = !bPowerPlantOnline || CabinLights == 0;
	const bool bTacticalRed = CabinLights == 2;
	// An alarm's lamps glow red, they do not paint the room: a tenth of it, and the dip, once a second. (-PriorAlarmLight: all of it.)
	static const double AlarmRed = FParse::Param(FCommandLine::Get(), TEXT("PriorAlarmLight")) ? 1. : .1;
	const double EffectiveRed = bOff ? 0.0 : FMath::Max(AlarmRed*AlarmGlow, bTacticalRed ? 0.92 : 0.0);
	const double Pulse = AlarmGlow > 0.01 ? (0.55 + 0.45 * FMath::Sin(AlarmClock * 2.0 * UE_PI * 0.9)) : 1.0;
	const float DimScale = bOff
		? 0.0f
		: static_cast<float>(bTacticalRed && AlarmGlow <= 0.01 ? 0.55 : FMath::Lerp(1.0, 0.35 + 0.5 * Pulse, AlarmGlow));
	for (int32 Index = 0; Index < CabinLamps.Num(); ++Index)
	{
		if (UPointLightComponent* Lamp = CabinLamps[Index])
		{
			const float BaseLumens = PoolPtr && PoolPtr->Slots.IsValidIndex(Index) ? PoolPtr->Slots[Index].Lumens : 190000.f;
			const FLinearColor BaseColor = PoolPtr && PoolPtr->Slots.IsValidIndex(Index) ? PoolPtr->Slots[Index].Color : FLinearColor(1.f, 0.93f, 0.82f);
			const FLinearColor Lit = FMath::Lerp(BaseColor, FLinearColor(1.f, 0.08f, 0.04f), static_cast<float>(EffectiveRed));
			Lamp->SetLightColor(Lit);
			Lamp->SetIntensity(BaseLumens * DimScale * FSpaceSeatLevel::Share());
			Lamp->SetVisibility(!bOff);
		}
	}
}

void ASpaceShip::TickAlarm(const double Dt)
{
	// Fires flicker, the brighter the worse they are.
	for (int32 Index = 0; Index < FireLamps.Num(); ++Index)
	{
		if (UPointLightComponent* Glow = FireLamps[Index]; Glow && FireLevels.IsValidIndex(Index) && FireLevels[Index] > 0.0)
		{
			const double Flicker = 0.7 + 0.3 * FMath::Sin(GetWorld()->GetTimeSeconds() * (11.0 + Index)) * FMath::Sin(GetWorld()->GetTimeSeconds() * 7.3 + Index);
			Glow->SetIntensity(static_cast<float>(220000.0 * FireLevels[Index] * Flicker));
		}
	}
	BraceLeft = FMath::Max(BraceLeft - Dt, 0.0);
	LockOnLeft = FMath::Max(LockOnLeft - Dt, 0.0);
	// Keep large-ship interior lamp pools bound to the nearest lamps around the viewer.
	FShipLampPool* PoolPtr = LampPools().Find(this);
	if (PoolPtr && PoolPtr->bDynamic)
	{
		RefreshDynamicLamps(this, CabinLamps, *PoolPtr, Dt, false);
	}
	// Red, pulsing about once a second, while she is at action stations; each lamp's own color and lumens again after.
	const bool bWasAlarmed = AlarmGlow > 0.0;
	AlarmGlow = FMath::FInterpConstantTo(AlarmGlow, bAlarm ? 1.0 : 0.0, Dt, 1.5);
	if (AlarmGlow <= 0.0 && !bAlarm && !bWasAlarmed)
	{
		return;
	}
	AlarmClock += Dt;
	ApplyCabinLightState();
}

void ASpaceShip::Tick(const float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bShipAuthGameModePrereqAdded)
	{
		if (AGameModeBase* AuthGM = GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr)
		{
			AddTickPrerequisiteActor(AuthGM);
			bShipAuthGameModePrereqAdded = true;
		}
	}
	TickAlarm(DeltaSeconds);
	{
		const APlayerController* Eye = Cast<APlayerController>(GetController());
		FSpaceSeatLevel::Tick(*this, DeltaSeconds, Pilot && Eye && Eye->GetViewTarget() == this && ThirdPersonCameraBlend01 < .32f);
		FSpaceIntakeLight::Tick(*this);
	}
	if (HasMovingShipElevator())
	{
		StepShipElevators(DeltaSeconds);
	}
	if (!InteriorDoors.IsEmpty())
	{
		TickInteriorDoors(FMath::Max(static_cast<double>(DeltaSeconds), 1.0e-4));
	}
	if (IsSeatTransitioning())
	{
		StepSeatTransition(DeltaSeconds);
	}
	if (!Planet)
	{
		if (WyvernTransfer && (CoolingTouchSlot!=INDEX_NONE || WyvernTransfer->Governor.Active || WyvernTransfer->Hands[0].Busy()
			|| WyvernTransfer->Hands[1].Busy())) { ResetCockpitInput(); }
		TickPower(FCommands(), DeltaSeconds);
		if (bWyvernRefit)
		{
			EdgeHeat = {};
			TickWyvern(DeltaSeconds);
		}
		TickTurrets(FMath::Max(static_cast<double>(DeltaSeconds), 1.0e-4));
		TickCockpitMfds(DeltaSeconds, ResolveMfdViewerWorldCm());
		return;
	}
	// The world she is flying at is whichever is nearest: its ground, its pull, its "up".
	const ASpaceGameMode* Realm = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	if (APlanetActor* Near = Realm ? Realm->BodyAt(GetActorLocation()) : nullptr)
	{
		Planet = Near;
	}
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Dt = FMath::Max(static_cast<double>(DeltaSeconds), 1.0e-4);
	// A 55 ms frame used to lose half a metre at 100 m/s. The helm now
	// substeps that whole interval and collision sweeps the result once.
	const double MotionDt = spaceflight::MotionSeconds(Dt);
	FCommands Commands;
	if (Pilot)
	{
		if (!bMovingChair)
		{
			Commands = Script.IsSet() ? Script.GetValue() : ReadInput();
			Commands.bLook |= Commands.bGlancePort && WyvernNavigator && !bThirdPersonCamera;
		}
	}
	else if (Helm.IsSet() && !bLanded)
	{
		// One of the crew at the controls, flying her as the captain has told them.
		Commands = Helm.GetValue();
	}
	NoticeClock = FMath::Max(NoticeClock - Dt, 0.0);
	HintReminderSec = FMath::Max(0.,HintReminderSec-Dt);
	if (Pilot && Commands.bToggleHints && !Commands.bLeave && !bMapOpen && !bTacticalMap)
	{
		bFlightHints = !bFlightHints;
		HintReminderSec = 2.;
	}
	if (WyvernTransfer) { StepWyvernControl(Commands,Dt); }
	if (PendingSwitch != INDEX_NONE && !bMovingChair)
	{
		ConsumeWyvernSwitch(Commands);
	}
	if (bLanded && NavigatorInTransit())
	{
		// The HUD and COM display both follow NavigatorStatus directly.
		Commands.Up=Commands.Forward=0.;
		if (NavigatorInAisle()) { Commands.bLeave=false; }
		Commands.bRamp=false;
	}
	TickClearance(Commands, Dt);

	// The touchscreens go dark with the plant. A separate physical starter
	// always remains available, even after both breaker screens shut down.
	if (Pilot && Commands.bRestartPower && !IsWrecked() && (!bPowerPlantOnline || !bEnginesOnline))
	{
		SetPowerPlantOnline(true);
		SetEnginesOnline(true);
	}
	if (Commands.bPanelClick)
	{
		Commands.bFire = false;
	}
	TickMap(Commands);
	TickPower(Commands, DeltaSeconds);
	if (Commands.bNextTarget && System)
	{
		// The next place that exists, round and round.
		int32 Next = Target;
		do
		{
			Next = (Next + 1) % System->Num();
		} while (!System->Place(Next).bExists && Next != Target);
		SetDestination(Next);
	}

	// Room: how far it is to the nearest solid thing. Everything about how fast the ship may
	// go follows from it.
	const double AltitudeNowM = AltitudeM();
	GroundGapM = FMath::Max(0.0, FMath::Min(AltitudeNowM - StandM(), DeckGapM));
	Clearance = FMath::Max(AltitudeNowM, 0.0);
	DriveRoom = Clearance;
	if (System)
	{
		const planet::Vec3d Here = PlanetUnreal::ToPlanetPosition(GetActorLocation());
		// (The world she is at is not counted as a bare ball here: its own ground has been asked already.)
		const int32 At = Planet->SystemPlace;
		DriveRoom = FMath::Clamp(System->DriveRoomM(Here, At), 0.0, Clearance);
		Clearance = FMath::Clamp(System->ClearanceM(Here, nullptr, At), 0.0, Clearance);
	}
	// The fastest the flight computer will fly here: slow near the ground, where there are things
	// to hit, and faster with room, so one set of controls serves a landing and a climb to
	// orbit. More of the reactor to the engines raises it.
	const double Engine = EnginePower() * Class().Speed;
	TopSpeedCm = FMath::Clamp(25.0 + Clearance * 0.35, 25.0, 4000.0) * 100.0 * (0.7 + 0.15 * Power[Engines]) * Engine;
	if (Circuit.IsValid() && !bCruise && Jump == EJump::None)
	{
		// Honour the course's posted speed limit without changing the
		// pilot's governor, boost reserve or ordinary low-altitude limits.
		TopSpeedCm = FMath::Min(TopSpeedCm, Circuit->Route.LimitMps() * 100.);
	}
	TickParts(Commands, Dt);
	TickDrives(Dt);
	TickClearing();
	// The ramp not shut, she is held to a crawl; the gear down drags in the air, and the flight computer keeps
	// her below what would tear it off.
	if (HasRampDoor() && !IsRampShut())
	{
		TopSpeedCm = FMath::Min(TopSpeedCm, 2500.0);
	}
	if (HasMovingGear() && !IsGearUp() && AltitudeNowM < 60000.0)
	{
		TopSpeedCm = FMath::Min(TopSpeedCm, 25000.0);
	}

	// Hostile ships near: the flight computer holds the ship to fighting speeds (shots are only
	// so fast), and the sight can be locked on one of them.
	HostileCm = 1.0e12;
	ASpaceRaider* Close = Battle ? Battle->Nearest(GetActorLocation(), &HostileCm) : nullptr;
	if (!Close)
	{
		HostileCm = 1.0e12;
	}
	if (HostileCm < 2.0e6 && !bCruise)
	{
		TopSpeedCm = FMath::Min(TopSpeedCm, 30000.0 * (0.7 + 0.15 * Power[Engines]) * Engine);
	}
	if (!Locked.IsValid() || !Locked->IsAlive() || FVector::Dist(Locked->GetActorLocation(), GetActorLocation()) > 3.0e6)
	{
		// Without a lock the nearest is taken, once it is near enough to matter.
		Locked = HostileCm < 1.2e6 ? Close : nullptr;
	}
	if (Commands.bNextHostile && Battle)
	{
		const TArray<ASpaceRaider*> Wing = Battle->Raiders();
		if (Wing.Num() > 0)
		{
			Locked = Wing[(Wing.IndexOfByKey(Locked.Get()) + 1) % Wing.Num()];
		}
	}
	if (Pilot && Commands.bMineMode)
	{
		if (Systems.Rating(ESpaceBay::Utility) <= 0.0)
		{
			bMineMode = false;
			Say(Systems.Has(ESpaceBay::Utility) ? TEXT("MINING LASER OUT OF ACTION") : TEXT("NO MINING LASER FITTED: SHIPYARDS SELL THEM"));
		}
		else
		{
			bMineMode = !bMineMode;
			Say(bMineMode ? TEXT("MINING LASER") : TEXT("GUNS"));
		}
	}
	HitClock += Dt;

	FQuat Attitude = GetActorQuat();
	const spaceflight::Environment Env = FlightEnvironment();
	FVector FlightTravel = FVector::ZeroVector;
	bool bIntegratedFlight = false;
	const bool bJumping = TickJump(Commands, DeltaSeconds, Attitude);
	if (Pilot && Commands.bPilotMouse && !Commands.bLook && !Commands.bMap && !bMapOpen
		&& !bTacticalMap && !Gunner && !bMovingChair && !Commands.bLeave && !bJumping)
	{
		const bool bFree = !bAutoLand && !Commands.bAutoLand && !bLanded && Env.EnginePower > .0;
		// Meter only direct mouse displacement. A cruise transition,
		// attitude handover or free look must never inherit a pending flick.
		const bool bMeter = !bCruise && !Commands.bCruise && !Commands.bDecouple;
		PilotMouse.Step(Commands.YawRad,Commands.PitchRad,Dt,Env.RateLimit.z,Env.RateLimit.y,
			bFree,Commands.bStickThumb,Commands.bToggleStick,Commands.bBrake,
			bMeter ? Flight.YawLimit(Env) : 0., bMeter ? Flight.PitchLimit(Env) : 0.);
		if (Commands.bToggleStick)
		{
			Say(PilotMouse.Latched ? TEXT("MOUSE STICK   /   MOUSE 4 TO CENTRE") : TEXT("DIRECT STEERING"));
		}
	}
	else if (!Pilot || Commands.bLeave)
	{
		PilotMouse = {};
	}
	else
	{
		PilotMouse.Centre();
	}
	bool bSteered = false;
	if (bJumping)
	{
		Flight.CancelAssist();
		Flight.StepBoost(MotionDt, Env, false, Commands.bBurn);
	}
	if (!bJumping)
	{
		if (Pilot && Commands.bDecouple)
		{
			bDecoupled = !bDecoupled;
			Say(bDecoupled ? TEXT("FLIGHT COMPUTER OFF: DRIFTING") : TEXT("FLIGHT COMPUTER ON"));
		}
		if (Pilot && Commands.bCruise)
		{
			if (bCruise)
			{
				bCruise = false;
				Say(TEXT("CRUISE DISENGAGED"));
			}
			else if (CruiseBlocked().IsEmpty())
			{
				bCruise = true;
				bAutoLand = false;
				Throttle = 0.5;
				Say(TEXT("CRUISE ENGAGED"));
			}
			else
			{
				Say(TEXT("NO CRUISE: ") + CruiseBlocked());
			}
		}
		if (bCruise && DriveRoom < CruiseDropM)
		{
			bCruise = false;
			Say(TEXT("CRUISE DISENGAGED: TOO CLOSE"));
		}
		if (Env.EnginePower <= 0.0)
		{
			bAutoLand = bCruise = false;
		}
		if (Pilot && Commands.bAutoLand)
		{
			if (bAutoLand)
			{
				bAutoLand = false;
				Say(TEXT("AUTOLAND OFF"));
			}
			else if (Env.EnginePower <= 0.0)
			{
				Say(TEXT("ENGINES OFFLINE"));
			}
			else if (bLanded)
			{
				Say(TEXT("ALREADY LANDED"));
			}
			else if (const FPad* Pad = LandingPad())
			{
				bAutoLand = true;
				bCruise = false;
				AutoLandPad = *Pad;
				LandingSlotSec = 90.;
				AutoRoute = {};
				SetGear(true, false);
			}
			else
			{
				Say(PadInReach() ? TEXT("NO FREE BERTH FOR THIS SHIP") : TEXT("NO PAD IN REACH"));
			}
		}
		// A hand on the throttle takes the ship back from the automatic landing.
		if (Commands.bBrake && bCruise)
		{
			bCruise = false;
			Say(TEXT("CRUISE DISENGAGED"));
		}
		if (bAutoLand && (Commands.bBrake || Commands.bGear || FMath::Abs(Commands.Forward) + FMath::Abs(Commands.Right) + FMath::Abs(Commands.Up) > 0.1))
		{
			bAutoLand = false;
			Say(TEXT("AUTOLAND OFF"));
		}

		const bool bAuto = bAutoLand && TickAutoLand(MotionDt, Attitude);
		bSteered = bAuto;
		if (bAuto || bCruise)
		{
			// Navigation drives have their own velocity laws. Neither inherits a speed
			// hold or a roll correction from the manual controls.
			Flight.CancelAssist();
			Flight.StepBoost(MotionDt, Env, false, Commands.bBurn);
			if (!bAuto)
			{
				const FVector Limit = Class().TurnRate * (1.0 + 0.03 * PilotSkill);
				const FVector Asked = (FVector(-Commands.RollRad, -Commands.PitchRad, Commands.YawRad) / Dt)
					.BoundToBox(-Limit, Limit) * (0.4 * (0.85 + 0.05 * Power[Engines]));
				TurnRate += (Asked - TurnRate) * (1.0 - FMath::Exp(-4.0 * MotionDt));
				Attitude = (Attitude * FQuat::MakeFromRotationVector(TurnRate * MotionDt)).GetNormalized();
				Throttle = FMath::Clamp(Throttle + Commands.Forward * 0.45 * MotionDt, 0.0, 1.0);
				TopSpeedCm = FMath::Min(Clearance * CruisePerSecond * 100.0, CruiseTopCm);
				const FVector Want = Attitude.GetForwardVector() * TopSpeedCm * Throttle;
				VelocityCm += (Want - VelocityCm) * (1.0 - FMath::Exp(-0.9 * MotionDt));
				ThrustNow = FMath::Lerp(ThrustNow, Throttle, 1.0 - FMath::Exp(-3.0 * MotionDt));
			}
		}
		else if ((Pilot && !(bLanded && NavigatorInTransit())) || (Helm.IsSet() && !bLanded) || (Env.EnginePower <= 0.0 && !bLanded))
		{
			// A crew helmsman can command translation as well as rotation. A powerless
			// hull is ballistic even with the seat empty.
			FlightTravel = FlyByWire(Commands, Env, Dt, MotionDt, Attitude);
			bIntegratedFlight = true;
		}
		else
		{
			// The course keeper holds the inertial velocity while the pilot walks about.
			Flight.CancelAssist();
			Flight.StepBoost(MotionDt, Env, false, false);
			ThrustNow = 0.0;
			TurnRate = FVector::ZeroVector;
			if (bLanded)
			{
				VelocityCm = FVector::ZeroVector;
			}
		}
	}

	// Universal 1P Cockpit <-> 3P External Chase Camera toggle (V key while piloting).
	const double CamDt = MotionDt;
	if (Pilot && Commands.bSwapView && !bMapOpen && !bTacticalMap && !Gunner)
	{
		SetThirdPersonCamera(!bThirdPersonCamera);
	}
	const bool bWantShipThirdPerson = (Pilot && bThirdPersonCamera && !Gunner);
	const bool bRefitView=UsesWyvernView();
	const float BlendStep = bRefitView ? 1.f : static_cast<float>(CamDt / 0.28);
	ViewSettleSec=FMath::Min(1.,ViewSettleSec+CamDt);
	if (bWantShipThirdPerson)
	{
		ThirdPersonCameraBlend01 = FMath::Min(ThirdPersonCameraBlend01 + BlendStep, 1.0f);
	}
	else
	{
		ThirdPersonCameraBlend01 = FMath::Max(ThirdPersonCameraBlend01 - BlendStep, 0.0f);
	}
	if (Pilot && !Gunner)
	{
		// Hide pilot head/face/hair/neck in 1P cockpit (zero head-clipping); reveal smoothly when in 3P chase.
		const APlayerController* Observer = Cast<APlayerController>(GetController());
		const bool bShowPilotHead = bThirdPersonCamera || (ThirdPersonCameraBlend01 > 0.14f)
			// (A film's camera at the pilot's own eyes would look at the back of the eyeballs.)
			|| (Observer && Observer->GetViewTarget() && Observer->GetViewTarget() != this
				&& FVector::Dist(Observer->GetViewTarget()->GetActorLocation(), FromShipM(Class().EyeM)) > 45.);
		Pilot->SetPilotHeadHidden(!bShowPilotHead);
	}

	// The pilot's head (1P) or external chase orbit (3P): turned by the mouse while RMB is held,
	// and smoothly recentered when released.
	if (Pilot && Commands.bLook && !Gunner)
	{
		if (WyvernTransfer) { WyvernTransfer->StopCentring(); }
		if (Commands.bGlancePort && WyvernNavigator && !bThirdPersonCamera)
		{
			PortLook.Turn(Head.X,Head.Y,CamDt);
		}
		else
		{
			PortLook.Cancel();
		}
		if (bThirdPersonCamera)
		{
			ChaseReturnSec=0.;
			ChaseOrbitRad.X = FMath::UnwindRadians(ChaseOrbitRad.X + Commands.Look.X);
			ChaseOrbitRad.Y = FMath::Clamp(ChaseOrbitRad.Y + Commands.Look.Y, -0.55, 0.95);
			Head *= FMath::Max(0.0, 1.0 - 9.0 * CamDt);
		}
		else if (!PortLook.Held)
		{
			Head.X = FMath::Clamp(Head.X + Commands.Look.X, WyvernNavigator ? wyvern::navigator::Limit : -2.0, 2.0);
			Head.Y = FMath::Clamp(Head.Y + Commands.Look.Y, WyvernTransfer ? wyvern::transfer::LowPitchRad : -.95, 1.0);
			ChaseOrbitRad *= FMath::Max(0.0, 1.0 - 6.0 * CamDt);
		}
	}
	else
	{
		if (!WyvernNavigator || !Pilot || bThirdPersonCamera || !PortLook.Step(Head.X,Head.Y,CamDt))
		{
			PortLook.Cancel();
			if (!WyvernTransfer || !Pilot || bThirdPersonCamera || bMovingChair || !WyvernTransfer->Centre(Head.X,Head.Y,CamDt))
			{
				Head *= FMath::Max(0.0, 1.0 - 9.0 * CamDt);
			}
		}
		if (bRefitView && bThirdPersonCamera && !ChaseOrbitRad.IsZero())
		{
			ChaseOrbitRad *= wyvern::view::ReturnFactor(ChaseReturnSec,CamDt);
			ChaseReturnSec += CamDt;
			if (ChaseOrbitRad.SizeSquared()<1.e-9) { ChaseOrbitRad=FVector2D::ZeroVector; }
		}
		else { ChaseOrbitRad *= FMath::Max(0.0, 1.0 - 5.5 * CamDt); }
	}

	// The pilot is a body in a seat: thrown back a little when the engines push, forward when
	// they brake, and shaken by thick air at speed and by the hyperdrive as it spools.
	const FVector Felt = bJumping ? FVector::ZeroVector : Attitude.UnrotateVector(VelocityCm - LastVelocityCm) / FMath::Max(Dt, 1.0e-3);
	if (bWyvernRefit && !bShell && !bJumping && !bCruise && !IsWrecked())
	{
		// Contact stops the ram flow. Keep ambient density and continue
		// cooling the leading edge after the landing legs take the load.
		const FVector Relative = Attitude.UnrotateVector(VelocityCm)*.01;
		const auto AirVelocity = bLanded ? planet::Vec3d() :
			planet::Vec3d(Relative.X,Relative.Y,Relative.Z)-Flight.WindMps;
		EdgeHeat.Step(MotionDt,Env.Density,AirVelocity);
	}
	else { EdgeHeat = {}; }
	{
		// The deck plating makes up for a steady push, and for most of any other: what is left is the change.
		// (Cruise is no push at all, and whatever is left on coming out of it is no more than a hard turn.)
		const FVector Push = bCruise || bDeckCruised ? FVector::ZeroVector : (Felt * 0.01).GetClampedToMaxSize(60.0);
		bDeckCruised = bCruise;
		DeckSlow += (Push - DeckSlow) * (1.0 - FMath::Exp(-Dt / 0.7));
		DeckPulse *= FMath::Exp(-Dt / 0.12);
		DeckNow = ((Push - DeckSlow) * 0.15).GetClampedToMaxSize(9.0) + DeckPulse;
	}
	LastVelocityCm = VelocityCm;
	const FVector Thrown = (-Felt * 0.0011).GetClampedToMaxSize(4.5);
	static const bool bPriorHead = FParse::Param(FCommandLine::Get(), TEXT("PriorHead"));
	if (bPriorHead) { HeadShift += (Thrown - HeadShift) * FMath::Min(1.0, 5.0 * CamDt); }
	else
	{
		PilotHead.Step(CamDt, {Felt.X * 0.01, Felt.Y * 0.01, Felt.Z * 0.01}, {-TurnRate.X, -TurnRate.Y, TurnRate.Z});
		HeadShift = FVector(PilotHead.At.X, PilotHead.At.Y, PilotHead.At.Z);
	}
	ShakeClock += CamDt;
	const double Slip = FMath::Abs(Flight.SlipRad) + FMath::Abs(Flight.IncidenceRad);
	const double Buffet = FMath::Clamp(Env.Density * FMath::Square(SpeedMps() / 900.0), 0.0, 1.0) * 0.55
		+ .24*EdgeHeat.Buffet
		+ .123*Induction.Pulse
		+ Flight.Wing * (FMath::SmoothStep(0.2, 0.65, Slip) * 0.28 + 0.12 * Flight.Turbulence)
		+ (Jump == EJump::Spooling ? 0.5 * JumpProgress() : Jump == EJump::Tunnel ? 0.35 : 0.0);
	const FVector Shake = FVector(0.0, FMath::Sin(ShakeClock * 61.0) + 0.6 * FMath::Sin(ShakeClock * 97.3 + 1.0),
		FMath::Sin(ShakeClock * 73.1 + 2.0) + 0.6 * FMath::Sin(ShakeClock * 113.7)) * Buffet * (Pilot ? 0.45 : 0.0);
	LastShakeLocalCm = Shake;
	// (Or at a turret: the view is the turret's.)
	TickGunner(Dt);

	// Keep the feet planted as the hull settles. This vertical displacement
	// belongs to the struts, so it never changes inertial flight velocity.
	FVector Chassis = GetActorLocation();
	if (bWyvernRefit && (GearSuspension.VelocityMps != 0.0 || GearSuspension.StrokeM != 0.0))
	{
		const double ReboundM = GearSuspension.Settle(MotionDt);
		if (bWasLanded)
		{
			Chassis += Attitude.GetUpVector() * (ReboundM * 100.0);
		}
		PlaceParts();
	}
	const double SinkMps = -FVector::DotProduct(VelocityCm, Attitude.GetUpVector()) * 0.01;
	FVector Location = Chassis + (bIntegratedFlight ? FlightTravel : VelocityCm * MotionDt);
	// Whatever is solid stops it: a station's decks, a building. (Far from everything there is
	// nothing to ask about.)
	bool bOnSurface = false;
	DeckGapM = 1.e9;
	if (!bJumping && Clearance < 3000.0)
	{
		Location = MoveThroughWorld(Chassis, Location, Attitude);
		double Below = 0.0;
		FVector Normal = FVector::UpVector;
		const bool bApproachingDeck = Commands.Up < -0.02 && !bDecoupled && !bCruise;
		if (SurfaceBelow(Location, Attitude, bApproachingDeck ? 70000.0 : 3000.0, Below, Normal))
		{
			DeckGapM = FMath::Max(0.0, Below * 0.01);
			bOnSurface = Below < 6.0 && VelocityCm.Size() < 150.0;
			// What stands under her belly or under one foot alone does not carry her: she does not count as landed on it, and says why she goes no lower.
			static const bool bPriorHang = FParse::Param(FCommandLine::Get(), TEXT("PriorHangingFeet"));
			bool bNoRoom = false;
			if (!bPriorHang && !bWasLanded && Pilot && bPowerPlantOnline && bEnginesOnline && Below < 300.0 && VelocityCm.Size() < 150.0 && IsGearDown())
			{
				const bool bHangs = SpaceShipStance::Of(Class().Id) && Below < 6.0 && HangingFeet(Location, Attitude) > 1;
				bOnSurface &= !bHangs;
				bNoRoom = bHangs || (Commands.Up < -0.02 && Below > 6.0 && VelocityCm.Size() < 20.0);
			}
			NoRoomClock = bNoRoom ? NoRoomClock + Dt : 0.0;
			if (NoRoomClock > 0.6)
			{
				NoRoomClock = -3.0;
				Say(TEXT("NO ROOM FOR THE GEAR   SET DOWN CLEAR OF IT"));
			}
			// The last stretch down, the ship levels itself to what it is landing on.
			if (!bSteered && Below < 2500.0 && VelocityCm.Size() < 4000.0)
			{
				const FQuat Level = FQuat::FindBetweenNormals(Attitude.GetUpVector(), Normal);
				Attitude = (FQuat::Slerp(FQuat::Identity, Level, FMath::Min(1.0, 1.6 * (1.0 - Below / 2500.0) * Dt)) * Attitude).GetNormalized();
			}
		}
	}

	// The landing gear cannot pass below the ground or the sea.
	const planet::Vec3d Position = Planet->ToPlanetM(Location);
	const planet::Vec3d Up = planet::normalized(Position);
	const double HeightM = planet::length(Position) - Terrain.radiusM();
	bLanded = bOnSurface;
	double ImpactMps = bOnSurface && !bWasLanded ? FMath::Max(SinkMps, 0.0) : 0.0;
	if (HeightM < 20000.0)
	{
		double GroundM = spaceflight::SurfaceHeightM(*Planet, Up);
		FVector GroundUp = PlanetUnreal::Direction(Up);
		if (HeightM - GroundM < 300.0)
		{
			// (Close to it: a long ship measures the ground under all of her.)
			double SlopeDeg = 0.0, HighM = 0.0;
			if (!FeetPlane(Location, Attitude, GroundM, GroundUp, SlopeDeg, HighM))
			{
				GroundPlane(Location, Attitude, GroundM, GroundUp);
				bSteepRefused = false;
			}
			else
			{
				// A hillside too steep to stand on does not take her while a pilot flies her: she is eased off it and stays in the hover.
				bSteepRefused = !bWasLanded && !bOnSurface && DeckGapM > 30.0 && Pilot && bPowerPlantOnline && bEnginesOnline
					&& VelocityCm.Size() < 4000.0 && spaceflight::slope::Refuses(bSteepRefused, SlopeDeg);
				if (bSteepRefused)
				{
					const double AboveM = planet::length(Position) - Terrain.radiusM() - GroundM - StandM();
					SteepHoldM = spaceflight::slope::Hold(SteepHoldM, HighM - GroundM + spaceflight::slope::ClearM, AboveM, Dt);
					GroundUp = PlanetUnreal::Direction(Up);
					SteepClock = Commands.Up < -0.02 && AboveM < SteepHoldM + 0.3 ? SteepClock + Dt : 0.0;
					if (SteepClock > 0.6)
					{
						SteepClock = -3.0;
						Say(TEXT("TOO STEEP TO SET DOWN   FIND FLATTER GROUND"));
					}
				}
			}
		}
		else { bSteepRefused = false; }
		if (!bSteepRefused) { SteepHoldM = SteepClock = 0.0; }
		const double FloorM = Terrain.radiusM() + GroundM + StandM() + SteepHoldM;
		bLanded |= !bSteepRefused && planet::length(Position) <= FloorM + 0.02;
		if (planet::length(Position) < FloorM)
		{
			const FVector UpCm = PlanetUnreal::Direction(Up);
			ImpactMps = bSteepRefused ? ImpactMps : FMath::Max(ImpactMps, FMath::Max(-FVector::DotProduct(VelocityCm, UpCm), 0.0) * 0.01);
			Location = Planet->FromPlanetM(Up * FloorM);
			VelocityCm -= UpCm * FMath::Min(FVector::DotProduct(VelocityCm, UpCm), 0.0);
		}
		// And levels itself to the ground the same way.
		const double AboveM = planet::length(Position) - FloorM;
		if (!bJumping && !bSteered && !bOnSurface && AboveM < 25.0 && VelocityCm.Size() < 4000.0)
		{
			const FQuat Level = FQuat::FindBetweenNormals(Attitude.GetUpVector(), GroundUp);
			Attitude = (FQuat::Slerp(FQuat::Identity, Level, FMath::Min(1.0, 1.6 * (1.0 - FMath::Max(AboveM, 0.0) / 25.0) * Dt)) * Attitude).GetNormalized();
		}
	}
	SetActorLocationAndRotation(Location, Attitude);
	TickGroundProfile(Env,Dt);
	TickLandingSurvey(MotionDt);
	TickFlightCourse(MotionDt);
	TickReturnGuidance(Env, MotionDt, Chassis);

	// 1P Cockpit / 3P External Ship Chase camera is finalized in CalcCamera() (TG_PostUpdateWork)
	// strictly after ship transform & physics settle; keep Eye updated here only when another
	// ViewTarget is active (e.g. external cutscene/overview cameras).
	const APlayerController* ShipPC = Cast<APlayerController>(GetController());
	const bool bShipIsActiveViewTarget = (ShipPC != nullptr && ShipPC->GetViewTarget() == this);
	if (!bShipIsActiveViewTarget)
	{
		UpdateShipCamera(DeltaSeconds, /*bSnapImmediate=*/false);
	}
	if (Pilot || FocusedMfdSlot != INDEX_NONE)
	{
		TickCockpitInput(Commands, Dt);
	}
	// Down on her belly, gear not under her: the hull takes it, and more for every metre a second she came down
	// at; dragged along the ground so, it goes on wearing.
	if (HasMovingGear() && GearNow < 0.9 && bLanded)
	{
		if (!bWasLanded)
		{
			++Bellies;
			Integrity = FMath::Max(Integrity - (0.04 + 0.015 * ImpactMps), 0.0);
			Say(TEXT("BELLY LANDING: HULL DAMAGED"));
		}
		if (VelocityCm.Size() > 80.0)
		{
			Integrity = FMath::Max(Integrity - 0.01 * Dt * VelocityCm.Size() * 0.01, 0.0);
			ScrapeClock += Dt;
			if (ScrapeClock > 2.0)
			{
				ScrapeClock = 0.0;
				Say(TEXT("SCRAPING ON HER BELLY"));
			}
		}
	}
	if (bWyvernRefit && bLanded && !bWasLanded && IsGearDown())
	{
		GearSuspension.Contact(FMath::Max(ImpactMps, SinkMps));
	}
	bWasLanded = bLanded;

	// Fuel is taken on wherever the ship stands on a pad with services (or within 500 m on open ground for ships too large for pads).
	bRefuelling = false;
	if (bLanded && System && Fuel < 1.0)
	{
		const FPad* Pad = PadInReach();
		if (bRefuelAllowed && Pad && System->Place(Pad->Place).bServices)
		{
			const bool bTooLargeForPad = Class().HullHalfM.X * 2.0 > Pad->SizeM + 14.0;
			const double RefuelReachCm = bTooLargeForPad ? 50000.0 : Pad->SizeM * 70.0;
			if (FVector::Dist(Pad->CentreCm, Location) < RefuelReachCm)
			{
				bRefuelling = true;
				Fuel = FMath::Min(1.0, Fuel + 0.05 * Dt);
			}
		}
	}
	const bool bDriveCharging = DriveReady < 1.0;
	DriveReady = FMath::Min(1.0, DriveReady + Dt / DriveRechargeSeconds * (0.7 + 0.15 * Power[Engines]) * (1.0 + 0.25 * EngineerSkill) * Systems.Rating(ESpaceBay::JumpDrive));

	// The machinery: worked, warmed and worn by what the ship is doing.
	{
		FSpaceShipSystems::FLoad Load;
		Load.Thrust = ThrustNow;
		Load.bFiring = bFiredLately;
		Load.bCharging = bDriveCharging || Jump != EJump::None;
		Load.bShielding = HitClock < 4.0 || ShieldLevel < 1.0;
		Load.bFlying = !bLanded;
		Systems.Tick(Dt, Load);
		Say(Systems.TakeNews());
		TickMending(Dt);
		TickLamps(Dt);
		// A holed tank loses fuel.
		const int32 Tank = Systems.BayOf(ESpaceBay::FuelTank);
		if (Tank >= 0 && Systems.Bays()[Tank].Health < 0.5f && !bLanded)
		{
			Fuel = FMath::Max(0.0, Fuel - Dt * 0.004 * (0.5 - Systems.Bays()[Tank].Health));
		}
		// With no shield generator there are no shields.
		if (Systems.Rating(ESpaceBay::Shield) <= 0.0)
		{
			ShieldLevel = 0.0;
		}
		// Cutting the plant drops power to every bay. Leave the pilot's
		// assist selection intact through a normal shutdown / restart.
		// While dark the powerless hull already flies ballistically.
		if (bPowerPlantOnline && Systems.Rating(ESpaceBay::Avionics) <= 0.0)
		{
			bDecoupled = true;
			bAutoLand = false;
		}
	}

	// Her engines' flames, by how hard they are burning (a little even idling in flight; none set down, offline or wrecked).
	if (bWyvernRefit)
	{
		if (WyvernTransfer)
		{
			const auto Fraction=[](double Value,double Rate)
			{
				return FMath::Clamp(Value/FMath::Max(.12,Rate),-1.,1.);
			};
			planet::Vec3d Demand, Response;
			if (Pilot && !bMovingChair && !bJumping)
			{
				Demand={Fraction(Commands.RollRad/Dt,Env.RateLimit.x),Fraction(Commands.PitchRad/Dt,Env.RateLimit.y),
					Fraction(Commands.YawRad/Dt,Env.RateLimit.z)};
				Response={Fraction(-TurnRate.X,Env.RateLimit.x),Fraction(-TurnRate.Y,Env.RateLimit.y),
					Fraction(TurnRate.Z,Env.RateLimit.z)};
			}
			WyvernTransfer->Inputs.Step(Demand,Response,MotionDt);
		}
		TickWyvern(MotionDt);
	}
	if (ASpaceEffects* Show = ASpaceEffects::Get(this); Show && !bLanded && !IsWrecked() && bPowerPlantOnline && bEnginesOnline)
	{
		if (bWyvernRefit)
		{
			DrawWyvernDrive(*Show);
		}
		else
		{
			const double Level = FMath::Clamp(0.22 + 0.78 * ThrustNow + (bCruise ? 0.4 : 0.0), 0.0, 1.0);
			// The fighters' mouths are half as wide again as they are high. The Shrike burns bluer, the Kestrel paler and shorter.
			const int32 Tone = Class().Id == TEXT("shrike_v7") ? 1 : Class().Id == TEXT("kestrel_v7") ? 2 : 0;
			for (const FVector4& Each : Class().NozzlesM)
			{
				if (ASpaceEffects::HasJets())
				{
					Show->Jet(FromShipM(FVector(Each.X, Each.Y, Each.Z)), -GetActorForwardVector(), GetActorRightVector(), Each.W * 118.0, Tone ? 1.45 : 1.15, Level, Flight.Boost,
						Flight.Density, 1.5*FSpaceSeatLevel::Fire(), Tone, Tone == 2 ? .75 : 1.);
					Show->HotAir(FromShipM(FVector(Each.X, Each.Y, Each.Z)), -GetActorForwardVector(), GetActorRightVector(), Each.W * 100.0, Level, Flight.Density);
					continue;
				}
				Show->Plume(FromShipM(FVector(Each.X, Each.Y, Each.Z)), -GetActorForwardVector(), Each.W * 100.0, Level, FSpaceSeatLevel::Afar()*FLinearColor(26000.f, 70000.f, 190000.f));
			}
		}
	}
	TickGuns(Commands, DeltaSeconds);
	TickDisplays();
	TickCockpitMfds(DeltaSeconds, ResolveMfdViewerWorldCm());
	if (ShipSmartObjectRegistry.LiveSlotCount() > 0)
	{
		const FTransform CurShipXf = GetActorTransform();
		const double MovedSqCm = FVector::DistSquared(CurShipXf.GetLocation(), LastShipSmartObjectsXf.GetLocation());
		const double RotDeltaRad = CurShipXf.GetRotation().AngularDistance(LastShipSmartObjectsXf.GetRotation());
		const bool bClaims = ShipSmartObjectRegistry.ActiveClaimCount()>0;
		if (MovedSqCm > (bClaims ? .25 : 2500.) || RotDeltaRad > FMath::DegreesToRadians(bClaims ? .025 : 1.))
		{
			if (ShipSmartObjectRegistry.MoveAttachedSite(ShipSmartSiteKey,LastShipSmartObjectsXf,CurShipXf)>0)
			{
				LastShipSmartObjectsXf = CurShipXf;
			}
			else { RefreshShipSmartObjectTransforms(); }
		}
	}

	// The view widens a little with speed, narrows as the drive spools, and is flung wide in the tunnel.
	const double Hurry = FMath::Clamp(SpeedMps() / FMath::Max(TopSpeedMps() * (bCruise ? 1.0 : 3.0), 1.0), 0.0, 1.0);
	// The two upper arcs on the Wyvern displays just fit into a
	// 90-degree horizontal lens at rest. Keep that view on takeoff
	// and ease the extra widening so speed doesn't shrink the dials.
	const bool bPanorama = WyvernFaceplate && !bThirdPersonCamera;
	double Wide = bPanorama ? 90.0 + 3.0*Hurry : RestView + (bCruise ? 9.0 : 6.0) * Hurry;
	if (bRefitView && !bThirdPersonCamera) { Wide+=1.68*wyvern::view::Settle(ViewSettleSec); }
	if (Jump == EJump::Spooling)
	{
		Wide = FMath::Lerp(Wide, 72.0, JumpProgress());
	}
	else if (Jump == EJump::Tunnel)
	{
		Wide = FMath::Lerp(72.0, 116.0, FMath::SmoothStep(0.0, 0.35, JumpProgress()));
	}
	else if (Jump == EJump::Arriving)
	{
		Wide = FMath::Lerp(116.0, Wide, FMath::SmoothStep(0.0, 1.0, JumpProgress()));
	}
	// Looking down at the dash in 1P cockpit, the pilot leans in to read it (not in 3P chase).
	if (ThirdPersonCameraBlend01 < 0.25f)
	{
		const double Shoulder=WyvernNavigator ? wyvern::navigator::OffsetCm(Head.X).Amount : 0.;
		Wide = FMath::Lerp(Wide, 57.0, FMath::SmoothStep(0.12, 0.5, -Head.Y)*(1.-Shoulder));
		if (WyvernTransfer) { Wide=FMath::Lerp(Wide,96.,PilotGlance()); }
		if (PortLook.Held)
		{
			Wide = FMath::Lerp(Wide,FMath::Min(Wide,74.),Shoulder);
		}
	}
	if (bMovingChair)
	{
		const double EndFov = SeatPhase==EShipSeatPhase::ExitingStand ? static_cast<double>(FSpaceOptions::Get().View) : Wide;
		const double Progress = SpaceElevatorKinematics::QuinticSmoothStep(SeatTransitionProgress());
		SmoothedShipFovDeg = FMath::Lerp(SeatStartFovDeg,EndFov,Progress);
		if (WyvernTransfer) { SmoothedShipFovDeg+=WyvernTransfer->Motion.Look.Widen; }
		bShipFovInitialized = true;
	}
	else if (!bShipFovInitialized)
	{
		SmoothedShipFovDeg = Wide;
		bShipFovInitialized = true;
	}
	else
	{
		SmoothedShipFovDeg = FMath::FInterpTo(SmoothedShipFovDeg, Wide, CamDt, 10.0);
	}
	Eye->SetFieldOfView(static_cast<float>(SmoothedShipFovDeg));

	// Keep the visibly seated playable MetaHuman pilot locked crisply to HOTAS stick & throttle every frame
	// with ZERO autonomous casual NPC look-around (head faces dead ahead, or tracks explicit 1P RMB freelook only).
	if (Pilot)
	{
		if (USpaceAnimInstance* PilotAnim = Pilot->Animation())
		{
			PilotAnim->bIsPlayerControlled = true;
			PilotAnim->Ride.bOn = false;
			PilotAnim->GroundVelocity = FVector2D::ZeroVector;
			PilotAnim->bInAir = false;
			PilotAnim->Stance = ESpaceStance::Unarmed;
			PilotAnim->HeadYawRad = bThirdPersonCamera ? 0.0f : static_cast<float>(Head.X);
			PilotAnim->HeadPitchRad = bThirdPersonCamera ? 0.0f : static_cast<float>(Head.Y);
			if (bMovingChair && WyvernTransfer)
			{
				const auto Gaze=Eye->GetRelativeRotation();
				const double Angle=FMath::UnwindDegrees(Gaze.Yaw-WyvernTransfer->OperatorPose.Facing);
				PilotAnim->HeadYawRad=FMath::DegreesToRadians(static_cast<float>(FMath::Clamp(Angle,-69.,69.)));
				PilotAnim->HeadPitchRad=FMath::DegreesToRadians(static_cast<float>(FMath::Clamp(Gaze.Pitch,-57.,45.)));
			}
			const FVector ViewerWorldCm = Eye ? Eye->GetComponentLocation() : GetActorLocation();
			SyncSeatedCrewAnimBridge(PilotAnim, 0, ViewerWorldCm);
			PilotAnim->Bridge.bHasLookAtTarget = false;
			PilotAnim->LeftHandIKTargetWorld = PilotAnim->Bridge.LeftHandIKWorldCm;
			PilotAnim->LeftHandIKAlpha = PilotAnim->Bridge.HandIKAlpha;
			PilotAnim->SeatPelvisOffsetZ = 10.0f;
		}
	}

	if (Pilot && Commands.bLeave && Jump == EJump::None)
	{
		if (bCruise)
		{
			Say(TEXT("DROP OUT OF CRUISE BEFORE LEAVING THE SEAT"));
		}
		else if (!Class().bWalkIn && !bLanded)
		{
			Say(TEXT("LAND BEFORE CLIMBING OUT"));
		}
		else
		{
			bMapOpen = false;
			if (!BeginPilotRise()) { UnseatPilot(); }
		}
	}
}

double ASpaceShip::PilotGlance() const
{
	if (!WyvernTransfer || !Pilot || Gunner || bThirdPersonCamera || bMovingChair) { return 0.; }
	const double Shoulder=WyvernNavigator ? wyvern::navigator::OffsetCm(Head.X).Amount : 0.;
	return wyvern::transfer::Glance(Head.Y,Shoulder);
}

FTransform ASpaceShip::CockpitViewLocal() const
{
	// Include the top of the Wyvern's instrument panel in the resting view.
	// Restore the exact head angles when deliberately looking at an instrument.
	const double RestDip = bWyvernRefit ? -wyvern::chair::RestPitch : fighter::seat::Fits(ActiveHullMeshPath) ? -fighter::seat::RestPitch : 0.0;
	const double DashDip = RestDip * (1.0 - FMath::SmoothStep(0.02, 0.41, Head.Size()));
	FRotator Look(FMath::RadiansToDegrees(Head.Y) - DashDip, FMath::RadiansToDegrees(Head.X), 0.0);
	const auto Turn = WyvernNavigator ? wyvern::navigator::OffsetCm(Head.X) : wyvern::navigator::Glance{};
	const auto Offset=WyvernTransfer && !bMovingChair ? wyvern::transfer::ShiftCm(Head.Y,Turn.Amount,Head.X) : planet::Vec3d{};
	const double Motion=WyvernTransfer && Pilot && !bThirdPersonCamera && !bMovingChair
		? wyvern::transfer::BracedHeadScale(Head.Y,Head.X,Turn.Amount) : 1.;
	Look.Pitch += FMath::RadiansToDegrees(PilotHead.Tilt.Y)*Motion;
	Look.Yaw += FMath::RadiansToDegrees(PilotHead.Tilt.Z)*Motion;
	Look.Roll += FMath::RadiansToDegrees(PilotHead.Tilt.X)*Motion;
	return FTransform(Look,CockpitEyeLocalM()*100. + FVector(Turn.X+Offset.x,Turn.Y,Turn.Z+Offset.z)
		+(HeadShift+LastShakeLocalCm)*Motion);
}

void ASpaceShip::UpdateShipCamera(const float DeltaTime, const bool bSnapImmediate)
{
	if (!Eye || IsSeatTransitioning() || Gunner != nullptr)
	{
		return;
	}
	if (!bSnapImmediate && bShipCameraCached && LastShipCameraFrame == GFrameCounter)
	{
		return;
	}
	LastShipCameraFrame = GFrameCounter;

	const double CamDt = bSnapImmediate
		? 0.0
		: spaceflight::MotionSeconds(DeltaTime);

	const FTransform CockpitView = CockpitViewLocal();
	const FVector Pos1PLocalCm = CockpitView.GetLocation();
	const FQuat Rot1PLocal = CockpitView.GetRotation();

	FVector Pos3PLocalCm = Pos1PLocalCm;
	FQuat Rot3PLocal = Rot1PLocal;
	if (ThirdPersonCameraBlend01 > 0.001f || bThirdPersonCamera)
	{
		double BackM = 24.0;
		double UpM = 6.5;
		ComputeChaseCameraParamsM(Class().HullHalfM, BackM, UpM);

		// Ship-local damped chase lag & gentle bank follow (damping local spring offset, never raw world coords).
		const FVector TargetLagCm(
			-FMath::Clamp(ThrustNow, 0.0, 1.0) * 180.0 - (bCruise ? 160.0 : 0.0),
			FMath::Clamp(TurnRate.Z * 140.0, -240.0, 240.0),
			FMath::Clamp(-TurnRate.Y * 120.0, -180.0, 180.0));
		const double TargetChaseRollDeg = FMath::Clamp(-TurnRate.X * 6.5, -8.5, 8.5);
		if (bSnapImmediate || CamDt <= 0.0)
		{
			SmoothedChaseLagLocalCm = TargetLagCm;
			SmoothedChaseRollDeg = TargetChaseRollDeg;
		}
		else
		{
			SmoothedChaseLagLocalCm = FMath::VInterpTo(SmoothedChaseLagLocalCm, TargetLagCm, CamDt, 4.0);
			SmoothedChaseRollDeg = FMath::FInterpTo(SmoothedChaseRollDeg, TargetChaseRollDeg, CamDt, 4.5);
		}

		const FVector PivotLocalCm = Class().HullMiddleM * 100.0 + FVector(0.0, 0.0, UpM * 30.0);
		const FQuat OrbitQ = FRotator(
			FMath::RadiansToDegrees(-ChaseOrbitRad.Y),
			FMath::RadiansToDegrees(ChaseOrbitRad.X),
			0.0).Quaternion();
		const FVector ChaseBackDirLocal = OrbitQ.RotateVector(FVector(-1.0, 0.0, 0.0));
		const bool bFitView = UsesWyvernView();
		const double Settle = bFitView ? wyvern::view::Settle(ViewSettleSec) : 0.;
		const double DesiredChaseDistCm = BackM * 100.0 + 114.*Settle;
		FVector DesiredChaseLocalCm = PivotLocalCm
			+ ChaseBackDirLocal * DesiredChaseDistCm
			+ FVector(0.0, 0.0, UpM * 70.0)
			+ SmoothedChaseLagLocalCm;
		const FVector LeadM(Class().HullHalfM.X*.55,0.,UpM*.16);
		FVector LookTargetLocalCm = (Class().HullMiddleM+LeadM)*100.;
		if (bFitView)
		{
			double Aspect=16./9.;
			const auto* Player=Cast<APlayerController>(GetController());
			if (const auto* Local = Player ? Player->GetLocalPlayer() : nullptr)
			{
				int32 W=0,H=0;
				Player->GetViewportSize(W,H);
				if (W>0 && H>0 && Local->Size.X>0. && Local->Size.Y>0.)
				{
					Aspect=(W*Local->Size.X)/(H*Local->Size.Y);
					// With a fixed vertical field, extra screen width
					// already exposes more of the ship on a wide display.
					if (Local->AspectRatioAxisConstraint==AspectRatio_MaintainYFOV)
					{
						Aspect=FMath::Min(Aspect,16./9.);
					}
				}
			}
			const auto M=[](const FVector& P) { return planet::Vec3d(P.X,P.Y,P.Z); };
			const auto Fitted=wyvern::view::Solve(M(DesiredChaseLocalCm*.01),M(Class().HullMiddleM),M(LeadM),
				ChaseBackDirLocal.X,FMath::DegreesToRadians(SmoothedChaseRollDeg),SmoothedShipFovDeg,Aspect,GearNow,RampNow);
			DesiredChaseLocalCm=FVector(Fitted.Eye.x,Fitted.Eye.y,Fitted.Eye.z)*100.;
			LookTargetLocalCm=FVector(Fitted.Focus.x,Fitted.Focus.y,Fitted.Focus.z)*100.;
		}

		// Keep 3P chase camera clear of terrain, landing pads, and structures on ECC_Camera
		// (ignoring self, pilot, gunner & aboard actors) with 0.25s release hysteresis to prevent boom pumping.
		const FTransform ShipXf = GetActorTransform();
		const FVector PivotWorldCm = ShipXf.TransformPosition(PivotLocalCm);
		// Apply terrain clearance before checking the Wyvern's boom. A
		// vertical correction after a sweep could put it through a roof.
		const auto ClearPlanet=[&](FVector& PointCm)
		{
			if (!Planet) { return; }
			const planet::TerrainModel& Terrain = Planet->Terrain();
			const planet::Vec3d CamPosPlanetM = Planet->ToPlanetM(PointCm);
			const double CamPosRadiusM = planet::length(CamPosPlanetM);
			const planet::Vec3d CamUpPlanet = planet::normalized(CamPosPlanetM);
			const double CamMinRadiusM = Terrain.radiusM() + spaceflight::SurfaceHeightM(*Planet, CamUpPlanet) + 1.8;
			const double TargetGroundLiftCm = FMath::Max(0.0, (CamMinRadiusM - CamPosRadiusM) * 100.0);
			if (bSnapImmediate || TargetGroundLiftCm >= SmoothedGroundLiftCm || CamDt <= 0.0)
			{
				SmoothedGroundLiftCm = TargetGroundLiftCm;
			}
			else
			{
				SmoothedGroundLiftCm = FMath::FInterpTo(SmoothedGroundLiftCm, TargetGroundLiftCm, CamDt, 6.0);
			}
			if (SmoothedGroundLiftCm > 0.01)
			{
				PointCm += PlanetUnreal::Direction(CamUpPlanet) * SmoothedGroundLiftCm;
			}
		};
		FVector DesiredWorldCm = ShipXf.TransformPosition(DesiredChaseLocalCm);
		if (bFitView) { ClearPlanet(DesiredWorldCm); }
		FVector CamRayDir = (DesiredWorldCm - PivotWorldCm).GetSafeNormal(UE_SMALL_NUMBER, -GetActorForwardVector());
		const double RayFullDistCm = FMath::Max(FVector::Dist(PivotWorldCm, DesiredWorldCm), 100.0);

		FCollisionQueryParams ChaseQuery(FName(TEXT("ShipChaseCam")), false, this);
		if (Pilot)
		{
			ChaseQuery.AddIgnoredActor(Pilot);
		}
		if (Gunner)
		{
			ChaseQuery.AddIgnoredActor(Gunner);
		}
		TArray<AActor*> AboardForCam;
		GetAttachedActors(AboardForCam);
		ChaseQuery.AddIgnoredActors(AboardForCam);
		const auto Sweep=[&](const FVector& EndCm,FHitResult& Hit)
		{
			return GetWorld() && GetWorld()->SweepSingleByChannel(Hit,PivotWorldCm,EndCm,
				FQuat::Identity,ECC_Camera,FCollisionShape::MakeSphere(38.f),ChaseQuery);
		};
		FHitResult ChaseHit;
		const bool bChaseBlocked = Sweep(DesiredWorldCm,ChaseHit);
		const bool bCanSlide = bFitView && bChaseBlocked && !ChaseHit.bStartPenetrating;
		FVector AllowedWorldCm=ChaseHit.Location;
		if (bCanSlide)
		{
			// At most one deck and one wall. Every candidate must clear a
			// fresh sweep. Accept the nearest contact for irregular corners.
			const auto LocalRay=[&](const FVector& WorldDir)
			{
				const FVector V=ShipXf.InverseTransformVectorNoScale(WorldDir);
				return planet::Vec3d(V.X,V.Y,V.Z);
			};
			planet::Vec3d Aim=LocalRay((DesiredWorldCm-PivotWorldCm)*.01);
			for (int32 Plane=0; Plane<2; ++Plane)
			{
				const auto Stop=LocalRay((AllowedWorldCm-PivotWorldCm)*.01);
				const auto Next=wyvern::view::Slide(Aim,Stop,LocalRay(ChaseHit.Normal));
				if (planet::length(Next-Stop)<.025) { break; }
				const auto WorldPoint=PivotWorldCm+ShipXf.TransformVectorNoScale(FVector(Next.x,Next.y,Next.z)*100.);
				if (!Sweep(WorldPoint,ChaseHit)) { AllowedWorldCm=WorldPoint; break; }
				if (ChaseHit.bStartPenetrating) { break; }
				AllowedWorldCm=ChaseHit.Location;
				Aim=Next;
			}
			CamRayDir=(AllowedWorldCm-PivotWorldCm).GetSafeNormal(UE_SMALL_NUMBER,CamRayDir);
		}

		const double MinHullClearDistCm = FMath::Min(Class().HullHalfM.X * 115.0, RayFullDistCm);
		const double MinFrac = FMath::Clamp(MinHullClearDistCm / RayFullDistCm, 0.25, 1.0);
		double TargetFrac = 1.0;
		double OcclusionInterpSpeed = 3.5;
		if (bChaseBlocked)
		{
			const double HitDistCm = FVector::Dist(PivotWorldCm,AllowedWorldCm);
			TargetFrac = FMath::Clamp(HitDistCm / RayFullDistCm, bCanSlide ? 0. : MinFrac, 1.0);
			LastBlockedChaseFraction = TargetFrac;
			ChaseUnblockHoldSec = 0.25;
			OcclusionInterpSpeed = 10.0;
		}
		else if (ChaseUnblockHoldSec > 0.0)
		{
			ChaseUnblockHoldSec = FMath::Max(0.0, ChaseUnblockHoldSec - CamDt);
			TargetFrac = FMath::Clamp(LastBlockedChaseFraction, MinFrac, 1.0);
			OcclusionInterpSpeed = 5.0;
		}

		if (bSnapImmediate || CamDt <= 0.0 || bCanSlide || (bFitView && TargetFrac<ChaseOcclusionFraction))
		{
			ChaseOcclusionFraction = TargetFrac;
		}
		else
		{
			ChaseOcclusionFraction = FMath::FInterpTo(ChaseOcclusionFraction, TargetFrac, CamDt, OcclusionInterpSpeed);
		}
		if (bFitView)
		{
			ChaseOcclusionFraction=FMath::Max(ChaseOcclusionFraction,FMath::Min(MinFrac,TargetFrac));
		}
		CurrentChaseDistCm = RayFullDistCm * ChaseOcclusionFraction;

		FVector ResolvedWorldCm = PivotWorldCm + CamRayDir * CurrentChaseDistCm;
		if (!bFitView) { ClearPlanet(ResolvedWorldCm); }

		Pos3PLocalCm = ShipXf.InverseTransformPosition(ResolvedWorldCm);
		const FVector LookFwdLocal = (LookTargetLocalCm - Pos3PLocalCm).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
		const FQuat BaseLookQ = FRotationMatrix::MakeFromXZ(LookFwdLocal, FVector::UpVector).ToQuat();
		const FQuat BankQ(LookFwdLocal, FMath::DegreesToRadians(SmoothedChaseRollDeg));
		Rot3PLocal = (BankQ * BaseLookQ).GetNormalized();
	}

	const float SmoothAlpha = FMath::SmoothStep(0.0f, 1.0f, ThirdPersonCameraBlend01);
	const FVector FinalEyeLocalCm = FMath::Lerp(Pos1PLocalCm, Pos3PLocalCm, static_cast<double>(SmoothAlpha));
	const FQuat FinalEyeLocalRot = FQuat::Slerp(Rot1PLocal, Rot3PLocal, static_cast<double>(SmoothAlpha)).GetNormalized();
	Eye->SetRelativeLocationAndRotation(FinalEyeLocalCm, FinalEyeLocalRot.Rotator());
	Eye->SetFieldOfView(static_cast<float>(SmoothedShipFovDeg));
	bShipCameraCached = true;
}

void ASpaceShip::CalcCamera(const float DeltaTime, FMinimalViewInfo& OutResult)
{
	if (!Eye)
	{
		Super::CalcCamera(DeltaTime, OutResult);
		return;
	}
	UpdateShipCamera(DeltaTime, /*bSnapImmediate=*/false);
	Eye->GetCameraView(DeltaTime, OutResult);
}

// --- solid things ---------------------------------------------------------------------------

FVector ASpaceShip::MoveThroughWorld(const FVector& From, const FVector& To, const FQuat& Attitude)
{
	if (From.Equals(To, 0.001))
	{
		return To;
	}
	// The ground is the planet's own business (below); people and things aboard go with the ship.
	FCollisionQueryParams Query(FName(TEXT("ShipHull")), false, this);
	Query.AddIgnoredActor(Planet);
	TArray<AActor*> Aboard;
	GetAttachedActors(Aboard);
	Query.AddIgnoredActors(Aboard);
	// (Its floor is her gear's feet: with the gear up, her belly, that much higher.)
	// The Wyvern's authored envelope includes the deployed ramp, whose lip
	// extends 11.8 cm below the feet. Use the actual contact plane for flight.
	const double Depth = bWyvernRefit ? Class().HullHalfM.Z - Class().HullMiddleM.Z : Class().GearM;
	const double Lift = FMath::Max(Depth - StandM(), 0.0);
	TArray<FBox, TInlineAllocator<6>> Boxes;
	if (const SpaceShipStance::FStance* Stance = SpaceShipStance::Of(Class().Id))
	{
		Boxes = SpaceShipStance::Boxes(*Stance, StandM());
	}
	else
	{
		Boxes.Add(FBox::BuildAABB(Class().HullMiddleM + FVector(0.0, 0.0, Lift * 0.5), Class().HullHalfM - FVector(0.0, 0.0, Lift * 0.5)));
	}
	const FCollisionObjectQueryParams Solid(ECC_WorldStatic);
	// The first thing any of them comes to, or the deepest that one of them is in.
	const auto Sweep = [&](FHitResult& Out, const FVector& Start, const FVector& End)
	{
		bool bAny = false;
		for (const FBox& Box : Boxes)
		{
			FHitResult One;
			const FVector Middle = Attitude.RotateVector(Box.GetCenter() * 100.0);
			if (!GetWorld()->SweepSingleByObjectType(One, Start + Middle, End + Middle, Attitude, Solid, FCollisionShape::MakeBox(Box.GetExtent() * 100.0), Query))
			{
				continue;
			}
			if (!bAny || (One.bStartPenetrating ? !Out.bStartPenetrating || One.PenetrationDepth > Out.PenetrationDepth : !Out.bStartPenetrating && One.Time < Out.Time))
			{
				Out = One;
			}
			bAny = true;
		}
		return bAny;
	};
	FHitResult Hit;
	if (!Sweep(Hit, From, To))
	{
		return To;
	}
	if (Hit.bStartPenetrating)
	{
		// Already in something (set down a little too deep, or something moved): out the short way.
		VelocityCm -= Hit.Normal * FMath::Min(FVector::DotProduct(VelocityCm, Hit.Normal), 0.0);
		// The box round a wide ship also holds the open air under her wings: standing on a pad beside a low thing, a Kestrel
		// was lifted a man's height off her feet. Deep in something, a landed ship stays where she stands (and may lift off),
		// and one in flight is eased out rather than thrown.
		static const bool bPriorParkPush = FParse::Param(FCommandLine::Get(), TEXT("PriorParkPush"));
		constexpr double DeepCm = 15.0;
		if (!bPriorParkPush && Hit.PenetrationDepth > DeepCm)
		{
			static TSet<FName> Told;
			const UPrimitiveComponent* Against = Hit.GetComponent();
			const FName Name = Against ? Against->GetFName() : NAME_None;
			bool bKnown = false;
			Told.Add(Name, &bKnown);
			if (!bKnown)
			{
				UE_LOG(LogTemp, Display, TEXT("[ship] %s stands %.0f cm deep in %s of %s (landed %d)"), *Class().Name, Hit.PenetrationDepth,
					*Name.ToString(), *GetNameSafe(Hit.GetActor()), bWasLanded ? 1 : 0);
			}
			if (bWasLanded)
			{
				const FVector Up = Attitude.GetUpVector();
				return From + Up * FMath::Max(FVector::DotProduct(To - From, Up), 0.0);
			}
			return From + Hit.Normal * FMath::Min(Hit.PenetrationDepth + 0.5, FMath::Max(DeepCm, 600.0 * GetWorld()->GetDeltaSeconds()));
		}
		return From + Hit.Normal * (Hit.PenetrationDepth + 0.5);
	}
	// Up to it, then along it with whatever of the move is left.
	const FVector Stop = From + (To - From) * Hit.Time + Hit.Normal * 0.3;
	FVector Rest = (To - From) * (1.f - Hit.Time);
	Rest -= Hit.Normal * FVector::DotProduct(Rest, Hit.Normal);
	VelocityCm -= Hit.Normal * FMath::Min(FVector::DotProduct(VelocityCm, Hit.Normal), 0.0);
	FHitResult Second;
	if (Rest.SizeSquared() > 0.01 && Sweep(Second, Stop, Stop + Rest))
	{
		VelocityCm -= Second.Normal * FMath::Min(FVector::DotProduct(VelocityCm, Second.Normal), 0.0);
		return Second.bStartPenetrating ? Stop : Stop + Rest * Second.Time;
	}
	return Stop + Rest;
}

int32 ASpaceShip::HangingFeet(const FVector& At, const FQuat& Attitude) const
{
	const SpaceShipStance::FStance* Stance = SpaceShipStance::Of(Class().Id);
	if (!Stance) { return 0; }
	FCollisionQueryParams Query(FName(TEXT("ShipFeet")), false, this);
	Query.AddIgnoredActor(Planet);
	TArray<AActor*> Aboard;
	GetAttachedActors(Aboard);
	Query.AddIgnoredActors(Aboard);
	constexpr double LooseCm = 45.0;      // (more than her legs give)
	const FVector Down = -Attitude.GetUpVector();
	int32 Hanging = 0;
	for (const FVector& Foot : Stance->Feet)
	{
		const FVector Sole = At + Attitude.RotateVector(FVector(Foot.X, Foot.Y, -StandM()) * 100.0);
		FHitResult Hit;
		if (GetWorld()->LineTraceSingleByObjectType(Hit, Sole - Down * 20.0, Sole + Down * LooseCm, FCollisionObjectQueryParams(ECC_WorldStatic), Query)) { continue; }
		const planet::Vec3d On = Planet ? Planet->ToPlanetM(Sole) : planet::Vec3d{};
		if (Planet && planet::length(On) - Planet->Terrain().radiusM() - spaceflight::SurfaceHeightM(*Planet, planet::normalized(On)) < LooseCm * 0.01) { continue; }
		++Hanging;
	}
	return Hanging;
}

bool ASpaceShip::SurfaceBelow(const FVector& At, const FQuat& Attitude, const double ReachCm, double& OutBelowCm, FVector& OutNormal) const
{
	FCollisionQueryParams Query(FName(TEXT("ShipGear")), false, this);
	Query.AddIgnoredActor(Planet);
	TArray<AActor*> Aboard;
	GetAttachedActors(Aboard);
	Query.AddIgnoredActors(Aboard);
	// Straight down from under the cabin floor, along the ship's own down.
	const FVector Down = -Attitude.GetUpVector();
	const FVector Start = At + Down * (StandM() * 100.0 - 20.0);
	FHitResult Hit;
	if (const SpaceShipStance::FStance* Stance = IsGearDown() ? SpaceShipStance::Of(Class().Id) : nullptr)
	{
		// On her wheels it is what lies under the feet that counts, the highest of it first, and not what stands between them.
		bool bAny = false;
		for (const FVector& Foot : Stance->Feet)
		{
			const FVector Over = Start + Attitude.RotateVector(FVector(Foot.X, Foot.Y, 0.0) * 100.0);
			if (GetWorld()->LineTraceSingleByObjectType(Hit, Over, Over + Down * (ReachCm + 20.0), FCollisionObjectQueryParams(ECC_WorldStatic), Query) && (!bAny || Hit.Distance - 20.0 < OutBelowCm))
			{
				bAny = true;
				OutBelowCm = Hit.Distance - 20.0;
				OutNormal = Hit.ImpactNormal;
			}
		}
		return bAny && FVector::DotProduct(OutNormal, -Down) > 0.7;
	}
	if (!GetWorld()->LineTraceSingleByObjectType(Hit, Start, Start + Down * (ReachCm + 20.0), FCollisionObjectQueryParams(ECC_WorldStatic), Query))
	{
		return false;
	}
	OutBelowCm = Hit.Distance - 20.0;
	OutNormal = Hit.ImpactNormal;
	return FVector::DotProduct(OutNormal, -Down) > 0.7;
}

void ASpaceShip::SetPadTaken(const FVector& CentreCm, const bool bTaken)
{
	if (HoldsPad(CentreCm))
	{
		AutoLandPad.bTaken = bTaken;
	}
	for (FPad& Pad : Pads)
	{
		if (FVector::Dist(Pad.CentreCm, CentreCm) < 100.0)
		{
			Pad.bTaken = bTaken;
		}
	}
}

const ASpaceShip::FPad* ASpaceShip::PadInReach() const
{
	const FPad* Best = nullptr;
	double BestCm = PadReachCm;
	for (const FPad& Pad : Pads)
	{
		const double Far = FVector::Dist(Pad.CentreCm, GetActorLocation());
		// (Not one another ship has, unless this ship is stood on it already.)
		if (Pad.bTaken && Far > Pad.SizeM * 50.0)
		{
			continue;
		}
		if (Far < BestCm)
		{
			BestCm = Far;
			Best = &Pad;
		}
	}
	return Best;
}

// --- reactor power & Track S-FULL ship controls --------------------------------------------

void ASpaceShip::SetPowerPlantOnline(const bool bOnline)
{
	if (bPowerPlantOnline == bOnline)
	{
		return;
	}
	bPowerPlantOnline = bOnline;
	Systems.SetBayGroupOnline(ESpaceBay::PowerPlant, bOnline);
	if (!bOnline)
	{
		PowerBootAlpha = 0.0;
		bEnginesOnline = false;
		EngineSpoolAlpha = 0.0;
		Systems.SetBayGroupOnline(ESpaceBay::Engine, false);
		bCruise = false;
		bAutoLand = false;
		ThrustNow = 0.0;
		SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::PowerShutdown, GetActorLocation(), 0.85f);
		Say(TEXT("POWER PLANT OFFLINE"));
	}
	else
	{
		PowerBootAlpha = 0.0;
		SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::PowerBootChime, GetActorLocation(), 0.85f);
		Say(TEXT("POWER PLANT BOOTING"));
	}
	ShowOutsideLights();
	ApplyCabinLightState();
	RefreshCockpitMfdTelemetry();
}

void ASpaceShip::SetEnginesOnline(const bool bOnline)
{
	if (bOnline && !bPowerPlantOnline)
	{
		Say(TEXT("ENGINES REQUIRE MAIN POWER"));
		return;
	}
	if (bEnginesOnline == bOnline)
	{
		return;
	}
	bEnginesOnline = bOnline;
	Systems.SetBayGroupOnline(ESpaceBay::Engine, bOnline);
	if (!bOnline)
	{
		EngineSpoolAlpha = 0.0;
		bCruise = false;
		bAutoLand = false;
		ThrustNow = 0.0;
		SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::PowerShutdown, GetActorLocation(), 0.72f, 0.88f);
		Say(TEXT("ENGINES OFFLINE"));
	}
	else
	{
		EngineSpoolAlpha = 0.0;
		SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::PowerBootChime, GetActorLocation(), 0.72f, 0.92f);
		Say(TEXT("ENGINES SPOOLING"));
	}
}

void ASpaceShip::SetShieldsOnline(const bool bOnline)
{
	bShieldsOnline = bOnline;
	Systems.SetBayGroupOnline(ESpaceBay::Shield, bOnline);
	if (!bOnline)
	{
		for (int32 i = 0; i < 4; ++i)
		{
			ShieldFace[i] = 0.0;
		}
		ShieldLevel = 0.0;
	}
}

void ASpaceShip::SetWeaponsOnline(const bool bOnline)
{
	bWeaponsOnline = bOnline;
	Systems.SetBayGroupOnline(ESpaceBay::Capacitor, bOnline);
	Systems.SetBayGroupOnline(ESpaceBay::Turret, bOnline);
}

void ASpaceShip::SetDoorsLocked(const bool bLocked)
{
	if (bLocked && NavigatorInTransit())
	{
		Say(TEXT("WAIT FOR THE NAVIGATOR TO CLEAR THE AISLE"));
		return;
	}
	bDoorsLocked = bLocked;
	SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::ElevatorLatch, GetActorLocation(), 0.65f, bLocked ? 0.85f : 1.15f);
	Say(bLocked ? TEXT("EXTERIOR DOORS LOCKED") : TEXT("EXTERIOR DOORS UNLOCKED"));
}

void ASpaceShip::SetPowerTriangle(const int32 EngPips, const int32 WepPips, const int32 ShdPips)
{
	int32 P[3] = {
		FMath::Clamp(EngPips, 0, 4),
		FMath::Clamp(WepPips, 0, 4),
		FMath::Clamp(ShdPips, 0, 4),
	};
	int32 Sum = P[0] + P[1] + P[2];
	while (Sum > 6)
	{
		int32 MaxIdx = 0;
		for (int32 i = 1; i < 3; ++i)
		{
			if (P[i] > P[MaxIdx])
			{
				MaxIdx = i;
			}
		}
		--P[MaxIdx];
		--Sum;
	}
	while (Sum < 6)
	{
		int32 MinIdx = 0;
		for (int32 i = 1; i < 3; ++i)
		{
			if (P[i] < P[MinIdx])
			{
				MinIdx = i;
			}
		}
		++P[MinIdx];
		++Sum;
	}
	Power[Engines] = P[0];
	Power[Weapons] = P[1];
	Power[Shields] = P[2];
}

void ASpaceShip::BoostShieldFace(const int32 FaceIndex)
{
	if (FaceIndex < 0 || FaceIndex >= 4)
	{
		const double Mean = FMath::Clamp(0.25 * (ShieldFace[0] + ShieldFace[1] + ShieldFace[2] + ShieldFace[3]), 0.0, 1.0);
		for (int32 i = 0; i < 4; ++i)
		{
			ShieldFace[i] = Mean;
		}
		ShieldLevel = Mean;
		return;
	}
	double Pulled = 0.0;
	for (int32 i = 0; i < 4; ++i)
	{
		if (i == FaceIndex)
		{
			continue;
		}
		const double Take = FMath::Min(ShieldFace[i], 0.05);
		ShieldFace[i] -= Take;
		Pulled += Take;
	}
	ShieldFace[FaceIndex] = FMath::Clamp(ShieldFace[FaceIndex] + Pulled, 0.0, 1.6);
	ShieldLevel = FMath::Clamp(0.25 * (ShieldFace[0] + ShieldFace[1] + ShieldFace[2] + ShieldFace[3]), 0.0, 1.0);
}

float ASpaceShip::ShieldFaceLevel(const int32 FaceIndex) const
{
	return (FaceIndex >= 0 && FaceIndex < 4) ? static_cast<float>(ShieldFace[FaceIndex]) : 0.f;
}

void ASpaceShip::TriggerEmergencyHeatVent()
{
	HeatVentClock = 2.5;
	ShipCoreHeat = FMath::Max(0.0, ShipCoreHeat - 0.35);
	GunHeat = FMath::Max(0.0, GunHeat - 0.35);
	Systems.VentHeat(0.45f);
	SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::ShipHydraulicActuate, GetActorLocation(), 0.85f, 1.25f);
	Say(TEXT("EMERGENCY HEAT VENT ACTIVE"));
}

ASpaceShip::FMfdTelemetry ASpaceShip::BuildMfdTelemetry() const
{
	FMfdTelemetry Out;
	Out.bPowerPlantOnline = bPowerPlantOnline;
	Out.bEnginesOnline = bEnginesOnline;
	Out.bShieldsOnline = bShieldsOnline;
	Out.bWeaponsOnline = bWeaponsOnline;
	Out.bGearDown = IsGearDown();
	Out.bRampOpen = !IsRampShut();
	Out.bDoorsLocked = bDoorsLocked;
	Out.CabinLightMode = bPowerPlantOnline ? CabinLights : 0;
	Out.bNavLightsOn = bPowerPlantOnline && bNavLightsWant;
	Out.bGearFloodsOn = bLampsShown;
	Out.bForwardBeamOn = bForwardBeamShown;
	Out.PowerPips[0] = Power[Engines];
	Out.PowerPips[1] = Power[Weapons];
	Out.PowerPips[2] = Power[Shields];
	for (int32 i = 0; i < 4; ++i)
	{
		Out.ShieldFaces[i] = static_cast<float>(ShieldFace[i]);
	}
	Out.CoreHeat01 = static_cast<float>(FMath::Clamp(ShipCoreHeat, 0.0, 1.0));
	Out.GunHeat01 = static_cast<float>(FMath::Clamp(GunHeat, 0.0, 1.0));
	Out.JumpFuel01 = static_cast<float>(FMath::Clamp(Fuel, 0.0, 1.0));
	Out.JumpCharge01 = static_cast<float>(FMath::Clamp(DriveReady, 0.0, 1.0));
	Out.SpeedMps = static_cast<float>(SpeedMps());
	Out.AltitudeM = Planet ? static_cast<float>(AltitudeM()) : 0.f;
	return Out;
}

void ASpaceShip::TickPower(const FCommands& Commands, const float DeltaSeconds)
{
	PowerBootAlpha = bPowerPlantOnline
		? FMath::FInterpConstantTo(PowerBootAlpha, 1.0, static_cast<double>(DeltaSeconds), 1.0 / 1.8)
		: 0.0;
	EngineSpoolAlpha = (bPowerPlantOnline && bEnginesOnline)
		? FMath::FInterpConstantTo(EngineSpoolAlpha, 1.0, static_cast<double>(DeltaSeconds), 1.0 / 1.5)
		: 0.0;
	HeatVentClock = FMath::Max(0.0, HeatVentClock - static_cast<double>(DeltaSeconds));

	if (Commands.Power == 4)
	{
		Power[Engines] = Power[Weapons] = Power[Shields] = 2;
	}
	else if (Commands.Power >= 1 && Commands.Power <= 3 && Power[Commands.Power - 1] < 4)
	{
		// One more share to the system asked for, taken from whichever other has most.
		const int32 To = Commands.Power - 1;
		const int32 A = (To + 1) % 3;
		const int32 B = (To + 2) % 3;
		const int32 From = Power[A] >= Power[B] ? A : B;
		if (Power[From] > 0)
		{
			--Power[From];
			++Power[To];
		}
	}
	const double CoolerFactor = 0.25 + 0.75 * FMath::Min(Systems.Rating(ESpaceBay::Cooler), 1.5);
	const double VentBoost = HeatVentClock > 0.0 ? 4.0 : 1.0;
	if (bPowerPlantOnline && bWeaponsOnline)
	{
		Charge = FMath::Min(1.0, Charge + DeltaSeconds * (0.03 + 0.06 * Power[Weapons]) * FMath::Min(Systems.Rating(ESpaceBay::Capacitor), 1.5));
	}
	GunHeat = FMath::Max(0.0, GunHeat - DeltaSeconds * 0.22 * CoolerFactor * VentBoost);

	// Unified thermal load from propulsion, weapons, jump spooling, and peak machinery heat.
	const double HeatMake = bPowerPlantOnline
		? (0.015 * ThrustNow + 0.095 * Flight.Boost + (bFiredLately ? 0.045 : 0.0) + (Jump == EJump::Spooling ? 0.05 : 0.0))
		: 0.0;
	const double HeatCool = (0.08 + 0.16 * CoolerFactor) * VentBoost * Induction.Recovery();
	ShipCoreHeat = FMath::Clamp(ShipCoreHeat + DeltaSeconds * (HeatMake - HeatCool * ShipCoreHeat), 0.0, 1.0);
	ShipCoreHeat = FMath::Max(ShipCoreHeat, static_cast<double>(Systems.MaxCoreHeat()));

	// Shields come back once the ship has been left alone a few seconds; an engineer brings
	// them back faster, and mends the hull a little at a time between fights.
	if (bPowerPlantOnline && bShieldsOnline && HitClock > 4.0)
	{
		const double Regen = DeltaSeconds * (0.01 + 0.025 * Power[Shields]) * (1.0 + 0.4 * EngineerSkill) * FMath::Min(Systems.Rating(ESpaceBay::Shield), 1.5);
		double FaceSum = 0.0;
		for (int32 i = 0; i < 4; ++i)
		{
			if (ShieldFace[i] < 1.0)
			{
				ShieldFace[i] = FMath::Min(1.0, ShieldFace[i] + Regen);
			}
			FaceSum += ShieldFace[i];
		}
		ShieldLevel = FMath::Clamp(0.25 * FaceSum, 0.0, 1.0);
	}
	else if (!bPowerPlantOnline || !bShieldsOnline)
	{
		const double Drain = DeltaSeconds * 0.35;
		double FaceSum = 0.0;
		for (int32 i = 0; i < 4; ++i)
		{
			ShieldFace[i] = FMath::Max(0.0, ShieldFace[i] - Drain);
			FaceSum += ShieldFace[i];
		}
		ShieldLevel = FMath::Clamp(0.25 * FaceSum, 0.0, 1.0);
	}
}

// --- navigation and the map ------------------------------------------------------------------

void ASpaceShip::SetDestination(const int32 Place)
{
	if (System && Place >= 0 && Place < System->Num() && System->Place(Place).bExists)
	{
		Target = Place;
	}
	else if (Place < 0)
	{
		Target = -1;
	}
}

void ASpaceShip::SetMarkAt(const planet::Vec3d& GroundDir)
{
	if (System && Planet)
	{
		const planet::Vec3d Up = planet::normalized(GroundDir);
		// (A mark is a place on the home world's ground, wherever the ship is.)
		const ASpaceGameMode* Realm = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
		const APlanetActor* Home = Realm && Realm->World() ? Realm->World() : Planet.Get();
		System->SetMark(Up, spaceflight::SurfaceHeightM(*Home, Up));
		Target = FSpaceSystem::Mark;
	}
}

FString ASpaceShip::DestinationName() const
{
	return System && Target >= 0 ? System->Place(Target).Name : FString();
}

FVector ASpaceShip::DestinationCm() const
{
	return System && Target >= 0 ? PlanetUnreal::Position(System->Place(Target).CentreM) : GetActorLocation();
}

double ASpaceShip::DestinationDistanceM() const
{
	if (!System || Target < 0)
	{
		return 0.0;
	}
	const FSpacePlace& Place = System->Place(Target);
	return FMath::Max(planet::length(Place.CentreM - PlanetUnreal::ToPlanetPosition(GetActorLocation())) - (Place.IsBody() ? Place.RadiusM : 0.0), 0.0);
}

double ASpaceShip::DestinationEtaSeconds() const
{
	if (!System || Target < 0)
	{
		return -1.0;
	}
	const double Closing = FVector::DotProduct(VelocityCm, (DestinationCm() - GetActorLocation()).GetSafeNormal()) * 0.01;
	return Closing > 1.0 ? DestinationDistanceM() / Closing : -1.0;
}

FVector2D ASpaceShip::PlaceOnMap() const
{
	return FSpaceSystem::DegreesAt(planet::normalized(PlanetUnreal::ToPlanetPosition(GetActorLocation())));
}

FString ASpaceShip::CruiseBlocked() const
{
	return !bPowerPlantOnline ? FString(TEXT("POWER PLANT OFFLINE"))
		: !bEnginesOnline ? FString(TEXT("ENGINES OFFLINE"))
		: bLanded ? FString(TEXT("LANDED"))
		: Jump != EJump::None ? FString(TEXT("JUMP UNDER WAY"))
		: HasRampDoor() && !IsRampShut() ? FString(TEXT("RAMP OPEN"))
		: HasMovingGear() && !IsGearUp() ? FString(TEXT("GEAR DOWN"))
		: HostileCm < 400000.0 ? FString(TEXT("HOSTILES TOO CLOSE"))
		: DriveRoom < CruiseFloorM ? FString(TEXT("MORE ROOM NEEDED"))
		: FString();
}

void ASpaceShip::ShowMap(const int32 Which)
{
	FCommands Open;
	Open.bMap = !bMapOpen;
	TickMap(Open);
	FCommands Turn;
	Turn.MapView = Which+1;
	TickMap(Turn);
	if (!System || Which > 2) { return; }
	Hover = Which == 0 ? FSpaceSystem::Giant : Which == 1 ? FSpaceSystem::Station : FSpaceSystem::Meridian;
	Cursor = SpaceInstruments::MapPoint(*System, View, System->Place(Hover).CentreM);
	SetDestination(Which == 0 ? FSpaceSystem::Pelagos : Which == 1 ? FSpaceSystem::Moon : FSpaceSystem::Camp);
}

void ASpaceShip::TickMap(const FCommands& Commands)
{
	const planet::Vec3d Here = PlanetUnreal::ToPlanetPosition(GetActorLocation());
	if (Commands.bMap && Pilot && Jump == EJump::None && System)
	{
		bMapOpen = !bMapOpen;
		if (bMapOpen)
		{
			Hover = -1;
			Cursor = SpaceInstruments::MapPoint(*System, View, Here);
		}
	}
	if (!bMapOpen || !System)
	{
		return;
	}
	if (Commands.MapView != 0)
	{
		View = Commands.MapView == 5 ? static_cast<EMapView>((static_cast<int32>(View) + 1) % 4) : static_cast<EMapView>(Commands.MapView - 1);
		Hover = -1;
		HoverStar = -1;
		Cursor = View == EMapView::Galaxy ? FVector2D::ZeroVector : SpaceInstruments::MapPoint(*System, View, Here);
	}
	if (View == EMapView::Galaxy)
	{
		// The galaxy: the cursor among the stars (the list steps through them), and a pick is where to go.
		const int32 Stars = Chart.Stars.Num();
		if (Commands.MapStep != 0 && Stars > 0)
		{
			HoverStar = (FMath::Max(HoverStar, 0) + Commands.MapStep + Stars) % Stars;
			Cursor = SpaceInstruments::GalaxyPoint(Chart, HoverStar);
		}
		else if (!Commands.MapMove.IsNearlyZero(1.0e-6))
		{
			Cursor.X = FMath::Clamp(Cursor.X + Commands.MapMove.X, -2.0, 2.0);
			Cursor.Y = FMath::Clamp(Cursor.Y + Commands.MapMove.Y, -0.98, 0.98);
			HoverStar = -1;
			double Nearest = 0.12;
			for (int32 Index = 0; Index < Stars; ++Index)
			{
				const double Far = FVector2D::Distance(SpaceInstruments::GalaxyPoint(Chart, Index), Cursor);
				if (Far < Nearest)
				{
					Nearest = Far;
					HoverStar = Index;
				}
			}
		}
		if (Commands.bMapPick && HoverStar >= 0 && OnStarPicked)
		{
			OnStarPicked(HoverStar);
		}
		return;
	}
	if (Commands.MapStep != 0)
	{
		// The place before or after in the list, shown in whichever view shows it.
		int32 Next = Hover;
		do
		{
			Next = (Next + Commands.MapStep + System->Num() * 2 + (Next < 0 && Commands.MapStep < 0 ? 1 : 0)) % System->Num();
		} while (!System->Place(Next).bExists);
		Hover = Next;
		if (!SpaceInstruments::MapShows(*System, View, Hover))
		{
			View = SpaceInstruments::MapViewFor(*System, Hover);
		}
		Cursor = SpaceInstruments::MapPoint(*System, View, System->Place(Hover).CentreM);
	}
	else if (!Commands.MapMove.IsNearlyZero(1.0e-6))
	{
		Cursor.X += Commands.MapMove.X;
		Cursor.Y = FMath::Clamp(Cursor.Y + Commands.MapMove.Y, -0.98, 0.98);
		// The surface goes round; the other views have edges.
		Cursor.X = View == EMapView::Surface ? FMath::Fmod(Cursor.X + 6.0, 4.0) - 2.0 : FMath::Clamp(Cursor.X, -2.0, 2.0);
		Hover = -1;
		double Nearest = 0.09;
		for (int32 Index = 0; Index < System->Num(); ++Index)
		{
			if (SpaceInstruments::MapShows(*System, View, Index))
			{
				const double Far = FVector2D::Distance(SpaceInstruments::MapPoint(*System, View, System->Place(Index).CentreM), Cursor);
				if (Far < Nearest)
				{
					Nearest = Far;
					Hover = Index;
				}
			}
		}
	}
	if (Commands.bMapPick)
	{
		if (Hover >= 0)
		{
			SetDestination(Hover);
		}
		else if (View == EMapView::Surface)
		{
			SetMarkAt(FSpaceSystem::DirectionAt(Cursor * 90.0));
		}
	}
}

// --- hyperspace ----------------------------------------------------------------------------

double ASpaceShip::JumpDistanceM() const
{
	if (!System || Target < 0)
	{
		return 0.0;
	}
	if (Jump != EJump::None)
	{
		return planet::length(ArriveM - PlanetUnreal::ToPlanetPosition(GetActorLocation()));
	}
	const planet::Vec3d Here = PlanetUnreal::ToPlanetPosition(GetActorLocation());
	planet::Vec3d Out, Face, Top;
	System->Arrival(Target, Here, Out, Face, Top);
	return planet::length(Out - Here);
}

bool ASpaceShip::IsAtGate() const
{
	if (!System || Target < 0 || Target >= System->Num() || System->Place(Target).Kind != FSpacePlace::EKind::Gate)
	{
		return false;
	}
	return planet::length(System->Place(Target).CentreM - PlanetUnreal::ToPlanetPosition(GetActorLocation())) < 300000.0;
}

double ASpaceShip::JumpCost() const
{
	// A little for any jump, and more for the long ones, by the tens of the distance; a lane to another star, a fifth of a tank.
	// (A long-range tank halves it, and a navigator plots a tighter jump.)
	return (IsAtGate() ? 0.2 : FMath::Clamp(0.03 + 0.035 * FMath::LogX(10.0, FMath::Max(JumpDistanceM(), 1.0e5) / 1.0e5), 0.03, 0.4)) / FMath::Max(Systems.Rating(ESpaceBay::FuelTank) > 0.0 ? FMath::Square(SpaceItems::Type(Systems.Bays()[Systems.BayOf(ESpaceBay::FuelTank)].Item).Power) : 1.0, 0.5)
		* (1.0 - 0.1 * NavigatorSkill);
}

double ASpaceShip::JumpProgress() const
{
	const double Length = Jump == EJump::Spooling ? SpoolSeconds : Jump == EJump::Tunnel ? TunnelSeconds : ArriveSeconds;
	return Jump == EJump::None ? 0.0 : FMath::Clamp(JumpClock / Length, 0.0, 1.0);
}

FString ASpaceShip::JumpBlocked() const
{
	if (!bPowerPlantOnline)
	{
		return TEXT("POWER PLANT OFFLINE");
	}
	if (!bEnginesOnline)
	{
		return TEXT("ENGINES OFFLINE");
	}
	if (Jump != EJump::None)
	{
		return TEXT("JUMP UNDER WAY");
	}
	if (!System || Target < 0)
	{
		return TEXT("NO DESTINATION");
	}
	if (bLanded)
	{
		return TEXT("LANDED");
	}
	if (HasRampDoor() && !IsRampShut())
	{
		return TEXT("RAMP OPEN");
	}
	if (HasMovingGear() && !IsGearUp())
	{
		return TEXT("GEAR DOWN");
	}
	if (DriveRoom < JumpFloorM)
	{
		return TEXT("MORE ROOM NEEDED");
	}
	if (HostileCm < 400000.0)
	{
		return TEXT("HOSTILES TOO CLOSE");
	}
	if (Systems.Rating(ESpaceBay::JumpDrive) <= 0.0)
	{
		return TEXT("JUMP DRIVE OUT OF ACTION");
	}
	if (DriveReady < 1.0)
	{
		return TEXT("DRIVE CHARGING");
	}
	if (JumpDistanceM() < 100000.0 && !IsAtGate())
	{
		return TEXT("TOO NEAR TO JUMP"); // (at a gate, a jump goes down the lane)
	}
	if (Fuel < JumpCost())
	{
		return TEXT("NOT ENOUGH FUEL");
	}
	return FString();
}

double ASpaceShip::WarpAmount() const
{
	const double P = JumpProgress();
	// (In cruise the stars are drawn out a little, the more the faster.)
	const double Cruise = bCruise ? 0.05 + 0.13 * FMath::Clamp(FMath::LogX(10.0, FMath::Max(SpeedMps(), 1000.0) / 1000.0) / 3.5, 0.0, 1.0) : 0.0;
	return FMath::Max(Cruise, Jump == EJump::Spooling ? 0.22 * P * P : Jump == EJump::Tunnel ? FMath::Lerp(0.22, 1.0, FMath::SmoothStep(0.0, 0.25, P))
		: Jump == EJump::Arriving ? 0.8 * FMath::Square(1.0 - P) : 0.0);
}

double ASpaceShip::Flash() const
{
	// Entering the tunnel, and the instant of the move in the middle of it.
	if (Jump == EJump::Tunnel)
	{
		const double P = JumpProgress();
		return FMath::Max(FMath::Max(1.0 - P * 9.0, 1.0 - FMath::Abs(P - 0.5) * 9.0), 0.0);
	}
	return 0.0;
}

bool ASpaceShip::TickJump(const FCommands& Commands, const float DeltaSeconds, FQuat& Attitude)
{
	if (Jump == EJump::None)
	{
		if (!Pilot || !Commands.bJump)
		{
			return false;
		}
		const FString Blocked = JumpBlocked();
		if (!Blocked.IsEmpty())
		{
			Say(TEXT("NO JUMP: ") + Blocked);
			return false;
		}
		System->Arrival(Target, PlanetUnreal::ToPlanetPosition(GetActorLocation()), ArriveM, FaceM, TopDir);
		// At a gate: down the lane (the far side is worked out behind the white-out). Meanwhile the nose goes through the gate.
		bLaneJump = IsAtGate() && OnLaneJump;
		if (bLaneJump)
		{
			const planet::Vec3d Here = PlanetUnreal::ToPlanetPosition(GetActorLocation());
			const planet::Vec3d Gate = System->Place(Target).CentreM;
			ArriveM = Gate + planet::normalized(Gate - Here) * 1.0e6;
			FaceM = ArriveM + planet::normalized(Gate - Here) * 1.0e6;
			Say(FString::Printf(TEXT("LANE JUMP: %s"), *System->Place(Target).Name));
		}
		Jump = EJump::Spooling;
		JumpClock = 0.0;
		bJumped = false;
		bMapOpen = false;
		bCruise = false;
		bAutoLand = false;
	}
	JumpClock += DeltaSeconds;
	const FVector ArriveCm = PlanetUnreal::Position(ArriveM);
	const FVector FaceCm = PlanetUnreal::Position(FaceM);
	TurnRate = FVector::ZeroVector;
	if (Jump == EJump::Spooling)
	{
		// The nose comes round to the way out while the drive spools up.
		const FVector Want = (ArriveCm - GetActorLocation()).GetSafeNormal();
		const FQuat Aim = FRotationMatrix::MakeFromXZ(Want, Attitude.GetUpVector()).ToQuat();
		Attitude = FQuat::Slerp(Attitude, Aim, FMath::Min(1.0, 2.4 * static_cast<double>(DeltaSeconds))).GetNormalized();
		const double Run = FMath::Clamp(25.0 + Clearance * 0.35, 25.0, 4000.0) * 300.0;
		VelocityCm += (Attitude.GetForwardVector() * Run - VelocityCm) * FMath::Min(1.0, 1.2 * static_cast<double>(DeltaSeconds));
		if (JumpClock >= SpoolSeconds)
		{
			Jump = EJump::Tunnel;
			JumpClock = 0.0;
		}
	}
	else if (Jump == EJump::Tunnel)
	{
		if (!bJumped && JumpClock >= TunnelSeconds * 0.5)
		{
			// The move itself, behind the white-out: the ship is simply somewhere else, nose to
			// what it came for.
			bJumped = true;
			Fuel = FMath::Max(0.0, Fuel - JumpCost());
			DriveReady = 0.0;
			if (bLaneJump)
			{
				// Down the lane: the game puts her in the other star's system, and says where she comes out.
				bLaneJump = false;
				planet::Vec3d OutM = ArriveM;
				planet::Vec3d LookM = FaceM;
				if (OnLaneJump(Target, OutM, LookM))
				{
					ArriveM = OutM;
					FaceM = LookM;
					TopDir = System->PlaneZ();
				}
			}
			const FVector Ahead = (PlanetUnreal::Position(FaceM) - PlanetUnreal::Position(ArriveM)).GetSafeNormal();
			FVector Top = PlanetUnreal::Direction(TopDir);
			if (FMath::Abs(FVector::DotProduct(Top, Ahead)) > 0.97)
			{
				Top = FMath::Abs(Ahead.Z) < 0.9 ? FVector::UpVector : FVector::RightVector;
			}
			Attitude = FRotationMatrix::MakeFromXZ(Ahead, Top).ToQuat();
			SetActorLocation(PlanetUnreal::Position(ArriveM));
			// It comes out moving, but no faster than suits the room it finds there.
			const ASpaceGameMode* Realm = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
			const APlanetActor* Home = Realm && Realm->World() ? Realm->World() : Planet.Get();
			const double Room = FMath::Min(planet::length(ArriveM) - Home->Terrain().radiusM(), System->ClearanceM(ArriveM));
			VelocityCm = Ahead * FMath::Clamp(Room * 10.0, 3000.0, 60000.0);
		}
		if (JumpClock >= TunnelSeconds)
		{
			Jump = EJump::Arriving;
			JumpClock = 0.0;
		}
	}
	else if (JumpClock >= ArriveSeconds)
	{
		Jump = EJump::None;
		JumpClock = 0.0;
	}
	return Jump != EJump::None;
}

// --- the dash displays -----------------------------------------------------------------------

void ASpaceShip::BuildDisplays()
{
	if (!Displays.IsEmpty())
	{
		return;
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(DisplaySlots); ++Index)
	{
		UTextureRenderTarget2D* Picture = UKismetRenderingLibrary::CreateRenderTarget2D(this, 1024, 640, RTF_RGBA8, FLinearColor::Black, false);
		Displays.Add(Picture);
		// The model has a surface of its own for each display; its material shows the picture.
		const int32 Slot = Hull->GetMaterialIndex(FName(DisplaySlots[Index]));
		if (Slot != INDEX_NONE && Picture)
		{
			if (UMaterialInstanceDynamic* Look = Hull->CreateDynamicMaterialInstance(Slot))
			{
				Look->SetTextureParameterValue(TEXT("Picture"), Picture);
			}
		}
	}
}

namespace
{
	FSpaceMfdTelemetry MakeLiveShipMfdTelemetry(const ASpaceShip& InShip)
	{
		FSpaceMfdTelemetry OutTel;
		InShip.FillMfdTelemetry(OutTel);
		const FSpaceShipClass& ShipClass = InShip.Class();
		OutTel.ShipName = ShipClass.Name.IsEmpty() ? TEXT("SPACECRAFT") : ShipClass.Name.ToUpper();
		// (Her name as people say it, and who built her: not the number of a model in our files.)
		FString Said = ShipClass.Name;
		if (!Said.RemoveFromEnd(TEXT(" V7"))) { Said.RemoveFromEnd(TEXT(" V6")); }
		OutTel.HullRegistry = Said.IsEmpty() ? OutTel.ShipName : ShipClass.Maker.IsEmpty() ? Said : FString::Printf(TEXT("%s  %s"), *Said, *ShipClass.Maker);
		OutTel.bCoupledFlight = !InShip.IsDecoupled();
		OutTel.Landing = InShip.LandingSurvey();
		OutTel.bFineHover = InShip.Handling().Precision && !InShip.IsLanded();
		OutTel.TouchdownSec = -1.;
		if (OutTel.bFineHover)
		{
			const auto Prediction = InShip.HoverCue();
			OutTel.HoverOffsetM = {Prediction.OffsetM.x,Prediction.OffsetM.y};
			if (Prediction.Touchdown) { OutTel.TouchdownSec = Prediction.Seconds; }
		}
		const auto& Profile = InShip.GroundProfile();
		if (Profile.Live)
		{
			OutTel.TerrainProfileM.Reserve(static_cast<int32>(Profile.Values.size()));
			for (const auto& Sample : Profile.Values) { OutTel.TerrainProfileM.Emplace(Sample.ShipM,Sample.SurfaceM); }
			OutTel.TerrainMarginM = static_cast<float>(Profile.MinimumM);
			OutTel.TerrainWarningSec = Profile.UntilSec < spaceflight::profile::Inactive
				? static_cast<float>(Profile.UntilSec) : -1.f;
			OutTel.bTerrainCritical = Profile.Warning == spaceflight::profile::Alert::PullUp;
		}
		if (const FSpaceWyvernGlass* Glass = InShip.GlassEquipment())
		{
			OutTel.bCanopyFitted = true;
			OutTel.bCanopyHeater = Glass->Pane.Heater;
			OutTel.CanopyWater = static_cast<float>(Glass->Pane.Water);
			OutTel.CanopyFrost = static_cast<float>(Glass->Pane.Rime);
			OutTel.CanopyHeat = static_cast<float>(Glass->Pane.Heat);
		}
		OutTel.bTurretsAiMode = (InShip.Gunnery != ASpaceShip::EGunnery::HoldFire);
		OutTel.HullIntegrity01 = static_cast<float>(FMath::Clamp(InShip.HullLevel(), 0.0, 1.0));
		OutTel.CoolerHeadroom01 = static_cast<float>(FMath::Clamp(1.0 - InShip.CoreHeat(), 0.0, 1.0));
		OutTel.bEntryMonitoring = InShip.HasWyvernRefit();
		OutTel.bWyvernFaceplate = InShip.HasWyvernFaceplate();
		if (OutTel.bWyvernFaceplate)
		{
			OutTel.InstrumentInk=InShip.InstrumentType();
			const auto& Control = InShip.Handling();
			OutTel.FlightLimitMps = static_cast<float>(Control.Precision ? Control.HoverLimitMps : InShip.TopSpeedMps());
			OutTel.Governor01 = static_cast<float>(Control.Governor);
			OutTel.HoldMps = static_cast<float>(Control.HoldMps);
			if (const APlanetActor* Body = InShip.Body())
			{
				const FVector LocalUp = PlanetUnreal::Direction(planet::normalized(Body->ToPlanetM(InShip.GetActorLocation())));
				OutTel.ClimbMps = static_cast<float>(FVector::DotProduct(InShip.Velocity(),LocalUp)*.01);
			}
			OutTel.bAtmo = InShip.LeadingEdge().Density > .001;
		}
		if (OutTel.bEntryMonitoring)
		{
			const auto& Cooling = InShip.CoolingLoop();
			// Match the plate beside the horizon card and the nose stencil.
			OutTel.HullRegistry = TEXT("Wyvern  Tessel Yards");
			OutTel.bRapidCooling = Cooling.Rapid;
			OutTel.bWantsGearDown = InShip.IsGearGoingDown();
			OutTel.bWantsRampOpen = InShip.IsRampGoingOpen();
			OutTel.GearTravel01 = static_cast<float>(InShip.GearState());
			OutTel.RampTravel01 = static_cast<float>(InShip.RampState());
			OutTel.DriveLoad01 = static_cast<float>(Cooling.Load);
			OutTel.Intake01 = static_cast<float>(spaceflight::induction::Exposed(Cooling.Gate.Travel));
			OutTel.Radiator01[0] = static_cast<float>(Cooling.Panel[0].Travel);
			OutTel.Radiator01[1] = static_cast<float>(Cooling.Panel[1].Travel);
			OutTel.ExchangerHeat01 = static_cast<float>(Cooling.Coil);
			OutTel.BoostReserve01 = static_cast<float>(InShip.Handling().Reserve);
			OutTel.BoostLimit01 = static_cast<float>(Cooling.Peak());
			OutTel.ReserveRateHz = static_cast<float>(InShip.ReservePerSecond());
			OutTel.AirMach = static_cast<float>(Cooling.Mach);
		}
		const auto& Leading = InShip.LeadingEdge();
		OutTel.SkinThermal01 = static_cast<float>(Leading.Skin);
		OutTel.EntrySheath01 = static_cast<float>(Leading.Sheath);
		OutTel.AirLoadKPa = static_cast<float>(Leading.PressureKPa);
		OutTel.AirspeedMps = static_cast<float>(Leading.Density>0. ? Leading.AirspeedMps : 0.);
		OutTel.RouteDestination = InShip.HasDestination() ? InShip.DestinationName().ToUpper() : TEXT("NO ROUTE");
		OutTel.bAtHelm = InShip.HasPilot() && !InShip.IsWrecked();
		OutTel.bOnGround = InShip.IsLanded();
		OutTel.bAutoLanding = InShip.IsAutoLanding();
		OutTel.bDeparture = InShip.DepartureSeconds() > 0.;
		OutTel.bBoarding = InShip.NavigatorInTransit();
		OutTel.SlotSeconds = static_cast<float>(InShip.SlotSeconds());
		OutTel.LandingStage = InShip.ApproachStage();
		OutTel.bJumping = InShip.JumpState() != ASpaceShip::EJump::None;
		const FString Blocked = InShip.CourseBlocked();
		OutTel.bCanRunCourse = Blocked.IsEmpty();
		if (const FSpaceShipCourse* Run = InShip.FlightCourse())
		{
			OutTel.bOnCourse = true;
			OutTel.bCanRunCourse &= !Run->InSurvey();
			if (!Run->InSurvey()) { OutTel.CourseChart = Run->Chart(); }
			OutTel.CourseAction = Run->InSurvey() ? FString(TEXT("SURVEYING"))
				: !Blocked.IsEmpty() ? Blocked : Run->Clock.Complete() ? FString(TEXT("FLY AGAIN")) : FString(TEXT("RESTART LAP"));
		}
		else
		{
			const auto* Return = InShip.SurfaceRoute();
			if (Return && Return->Available() && !OutTel.bJumping && !OutTel.bAutoLanding && !OutTel.bOnGround)
			{
				OutTel.ReturnAction = Return->bActive ? FString(TEXT("END RETURN"))
					: FString(TEXT("RETURN   /   "))+Return->Chart.Destination;
				if (Return->bActive) { OutTel.ReturnChart = MakeShared<FSpaceReturnChart>(Return->Chart); }
			}
			OutTel.CourseAction = !Blocked.IsEmpty() ? TEXT("COURSE   /   ") + Blocked
				: InShip.Handling().Density < .075 ? FString(TEXT("START ORBITAL COURSE   /   255 M/S"))
				: FString(TEXT("START LOCAL COURSE   /   160 M/S"));
		}
		OutTel.JumpStatus = InShip.StarSystem() && InShip.Body() && !OutTel.bJumping ? InShip.JumpBlocked() : FString();
		const ASpaceShip::FPad* Berth = OutTel.bOnGround ? InShip.PadInReach() : InShip.LandingPad();
		OutTel.bHasBerth = Berth && (!OutTel.bOnGround || FVector::Dist(InShip.GetActorLocation(), Berth->CentreCm) < Berth->SizeM * 75.);
		if (OutTel.bHasBerth)
		{
			FString Port;
			FString Number;
			if (Berth->Name.Split(TEXT("  "), &Port, &Number))
			{
				OutTel.CommsChannel = Port.ToUpper() + TEXT(" ATC");
				OutTel.AssignedPad = Number.ToUpper();
			}
			else
			{
				OutTel.AssignedPad = Berth->Name.ToUpper();
			}
			const spaceflight::landing::Reading Read = InShip.ReadPad(*Berth);
			OutTel.PadSizeM = static_cast<float>(Berth->SizeM);
			OutTel.PadYawDeg = static_cast<float>(FMath::RadiansToDegrees(Read.YawRad));
			OutTel.PadOffsetM = FVector(Read.PositionM.x, Read.PositionM.y, Read.PositionM.z);
			OutTel.SinkMps = FMath::Abs(Read.VelocityMps.z) < .05 ? 0.f : static_cast<float>(-Read.VelocityMps.z);
		}
		if (const ASpaceRaider* Contact = InShip.RadioContact())
		{
			const FVector Gap = Contact->GetActorLocation() - InShip.GetActorLocation();
			OutTel.TargetName = Contact->Title().ToUpper();
			OutTel.bIdentified = InShip.HasTransponderScan();
			OutTel.TargetDistM = static_cast<float>(Gap.Size() * .01);
			OutTel.ClosingMps = static_cast<float>(FVector::DotProduct(InShip.Velocity() - Contact->Velocity(), Gap.GetSafeNormal()) * .01);
			OutTel.ContactCourse = Contact->FlightCue();
			OutTel.TargetShield01 = static_cast<float>(Contact->ShieldShare());
			OutTel.TargetHull01 = static_cast<float>(Contact->HullShare());
		}
		else
		{
			OutTel.bRadioContact = false;
			OutTel.TargetName = TEXT("NO CONTACT");
			OutTel.TargetDistM = 0.0f;
		}

		OutTel.BayHealth.Reset();
		const TPair<const TCHAR*, ESpaceBay> CoreBays[] = {
			{TEXT("POWER"),   ESpaceBay::PowerPlant},
			{TEXT("ENGINE"),  ESpaceBay::Engine},
			{TEXT("SHIELD"),  ESpaceBay::Shield},
			{TEXT("COOLER"),  ESpaceBay::Cooler},
			{TEXT("JUMP"),    ESpaceBay::JumpDrive},
			{TEXT("AVIONIC"), ESpaceBay::Avionics},
		};
		const TArray<FSpaceBay>& ShipBays = InShip.Machinery().Bays();
		for (const auto& BayEntry : CoreBays)
		{
			const int32 BayIdx = InShip.Machinery().BayOf(BayEntry.Value);
			if (ShipBays.IsValidIndex(BayIdx))
			{
				OutTel.BayHealth.Add({FString(BayEntry.Key), FMath::Clamp(ShipBays[BayIdx].Health, 0.0f, 1.0f)});
			}
		}
		return OutTel;
	}

	constexpr const TCHAR* ShipSmartPartPilotHelm = TEXT("ship_station_pilot_helm");
	constexpr const TCHAR* ShipSmartPartWyvernNav = TEXT("ship_station_wyvern_navigator");
	constexpr const TCHAR* ShipSmartPartEngChair = TEXT("ship_station_engineering_chair");
	constexpr const TCHAR* ShipSmartPartTurretGunner = TEXT("ship_station_turret_gunner");
	constexpr const TCHAR* ShipSmartPartBunkSleep = TEXT("ship_station_bunk_sleep");
	constexpr const TCHAR* ShipSmartPartDoorButton = TEXT("ship_station_door_button");
	constexpr const TCHAR* ShipSmartPartElevatorRide = TEXT("ship_station_elevator_ride");
	constexpr const TCHAR* ShipSmartPartBoardingCoverLow = TEXT("ship_boarding_cover_low");
	constexpr const TCHAR* ShipSmartPartBoardingCoverHigh = TEXT("ship_boarding_cover_high");

	bool ReadShipSmartJsonPoint(const TSharedPtr<FJsonObject>& InObj, const TCHAR* InField, FVector& OutVec)
	{
		if (!InObj.IsValid())
		{
			return false;
		}
		const TSharedPtr<FJsonObject>* AsObjectPtr = nullptr;
		if (InObj->TryGetObjectField(InField, AsObjectPtr) && AsObjectPtr != nullptr && AsObjectPtr->IsValid())
		{
			double FVal = 0.0;
			double RVal = 0.0;
			double UVal = 0.0;
			if ((*AsObjectPtr)->TryGetNumberField(TEXT("f"), FVal)
				&& (*AsObjectPtr)->TryGetNumberField(TEXT("r"), RVal)
				&& (*AsObjectPtr)->TryGetNumberField(TEXT("u"), UVal))
			{
				OutVec = FVector(FVal, RVal, UVal);
				return true;
			}
			if ((*AsObjectPtr)->TryGetNumberField(TEXT("x"), FVal)
				&& (*AsObjectPtr)->TryGetNumberField(TEXT("y"), RVal)
				&& (*AsObjectPtr)->TryGetNumberField(TEXT("z"), UVal))
			{
				OutVec = FVector(FVal, RVal, UVal);
				return true;
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* AsArrayPtr = nullptr;
		if (InObj->TryGetArrayField(InField, AsArrayPtr) && AsArrayPtr != nullptr && AsArrayPtr->Num() >= 3)
		{
			OutVec = FVector((*AsArrayPtr)[0]->AsNumber(), (*AsArrayPtr)[1]->AsNumber(), (*AsArrayPtr)[2]->AsNumber());
			return true;
		}
		return false;
	}

	bool IsPilotHelmStationRole(const FString& InStationName, const FString& InStationRole)
	{
		const FString NameLow = InStationName.ToLower();
		const FString RoleLow = InStationRole.ToLower();
		if (NameLow.Contains(TEXT("engineer"))
			|| NameLow.Contains(TEXT("tactical"))
			|| NameLow.Contains(TEXT("ops"))
			|| NameLow.Contains(TEXT("gunner"))
			|| NameLow.Contains(TEXT("weapon"))
			|| NameLow.Contains(TEXT("wso"))
			|| NameLow.Contains(TEXT("ewar"))
			|| NameLow.Contains(TEXT("refinery"))
			|| NameLow.Contains(TEXT("smelter"))
			|| NameLow.Contains(TEXT("laser"))
			|| NameLow.Contains(TEXT("mandible"))
			|| NameLow.Contains(TEXT("salvage"))
			|| NameLow.Contains(TEXT("jumpseat"))
			|| NameLow.Contains(TEXT("drop_squad")))
		{
			return false;
		}
		if (RoleLow == TEXT("pilot")
			|| RoleLow == TEXT("copilot")
			|| RoleLow == TEXT("captain")
			|| NameLow.Contains(TEXT("pilot"))
			|| NameLow.Contains(TEXT("copilot"))
			|| NameLow.Contains(TEXT("helm"))
			|| NameLow.Contains(TEXT("bridge"))
			|| NameLow.Contains(TEXT("captain"))
			|| NameLow.Contains(TEXT("foreman")))
		{
			return true;
		}
		return false;
	}

	bool IsTurretGunnerStation(const FString& InStationName, const FString& InStationRole, const FSpaceShipClass& InShipKind)
	{
		// 1. Direct V7 turret gunner_station binding (covers dorsal, ventral, cheek, and broadside turrets).
		if (!InStationName.IsEmpty())
		{
			for (const FSpaceTurretSpec& TurSpec : InShipKind.Turrets)
			{
				if (!TurSpec.Post.IsEmpty() && TurSpec.Post.Equals(InStationName, ESearchCase::IgnoreCase))
				{
					return true;
				}
			}
		}

		// 2. Role/name match on turret-bearing multi-crew ships without explicit per-turret post links.
		if (InShipKind.Turrets.IsEmpty())
		{
			return false;
		}
		const FString NameLow = InStationName.ToLower();
		const FString RoleLow = InStationRole.ToLower();
		return RoleLow == TEXT("gunner")
			|| RoleLow == TEXT("turret")
			|| NameLow.Contains(TEXT("gunner"))
			|| NameLow.Contains(TEXT("turret"))
			|| NameLow.Contains(TEXT("weapons"))
			|| NameLow.Contains(TEXT("wso"))
			|| NameLow.Contains(TEXT("laser_operator"));
	}

	TArray<TSharedPtr<FJsonValue>> MakeJsonVec3(const FVector& InVec)
	{
		TArray<TSharedPtr<FJsonValue>> OutArr;
		OutArr.Reserve(3);
		OutArr.Add(MakeShared<FJsonValueNumber>(InVec.X));
		OutArr.Add(MakeShared<FJsonValueNumber>(InVec.Y));
		OutArr.Add(MakeShared<FJsonValueNumber>(InVec.Z));
		return OutArr;
	}

	TSharedPtr<FJsonValue> MakeSyntheticShipPropDef(
		const TCHAR* InPartId,
		const TCHAR* InFamily,
		const TCHAR* InSlotName,
		const TCHAR* InSlotKind,
		const FString& InContextualAnim,
		const TArray<FString>& InActivityTags,
		const int32 InTier,
		const FVector& InEntryStandM,
		const bool bInHasSeatHip,
		const FVector& InSeatHipM,
		const bool bInHasHandIK,
		const FVector& InHandIKM)
	{
		TSharedRef<FJsonObject> SlotObj = MakeShared<FJsonObject>();
		SlotObj->SetStringField(TEXT("slot_name"), InSlotName);
		SlotObj->SetStringField(TEXT("slot_kind"), InSlotKind);
		SlotObj->SetStringField(TEXT("contextual_anim"), InContextualAnim);
		TArray<TSharedPtr<FJsonValue>> TagVals;
		TagVals.Reserve(InActivityTags.Num());
		for (const FString& TagStr : InActivityTags)
		{
			TagVals.Add(MakeShared<FJsonValueString>(TagStr));
		}
		SlotObj->SetArrayField(TEXT("activity_tags"), TagVals);
		SlotObj->SetArrayField(TEXT("entry_stand_local_m"), MakeJsonVec3(InEntryStandM));
		if (bInHasSeatHip)
		{
			SlotObj->SetArrayField(TEXT("seat_hip_local_m"), MakeJsonVec3(InSeatHipM));
		}
		SlotObj->SetArrayField(TEXT("facing_local"), MakeJsonVec3(FVector::ForwardVector));
		if (bInHasHandIK)
		{
			SlotObj->SetArrayField(TEXT("hand_ik_target_local_m"), MakeJsonVec3(InHandIKM));
		}
		TArray<TSharedPtr<FJsonValue>> MoodVals;
		MoodVals.Add(MakeShared<FJsonValueString>(TEXT("Neutral")));
		MoodVals.Add(MakeShared<FJsonValueString>(TEXT("Cheerful")));
		MoodVals.Add(MakeShared<FJsonValueString>(TEXT("Defensive")));
		SlotObj->SetArrayField(TEXT("supported_moods"), MoodVals);
		SlotObj->SetBoolField(TEXT("allow_player"), true);
		SlotObj->SetBoolField(TEXT("allow_npc"), true);
		SlotObj->SetNumberField(TEXT("vertical_slice_tier"), static_cast<double>(InTier));

		TSharedRef<FJsonObject> PropObj = MakeShared<FJsonObject>();
		PropObj->SetStringField(TEXT("part_id"), InPartId);
		PropObj->SetStringField(TEXT("family"), InFamily);
		PropObj->SetNumberField(TEXT("vertical_slice_tier"), static_cast<double>(InTier));
		TArray<TSharedPtr<FJsonValue>> SlotsArr;
		SlotsArr.Add(MakeShared<FJsonValueObject>(SlotObj));
		PropObj->SetArrayField(TEXT("slots"), SlotsArr);
		return MakeShared<FJsonValueObject>(PropObj);
	}

	TSharedPtr<FJsonValue> MakeSyntheticShipCoverPropJson(
		const TCHAR* InPartId,
		const TCHAR* InCoverOverlay,
		const double InEffectiveHeightM,
		const double InCoverWidthM,
		const FVector& InAnchorLocalM,
		const FVector& InFacingLocal,
		const bool bInAllowPopup,
		const FVector& InLeftPeekLocalM,
		const FVector& InRightPeekLocalM,
		const FVector& InPopupPeekLocalM)
	{
		TSharedRef<FJsonObject> CoverObj = MakeShared<FJsonObject>();
		CoverObj->SetStringField(TEXT("part_id"), InPartId);
		CoverObj->SetStringField(TEXT("cover_overlay"), InCoverOverlay);
		CoverObj->SetNumberField(TEXT("effective_cover_height_m"), InEffectiveHeightM);
		CoverObj->SetNumberField(TEXT("cover_width_m"), InCoverWidthM);
		CoverObj->SetNumberField(TEXT("max_occupants"), 1.0);
		CoverObj->SetArrayField(TEXT("cover_anchor_local_m"), MakeJsonVec3(InAnchorLocalM));
		CoverObj->SetArrayField(TEXT("cover_facing_local"), MakeJsonVec3(InFacingLocal));
		CoverObj->SetBoolField(TEXT("allow_popup_fire"), bInAllowPopup);
		CoverObj->SetBoolField(TEXT("allow_left_peek"), true);
		CoverObj->SetBoolField(TEXT("allow_right_peek"), true);
		CoverObj->SetArrayField(TEXT("left_peek_local_m"), MakeJsonVec3(InLeftPeekLocalM));
		CoverObj->SetArrayField(TEXT("right_peek_local_m"), MakeJsonVec3(InRightPeekLocalM));
		if (bInAllowPopup)
		{
			CoverObj->SetArrayField(TEXT("popup_peek_local_m"), MakeJsonVec3(InPopupPeekLocalM));
		}
		return MakeShared<FJsonValueObject>(CoverObj);
	}

	FTransform MakeShipSlotWorldTransform(
		const FTransform& InShipWorldXf,
		const FVector& InOriginShipM,
		const FVector& InFacingShip)
	{
		const FVector FlatFace = FVector(InFacingShip.X, InFacingShip.Y, 0.0).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
		const FQuat LocalRot = FRotationMatrix::MakeFromXZ(FlatFace, FVector::UpVector).ToQuat();
		const FTransform LocalSlotXf(LocalRot, InOriginShipM * 100.0, FVector::OneVector);
		const FTransform UnscaledShipXf(InShipWorldXf.GetRotation(), InShipWorldXf.GetLocation(), FVector::OneVector);
		return LocalSlotXf * UnscaledShipXf;
	}
}

void ASpaceShip::EnsureShipSmartRegistryDefinitionsLoaded()
{
	if (bShipSmartRegistryDefsLoaded)
	{
		return;
	}

	TSharedPtr<FJsonObject> RegistryRoot;
	FString RegistryText;
	const FString RegistryPath = FSpaceSmartObjectRegistry::ResolveDefaultRegistryPath();
	if (FFileHelper::LoadFileToString(RegistryText, *RegistryPath))
	{
		const TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(RegistryText);
		FJsonSerializer::Deserialize(JsonReader, RegistryRoot);
	}
	if (!RegistryRoot.IsValid())
	{
		RegistryRoot = MakeShared<FJsonObject>();
	}

	TArray<TSharedPtr<FJsonValue>> AugmentedProps;
	const TArray<TSharedPtr<FJsonValue>>* ExistingPropsPtr = nullptr;
	if (RegistryRoot->TryGetArrayField(TEXT("props"), ExistingPropsPtr) && ExistingPropsPtr != nullptr)
	{
		AugmentedProps = *ExistingPropsPtr;
	}

	const TSharedPtr<FJsonObject>* ShipBindingsObjPtr = nullptr;
	const TSharedPtr<FJsonObject>* TemplatesObjPtr = nullptr;
	if (RegistryRoot->TryGetObjectField(TEXT("ship_station_bindings"), ShipBindingsObjPtr)
		&& ShipBindingsObjPtr != nullptr
		&& ShipBindingsObjPtr->IsValid())
	{
		(*ShipBindingsObjPtr)->TryGetObjectField(TEXT("slot_templates"), TemplatesObjPtr);
	}

	const auto ReadTemplateMeta = [TemplatesObjPtr](
		const TCHAR* InTemplateKey,
		const TCHAR* InFallbackAnim,
		const TArray<FString>& InFallbackTags,
		const int32 InFallbackTier,
		FString& OutAnimPath,
		TArray<FString>& OutTags,
		int32& OutTier)
	{
		OutAnimPath = InFallbackAnim;
		OutTags = InFallbackTags;
		OutTier = InFallbackTier;
		if (TemplatesObjPtr == nullptr || !TemplatesObjPtr->IsValid())
		{
			return;
		}
		const TSharedPtr<FJsonObject>* TplObjPtr = nullptr;
		if (!(*TemplatesObjPtr)->TryGetObjectField(InTemplateKey, TplObjPtr) || TplObjPtr == nullptr || !TplObjPtr->IsValid())
		{
			return;
		}
		FString ParsedAnim;
		if ((*TplObjPtr)->TryGetStringField(TEXT("contextual_anim"), ParsedAnim) && !ParsedAnim.IsEmpty())
		{
			OutAnimPath = ParsedAnim;
		}
		const TArray<TSharedPtr<FJsonValue>>* TagArrPtr = nullptr;
		if ((*TplObjPtr)->TryGetArrayField(TEXT("activity_tags"), TagArrPtr) && TagArrPtr != nullptr && !TagArrPtr->IsEmpty())
		{
			OutTags.Reset();
			for (const TSharedPtr<FJsonValue>& TagVal : *TagArrPtr)
			{
				if (TagVal.IsValid() && TagVal->Type == EJson::String)
				{
					OutTags.Add(TagVal->AsString());
				}
			}
		}
		double TierDbl = static_cast<double>(InFallbackTier);
		if ((*TplObjPtr)->TryGetNumberField(TEXT("vertical_slice_tier"), TierDbl))
		{
			OutTier = static_cast<int32>(FMath::RoundToInt(TierDbl));
		}
	};

	FString PilotAnim;
	TArray<FString> PilotTags;
	int32 PilotTier = 1;
	ReadTemplateMeta(
		TEXT("pilot"),
		TEXT("/Game/Animation/Contextual/CA_Sit_PilotHelm"),
		{TEXT("Interact.Sit.Pilot"), TEXT("Interact.FlyShip")},
		1,
		PilotAnim,
		PilotTags,
		PilotTier);

	FString EngAnim;
	TArray<FString> EngTags;
	int32 EngTier = 1;
	ReadTemplateMeta(
		TEXT("engineer"),
		TEXT("/Game/Animation/Contextual/CA_Sit_EngineeringStation"),
		{TEXT("Interact.Sit.Console"), TEXT("Interact.Work.Engineering")},
		1,
		EngAnim,
		EngTags,
		EngTier);

	FString BunkAnim;
	TArray<FString> BunkTags;
	int32 BunkTier = 2;
	ReadTemplateMeta(
		TEXT("bunk"),
		TEXT("/Game/Animation/Contextual/CA_Bunk_LieDown_Sleep"),
		{TEXT("Interact.Sleep.Bunk")},
		2,
		BunkAnim,
		BunkTags,
		BunkTier);

	FString DoorAnim;
	TArray<FString> DoorTags;
	int32 DoorTier = 1;
	ReadTemplateMeta(
		TEXT("door_switch"),
		TEXT("/Game/Animation/Contextual/CA_Press_WallButton_R"),
		{TEXT("Interact.PressButton"), TEXT("Interact.OperateDoor")},
		1,
		DoorAnim,
		DoorTags,
		DoorTier);

	FString ElevAnim = TEXT("/Game/Animation/Contextual/CA_Stand_ElevatorWait");
	TArray<FString> ElevTags = {TEXT("Interact.PressButton"), TEXT("Interact.RideElevator")};
	int32 ElevTier = 1;
	{
		FString IgnoredPanelAnim;
		ReadTemplateMeta(
			TEXT("elevator_panel"),
			TEXT("/Game/Animation/Contextual/CA_Stand_ElevatorWait"),
			{TEXT("Interact.PressButton"), TEXT("Interact.RideElevator")},
			1,
			IgnoredPanelAnim,
			ElevTags,
			ElevTier);
	}

	TSharedPtr<FJsonObject> CoverRoot;
	FString CoverText;
	const FString CoverPath = FSpaceSmartObjectRegistry::ResolveDefaultCoverPropsPath();
	if (FFileHelper::LoadFileToString(CoverText, *CoverPath))
	{
		const TSharedRef<TJsonReader<>> CoverReader = TJsonReaderFactory<>::Create(CoverText);
		FJsonSerializer::Deserialize(CoverReader, CoverRoot);
	}
	if (!CoverRoot.IsValid())
	{
		CoverRoot = MakeShared<FJsonObject>();
	}

	FString TurretAnim = TEXT("/Game/Animation/Contextual/CA_Sit_TurretGunner");
	const TArray<FString> TurretTags = {TEXT("Interact.Sit.Turret"), TEXT("Interact.Combat.Gunnery")};
	const int32 TurretTier = 2;
	{
		const TSharedPtr<FJsonObject>* SeatedCombatPtr = nullptr;
		if (CoverRoot->TryGetObjectField(TEXT("ship_seated_combat_controls"), SeatedCombatPtr)
			&& SeatedCombatPtr != nullptr && SeatedCombatPtr->IsValid())
		{
			const TSharedPtr<FJsonObject>* TurretCtlPtr = nullptr;
			if ((*SeatedCombatPtr)->TryGetObjectField(TEXT("sit_turret_gunner"), TurretCtlPtr)
				&& TurretCtlPtr != nullptr && TurretCtlPtr->IsValid())
			{
				FString ParsedTurretAnim;
				if ((*TurretCtlPtr)->TryGetStringField(TEXT("contextual_anim"), ParsedTurretAnim) && !ParsedTurretAnim.IsEmpty())
				{
					TurretAnim = ParsedTurretAnim;
				}
			}
		}
	}

	AugmentedProps.Reserve(AugmentedProps.Num() + 7);
	// Name "copilot" used to inherit the pilot's straight-aft approach
	// through a side wall. Give the existing post a centre-aisle entry,
	// aft of the open P01 armrest and clear of both chair envelopes.
	AugmentedProps.Add(MakeSyntheticShipPropDef(
		ShipSmartPartWyvernNav, TEXT("ship_engineering_chair"), TEXT("station_navigator"), TEXT("sit_engineering_chair"),
		EngAnim, EngTags, EngTier,
		FVector(-.36,.815,0.), true, FVector(0.,0.,.48), true, FVector(-.028,.321,.7485)));
	AugmentedProps.Add(MakeSyntheticShipPropDef(
		ShipSmartPartPilotHelm, TEXT("ship_pilot_helm"), TEXT("station_pilot"), TEXT("sit_pilot_helm"),
		PilotAnim, PilotTags, PilotTier,
		FVector(-0.85, 0.0, 0.0), true, FVector(0.0, 0.0, 0.48), true, FVector(0.42, 0.0, 0.76)));
	AugmentedProps.Add(MakeSyntheticShipPropDef(
		ShipSmartPartEngChair, TEXT("ship_engineering_chair"), TEXT("station_engineering"), TEXT("sit_engineering_chair"),
		EngAnim, EngTags, EngTier,
		FVector(-0.78, 0.0, 0.0), true, FVector(0.0, 0.0, 0.48), true, FVector(0.44, 0.0, 0.80)));
	AugmentedProps.Add(MakeSyntheticShipPropDef(
		ShipSmartPartTurretGunner, TEXT("ship_turret_seat"), TEXT("station_turret_gunner"), TEXT("sit_turret_gunner"),
		TurretAnim, TurretTags, TurretTier,
		FVector(-0.82, 0.0, 0.0), true, FVector(0.0, 0.0, 0.48), true, FVector(0.38, 0.0, 0.86)));
	AugmentedProps.Add(MakeSyntheticShipPropDef(
		ShipSmartPartBunkSleep, TEXT("crew_bunk"), TEXT("bunk_lower_sleep"), TEXT("lie_bunk_sleep"),
		BunkAnim, BunkTags, BunkTier,
		FVector(0.75, 0.0, 0.0), true, FVector(0.0, 0.0, 0.62), true, FVector(0.25, 0.0, 0.66)));
	AugmentedProps.Add(MakeSyntheticShipPropDef(
		ShipSmartPartDoorButton, TEXT("door_intercom"), TEXT("door_bulkhead_switch"), TEXT("stand_button_press"),
		DoorAnim, DoorTags, DoorTier,
		FVector(-0.65, 0.55, 0.0), false, FVector::ZeroVector, true, FVector(-0.12, 0.72, 1.24)));
	AugmentedProps.Add(MakeSyntheticShipPropDef(
		ShipSmartPartElevatorRide, TEXT("elevator_cab"), TEXT("ship_elevator_ride"), TEXT("stand_elevator_ride"),
		ElevAnim, ElevTags, ElevTier,
		FVector::ZeroVector, false, FVector::ZeroVector, true, FVector(0.85, 0.45, 1.26)));

	RegistryRoot->SetArrayField(TEXT("props"), AugmentedProps);
	bShipSmartRegistryDefsLoaded = ShipSmartObjectRegistry.LoadFromJsonObject(RegistryRoot);

	// Phase B VS2: Load additive tactical cover definitions + compact ship-interior boarding cover
	// (bridge/mess console ~1.15 m CombatCoverLow + armored corridor bulkhead >= 1.8 m CombatCoverHigh).
	if (bShipSmartRegistryDefsLoaded)
	{
		TSharedPtr<FJsonObject> ClassifierObj;
		const TSharedPtr<FJsonObject>* ExistingClassifierPtr = nullptr;
		if (CoverRoot->TryGetObjectField(TEXT("tactical_cover_prop_classifier"), ExistingClassifierPtr)
			&& ExistingClassifierPtr != nullptr && ExistingClassifierPtr->IsValid())
		{
			ClassifierObj = *ExistingClassifierPtr;
		}
		else
		{
			ClassifierObj = MakeShared<FJsonObject>();
			CoverRoot->SetObjectField(TEXT("tactical_cover_prop_classifier"), ClassifierObj);
		}

		TSharedPtr<FJsonObject> FamiliesObj;
		const TSharedPtr<FJsonObject>* ExistingFamiliesPtr = nullptr;
		if (ClassifierObj->TryGetObjectField(TEXT("prop_families"), ExistingFamiliesPtr)
			&& ExistingFamiliesPtr != nullptr && ExistingFamiliesPtr->IsValid())
		{
			FamiliesObj = *ExistingFamiliesPtr;
		}
		else
		{
			FamiliesObj = MakeShared<FJsonObject>();
			ClassifierObj->SetObjectField(TEXT("prop_families"), FamiliesObj);
		}

		TSharedRef<FJsonObject> BoardingFamObj = MakeShared<FJsonObject>();
		BoardingFamObj->SetStringField(TEXT("family"), TEXT("ship_boarding_cover"));
		BoardingFamObj->SetStringField(TEXT("default_cover_overlay"), TEXT("CombatCoverLow"));
		TArray<TSharedPtr<FJsonValue>> BoardingPropsArr;
		BoardingPropsArr.Reserve(2);
		BoardingPropsArr.Add(MakeSyntheticShipCoverPropJson(
			ShipSmartPartBoardingCoverLow,
			TEXT("CombatCoverLow"),
			1.15,
			1.80,
			FVector::ZeroVector,
			FVector::ForwardVector,
			/*bInAllowPopup=*/true,
			FVector(0.18, -0.95, 1.03),
			FVector(0.18, 0.95, 1.03),
			FVector(0.06, 0.0, 1.47)));
		BoardingPropsArr.Add(MakeSyntheticShipCoverPropJson(
			ShipSmartPartBoardingCoverHigh,
			TEXT("CombatCoverHigh"),
			2.25,
			1.60,
			FVector(-0.62, 0.0, 0.0),
			FVector::ForwardVector,
			/*bInAllowPopup=*/false,
			FVector(-0.44, -0.98, 1.48),
			FVector(-0.44, 0.98, 1.48),
			FVector::ZeroVector));
		BoardingFamObj->SetArrayField(TEXT("props"), BoardingPropsArr);
		FamiliesObj->SetObjectField(TEXT("ship_boarding_cover"), BoardingFamObj);

		ShipSmartObjectRegistry.LoadCoverPropsFromJsonObject(CoverRoot);
	}
}

void ASpaceShip::RebuildShipSmartObjects()
{
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	EnsureShipSmartRegistryDefinitionsLoaded();
	const FSpaceShipClass& ShipKind = Class();

	if (ShipSmartObjectsClassId != ShipKind.Id)
	{
		ShipSmartObjectsClassId = ShipKind.Id;
		ShipSmartStations.Reset();
		ShipSmartBunks.Reset();
		ShipSmartDoors.Reset();
		ShipSmartElevators.Reset();

		bool bLoadedFromReportJson = false;
		const FString ReportPath = SpaceShips::ResolveReportPath(ShipKind.Id);
		FString ReportText;
		if (!ReportPath.IsEmpty() && FFileHelper::LoadFileToString(ReportText, *ReportPath))
		{
			TSharedPtr<FJsonObject> ReportRoot;
			const TSharedRef<TJsonReader<>> ReportReader = TJsonReaderFactory<>::Create(ReportText);
			if (FJsonSerializer::Deserialize(ReportReader, ReportRoot) && ReportRoot.IsValid())
			{
				bLoadedFromReportJson = true;

				const TArray<TSharedPtr<FJsonValue>>* StationsArrPtr = nullptr;
				if (ReportRoot->TryGetArrayField(TEXT("stations"), StationsArrPtr) && StationsArrPtr != nullptr)
				{
					ShipSmartStations.Reserve(StationsArrPtr->Num());
					for (const TSharedPtr<FJsonValue>& StVal : *StationsArrPtr)
					{
						const TSharedPtr<FJsonObject> StObj = StVal.IsValid() ? StVal->AsObject() : nullptr;
						if (!StObj.IsValid())
						{
							continue;
						}
						FShipSmartStationSpec Rec;
						StObj->TryGetStringField(TEXT("name"), Rec.Name);
						StObj->TryGetStringField(TEXT("role"), Rec.Role);
						if (!ReadShipSmartJsonPoint(StObj, TEXT("seat"), Rec.SeatM))
						{
							ReadShipSmartJsonPoint(StObj, TEXT("stand"), Rec.SeatM);
						}
						if (!ReadShipSmartJsonPoint(StObj, TEXT("stand"), Rec.StandM))
						{
							Rec.StandM = Rec.SeatM;
						}
						FVector ParsedFace = FVector::ForwardVector;
						if (ReadShipSmartJsonPoint(StObj, TEXT("faces"), ParsedFace))
						{
							Rec.Faces = ParsedFace.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
						}
						Rec.bIsPilotHelm = IsPilotHelmStationRole(Rec.Name, Rec.Role);
						ShipSmartStations.Add(MoveTemp(Rec));
					}
				}

				const TArray<TSharedPtr<FJsonValue>>* BunksArrPtr = nullptr;
				if (ReportRoot->TryGetArrayField(TEXT("bunks"), BunksArrPtr) && BunksArrPtr != nullptr)
				{
					ShipSmartBunks.Reserve(BunksArrPtr->Num());
					for (const TSharedPtr<FJsonValue>& BkVal : *BunksArrPtr)
					{
						const TSharedPtr<FJsonObject> BkObj = BkVal.IsValid() ? BkVal->AsObject() : nullptr;
						if (!BkObj.IsValid())
						{
							continue;
						}
						FShipSmartBunkSpec Rec;
						const bool bHasStand = ReadShipSmartJsonPoint(BkObj, TEXT("point"), Rec.StandM);
						const bool bHasBed = ReadShipSmartJsonPoint(BkObj, TEXT("bed"), Rec.BedM);
						if (!bHasStand && !bHasBed)
						{
							continue;
						}
						if (!bHasStand) { Rec.StandM = Rec.BedM; }
						if (!bHasBed) { Rec.BedM = Rec.StandM; }
						FVector ParsedFace = -FVector::RightVector;
						if (ReadShipSmartJsonPoint(BkObj, TEXT("faces"), ParsedFace))
						{
							Rec.Faces = ParsedFace.GetSafeNormal(UE_SMALL_NUMBER, -FVector::RightVector);
						}
						ShipSmartBunks.Add(MoveTemp(Rec));
					}
				}

				const TArray<TSharedPtr<FJsonValue>>* DoorsArrPtr = nullptr;
				if (ReportRoot->TryGetArrayField(TEXT("doors"), DoorsArrPtr) && DoorsArrPtr != nullptr)
				{
					ShipSmartDoors.Reserve(DoorsArrPtr->Num());
					for (const TSharedPtr<FJsonValue>& DrVal : *DoorsArrPtr)
					{
						const TSharedPtr<FJsonObject> DrObj = DrVal.IsValid() ? DrVal->AsObject() : nullptr;
						if (!DrObj.IsValid())
						{
							continue;
						}
						FShipSmartDoorSpec Rec;
						DrObj->TryGetStringField(TEXT("name"), Rec.Name);
						if (!ReadShipSmartJsonPoint(DrObj, TEXT("at"), Rec.AtM))
						{
							continue;
						}
						FVector ParsedFace = FVector::ForwardVector;
						if (ReadShipSmartJsonPoint(DrObj, TEXT("facing"), ParsedFace)
							|| ReadShipSmartJsonPoint(DrObj, TEXT("faces"), ParsedFace))
						{
							Rec.Facing = ParsedFace.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
						}
						ShipSmartDoors.Add(MoveTemp(Rec));
					}
				}

				const TArray<TSharedPtr<FJsonValue>>* ElevsArrPtr = nullptr;
				if (ReportRoot->TryGetArrayField(TEXT("elevators"), ElevsArrPtr) && ElevsArrPtr != nullptr)
				{
					ShipSmartElevators.Reserve(ElevsArrPtr->Num());
					for (const TSharedPtr<FJsonValue>& ElVal : *ElevsArrPtr)
					{
						const TSharedPtr<FJsonObject> ElObj = ElVal.IsValid() ? ElVal->AsObject() : nullptr;
						if (!ElObj.IsValid())
						{
							continue;
						}
						FShipSmartElevatorSpec Rec;
						ElObj->TryGetStringField(TEXT("shaft_id"), Rec.ShaftId);
						if (!ReadShipSmartJsonPoint(ElObj, TEXT("cab_pos"), Rec.CabPosM))
						{
							ReadShipSmartJsonPoint(ElObj, TEXT("origin"), Rec.CabPosM);
						}
						FVector ParsedFace = FVector::ForwardVector;
						const TArray<TSharedPtr<FJsonValue>>* StopsArrPtr = nullptr;
						bool bGotFace = false;
						if (ElObj->TryGetArrayField(TEXT("stops"), StopsArrPtr) && StopsArrPtr != nullptr && !StopsArrPtr->IsEmpty())
						{
							const TSharedPtr<FJsonObject> Stop0Obj = (*StopsArrPtr)[0].IsValid() ? (*StopsArrPtr)[0]->AsObject() : nullptr;
							if (Stop0Obj.IsValid() && ReadShipSmartJsonPoint(Stop0Obj, TEXT("door_facing"), ParsedFace))
							{
								Rec.Facing = ParsedFace.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
								bGotFace = true;
							}
						}
						if (!bGotFace)
						{
							double CabYawDeg = 0.0;
							if (ElObj->TryGetNumberField(TEXT("cab_yaw_deg"), CabYawDeg))
							{
								const double YawRad = FMath::DegreesToRadians(CabYawDeg);
								Rec.Facing = FVector(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.0).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
							}
						}
						ShipSmartElevators.Add(MoveTemp(Rec));
					}
				}
			}
		}

		if (bLoadedFromReportJson && ShipSmartBunks.IsEmpty() && !ShipKind.Bunks.IsEmpty())
		{
			ShipSmartBunks.Reserve(ShipKind.Bunks.Num());
			for (const FSpaceBunkSpec& BunkSpec : ShipKind.Bunks)
			{
				FShipSmartBunkSpec BunkRec;
				BunkRec.StandM = BunkSpec.StandM;
				BunkRec.BedM = BunkSpec.BedM;
				BunkRec.Faces = BunkSpec.Faces.GetSafeNormal(UE_SMALL_NUMBER, -FVector::RightVector);
				ShipSmartBunks.Add(MoveTemp(BunkRec));
			}
		}

		if (!bLoadedFromReportJson)
		{
			if (ShipKind.bWalkIn)
			{
				FShipSmartStationSpec PilotRec;
				PilotRec.Name = TEXT("pilot");
				PilotRec.Role = TEXT("pilot");
				PilotRec.SeatM = ShipKind.SeatM;
				PilotRec.StandM = ShipKind.StandBySeatM;
				PilotRec.Faces = FVector::ForwardVector;
				PilotRec.bIsPilotHelm = true;
				ShipSmartStations.Add(MoveTemp(PilotRec));
			}
			for (const FSpacePostSpec& PostSpec : ShipKind.Posts)
			{
				FShipSmartStationSpec PostRec;
				PostRec.Name = PostSpec.Name;
				PostRec.Role = PostSpec.Role;
				PostRec.SeatM = PostSpec.bSeat ? PostSpec.SeatM : PostSpec.AtM;
				PostRec.StandM = PostSpec.AtM;
				PostRec.Faces = PostSpec.Faces.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
				PostRec.bIsPilotHelm = IsPilotHelmStationRole(PostRec.Name, PostRec.Role);
				ShipSmartStations.Add(MoveTemp(PostRec));
			}
			for (const FSpaceBunkSpec& BunkSpec : ShipKind.Bunks)
			{
				FShipSmartBunkSpec BunkRec;
				BunkRec.StandM = BunkSpec.StandM;
				BunkRec.BedM = BunkSpec.BedM;
				BunkRec.Faces = BunkSpec.Faces.GetSafeNormal(UE_SMALL_NUMBER, -FVector::RightVector);
				ShipSmartBunks.Add(MoveTemp(BunkRec));
			}
			for (const FSpacePassSpec& PassSpec : ShipKind.Passes)
			{
				if (PassSpec.bStairs)
				{
					continue;
				}
				FShipSmartDoorSpec DoorRec;
				DoorRec.Name = PassSpec.Name;
				DoorRec.AtM = PassSpec.MouthM[0];
				DoorRec.Facing = PassSpec.IntoM[0].GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
				ShipSmartDoors.Add(MoveTemp(DoorRec));
			}
			for (const FSpaceShipElevatorSpec& ElevSpec : ShipKind.ShipElevators)
			{
				if (ElevSpec.bSynthetic)
				{
					continue;
				}
				FShipSmartElevatorSpec ElevRec;
				ElevRec.ShaftId = ElevSpec.ShaftId;
				ElevRec.CabPosM = ElevSpec.CabOriginLocalM;
				const double YawRad = FMath::DegreesToRadians(ElevSpec.CabYawDeg);
				ElevRec.Facing = FVector(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.0).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
				ShipSmartElevators.Add(MoveTemp(ElevRec));
			}
		}
	}

	RefreshShipSmartObjectTransforms();
}

void ASpaceShip::RefreshShipSmartObjectTransforms()
{
	if (HasAnyFlags(RF_ClassDefaultObject) || !bShipSmartRegistryDefsLoaded)
	{
		return;
	}

	const FSpaceShipClass& ShipKind = Class();
	const FString SafeId = ShipKind.Id.IsEmpty() ? TEXT("ship") : ShipKind.Id;
	const FName NewSiteKey(*FString::Printf(TEXT("ship_%s_%u"), *SafeId, GetUniqueID()));
	const FTransform ShipWorldXf = GetActorTransform();
	if (ShipSmartSiteKey==NewSiteKey && ShipSmartObjectRegistry.ActiveClaimCount()>0 &&
		ShipSmartObjectRegistry.MoveAttachedSite(ShipSmartSiteKey,LastShipSmartObjectsXf,ShipWorldXf)>0)
	{
		LastShipSmartObjectsXf = ShipWorldXf;
		return;
	}
	if (ShipSmartSiteKey != NAME_None)
	{
		ShipSmartObjectRegistry.UnregisterSite(ShipSmartSiteKey);
	}
	ShipSmartSiteKey = NewSiteKey;
	LastShipSmartObjectsXf = ShipWorldXf;
	PortSlot = INDEX_NONE;

	int32 SlotBucketId = 0;

	for (const FShipSmartStationSpec& StationRec : ShipSmartStations)
	{
		const bool bTurretGunner = IsTurretGunnerStation(StationRec.Name, StationRec.Role, ShipKind);
		const bool bPort = ShipKind.Id==TEXT("wyvern_v7") && StationRec.Name==TEXT("copilot") && StationRec.Role==TEXT("navigator");
		const TCHAR* PartKey = bPort ? ShipSmartPartWyvernNav : bTurretGunner
			? ShipSmartPartTurretGunner
			: (StationRec.bIsPilotHelm ? ShipSmartPartPilotHelm : ShipSmartPartEngChair);
		const FTransform SlotWorldXf = MakeShipSlotWorldTransform(ShipWorldXf, StationRec.SeatM, StationRec.Faces);
		ShipSmartObjectRegistry.RegisterSitePropInstance(
			ShipSmartSiteKey, SlotBucketId++, PartKey, SlotWorldXf, /*bModularYMirror=*/false);
		if (bPort && StationRec.SeatM.Equals(FVector(wyvern::navigator::SeatX,wyvern::navigator::SeatY,0.),.025))
		{
			TArray<int32> Seats;
			ShipSmartObjectRegistry.GetBuildingSlotIds(ShipSmartSiteKey,SlotBucketId-1,Seats);
			if (Seats.Num()==1) { PortSlot=Seats[0]; }
		}
	}

	for (const FShipSmartBunkSpec& BunkRec : ShipSmartBunks)
	{
		const FVector OpenSideDir = FVector(
			BunkRec.StandM.X - BunkRec.BedM.X,
			BunkRec.StandM.Y - BunkRec.BedM.Y,
			0.0).GetSafeNormal(UE_SMALL_NUMBER, BunkRec.Faces);
		const FVector BunkFloorOriginM(BunkRec.BedM.X, BunkRec.BedM.Y, BunkRec.StandM.Z);
		const FTransform SlotWorldXf = MakeShipSlotWorldTransform(ShipWorldXf, BunkFloorOriginM, OpenSideDir);
		ShipSmartObjectRegistry.RegisterSitePropInstance(
			ShipSmartSiteKey, SlotBucketId++, ShipSmartPartBunkSleep, SlotWorldXf, /*bModularYMirror=*/false);
	}

	for (const FShipSmartDoorSpec& DoorRec : ShipSmartDoors)
	{
		const FTransform SlotWorldXf = MakeShipSlotWorldTransform(ShipWorldXf, DoorRec.AtM, DoorRec.Facing);
		ShipSmartObjectRegistry.RegisterSitePropInstance(
			ShipSmartSiteKey, SlotBucketId++, ShipSmartPartDoorButton, SlotWorldXf, /*bModularYMirror=*/false);
	}

	for (const FShipSmartElevatorSpec& ElevRec : ShipSmartElevators)
	{
		const FTransform SlotWorldXf = MakeShipSlotWorldTransform(ShipWorldXf, ElevRec.CabPosM, ElevRec.Facing);
		ShipSmartObjectRegistry.RegisterSitePropInstance(
			ShipSmartSiteKey, SlotBucketId++, ShipSmartPartElevatorRide, SlotWorldXf, /*bModularYMirror=*/false);
	}

	// Phase B VS2 additive ship-interior tactical boarding cover (strictly inside ESpaceSmartSlotKind::CoverAny;
	// zero overlap with crew SitAny / StandAny / LieBunkSleep / SitTurretGunner slot queries).
	TArray<FVector> PlacedLowCoverPtsM;
	const auto TryRegisterBoardingLowCover = [&](const FVector& AnchorShipM, const FVector& FacingShip)
	{
		for (const FVector& ExistingM : PlacedLowCoverPtsM)
		{
			if (FVector::DistSquared(ExistingM, AnchorShipM) < (1.25 * 1.25))
			{
				return;
			}
		}
		PlacedLowCoverPtsM.Add(AnchorShipM);
		const FTransform CoverWorldXf = MakeShipSlotWorldTransform(ShipWorldXf, AnchorShipM, FacingShip);
		ShipSmartObjectRegistry.RegisterSitePropInstance(
			ShipSmartSiteKey, SlotBucketId++, ShipSmartPartBoardingCoverLow, CoverWorldXf, /*bModularYMirror=*/false);
	};

	// Low Cover (~1.15 m): bridge/ops/engineering consoles and mess seating tables.
	for (const FShipSmartStationSpec& StationRec : ShipSmartStations)
	{
		TryRegisterBoardingLowCover(StationRec.StandM, StationRec.Faces);
	}
	for (const FSpacePostSpec& MessSeat : ShipKind.Mess)
	{
		TryRegisterBoardingLowCover(MessSeat.AtM, MessSeat.Faces);
	}

	// High Cover (2.25 m >= 1.80 m): armored corridor bulkhead door frames (interior defender + corridor attacker corners).
	for (const FShipSmartDoorSpec& DoorRec : ShipSmartDoors)
	{
		const FString DoorNameLow = DoorRec.Name.ToLower();
		const bool bIsRampOrAirlock = DoorNameLow.Contains(TEXT("ramp")) || DoorNameLow.Contains(TEXT("airlock"));

		// Interior-side defender cover facing into the bulkhead doorway / ramp breach (-DoorRec.Facing).
		const FTransform DefenderCoverXf = MakeShipSlotWorldTransform(ShipWorldXf, DoorRec.AtM, -DoorRec.Facing);
		ShipSmartObjectRegistry.RegisterSitePropInstance(
			ShipSmartSiteKey, SlotBucketId++, ShipSmartPartBoardingCoverHigh, DefenderCoverXf, /*bModularYMirror=*/false);

		// Interior corridor bulkheads also support forward-facing attacker corner peek (+DoorRec.Facing).
		if (!bIsRampOrAirlock)
		{
			const FTransform AttackerCoverXf = MakeShipSlotWorldTransform(ShipWorldXf, DoorRec.AtM, DoorRec.Facing);
			ShipSmartObjectRegistry.RegisterSitePropInstance(
				ShipSmartSiteKey, SlotBucketId++, ShipSmartPartBoardingCoverHigh, AttackerCoverXf, /*bModularYMirror=*/false);
		}
	}
}

void ASpaceShip::SyncSeatedCrewAnimBridge(
	USpaceAnimInstance* InAnim,
	const int32 InStationIndex,
	const FVector& InViewerWorldCm) const
{
	if (!InAnim)
	{
		return;
	}

	const FSpaceShipClass& ShipKind = Class();
	FVector StationSeatM = ShipKind.SeatM;
	FVector StationFaces = FVector::ForwardVector;
	FString StationName;
	FString StationRole;
	bool bPilotHelm = true;

	if (ShipSmartStations.IsValidIndex(InStationIndex))
	{
		const FShipSmartStationSpec& StationRec = ShipSmartStations[InStationIndex];
		StationSeatM = StationRec.SeatM;
		StationFaces = StationRec.Faces;
		StationName = StationRec.Name;
		StationRole = StationRec.Role;
		bPilotHelm = StationRec.bIsPilotHelm;
	}
	else if (InStationIndex > 0 && ShipKind.Posts.IsValidIndex(InStationIndex - 1))
	{
		const FSpacePostSpec& PostSpec = ShipKind.Posts[InStationIndex - 1];
		StationSeatM = PostSpec.bSeat ? PostSpec.SeatM : PostSpec.AtM;
		StationFaces = PostSpec.Faces;
		StationName = PostSpec.Name;
		StationRole = PostSpec.Role;
		bPilotHelm = IsPilotHelmStationRole(PostSpec.Name, PostSpec.Role);
	}
	else if (!ShipSmartStations.IsEmpty())
	{
		const FShipSmartStationSpec& StationRec = ShipSmartStations[0];
		StationSeatM = StationRec.SeatM;
		StationFaces = StationRec.Faces;
		StationName = StationRec.Name;
		StationRole = StationRec.Role;
		bPilotHelm = StationRec.bIsPilotHelm;
	}

	const bool bTurretGunner = IsTurretGunnerStation(StationName, StationRole, ShipKind);
	if (bTurretGunner || (ShipKind.Id==TEXT("wyvern_v7") && StationName==TEXT("copilot") && StationRole==TEXT("navigator")))
	{
		bPilotHelm = false;
	}

	const FVector UpLocal = FVector::UpVector;
	const FVector FwdLocal = FVector(StationFaces.X, StationFaces.Y, 0.0).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
	const FVector RightLocal = FVector::CrossProduct(UpLocal, FwdLocal).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);

	const FVector SeatHipLocalM = StationSeatM + UpLocal * 0.48;
	FVector LeftHandLocalM = FVector::ZeroVector;
	FVector RightHandLocalM = FVector::ZeroVector;
	FVector LookAtLocalM = FVector::ZeroVector;

	if (bTurretGunner)
	{
		// Twin-coupled turret gunner grips (`TurretGrip_L` [0.38,-0.22,0.86] m, `TurretGrip_R` [0.38,+0.22,0.86] m)
		// matching Content/Animation/SmartObjects/combat_cover_and_weapon_stances.json ship_seated_combat_controls.
		LeftHandLocalM = StationSeatM + FwdLocal * 0.38 - RightLocal * 0.22 + UpLocal * 0.86;
		RightHandLocalM = StationSeatM + FwdLocal * 0.38 + RightLocal * 0.22 + UpLocal * 0.86;
		LookAtLocalM = StationSeatM + FwdLocal * 10.0 + UpLocal * 1.34;
	}
	else if (bPilotHelm)
	{
		// HOTAS controls: port throttle quadrant (left hand) & starboard flight stick (right hand);
		// forward sightline cleanly through clear cockpit canopy above twin MFDs.
		LeftHandLocalM = StationSeatM + FwdLocal * 0.40 - RightLocal * 0.28 + UpLocal * 0.74;
		RightHandLocalM = StationSeatM + FwdLocal * 0.44 + RightLocal * 0.26 + UpLocal * 0.76;
		LookAtLocalM = StationSeatM + FwdLocal * 12.0 + UpLocal * 1.38;
	}
	else
	{
		// Engineering / tactical / ops console: dual hands on workstation control deck, gaze on terminal.
		LeftHandLocalM = StationSeatM + FwdLocal * 0.44 - RightLocal * 0.22 + UpLocal * 0.80;
		RightHandLocalM = StationSeatM + FwdLocal * 0.44 + RightLocal * 0.22 + UpLocal * 0.80;
		LookAtLocalM = StationSeatM + FwdLocal * 1.15 + UpLocal * 1.18;
	}

	FSpaceNpcAnimBridgeState& AnimBridge = InAnim->Bridge;
	AnimBridge.bMetaHumanPipelineActive = true;
	AnimBridge.PlanetUpWorld = GetActorUpVector().GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	AnimBridge.DesiredGroundVelLocalCm = FVector2D::ZeroVector;
	AnimBridge.FacingYawDeltaRad = 0.0f;
	AnimBridge.LayerSpec = FSpaceNpcDailySchedule::GetLocomotionLayerSpec(
		(bPilotHelm || bTurretGunner)
			? ESpaceLocomotionOverlay::SeatedPilotPrimary
			: ESpaceLocomotionOverlay::SeatedEngineeringSecondary);

	AnimBridge.bInSmartObjectSlot = true;
	AnimBridge.ActiveSlotKind = bTurretGunner
		? FName(TEXT("sit_turret_gunner"))
		: (bPilotHelm ? SpaceNpcSlotIds::SitPilotHelm() : SpaceNpcSlotIds::SitEngineeringChair());
	AnimBridge.ContextualAnimAssetPath = bTurretGunner
		? TEXT("/Game/Animation/Contextual/CA_Sit_TurretGunner")
		: (bPilotHelm
			? TEXT("/Game/Animation/Contextual/CA_Sit_PilotHelm")
			: TEXT("/Game/Animation/Contextual/CA_Sit_EngineeringStation"));
	AnimBridge.SeatHipTargetWorldCm = FromShipM(SeatHipLocalM);
	AnimBridge.bHasSeatHipTarget = true;
	AnimBridge.LeftHandIKWorldCm = FromShipM(LeftHandLocalM);
	AnimBridge.RightHandIKWorldCm = FromShipM(RightHandLocalM);
	AnimBridge.HandIKAlpha = 1.0f;
	AnimBridge.HeldPropId = NAME_None;

	AnimBridge.LookAtWorldCm = FromShipM(LookAtLocalM);
	AnimBridge.bHasLookAtTarget = true;
	AnimBridge.Mood = ESpaceConversationMood::Neutral;
	AnimBridge.Gesture = ESpaceConversationGesture::IdleListen;
	AnimBridge.bIsSpeaking = false;
	AnimBridge.bYieldingToPlayer = false;
	AnimBridge.ViewerDistanceCm = static_cast<float>(FVector::Dist(AnimBridge.SeatHipTargetWorldCm, InViewerWorldCm));

	// Drive full 6-DOF ship ergonomic HOTAS / Turret / Co-Pilot MFD IK targets onto USpaceAnimInstance
	// so seated MetaHuman pilots, gunners & engineers track live flight controls, rudder pedals, and breathing.
	const FQuat StationRotShip = FRotationMatrix::MakeFromXZ(FwdLocal, UpLocal).ToQuat();
	const FTransform StationInShipXf(StationRotShip, StationSeatM * 100.0, FVector::OneVector);
	const FTransform StationWorldXf = FSpaceShipErgonomicSolver::ComposeStationWorldTransform(GetActorTransform(), StationInShipXf);

	FSpacePilotFlightInputs ErgoInputs;
	ErgoInputs.TimeSec = GetWorld() ? static_cast<float>(GetWorld()->GetTimeSeconds()) : 0.0f;
	ErgoInputs.Roll = FMath::Clamp(static_cast<float>(-TurnRate.X / 1.5), -1.0f, 1.0f);
	ErgoInputs.Pitch = FMath::Clamp(static_cast<float>(-TurnRate.Y / 1.5), -1.0f, 1.0f);
	ErgoInputs.Yaw = FMath::Clamp(static_cast<float>(TurnRate.Z / 1.5), -1.0f, 1.0f);
	ErgoInputs.Throttle = FMath::Clamp(static_cast<float>(bCruise ? Throttle : FMath::Max(Throttle, ThrustNow)), 0.0f, 1.0f);
	if (bTurretGunner)
	{
		FVector2D LiveAimRad = FVector2D::ZeroVector;
		if (Gunner != nullptr && MannedTurret >= 0)
		{
			LiveAimRad = GunnerAim;
		}
		else
		{
			for (int32 TIdx = 0; TIdx < ShipKind.Turrets.Num() && TIdx < TurretAim.Num(); ++TIdx)
			{
				if (StationName.IsEmpty() || ShipKind.Turrets[TIdx].Post == StationName)
				{
					LiveAimRad = TurretAim[TIdx];
					break;
				}
			}
		}
		ErgoInputs.TurretAimYawDeg = FMath::Clamp(static_cast<float>(FMath::RadiansToDegrees(LiveAimRad.X)), -180.0f, 180.0f);
		ErgoInputs.TurretAimPitchDeg = FMath::Clamp(static_cast<float>(FMath::RadiansToDegrees(LiveAimRad.Y)), -15.0f, 75.0f);
	}

	const ESpaceShipStationAnimMode ErgoMode = bTurretGunner
		? ESpaceShipStationAnimMode::TurretGunnerConsole
		: (bPilotHelm ? ESpaceShipStationAnimMode::PilotHotas : ESpaceShipStationAnimMode::CopilotMfdOps);
	FSpaceShipErgonomicSolver CrewSolver;
	const bool bPlayerHelm = bPilotHelm && Pilot && Pilot->Animation() == InAnim;
	FSpaceShipErgonomicSolver& ErgoSolver = bPlayerHelm ? PilotErgonomics : CrewSolver;
	ErgoInputs.bReachingMfdLeft = bPlayerHelm && (MfdPressSec[0] > 0.0 || (WyvernTransfer && WyvernTransfer->Governor.Active));
	ErgoInputs.bReachingMfdRight = bPlayerHelm && MfdPressSec[1] > 0.0;
	FSpaceShipErgonomicPoseTarget ErgoWorldPose = ErgoSolver.EvaluateWorldPose(
		ErgoMode,
		ErgoInputs,
		StationWorldXf,
		bPlayerHelm && GetWorld() ? GetWorld()->GetDeltaSeconds() : 0.0f);
	if (bPlayerHelm)
	{
		// The solver supplies the reaching arc and finger curl. Correct the tip
		// towards the control actually pressed. Keep the wrist clear of the glass.
		if (HasMovingControls())
		{
			MatchWyvernHands(ErgoWorldPose);
		}
		else
		{
			for (int32 Slot = 0; Slot < 2; ++Slot)
			{
				const float Reach = Slot == 0 ? ErgoWorldPose.LeftMfdReachAlpha : ErgoWorldPose.RightMfdReachAlpha;
				const USpaceDiegeticScreenComponent* Mfd = CockpitMfd(Slot);
				if (Reach <= 0.f || !IsValid(Mfd))
				{
					continue;
				}
				const FVector2D Size = Mfd->PhysicalSizeCm();
				const FVector2D UV = MfdPressUV[Slot];
				const FVector Point(6.5, (0.5 - UV.X) * Size.X, (0.5 - UV.Y) * Size.Y - 2.0);
				const FVector Want = Mfd->GetComponentTransform().TransformPosition(Point);
				const FVector Centre = StationWorldXf.TransformPosition(FSpaceShipErgonomicSolver::GetCockpitMfdTouchLocalCm(Slot == 1));
				FVector& Palm = Slot == 0 ? ErgoWorldPose.LeftHandTarget.LocationCm : ErgoWorldPose.RightHandTarget.LocationCm;
				Palm += (Want - Centre) * Reach;
			}
			if (fighter::seat::Moulded(ActiveHullMeshPath))
			{
				fighter::seat::FTouch Touch[2];
				for (int32 Slot = 0; Slot < 2; ++Slot)
				{
					if (const USpaceDiegeticScreenComponent* Mfd = CockpitMfd(Slot); IsValid(Mfd))
					{
						const FVector2D Size = Mfd->PhysicalSizeCm();
						Touch[Slot].bOn = true;
						Touch[Slot].At = Mfd->GetComponentTransform().TransformPosition(FVector(0., (.5 - MfdPressUV[Slot].X) * Size.X, (.5 - MfdPressUV[Slot].Y) * Size.Y));
						Touch[Slot].Out = Mfd->GetForwardVector();
					}
				}
				fighter::seat::Match(ErgoWorldPose, ActiveHullMeshPath, StationWorldXf, Touch);
			}
		}
		if (WyvernTransfer)
		{
			WyvernTransfer->Fit(*this,*InAnim,ErgoWorldPose,bMovingChair);
		}
		else if (bMovingChair)
		{
			SupportPilotHands(*InAnim, ErgoWorldPose);
		}
		AnimBridge.LeftHandIKWorldCm = ErgoWorldPose.LeftHandTarget.LocationCm;
		AnimBridge.RightHandIKWorldCm = ErgoWorldPose.RightHandTarget.LocationCm;
	}
	static const bool bPriorManner = FParse::Param(FCommandLine::Get(), TEXT("PriorSeatLife"));
	if (!bPlayerHelm && !bTurretGunner && !InAnim->bIsPlayerControlled && !bPriorManner && GetWorld())
	{
		// Somebody on a long watch. (By the clock: this may be asked for more than once in a frame.)
		using namespace SpaceSeatedLife;
		const double Clock = GetWorld()->GetTimeSeconds();
		if (InAnim->SeatedLifeAt < 0.) { InAnim->SeatedLife = FLife(InAnim->GetUniqueID()); InAnim->SeatedLifeAt = Clock; }
		double FoeCm = 0.;
		FInput Now;
		Now.Pilot = !bPilotHelm && HasPilot();
		Now.Alert = Battle && !IsLanded() && Battle->Nearest(GetActorLocation(), &FoeCm) && FoeCm < 2.e6;
		const FPose Manner = InAnim->SeatedLife.Step(Clock - InAnim->SeatedLifeAt, Now);
		InAnim->SeatedLifeAt = Clock;
		// At the helm it is mostly the way ahead and now and then the glass; at any other station the other way about.
		const bool bAhead = Manner.Look == (bPilotHelm ? ELook::Screen : ELook::Window);
		const FVector Look = Manner.Look == ELook::Pilot ? ShipKind.SeatM + UpLocal*1.25
			: bAhead ? StationSeatM + FwdLocal*12. + RightLocal*(4.6*Manner.U) + UpLocal*(1.38 + 1.5*Manner.V)
			: StationSeatM + FwdLocal*.95 + RightLocal*(.34*Manner.U) + UpLocal*(.98 + .13*Manner.V);
		AnimBridge.LookAtWorldCm = ErgoWorldPose.HeadLookTarget = FromShipM(Look);
		const double Lean = (bPilotHelm ? 2.2 : 3.4)*Manner.Lean - 1.3*Manner.Sigh;
		ErgoWorldPose.SpineBreathPitchDeg += static_cast<float>(Lean);
		ErgoWorldPose.SpineCounterLeanRollDeg += static_cast<float>((bPilotHelm ? 1.8 : 3.6)*Manner.Roll);
		ErgoWorldPose.HeadTiltOffset.Pitch += .6*Lean;
		ErgoWorldPose.HeadTiltOffset.Roll -= (bPilotHelm ? .9 : 1.9)*Manner.Roll;
	}
	InAnim->SetShipErgonomicPose(ErgoWorldPose);
}

void ASpaceShip::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (WyvernCabin.IsValid()) { WyvernCabin->RetireKit(); }
	if (ShipSmartSiteKey != NAME_None)
	{
		ShipSmartObjectRegistry.UnregisterSite(ShipSmartSiteKey);
	}
	StopWyvernSound();
	DestroyCockpitMfds();
	Super::EndPlay(EndPlayReason);
}

void ASpaceShip::DestroyCockpitMfds()
{
	ResetCockpitInput();
	for (USpaceDiegeticScreenComponent* OldMfd : CockpitMfds)
	{
		if (IsValid(OldMfd))
		{
			FSpaceDiegeticScreenPool::Get().Release(OldMfd);
			OldMfd->DestroyComponent();
		}
	}
	CockpitMfds.Reset();
}

void ASpaceShip::ResetCockpitInput()
{
	if (WyvernTransfer)
	{
		for (auto& Hand : WyvernTransfer->Hands) { Hand.Cancel(); }
		WyvernTransfer->Cooling={};
		WyvernTransfer->Turning={};
		WyvernTransfer->Governor={};
		WyvernTransfer->StopCentring();
		for (USpaceDiegeticScreenComponent* Display : CockpitMfds)
		{
			if (IsValid(Display)) { Display->AdvanceMfdApproach(-1.); }
		}
	}
	if (USpaceDiegeticScreenComponent* Mfd = CockpitMfd(FocusedMfdSlot); IsValid(Mfd))
	{
		Mfd->ClearHover();
		Mfd->SetFocused(false);
	}
	FocusedMfdSlot = INDEX_NONE;
	bInspectingDash = false;
	CoolingTouchSlot = INDEX_NONE;
	MfdPressSec[0] = MfdPressSec[1] = 0.0;
	WindowQueued[0] = WindowQueued[1] = false;
	FocusedSwitch = PendingSwitch = TouchedSwitch[0] = TouchedSwitch[1] = INDEX_NONE;
	PilotErgonomics.ResetBlendState();
}

void ASpaceShip::TickCockpitInput(const FCommands& Commands, const double Dt)
{
	for (int32 Slot=0; Slot<UE_ARRAY_COUNT(MfdPressSec); ++Slot)
	{
		const double Before = MfdPressSec[Slot];
		MfdPressSec[Slot] = FMath::Max(Before - Dt, 0.0);
		if (Before>0. && !Commands.bLeave)
		{
			if (TouchedSwitch[Slot]==INDEX_NONE) { MoveScreenTouch(Slot,Before,MfdPressSec[Slot]); }
			else { MoveWindowSwitch(Slot,Before,MfdPressSec[Slot]); }
			if (WyvernTransfer && MfdPressSec[Slot]<=0.)
			{
				// A repeated detent keeps this glove on the same key.
				// A different target waits for a full return to the grip.
				auto& Hand=WyvernTransfer->Hands[Slot];
				if (Hand.Active.Key!=INDEX_NONE && Hand.bApplied && Hand.Waiting.Key==Hand.Active.Key)
				{
					BeginWyvernContact(Slot,true);
				}
			}
		}
		if (WyvernFaceplate)
		{
			if (auto* Display=CockpitMfd(Slot); IsValid(Display) && Display->MfdApproach()>=0.)
			{
				const double Age=wyvern::helm::TouchStroke::Duration-MfdPressSec[Slot];
				const bool bApproach=TouchedSwitch[Slot]==INDEX_NONE && !Commands.bLeave
					&& Age<wyvern::helm::TouchStroke::Contact;
				Display->AdvanceMfdApproach(bApproach ? Age/wyvern::helm::TouchStroke::Contact : -1.);
			}
		}
		if (CoolingTouchSlot==Slot && (Commands.bLeave || TouchedSwitch[Slot]!=INDEX_NONE || MfdPressSec[Slot]<=0.))
		{
			if (WyvernTransfer) { WyvernTransfer->Cooling={}; }
			CoolingTouchSlot=INDEX_NONE;
		}
	}
	int32 Hit = INDEX_NONE;
	FocusedSwitch = INDEX_NONE;
	FVector2D HitUV = FVector2D::ZeroVector;
	const bool bInspect = Commands.bLook && Pilot && !Gunner && !Commands.bLeave && !IsSeatTransitioning()
		&& (!WyvernTransfer || CanTouchWyvernPanel(Commands))
		&& !bThirdPersonCamera && ThirdPersonCameraBlend01 < 0.005f && Jump == EJump::None
		&& !bMapOpen && !bTacticalMap && !bHoldDisplays && !IsHidden() && !CockpitMfds.IsEmpty();
	if (bInspect)
	{
		// CalcCamera runs after simulation. Use that same frame's local eye,
		// including acceleration and buffet, instead of the previous Eye transform.
		const FTransform CockpitPose = CockpitViewLocal() * GetActorTransform();
		const FVector Origin = CockpitPose.GetLocation();
		const FVector Ray = CockpitPose.GetRotation().GetForwardVector();
		double NearestCm = 150.0;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const USpaceDiegeticScreenComponent* Screen = CockpitMfd(Index);
			double DistanceCm = 0.0;
			FVector2D UV;
			if (IsValid(Screen) && Screen->IsRegistered() && Screen->IntersectRay(Origin, Ray, UV, DistanceCm, NearestCm))
			{
				NearestCm = DistanceCm;
				Hit = Index;
				HitUV = UV;
			}
		}
		if (HasMovingControls())
		{
			PickWyvernSwitch(Origin, Ray, NearestCm, Commands.bPanelClick);
			if (FocusedSwitch != INDEX_NONE)
			{
				Hit = INDEX_NONE;
			}
		}
	}
	if (WyvernFaceplate && WyvernTransfer) { InspectWyvernDial(Commands); }
	bInspectingDash = Hit != INDEX_NONE || FocusedSwitch != INDEX_NONE || (bInspect && Head.Y < -0.23 && FMath::Abs(Head.X) < 1.2 && PilotGlance()<.18);
	if (FocusedMfdSlot != Hit)
	{
		if (USpaceDiegeticScreenComponent* Previous = CockpitMfd(FocusedMfdSlot); IsValid(Previous))
		{
			Previous->ClearHover();
			Previous->SetFocused(false);
		}
		FocusedMfdSlot = Hit;
	}
	USpaceDiegeticScreenComponent* Screen = CockpitMfd(Hit);
	if (!IsValid(Screen))
	{
		return;
	}
	Screen->SetFocused(true);
	// HoverAtUV dirties the whole render target. The cursor itself is a HUD
	// overlay, so repaint the screen only on entering/leaving a live control.
	const TArray<FSpaceScreenButton>& Buttons = Screen->Buttons();
	const FString* HoverId = nullptr;
	if (Screen->IsPowered())
	{
		for (int32 i = Buttons.Num() - 1; i >= 0; --i)
		{
			if (Buttons[i].bEnabled && Buttons[i].RectUV.IsInside(HitUV))
			{
				HoverId = &Buttons[i].Id;
				break;
			}
		}
	}
	if (!Screen->HasHover() || Commands.bPanelClick
		|| (HoverId ? *HoverId != Screen->HoveredButtonId() : !Screen->HoveredButtonId().IsEmpty()))
	{
		Screen->HoverAtUV(HitUV);
	}
	if (!Commands.bPanelClick) { return; }
	const bool bTouch = HasMovingControls() && Hit<UE_ARRAY_COUNT(MfdPressSec);
	const bool bCooling = bTouch && Screen->HoveredButtonId()==TEXT("mfd_heat_rapid");
	if (bCooling && CoolingTouchSlot!=INDEX_NONE) { return; }
	FString Clicked;
	// The two panels control one pump. Queue one deliberate change and
	// commit it on glove contact. Page navigation and the emergency vent
	// remain immediate even while the hand is in motion.
	if (bCooling || Screen->ClickAtUV(HitUV, &Clicked))
	{
		if (Hit < UE_ARRAY_COUNT(MfdPressSec))
		{
			if (WyvernTransfer) { WyvernTransfer->Hands[Hit].Cancel(); }
			if (bCooling)
			{
				CoolingTouchSlot = Hit;
				if (WyvernTransfer)
				{
					WyvernTransfer->Cooling.Operator=Pilot.Get();
					WyvernTransfer->Cooling.Panel=Screen;
				}
			}
			else if (CoolingTouchSlot==Hit)
			{
				CoolingTouchSlot = INDEX_NONE;
				if (WyvernTransfer) { WyvernTransfer->Cooling={}; }
			}
			MfdPressSec[Hit] = bTouch ? wyvern::helm::TouchStroke::Duration : .31;
			MfdPressUV[Hit] = HitUV;
			if (WyvernFaceplate && bTouch)
			{
				Screen->BeginMfdApproach(bCooling ? TEXT("mfd_heat_rapid") : Clicked,HitUV);
			}
			TouchedSwitch[Hit] = INDEX_NONE;
			WindowQueued[Hit] = false;
		}
		UE_LOG(LogTemp, Verbose, TEXT("[Helm] screen=%d action=%s"), Hit, bCooling ? TEXT("arm_cooling") : *Clicked);
	}
}

void ASpaceShip::RefreshCockpitMfdTelemetry()
{
	if (CockpitMfds.IsEmpty())
	{
		return;
	}
	const FSpaceMfdTelemetry LiveTel = MakeLiveShipMfdTelemetry(*this);
	for (USpaceDiegeticScreenComponent* MfdComp : CockpitMfds)
	{
		if (IsValid(MfdComp))
		{
			MfdComp->UpdateMfdTelemetry(LiveTel);
		}
	}
}

FVector ASpaceShip::ResolveMfdViewerWorldCm() const
{
	// (From outside, wherever the picture is really taken from: the chase eye may be elsewhere.)
	if (Pilot != nullptr && IsValid(Eye) && !bThirdPersonCamera)
	{
		return Eye->GetComponentLocation();
	}
	if (const UWorld* WorldPtr = GetWorld())
	{
		if (const APlayerController* PC = WorldPtr->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager)
			{
				return PC->PlayerCameraManager->GetCameraLocation();
			}
			if (const APawn* PlayerPawn = PC->GetPawn())
			{
				return PlayerPawn->GetActorLocation();
			}
		}
	}
	return GetActorLocation() + FVector(1.0e6, 0.0, 0.0);
}

void ASpaceShip::BuildCockpitMfds()
{
	DestroyCockpitMfds();
	if (bShell || !Frame)
	{
		return;
	}

	FVector SecondEyeCm;
	const int32 Screens = shrike::SecondEye(ActiveHullMeshPath, SecondEyeCm) ? 4 : 2;
	const FSpaceMfdTelemetry InitTel = MakeLiveShipMfdTelemetry(*this);
	const TWeakObjectPtr<ASpaceShip> WeakShip(this);

	// (The pilot's two first; then those of the second seat.)
	const ESpaceMfdPage DefaultPages[4] = {ESpaceMfdPage::Power, ESpaceMfdPage::SelfStatus, ESpaceMfdPage::Target, ESpaceMfdPage::Power};
	CockpitMfds.Reserve(Screens);
	using FGlass = wyvern::helm::Glass;
	const bool bLarge = bWyvernRefit && WyvernConsole && wyvern2::LargeGlass();
	if (bWyvernRefit) { FGlass::bLarge = bLarge; }
	const bool bLargePair = shrike::LargeGlass(ActiveHullMeshPath);

	for (int32 MfdSlotIdx = 0; MfdSlotIdx < Screens; ++MfdSlotIdx)
	{
		const FVector HelmEyeLocalCm = MfdSlotIdx < 2 ? Class().EyeM * 100.0 : SecondEyeCm;
		USpaceDiegeticScreenComponent* MfdComp = NewObject<USpaceDiegeticScreenComponent>(this);
		if (!MfdComp)
		{
			continue;
		}
		const double SideSign = (MfdSlotIdx % 2 == 0) ? -1.0 : 1.0;
		// Forward +0.66 m, Right +/-0.23 m, Down -0.25 m from pilot eye -> clears baked dash housings with 0% canopy sightline occlusion.
		const FVector MfdPosLocalCm = HelmEyeLocalCm + FVector(66.0, SideSign * 23.0, -25.0);
		const FVector ToEyeDir = (HelmEyeLocalCm - MfdPosLocalCm).GetSafeNormal();
		const FQuat MfdQuat = FRotationMatrix::MakeFromXZ(ToEyeDir, FVector::UpVector).ToQuat();

		MfdComp->SetupAttachment(bWyvernRefit && WyvernConsole ? WyvernConsole.Get() : Frame.Get());
		MfdComp->SetMobility(EComponentMobility::Movable);
		FTransform Usual(MfdQuat, MfdPosLocalCm, FVector::OneVector);
		if (bLargePair) { Usual.SetLocation(Usual.TransformPosition(FVector(0., -SideSign*shrike::LargeOutCm, -shrike::LargeDownCm))); }
		MfdComp->SetRelativeTransform(shrike::IsFresh(ActiveHullMeshPath) ? shrike::Screen(Usual, HelmEyeLocalCm) : Usual);
		if (bLarge) { MfdComp->SetRelativeLocation(Usual.TransformPosition(FVector(0., -SideSign*FGlass::OutCm, -FGlass::DownCm))); }
		MfdComp->RegisterComponent();

		// Physical size 34 x 22 cm, 768 x 480 px logical budget (ConfigureShipMfd aligns canvas to RenderInteractiveMfd).
		MfdComp->InitializeScreen(bLarge ? FVector2D(FGlass::WideCm, FGlass::HighCm) : bLargePair ? FVector2D(shrike::LargeWideCm, shrike::LargeHighCm) : FVector2D(34.0, 22.0), FIntPoint(768, 480), ESpaceDiegeticScreenKind::ShipMfd);

		FSpaceMfdCommands MfdCmds;
		MfdCmds.SetPowerPlant = [WeakShip](const bool bOn)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->SetPowerPlantOnline(bOn);
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetEngines = [WeakShip](const bool bOn)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->SetEnginesOnline(bOn);
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetShields = [WeakShip](const bool bOn)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->SetShieldsOnline(bOn);
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetWeapons = [WeakShip](const bool bOn)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->SetWeaponsOnline(bOn);
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetPowerTriangle = [WeakShip](const int32 EngPips, const int32 WepPips, const int32 ShdPips)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->SetPowerTriangle(EngPips, WepPips, ShdPips);
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.BoostShieldFace = [WeakShip](const int32 FaceIdx)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->BoostShieldFace(FaceIdx);
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetTurretAiMode = [WeakShip](const bool bAiMode)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->Gunnery = bAiMode ? ASpaceShip::EGunnery::AtWill : ASpaceShip::EGunnery::HoldFire;
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.EmergencyVentHeat = [WeakShip]()
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->TriggerEmergencyHeatVent();
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetRapidCooling = [WeakShip](const bool bActive)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get()) { ShipPtr->SetRapidCooling(bActive); }
		};
		MfdCmds.SetGear = [WeakShip](const bool bDown)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->SetGear(bDown);
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetRamp = [WeakShip](const bool bOpen)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->SetRamp(bOpen);
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetDoorsLocked = [WeakShip](const bool bLocked)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->SetDoorsLocked(bLocked);
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetLightChannel = [WeakShip](const ESpaceShipLightChannel Channel, const int32 Mode)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->SetLightChannel(static_cast<int32>(Channel), Mode);
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetCanopyHeater = [WeakShip](bool bOn)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get(); ShipPtr && ShipPtr->WyvernGlass.IsValid())
			{
				ShipPtr->WyvernGlass->Pane.SetHeater(bOn,ShipPtr->IsPowerPlantOnline() && !ShipPtr->IsWrecked());
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.RequestLandingPad = [WeakShip]()
		{
			if (ASpaceShip* Captained = WeakShip.Get())
			{
				Captained->RequestLanding();
				Captained->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.RequestTakeoff = [WeakShip]()
		{
			if (ASpaceShip* Captained = WeakShip.Get())
			{
				Captained->RequestDeparture();
				Captained->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.CycleContact = [WeakShip]()
		{
			if (ASpaceShip* Captained = WeakShip.Get())
			{
				Captained->SelectRadioContact();
				Captained->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.ScanTarget = [WeakShip]()
		{
			if (ASpaceShip* Captained = WeakShip.Get())
			{
				Captained->ReadTransponder();
				Captained->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.HailTarget = [WeakShip]()
		{
			if (ASpaceShip* Captained = WeakShip.Get())
			{
				Captained->bMfdHail = Captained->HasPilot() && Captained->IsPowerPlantOnline();
			}
		};
		MfdCmds.SpoolJump = [WeakShip]()
		{
			if (ASpaceShip* Captained = WeakShip.Get())
			{
				Captained->bMfdJump = Captained->HasPilot() && Captained->IsPowerPlantOnline();
			}
		};
		MfdCmds.SetFlightCourse = [WeakShip](const bool bStart)
		{
			if (ASpaceShip* Captained = WeakShip.Get())
			{
				Captained->SetFlightCourse(bStart);
				Captained->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.SetReturnGuidance = [WeakShip](const bool bEnable)
		{
			if (ASpaceShip* Captained = WeakShip.Get())
			{
				Captained->SetReturnGuidance(bEnable);
				Captained->RefreshCockpitMfdTelemetry();
			}
		};
		MfdCmds.CycleCourseGuide = [WeakShip](const bool bTrace)
		{
			ASpaceShip* Captained = WeakShip.Get();
			if (!Captained || !Captained->HasPilot() || !Captained->Circuit || Captained->Circuit->InSurvey()) { return; }
			auto& Recorder = Captained->Circuit->Recorder;
			if (bTrace) { Recorder.NextTrace(); }
			else { Recorder.NextAid(); }
			Captained->RefreshCockpitMfdTelemetry();
		};
		MfdCmds.SetCoupledFlight = [WeakShip](const bool bCoupled)
		{
			if (ASpaceShip* ShipPtr = WeakShip.Get())
			{
				ShipPtr->bDecoupled = !bCoupled;
				ShipPtr->RefreshCockpitMfdTelemetry();
			}
		};

		MfdComp->ConfigureShipMfd(MfdSlotIdx, DefaultPages[MfdSlotIdx], InitTel, MoveTemp(MfdCmds));
		CockpitMfds.Add(MfdComp);
	}
}

void ASpaceShip::TickCockpitMfds(const float DeltaSeconds, const FVector& ViewerWorldCm)
{
	if (CockpitMfds.IsEmpty() || bHoldDisplays)
	{
		return;
	}
	if (IsHidden())
	{
		for (USpaceDiegeticScreenComponent* MfdComp : CockpitMfds)
		{
			if (IsValid(MfdComp) && MfdComp->HasLeasedRenderTarget())
			{
				FSpaceDiegeticScreenPool::Get().Release(MfdComp);
				MfdComp->NotifyPoolEvicted();
			}
		}
		return;
	}
	constexpr double MaxMfdWakeDistSqCm = 2000.0 * 2000.0; // 20 m sleeping cutoff
	bool bAnyNear = false;
	bool bAnyLeased = false;
	for (const TObjectPtr<USpaceDiegeticScreenComponent>& MfdComp : CockpitMfds)
	{
		if (IsValid(MfdComp))
		{
			if (FVector::DistSquared(MfdComp->GetComponentLocation(), ViewerWorldCm) <= MaxMfdWakeDistSqCm)
			{
				bAnyNear = true;
			}
			if (MfdComp->HasLeasedRenderTarget())
			{
				bAnyLeased = true;
			}
		}
	}
	if (!bAnyNear && !bAnyLeased)
	{
		return;
	}

	CockpitMfdSyncAccumSec += FMath::Max(static_cast<double>(DeltaSeconds), 0.0);
	const bool bSyncTelemetry = bAnyNear && (CockpitMfdSyncAccumSec >= 0.25 || DeltaSeconds <= 0.0f);
	if (CockpitMfdSyncAccumSec >= 0.25)
	{
		CockpitMfdSyncAccumSec = 0.0;
	}

	TOptional<FSpaceMfdTelemetry> LiveTel;
	if (bSyncTelemetry)
	{
		LiveTel = MakeLiveShipMfdTelemetry(*this);
	}
	for (USpaceDiegeticScreenComponent* MfdComp : CockpitMfds)
	{
		if (IsValid(MfdComp))
		{
			if (LiveTel.IsSet())
			{
				MfdComp->UpdateMfdTelemetry(LiveTel.GetValue());
			}
			MfdComp->TickScreen(static_cast<double>(DeltaSeconds), ViewerWorldCm);
		}
	}
}

void ASpaceShip::DrawDisplays()
{
	bDrawAllDisplays = true;
	for (int32 Index = 0; Index < Displays.Num(); ++Index)
	{
		NextDisplay = Index;
		TickDisplays();
	}
	bDrawAllDisplays = false;
}

void ASpaceShip::TickDisplays()
{
	// One display a frame, turn and turn about: instruments do not need to be any quicker.
	if (Displays.IsEmpty() || !System || bHoldDisplays)
	{
		return;
	}
	// With nobody in the seat the dash is switched off: its screens go black once, and are not drawn again until
	// someone sits down.
	if (!Pilot && !bDrawAllDisplays)
	{
		if (!bDisplaysDark)
		{
			for (UTextureRenderTarget2D* Each : Displays)
			{
				if (Each)
				{
					UKismetRenderingLibrary::ClearRenderTarget2D(this, Each, FLinearColor::Black);
				}
			}
			bDisplaysDark = true;
		}
		return;
	}
	bDisplaysDark = false;
	// In 3rd-person chase view interior dash canvases are not visible; in 1P cockpit throttle to ~6.7 Hz
	// (matching CockpitMfds) so deferred FCanvas RT flushes never stall the RenderThread on every frame.
	if (!bDrawAllDisplays)
	{
		if (bThirdPersonCamera)
		{
			return;
		}
		static double LastDisplayDrawSec = 0.0;
		const double NowSec = FPlatformTime::Seconds();
		if (NowSec - LastDisplayDrawSec < 0.15)
		{
			return;
		}
		LastDisplayDrawSec = NowSec;
	}
	const int32 Index = NextDisplay % Displays.Num();
	NextDisplay = (NextDisplay + 1) % Displays.Num();
	UTextureRenderTarget2D* Picture = Displays[Index];
	if (!Picture)
	{
		return;
	}
	// The engine's own way of drawing onto a picture (BeginDrawCanvasToRenderTarget) sends every line and letter to
	// the graphics card as a job of its own, each reading and writing the whole picture: a display is some hundreds
	// of them, and cost more than the rest of the frame together. Here the same drawing is gathered first and sent
	// as one, in the same order, so it comes out the same.
	UWorld* World = GetWorld();
	FTextureRenderTargetResource* Resource = Picture->GameThread_GetRenderTargetResource();
	if (!World || !Resource || !FApp::CanEverRender())
	{
		return;
	}
	World->FlushDeferredParameterCollectionInstanceUpdates();
	ENQUEUE_RENDER_COMMAND(SpaceDisplayBegin)([Resource](FRHICommandListImmediate& RHICmdList)
	{
		Resource->FlushDeferredResourceUpdate(RHICmdList);
	});
	UCanvas* Canvas = World->GetCanvasForRenderingToTarget();
	FCanvas Drawing(Resource, nullptr, World, World->GetFeatureLevel(), FCanvas::CDM_DeferDrawing);
	Canvas->Init(Picture->SizeX, Picture->SizeY, nullptr, &Drawing);
	{
		const FSpacePaint Paint(Canvas, static_cast<float>(Picture->SizeX) / SpaceInstruments::DisplayW);
		SpaceInstruments::Display(Paint, *this, Index);
	}
	Drawing.Flush_GameThread(true);
	Canvas->Canvas = nullptr;
	ENQUEUE_RENDER_COMMAND(SpaceDisplayEnd)([Resource](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture* RtTex = Resource->GetRenderTargetTexture();
		FRHITexture* SrvTex = Resource->TextureRHI;
		// Match UE 5.8 EndDrawCanvasToRenderTarget. Canvas RDG handles MSAA
		// and may already have returned a shared texture to shader access.
		if (RtTex && SrvTex && !RtTex->GetDesc().IsMultisample())
		{
			TransitionAndCopyTexture(RHICmdList, RtTex, SrvTex, {});
		}
	});
}

// --- guns ----------------------------------------------------------------------------------

void ASpaceShip::BuildGuns()
{
	if (BoltMeshes)
	{
		return;
	}
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_Prop.M_Prop"));
	const auto Glowing = [this, Base](UInstancedStaticMeshComponent* Shapes, const FLinearColor& Glow)
	{
		if (Base)
		{
			UMaterialInstanceDynamic* Look = UMaterialInstanceDynamic::Create(Base, Shapes);
			Look->SetVectorParameterValue(TEXT("Color"), FLinearColor::Black);
			Look->SetVectorParameterValue(TEXT("Glow"), Glow);
			Shapes->SetMaterial(0, Look);
		}
	};
	const auto Shapes = [this](const TCHAR* MeshPath)
	{
		UInstancedStaticMeshComponent* Out = NewObject<UInstancedStaticMeshComponent>(this);
		Out->SetupAttachment(Frame);
		Out->SetMobility(EComponentMobility::Movable);
		// The shots are things in the world, not parts of the ship: they do not turn with it.
		Out->SetUsingAbsoluteLocation(true);
		Out->SetUsingAbsoluteRotation(true);
		Out->SetUsingAbsoluteScale(true);
		Out->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, MeshPath));
		Out->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Out->SetCastShadow(false);
		Out->RegisterComponent();
		return Out;
	};
	BoltMeshes = Shapes(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	BurstMeshes = Shapes(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	// (Glows are in nits and far above real ones: the camera is exposed for daylight.)
	Glowing(BoltMeshes, FLinearColor(2600000.f, 900000.f, 160000.f));
	Glowing(BurstMeshes, FLinearColor(700000.f, 330000.f, 90000.f));

	const auto Lamp = [this](const FLinearColor& Colour, const float Radius)
	{
		UPointLightComponent* Out = NewObject<UPointLightComponent>(this);
		Out->SetupAttachment(Frame);
		Out->SetUsingAbsoluteLocation(true);
		Out->SetIntensityUnits(ELightUnits::Lumens);
		Out->SetIntensity(0.f);
		Out->SetLightColor(Colour);
		Out->SetAttenuationRadius(Radius);
		Out->SetCastShadows(false);
		Out->RegisterComponent();
		return Out;
	};
	Beam = NewObject<UStaticMeshComponent>(this);
	Beam->SetupAttachment(Frame);
	Beam->SetUsingAbsoluteLocation(true);
	Beam->SetUsingAbsoluteRotation(true);
	Beam->SetUsingAbsoluteScale(true);
	Beam->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")));
	Beam->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Beam->SetCastShadow(false);
	Beam->SetVisibility(false);
	Beam->RegisterComponent();
	if (Base)
	{
		UMaterialInstanceDynamic* Hot = UMaterialInstanceDynamic::Create(Base, Beam);
		Hot->SetVectorParameterValue(TEXT("Color"), FLinearColor::Black);
		Hot->SetVectorParameterValue(TEXT("Glow"), FLinearColor(400000.f, 1800000.f, 900000.f));
		Beam->SetMaterial(0, Hot);
	}
	BurstLight = Lamp(FLinearColor(1.f, 0.6f, 0.25f), 6000.f);
	MuzzleLight = Lamp(FLinearColor(1.f, 0.55f, 0.2f), 900.f);
}

void ASpaceShip::TickGuns(const FCommands& Commands, const float DeltaSeconds)
{
	if (!BoltMeshes)
	{
		return;
	}
	const planet::TerrainModel& Terrain = Planet->Terrain();

	// Firing: the two guns turn about, each shot drawn from the capacitor and warming the barrels.
	GunCooldown = FMath::Max(GunCooldown - DeltaSeconds, -0.05);
	const bool bTrigger = Pilot && bPowerPlantOnline && bWeaponsOnline && Commands.bFire && Jump == EJump::None && !bMapOpen && !bCruise && GunHeat < 1.0;
	const bool bFiring = bTrigger && !bMineMode;
	const int32 Store = Systems.BayOf(ESpaceBay::Capacitor);
	const double Draw = ShotCharge / (Store >= 0 && Systems.Bays()[Store].IsFitted() ? FMath::Square(SpaceItems::Type(Systems.Bays()[Store].Item).Power) : 1.0);
	bFiredLately = bTrigger;
	// (Guns and the mining laser light her up for others to see a while after.)
	SinceFiredS = bTrigger ? 0.0 : SinceFiredS + DeltaSeconds;
	SinceBurnS = Commands.bBurn && Pilot ? 0.0 : SinceBurnS + DeltaSeconds;
	double Flare = 0.0;

	// The mining laser: a beam from under the nose, as far as a kilometre and a half. Held on a
	// rock it cuts ore loose and the hold takes it in.
	MineName.Reset();
	MineLeft = 0.0;
	bool bBeam = false;
	if (bTrigger && bMineMode && Beam)
	{
		const FVector From = FromShipM(FVector(8.6, 0.0, -0.74));
		const FVector Way = GetActorForwardVector();
		FVector End = From + Way * 150000.0;
		FCollisionQueryParams Sight(FName(TEXT("ShipLaser")), false, this);
		FHitResult Cut;
		if (GetWorld()->LineTraceSingleByChannel(Cut, From, End, ECC_Visibility, Sight))
		{
			End = Cut.ImpactPoint;
			if (ASpaceRocks* Rocks = Cast<ASpaceRocks>(Cut.GetActor()))
			{
				ESpaceGood Which = ESpaceGood::Ferrite;
				const double Won = Rocks->Cut(Cut.GetComponent(), Cut.Item, 0.4 * (1.0 + 0.05 * PilotMining) * DeltaSeconds, Which, MineLeft);
				Mined[static_cast<int32>(Which)] += Won;
				MineName = FSpaceEconomy::Good(Which).Name;
			}
			else if (ISpaceDamageable* Burnt = Cast<ISpaceDamageable>(Cut.GetActor()))
			{
				Burnt->TakeHit(14.0 * DeltaSeconds, Cut.ImpactPoint, this); // it is no weapon, but it is hot
			}
		}
		GunHeat += 0.09 * DeltaSeconds + 0.22 * DeltaSeconds; // (cooling takes 0.22 a second off again: it climbs slowly)
		bBeam = true;
		const double Long = FVector::Dist(From, End);
		(void)Long;
		if (ASpaceEffects* Show = ASpaceEffects::Get(this))
		{
			Show->Beam(From, End, 14.0, FLinearColor(60000.f, 420000.f, 230000.f));
		}
	}

	// A gunner works the turret alone: at whatever hostile ship is in reach, wherever it is.
	TurretClock -= DeltaSeconds;
	TickTurrets(DeltaSeconds);
	if (GunnerSkill > 0 && Class().Turrets.IsEmpty() && Battle && Pilot && Jump == EJump::None && TurretClock <= 0.0)
	{
		double Far = 0.0;
		if (const ASpaceRaider* Mark = Battle->Nearest(GetActorLocation(), &Far))
		{
			if (Far < 160000.0)
			{
				TurretClock = 0.62 - 0.12 * GunnerSkill;
				const FVector Muzzle = FromShipM(FVector(8.3, 0.0, -0.95));
				const FVector Way = (LeadOn(*Mark) - Muzzle).GetSafeNormal();
				// The better the gunner, the tighter the shooting.
				const FVector Spread = FVector(FMath::FRandRange(-1.0, 1.0), FMath::FRandRange(-1.0, 1.0), FMath::FRandRange(-1.0, 1.0)) * (0.022 - 0.005 * GunnerSkill);
				Battle->Fire(this, Muzzle, VelocityCm + (Way + Spread).GetSafeNormal() * BoltSpeedCm, 8.0);
			}
		}
	}

	while (bFiring && GunCooldown <= 0.0 && Charge >= Draw)
	{
		// Each muzzle is a gun in a bay of its own: one that is dead does not fire, and the others carry on.
		const TArray<FVector>& MuzzlesM = Class().Muzzles;
		if (MuzzlesM.IsEmpty())
		{
			break;
		}
		NextMuzzle = NextMuzzle % MuzzlesM.Num();
		const int32 Gun = Systems.BayOf(ESpaceBay::Gun, NextMuzzle);
		const FVector Muzzle = FromShipM(MuzzlesM[NextMuzzle]);
		NextMuzzle = (NextMuzzle + 1) % MuzzlesM.Num();
		if (Gun >= 0 && Systems.RatingOf(Gun) <= 0.0)
		{
			GunCooldown += ShotGapSeconds;
			continue;
		}
		// Straight ahead, to cross where the guns are set; or, with a locked ship close enough to the nose, at where it will be.
		FVector Aim = Eye->GetComponentLocation() + GetActorForwardVector() * ConvergeCm;
		GunsBear(&Aim);
		FBolt Bolt;
		Bolt.AtCm = Muzzle;
		Bolt.VelocityCm = VelocityCm + (Aim - Muzzle).GetSafeNormal() * BoltSpeedCm;
		Bolts.Add(Bolt);
		Charge -= Draw;
		GunHeat += 0.011;
		GunCooldown += ShotGapSeconds;
		PilotHead.Thump(Shots % 2 ? 1.0 : -1.0, 1.0);
		++Shots;
		Flare = 1.0;
		MuzzleLight->SetWorldLocation(Muzzle);
		if (ASpaceEffects* Show = ASpaceEffects::Get(this))
		{
			Show->Flash(Muzzle, 170.0, FLinearColor(400000.f, 190000.f, 40000.f), 0.05, VelocityCm);
		}
	}
	MuzzleLight->SetIntensity(static_cast<float>(Flare * 600000.0));

	// Flight: each bolt goes straight until it meets something solid or the ground, or fades.
	FCollisionQueryParams Query(FName(TEXT("ShipBolt")), false, this);
	if (Pilot)
	{
		Query.AddIgnoredActor(Pilot);
	}
	for (int32 Index = Bolts.Num() - 1; Index >= 0; --Index)
	{
		FBolt& Bolt = Bolts[Index];
		const FVector Next = Bolt.AtCm + Bolt.VelocityCm * DeltaSeconds;
		Bolt.Age += DeltaSeconds;
		FHitResult Hit;
		bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Bolt.AtCm, Next, ECC_Visibility, Query);
		FVector At = Hit.ImpactPoint;
		if (!bHit)
		{
			// Far ground is drawn but is not solid; the planet's own shape is asked instead.
			const planet::Vec3d P = Planet->ToPlanetM(Next);
			const planet::Vec3d Up = planet::normalized(P);
			if (planet::length(P) < Terrain.radiusM() * 1.02 && planet::length(P) < Terrain.radiusM() + spaceflight::SurfaceHeightM(*Planet, Up))
			{
				bHit = true;
				At = Next;
			}
		}
		else if (ISpaceDamageable* Hurt = Cast<ISpaceDamageable>(Hit.GetActor()))
		{
			Hurt->TakeHit(10.0 * (1.0 + 0.04 * PilotGunnery), Hit.ImpactPoint, this);
		}
		else if (UPrimitiveComponent* Struck = Hit.GetComponent())
		{
			if (Struck->IsSimulatingPhysics())
			{
				Struck->AddImpulseAtLocation(Bolt.VelocityCm.GetSafeNormal() * 90000.0, Hit.ImpactPoint);
			}
		}
		if (bHit)
		{
			if (ASpaceEffects* Show = ASpaceEffects::Get(this))
			{
				Show->Burst(At, 1.2);
			}
			++Hits;
		}
		if (bHit || Bolt.Age > BoltSeconds)
		{
			Bolts.RemoveAtSwap(Index);
		}
		else
		{
			Bolt.AtCm = Next;
		}
	}

	// Drawing: the shots, as the eye going along with the ship sees them.
	if (ASpaceEffects* Show = ASpaceEffects::Get(this))
	{
		for (const FBolt& Bolt : Bolts)
		{
			Show->Bolt(Bolt.AtCm, Bolt.VelocityCm - VelocityCm, 1.0, FLinearColor(520000.f, 230000.f, 40000.f));
		}
	}
}

// --- fighting and digging --------------------------------------------------------------------

void ASpaceShip::TakeHit(const double Damage, const FVector& AtCm, AActor* By)
{
	if (IsWrecked())
	{
		return;
	}
	HitClock = 0.0;
	// (Braced for it, her people and her machinery take less of it.)
	const double Taken = Damage * (BraceLeft > 0.0 ? 0.65 : 1.0);
	const double Capacity = FMath::Max(ShieldPoints(), 1.0);
	// Determine which shield quadrant took the impact (0=Fore, 1=Aft, 2=Port, 3=Stbd).
	const FVector LocalHitM = ToShipM(AtCm) - Class().HullMiddleM;
	int32 Quad = 0;
	if (FMath::Abs(LocalHitM.X) >= FMath::Abs(LocalHitM.Y))
	{
		Quad = LocalHitM.X >= 0.0 ? 0 : 1;
	}
	else
	{
		Quad = LocalHitM.Y < 0.0 ? 2 : 3;
	}
	const double FaceCapacity = Capacity * 0.25;
	const double FaceEnergy = (bPowerPlantOnline && bShieldsOnline) ? (ShieldFace[Quad] * FaceCapacity) : 0.0;
	const double Soaked = FMath::Min(FaceEnergy, Taken);
	const bool bWasUp = ShieldLevel > 0.0;
	if (FaceCapacity > 1.0e-3 && Soaked > 0.0)
	{
		ShieldFace[Quad] = FMath::Max(0.0, ShieldFace[Quad] - Soaked / FaceCapacity);
	}
	ShieldLevel = FMath::Clamp(0.25 * (ShieldFace[0] + ShieldFace[1] + ShieldFace[2] + ShieldFace[3]), 0.0, 1.0);
	Integrity = FMath::Max(0.0, Integrity - (Taken - Soaked) / HullPoints());
	if (Taken > Soaked)
	{
		// What gets through the shields may find the machinery, and set her burning or hole her.
		Say(Systems.Hit(Taken - Soaked, ToShipM(AtCm)));
		// (Not a stray round from someone's rifle aboard her: that marks the panelling, it does not set her alight.)
		ASpaceGameMode* Realm = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
		if (Realm && !(By && (By->IsA<ASpaceNpc>() || By->IsA<ASpaceCharacter>())))
		{
			Realm->HullHit(AtCm, Taken - Soaked);
		}
	}
	if (bWasUp && ShieldLevel <= 0.0)
	{
		Say(TEXT("SHIELDS DOWN"));
	}
	else if (Integrity < 0.3 && Taken > Soaked)
	{
		Say(TEXT("HULL FAILING"));
	}
	// The pilot is thrown about by it.
	const FVector Knock = -LocalHitM.GetSafeNormal();
	DeckPulse = (DeckPulse + Knock * ((Soaked < Taken ? 3.5 : 1.2) + FMath::Min(Taken * 0.14, 6.0))).GetClampedToMaxSize(11.0);
	PilotHead.Knock({Knock.X, Knock.Y, Knock.Z}, FMath::Clamp((Soaked < Taken ? 0.35 : 0.08) + Taken / 45.0, 0.0, 1.0));
	if (ASpaceEffects* Show = ASpaceEffects::Get(this))
	{
		// On her shields, a flare of them where they were struck; through to the hull, fire and sparks.
		if (Soaked >= Taken * 0.5)
		{
			Show->ShieldFlare(this, Class().HullMiddleM * 100.0, Class().HullHalfM * 100.0, AtCm, 0.7 + Taken / 20.0);
		}
		else
		{
			Show->Burst(AtCm, 2.4, VelocityCm);
		}
	}
}

void ASpaceShip::Restore(const double InFuel, const double InHull)
{
	Fuel = FMath::Clamp(InFuel, 0.0, 1.0);
	Integrity = FMath::Clamp(InHull, 0.05, 1.0);
	ShieldLevel = 1.0;
	for (int32 i = 0; i < 4; ++i)
	{
		ShieldFace[i] = 1.0;
	}
	Charge = 1.0;
	GunHeat = 0.0;
	ShipCoreHeat = 0.0;
	HeatVentClock = 0.0;
	DriveReady = 1.0;
	Flight = spaceflight::State();
	Induction = {};
	ResetHelm();
	Jump = EJump::None;
}

double ASpaceShip::TurretRecoilOffsetM(const int32 TurretIndex) const
{
	return TurretRecoilM.IsValidIndex(TurretIndex) ? TurretRecoilM[TurretIndex] : 0.0;
}

bool ASpaceShip::FireTurretManualShot(const int32 TurretIndex)
{
	const FSpaceShipClass& Kind = Class();
	if (!bPowerPlantOnline || !bWeaponsOnline || Jump != EJump::None
		|| !Kind.Turrets.IsValidIndex(TurretIndex) || !TurretAim.IsValidIndex(TurretIndex))
	{
		return false;
	}
	const int32 Bay = Systems.BayOf(ESpaceBay::Turret, TurretIndex);
	if (Bay < 0 || Systems.RatingOf(Bay) <= 0.0)
	{
		return false;
	}
	const FSpaceTurretSpec& Spec = Kind.Turrets[TurretIndex];
	const TArray<FVector>& MuzzleList = !Spec.MuzzlesM.IsEmpty() ? Spec.MuzzlesM : Kind.TurretMuzzlesM;
	if (MuzzleList.IsEmpty())
	{
		return false;
	}
	const FQuat Mount = FRotationMatrix::MakeFromXZ(Spec.Forward, Spec.Up).ToQuat();
	const FVector2D& Aim = TurretAim[TurretIndex];
	const FQuat Base = Mount * FRotator(0.0, FMath::RadiansToDegrees(Aim.X), 0.0).Quaternion();
	const FQuat Guns = Base * FRotator(FMath::RadiansToDegrees(Aim.Y), 0.0, 0.0).Quaternion();
	const FVector Pivot = Spec.MountM + Base.RotateVector(Spec.PivotM);
	int32& MuzzleCursor = TurretNextMuzzle.IsValidIndex(TurretIndex) ? TurretNextMuzzle[TurretIndex] : NextMuzzle;
	const FVector Muzzle = FromShipM(Pivot + Guns.RotateVector(MuzzleList[MuzzleCursor % MuzzleList.Num()]));
	MuzzleCursor = (MuzzleCursor + 1) % MuzzleList.Num();
	const FVector Way = GetActorQuat().RotateVector(Guns.GetForwardVector()).GetSafeNormal();
	const FVector ShotVel = VelocityCm + Way * BoltSpeedCm;
	const double ShotDmg = 9.0 * (Systems.Bays()[Bay].IsFitted() ? SpaceItems::Type(Systems.Bays()[Bay].Item).Power : 1.0);
	if (Battle)
	{
		Battle->Fire(this, Muzzle, ShotVel, ShotDmg);
	}
	else
	{
		FBolt Bolt;
		Bolt.AtCm = Muzzle;
		Bolt.VelocityCm = ShotVel;
		Bolts.Add(Bolt);
	}
	++Shots;
	SinceFiredS = 0.0;
	bFiredLately = true;
	if (TurretRecoilM.IsValidIndex(TurretIndex))
	{
		TurretRecoilM[TurretIndex] = Spec.RecoilM;
		if (TurretRecoilVel.IsValidIndex(TurretIndex))
		{
			TurretRecoilVel[TurretIndex] = 0.0;
		}
	}
	if (ASpaceEffects* Show = ASpaceEffects::Get(this))
	{
		Show->Flash(Muzzle, 190.0, FLinearColor(420000.f, 200000.f, 45000.f), 0.05, VelocityCm);
	}
	SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::TurretBreechFire, Muzzle, 0.78f);
	return true;
}

void ASpaceShip::SetTurretAimInstant(const int32 TurretIndex, const double YawDeg, const double PitchDeg)
{
	const FSpaceShipClass& Kind = Class();
	if (!TurretAim.IsValidIndex(TurretIndex) || !Kind.Turrets.IsValidIndex(TurretIndex))
	{
		return;
	}
	const FSpaceTurretSpec& Spec = Kind.Turrets[TurretIndex];
	double YawRad = FMath::DegreesToRadians(YawDeg);
	if ((Spec.YawLimitsDeg.Y - Spec.YawLimitsDeg.X) < 359.0)
	{
		YawRad = FMath::Clamp(YawRad, FMath::DegreesToRadians(Spec.YawLimitsDeg.X), FMath::DegreesToRadians(Spec.YawLimitsDeg.Y));
	}
	const double PitchRad = FMath::Clamp(
		FMath::DegreesToRadians(PitchDeg),
		FMath::DegreesToRadians(Spec.PitchLimitsDeg.X),
		FMath::DegreesToRadians(Spec.PitchLimitsDeg.Y));
	TurretAim[TurretIndex] = FVector2D(YawRad, PitchRad);
	TickTurrets(0.0);
}

void ASpaceShip::TickTurrets(const double Dt)
{
	const FSpaceShipClass& Kind = Class();
	// (Legacy models' noses are along their own +Y; V7 Interchange models are +X forward.)
	const FQuat LegacyModel = FRotator(0.0, -90.0, 0.0).Quaternion();
	for (int32 Index = 0; Index < TurretBases.Num() && Index < Kind.Turrets.Num(); ++Index)
	{
		const FSpaceTurretSpec& Spec = Kind.Turrets[Index];
		const FQuat AssetRot = Spec.bXForwardAsset ? FQuat::Identity : LegacyModel;
		const FQuat Mount = FRotationMatrix::MakeFromXZ(Spec.Forward, Spec.Up).ToQuat();
		const int32 Bay = Systems.BayOf(ESpaceBay::Turret, Index);
		const double BayRating = Bay >= 0 ? Systems.RatingOf(Bay) : 0.0;
		const bool bCanOperate = bPowerPlantOnline && bWeaponsOnline && Bay >= 0 && BayRating > 0.0 && Jump == EJump::None;
		// (A gunner at the turret works it whether the captain is at the helm or not; nobody fires in a jump. The captain
		// at it herself lays it and fires it.)
		const bool bHers = Index == MannedTurret && Gunner;
		const bool bManned = !bHers && Index < Gunners && bCanOperate && (Pilot || !bLanded);
		// What it is turned toward: the nearest hostile ship its arc can reach, where that will be (as the captain orders:
		// only her locked target; only what comes close; or nothing at all).
		FVector2D Want = FVector2D::ZeroVector;
		bool bOnTarget = false;
		FVector AimWorld = FVector::ZeroVector;
		const double MinPitchRad = FMath::DegreesToRadians(Spec.PitchLimitsDeg.X);
		const double MaxPitchRad = FMath::DegreesToRadians(Spec.PitchLimitsDeg.Y);
		if (bManned && Battle && Dt > 0.0 && Gunnery != EGunnery::HoldFire)
		{
			double Best = Gunnery == EGunnery::PointDefence ? 90000.0 : 180000.0;
			const ASpaceRaider* Marked = LockedRaider();
			for (const ASpaceRaider* Foe : Battle->Raiders())
			{
				if (Gunnery == EGunnery::CaptainsTarget && Foe != Marked)
				{
					continue;
				}
				const FVector Lead = LeadOn(*Foe);
				const FVector Local = Mount.UnrotateVector(ToShipM(Lead) - Spec.MountM);
				const double Far = Local.Size() * 100.0;
				const double Pitch = FMath::Atan2(Local.Z, FVector2D(Local.X, Local.Y).Size());
				if (Far < Best && Pitch > MinPitchRad && Pitch < MaxPitchRad)
				{
					Best = Far;
					Want = FVector2D(FMath::Atan2(Local.Y, Local.X), Pitch);
					AimWorld = Lead;
					bOnTarget = true;
				}
			}
		}
		if (bHers)
		{
			Want = GunnerAim;
		}
		// Critically damped barrel kickback recoil spring recovery (exact closed-form exponential: unconditionally stable for any Dt).
		double RecoilNow = 0.0;
		if (TurretRecoilM.IsValidIndex(Index) && TurretRecoilVel.IsValidIndex(Index))
		{
			if (Dt > 0.0 && (TurretRecoilM[Index] > 1.0e-5 || FMath::Abs(TurretRecoilVel[Index]) > 1.0e-5))
			{
				constexpr double Omega = 18.0;
				const double X0 = TurretRecoilM[Index];
				const double V0 = TurretRecoilVel[Index];
				const double Decay = FMath::Exp(-Omega * Dt);
				const double Slope = V0 + Omega * X0;
				TurretRecoilM[Index] = FMath::Max(0.0, (X0 + Slope * Dt) * Decay);
				TurretRecoilVel[Index] = (V0 - Omega * Slope * Dt) * Decay;
				if (TurretRecoilM[Index] < 1.0e-5 && FMath::Abs(TurretRecoilVel[Index]) < 1.0e-4)
				{
					TurretRecoilM[Index] = 0.0;
					TurretRecoilVel[Index] = 0.0;
				}
			}
			RecoilNow = TurretRecoilM[Index];
		}
		// Round toward it, as fast as the ring turns (damaged turrets slew noticeably slower).
		FVector2D& Aim = TurretAim[Index];
		const double EffectiveSlew = Spec.SlewRateRadPerS * FMath::Clamp(BayRating > 0.0 ? BayRating : 0.35, 0.35, 1.0);
		const double Turn = EffectiveSlew * Dt;
		Aim.X += FMath::Clamp(FMath::FindDeltaAngleRadians(Aim.X, Want.X), -Turn, Turn);
		const bool bLimitedYaw = (Spec.YawLimitsDeg.Y - Spec.YawLimitsDeg.X) < 359.0;
		if (bLimitedYaw)
		{
			Aim.X = FMath::Clamp(Aim.X, FMath::DegreesToRadians(Spec.YawLimitsDeg.X), FMath::DegreesToRadians(Spec.YawLimitsDeg.Y));
		}
		Aim.Y = FMath::Clamp(Aim.Y + FMath::Clamp(Want.Y - Aim.Y, -Turn, Turn), MinPitchRad, MaxPitchRad);
		const FQuat Base = Mount * FRotator(0.0, FMath::RadiansToDegrees(Aim.X), 0.0).Quaternion();
		const FQuat Guns = Base * FRotator(FMath::RadiansToDegrees(Aim.Y), 0.0, 0.0).Quaternion();
		const FVector Pivot = Spec.MountM + Base.RotateVector(Spec.PivotM);
		const FVector RecoilShift = -Guns.GetForwardVector() * RecoilNow;
		TurretBases[Index]->SetRelativeLocationAndRotation(Spec.MountM * 100.0, Base * AssetRot);
		TurretGuns[Index]->SetRelativeLocationAndRotation((Pivot + RecoilShift) * 100.0, Guns * AssetRot);
		// Firing: when it bears, in the gunner's own time.
		TurretClocks[Index] -= Dt;
		const TArray<FVector>& MuzzleList = !Spec.MuzzlesM.IsEmpty() ? Spec.MuzzlesM : Kind.TurretMuzzlesM;
		const bool bLaid = FMath::Abs(FMath::FindDeltaAngleRadians(Aim.X, Want.X)) < 0.05 && FMath::Abs(Want.Y - Aim.Y) < 0.05;
		const bool bBears = (bOnTarget && bLaid) || (bHers && bGunnerFiring && bCanOperate);
		if (bBears && TurretClocks[Index] <= 0.0 && MuzzleList.Num() > 0)
		{
			TurretClocks[Index] = (0.5 - 0.09 * GunnerSkill) * (BraceLeft > 0.0 ? 2.0 : LockOnLeft > 0.0 ? 1.15 : 1.0);
			int32& MuzzleCursor = TurretNextMuzzle.IsValidIndex(Index) ? TurretNextMuzzle[Index] : NextMuzzle;
			const FVector Muzzle = FromShipM(Pivot + Guns.RotateVector(MuzzleList[MuzzleCursor % MuzzleList.Num()]));
			MuzzleCursor = (MuzzleCursor + 1) % MuzzleList.Num();
			// (Hers go where the guns point; a gunner's, at the lead point they have worked out.)
			const FVector Way = bHers ? GetActorQuat().RotateVector(Guns.GetForwardVector()).GetSafeNormal() : (AimWorld - Muzzle).GetSafeNormal();
			// The better the gunner, the tighter the shooting; the better the turret, the harder it hits.
			const FVector Spread = FMath::VRand() * (0.02 - 0.005 * GunnerSkill) * (LockOnLeft > 0.0 ? 0.5 : 1.0);
			const FVector ShotVel = VelocityCm + (Way + Spread).GetSafeNormal() * BoltSpeedCm;
			const double ShotDmg = 9.0 * (Bay >= 0 && Systems.Bays()[Bay].IsFitted() ? SpaceItems::Type(Systems.Bays()[Bay].Item).Power : 1.0);
			if (Battle)
			{
				Battle->Fire(this, Muzzle, ShotVel, ShotDmg);
			}
			else
			{
				// Null-safe free-flight turret firing via ship bolt pool (never dereferences null Battle!).
				FBolt Bolt;
				Bolt.AtCm = Muzzle;
				Bolt.VelocityCm = ShotVel;
				Bolts.Add(Bolt);
				++Shots;
			}
			if (TurretRecoilM.IsValidIndex(Index))
			{
				TurretRecoilM[Index] = Spec.RecoilM;
				if (TurretRecoilVel.IsValidIndex(Index))
				{
					TurretRecoilVel[Index] = 0.0;
				}
			}
			if (ASpaceEffects* Show = ASpaceEffects::Get(this))
			{
				Show->Flash(Muzzle, 190.0, FLinearColor(420000.f, 200000.f, 45000.f), 0.05, VelocityCm);
			}
			SpaceMechAudio::PlayOneShot(GetWorld(), ESpaceMechSound::TurretBreechFire, Muzzle, 0.72f);
		}
	}
}

const TCHAR* ASpaceShip::GunneryName(const EGunnery Which)
{
	switch (Which)
	{
	case EGunnery::CaptainsTarget: return TEXT("The captain's target only");
	case EGunnery::PointDefence: return TEXT("Point defence");
	case EGunnery::HoldFire: return TEXT("Hold fire");
	default: return TEXT("Fire at will");
	}
}

double ASpaceShip::EnginePower() const
{
	if (!bPowerPlantOnline || !bEnginesOnline)
	{
		return 0.0;
	}
	// Hurt or starved engines give less, down to a quarter on the manoeuvring jets alone; better ones give a little more.
	const double Rating = Systems.Rating(ESpaceBay::Engine);
	const double Base = Rating <= 1.0 ? 0.25 + 0.75 * Rating : 1.0 + (Rating - 1.0) * 0.45;
	return Base * FMath::Clamp(EngineSpoolAlpha, 0.15, 1.0);
}

double ASpaceShip::ShieldPoints() const
{
	const int32 Bay = Systems.BayOf(ESpaceBay::Shield);
	if (Bay < 0 || !Systems.Bays()[Bay].IsFitted())
	{
		return 0.0;
	}
	return Class().ShieldPoints * FMath::Square(SpaceItems::Type(Systems.Bays()[Bay].Item).Power);
}

void ASpaceShip::SetCrewSkills(const int32 GunnerGrade, const int32 Engineer, const int32 Navigator)
{
	GunnerSkill = GunnerGrade;
	EngineerSkill = Engineer;
	NavigatorSkill = Navigator;
}

ASpaceRaider* ASpaceShip::LockedRaider() const
{
	return Locked.IsValid() && Locked->IsAlive() ? Locked.Get() : nullptr;
}

bool ASpaceShip::GunsBear(FVector* OutAimCm) const
{
	const ASpaceRaider* Mark = LockedRaider();
	if (!Mark || !Mark->IsAlive() || bMineMode)
	{
		return false;
	}
	const FVector Lead = LeadOn(*Mark);
	const FVector From = Eye->GetComponentLocation();
	const double Far = FVector::Dist(Lead, From);
	// Three degrees with the computer barely alive, five and a half with a good one whole; nothing with it dead.
	const double Wits = Systems.Rating(ESpaceBay::Avionics);
	const double Cone = FMath::DegreesToRadians(2.0 + 3.5 * FMath::Clamp(Wits, 0.0, 1.0));
	const double Off = FMath::Acos(FMath::Clamp(FVector::DotProduct((Lead - From).GetSafeNormal(), GetActorForwardVector()), -1.0, 1.0));
	if (Wits <= 0.0 || Far > 260000.0 || Off > Cone)
	{
		return false;
	}
	if (OutAimCm)
	{
		*OutAimCm = Lead;
	}
	return true;
}

FVector ASpaceShip::LeadOn(const ASpaceRaider& Raider) const
{
	// Where it will be when a shot let go now gets there: the time worked out twice over, the second time for
	// the place the first found, since that is not as far off as where it is now (or is farther).
	const FVector Drift = Raider.Velocity() - VelocityCm;
	double Time = FVector::Dist(Raider.GetActorLocation(), GetActorLocation()) / BoltSpeedCm;
	Time = FVector::Dist(Raider.GetActorLocation() + Drift * Time, GetActorLocation()) / BoltSpeedCm;
	return Raider.GetActorLocation() + Drift * Time;
}

int32 ASpaceShip::TakeMined(const ESpaceGood Which)
{
	double& Heap = Mined[static_cast<int32>(Which)];
	const int32 Whole = FMath::FloorToInt32(Heap);
	Heap -= Whole;
	return Whole;
}

FString ASpaceShip::InteractPrompt(const ASpaceCharacter& By) const
{
	if (bShell)
	{
		// Boarding shells disable pilot seats, turrets, repairs, and ramps, but keep canonical
		// multi-deck ship elevators usable so players can ascend to upper bridge decks on foot.
		if (!ShipElevatorRuntimes.IsEmpty() && !By.IsCarrying())
		{
			int32 ElevIdx = INDEX_NONE;
			int32 NextStopIdx = INDEX_NONE;
			FString ElevPrompt;
			if (FindNearbyShipElevator(By.GetActorLocation(), ElevIdx, NextStopIdx, ElevPrompt))
			{
				return ElevPrompt;
			}
		}
		return FString();
	}
	const bool bFacing = FVector::DotProduct(By.GetActorForwardVector(), GetActorForwardVector()) > 0.3;
	if (!Pilot && !By.IsCarrying() && IsBySeat(By.GetActorLocation()) && (bFacing || !Class().bWalkIn))
	{
		if (NavigatorInAisle()) { return TEXT("Wait for the navigator to clear the aisle"); }
		return Class().bWalkIn ? FString(TEXT("Fly the ship")) : FString::Printf(TEXT("Climb into the %s"), *Class().Name);
	}
	// A turret's gunner's post: hers to work.
	if (!Gunner && !Pilot && !By.IsCarrying())
	{
		const int32 Turret = TurretPostAt(By.GetActorLocation());
		if (Turret >= 0)
		{
			return FString::Printf(TEXT("Take the %s turret"), *Class().Turrets[Turret].Name.Replace(TEXT("_"), TEXT(" ")).ToLower());
		}
	}
	if (WyvernCabin.IsValid())
	{
		const FString LocalAction = WyvernCabin->Prompt(By);
		if (!LocalAction.IsEmpty()) { return LocalAction; }
	}
	// A bay's panel or a line's junction, looked at from where one stands to work on it.
	FSpaceFault At;
	bool bAtHatch = false;
	if (!By.IsCarrying() && WorkInReach(By.GetActorLocation() + By.GetActorUpVector() * 64.0, By.LookDirection(), At, &bAtHatch))
	{
		if (bMending && FaultKey(MendTarget) == FaultKey(At))
		{
			return FString::Printf(TEXT("Stop mending the %s"), *At.Name.ToLower());
		}
		const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
		const bool bTool = Game && HasRepairTool(Game->Pack());
		const float Limit = At.bConduit ? 1.f : Systems.FieldLimit(At.Index);
		if (At.Health < Limit - 0.02f)
		{
			return bTool ? FString::Printf(TEXT("Mend the %s (%.0f%%)"), *At.Name.ToLower(), At.Health * 100.f) : FString::Printf(TEXT("The %s needs mending (%.0f%%): no multi-tool"), *At.Name.ToLower(), At.Health * 100.f);
		}
		return bAtHatch ? FString::Printf(TEXT("Run %s diagnostics (%.0f%%)"), *At.Name.ToLower(), At.Health * 100.f)
			: FString::Printf(TEXT("Look over the %s (%.0f%%)"), *At.Name.ToLower(), At.Health * 100.f);
	}
	if (bAtHatch)
	{
		return bServiceOpen ? TEXT("Close port service hatch") : TEXT("Open port service hatch");
	}
	// A lift: called from a landing; from inside its car, sent on to its next stop (up, and from the top back down).
	int32 LiftStopHere = -1;
	bool bInLift = false;
	if (const int32 Lift = LiftAt(By.GetActorLocation(), LiftStopHere, bInLift); Lift >= 0 && !By.IsCarrying())
	{
		const FSpaceLiftSpec& Spec = Class().Lifts[Lift];
		if (bInLift)
		{
			return LiftStopHere < 0 ? FString() : FString::Printf(TEXT("Lift: to deck %s"), *Spec.Stops[(LiftStopHere + 1) % Spec.Stops.Num()].Deck);
		}
		if (LiftStop(Lift) != LiftStopHere)
		{
			return FString(TEXT("Call the lift"));
		}
	}
	// Canonical multi-deck ship elevators (Track E2).
	if (!ShipElevatorRuntimes.IsEmpty() && !By.IsCarrying())
	{
		int32 ElevIdx = INDEX_NONE;
		int32 NextStopIdx = INDEX_NONE;
		FString ElevPrompt;
		if (FindNearbyShipElevator(By.GetActorLocation(), ElevIdx, NextStopIdx, ElevPrompt))
		{
			return ElevPrompt;
		}
	}
	// The ramp's controls, by the doorway inside and out (K works it from anywhere near her).
	if (!By.IsCarrying() && IsByRampControl(By.GetActorLocation() - By.GetActorUpVector() * 90.0))
	{
		const bool bOpen = RampWant < 0.5;
		const FString Why = RampBlocked(bOpen);
		return Why.IsEmpty() ? FString(bOpen ? TEXT("Lower the ramp") : TEXT("Raise the ramp")) : FString::Printf(TEXT("The ramp: %s"), *Why.ToLower());
	}
	return FString();
}

void ASpaceShip::Interact(ASpaceCharacter& By)
{
	if (bShell)
	{
		if (!ShipElevatorRuntimes.IsEmpty() && !By.IsCarrying())
		{
			int32 ElevIdx = INDEX_NONE;
			int32 NextStopIdx = INDEX_NONE;
			FString ElevPrompt;
			if (FindNearbyShipElevator(By.GetActorLocation(), ElevIdx, NextStopIdx, ElevPrompt))
			{
				ActivateShipElevator(ElevIdx, NextStopIdx);
			}
		}
		return;
	}
	const bool bFacing = FVector::DotProduct(By.GetActorForwardVector(), GetActorForwardVector()) > 0.3;
	if (!Pilot && !By.IsCarrying() && IsBySeat(By.GetActorLocation()) && (bFacing || !Class().bWalkIn))
	{
		if (NavigatorInAisle()) { return; }
		bMending = false;
		SeatPilot(&By, true);
		return;
	}
	if (!Gunner && !Pilot && !By.IsCarrying() && TurretPostAt(By.GetActorLocation()) >= 0)
	{
		TakeTurret(&By, TurretPostAt(By.GetActorLocation()));
		return;
	}
	if (WyvernCabin.IsValid() && WyvernCabin->Use(By)) { return; }
	FSpaceFault At;
	bool bAtHatch = false;
	if (!By.IsCarrying() && WorkInReach(By.GetActorLocation() + By.GetActorUpVector() * 64.0, By.LookDirection(), At, &bAtHatch))
	{
		ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
		const float Limit = At.bConduit ? 1.f : Systems.FieldLimit(At.Index);
		if (bMending && FaultKey(MendTarget) == FaultKey(At))
		{
			bMending = false;
			bMendingAtServiceHatch = false;
		}
		else if (At.Health < Limit - 0.02f && Game && HasRepairTool(Game->Pack()))
		{
			// Set to work: it goes on until it is done, the parts run out, or the mender walks off.
			bMending = true;
			bMendingAtServiceHatch = bAtHatch;
			MendTarget = At;
			MendName = At.Name;
			MendHealth = At.Health;
		}
		else if (Game && bAtHatch)
		{
			const FSpaceBay& Bay = Systems.Bays()[At.Index];
			Game->Announce(FString::Printf(TEXT("%s   %s   HEALTH %.0f%%   HEAT %.0f%%   WEAR %.0f%%"),
				*Bay.Name.ToUpper(), Bay.IsFailed() ? TEXT("FAILED") : bPowerPlantOnline && Bay.bOn ? TEXT("ONLINE") : TEXT("OFFLINE"),
				Bay.Health * 100.f, Bay.Heat * 100.f, Bay.Wear * 100.f));
		}
		else if (Game)
		{
			Game->OpenLedger();
		}
		return;
	}
	if (bAtHatch)
	{
		ToggleServiceHatch();
		return;
	}
	int32 LiftStopHere = -1;
	bool bInLift = false;
	if (const int32 Lift = LiftAt(By.GetActorLocation(), LiftStopHere, bInLift); Lift >= 0)
	{
		if (bInLift && LiftStopHere >= 0)
		{
			CallLift(Lift, (LiftStopHere + 1) % Class().Lifts[Lift].Stops.Num());
			return;
		}
		if (!bInLift && LiftStop(Lift) != LiftStopHere)
		{
			CallLift(Lift, LiftStopHere);
			return;
		}
	}
	if (!ShipElevatorRuntimes.IsEmpty() && !By.IsCarrying())
	{
		int32 ElevIdx = INDEX_NONE;
		int32 NextStopIdx = INDEX_NONE;
		FString ElevPrompt;
		if (FindNearbyShipElevator(By.GetActorLocation(), ElevIdx, NextStopIdx, ElevPrompt))
		{
			ActivateShipElevator(ElevIdx, NextStopIdx);
			return;
		}
	}
	if (IsByRampControl(By.GetActorLocation() - By.GetActorUpVector() * 90.0))
	{
		SetRamp(RampWant < 0.5);
	}
}

bool ASpaceShip::WorkInReach(const FVector& EyeCm, const FVector& Along, FSpaceFault& Out, bool* AtServiceHatch) const
{
	const FVector LookFrom = ToShipM(EyeCm);
	const bool bHatch = ServiceDoor && PickServiceHatch(LookFrom, GetActorQuat().UnrotateVector(Along), Out);
	if (AtServiceHatch)
	{
		*AtServiceHatch = bHatch;
	}
	if (bHatch)
	{
		// With the cover shut the latch still gets a prompt, but no repair target.
		return Out.Index != INDEX_NONE;
	}
	if (!Class().bWalkIn)
	{
		// One service hatch by the ladder: whatever most needs it is worked on through that.
		const TArray<FSpaceFault> Wanting = Systems.Faults();
		if (Wanting.IsEmpty() || !bLanded || FVector::Dist(LookFrom, Wanting[0].AtM) > 2.6)
		{
			return false;
		}
		Out = Wanting[0];
		return true;
	}
	if (!IsInCabin(EyeCm))
	{
		return false;
	}
	const FVector Way = GetActorQuat().UnrotateVector(Along).GetSafeNormal();
	double Best = 0.9; // within about twenty-five degrees of where the eye looks
	bool bFound = false;
	const auto Try = [&](const FVector& PanelM, const bool bConduit, const int32 Index, const float Health, const FString& Name, const FVector& StandM)
	{
		const FVector Gap = PanelM - LookFrom;
		const double Far = Gap.Size();
		const double Dot = Far > 0.05 ? FVector::DotProduct(Gap / Far, Way) : 1.0;
		if (Far < 2.3 && Dot > Best)
		{
			Best = Dot;
			bFound = true;
			Out.bConduit = bConduit;
			Out.Index = Index;
			Out.Health = Health;
			Out.Name = Name;
			Out.AtM = PanelM;
			Out.StandM = StandM;
		}
	};
	for (int32 Index = 0; Index < Systems.Bays().Num(); ++Index)
	{
		const FSpaceBay& Bay = Systems.Bays()[Index];
		if (Bay.IsFitted())
		{
			Try(Bay.PanelM, false, Index, Bay.Health, Bay.Name, Bay.StandM);
		}
	}
	for (int32 Index = 0; Index < Systems.Conduits().Num(); ++Index)
	{
		const FSpaceConduit& Line = Systems.Conduits()[Index];
		// (A sound line's junction is not worth a look; one that needs work is.)
		if (Line.Health < 0.95f)
		{
			Try(Line.JunctionM, true, Index, Line.Health, Line.Name, Line.StandM);
		}
	}
	return bFound;
}

float ASpaceShip::Work(const FSpaceFault& Fault, const double DeltaSeconds, FSpaceInventory& Tools, const int32 Skill)
{
	int32 Tool = Tools.Best(ESpaceItemKind::Tool);
	const double Grip = Tool >= 0 ? SpaceItems::Type(Tools.Stacks()[Tool].Type).Power : 0.0;
	if (Grip <= 0.0)
	{
		return -1.f;
	}
	const int32 Part = SpaceItems::Find(Fault.bConduit ? TEXT("splice") : TEXT("spares"));
	const int32 Key = FaultKey(Fault);
	float& Owed = PartsOwed.FindOrAdd(Key);
	// Each part goes so far: a tenth of a component, a third of a line; a better tool wastes less.
	const float Each = (Fault.bConduit ? 0.34f : 0.1f) * static_cast<float>(Grip);
	if (Owed <= 1.0e-4f)
	{
		if (Tools.Remove(Part, 1) < 1)
		{
			return -2.f;
		}
		// Removing the last spare from a stack can shift the tool's index.
		Tool = Tools.Best(ESpaceItemKind::Tool);
		if (Tool == INDEX_NONE)
		{
			Tools.Add(Part, 1);
			return -1.f;
		}
		Owed = Each;
	}
	const float Rate = static_cast<float>(DeltaSeconds * 0.05 * Grip * (0.6 + 0.4 * Tools.Stacks()[Tool].Condition) * (1.0 + 0.35 * Skill));
	const float Gained = Systems.Mend(Fault, FMath::Min(Rate, Owed), false);
	Owed -= Gained;
	Tools.Wear(Tool, Gained * 0.025f);
	if (Gained <= 0.f)
	{
		// Nothing more to be done here: what was not used of the part goes back.
		if (Owed >= Each - 1.0e-4f)
		{
			Tools.Add(Part, 1);
			Owed = 0.f;
		}
	}
	return Gained;
}

void ASpaceShip::TickMending(const double Dt)
{
	WorkedClock = FMath::Max(WorkedClock - Dt, 0.0);
	if (!bMending)
	{
		return;
	}
	ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	const APlayerController* Player = GetWorld()->GetFirstPlayerController();
	const ASpaceCharacter* Mender = Player ? Cast<ASpaceCharacter>(Player->GetPawn()) : nullptr;
	// Walked off, or sat down: the work stops.
	if (!Game || !Mender || FVector::Dist(ToShipM(Mender->GetActorLocation() + Mender->GetActorUpVector() * 64.0), MendTarget.AtM) > 2.6)
	{
		bMending = false;
		return;
	}
	// (The player's own hand, quicker with practice: see FSpaceSkills.)
	const float Gained = Work(MendTarget, Dt * (1.0 + 0.08 * Game->Skills().Level(ESpaceSkill::Engineering)), Game->Pack(), 0);
	MendHealth = MendTarget.bConduit ? Systems.Conduits()[MendTarget.Index].Health : Systems.Bays()[MendTarget.Index].Health;
	MarkWorked(MendTarget);
	if (Gained == -1.f)
	{
		Say(TEXT("NO MULTI-TOOL"));
		bMending = false;
	}
	else if (Gained == -2.f)
	{
		Say(MendTarget.bConduit ? TEXT("OUT OF CONDUIT SPLICES") : TEXT("OUT OF SPARE PARTS"));
		Game->Announce(MendTarget.bConduit ? TEXT("OUT OF CONDUIT SPLICES") : TEXT("OUT OF SPARE PARTS"));
		bMending = false;
	}
	else if (Gained <= 0.f)
	{
		const bool bWhole = MendHealth > 0.97;
		Game->Announce(FString::Printf(TEXT("%s: %s"), *MendName.ToUpper(), bWhole ? TEXT("MENDED") : TEXT("MENDED AS FAR AS IT WILL GO OUTSIDE A YARD")));
		bMending = false;
	}
}

void ASpaceShip::BuildLamps()
{
	if (Lamps.Num() > 0)
	{
		return;
	}
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_Prop.M_Prop"));
	if (!Cube || !Base || !Class().bWalkIn)
	{
		return;
	}
	const auto Plate = [this, Cube, Base](const FVector& AtM, const FVector& SizeM, const FLinearColor& Colour, const bool bLamp)
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(this);
		Part->SetupAttachment(Frame);
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetStaticMesh(Cube);
		Part->SetRelativeLocation(AtM * 100.0);
		Part->SetRelativeScale3D(SizeM); // (the cube is a metre across)
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCastShadow(false);
		UMaterialInstanceDynamic* Look = UMaterialInstanceDynamic::Create(Base, Part);
		Look->SetVectorParameterValue(TEXT("Color"), Colour);
		Look->SetVectorParameterValue(TEXT("Glow"), FLinearColor::Black);
		Part->SetMaterial(0, Look);
		Part->RegisterComponent();
		Plates.Add(Part);
		if (bLamp)
		{
			Lamps.Add(Part);
			LampLooks.Add(Look);
		}
	};
	if (WyvernCabin.IsValid())
	{
		WyvernCabin->BuildIndicators(Plate);
		return;
	}
	// A dark plate with a lamp across its top at each bay's panel: on a wall it lies flat against
	// it, facing whoever stands to work there.
	for (const FSpaceBay& Bay : Systems.Bays())
	{
		const FVector Toward = (Bay.StandM - Bay.PanelM) * FVector(1.0, 1.0, 0.0);
		const bool bSide = FMath::Abs(Toward.Y) >= FMath::Abs(Toward.X);
		const FVector Thin = bSide ? FVector(0.34, 0.025, 0.22) : FVector(0.025, 0.34, 0.22);
		const FVector Strip = bSide ? FVector(0.26, 0.03, 0.035) : FVector(0.03, 0.26, 0.035);
		const FVector Out = Toward.GetSafeNormal() * 0.012;
		Plate(Bay.PanelM, Thin, FLinearColor(0.012f, 0.014f, 0.016f), false);
		Plate(Bay.PanelM + Out + FVector(0.0, 0.0, 0.065), Strip, FLinearColor::Black, true);
	}
	// And a small box overhead at each line's junction.
	for (const FSpaceConduit& Line : Systems.Conduits())
	{
		Plate(Line.JunctionM, FVector(0.16, 0.16, 0.05), FLinearColor(0.012f, 0.014f, 0.016f), false);
		Plate(Line.JunctionM - FVector(0.0, 0.0, 0.03), FVector(0.07, 0.07, 0.012), FLinearColor::Black, true);
	}
}

void ASpaceShip::TickLamps(const double Dt)
{
	if (Lamps.IsEmpty())
	{
		return;
	}
	LampClock += Dt;
	const int32 Bays = Systems.Bays().Num();
	const float Blink = 0.5f + 0.5f * FMath::Sin(static_cast<float>(LampClock) * 7.f);
	for (int32 Index = 0; Index < LampLooks.Num(); ++Index)
	{
		const bool bLine = Index >= Bays;
		const int32 Which = bLine ? Index - Bays : Index;
		float Sound = 1.f;
		bool bDead = false;
		bool bDark = false;
		if (!bLine)
		{
			const FSpaceBay& Bay = Systems.Bays()[Which];
			Sound = Bay.Health;
			bDead = Bay.IsFailed();
			bDark = !Bay.IsFitted() || !Bay.bOn;
		}
		else if (Systems.Conduits().IsValidIndex(Which))
		{
			Sound = Systems.Conduits()[Which].Health;
			bDead = Systems.Conduits()[Which].IsBroken();
		}
		// Green when sound, amber when hurt, red and blinking when dead; white while someone is at work on it.
		FLinearColor Colour = bDark ? FLinearColor(0.02f, 0.02f, 0.02f) : bDead ? FLinearColor(1.f, 0.05f, 0.03f) * (0.25f + 0.75f * Blink)
			: Sound < 0.6f ? FLinearColor(1.f, 0.45f, 0.05f) : Sound < 0.95f ? FLinearColor(0.75f, 0.8f, 0.1f) : FLinearColor(0.1f, 0.9f, 0.3f);
		if (WorkedClock > 0.0 && WorkedKey == (bLine ? 1000 + Which : Which))
		{
			Colour = FLinearColor(0.9f, 0.95f, 1.f) * (0.4f + 0.6f * Blink);
		}
		// (In nits, for a camera exposed for daylight; a sound line's junction is left dim.)
		LampLooks[Index]->SetVectorParameterValue(TEXT("Glow"), Colour * (bLine && Sound >= 0.95f ? 400.f : 9000.f));
	}
}
