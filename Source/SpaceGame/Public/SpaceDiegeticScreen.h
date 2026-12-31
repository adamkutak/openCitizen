#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "SpaceFieldSurvey.h"
#include "SpaceDiegeticScreen.generated.h"

class FSpaceMenu;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
class UTexture2D;
class UTextureRenderTarget2D;
struct FSpacePaint;
struct FSpaceCourseChart;
struct FSpaceReturnChart;

/** One of the 8 switchable Star-Citizen interactive cockpit/bridge MFD software pages. */
UENUM()
enum class ESpaceMfdPage : uint8
{
	Power = 0,
	Shields,
	Weapons,
	Heat,
	SelfStatus,
	Target,
	Comms,
	Nav,
	Count UMETA(Hidden)
};

/** Four independent physical ship lighting channels controllable from cockpit MFDs or wall panels. */
UENUM()
enum class ESpaceShipLightChannel : uint8
{
	Cabin = 0,
	NavStrobes,
	GearFloods,
	ForwardBeam
};

/** Kind of diegetic world-space interactive screen hosted by USpaceDiegeticScreenComponent. */
UENUM()
enum class ESpaceDiegeticScreenKind : uint8
{
	Custom = 0,
	ShipMfd,
	ElevatorCab,
	ElevatorCall,
	DoorAirlock,
	PadHangar,
	TradeCivicKiosk,
	ShipEngineering
};

/** Distance/focus-driven render refresh cadence tier for diegetic screen budgeting. */
enum class ESpaceScreenRefreshTier : uint8
{
	Sleeping = 0,     // > 20 m: 0 Hz, RT released back to global pool
	Nearby,           // <= 20 m: 4 Hz (0.25 s) or event-driven on state change
	FocusedOrCockpit  // Focused terminal or active cockpit MFD: 25 Hz (0.04 s)
};

/**
 * Seam A (Lane 1 <-> Lane 3): Pure POD telemetry snapshot read by the 8 interactive cockpit MFD pages.
 * Keeps SpaceDiegeticScreen decoupled from ASpaceShip internals for parallel compilation.
 */
struct SPACEGAME_API FSpaceMfdTelemetry
{
	FString ShipName = TEXT("WYVERN");
	FString HullRegistry = TEXT("Wyvern  Tessel Yards");
	bool bPowerPlantOnline = true;
	bool bStandby = false; // has power, waits for its pilot (ASpaceShip::IsDisplayAsleep)
	bool bEnginesOnline = true;
	bool bShieldsOnline = true;
	bool bWeaponsOnline = true;
	bool bGearDown = true;
	bool bRampOpen = false;
	bool bDoorsLocked = false;
	bool bCoupledFlight = true;
	bool bTurretsAiMode = true;
	int32 ActiveFireGroup = 0; // 0 = Group 1, 1 = Group 2
	int32 CabinLightMode = 1;  // 0 = Off, 1 = Normal, 2 = Tactical Red
	bool bNavLightsOn = true;
	bool bGearFloodsOn = false;
	bool bForwardBeamOn = false;
	bool bCanopyHeater = false;
	bool bCanopyFitted = false;
	bool bWyvernFaceplate = false;
	// Optional stencil shared with the Wyvern's mechanical gauges.
	TWeakObjectPtr<UTexture2D> InstrumentInk;
	float CanopyWater = 0.f;
	float CanopyFrost = 0.f;
	float CanopyHeat = 0.f;
	int32 PowerPips[3] = {2, 2, 2};                 // 0=Engines, 1=Weapons, 2=Shields (sum <= 6)
	float ShieldFaces[4] = {1.f, 1.f, 1.f, 1.f};    // 0=Fore, 1=Aft, 2=Port, 3=Stbd
	float CoreHeat01 = 0.18f;
	float GunHeat01 = 0.0f;
	float CoolerHeadroom01 = 0.85f;
	float SkinThermal01 = 0.f;
	float EntrySheath01 = 0.f;
	float AirLoadKPa = 0.f;
	float AirspeedMps = 0.f;
	bool bEntryMonitoring = false;
	bool bRapidCooling = false;
	bool bWantsGearDown = true;
	bool bWantsRampOpen = false;
	float GearTravel01 = 1.f;
	float RampTravel01 = 0.f;
	float DriveLoad01 = 0.f;
	float Intake01 = 0.f;
	float Radiator01[2] = {0.f,0.f};
	float ExchangerHeat01 = 0.f;
	float BoostReserve01 = 1.f;
	float BoostLimit01 = 1.f;
	float ReserveRateHz = 0.f;
	float AirMach = 0.f;
	float HullIntegrity01 = 1.0f;
	float JumpFuel01 = 1.0f;
	float JumpCharge01 = 0.0f;
	float SpeedMps = 0.0f;
	float AltitudeM = 0.0f;
	// Local speed scale follows clearance, course limits and power. The
	// radial velocity is in the current planet frame, away from its centre.
	float FlightLimitMps = 0.f;
	float Governor01 = 1.f;
	float HoldMps = 0.f;
	float ClimbMps = 0.f;
	bool bAtmo = false;
	FString TargetName = TEXT("NO LOCK");
	FString TargetSubSystem = TEXT("ENGINES");
	float TargetDistM = 0.0f;
	float TargetShield01 = 0.0f;
	float TargetHull01 = 0.0f;
	FString CommsChannel = TEXT("LOCAL TRAFFIC");
	FString AssignedPad = TEXT("NO BERTH");
	FString RouteDestination = TEXT("NO ROUTE");
	// In-flight displays receive a compact snapshot of the active approach.
	// The screen component never holds a reference to a port or contact.
	bool bAtHelm = true;
	bool bOnGround = false;
	bool bHasBerth = true;
	bool bAutoLanding = false;
	bool bDeparture = false;
	bool bBoarding = false;
	bool bRadioContact = true;
	bool bIdentified = false;
	bool bJumping = false;
	bool bOnCourse = false;
	TArray<FVector2D> TerrainProfileM;
	spaceflight::field::Survey Landing;
	FVector2D HoverOffsetM = FVector2D::ZeroVector;
	double TouchdownSec = -1.;
	bool bFineHover = false;
	float TerrainMarginM = 0.f;
	float TerrainWarningSec = -1.f;
	bool bTerrainCritical = false;
	bool bCanRunCourse = false;
	FString CourseAction;
	TSharedPtr<const FSpaceCourseChart> CourseChart;
	FString ReturnAction;
	TSharedPtr<const FSpaceReturnChart> ReturnChart;
	float SlotSeconds = 0.f;
	float PadSizeM = 0.f;
	float PadYawDeg = 0.f;
	float SinkMps = 0.f;
	float ClosingMps = 0.f;
	FVector PadOffsetM = FVector::ZeroVector;
	FString LandingStage;
	FString ContactCourse;
	FString JumpStatus;
	TArray<TPair<FString, float>> BayHealth; // e.g., ("POWER", 1.0f), ("ENGINE", 0.94f), ...
};

/**
 * Seam A (Lane 1 <-> Lane 3): Command callbacks fired when a pilot/crew clicks interactive MFD controls.
 */
struct SPACEGAME_API FSpaceMfdCommands
{
	TFunction<void(bool)> SetPowerPlant;
	TFunction<void(bool)> SetEngines;
	TFunction<void(bool)> SetShields;
	TFunction<void(bool)> SetWeapons;
	TFunction<void(int32 /*Eng*/, int32 /*Wep*/, int32 /*Shd*/)> SetPowerTriangle;
	TFunction<void(int32 /*Face 0..3, or -1 Reset*/)> BoostShieldFace;
	TFunction<void(int32 /*Group 0..1*/)> SetFireGroup;
	TFunction<void(bool /*bAiMode*/)> SetTurretAiMode;
	TFunction<void()> EmergencyVentHeat;
	TFunction<void(bool)> SetRapidCooling;
	TFunction<void(bool)> SetGear;
	TFunction<void(bool)> SetRamp;
	TFunction<void(bool)> SetDoorsLocked;
	TFunction<void(ESpaceShipLightChannel, int32)> SetLightChannel;
	TFunction<void(bool)> SetCanopyHeater;
	TFunction<void()> CycleSubTarget;
	TFunction<void()> CycleContact;
	TFunction<void()> ScanTarget;
	TFunction<void()> HailTarget;
	TFunction<void()> RequestLandingPad;
	TFunction<void()> RequestTakeoff;
	TFunction<void()> SpoolJump;
	TFunction<void(bool)> SetFlightCourse;
	TFunction<void(bool)> SetReturnGuidance;
	TFunction<void(bool)> CycleCourseGuide;
	TFunction<void(bool)> SetCoupledFlight;
};

/**
 * Seam B (Lane 1 <-> Lane 2): Pure POD world-space screen mount emitted by ASpaceSite / ASpaceShip.
 */
struct SPACEGAME_API FSpaceSiteScreenMount
{
	enum class EKind : uint8
	{
		ElevatorCab = 0,
		ElevatorCall,
		SlidingDoor,
		PadTerminal
	};

	EKind Kind = EKind::SlidingDoor;
	int32 TargetIndex = INDEX_NONE;
	int32 StopIndex = INDEX_NONE;
	FTransform LocalTransformCm = FTransform::Identity;
	FVector2D SizeCm = FVector2D(42.0, 56.0);
	FString Label;
};

/** World-space elevator terminal state & commands. */
struct SPACEGAME_API FSpaceElevatorScreenState
{
	struct FFloorItem
	{
		FString Label;
		double ElevationM = 0.0;
	};

	FString ShaftTitle = TEXT("TURBOLIFT");
	TArray<FFloorItem> Floors;
	int32 CurrentFloorIdx = 0;
	int32 TargetFloorIdx = 0;
	bool bMoving = false;
	bool bDoorsOpen = true;
	int32 DirectionSign = 0; // -1 down, 0 idle, +1 up
};

struct SPACEGAME_API FSpaceElevatorScreenCommands
{
	TFunction<void(int32 /*StopIdx*/)> SelectFloor;
	TFunction<void()> CallCab;
	TFunction<void()> ToggleDoorHold;
};

/** World-space sliding door / airlock panel state & commands. */
struct SPACEGAME_API FSpaceDoorScreenState
{
	FString DoorTitle = TEXT("BULKHEAD 01");
	bool bOpen = false;
	bool bLocked = false;
	bool bIsAirlock = false;
	float CycleProgress01 = 0.0f;
	float PressureKpa = 101.3f;
};

struct SPACEGAME_API FSpaceDoorScreenCommands
{
	TFunction<void(bool /*bWantOpen*/)> SetOpen;
	TFunction<void(bool /*bWantLocked*/)> SetLocked;
	TFunction<void()> CycleAirlock;
};

/** Starport pad / hangar kiosk state & commands. */
struct SPACEGAME_API FSpacePadScreenState
{
	FString SiteTitle = TEXT("PORT MERIDIAN");
	FString PadName = TEXT("PAD ALPHA");
	FString DockedShipName = TEXT("WYVERN");
	bool bShipDocked = true;
	float Fuel01 = 0.72f;
	float Hull01 = 0.88f;
	float Ammo01 = 0.65f;
	int32 Credits = 12500;
};

struct SPACEGAME_API FSpacePadScreenCommands
{
	TFunction<void()> Refuel;
	TFunction<void()> RepairHull;
	TFunction<void()> Rearm;
	TFunction<void()> SummonOrStoreShip;
};

/** Ship component bay engineering diagnostic panel state & commands. */
struct SPACEGAME_API FSpaceEngineeringBayState
{
	FString BayTitle = TEXT("POWER PLANT");
	FString GlyphName = TEXT("reactor");
	float Health01 = 0.92f;
	float Temp01 = 0.34f;
	float PowerDrawMw = 18.5f;
	bool bOnline = true;
	bool bOverclocked = false;
};

struct SPACEGAME_API FSpaceEngineeringBayCommands
{
	TFunction<void(bool)> SetOnline;
	TFunction<void(bool)> SetOverclocked;
	TFunction<void()> RunRepair;
};

/** One clickable interactive region rendered on a diegetic screen quad. */
struct SPACEGAME_API FSpaceScreenButton
{
	FString Id;
	FString Label;
	FBox2D RectPx = FBox2D(ForceInit); // logical canvas coordinates [0..LogicalW] x [0..LogicalH]
	FBox2D RectUV = FBox2D(ForceInit); // normalized [0..1] x [0..1]
	bool bEnabled = true;
	bool bActive = false;
	TFunction<void()> OnClick;
};

/**
 * Global bounded render-target pool (hard cap = 12 concurrent live RTs) preventing VRAM/GPU spikes
 * across dense 52,000-instance megacities while keeping focused terminals & cockpit MFDs at 25 Hz.
 */
class SPACEGAME_API FSpaceDiegeticScreenPool
{
public:
	static constexpr int32 MaxConcurrentRTs = 12;

	static FSpaceDiegeticScreenPool& Get();

	/** Acquires or reuses a pooled RT slot (returns true if granted, false if all 12 slots have strictly higher priority). */
	bool Acquire(class USpaceDiegeticScreenComponent* Requester, int32 Width, int32 Height, int32 Priority, UTextureRenderTarget2D*& OutRT);
	/** Releases any RT slot held by Owner back to the pool. */
	void Release(const class USpaceDiegeticScreenComponent* Owner);
	/** Number of currently active (leased) RT slots across all diegetic screens (always <= 12). */
	int32 ActiveLeaseCount() const;
	/** Total allocated pool slots (always <= 12). */
	int32 TotalSlotCount() const { return Slots.Num(); }
	/** Clears all pool leases (for clean world teardown or automation tests). */
	void Reset();

private:
	struct FSlot
	{
		TWeakObjectPtr<class USpaceDiegeticScreenComponent> Owner;
		TWeakObjectPtr<UTextureRenderTarget2D> RenderTarget;
		int32 Width = 0;
		int32 Height = 0;
		int32 Priority = 0;
		double LastUsedSec = 0.0;
		bool bLeased = false;
	};

	TArray<FSlot> Slots;
	double SequenceClock = 0.0;
};

/**
 * Unified Star-Citizen-style diegetic 3D world-space screen component.
 *
 * Coordinate convention in component local space:
 *   +X = outward screen normal (front-facing viewer direction)
 *   +Y = viewer left    (U = 0 at +SizeCm.X/2, U = 1 at -SizeCm.X/2)
 *   +Z = screen up      (V = 0 at +SizeCm.Y/2, V = 1 at -SizeCm.Y/2)
 */
UCLASS(ClassGroup = (SpaceGame), meta = (BlueprintSpawnableComponent))
class SPACEGAME_API USpaceDiegeticScreenComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	USpaceDiegeticScreenComponent();

	virtual void OnRegister() override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** Sets physical quad dimensions (width, height in cm) and logical canvas resolution (pixels). */
	void InitializeScreen(const FVector2D& InSizeCm, const FIntPoint& InResolutionPx, ESpaceDiegeticScreenKind InKind = ESpaceDiegeticScreenKind::Custom);

	/** Configures this screen for one of the built-in interactive diegetic roles. */
	void ConfigureShipMfd(int32 InSlotIndex, ESpaceMfdPage InitialPage, const FSpaceMfdTelemetry& InitialTelemetry, FSpaceMfdCommands InCommands);
	void ConfigureElevatorCab(const FSpaceElevatorScreenState& State, FSpaceElevatorScreenCommands InCommands);
	void ConfigureElevatorCall(const FSpaceElevatorScreenState& State, FSpaceElevatorScreenCommands InCommands,
		int32 Landing = INDEX_NONE, int32 SharedLanding = INDEX_NONE);
	/** Single-purpose landing plate with the action visible over the whole control. */
	FString LandingPrompt() const;
	/** Spoken-language prompt or acknowledgement for the selected physical control. */
	FString LiftAction(bool bReceipt = false) const;
	void ConfigureDoorAirlock(const FSpaceDoorScreenState& State, FSpaceDoorScreenCommands InCommands);
	void ConfigurePadHangar(const FSpacePadScreenState& State, FSpacePadScreenCommands InCommands);

	/** A case, a sun hood and a post for a screen that stands by itself. DropCm: from its middle to the ground. */
	void AddStand(double DropCm);
	void ConfigureTradeKiosk(FSpaceMenu* InMenu);
	void ConfigureShipEngineering(const FSpaceEngineeringBayState& State, FSpaceEngineeringBayCommands InCommands);
	/** Custom screens use the same power, touch, pool and focus budget as built-in panels.
	 *  A null Paint requests just the current button layout. */
	using FScreenPainter = TFunction<void(const FSpacePaint*, const FString&, TArray<FSpaceScreenButton>&)>;
	void ConfigureCustom(FScreenPainter InPainter);

	/** Live state updates (mark screen dirty so it re-renders on next refresh slot). */
	void UpdateMfdTelemetry(const FSpaceMfdTelemetry& NewTelemetry);
	void ShowMfdContact(const FVector2D& UV);
	void BeginMfdApproach(const FString& Key,const FVector2D& UV);
	void AdvanceMfdApproach(double Fraction);
	double MfdApproach() const { return MfdApproach01; }
	double MfdContactSeconds() const { return MfdContactAge; }
	double FocusedMfdContact() const
	{
		if (!bPowered || MfdPressedId.IsEmpty() || MfdPressedId!=HoveredId) { return -1.; }
		return MfdContactAge>=0. ? 1. : MfdApproach01;
	}
	void SetActiveMfdPage(ESpaceMfdPage NewPage);
	ESpaceMfdPage GetActiveMfdPage() const { return ActiveMfdPage; }
	void UpdateElevatorState(const FSpaceElevatorScreenState& NewState);
	void UpdateDoorState(const FSpaceDoorScreenState& NewState);
	void UpdatePadState(const FSpacePadScreenState& NewState);
	void UpdateEngineeringState(const FSpaceEngineeringBayState& NewState);

	/** Physical power state: unpowered screens go dark and reject clicks. */
	void SetPowered(bool bInPowered);
	bool IsPowered() const { return bPowered; }

	/** Focus-Zoom state (elevates refresh priority to FocusedOrCockpit 25 Hz). */
	void SetFocused(bool bInFocused);
	bool IsFocused() const { return bFocused; }

	/** Distance-based refresh tier & pooled RT acquisition; call from owner tick or screen manager. */
	void TickScreen(double DeltaSeconds, const FVector& ViewerWorldCm);

	/** Exact analytic 3D ray-to-screen-quad intersection in world space. Rejects back-face rays. */
	bool IntersectRay(const FVector& RayOriginCm, const FVector& RayDir, FVector2D& OutUV, double& OutDistCm, double MaxDistCm = 450.0) const;

	/** Pure-math 3D ray-to-quad intersection helper (usable offline/headless without a UWorld). */
	static bool IntersectQuadRay(const FTransform& QuadWorldTransform, const FVector2D& QuadSizeCm,
		const FVector& RayOriginCm, const FVector& RayDir, FVector2D& OutUV, double& OutDistCm, double MaxDistCm = 450.0);

	/** Pure refresh-tier helper matching Track UI-SC budgeting (>20 m Sleeping, <=15-20 m Nearby 4 Hz, Focused/MFD 25 Hz). */
	static ESpaceScreenRefreshTier ComputeRefreshTier(double DistCm, bool bIsFocused, bool bIsCockpitMfd);
	static double RefreshIntervalForTier(ESpaceScreenRefreshTier Tier);

	/** Pointer interaction in normalized screen UV space [0..1] x [0..1]. */
	void HoverAtUV(const FVector2D& UV);
	void ClearHover();
	bool ClickAtUV(const FVector2D& UV, FString* OutClickedButtonId = nullptr);

	/** Rebuilds clickable button hit-rects without needing a GPU Canvas (also called automatically before hit tests). */
	void RebuildLayoutButtons();

	/** Renders the current screen state into the leased RT (or layout-only when no GPU RT is bound). */
	void RenderNow();

	const TArray<FSpaceScreenButton>& Buttons() const { return CachedButtons; }
	const FString& HoveredButtonId() const { return HoveredId; }
	bool HasHover() const { return bHasHover; }
	FVector2D HoverUV() const { return CurrentHoverUV; }
	ESpaceDiegeticScreenKind ScreenKind() const { return Kind; }
	ESpaceScreenRefreshTier CurrentRefreshTier() const { return RefreshTier; }
	FVector2D PhysicalSizeCm() const { return SizeCm; }
	FIntPoint LogicalResolution() const { return ResolutionPx; }
	bool HasLeasedRenderTarget() const { return bHasPoolLease; }

	/** Called internally by FSpaceDiegeticScreenPool when a lower-priority slot is evicted. */
	void NotifyPoolEvicted();

	/** Formats live material, render-target pixel luminance & quad visibility diagnostics for QA debugging. */
	FString FormatDiagnostics(const TCHAR* Tag, const FVector& ViewerWorldCm) const;

private:
	void EnsureDisplayVisual();
	void DestroyDisplayVisual();
	void DrawScreenContents(const FSpacePaint* Paint, TArray<FSpaceScreenButton>& OutButtons);
	void DrawCursorOverlay(const FSpacePaint& Paint) const;
	void UpdateMaterialEmissive();
	float SeatShare = 1.f;

	ESpaceDiegeticScreenKind Kind = ESpaceDiegeticScreenKind::Custom;
	FScreenPainter CustomPainter;
	FVector2D SizeCm = FVector2D(64.0, 40.0);
	FIntPoint ResolutionPx = FIntPoint(1024, 640);

	int32 MfdSlotIndex = 0;
	ESpaceMfdPage ActiveMfdPage = ESpaceMfdPage::Power;
	FSpaceMfdTelemetry MfdTelemetry;
	FSpaceMfdCommands MfdCommands;
	FString MfdPressedId;
	double MfdApproach01 = -1.;
	double MfdContactAge = -1.;
	FVector2D MfdContactUV = FVector2D::ZeroVector;

	FSpaceElevatorScreenState ElevatorState;
	int32 LandingFloor = INDEX_NONE;
	int32 DispatchFloor = INDEX_NONE;
	FSpaceElevatorScreenCommands ElevatorCommands;

	FSpaceDoorScreenState DoorState;
	FSpaceDoorScreenCommands DoorCommands;

	FSpacePadScreenState PadState;
	FSpacePadScreenCommands PadCommands;

	FSpaceEngineeringBayState EngineeringState;
	FSpaceEngineeringBayCommands EngineeringCommands;

	FSpaceMenu* BoundMenu = nullptr;

	bool bPowered = true;
	bool bFocused = false;
	bool bDirty = true;
	bool bHasHover = false;
	bool bHasPoolLease = false;
	FVector2D CurrentHoverUV = FVector2D(0.5, 0.5);
	FString HoveredId;
	ESpaceScreenRefreshTier RefreshTier = ESpaceScreenRefreshTier::Sleeping;
	double RefreshAccumSec = 0.0;

	TArray<FSpaceScreenButton> CachedButtons;

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> ScreenQuadMesh;

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> StandMesh = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ScreenMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> ActiveRT;
};
