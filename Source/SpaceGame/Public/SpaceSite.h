#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PlanetTerrain.h"
#include "SpaceCityInteriors.h"
#include "SpaceInteract.h"
#include "SpaceNpcSchedule.h"
#include "SpaceShip.h"
#include "SpaceSmartObjectRegistry.h"
#include "SpaceBench.h"
#include "SpacePavement.h"
#include "SpaceTalkFocus.h"
#include "SpaceCounterService.h"
#include "SpaceSpeech.h"
#include "SpacePanelTouch.h"
#include "SpaceSeaLegs.h"
#include "SpaceBodyCoast.h"
#include "SpaceBodyLane.h"
#include "SpaceSite.generated.h"

namespace SpaceFightRise { struct FTake; }

class FJsonObject;
namespace SpaceBerth { struct FPose; }
namespace SpaceCoverGround { struct FSpot; }
struct FSpaceMeridianTransit;
struct FSpaceScenicFerry;
struct FSpaceStreetcar;
class FSpaceSaffronRun;
class FSpaceTernHouse;
class FSpaceRainHouse;
struct FSpaceMedinaCraft;
struct FSpaceSiteEnamels;
struct FSpaceKharisType;
struct FSpaceSettlementCraft;
struct FSpaceKharisSouk;
class FSpaceArcades;
class FSpaceMeridianHomes;
class FSpaceStreetLife;
class FSpaceQuarterLights;
struct FSpaceQuarterWalks;
struct FSpaceQuarterPatrons;
struct FSpaceOrbitalShuttle;
class UCapsuleComponent;
class UHierarchicalInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class USkeletalMeshComponent;
class USpaceDiegeticScreenComponent;
class UStaticMeshComponent;

/**
 * A built place: the station, the outpost. One model to look at, a plain one to stand on and
 * bump into, and what its maker's report says about it: landing pads, lamps, where people
 * stand and stroll.
 *
 * Or a place LAID OUT from building blocks (Tools/sites/sitegen.py): its report then lists the
 * blocks it is made of (which, in which palette, where, turned how) in place of a model of its
 * own, and it is drawn and bumped into as many copies of those few blocks (/Game/Blocks), each
 * palette's surfaces made up here from what the report says they are.
 *
 * The model is built by a script (Tools/blender/make_station.py, make_outpost.py) in the
 * place's own space, metres forward, right and up, which are this actor's X, Y and Z; "up" is
 * away from the planet, so the game's ordinary gravity holds people to its floors. The content
 * build (build_places in Tools/unreal/build_content.py) imports it to /Game/Places/<name> and
 * copies the report to Content/Places/<name>.json.
 */
UCLASS()
class SPACEGAME_API ASpaceSite : public AActor, public ISpaceInteractable
{
	GENERATED_BODY()

public:
	struct FWindowStop
	{
		FVector AtCm;
		FVector Facing;
		double LookSeconds;
	};

	struct FSpot
	{
		FString Role;
		FString Pose;
		FVector AtCm = FVector::ZeroVector;
		FVector Facing = FVector::ForwardVector;
		bool bSocial = false;
		TArray<FWindowStop> Windows;
		bool bWaitingForCar = false;
		bool bStall = false; // behind a counter in the street (SpaceTownsfolk.h)
	};

	enum class EElevatorPhase : uint8
	{
		IdleOpen = 0,
		DoorsClosing = 1,
		DepartLock = 2,
		Moving = 3,
		ArriveSettle = 4,
		DoorsOpening = 5,
	};

	enum class ESiteDoorStyle : uint8
	{
		SinglePocket = 0,
		SplitLeafPocket = 1,
		HeavyBlastChevron = 2,
	};

	enum class ESiteDoorLedState : uint8
	{
		None = 0,
		OpenUnlocked = 1,
		Moving = 2,
		Locked = 3,
	};

	/** Pure POD terminal/screen mount descriptor for Lane 1 diegetic UI seam (zero header coupling). */
	struct FSiteTerminalMount
	{
		enum class EKind : uint8
		{
			ElevatorCab = 0,
			ElevatorCall = 1,
			SlidingDoor = 2,
			PadTerminal = 3,
		};
		/** Nothing at the place holds the screen: it brings its own post. */
		bool bOwnStand = false;

		EKind Kind = EKind::SlidingDoor;
		int32 TargetIndex = INDEX_NONE;      // ElevatorIdx, SlidingDoorIdx, or PadIdx
		int32 StopIndex = INDEX_NONE;        // Elevator stop index for ElevatorCall mounts
		int32 OwnerBuildingIdx = INDEX_NONE; // >= 0 when tied to a streamed Tier-2 city building
		FTransform LocalTransformCm = FTransform::Identity;
		FVector2D SizeCm = FVector2D(42.0, 56.0);
		FString Label;
	};

	struct FSiteSlidingDoorRuntime
	{
		FString DoorId;
		int32 OwnerBuildingIdx = INDEX_NONE; // INDEX_NONE for persistent outpost/site doors; >= 0 for streamed city buildings
		ESiteDoorStyle Style = ESiteDoorStyle::SplitLeafPocket;
		bool bLocked = false;
		bool bManualHoldOpen = false;
		bool bAntiPinchTriggered = false;
		bool bUsesTier3DoorMesh = false;
		int32 GuestPlot = 0;
		int32 GuestRoom = 0;
		bool bGuestExit = false;

		FVector OriginLocalCm = FVector::ZeroVector;  // Bottom-center of doorway threshold (site-local cm)
		FVector NormalLocal = FVector::ForwardVector; // Unit vector perpendicular to door plane
		FVector TangentLocal = FVector::RightVector;  // Unit vector along horizontal slide axis
		double WidthCm = 140.0;
		double HeightCm = 230.0;
		double ThicknessCm = 10.0;
		double SlideDistCm = 68.0;
		double SingleSlideSign = 1.0;

		float OpenAlpha = 0.0f;    // Linear progress [0..1]
		float VisualAlpha = 0.0f;  // C^2 quintic S-curve evaluated [0..1]
		float TargetAlpha = 0.0f;  // Desired [0 or 1]
		float DurationSec = 0.65f; // 0.65 s pocket/interior, 1.15 s heavy blast
		float HoldOpenSec = 0.0f;  // Remaining auto-close delay (3.0 s once clear)
		float TriggerRadiusCm = 275.0f;
		float TriggerMaxDzCm = 220.0f;
		bool bLeavesBlocking = true;
		ESiteDoorLedState LedState = ESiteDoorLedState::None;

		TObjectPtr<UStaticMeshComponent> LeafA = nullptr;
		TObjectPtr<UStaticMeshComponent> LeafB = nullptr;
		TObjectPtr<UStaticMeshComponent> LedStrip = nullptr;
	};

	struct FElevatorStop
	{
		int32 FloorIdx = 0;
		FString Label;
		double ZLocalM = 0.0;
		FVector PortalLocalCm = FVector::ZeroVector;
		double DoorFacingYawDeg = 0.0;
		bool bHasDoorFacing = false;

		// Synchronized bi-parting outer shaft landing doors + illuminated overhead transom strip.
		float OuterDoorOpenAlpha = 0.0f;
		bool bOuterDoorsBlocking = true;
		FVector OuterPortalCenterLocalCm = FVector::ZeroVector;
		FVector OuterTangentLocal = FVector::RightVector;
		double OuterDoorWidthCm = 170.0;
		double OuterDoorHeightCm = 240.0;
		ESiteDoorLedState TransomLedState = ESiteDoorLedState::None;
		TObjectPtr<UStaticMeshComponent> OuterDoorL = nullptr;
		TObjectPtr<UStaticMeshComponent> OuterDoorR = nullptr;
		TObjectPtr<UStaticMeshComponent> TransomLed = nullptr;
	};

	struct FElevatorRuntime
	{
		FString ShaftId;
		FString Domain;
		FString Style;
		TArray<FElevatorStop> Stops;
		int32 CurrentStopIdx = 0;
		int32 TargetStopIdx = 0;
		double CurrentZLocalCm = 0.0;
		double StartZLocalCm = 0.0;
		double SpeedCmPerSec = 450.0;
		double TravelElapsedSec = 0.0;
		double TravelDurationSec = 0.0;
		double CurrentYawDeg = 0.0;
		double StartYawDeg = 0.0;
		double TargetYawDeg = 0.0;
		bool bMoving = false;
		EElevatorPhase Phase = EElevatorPhase::IdleOpen;
		float PhaseElapsedSec = 0.0f;
		float CabDoorOpenAlpha = 1.0f;
		bool bCabDoorsBlocking = false;
		bool bFittedSalvageCar = false;
		double CabDoorWidthCm = 170.0;
		double CabDoorHeightCm = 240.0;
		double CabDoorFrontOffsetYCm = -130.0;
		FVector CabOriginLocalCm = FVector::ZeroVector;
		FVector CabSizeCm = FVector(290.0, 290.0, 310.0);
		double CabYawDeg = 0.0;
		TObjectPtr<UStaticMeshComponent> CabMesh = nullptr;
		TObjectPtr<UStaticMeshComponent> CabDoorL = nullptr;
		TObjectPtr<UStaticMeshComponent> CabDoorR = nullptr;
		TArray<FVector> CallPanelLocalCm;
		TArray<int32> CallPanelFloorIdx;
		// Optional fitted in-cab and foyer screen surfaces.
		FVector ScreenInCabCm = FVector::ZeroVector;
		bool bMountAtPanel = false;
	};

	ASpaceSite();

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	virtual FString InteractPrompt(const ASpaceCharacter& By) const override;
	virtual void Interact(ASpaceCharacter& By) override;

	/**
	 * Builds the place called Name ("station", "outpost") where the actor stands. Place is its
	 * index among the system's places and Title its name for the pilot. False if its content
	 * has not been built. The surveyed NEXT capital can use its own piers
	 * and skirts instead of generating a second set when bound to terrain.
	 */
	bool Build(const FString& Name, int32 Place, const FString& Title, bool bUseAuthoredSupports = false);

	/** Whether the content for a place has been built. */
	static bool Exists(const FString& Name);

	const TArray<ASpaceShip::FPad>& Pads() const { return LandingPads; }
	const FSpaceOrbitalShuttle* RimShuttle() const { return OrbitalShuttle.Get(); }
	const FSpaceScenicFerry* ScenicFerry() const;
	bool HasMeridianTransfer(const FVector& ReaderM, const FVector& DestinationM) const;
	const FSpaceStreetcar* Streetcars() const;
	const FSpaceSaffronRun* SaffronRun() const { return MarketRun.Get(); }
	const FSpaceTernHouse* TernHouse() const { return GuestHouses.Get(); }
	FSpaceRainHouse* RainHouse() const { return WaterGuild.Get(); }
	FSpaceArcades* Arcades() const { return ArcadeShops.Get(); }
	const FSpaceQuarterLights* PassageLights() const { return QuarterLighting.Get(); }
	const FSpaceQuarterWalks* PassageWalks() const { return QuarterWalks.Get(); }
	/** Whoever uses the seats and counters of those quarters. */
	const FSpaceQuarterPatrons* Patrons() const { return QuarterPatrons.Get(); }
	FSpaceQuarterPatrons* Patrons() { return QuarterPatrons.Get(); }
	const struct FSpaceCarryYards* Carrying() const { return CarryYards.Get(); }
	FSpaceStreetLife* StreetLife() const { return WorkingStreets.Get(); }
	bool HasRainPost(int32 Index) const;
	bool HasShuttleGate() const { return ShuttleResidentCount>0; }
	bool HasShuttlePost(int32 Index) const
	{
		const int32 Limit=Spots.Num()-ConcordResidentCount;
		return Index>=Limit-ShuttleResidentCount && Index<Limit && Spots.IsValidIndex(Index)
			&& Spots[Index].Pose==TEXT("serve_side");
	}
	const TArray<FSpot>& PeopleSpots() const { return Spots; }
	bool HasConcordPost(int32 Index) const
	{
		return ConcordResidentCount > 0 && Index >= Spots.Num() - ConcordResidentCount && Spots.IsValidIndex(Index)
			&& (Spots[Index].Role == TEXT("bartender") || Spots[Index].Role == TEXT("trader"));
	}
	const TArray<TArray<FVector>>& WalkPaths() const { return Paths; }
	/** The people put here by Populate. */
	const TArray<TObjectPtr<AActor>>& Folk() const { return People; }
	/** Shown, or put away with its people while the player is in another system (SpaceGalaxyTravel.cpp). */
	void SetShown(bool bShown,bool bKeepBerth=false);
	int32 PlaceIndex() const { return SitePlace; }

	// --- getting about the place ---------------------------------------------------------
	//
	// The report's walks, cut into short steps and joined to one another and to the spots where
	// people stand wherever the way between is clear and level: a net of points anyone can
	// find a way across. (The engine's own navigation assumes one "up" for the whole world.)

	/** The way from one point of the place to another, as points of its floor; the last is To itself. Empty if there is none. */
	TArray<FVector> Route(const FVector& FromCm, const FVector& ToCm, bool* bKeepTurns = nullptr) const;
	/** Walkable connections to the pedestrian network for a visitor off the authored walks. */
	TArray<FVector> Directions(const FVector& FromFloorCm, const FVector& ToFloorCm, const AActor* Visitor, const AActor* Contact, bool bLocalSearch = true) const;
	/** The point of the net nearest somewhere, or -1 if the net is empty. */
	int32 NearestNode(const FVector& AtCm) const;
	const TArray<FVector>& NavNodes() const { return Nodes; }
	/** Whether a spot can be reached across the net. */
	bool SpotReachable(const int32 Spot) const { return SpotNodes.IsValidIndex(Spot) && SpotNodes[Spot] >= 0; }
	/** A point of the net far from somewhere: where people run to. */
	FVector Refuge(const FVector& FromCm, uint32 Seed) const;
	/** Where people come into the place and leave it. */
	FVector Gate() const { return GateCm; }

	/** Spots are taken by one person at a time. Finds a free one for a use ("sit", "lean", "stand", or a role), nearest a point; -1 if none. */
	int32 FreeSpot(const FString& RoleOrPose, const FVector& NearCm, const AActor* For, uint32 Seed) const;
	bool TakeSpot(int32 Spot, AActor* By);
	void LeaveSpot(int32 Spot, const AActor* By);
	const AActor* SpotUser(const int32 Spot) const { return Users.IsValidIndex(Spot) ? Users[Spot].Get() : nullptr; }
	/** The pad nearest a point that has a ship stood on it now; -1 if none. */
	int32 BusyPad(const class ASpaceShip* Ship) const;

	/** Where arriving ships should come out, and what they should face; false if the report gives none. */
	bool Approach(FVector& OutAtCm, FVector& OutFaceCm) const;

	/** A named point of the report's "player_spots" ("arrivals", "bike_parking"); false if it has none. */
	bool PlayerSpot(const FString& Key, FVector& OutAtCm, FVector& OutFacing) const;

	/** Whether this site was built from a native Blender-exported modular v2 JSON (spacegame_modular_site_v2). */
	bool IsModularV2() const { return bIsModularV2; }

	/**
	 * Converts a JSON site-space point (metres) to actor-local UE coordinates (cm).
	 * Modular v2 sites are authored in Blender's right-handed Z-up frame and imported via glTF
	 * (Blender (Xb, Yb, Zb) -> glTF (Xb, Zb, -Yb) -> UE Interchange (Xb, -Yb, Zb)*100), so their
	 * isometric image in UE left-handed space reflects Y -> -Y across the site.
	 * Legacy /Game/Blocks sites stay in their original (X, Y, Z)*100 frame.
	 */
	static FVector SiteLocalCm(const FVector& PlaceM, const bool bModularV2)
	{
		return bModularV2
			? FVector(PlaceM.X * 100.0, -PlaceM.Y * 100.0, PlaceM.Z * 100.0)
			: (PlaceM * 100.0);
	}

	/** Inverse of SiteLocalCm. Both the room streamer and eye meter compare against the authored frame. */
	static FVector SiteMetersFromLocalCm(const FVector& LocalCm, const bool bModularV2)
	{
		return FVector(LocalCm.X / 100.0, (bModularV2 ? -LocalCm.Y : LocalCm.Y) / 100.0, LocalCm.Z / 100.0);
	}

	/** Converts a JSON site-space direction vector into actor-local UE direction space. */
	static FVector SiteLocalDirection(const FVector& Direction, const bool bModularV2)
	{
		const FVector Local = bModularV2 ? FVector(Direction.X, -Direction.Y, Direction.Z) : Direction;
		return Local.GetSafeNormal();
	}

	/**
	 * Converts a JSON instance pose [x, y, z, yaw, pitch, roll, scale] (metres / degrees) into an
	 * actor-local UE FTransform.
	 * - Modular v2 (bModularV2 = true): conjugates Blender's Euler((roll, pitch, yaw), 'XYZ')
	 *   right-handed rotation by M_y = diag(1, -1, 1), yielding exact UE FRotator(-pitch, -yaw, +roll)
	 *   at location (x, -y, z) * 100 cm.
	 * - Legacy blocks (bModularV2 = false): legacy meshes were built with to_blender(f,r,u)=(-r,-f,u),
	 *   so their UE local +Y is forward and they rotate by FRotator(pitch, yaw - 90, roll).
	 */
	static FTransform InstanceLocalTransform(
		const FVector& PosM,
		const double YawDeg,
		const double PitchDeg,
		const double RollDeg,
		const FVector& Scale3D,
		const bool bModularV2)
	{
		const FVector LocCm = SiteLocalCm(PosM, bModularV2);
		const FRotator Rot = bModularV2
			? FRotator(-PitchDeg, -YawDeg, RollDeg)
			: FRotator(PitchDeg, YawDeg - 90.0, RollDeg);
		const FVector SafeScale(
			FMath::Max(Scale3D.X, 0.01),
			FMath::Max(Scale3D.Y, 0.01),
			FMath::Max(Scale3D.Z, 0.01));
		return FTransform(Rot, LocCm, SafeScale);
	}

	static FTransform InstanceLocalTransform(
		const FVector& PosM,
		const double YawDeg,
		const double PitchDeg,
		const double RollDeg,
		const double Scale,
		const bool bModularV2)
	{
		return InstanceLocalTransform(PosM, YawDeg, PitchDeg, RollDeg, FVector(FMath::Max(Scale, 0.01)), bModularV2);
	}

	/**
	 * Returns deterministic human-scale (1.78 m MetaHuman) calibration factors (Sx, Sy, Sz)
	 * for freestanding street/interior props (bollards, deck curbs, cover barricades, safety rails,
	 * benches, chairs, sofas, tables, desks, bins, kiosks, crates, and drums).
	 * Always returns FVector::OneVector for structural walls, floors, stairs, doors, roofs,
	 * arches, columns, and exterior building shells.
	 */
	static FVector GetHumanScalePropCalibration(const FString& PartId);

	/**
	 * Computes the final calibrated 3D instance scale for PartId given its JSON AuthoredScale:
	 * normalizes overly inflated authored scales (> 1.05) on calibrated freestanding props,
	 * bollards, or curbs down to 1.0 before multiplying by GetHumanScalePropCalibration(PartId).
	 */
	static FVector ComputeCalibratedPropScale(const FString& PartId, double AuthoredScale);

	/** Occupied volume inside the fitted assembly hall, feathered at the entrance. */
	double ChamberDepthAt(const FVector& WorldEyeCm) const;

	/** A point given in the place's own space, metres, as a place in the world. */
	FVector ToWorld(const FVector& PlaceM) const { return GetActorTransform().TransformPositionNoScale(SiteLocalCm(PlaceM, bIsModularV2)); }
	FVector ToWorldDirection(const FVector& Direction) const { return GetActorTransform().TransformVectorNoScale(SiteLocalDirection(Direction, bIsModularV2)).GetSafeNormal(); }

	/**
	 * Puts people at the report's spots and on its paths. With the factions given, each is a
	 * person of the place's own (the same one every time, with a name, a rank and a pack), and
	 * the dead stay dead.
	 */
	void Populate(uint32 Seed, class FSpaceFactions* Factions = nullptr);
	/** Sends everyone away and puts the place's people in it afresh, as the factions now have them (after it has changed hands). */
	void Repopulate(class FSpaceFactions* Factions);

	/** Registers per-footprint foliage/ground-cover clearings on Planet for every physical building, pad, walkway, and clear_box. */
	void RegisterPlanetClearings(class APlanetActor* InPlanet);
	/** Removes all foliage clearings previously registered on Planet (also called automatically in EndPlay). */
	void ClearPlanetClearings();

	/**
	 * Binds this built site to InPlanet: registers per-footprint foliage clearings, then builds
	 * terrain-adaptive deep foundation plinths, uphill retaining walls, and automatic structural
	 * girder pylons + cross-bracing beneath ramps, walkways, and cantilevered landing pads.
	 * Idempotent via bBuiltAdaptiveFoundations.
	 */
	void BindToPlanet(class APlanetActor* InPlanet);

	/** Pure math descriptor & evaluator for adaptive ramp/pad support drop and pylon Z-scaling. */
	struct FAdaptiveSupportDropResult
	{
		bool bNeedsSupport = false;
		double DropM = 0.0;
		double PlungeDepthM = 0.0;
		double ScaleZ = 0.0;
		double AnchorTopLocalZM = 0.0;
		bool bAddCrossBracing = false;
	};
	static FAdaptiveSupportDropResult ComputeAdaptiveSupportDrop(
		double DeckUndersideLocalZM,
		double TerrainLocalZM,
		double MeshNominalSpanM = 64.0,
		double MinGapThresholdM = 0.25,
		double EmbedDepthM = 1.50,
		double TopOverlapM = 0.15,
		double BraceThresholdM = 1.80);

	/** Builds PerFootprintMicroGrade SitePadPatch descriptors from a site JSON report's pads & clear_boxes. */
	static bool BuildMicroGradePatchesFromReport(
		const FString& Name,
		TArray<planet::TerrainModel::SitePadPatch>& OutPatches,
		double& OutOuterBoundRadiusM,
		double DefaultBlendM = 14.0);

	/** Builds PerFootprintMicroGrade SitePadPatch descriptors from this built site's footprints & pads. */
	void BuildMicroGradePatches(
		TArray<planet::TerrainModel::SitePadPatch>& OutPatches,
		double& OutOuterBoundRadiusM,
		double DefaultBlendM = 14.0) const;

	/** Parses an ESiteGradeMode::TerracedCityField heightfield + flat pad patches from a city JSON report's "terrace_field" block. */
	static bool BuildTerraceFieldFromReport(
		const FString& Name,
		planet::TerrainModel::SiteTerraceField& OutField,
		TArray<planet::TerrainModel::SitePadPatch>& OutPadPatches);

	bool HasTerraceField() const { return bHasTerraceField; }
	const planet::TerrainModel::SiteTerraceField& TerraceField() const { return ParsedTerraceField; }
	const TArray<planet::TerrainModel::SitePadPatch>& TerracePadPatches() const { return ParsedTerracePadPatches; }
	/** Applies (or upgrades a co-located flat disc site on InPlanet to) this city's TerracedCityField. Idempotent. */
	void ApplyTerraceFieldToPlanet(class APlanetActor* InPlanet);

	int32 GetAutoFoundationSkirtsSpawned() const { return AutoFoundationSkirtsSpawned; }
	int32 GetAutoSupportPylonsSpawned() const { return AutoSupportPylonsSpawned; }

	/** Explicitly authored site-local structural support pylon parsed from JSON "support_pylons". */
	struct FManualSupportPylon
	{
		FVector SiteLocalTopCm = FVector::ZeroVector;
		double WidthM = 10.0;
		double LocalYawDeg = 0.0;
	};
	bool UsesAutoSupportPylons() const { return bAutoSupportPylons; }
	const TArray<FManualSupportPylon>& ManualPylons() const { return ManualSupportPylons; }

	// --- physicalized elevators (Track M4 + Track A1-Site 6-phase synchronized doors) ----
	const TArray<FElevatorRuntime>& Elevators() const { return ElevatorRuntimes; }
	bool HasMovingElevator() const;
	bool IsInsideElevator(const FVector& WorldPosCm) const;
	bool FindNearbyElevator(const FVector& WorldPosCm, int32& OutElevIdx, int32& OutNextStopIdx, FString& OutPrompt,
		const ASpaceCharacter* Observer = nullptr) const;
	bool ActivateElevator(int32 ElevIdx, int32 TargetStopIdx);
	bool CommandElevatorToStop(int32 ElevIdx, int32 StopIdx);
	bool GetElevatorTelemetry(
		int32 ElevIdx,
		FString& OutTitle,
		int32& OutCurrentStop,
		int32& OutTargetStop,
		int32& OutPhase,
		float& OutDoorOpenAlpha,
		float& OutProgress01,
		TArray<FString>& OutStopLabels,
		TArray<double>& OutStopElevationsM) const;
	void StepElevators(float DeltaSeconds);

	// --- sliding sci-fi building & interior doors (Track A1-Site) ------------------------
	const TArray<FSiteSlidingDoorRuntime>& SlidingDoors() const { return SlidingDoorRuntimes; }
	int32 SlidingDoorCount() const { return SlidingDoorRuntimes.Num(); }
	bool HasMovingSlidingDoor() const;
	bool CommandSlidingDoor(int32 DoorIdx, bool bWantOpen, bool bLocked = false);
	bool ToggleSlidingDoor(int32 DoorIdx);
	void StepSlidingDoors(float DeltaSeconds, const TArray<FVector>* ExtraOccupantsWorldCm = nullptr);

	// --- diegetic terminal/screen mount descriptors & live clickable screens (Seam B) ----
	const TArray<FSiteTerminalMount>& TerminalMounts() const { return SiteTerminalMounts; }
	void BuildDiegeticTerminals();
	void TickDiegeticTerminals(float DeltaSeconds, const FVector& ViewerWorldCm);
	int32 DiegeticTerminalCount() const { return DiegeticTerminals.Num(); }
	const TArray<TObjectPtr<USpaceDiegeticScreenComponent>>& GetDiegeticTerminals() const { return DiegeticTerminals; }
	const FString& GetSiteTitle() const { return SiteTitle; }

	// --- near-field multi-room city interior streaming (Track Q6: 28 m load / 45 m unload) ---
	bool LoadCityInteriorManifest(const FString& InCitySlug, bool bUseModularV2Frame = true,
		const TArray<TSharedPtr<FJsonValue>>* FittedTowers = nullptr);
	void ConfigureCityInteriorStreaming(double InLoadRadiusM, double InUnloadRadiusM, int32 InMaxActiveBuildings = 10);
	FSpaceCityInteriorStreamer::FStreamDelta UpdateCityInteriorStreaming(const FVector& InViewerWorldCm);
	void ClearStreamedCityInteriors();
	bool HasCityInteriorManifest() const { return bHasCityInteriorManifest; }
	int32 ActiveStreamedBuildingCount() const { return StreamedInteriorByBuilding.Num(); }
	int32 ActiveStreamedComponentCount() const { return StreamedInteriorComponents.Num(); }
	int32 StreamedInteriorNpcCount() const { return StreamedInteriorNpcs.Num(); }
	void SetSpawnStreamedInteriorNpcs(const bool bInEnable) { bSpawnStreamedInteriorNpcs = bInEnable; }
	const TArray<TObjectPtr<class ASpaceNpc>>& GetStreamedInteriorNpcs() const { return StreamedInteriorNpcs; }
	const FSpaceCityInteriorManifest& CityInteriors() const { return CityInteriorManifest; }
	const FSpaceCityInteriorStreamer& CityInteriorStreamerState() const { return CityInteriorStreamer; }

	// --- Phase B Smart-Object Registry, Circadian Schedule & Conversations (Track B3-World) ---
	FSpaceSmartObjectRegistry& SmartObjects() { return SmartObjectRegistry; }
	const FSpaceSmartObjectRegistry& SmartObjects() const { return SmartObjectRegistry; }
	FSpaceNpcDailySchedule& ScheduleDirector() { return DailySchedule; }
	const FSpaceNpcDailySchedule& ScheduleDirector() const { return DailySchedule; }
	FSpaceConversationDirector& Conversations() { return ConversationDirector; }
	const FSpaceConversationDirector& Conversations() const { return ConversationDirector; }
	int32 RegisteredSmartObjectSlotCount() const { return SmartObjectRegistry.LiveSlotCount(); }
	int32 ActiveNearFaceLodCount() const { return ActiveNearFaceCount; }
	void SetSiteTimeOfDayHours(double InHours)
	{
		SiteTimeOfDayHours = FSpaceNpcDailySchedule::NormalizeTimeOfDayHours(InHours);
		bManualTimeOfDayOverride = true;
	}
	double GetSiteTimeOfDayHours() const { return SiteTimeOfDayHours; }
	const FString& SiteName() const { return SiteKeyName; }
	bool EnsureSmartObjectDefinitionsLoaded();
	ESpaceNpcRegion SiteNpcRegion() const;
	static FName SlotKindMaskToFName(uint32 InSlotKindMask);

private:
	struct FFootprintClearing
	{
		FTransform RelTransform = FTransform::Identity;
		FBox BoxCm = FBox(ForceInit);
		bool bTreesAndRocksOnly = false;
	};
	TArray<FFootprintClearing> ClearFootprints;

	struct FPlacedModularPiece
	{
		FString BlockName;
		FTransform LocalTransform = FTransform::Identity;
		FBox LocalScaledBoxCm = FBox(ForceInit);
		FVector CalibratedScale = FVector::OneVector;
		TWeakObjectPtr<UHierarchicalInstancedStaticMeshComponent> HismComp;
		int32 InstanceIndex = INDEX_NONE;
		FTransform OriginalInstanceTransform = FTransform::Identity;
	};
	TArray<FPlacedModularPiece> PlacedModularPieces;
	bool bAutoSupportPylons = true;
	TArray<FManualSupportPylon> ManualSupportPylons;
	bool bBuiltAdaptiveFoundations = false;
	int32 AutoFoundationSkirtsSpawned = 0;
	int32 AutoSupportPylonsSpawned = 0;

	bool bHasTerraceField = false;
	bool bAppliedTerraceFieldToPlanet = false;
	planet::TerrainModel::SiteTerraceField ParsedTerraceField;
	TArray<planet::TerrainModel::SitePadPatch> ParsedTerracePadPatches;
	bool bHasInteriorDeltaZField = false;
	planet::TerrainModel::SiteTerraceField InteriorDeltaZField;

	UPROPERTY()
	TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>> AdaptiveFoundationComps;

	void DestroyAdaptiveFoundations();
	void BuildTerrainAdaptiveFoundations(class APlanetActor* HostPlanet);
	void BuildAdaptiveRampAndPadSupports(class APlanetActor* HostPlanet);
	UHierarchicalInstancedStaticMeshComponent* FindOrCreateAdaptiveMeshHism(
		TMap<FString, UHierarchicalInstancedStaticMeshComponent*>& Cache,
		const FString& MeshAssetPath);
	double SamplePlanetTerrainLocalZM(
		class APlanetActor* HostPlanet,
		const FTransform& SiteWorldXf,
		const FVector& SiteLocalPosCm) const;
	bool SampleTerraceLocalZM(
		const FVector& SiteLocalPosCm,
		double& OutHeightM,
		double& OutMaskWeight) const;
	void ApplyTerraceDeltaToInteriorManifest();

	bool bIsOpenPitMine = false;
	TWeakObjectPtr<class APlanetActor> ClearedPlanet;
	TArray<int32> PlanetClearingIds;
	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Look;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Solid;

	UPROPERTY()
	TArray<TObjectPtr<AActor>> People;

	/** A place laid out from blocks: one of these for each block in each palette it uses. */
	UPROPERTY()
	TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>> Blocks;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> BlockLooks;

	/** GC-rooted movable static mesh components for physicalized elevator cabs. */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> ElevatorCabMeshes;

	/** GC-rooted movable static mesh components for synchronized elevator inner/outer doors & transoms. */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> ElevatorDoorMeshes;

	/** GC-rooted movable static mesh components for persistent outpost/site sliding blast doors. */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> PersistentSlidingDoorMeshes;

	/** GC-rooted dynamically streamed city interior wall, door, prop & light components (Track Q6). */
	UPROPERTY()
	TArray<TObjectPtr<USceneComponent>> StreamedInteriorComponents;

	/** GC-rooted live MetaHuman NPC occupants spawned inside streamed enterable city interiors. */
	UPROPERTY()
	TArray<TObjectPtr<class ASpaceNpc>> StreamedInteriorNpcs;

	/** GC-rooted live interactive 3D world-space diegetic terminals (elevators, doors, pads — Seam B). */
	UPROPERTY()
	TArray<TObjectPtr<USpaceDiegeticScreenComponent>> DiegeticTerminals;

	struct FDiegeticTerminalBinding
	{
		FSiteTerminalMount::EKind Kind = FSiteTerminalMount::EKind::SlidingDoor;
		int32 TargetIndex = INDEX_NONE;
		int32 StopIndex = INDEX_NONE;
		FString FallbackLabel;
	};
	TArray<FDiegeticTerminalBinding> DiegeticTerminalBindings;
	double DiegeticTerminalSyncAccumSec = 0.0;
	FString SiteTitle;
	void DestroyDiegeticTerminals();

	TArray<FElevatorRuntime> ElevatorRuntimes;
	TSharedPtr<FSpaceMeridianTransit> NextTransit;
	int32 ConcordResidentCount = 0;
	int32 SaffronResidentCount = 0;
	int32 GardenResidentCount = 0;
	int32 ShuttleResidentCount = 0;
	TSharedPtr<FSpaceSaffronRun> MarketRun;
	TSharedPtr<FSpaceTernHouse> GuestHouses;
	TSharedPtr<FSpaceRainHouse> WaterGuild;
	TSharedPtr<FSpaceMedinaCraft> MedinaCraft;
	TSharedPtr<FSpaceSiteEnamels> SiteEnamels;
	TSharedPtr<FSpaceKharisType> KharisType;
	TSharedPtr<FSpaceSettlementCraft> CraftFinishes;
	TSharedPtr<FSpaceKharisSouk> KharisSouk;
	TSharedPtr<FSpaceArcades> ArcadeShops;
	TSharedPtr<FSpaceMeridianHomes> FittedHomes;
	TSharedPtr<FSpaceStreetLife> WorkingStreets;
	TSharedPtr<FSpaceQuarterLights> QuarterLighting;
	TSharedPtr<FSpaceQuarterWalks> QuarterWalks;
	friend struct FSpaceQuarterWalks;
	TSharedPtr<FSpaceQuarterPatrons> QuarterPatrons;
	TSharedPtr<struct FSpaceCarryYards> CarryYards; // loads being shifted beside the pads
	friend struct FSpaceCarryYards;
	TSharedPtr<struct FSpaceTownsfolk> Townsfolk; // the people of a town besides those its plan names
	friend struct FSpaceTownsfolk;
	friend struct FSpaceCarryTake;
	friend struct FSpaceDailyLife;
	friend struct FSpaceQuarterPatrons;
	bool ValidateAndSnapSpawnFloor(const FVector& RawAtCm, FVector& OutSafeCm, bool bIsSitSpot,
		bool bExact = false) const;
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> UptownClock;
	int32 SeededStaffCount = INDEX_NONE;
	TSharedPtr<FSpaceOrbitalShuttle> OrbitalShuttle;
	TArray<FSiteSlidingDoorRuntime> SlidingDoorRuntimes;
	TMap<FIntPoint, TArray<int32>> SlidingDoorGrid;
	TArray<FSiteTerminalMount> SiteTerminalMounts;
	double DoorProximityAccumSec = 0.0;
	FSpaceCityInteriorManifest CityInteriorManifest;
	FSpaceCityInteriorStreamer CityInteriorStreamer;
	bool bHasCityInteriorManifest = false;
	double CityInteriorTickAccumSec = 0.0;
	FVector LastInteriorStreamViewerCm = FVector(1.0e12, 1.0e12, 1.0e12);
	TMap<int32, TArray<TWeakObjectPtr<USceneComponent>>> StreamedInteriorByBuilding;
	TMap<int32, TArray<TWeakObjectPtr<class ASpaceNpc>>> StreamedInteriorNpcsByBuilding;
	bool bSpawnStreamedInteriorNpcs = true;
	TMap<FString, TWeakObjectPtr<UStaticMesh>> StreamedPropMeshCache;
	TMap<FString, TWeakObjectPtr<UMaterialInterface>> StreamedInteriorMatCache;
	int32 OccupiedInteriorBuildingIdx = INDEX_NONE;
	TArray<int32> SuppressedExteriorPieceIndices;
	TArray<int32> SuppressedNeighborBuildings;
	struct FBastionLamp
	{
		TWeakObjectPtr<USceneComponent> Light;
		int32 BuildingIndex;
		double BottomM, TopM;
	};
	TArray<FBastionLamp> BastionLamps;
	void UpdateBastionLamps(double EyeZ,bool bLog);
	friend struct FSpaceMedinaServiceTake;

	// --- Phase B Smart-Object Registry, Circadian Schedule & Social Director (Track B3-World) ---
	FSpaceSmartObjectRegistry SmartObjectRegistry;
	FSpaceNpcDailySchedule DailySchedule;
	FSpaceConversationDirector ConversationDirector;
	bool bSmartObjectDefsLoaded = false;
	int32 ActiveNearFaceCount = 0;
	uint64 LastResidentRigFrame = MAX_uint64;
	float ConversationRefreshAccum = 0.5f;
	double SiteTimeOfDayHours = 12.0;
	bool bManualTimeOfDayOverride = false;
	FString SiteKeyName;
	TSet<int32> StreamedSmartObjectBuildings;
	FName ResolvedSiteKey() const;
	void EvictSmartClaimsForBuilding(int32 InBuildingIndex);
	void TickLivingWorldDirector(float DeltaSeconds);
	void UpdateResidentVisibility();

	void RefreshNpcConversationClusters();
	void RefreshNearFaceLodBudget();

	bool BuildBlocks(const TSharedPtr<FJsonObject>& Report);
	void BuildElevators(const TSharedPtr<FJsonObject>& Report);
	void BuildElevatorDoorsAndMounts(int32 ElevIdx);
	void UpdateElevatorDoorsVisual(FElevatorRuntime& Elev, int32 ActiveStopIdx, float InnerAlpha, float OuterAlpha);
	void ApplyDoorLedMaterial(UStaticMeshComponent* LedComp, ESiteDoorLedState& InOutCachedState, ESiteDoorLedState NewState);
	int32 SpawnSlidingDoorRuntime(
		const FString& InDoorId,
		int32 InOwnerBuildingIdx,
		ESiteDoorStyle InStyle,
		const FVector& InOriginLocalCm,
		const FVector& InNormalLocal,
		const FVector& InTangentLocal,
		double InWidthCm,
		double InHeightCm,
		double InThicknessCm,
		double InSingleSlideSign,
		bool bInLocked,
		UMaterialInterface* InLeafMat,
		TArray<TWeakObjectPtr<USceneComponent>>* OutBuildingComponents);
	void ApplySlidingDoorVisual(FSiteSlidingDoorRuntime& Door);
	void RebuildSlidingDoorGrid();
	void DestroyPersistentSlidingDoors();
	bool FindNearbyManualSlidingDoor(const FVector& WorldPosCm, int32& OutDoorIdx, FString& OutPrompt,
		const ASpaceCharacter* Observer = nullptr) const;
	void SpawnStreamedBuildingInterior(int32 BuildingIndex);
	void DespawnStreamedBuildingInterior(int32 BuildingIndex);
	void RestoreSuppressedExteriorPieces();
	void UpdateInteriorExteriorOcclusion(const FVector& ViewerSiteM);
	void PopulateStreamedBuildingOccupants(int32 BuildingIndex);
	void DespawnStreamedBuildingOccupants(int32 BuildingIndex);
	UStaticMesh* ResolveStreamedPropMesh(const FSpaceCityInteriorProp& Prop);
	UMaterialInterface* ResolveStreamedInteriorMaterial(const FString& AssetPath);
	FTransform ElevatorCabLocalTransform(const FElevatorRuntime& Elev) const;
	bool IsPointInsideElevatorCab(const FElevatorRuntime& Elev, const FVector& LocalPosCm) const;
	/** A line against what is solid of the place itself (its plain model, or its blocks). */
	bool Trace(FHitResult& Hit, const FVector& A, const FVector& B) const;

	void BuildNav();
	bool ClearWay(const FVector& A, const FVector& B) const;
	bool QuarterConnection(const FVector& A, const FVector& B) const;

	TArray<FVector> Nodes;
	TSharedPtr<struct FSpaceSiteRouting> WalkIndex;
	TArray<int32> SpotNodes;
	TArray<TWeakObjectPtr<AActor>> Users;
	FVector GateCm = FVector::ZeroVector;

	TArray<ASpaceShip::FPad> LandingPads;
	TArray<FSpot> Spots;
	TArray<TArray<FVector>> Paths;
	// Two-point doors and passages connect streets but do not add
	// pedestrian spawn slots or renumber saved residents.
	TArray<TArray<FVector>> Passages;
	TSet<int32> OpenWalks;
	TMap<FString, FSpot> PlayerSpots;
	int32 SitePlace = -1;
	uint32 PeopleSeed = 0;
	bool bIsModularV2 = false;
	FString SiteWeatheringBiome = TEXT("temperate");
	float SiteWeatheringValues[5] = { 0.46f, 0.14f, 0.44f, 0.48f, 0.45f };
	bool bHasApproach = false;
	FVector ApproachAtCm = FVector::ZeroVector;
	FVector ApproachFaceCm = FVector::ZeroVector;
};

/**
 * Someone who lives or works at a place. They stand where they belong, or stroll a round of
 * it; they turn to whoever comes close, and have a few words to say (F).
 */
UCLASS()
class SPACEGAME_API ASpaceNpc : public AActor, public ISpaceInteractable, public ISpaceDamageable
{
	GENERATED_BODY()

public:
	ASpaceNpc();

	/** Returns true when runtime NPC spawning is disabled (via -NoNpcs CLI flag or space.NoNpcs=1 CVar). */
	static bool AreNpcsDisabled();

	virtual void Tick(float DeltaSeconds) override;

	/** Stands them at a point of the floor, facing a way, as one of the roles a place's report names. */
	void Stand(const FString& Role, uint32 Seed, const FVector& FloorCm, const FVector& Facing, const FVector& Up, int32 Place = -1, bool bDeferAppearance = false, uint32 Portrait = 0, uint32 Voice = 0);
	/** The role as the place's report gives it ("trader", "dock_master", ...), and the place they belong to. */
	const FString& Trade() const { return RawRole; }
	int32 HomePlace() const { return Home; }
	const ASpaceSite* BelongsTo() const { return Site; }
	/** Assigned workplace in world cm. Remains stable while walking a shift. */
	FVector WorkPost() const
	{
		return !bStreetcarDriver && Site && Site->PeopleSpots().IsValidIndex(MySpot) ? Site->PeopleSpots()[MySpot].AtCm : PostCm;
	}
	bool CanConverse() const;
	bool IsStreetcarDriver() const { return bStreetcarDriver; }
	bool FindTalkApproach(const ASpaceCharacter* Visitor, FVector& OutFloor) const;
	FVector TalkPoint() const;
	bool ClearToSpeak(const ASpaceCharacter& Visitor, const FVector& From) const;
	void HearIntroduction();
	void ContinueGreeting() { bInDialogue = true; }
	void RespondToPlayer(const FString& Words, ESpaceConversationMood Tone, bool bExplain);
	bool CanRepeatReply() const { return bInDialogue && bVoicedReply; }
	bool RepeatReply(const FString& Words);
	void EndDialogue();
	bool InDialogue() const { return bInDialogue; }
	bool BeginTableService(SpaceRefreshment::EDrink Type, FVector& PickupCm, double& AtSec);
	const UStaticMeshComponent* CounterItem(int32 Item) const;
	const SpaceCounterService::FPose& CounterPose() const { return CounterMotion; }
	/** Accepting directions never removes a counter attendant from a shift. */
	bool CanLeavePost() const;
	bool FreeForWalk() const;
	/** Flight with a friend. They retain their home, identity and daily routine. */
	bool OnDayTrip() const { return DayTrip.IsValid(); }
	bool OnFlightDeck() const;
	bool WaitingByRamp() const;
	bool WalkingHome() const;
	bool InOtherSeat() const;
	bool DayTripReady(bool bInPerson = false) const;
	bool TakeFlightWith(ASpaceShip& Craft, ASpaceCharacter& Guest, bool bInPerson = false);
	void ComeAboard();
	void BackToWork();
	FString TripStatus() const;
	bool ComeOver(ASpaceCharacter* Visitor);
	bool ComingOver() const;
	uint32 SpeakerSeed() const;
	bool UpperVoice() const;
	bool CanShowWay(const ASpaceNpc* Contact) const;
	TSharedPtr<struct FSpaceNeighbourWalk> PlanWalk(ASpaceNpc* Contact, ASpaceCharacter* Visitor) const;
	bool ShowWay(ASpaceNpc* Contact, ASpaceCharacter* Visitor, TSharedPtr<struct FSpaceNeighbourWalk> Plan);
	bool OnNeighbourWalk() const { return NeighbourWalk.IsValid(); }
	bool Leading() const;
	bool WaitingForVisitor() const;
	ASpaceNpc* Introducing() const;
	void StopShowingWay();
	bool InFocus() const { return bInDialogue || Leading() || OnDayTrip(); }
	bool FinishingReply(float TailSeconds = 0.f) const { return ReplyLength > 0.f && ReplyElapsed < ReplyLength + TailSeconds; }
	bool HasTimedVoice() const { return (InFocus() || StreetPeer.IsValid()) && ReplyStep < .02f; }
	bool InStreetTalk() const { return StreetPeer.IsValid(); }
	bool CanPauseForTalk() const;
	bool WatchNeighbour(ASpaceNpc* Other);
	/** The same between two of a crew, who have no street to stand in. */
	bool HearOut(ASpaceNpc* Other);
	/** Said over the intercom: their mouth moves to it, and whoever draws the words is somebody else. */
	void CallOut(const FString& Words);
	float PlayStreetLine(const FString& Line, bool bQuestion);
	void EndStreetTalk();
	void RespondToNeighbour(double Nod) { ListenerResponse = static_cast<float>(Nod); }
	FVector3f SpeechShape() const;
	SpaceSpeech::FViseme SpeechDetail() const;
	USkeletalMeshComponent* BodyMesh() const { return Body; }

	/** Has them stroll round a closed path of points on the floor, starting some way along it. */
	void Stroll(const TArray<FVector>& Loop, double StartShare);

	/** Makes them one of the ship's crew, at a station aboard (a point of the ship's own floor, metres): they go where the ship goes. */
	void Board(class ASpaceShip* InShip, const FVector& StationM, const FString& InName, const FString& InRole, const FString& Says);
	/**
	 * What one of the crew does aboard: Trade is their FSpaceCrew::ERole. An engineer walks to
	 * whatever most needs mending and mends it; security stand their posts and fight boarders;
	 * the rest keep their stations.
	 */
	void SetTrade(int32 InTrade, int32 InSkill);
	/** Their post aboard: which way they face at it, and the seat they take there if it has one. */
	void SetPost(const struct FSpacePostSpec& Post);
	bool IsSeated() const { return Sitting > 0.9; }
	/** Makes them a boarder: hostile, aboard a ship, out for whoever is aboard her. Where they come in is a point of her floor, metres. */
	void BoardAsEnemy(class ASpaceShip* InShip, const FVector& EntryM, uint32 Seed, ESpaceFaction Faction = ESpaceFaction::Kites);
	bool IsAboard(const class ASpaceShip* InShip) const { return Berth == InShip && InShip != nullptr; }

	// --- aboard a ship in a fight: the ship's company and boarders (SpaceAboard.cpp) ---------

	/** What someone aboard has been given to do by the mind of their side (the ship's company, or a boarding party). */
	struct FDuty
	{
		enum class EKind : uint8
		{
			Post,     // the ship's company: their station and their trade, nothing amiss
			Hold,     // stand at a point (by a doorway, behind its edge) and shoot whatever comes through
			Hunt,     // go after Who and put them down
			Shelter,  // keep out of it, at a point well away from the fighting
			Tend,     // go to Who, who is down, and patch them up
			Follow,   // keep by the captain on foot, and fight what they fight
			Secure,   // go to Who, who has given up, and take them
			Advance,  // a boarder: on toward a point, shooting what is met
			Work,     // a boarder at what they came for: the hold stripped, the machinery wrecked, the bridge held
			Withdraw, // a boarder: back to the way in, and off her
			Helm,     // at the controls: to the pilot's seat and into it, to fly her while the captain is away from it
			Mess,     // off watch: a meal, or a word, sat at the mess table
			Galley,   // off watch: at the galley counter, getting something to eat
			Rest,     // off watch: asleep in their berth
			Firefight, // at a fire in a compartment, putting it out
			Patch,    // at a breach in her hull, patching it
			Chore,    // on a quiet watch: a round of her machinery, or a job at one spot
		};
		EKind Kind = EKind::Post;
		bool bTally = false; // a chore of counting what is there, with the list in hand
		FVector AtM = FVector::ZeroVector;      // where to be, in the ship's own space
		FVector FaceM = FVector::ForwardVector; // which way to look when there
		TWeakObjectPtr<AActor> Who;
		bool bPush = false;                     // advancing: keep going under fire (else stop and fight what is in sight)
		FVector SeatM = FVector::ZeroVector;    // a duty at a seat: the floor point under it
		FString Words;                          // what they would say they are doing: "holding the hall door"
		FVector HandM = FVector::ZeroVector;    // a chore at a panel: the middle of its controls
		bool bKneel = false;   // a job at floor level: down on one knee at it
		FName Tool;                             // what is in their hand for it
		double Pace = 1.;                       // how long they leave between one control and the next
	};
	void SetDuty(const FDuty& InDuty);
	/** Their station is the swivel chair of a ship that has one, which seats them itself. */
	bool TakesPortSeat() const;
	/** For a test camera: bends them to their work, or ducks them, for as long as it is called every frame. */
	void HoldForTake(bool bBend, bool bStand = false);
	const FDuty& Duty() const { return Doing_; }
	/** Shot down aboard: alive, bleeding, until patched up or gone. */
	bool IsDown() const { return bDowned; }
	double BleedingFor() const { return BleedLeft; }
	bool IsStable() const { return bDowned && BleedLeft > 1.0e6; }
	/** Shot down aboard (not killed): down where they stand, bleeding. */
	void GoDown(AActor* By);
	/** Patched up by someone: on their feet again with that share of their health (0: the bleeding stopped, still down). */
	void Revive(double Share);
	/** Gives up: weapon down, hands up, out of the fight. */
	void Surrender();
	bool HasGivenUp() const { return bSurrendered; }
	/** Out of the fight for whatever reason: dead, down or given up. */
	bool IsOutOfIt() const { return Health <= 0.0 || bDowned || bSurrendered; }
	bool IsArmed() const { return GunBite > 0.0; }
	bool IsBoarder() const { return bBoarder; }
	int32 SkillLevel() const { return Skill; }
	void SetSkillLevel(const int32 InSkill) { Skill = FMath::Clamp(InSkill, 0, 3); }
	int32 CrewTradeOf() const { return CrewTrade; }
	/** Where aboard they are, metres in the ship's own space; and the ship. */
	const FVector& ShipPoint() const { return AtM; }
	class ASpaceShip* ShipAboard() const { return Berth; }
	/** Standing their ground at a held point, behind its cover (shots at them go wide more often). */
	bool IsInCoverAboard() const { return bHoldingCover; }
	/** How far they stand from where their duty would have them (metres, level). */
	double DutyOffM() const { return FVector::Dist2D(AtM, Doing_.AtM); }
	/** In their berth, lying down. */
	bool IsInBunk() const { return Doing_.Kind == FDuty::EKind::Rest && Route.IsEmpty() && FVector::Dist2D(AtM, Doing_.AtM) < 0.5; }
	/** At the controls and in the seat, ready to fly her. */
	bool IsAtHelm() const { return Doing_.Kind == FDuty::EKind::Helm && Route.IsEmpty() && FVector::Dist2D(AtM, Doing_.AtM) < 0.5 && Sitting > 0.9; }
	/** On their way somewhere aboard (else stood where they are). */
	bool IsWalkingAboard() const { return Route.Num() > 0; }
	/** Patching themself up just now. */
	bool IsPatching() const { return PatchFor > 0.0; }
	double HealthLeft() const { return Health; }
	double HealthShare() const { return FMath::Clamp(Health / FMath::Max(MaxHealth, 1.0), 0.0, 1.0); }

	// --- a mind of their own (SpaceNpcMind.cpp, SpaceNpcLife.cpp) --------------------------

	/** Whose side they are on in a fight: a faction's index, PlayerSide for the player's own people, -1 for nobody's. */
	enum : int32 { PlayerSide = 100 };
	int32 Side() const;
	/** Whether they would fight someone (another person, or the player) on sight. */
	bool IsFoeOf(const AActor* Other) const;
	/** What a fight has done to them and what they have done in it, a bit each (SpaceFightActs.h). */
	int32 FightSeen() const;
	/** Whether they are someone who fights (the watch, raiders, security) rather than someone who runs. */
	bool IsFighter() const { return bFighter; }
	bool IsFighting() const { return Mood == EMood::Fight || Mood == EMood::Search; }
	bool IsAway() const { return bAway; }
	/** The place they live at, with the spot that is theirs: from then on they keep their own hours there. */
	void Settle(class ASpaceSite* InSite, int32 InSpot, bool bStroller);
	/** Told of trouble: a shot heard, a shout from one of their own. */
	void Warn(const FVector& AtCm, AActor* Who);
	/** What they are about, in a few words: "at the counter", "on the round", "having a drink". */
	FString Doing() const;

	/** What one of the player's own people has been told to do on foot. */
	enum class EOrder : uint8 { Post, Follow, Hold };
	void SetOrder(EOrder InOrder);
	EOrder Order() const { return Told; }
	void SetFollowSlot(const int32 Slot) { FollowSlot = Slot; }
	/** Sent home for good once what they turned out for is over: they walk out and are gone. */
	void Dismiss() { bDismissed = true; }
	/** Sends them somewhere on foot over open ground: raiders coming in on a place. */
	void March(const FVector& ToCm);
	/** Their party has broken: they run from it (one of a raiding party, off the way they came and gone). */
	void BreakAndRun(const FVector& FromCm);
	bool IsFleeing() const { return Mood == EMood::Flee; }
	bool IsSitting() const { return Sitting > 0.9; }
	FVector FloorPoint() const { return FloorAt; }
	bool IsOutWithPlayer() const { return bCrew && !Berth; }

	/**
	 * Makes them a raider: armed, and out to shoot the player on sight. They stand on the
	 * planet's own ground (wild places have no floor of their own).
	 */
	void Arm(ASpaceBattle* InBattle, class APlanetActor* InPlanet, uint32 Seed);
	bool IsHostile() const { return bHostile; }
	bool IsDead() const { return Health <= 0.0; }
	/** How much it hurts, 0 to 1, for the face. */
	double Hurting() const;
	/** Makes them a person of the game's own: who they are, by name, and what they are called for their rank. */
	void Bind(int32 InPerson, const FString& InName, const FString& InRank);
	int32 Person() const { return PersonId; }
	uint32 GaitSeed() const { return AppearanceSeed; } uint32 FaceSeed() const { return PortraitSeed; }
	const struct FSpaceDailyLife* DailyLife() const { return Daily.Get(); }
	double StreetVelocityCm() const { return StreetVelocity.Size(); }
	/** The hours they keep, in their own words. */
	FString Day() const;
	virtual void TakeHit(double Damage, const FVector& AtCm, AActor* By) override;
	/** A charge going off near: thrown down by it, or driven back. */
	void TakeBlast(double Damage, const FVector& FromCm, AActor* By);
	/** Near enough to feel one, 0 to 1. */
	static void Shake(ASpaceNpc& Who, const FVector& FromCm, double Hard);

	const FString& Name() const { return Called; }
	const FString& Job() const { return Role; }

	virtual FString InteractPrompt(const ASpaceCharacter& By) const override;
	virtual void Interact(ASpaceCharacter& By) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// --- Phase B Smart-Object & Circadian Routine State (Track B3-World) ---
	bool HasActiveSmartClaim() const { return bHasSmartClaim && ActiveSmartClaim.IsValid(); }
	bool IsWorkingTill() const;
	bool IsArrivedAtSmartSlot() const { return bHasSmartClaim && bArrivedAtSmartSlot && ActiveSmartClaim.IsValid(); }
	const FSpaceSmartObjectClaim& GetActiveSmartClaim() const { return ActiveSmartClaim; }
	/** Down in their seat: neither on the way into it nor getting up. */
	bool IsSettledInSeat() const { return Sitting > .99 && (!BenchVisit || BenchVisit->Seated()); }
	const FSpaceNpcProfile& GetRoutineProfile() const { return RoutineProfile; }
	int32 GetSmartClaimantId() const { return SmartClaimantId; }
	// Site residents keep their identity, job, route and claims while outside the
	// camera's interest radius. Only the visual components are transient.
	bool HasAppearance() const;
	/** Check the visible person, including suits and faces attached to a hidden pose source.
	 * A nonnegative tolerance also requires a recently drawn skeletal part. */
	bool HasVisibleAppearance(float RenderedWithinSeconds = -1.f) const;
	FString WardrobeRegion() const;
	bool ReadyForCloseup(bool bAllowRequest);
	bool BehindBuilding(const FVector& Eye, double Now);
	void DropCloseupRequest();
	void BuildAppearance(bool bDistant = false);
	bool HasDistantBody() const { return bDistantBody; }
	void ReleaseAppearance(bool bKeepCapsule = false);
	/** Unseen: out of the picture, and their shadow too. They go on moving, posed ten times a second. */
	void SetAppearanceDetail(double DistanceCm, bool bBehindWall = false, bool bUnseen = false);
	/** Suspend standalone skeletal rigs beyond their draw range. Simulation and collision stay live. */
	void UpdateRemotePose(const FVector& Eye);
	bool IsRemotePosePaused() const { return bRemotePosePaused; }
	bool IsMetaHumanBody() const { return bIsMetaHumanBody; }
	/** Expected time left at this stop, excluding emergencies or a new customer. */
	double StopTimeLeft() const { return bThere ? FMath::Max(0., ErrandFor) : 0.; }
	bool IsCalmAndStationary() const { return !IsDead() && !bAway && Mood == EMood::Calm && bThere && !bHasSmartClaim && !OnNeighbourWalk() && !OnDayTrip(); }
	void ReleaseActiveSmartClaim();
	void EvictSmartClaimForBuilding(int32 InBuildingId);
	bool TryClaimSmartSlotForShowcase(uint32 KindMask, bool bPreferPairedFree = false);
	/** Claims SlotId directly and seats/places the MetaHuman NPC immediately in-slot with zero A-pose. */
	bool OccupySmartSlotImmediate(int32 SlotId, double DwellSeconds = 180.0);
	void SetNearFaceSlotIndex(int32 InNearIdx) { ActiveNearFaceSlotIndex = InNearIdx; }
	int32 GetNearFaceSlotIndex() const { return ActiveNearFaceSlotIndex; }

	// --- Calibrated Held Props & Weapon Socket Attachment (HandGrip_R / MetaHuman hand_r bridge) ---
	/** Syncs the attached weapon or handheld prop mesh (weapon_rifle, weapon_pistol, cups, bowls, crates, tools, datapad) to BodyMesh(). */
	void SyncHeldPropVisual(FName InHeldPropId);
	/** A carried crate, set down while both hands are wanted and taken up again (SpaceCargoRest.cpp). */
	void RestCargo(FName& Held, bool bAtPlace, double Dt);
	void MoveCargo();
	bool FindCargoRest(FName Prop, FTransform& Out) const;
	void SetBerth(class ASpaceShip* Ship);
	/** Returns the active transient held-prop / weapon static mesh component (nullptr if not yet created). */
	UStaticMeshComponent* GetHeldPropMeshComponent() const { return HeldPropMeshComp; }
	/** Computes the live world transform of the weapon foregrip / pistol support / crate left handle for Two-Bone Left-Hand IK. */
	bool GetHeldPropLeftHandTargetWorld(FVector& OutWorldCm, FRotator& OutWorldRot) const;
	/** Returns the currently synced HeldPropId (NAME_None when hands are empty). */
	FName GetActiveHeldPropId() const { return ActiveHeldPropId; }
	/** A worker carrying a one-handed tool may offer the other hand. */
	bool CanOfferLeftHand() const;

private:
	friend struct FSpaceWyvernFitter;
	friend struct FSpaceFightTake;
	friend struct FSpaceActTake;
	friend struct FSpaceResidentTake;
	friend struct FSpaceQuarterWalks;
	// Only temporary local shoppers use these non-persistent itinerary IDs.
	int32 VisitHome = INDEX_NONE, VisitTrip = INDEX_NONE, VisitGoal = INDEX_NONE;
	friend struct FSpaceQuarterPatrons;
	int32 VisitPost = INDEX_NONE; // the counter they serve at
	bool bOnWalks = false;        // out on the new quarters' walks, with no round of their own
	int32 LeftSlot = INDEX_NONE;  // the seat they last got up from, and when
	double LeftSlotAt = -1.e9;
	friend struct FSpaceDailyLife;
	friend struct FSpaceDailyTake;
	friend struct FSpaceBodyTake;
	friend struct FSpaceLookTake;
	friend struct FSpaceBodySteps;
	friend struct FSpaceCarryErrand;
	friend struct FSpaceCarryTake;
	friend struct FSpaceCarryYards;
	friend struct FSpaceTownsfolk;
	friend struct FSpaceDailyStreet;
	TSharedPtr<struct FSpaceDailyLife> Daily;
	TArray<FVector> VisitRest; // the rest of a walk they broke off to sit down or buy something
	enum class EMood : uint8 { Calm, Fight, Search, Flee };
	/** What they are doing with their day, one thing at a time. */
	enum class EErrand : uint8 { None, Post, Break, Stroll, Chat, Patrol, Inspect, Leave, Away, Arrive, Browse, SmartObject };

	// The mind: who is about, what to do about it, and getting there.
	void TickWorld(double Dt);
	void Sense(double Dt);
	void TickFight(double Dt);
	void TickSearch(double Dt);
	void TickFlee(double Dt);
	void TickFollow(double Dt);
	void TickLife(double Dt);
	void TickCamp(double Dt);
	void PlanFight();
	void TickCover(double Dt, AActor* Target);
	bool PlanCover(AActor* Target, bool bBack, bool bAnyShelter = false);
	bool PlanOpen(AActor* Target);
	void LeaveCover(int32 Line = __builtin_LINE()); // (from where: for the log)
	/** Shots meet the body where it is, kneeling or leaning, not a tall shape that stands up over the wall. */
	void ShapeBehindCover(bool bOn);
	TWeakObjectPtr<UCapsuleComponent> CoverShape;
	// The rest of a fight (SpaceFightActs.inl).
	struct FSpaceFightActs& Acts() const;
	struct FSpaceFightWho StepsAs() const; // (SpaceFightSteps.h)
	FVector SetOffFacing(const FVector& Way, const FVector& Level) const;
	enum class EStrode : uint8 { No, Yes, Blocked };
	EStrode Strides(const FVector& Toward, const FVector& Rest, double Left, double Most, const FVector& Faces, const FVector& Stands, double& Pace, double Dt, bool bDown = false);
	void FightStruck(double Damage, const FVector& AtCm, AActor* By, bool bBlast);
	bool FallsWounded(double Damage);
	void KnockDown(const FVector& FromCm, double SpeedCm);
	bool TickFightActs(double Dt, AActor* Target);
	bool TickFloored(double Dt);
	static bool RoundsWalls() { static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorRoundsWalls")); return !bPrior; }
	bool RouteRound();
	void SettleLoose();
	void StandOnBuilt(double Dt);
	double LeastLowCm() const;
	void TickDownedGround(double Dt);
	bool RiseFromGround(double Dt);
	bool LieDead();
	bool WearGround(const SpaceBerth::FPose& Way, double Turned, double Flat);
	bool PickRise(bool bArmed);
	bool TickStrike(double Dt, AActor* Target);
	bool AtArms(double Dt, AActor* Target, FVector& Goes, double& Pace, bool& bHoldsFire); // two steps from somebody: what to do about it
	void WearRise(const SpaceBerth::FPose& Lies, double T, bool bArmed);
	void StandRisen();
	void MeasureLaid();
	void LieStill();
	// Down as somebody was filmed going down, and up again no higher than a crouch (SpaceFightFall.h).
	bool PickTaken(const FVector& FromCm, bool bWounded);
	bool WearTaken(double Dt);
	void LayClip(double Weight);
	void FrameLaid(const SpaceFightRise::FTake* Take = nullptr);
	bool RiseBy(const SpaceFightRise::FTake& Take, double Quick, bool bAnyway = false);
	void BeginRise();
	void KneelRisen();
	bool ShotsAbout() const;
	FVector GroundTilt(const FVector& AheadWay) const;
	bool TickHelp(double Dt, AActor* Target);
	void LetGoOfMate();
	double Sheltered(const FVector& AtCm, const AActor* From) const;
	bool FindHaven(const FVector& NearCmAt, const AActor* From, FVector& Out) const;
	void TickThrow(double Dt, AActor* Target);
	bool SwapArms(const AActor* Target, bool bPacks);
	void TickSwap(double Dt);
	void SlingLong(bool bSlung);
	void WearHarness();
	void PoseEveryFrame(bool bWanted);
	void PutSidearmAway();
	bool TickDodge(double Dt);
	bool VaultOn(const FVector& ToCm, FVector& Take, FVector& Land) const;
	bool BeginVault(const FVector& WayCm, double Speed);
	bool TickVault(double Dt);
	void TickProne(double Dt, AActor* Target);
	bool LiesProne() const;
	bool GoingOver() const;
	/** On a knee over somebody, or kneeling with their hands up: whoever comes by goes round them. */
	bool KneelsThere() const;
	bool WalksOff(double Dt);
	void StandWhereSeen();
	bool ShouldYield(const AActor* Target);
	void ChooseGoing(const AActor* Target, const TArray<FVector>& Legs, bool bBack, int32 Friends);
	double GoAlong(double Left, double Dt);
	bool TickPanic(double Dt);
	bool PeekIsClean(const SpaceCoverGround::FSpot& Spot, bool bOver, const FVector& OutCm, const FVector& Chest, double Room = 1.) const;
	bool FitPeek(const FVector& Chest);
	void OffTheWall(double Dt);
	double LandOver(const FVector& AtCm) const;   // how high the land lies over a place in the open; 0 on or under anything built
	void OntoDrawnLand(double Dt, double Speed);  // standing in the land, or over it: onto it
	double LandIn = 0., LandBy = 0., LandFor = 0., LandPace = 0.;
	FVector LandedCm = FVector::ZeroVector;       // the point of their way last brought onto the land
	const TCHAR* PutBy = TEXT("their own steps"); // what last set where they stand without asking for the floor
	double PaceBack(double Dt);
	bool StepRound(const FVector& Gap, double Speed, double Dt); // towards something, and round what stands between
	void PickLie();                             // how they are going to lie, wounded
	FVector OffWalls(double Within) const;     // which way is clear of what stands round them, at the hip
	FVector GiveRoom(double Within) const;     // which way is clear of whoever stands within reach
	double TickCalming(double Dt, FVector& Look); // the seconds after a fight; how fast they walk
	FVector Abreast(const FVector& ToCm) const; // each their own place in a line, where several go to look at one thing
	bool IsCrowding() const;                   // about to walk up against one of their own
	void GiveUpArms();
	void TickGivenUp(double Dt);
	void BeginAfter();
	bool TickAfter(double Dt);
	bool BackIntoIt(double Dt);
	bool MindsPrisoner(double Dt);
	bool SearchInBounds(double Dt);
	void DressFight(class USpaceAnimInstance& Pose, double Dt, double Speed);
	bool bBlastHit = false, bKeepLaidGun = false;
	void FireFromCover(AActor* Target, const FVector& Chest, double Dt, bool bBlind);
	void FireAt(AActor* Target, double Dt);
	bool Sees(const AActor* Target, double RangeCm, bool bAllRound) const;
	/** A step over the floor (the place's, a ship's ramp, the open ground); false if something is in the way. */
	bool Advance(const FVector& Way, double Speed, double Dt, bool bFollowFootsteps=false);
	/** Walks on along the way set; true while there is still some way to go. */
	bool FollowRoute(double Speed, double Dt);
	bool WalkPavement(double Dt, double& Speed, FVector& Look);
	void GoTo(const FVector& ToCm);
	bool FloorUnder(const FVector& AtCm, FVector& OutFloor, bool bRequireLanding=false) const;
	void Say(const FString& Words, double RangeCm = 900.0);
	void Present(double Dt, double Speed, const FVector& MoveWay, const FVector& Look, bool bArmed);
	/**
	 * Room for each body: near the player, nobody stands in anybody else (or in the player); someone in the way is
	 * stepped round; and nobody is pushed through a wall to make room.
	 */
	void Jostle(double Dt, double Speed, const FVector& Move);
	FVector SteppingAside = FVector::ZeroVector; // how fast they are going round somebody
	SpaceBody::FLane RunLane; // and at a run, which way round
	SpaceBody::TCoast<FVector> Coast;            // where the body itself is, against the place it is walking to
	FVector WalkedFrom = FVector::ZeroVector;    // that place a frame ago
	TSharedPtr<struct FSpaceBodySteps> Steps;    // takes that move them (SpaceBodySteps.h)
	/** The speed to go on at this frame when Speed is wanted: nobody runs from one frame to the next. Ask every frame, and hand it to both Advance and Present. */
	double Urge() const; // how much what they are about hurries them
	double GatherSpeed(double Speed, double Dt);
	double Gathered = 0.; uint64 GatherFrame = 0; // how fast they run by now, cm/s, and when that was last asked (SpaceBodyCoast.h)
	double RoundFor = 0.;                        // how long they have been coming round before they go, s
public:
	/** Where their feet are (for others keeping out of their way). */
	const FVector& Feet() const { return FloorAt; }
	bool IsUpright() const { return Health > 0.0 && Sitting < 0.5 && !(bDowned && !Berth); }
	/** How they are fighting from behind things (SpaceCoverFight.inl), and where the middle of them is while they do. */
	const struct FSpaceCoverMind* CoverMind() const;
	FVector ChestPoint() const;
	/** The end of the weapon in their hands and which way it points. */
	bool MuzzleLine(FVector& At, FVector& Along) const;
	/** A shot has gone by: whoever it nearly hit knows it. */
	static void Whistle(UWorld* World, const FVector& FromCm, const FVector& ToCm, const AActor* By);
private:
	void NextErrand();
	bool TryBeginSmartObjectErrand(double HourOfDay);
	/** Aboard, at a job on a quiet watch (SpaceCrewRoutine.cpp). */
	void TickChore(class USpaceAnimInstance& Pose, double Dt);
	/** The Wyvern's port station has a chair of its own to work. True while they are in it, or getting in or out. */
	bool TickPortSeat(double Dt);
	void LetGoPortSeat();
	bool bInPortSeat = false;
	SpacePanelTouch::FStroke ChoreStroke;
	FTransform ChoreGlass = FTransform::Identity;
	double ChoreWait = 1.6;
	double TallyFor = 3.;       // counting stores: till they look up from the list, or back down at it
	FVector2D TallyAt = FVector2D::ZeroVector;
	bool bTallyAway = false;
	float BenchHands = 0.f; // how far they have settled to a worktop
	FName ChoreTool;
	void SyncAnimBridgeAndFaceLod(class USpaceAnimInstance* Pose, double Dt, double Speed, const FVector& Move, const FVector& Look, bool bArmed);
	void PublishFacePose(class USpaceAnimInstance* Pose);
	void Begin(EErrand What, const FVector& AtCm, double Seconds, int32 Spot = -1,
		TArray<FVector>* VerifiedPath = nullptr);
	void LeaveShip();
	void ReturnAboard();
	void ReadWeapon();
	double Chance();
	void ShowGun(bool bShown);

	void Place(const FVector& FloorCm, const FVector& Facing);
	void TickHostile(double Dt);
	void TickDead(double Dt);
	void TickCrew(double Dt);
	void TickBoarder(double Dt);
	/** Carries out the duty given (aboard, in a fight): getting there, shooting what is seen, patching up. */
	void TickDuty(double Dt, double Speed);
	void TickDowned(double Dt);
	/** The nearest foe aboard the same ship, on their feet and in the fight; with whether they are in sight. */
	AActor* FoeAboard(bool& bOutSeen, double& OutM) const;
	/** Lies them where they fell on the ship's floor. */
	void LieAboard(double Dt);
	/**
	 * On toward a point aboard: a fresh way only when there is none, or the point has moved more than Slack from where
	 * the way ends, and never halfway up a stair (where the nearest point of the ship's ways may be on either deck).
	 */
	void HeadFor(const FVector& GoalM, double Slack);
	/** The pose and place aboard for someone on their feet (or kneeling, or crouched behind cover). */
	void PresentAboard(double Dt, double Speed);
	FDuty Doing_;
	bool bDowned = false;
	bool bSurrendered = false;
	bool bHoldingCover = false;
	double BleedLeft = 0.0;
	double PatchFor = 0.0;      // seconds left of patching themself up
	double TendFor = 0.0;       // seconds spent at someone they are patching up, or taking
	double DownedFor = 0.0;
	double RiseFor = 0.0;      // seconds left of getting back up, patched
	void PickFall(const FVector& FromCm);
	bool TickRise(double Dt);
	/** Laid down on the deck, or (Rising from 0 to 1) on the way up from it: false if this body cannot. */
	bool LayDown(double Seconds, bool bAlive, double Rising = -1.);
	/** Puts the whole body in a pose laid out by hand, given where its own directions point in the world. */
	void WearLaidPose(class USpaceAnimInstance& Pose, const SpaceBerth::FPose& Way, const FVector& From, const FVector& AlongX, const FVector& AlongY, const FVector& AlongZ);
	FVector FallFaceM = FVector::ForwardVector; // as they stood when they were hit, on the ship's own axes
	double FallTurn = 0.0, LaidScale = 1.0;
	bool bLaidDown = false;
	SpaceSeaLegs::FLegs SeaLegs;
	void KeepFooting(class USpaceAnimInstance& Pose, double Dt);
	double KneelFor = 0.0;      // 0 standing .. 1 on their knees with their hands up
	double CrouchAboard = 0.0;  // 0 standing .. 1 down behind the doorway's edge
	double RouteAgain = 0.0;
	TWeakObjectPtr<AActor> DownedBy;
	double Lying = 0.0;         // 0 on their feet .. 1 lying in their berth
	double GoalCheckClock = 0.0; // every few seconds: are they any nearer where their duty would have them?
	double GoalGapBefore = 1.0e9;
	FVector LastBedM = FVector::ZeroVector;
	FVector BunkAlong = FVector::ForwardVector;
	double NoGainFor = 0.0;     // aboard: how long they have gained nothing on the next point of their way
	double LastGap = 1.0e9;
	bool bWayBlocked = false;      // their way is blocked (someone in it who will not give way): they settle where they are, if near
	/** Walks on along the way set (in the ship's own space); returns how fast they went, cm a second. */
	double WalkAboard(double Dt);
	bool CanGoStraight(const FVector& FromM, const FVector& ToM) const;
	FVector WayTo = FVector(1.e9); // the end of the way last straightened
	int32 WayLeft = 0;
	double PaceMps = 0.0;
	double BlockedFor = 0.0, StepUpFor = 0.0;
	TWeakObjectPtr<UStaticMeshComponent> RestingProp;
	FTransform RestingAt = FTransform::Identity;
	FName RestingId;
	double RestingShare = 0.0, RestingAlone = 0.0;
	bool bNoCargoRest = false;
	double HasteMps = 0.0; // what their business calls for, over an ordinary walk
	/** A shot at someone in the same ship: it lands at once, or misses. */
	void ShootAt(AActor* Target, double Aim);
	/** Whether someone aboard the same ship is in sight: no bulkhead or deck between. */
	bool SeesAboard(const AActor* Target) const;
	/** The nearest living person aboard the same ship who is (or is not) a boarder; null for none. */
	AActor* NearestAboard(bool bBoarders, bool bAndPlayer) const;
	SpaceTalkFocus::FGreeting Greeting;
	bool bInDialogue = false;
	TSharedPtr<struct FSpaceNeighbourWalk> NeighbourWalk;
	bool TickNeighbourWalk(double Dt);
	TSharedPtr<struct FSpacePassenger> DayTrip;
	bool TickDayTrip(double Dt);
	void FinishDayTrip();
	float RampGreeting() const;
	FVector StartFromVisit();
	FVector GuideAttention(const ASpaceCharacter& Visitor) const;
	TWeakObjectPtr<ASpaceNpc> StreetPeer;
	float ListenerResponse = 0.f;
	void PrepareSpeech(const FString& Words, bool bIncidental);
	void DeliverSpeech(struct FSpaceNpcAnimBridgeState& State);
	float ReplyElapsed = 0.f;
	bool bVoicedReply = false;
	float ReplyLength = 0.f;
	float ReplyStep = .061f;
	TWeakObjectPtr<class UAudioComponent> ReplyVoice;
	TArray<SpaceSpeech::FViseme> SpeechForm;
	TArray<FVector3f> SpeechBeats; // jaw opening, rounded vowel, pressed lips
	TUniquePtr<SpaceSpeech::FTrack> Delivery;
	ESpaceConversationMood ReplyMood = ESpaceConversationMood::Neutral;
	ESpaceConversationGesture ReplyGesture = ESpaceConversationGesture::IdleListen;
	int32 PersonId = -1;

	// Aboard a ship: where they are and where they are going, in her own space, and what they are about.
	FVector AtM = FVector::ZeroVector;
	FVector FaceM = FVector::ForwardVector;
	TArray<FVector> Route;
	int32 CrewTrade = -1;
	int32 Skill = 1;
	bool bBoarder = false;
	bool bHasJob = false;
	FSpaceFault Task;
	double ThinkClock = 0.0;
	double IdleFor = 0.0;
	double CrewSpeed = 0.0;
	double BoardedFor = 0.0;
	double Lacking[2] = {0.0, 0.0}; // seconds since they found they had no spares, no splices
	// The mind's own.
	UPROPERTY()
	TObjectPtr<class ASpaceSite> Site;
	UPROPERTY()
	TObjectPtr<class ASpaceShip> Mother;      // the ship one of the crew came off, to go back to
	TWeakObjectPtr<AActor> Foe;
	TWeakObjectPtr<AActor> ChatWith;
	EMood Mood = EMood::Calm;
	EErrand Errand = EErrand::None;
	EOrder Told = EOrder::Post;
	bool bFighter = false;
	bool bCrew = false;
	bool bAway = false;
	bool bStrolls = false;
	bool bSeesFoe = false;
	bool bInCover = false;
	bool bPeeking = false;
	bool bGunShown = true;
	int32 SideCache = -1;
	friend struct FSpaceStreetcar;
	bool bStreetcarDriver = false;
	// Set only when a Q1 car is stationary and this walker is in its way.
	FVector StreetShoulderCm = FVector::ZeroVector;
	double StreetYieldUntil = 0.;
	bool StepAsideForCar(double Dt);
	FVector PassingVisitor(const class APawn* Visitor, double Dt) const;
	int32 MySpot = -1;          // the spot that is theirs by right
	int32 UsedSpot = -1;        // the spot they are at or bound for now
	int32 Mag = 0;              // rounds left in what they hold
	int32 BurstLeft = 0;
	double MaxHealth = 60.0;
	double SenseClock = 0.0;
	double PlanClock = 0.0;
	double PeekClock = 0.0;
	double ReloadFor = 0.0;
	bool bGunAcross = false; // running with their back to the target: the weapon across the chest
	double HealFor = 0.0;
	double React = 0.0;         // seconds before the first shot at someone newly seen
	double LostFor = 0.0;       // seconds since the foe was last in sight
	double MoodFor = 0.0;
	double ErrandFor = 0.0;
	FVector SearchFacing = FVector::ZeroVector; // which way they stood when they began to look round
	double SearchedFor = 0.0;
	double StuckFor = 0.0;
	double SayClock = 0.0;
	double IncidentalLineUntil = 0.0;
	double GunBite = 11.0;
	double GunEvery = 0.5;
	double GunReach = 9000.0;
	int32 GunBurst = 1;
	int32 GunMag = 12;
	FVector LastSeenCm = FVector::ZeroVector;
	FVector SpotCm = FVector::ZeroVector;     // where the fight is being made from
	FVector PeekCm = FVector::ZeroVector;
	FVector ErrandAt = FVector::ZeroVector;
	FVector ErrandFace = FVector::ZeroVector;
	FVector PostCm = FVector::ZeroVector;     // where they stand when nothing else calls
	TArray<FVector> Way;                      // points of the floor still to walk through
	double SeatDrop = 0.0;                    // how far the hips come down, sat where they are
	double Crouch = 0.0;                      // 0 standing .. 1 down behind something
	double Grudge = 0.0;                      // seconds left of being out for the player who shot them
	double NearCm = 1.0e9;                    // how far the player is
	double StallFor = 0.0;                    // aboard: how long they have been getting no nearer the next point of their way
	double StallFar = 1.0e9;
	bool bCoverLow = false;                   // the cover they have is something to duck behind (else something to step out from)
	bool bThere = false;                      // arrived where the errand is
	bool bSoftSteps = false;
	int32 FollowSlot = 0;
	double FollowLag = 0.0;                   // how long a follower has gained nothing on where they are going
	double FollowLeft = 0.0;
	double RouteClock = 0.0;
	FVector MoveDir = FVector::ZeroVector;
	// Only near civilian walks use the curved route. Keep a separate
	// velocity for other walkers, including those on their own controllers.
	FVector StreetVelocity = FVector::ZeroVector;
	FVector PavementFrom = FVector::ZeroVector;
	FVector PavementNode = FVector::ZeroVector;
	SpacePavement::FGait Pavement;
	uint64 PavementFrame = MAX_uint64;
	bool bPavementRoute = false;
	float WalkPeak = 0.f, WalkClosest = 327.f;
	FVector ThreatCm = FVector::ZeroVector;
	FVector MarchCm = FVector::ZeroVector;    // somewhere they have been sent to on foot (raiders coming in)
	bool bMarching = false;
	bool bDismissed = false;
	bool bLeavesWhenBroken = false;
	bool bChatLead = false;
	int32 ChatLine = 0;
	int32 ChatTopic = 0;
	mutable int32 Watch = -1;                 // a guard's: 0 keeps the day watch, 1 the night; -1 not yet worked out
	int32 WatchKept() const;
	FString ChatNews;                         // something that has happened, to open with
	bool bChatNewsPlayers = false;
	int32 MealDay = -1;
	double AwayFor = 0.0;
	double InspectClock = 0.0;
	double WorkClock = 0.0;       // seconds until they bend to their work, or straighten from it
	bool bBentToWork = false;
	bool bKneltToWork = false;
	int32 CounterSpot = -1;       // the counter they are stood at, to buy something

	FVector PostFaces = FVector::ForwardVector;
	FVector SeatAtM = FVector::ZeroVector;
	FVector SatAtM = FVector::ZeroVector;  // the seat they are in, or getting out of, whatever their next one is
	bool bPostSeat = false;
	double Sitting = 0.0;      // 0 on their feet .. 1 in their seat

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Gun;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> HeldPropMeshComp;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> CounterItems;
	TSharedPtr<struct FStreamableHandle> CounterRequest;
	SpaceCounterService::FPose CounterMotion;
	double ServedAt = -100.;
	int32 ServedCup = INDEX_NONE;
	int32 EmptySpaces = 0;
	void TendCounter(struct FSpaceNpcAnimBridgeState& State, double Dt);
	void ClearCounter();
	bool CanTendCounter() const;
	FName ActiveHeldPropId = NAME_None;
	FName ActiveHeldPropAttachSocket = NAME_None;
	bool PrepareRoutineProp(FName PropId);
	FName RoutinePropId = NAME_None;
	TSharedPtr<struct FStreamableHandle> RoutinePropRequest;
	bool bStreamRoutineProp = false;

	UPROPERTY()
	TObjectPtr<ASpaceBattle> Battle;

	UPROPERTY()
	TObjectPtr<class APlanetActor> Ground;

	UPROPERTY()
	TObjectPtr<class ASpaceShip> Berth;

	FVector StationM = FVector::ZeroVector;
	bool bHostile = false;
	double Health = 60.0;
	double ShotClock = 2.0;
	double MoveClock = 0.0;
	double DeadFor = 0.0;
	UPROPERTY(Transient)
	TObjectPtr<class USpaceFallComponent> Fall; // going down, on their own feet's ground and not aboard a ship
	double Alert = 0.0;        // seconds left of knowing where the player is
	FVector MoveWay = FVector::ZeroVector;
	uint32 Dice = 1;

	UPROPERTY()
	TObjectPtr<UCapsuleComponent> Capsule;

	UPROPERTY()
	TObjectPtr<USkeletalMeshComponent> Body;

	FString Role;
	FString RawRole;
	int32 Home = -1;
	FString Called;
	TArray<FString> Lines;
	int32 NextLine = 0;
	FVector Up = FVector::UpVector;
	FVector HomeFacing = FVector::ForwardVector;
	FVector Facing = FVector::ForwardVector;
	FVector FloorAt = FVector::ZeroVector;
	TArray<FVector> Path;
	int32 Leg = 0;
	double Along = 0.0;      // centimetres into the present leg
	double Pause = 0.0;      // seconds left standing still (someone spoke to them, or is in the way)
	double Pace = 130.0;     // centimetres a second
	FVector2D HeadTurn = FVector2D::ZeroVector; // the head, turned toward whoever is near: right and up, radians

	// --- Phase B Smart-Object & Circadian Routine Members (Track B3-World) ---
	FSpaceNpcProfile RoutineProfile;
	FSpaceSmartObjectClaim ActiveSmartClaim;
	TSharedPtr<SpaceBench::FState> BenchVisit;
	FSpaceNpcScheduleDecision ActiveScheduleDecision;
	bool bHasSmartClaim = false;
	bool bArrivedAtSmartSlot = false;
	double SmartDwellLeft = 0.0;
	float SmartHandIKBlend = 0.0f;
	int32 SmartClaimantId = 0;
	int32 ActiveNearFaceSlotIndex = INDEX_NONE;
	uint32 AppearanceSeed = 0;
	uint32 PortraitSeed = 0;
	uint32 LocalVoiceSeed = 0;
	int32 AppearanceDetail = INDEX_NONE;
	TSharedPtr<struct FStreamableHandle> CloseupRequest;
	bool bCloseupQueued = false;
	bool bScreened = false;
	bool bCloseShadows = false;
	bool bStreetShadow = false;
	bool bRemotePosePaused = false;
	TArray<TWeakObjectPtr<USceneComponent>, TInlineAllocator<12>> SleepingPoseParts;
	double ClearUntil = 0.;
	double NextScreenTest = 0.;
	FVector LastScreenEye = FVector::ZeroVector;
	bool bDistantBody = false;
	TArray<TWeakObjectPtr<USceneComponent>> ResidentParts;
	/** What they had in their hands or on their back when their body was let go, and at which joint: put away until there is a body again. */
	TArray<TPair<TWeakObjectPtr<USceneComponent>, FName>> PutAside;
	void PutThingsAside(bool bAside);
	bool bIsMetaHumanBody = false;
	bool bYieldingConversationForPlayer = false;
};
