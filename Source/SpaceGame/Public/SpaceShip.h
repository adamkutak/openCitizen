#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "PlanetTypes.h"
#include "SpaceAtmosphericEntry.h"
#include "SpaceBattle.h"
#include "SpaceElevatorKinematics.h"
#include "SpaceFieldSurvey.h"
#include "SpaceFlightModel.h"
#include "SpacePilotHead.h"
#include "SpaceLandingGuidance.h"
#include "SpaceMouseStick.h"
#include "SpacePilotChair.h"
#include "SpaceNavigatorChair.h"
#include "SpaceInteract.h"
#include "SpaceShipErgonomicAnim.h"
#include "SpaceShipSystems.h"
#include "SpaceSmartObjectRegistry.h"
#include "SpaceTerrainAwareness.h"
#include "SpaceWyvernPressure.h"
#include "SpaceShip.generated.h"

class APlanetActor;
class ASpaceCharacter;
class UBoxComponent;
class UCameraComponent;
class UMaterialInstanceDynamic;
class USpaceAnimInstance;
class USpaceDiegeticScreenComponent;
class USpotLightComponent;
class UStaticMeshComponent;
class UStaticMesh;
class UTexture2D;
class UTextureRenderTarget2D;
class FSpaceSystem;
struct FSpaceShipCourse;
struct FSpaceReturnRoute;
struct FSpaceWyvernCabin;
struct FSpaceWyvernNavigator;
struct FSpaceWyvernAttitude;
struct FSpaceWyvernTransfer;
struct FSpaceWyvernAero;
struct FSpaceWyvernEntry;
struct FSpaceWyvernFinish;
struct FSpaceWyvernFitter;
struct FSpaceWyvernSound;
struct FSpaceWyvernLift;
struct FSpaceWyvernLanding;
struct FSpaceWyvernGlass;

/**
 * The courier ship. Inside and outside are one object in one world: the hull is a shell you walk
 * into up the ramp, the windows are real openings with glass, and from the pilot's seat you see
 * the same cabin and the same planet as from anywhere else. There is no separate interior scene
 * and no loading.
 *
 * Whoever is aboard stands on the ship's own floor and is carried by it: the character's
 * movement treats the hull as the ground it stands on, and "down" aboard is the ship's down.
 *
 * Flying (from the seat):
 *   mouse        pitch and yaw            Q / E         roll
 *   W S A D      forward, back, sideways  Space / Ctrl  up, down
 *   Shift        boost whilst thrusting   F             leave the seat (the ship keeps its course)
 *   wheel        adjust speed governor    wheel click   hold/release present forward speed
 *   left Alt     brake to a hover, including in drift
 *   right mouse  hold to look round the cockpit instead of steering
 *   right + left click an instrument          P  restart the plant and engines when offline
 *   left mouse   fire the guns            arrow keys    reactor power: up engines, left weapons,
 *                                                       right shields, down level
 *   R            lock the sight on the nearest hostile ship (it marks where to aim to hit it)
 *   B            guns over to the mining laser and back, once one is fitted: held on a rock,
 *                it cuts ore into the hold
 *   Enter        landed at a port: its market, jobs, shipyard and crew     I   the ship's books
 *   Z            flight assist on/off. In free drift, momentum, gravity and air still apply.
 *   G            landing gear up or down       K            ramp up or down (also from outside, near her)
 *   N            outside lights: dark, navigation lights, and landing lamps
 *   L            land by itself on the nearest pad, when one is within a few kilometres
 *   T            next destination           M           the map
 *   C            cruise drive on/off       J            jump through hyperspace to the destination
 *
 * Three ways of getting about, each for its own distance:
 *   thrusters   the flight computer holds the speed the pilot asks for and stops when they let
 *               go; top speed rises with the room there is, from 25 m/s by the ground to 4 km/s
 *               (12 at full burn) in open space. For landing, and flying about a place.
 *   cruise      far from anything (50 km), the cruise drive: W and S set a throttle, and speed
 *               is a tenth of the distance to the nearest ground or body each second, so the
 *               ship is always about ten seconds from whatever it nears. For crossing a planet,
 *               reaching its moon or a station.
 *   hyperspace  a jump to a place chosen on the map: between worlds, or straight to high over a
 *               place on the ground. It needs 60 km of room, a charged drive, and fuel, which
 *               is taken on at any landing pad with services.
 *
 * The map shows the star system (1), the space round the home planet (2), or the planet's
 * surface (3); Tab steps between them. The mouse moves its cursor, the left button makes the
 * place under it the destination (anywhere on the surface map will do), and the up and down
 * arrows step through the list of places.
 *
 * The ship is stopped by the ground and by anything solid in the world (a station, buildings),
 * but not yet by trees.
 *
 * The actor's forward (X), right (Y) and up (Z) are the ship's; its origin is the middle of the
 * cabin floor. The numbers below come from Tools/blender/make_ship_v3.py (report.json) and must
 * match it.
 */
UCLASS()
class SPACEGAME_API ASpaceShip : public APawn, public ISpaceInteractable, public ISpaceDamageable
{
	GENERATED_BODY()

public:
	/** What the pilot is asking for this frame. Filled from the keyboard and mouse, or by a script for automatic checks. */
	struct FCommands
	{
		double Forward = 0.0; // -1 .. 1 along the ship's length
		double Right = 0.0;
		double Up = 0.0;
		double YawRad = 0.0;  // turn this frame, nose to the right
		double PitchRad = 0.0; // nose up
		double RollRad = 0.0; // right wing down
		bool bBurn = false;
		bool bBrake = false;
		bool bToggleHold = false;
		bool bPilotMouse = false;
		bool bStickThumb = false;
		bool bToggleStick = false;
		bool bToggleHints = false;
		int32 GovernorStep = 0;
		bool bLeave = false;  // pressed this frame
		bool bFire = false;   // held
		bool bJump = false;   // pressed this frame: start the hyperspace jump to the destination
		bool bCruise = false; // pressed this frame: cruise drive on or off
		bool bDecouple = false; // pressed this frame: flight computer on or off
		bool bAutoLand = false; // pressed this frame: land on the nearest pad, or stop doing so
		bool bNextTarget = false; // pressed this frame: the next place becomes the destination
		bool bNextHostile = false; // pressed this frame: lock the guns' sight on the next hostile ship
		bool bMineMode = false;   // pressed this frame: the guns over to the mining laser, or back
		bool bGear = false;       // pressed this frame: the landing gear up or down
		bool bRamp = false;       // pressed this frame: the ramp up or down
		bool bLights = false;     // pressed this frame: her outside lights, the next setting
		bool bSwapView = false;   // pressed this frame: toggle 1P cockpit <-> 3P external chase camera (V)
		bool bLook = false;   // held: the mouse turns the pilot's head (1P) or orbits the chase camera (3P)
		bool bPanelClick = false;
		bool bRestartPower = false;
		FVector2D Look = FVector2D::ZeroVector; // while so held: turn the head this frame, right and up, radians
		int32 Power = 0;      // pressed this frame: 1 more to engines, 2 to weapons, 3 to shields, 4 level again
		bool bMap = false;    // pressed this frame: open or close the map
		FVector2D MapMove = FVector2D::ZeroVector; // with the map open: move its cursor, in the map's own units
		bool bMapPick = false; // with the map open: make the place under the cursor the destination
		int32 MapView = 0;     // with the map open: 1 the system, 2 round the home planet, 3 its surface, 4 the galaxy, 5 the next of them
		int32 MapStep = 0;     // with the map open: -1 or 1, the place before or after in the list
		bool bGlancePort = false; // hold comma for a first-person look at the Wyvern's navigator
	};

	/** The three things the reactor's output is shared between. */
	enum ESystem { Engines = 0, Weapons = 1, Shields = 2 };

	enum class EJump : uint8 { None, Spooling, Tunnel, Arriving };

	ASpaceShip();

	virtual void Tick(float DeltaSeconds) override;
	virtual void CalcCamera(float DeltaTime, struct FMinimalViewInfo& OutResult) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** Stands the ship on its landing gear at a point on the ground, nose along Heading. */
	void Park(APlanetActor* InPlanet, const planet::Vec3d& GroundDir, const planet::Vec3d& Heading);

	/** Puts a character in the pilot's seat and gives them the controls. */
	void SeatPilot(ASpaceCharacter* Character, bool bWalkUp = false);

	/** The pilot stands up beside the seat; the ship keeps flying as it was. */
	void UnseatPilot();

	bool HasPilot() const { return Pilot != nullptr; }
	/** The world she is flying at: the one whose ground is nearest. */
	class APlanetActor* Body() const { return Planet; }

	/** Whether a point in the world is inside the cabin or cockpit. */
	bool IsInCabin(const FVector& WorldCm) const;
	/** In a room with no daylight of its own: not the flight deck, and not the hold while the ramp is down. */
	bool IsBelowDecks(const FVector& WorldCm) const;

	/** A point in the world as forward, right and up from the middle of the cabin floor, in metres. */
	FVector ToShipM(const FVector& WorldCm) const;
	FVector FromShipM(const FVector& ShipM) const;

	/** Close enough to the seat to sit down in it. */
	bool IsBySeat(const FVector& WorldCm) const;

	/** Places in the ship's own space, metres: the ground at the foot of the lowered ramp, and where the pilot stands to sit down. */
	FVector RampFootM() const { return Class().BoardM; }
	FVector StandBySeatM() const { return Class().StandBySeatM; }
	/** Makes this ship one of another class, as she leaves the yard: her model, her machinery, everything. */
	void SetClass(const FString& Id);

	// --- what else moves on a big ship: a hangar's doors, lifts and their landing doors, each by a drive of its own ---
	/** Sends one of her drives by name toward 0 (shut) or 1 (open, as she was built). */
	void SetDrive(const FString& Name, double Want);
	/** Where a drive is now, 0 to 1 (1 for one she has not got). */
	double Drive(const FString& Name) const;
	/** Sends a lift to one of its stops (the lowest is 0). Its landing doors shut, it goes, and the door where it arrives opens. */
	void CallLift(int32 Lift, int32 Stop);
	/** The stop a lift stands at, or -1 while it is between stops; and how far above its lowest stop its car is, metres. */
	int32 LiftStop(int32 Lift) const;
	double LiftOffsetM(int32 Lift) const;
	/** The lift whose car a place is in (bInside), or at one of whose landings it is (OutStop); -1 for neither. */
	int32 LiftAt(const FVector& WorldCm, int32& OutStop, bool& bInside) const;

	// --- multi-deck physicalized ship elevators (Track E2 canonical elevators[] contract) ---
	struct FShipElevatorStop
	{
		int32 FloorIdx = 0;
		FString Label;
		double ZLocalM = 0.0;
		FVector PortalLocalCm = FVector::ZeroVector;
		double DoorFacingYawDeg = 0.0;
		bool bHasDoorFacing = false;
	};

	struct FShipElevatorRuntime
	{
		FString ShaftId;
		FString Domain = TEXT("ship");
		FString Style = TEXT("ship_deck_lift");
		TArray<FShipElevatorStop> Stops;
		int32 CurrentStopIdx = 0;
		int32 TargetStopIdx = 0;
		double CurrentZLocalCm = 0.0;
		double StartZLocalCm = 0.0;
		double SpeedCmPerSec = 320.0;
		double TravelElapsedSec = 0.0;
		double TravelDurationSec = 0.0;
		double CurrentYawDeg = 0.0;
		double StartYawDeg = 0.0;
		double TargetYawDeg = 0.0;
		bool bMoving = false;
		bool bSynthetic = false;
		ESpaceElevatorPhase Phase = ESpaceElevatorPhase::IdleOpen;
		double InnerDoorAlpha = 1.0;
		double OuterDoorAlpha = 1.0;
		double TravelProgress01 = 0.0;
		SpaceElevatorKinematics::FFsmState Fsm;
		FVector CabOriginLocalCm = FVector::ZeroVector;
		FVector CabSizeCm = FVector(220.0, 220.0, 260.0);
		double CabYawDeg = 0.0;
		TObjectPtr<UStaticMeshComponent> CabMesh = nullptr;
		TObjectPtr<UStaticMeshComponent> CabDoorL = nullptr;
		TObjectPtr<UStaticMeshComponent> CabDoorR = nullptr;
		TObjectPtr<UStaticMeshComponent> ProgressBarMesh = nullptr;
		TObjectPtr<UMaterialInstanceDynamic> ProgressBarMat = nullptr;
		TArray<FVector> CallPanelLocalCm;
		TArray<int32> CallPanelStopIdx;
	};

	const TArray<FShipElevatorRuntime>& ShipElevators() const { return ShipElevatorRuntimes; }
	bool HasMovingShipElevator() const;
	bool IsInsideShipElevator(const FVector& WorldPosCm) const;
	bool FindNearbyShipElevator(const FVector& WorldPosCm, int32& OutElevIdx, int32& OutNextStopIdx, FString& OutPrompt) const;
	bool ActivateShipElevator(int32 ElevIdx, int32 TargetStopIdx);
	void StepShipElevators(float DeltaSeconds);
	/** Builds multi-deck ship elevators directly from a parsed JSON report (canonical elevators[] or decks >= 2 fallback). */
	void BuildShipElevatorsFromReport(const TSharedPtr<FJsonObject>& Report);
	/** Returns the UE StaticMesh package path currently resolved for the hull (V6 -> V5 -> Legacy fallback). */
	const FString& ResolvedHullMeshPath() const { return ActiveHullMeshPath; }

	/** The seat is what F uses aboard: by it and facing forward, the prompt offers the controls. */
	virtual FString InteractPrompt(const ASpaceCharacter& By) const override;
	virtual void Interact(ASpaceCharacter& By) override;

	planet::Vec3d EyePositionM() const;
	/** Forward-safe 1P cockpit eye position in ship-local metres (+14 cm forward of seated pilot head center). */
	FVector CockpitEyeLocalM() const;
	/** Live sensor and interaction pose in ship-local centimetres, including head motion. */
	FTransform CockpitViewLocal() const;
	/** Universal 1P Cockpit <-> 3P External Chase camera state (toggled via V while piloting). */
	bool IsThirdPersonCamera() const { return bThirdPersonCamera; }
	bool HasWyvernRefit() const { return bWyvernRefit; }
	/** Optional replacement exterior shared by playable and independent V7 couriers. */
	static UStaticMesh* ResolveWyvernRefit(const FString& BasePath);
	bool HasServiceHatch() const { return ServiceDoor != nullptr; }
	double ServiceHatchState() const { return ServiceAlpha; }
	void SetThirdPersonCamera(bool bInThirdPerson);
	bool UsesWyvernView() const;
	bool IsOrbitingShip() const { return bThirdPersonCamera && ChaseReturnSec==0. && ChaseOrbitRad.SizeSquared()>.0225 && UsesWyvernView(); }
	float ShipViewBlendAlpha() const { return ThirdPersonCameraBlend01; }
	/** Hull-length-scaled 3P chase camera distance & elevation in metres. */
	static void ComputeChaseCameraParamsM(const FVector& HullHalfM, double& OutBackM, double& OutUpM);
	double AltitudeM() const;
	double SpeedMps() const { return VelocityCm.Size() * 0.01; }
	bool IsLanded() const { return bLanded; }

	/** When set, these commands are used instead of the keyboard and mouse. */
	TOptional<FCommands> Script;
	/** A helmsman's commands, while one of the crew flies her and nobody else sits at the controls. */
	TOptional<FCommands> Helm;

	// --- where things are --------------------------------------------------------------

	/** The star system the ship flies in; the game says so once. */
	void SetSystem(FSpaceSystem* InSystem) { System = InSystem; }
	const FSpaceSystem* StarSystem() const { return System; }
	/** The picture of the home planet's surface, for the maps. */
	void SetPlanetMap(UTexture2D* Picture) { PlanetPicture = Picture; }
	UTexture2D* PlanetMap() const { return PlanetPicture; }

	/** A landing pad somewhere in the world: where it is, which way a landed ship's nose points, and its up. */
	struct FPad
	{
		int32 Place = -1;
		FString Name;
		FVector CentreCm = FVector::ZeroVector;
		FVector Nose = FVector::ForwardVector;
		FVector Up = FVector::UpVector;
		double SizeM = 30.0;
		double ClearM = 25.0; // how high above the pad there is nothing in the way
		bool bTaken = false;  // another ship stands on it, or is coming down to it
		FString Callsign() const
		{
			FString Port, Number;
			return Name.Split(TEXT("  "), &Port, &Number) && Number.StartsWith(Port + TEXT(" ")) ? Number : Name;
		}
	};
	void AddPad(const FPad& Pad) { Pads.Add(Pad); }
	/** Forgets every pad (the ship has gone to another system, whose pads it is then told of). */
	void ClearPads() { Pads.Reset(); ResetClearance(); Circuit.Reset(); ReturnRoute.Reset(); }
	/**
	 * A lane jump: at a hyperlane gate, a jump to the gate is a jump down the lane. Behind the white-out the game moves her
	 * into the other star's system (it rebuilds the system she knows) and says where she comes out and what she faces.
	 */
	TFunction<bool(int32 GateIndex, planet::Vec3d& OutArriveM, planet::Vec3d& OutFaceM)> OnLaneJump;
	/** Whether a jump now would go down the lane of the gate she is at. */
	bool IsAtGate() const;
	/** The galaxy for the map: its stars (where, what they are called, whose), its lanes, where she is and where she is bound. */
	struct FChartStar
	{
		FString Name;
		FVector2D At = FVector2D::ZeroVector; // light years
		FLinearColor Colour = FLinearColor::White;
		FString Note;                         // "Commonwealth, calm"
	};
	struct FChart
	{
		TArray<FChartStar> Stars;
		TArray<FIntPoint> Lanes;
		int32 Here = -1;
		int32 Route = -1;
		TArray<int32> Path;                   // the stars along the way, Here first
	};
	void SetChart(const FChart& InChart) { Chart = InChart; }
	const FChart& GalaxyChart() const { return Chart; }
	/** The galaxy map's pick: told to the game, which sets the route. */
	TFunction<void(int32 Star)> OnStarPicked;
	int32 MapHoverStar() const { return HoverStar; }
	/** Marks a pad as taken by another ship, or free again. */
	void SetPadTaken(const FVector& CentreCm, bool bTaken);
	/** Nearest pad in reach. Also used to find fuel and port services on the ground. */
	const FPad* PadInReach() const;
	/** Pad selected by the controller, or the nearest free berth that fits. */
	const FPad* LandingPad() const;
	spaceflight::landing::Reading ReadPad(const FPad& Pad) const;
	bool HoldsPad(const FVector& CentreCm) const;
	double SlotSeconds() const { return LandingSlotSec; }
	double DepartureSeconds() const { return DepartureSec; }
	const TCHAR* ApproachStage() const;
	/** A panel request uses the port controller or the same channel as the X key. */
	void RequestLanding();
	void RequestDeparture();
	bool ConsumePanelHail();
	ASpaceRaider* RadioContact() const;
	bool HasTransponderScan() const;
	/** Sets the ship down on a pad as if it had landed there. */
	void ParkOnPad(APlanetActor* InPlanet, const FPad& Pad);
	/** Puts her somewhere in flight, at rest, gear up and ramp shut (for the checks). */
	void PlaceInFlight(APlanetActor* InPlanet, const FVector& AtCm, const FVector& Nose, const FVector& Up);

	// --- navigation -------------------------------------------------------------------

	/** The place being steered for (an index into the system's places), or -1. */
	int32 Destination() const { return Target; }
	void SetDestination(int32 Place);
	/** Makes a point on the home planet's ground the destination. */
	void SetMarkAt(const planet::Vec3d& GroundDir);
	bool HasDestination() const { return Target >= 0; }
	FString DestinationName() const;
	/** Where the destination is, in the world. */
	FVector DestinationCm() const;
	/** Metres from the ship to the destination itself (to the surface, for a body). */
	double DestinationDistanceM() const;
	/** Seconds to the destination at the present closing speed, or -1 when not closing. */
	double DestinationEtaSeconds() const;

	/** Room: metres to the nearest solid thing, be it ground, another body or a station. */
	double ClearanceM() const { return Clearance; }
	FVector Velocity() const { return VelocityCm; }

	// --- hyperspace -------------------------------------------------------------------

	/** Metres from the ship to where a jump to the destination would come out. */
	double JumpDistanceM() const;
	EJump JumpState() const { return Jump; }
	/** The destination of a local jump is fixed before entering the tunnel. */
	bool PendingJumpArrival(planet::Vec3d& OutM) const
	{
		if (bLaneJump || bJumped || (Jump != EJump::Spooling && Jump != EJump::Tunnel)) { return false; }
		OutM = ArriveM;
		return true;
	}
	/** How far through the present stage of a jump, 0 to 1. */
	double JumpProgress() const;
	/** Why a jump cannot start right now, or empty if it can. */
	FString JumpBlocked() const;
	/** Fuel for jumping, 0 to 1, what the jump to the destination would use, and how ready the drive is after its last jump. */
	double JumpFuel() const { return Fuel; }
	double JumpCost() const;
	double DriveCharge() const { return DriveReady; }
	bool IsRefuelling() const { return bRefuelling; }
	/** 0 normally, rising to 1 in hyperspace: how far the stars are drawn out, and toward where. */
	double WarpAmount() const;
	FVector WarpAhead() const { return GetActorForwardVector(); }
	/** The white-out on entering and leaving hyperspace, 0 to 1. */
	double Flash() const;

	// --- cruise and the flight computer -----------------------------------------------

	bool IsCruising() const { return bCruise; }
	double CruiseThrottle() const { return Throttle; }
	/** Why the cruise drive cannot be engaged right now, or empty if it can. */
	FString CruiseBlocked() const;
	bool IsDecoupled() const { return bDecoupled; }
	const spaceflight::State& Handling() const { return Flight; }
	spaceflight::HoverProjection HoverCue() const;
	const spaceflight::MouseStick& Steering() const { return PilotMouse; }
	const spaceflight::entry::Thermal& LeadingEdge() const { return EdgeHeat; }
	const spaceflight::induction::Circuit& CoolingLoop() const { return Induction; }
	void SetRapidCooling(bool bActive);
	double ReservePerSecond() const;
	const spaceflight::profile::Trace& GroundProfile() const { return TerrainTrace; }
	FVector TerrainCrossingCm() const;
	double TerrainScanMs() const { return LastProfileMs; }
	const spaceflight::field::Survey& LandingSurvey() const { return Survey; }
	double SurveyScanMs() const { return LastSurveyMs; }
	const FSpaceShipCourse* FlightCourse() const { return Circuit.Get(); }
	const FSpaceReturnRoute* SurfaceRoute() const { return ReturnRoute.Get(); }
	FString CourseBlocked() const;
	bool IsAutoLanding() const { return bAutoLand; }
	/** A line for the pilot when something has just changed ("CRUISE DISENGAGED: TOO CLOSE"), and how fresh it is, 1 to 0. */
	const FString& Notice() const { return NoticeText; }
	double NoticeFresh() const { return FMath::Clamp(NoticeClock / 1.5, 0.0, 1.0); }

	// --- the map ----------------------------------------------------------------------

	enum class EMapView : uint8 { System, Local, Surface, Galaxy };
	bool IsMapOpen() const { return bMapOpen; }
	/** Opens the map at a view (0 system, 1 space, 2 surface, 3 galaxy) with the cursor on a place and a destination set. For pictures of it. */
	void ShowMap(int32 Which);
	EMapView MapView() const { return View; }
	/** The map's cursor in the map's own units: X from -2 to 2, Y from -1 (bottom) to 1. */
	FVector2D MapCursor() const { return Cursor; }
	/** The place the cursor is on, or -1. */
	int32 MapHover() const { return Hover; }
	/** Where the ship is on the planet (the point under it), degrees east and north. */
	FVector2D PlaceOnMap() const;

	// --- fighting and digging ----------------------------------------------------------

	virtual void TakeHit(double Damage, const FVector& AtCm, AActor* By) override;
	/** The fight this ship is part of: where raiders and their shots are. */
	void SetBattle(ASpaceBattle* InBattle) { Battle = InBattle; }
	ASpaceBattle* Fight() const { return Battle; }
	/** The hostile ship the sight is locked on, or null. */
	ASpaceRaider* LockedRaider() const;
	/**
	 * The guns are on gimbals: with a hostile ship locked and its lead point within a few degrees of the nose,
	 * they turn to it of themselves. (How wide a few degrees is goes by the state of the flight computer.)
	 * Whether they bear on it now, and where a shot from a muzzle would be sent.
	 */
	bool GunsBear(FVector* OutAimCm = nullptr) const;
	/** Where to aim to hit a ship moving as that one is, in the world. */
	FVector LeadOn(const ASpaceRaider& Raider) const;
	/** The hull: 1 sound, 0 a wreck. */
	double HullLevel() const { return Integrity; }
	bool IsWrecked() const { return Integrity <= 0.0; }
	void Repair() { Integrity = 1.0; }
	/** Puts the ship back as it was kept: fuel and hull, 0 to 1. */
	void Restore(double InFuel, double InHull);
	/** Whether fuel may be taken on (it is paid for; see the game's books). */
	void AllowRefuel(const bool bAllowed) { bRefuelAllowed = bAllowed; }
	/**
	 * The ship's machinery: every bay, what is fitted in it and the state it is in. What the
	 * ship can do (thrust, shields, jumps, guns) is what its machinery can give.
	 */
	FSpaceShipSystems& Machinery() { return Systems; }
	const FSpaceShipSystems& Machinery() const { return Systems; }
	/** The class of ship this is. */
	const FSpaceShipClass& Class() const { return SpaceShips::Class(Systems.ClassId()); }
	/** How the engines are doing against new standard ones: 1 as built, less when hurt or starved, more with better ones. */
	double EnginePower() const;
	/** How many points the shield and the hull are, with what is fitted. */
	double ShieldPoints() const;
	double HullPoints() const { return Class().HullPoints; }
	/** Mends the hull by a share of the whole (a patch, a yard). */
	void MendHull(double Share) { Integrity = FMath::Clamp(Integrity + Share, 0.0, 1.0); }
	// --- mending by hand ---------------------------------------------------------------

	/**
	 * Work done on a fault for a moment by someone with tools: a multi-tool mends it, spare
	 * parts (or a splice, for a line) are used up as it goes, and the tool wears. Returns the
	 * health gained; 0 when it is as sound as it can be made here; -1 with no tool, -2 with no
	 * parts.
	 */
	float Work(const FSpaceFault& Fault, double DeltaSeconds, class FSpaceInventory& Tools, int32 Skill);
	/** The bay or line whose panel someone is standing at and looking at, if any: for the prompt and for mending. */
	bool WorkInReach(const FVector& EyeCm, const FVector& Along, FSpaceFault& Out, bool* AtServiceHatch = nullptr) const;
	/** Whether the player is mending something now, what, and how sound it is. */
	bool IsMending() const { return bMending; }
	const FString& MendingWhat() const { return MendName; }
	double MendingHealth() const { return MendHealth; }
	/** Someone has a fault in hand (the engineer): it is lit as being worked on. */
	void MarkWorked(const FSpaceFault& Fault) { WorkedKey = FaultKey(Fault); WorkedClock = 0.6; }

	/** How many gunners are aboard: each works one turret. */
	void SetGunners(const int32 Count) { Gunners = Count; }
	/** The captain's orders to her gunners: shoot at will (the nearest hostile in the turret's arc), only at what the
	 *  captain has locked, only what comes close (point defence), or hold fire. */
	enum class EGunnery : uint8 { AtWill, CaptainsTarget, PointDefence, HoldFire, Count };
	EGunnery Gunnery = EGunnery::AtWill;
	static const TCHAR* GunneryName(EGunnery Which);
	/** Her crew braced for hits (they do less, her turrets slower), or her gunners taking careful aim (straighter), for a while. */
	/** What someone standing on her deck feels of her way of flying and of what hits her, her own axes, m/s2. */
	const FVector& DeckFelt() const { return DeckNow; }
	void Brace(const double Seconds) { BraceLeft = Seconds; }
	void LockOn(const double Seconds) { LockOnLeft = Seconds; }
	double BracedFor() const { return BraceLeft; }
	double LockedOnFor() const { return LockOnLeft; }
	/** How good a gunner, engineer and navigator are aboard (0 for none). */
	void SetCrewSkills(int32 GunnerGrade, int32 Engineer, int32 Navigator);
	/** The player's own skill as the ship's pilot (see FSpaceSkills): turning, the guns, the mining laser. */
	void SetPilotSkills(const int32 InPiloting, const int32 InGunnery, const int32 InMining) { PilotSkill = InPiloting; PilotGunnery = InGunnery; PilotMining = InMining; }
	int32 HitsLanded() const { return Hits; }
	bool IsMiningMode() const { return bMineMode; }
	/** What the mining laser is cutting, and how much of the rock is left (1 to 0); empty when on nothing. */
	const FString& MiningWhat() const { return MineName; }
	double MiningLeft() const { return MineLeft; }
	/** Whole tonnes of a good cut since last asked. */
	int32 TakeMined(ESpaceGood Which);
	/** How far the nearest hostile ship is, metres; huge when there is none. */
	double HostileRangeM() const { return HostileCm * 0.01; }

	// --- systems ----------------------------------------------------------------------

	/** Shares of the reactor, 0 to 4 each, six in all. */
	int32 Pips(const int32 SystemIndex) const { return Power[SystemIndex]; }
	/** The weapons' store of energy, their heat, and the shields, each 0 to 1. */
	double Capacitor() const { return Charge; }
	double Heat() const { return GunHeat; }
	double Shield() const { return ShieldLevel; }
	/** The fastest the flight computer will go here, metres a second. */
	double TopSpeedMps() const { return TopSpeedCm * 0.01; }
	int32 ShotsFired() const { return Shots; }
	int32 ShotsLanded() const { return Hits; }
	bool HasPilotAboard() const { return Pilot != nullptr; }
	/** How hard the engines are working, 0 to 1. */
	double Thrust() const { return ThrustNow; }

	/** The three displays of the dash, as pictures (for checks and pictures of them); null until built. */
	UTextureRenderTarget2D* Display(const int32 Index) const { return Displays.IsValidIndex(Index) ? Displays[Index] : nullptr; }
	/** Draws all three displays now. */
	void DrawDisplays();
	// --- what moves on her: the landing gear and the ramp ------------------------------
	/**
	 * Her gear and her ramp, each 0 (up, shut) to 1 (down, open), and where each is going. The gear is
	 * raised only off the ground; touching down on her belly hurts the hull. The ramp is opened only on the
	 * ground or hovering low and slow, and not raised on anyone standing on it; while it is open she is held
	 * to a crawl, and neither cruise nor jump will engage. Shut, it is her rear door: nobody walks in.
	 */
	double GearState() const { return GearNow; }
	double GearStrokeM() const { return GearSuspension.StrokeM; }
	double LandingGapM() const { return GroundGapM; }
	double RampState() const { return RampNow; }
	bool HasMovingGear() const { return Class().HasGear(); }
	bool HasRampDoor() const { return Class().HasRampDoor(); }
	bool IsGearDown() const { return GearNow >= 0.999; }
	bool IsGearUp() const { return GearNow <= 0.001; }
	bool IsRampOpen() const { return RampNow >= 0.999; }
	bool IsRampShut() const { return RampNow <= 0.001; }
	bool IsGearGoingDown() const { return GearWant > 0.5; }
	bool IsRampGoingOpen() const { return RampWant > 0.5; }
	/** Asks for the gear down or up, the ramp open or shut; false, with a word to the pilot, when it cannot be done now. */
	bool SetGear(bool bDown, bool bByHand = true);
	bool SetRamp(bool bOpen, bool bByHand = true);
	/** Why the ramp cannot be worked that way now, or empty if it can. */
	FString RampBlocked(bool bOpen) const;
	/** Puts the gear and the ramp where they are to be at once (a ship parked, loaded, or set up for a check). */
	void SnapParts(double Gear, double Ramp);
	/** Where each of a class's moving parts stands against the ship (Unreal units), each drive as far along as DriveNowOf says (1: gear and ramp down, doors open). A ship's own parts are placed by it; so are those a warship carries stowed. */
	static TArray<FTransform> PartPoses(const FSpaceShipClass& Kind, TFunctionRef<double(const FSpacePartSpec&)> DriveNowOf, double RampSagDeg = 0.0);
	/** How far past its drawn slope her ramp is let down (or held short of it), in degrees about its hinge, so that its foot rests on the ground she finds there. */
	double RampSagDeg = 0.0;
	/** Whether someone standing here can work the ramp: in the back of the cabin, on the ramp, or by the doorway outside. */
	bool IsByRampControl(const FVector& WorldCm) const;
	/** Whether anyone stands on the ramp now. */
	bool IsAnyoneOnRamp() const;
	/** The pilot's assist: the gear raised by itself once she is well clear of the ground and lowered for a landing,
	    the ramp shut as she lifts off. Off, it is all the pilot's to do. */
	bool bAutoGear = true;
	/** How many times she has come down on her belly. */
	int32 BellyLandings() const { return Bellies; }
	/** How far her origin stands above the ground on what is under her now (the gear, or her belly), metres. */
	double StandM() const;
	/** Her outside lights: 0 dark, 1 navigation lights, 2 searchlight + landing lamps, 3 full flood beams. */
	int32 LightsMode() const { return Lights; }
	bool LandingLampsOn() const { return bLampsShown; }
	bool ForwardBeamOn() const { return bForwardBeamShown; }
	int32 CabinLightMode() const { return CabinLights; }
	USpotLightComponent* ForwardBeamSpotLight() const { return ForwardBeamLight; }

	// --- Track S-FULL: Star-Citizen Ship Systems Breakers, 4-Channel Lights & Seam A MFD Telemetry ---
	enum class ELightChannel : uint8
	{
		Cabin = 0,
		NavStrobes = 1,
		GearFloods = 2,
		ForwardBeam = 3,
	};

	enum class EShipSeatPhase : uint8
	{
		None = 0,
		EnteringAlign,
		EnteringSit,
		OpticLinkIn,
		Seated,
		OpticLinkOut,
		ExitingStand,
	};

	/** Collision-free POD mirror of Seam A FSpaceMfdTelemetry (copyable via FillMfdTelemetry<>). */
	struct FMfdTelemetry
	{
		bool bPowerPlantOnline = true;
		bool bEnginesOnline = true;
		bool bShieldsOnline = true;
		bool bWeaponsOnline = true;
		bool bGearDown = true;
		bool bRampOpen = false;
		bool bDoorsLocked = false;
		int32 CabinLightMode = 1;       // 0=Off, 1=Normal, 2=TacticalRed
		bool bNavLightsOn = true;
		bool bGearFloodsOn = false;
		bool bForwardBeamOn = false;
		int32 PowerPips[3] = {2, 2, 2}; // Engines, Weapons, Shields
		float ShieldFaces[4] = {1.f, 1.f, 1.f, 1.f}; // Fore, Aft, Port, Stbd
		float CoreHeat01 = 0.f;
		float GunHeat01 = 0.f;
		float JumpFuel01 = 1.f;
		float JumpCharge01 = 0.f;
		float SpeedMps = 0.f;
		float AltitudeM = 0.f;
	};

	FMfdTelemetry BuildMfdTelemetry() const;

	/** Live interactive 3D Star-Citizen cockpit MFDs (Seam A: Left=Power, Right=SelfStatus). */
	void BuildCockpitMfds();
	void TickCockpitMfds(float DeltaSeconds, const FVector& ViewerWorldCm);
	USpaceDiegeticScreenComponent* CockpitMfd(const int32 Index) const { return CockpitMfds.IsValidIndex(Index) ? CockpitMfds[Index].Get() : nullptr; }
	int32 CockpitMfdCount() const { return CockpitMfds.Num(); }
	int32 FocusedCockpitMfd() const { return FocusedMfdSlot; }
	bool IsInspectingDash() const { return bInspectingDash; }
	/** RMB freelook deltas are radians, negative yaw is port. */
	FVector2D NavigatorLookRad() const { return {wyvern::navigator::AimYaw,wyvern::navigator::AimPitch}; }
	bool IsLookingAft() const { return WyvernNavigator && Pilot && !bThirdPersonCamera && !bMovingChair && Head.X < -2.055; }
	bool IsPortGlanceHeld() const { return PortLook.Held; }
	bool IsTouchingMfd() const { return MfdPressSec[0] > 0.0 || MfdPressSec[1] > 0.0; }
	FString CockpitSwitchAction() const;
	bool HasWyvernFaceplate() const { return WyvernFaceplate!=nullptr; }
	UTexture2D* InstrumentType() const { return WyvernInk.Get(); }
	const UStaticMeshComponent* InstrumentFrame() const { return WyvernFaceplate.Get(); }
	const UStaticMeshComponent* CockpitKey(int32 Id) const
	{
		return WyvernSwitches.IsValidIndex(Id) ? WyvernSwitches[Id].Get() : nullptr;
	}
	double FocusedCockpitPress() const;
	int32 FocusedCockpitSwitch() const { return FocusedSwitch; }
	bool HasMovingControls() const { return WyvernStick && WyvernThrottle; }
	bool HasWindowControls() const;
	double WindowTouchSeconds(bool bHeater) const;
	bool ShowsFlightHints() const { return bFlightHints; }
	bool RemindFlightHints() const { return HintReminderSec > 0.; }
	bool LookingAtCanopy() const
	{
		return !bThirdPersonCamera && !bMovingChair && HasWindowControls()
			&& (FMath::Abs(Head.X)>.33 || Head.Y>.21 || Head.Y<-.26);
	}
	FVector2D ThumbControls() const { return WyvernThumbPress; }
	FVector ThumbKeyCentreCm(bool bRightHand) const;
	const FSpaceWyvernCabin* CabinEquipment() const { return WyvernCabin.Get(); }
	const FSpaceWyvernNavigator* NavigatorEquipment() const { return WyvernNavigator.Get(); }
	// One traveller in the Wyvern's existing copilot station. All points
	// in world cm at deck height. Origin and station can move in flight.
	bool NavigatorRouteCm(TArray<FVector>& Out) const;
	FVector NavigatorWaveCm() const;
	FVector NavigatorAisleCm() const;
	int32 NavigatorPerson() const;
	/** The port chair is shared by visitors, ordinary crew and local operations. */
	bool NavigatorSeatOccupied() const;
	bool NavigatorReady(int32 PersonId) const;
	bool NavigatorSeated(int32 PersonId) const;
	bool NavigatorInAisle() const;
	bool NavigatorRoot(int32 PersonId,FTransform& OutWorld) const;
	bool PoseNavigator(int32 PersonId,USpaceAnimInstance& Anim) const;
	/** Hold the station only with bHoldAisle, then call ApproachNavigator
	 * at the forward bulkhead. The pilot can sit while the guest boards. */
	bool ReserveNavigator(int32 PersonId,const FString& DisplayName,bool bHoldAisle=false);
	bool ApproachNavigator(int32 PersonId);
	bool NavigatorInTransit() const;
	const TCHAR* NavigatorStatus() const;
	bool BoardNavigator(int32 PersonId);
	bool StandNavigator(int32 PersonId);
	bool ReleaseNavigator(int32 PersonId);
	bool ForceReleaseNavigator(int32 PersonId);
	/** One of the ship's company at the port station, parked or under way. Works the same chair toward having them
	 * in it (bWant) or out of it. Held* name the smart-object claim they already have on it. True while it carries them. */
	bool CrewNavigator(int32 PersonId, const FString& DisplayName, int32 HeldClaim, int32 HeldBy, bool bWant, bool bAtAisle);
	/** Whoever has the port station works here: they are not a guest to be taken home. */
	bool NavigatorIsCrew() const;
	const FSpaceWyvernAttitude* AttitudeEquipment() const { return WyvernAttitude.Get(); }
	const FSpaceWyvernAero* AeroEquipment() const { return WyvernAero.Get(); }
	const FSpaceWyvernEntry* EntryEquipment() const { return WyvernEntry.Get(); }
	const FSpaceWyvernFinish* AirframeFinish() const { return WyvernFinish.Get(); }
	const FSpaceWyvernLift* LiftEquipment() const { return WyvernLift.Get(); }
	struct FGroundWash
	{
		FVector JetsCm[4] = {FVector::ZeroVector,FVector::ZeroVector,FVector::ZeroVector,FVector::ZeroVector};
		float Strength[4]{};
		FVector Up = FVector::ZeroVector;
		FVector WindMps = FVector::ZeroVector;
		float RadiusM = 0.f;
	};
	/** World centimetres for the four impact points. Wind and radius in metres. False clears Out. */
	bool GroundWash(FGroundWash& Out) const;
	const FSpaceWyvernLanding* LandingEquipment() const { return WyvernLanding.Get(); }
	const FSpaceWyvernGlass* GlassEquipment() const { return WyvernGlass.Get(); }

	// --- Phase B: V7 Ship 75-Slot Smart-Object Registry & Seated Crew HOTAS/Console IK Bridge ---
	FSpaceSmartObjectRegistry& ShipSmartObjects() { return ShipSmartObjectRegistry; }
	const FSpaceSmartObjectRegistry& ShipSmartObjects() const { return ShipSmartObjectRegistry; }
	int32 RegisteredShipSmartSlotCount() const { return ShipSmartObjectRegistry.LiveSlotCount(); }
	int32 ShipSmartStationCount() const { return ShipSmartStations.Num(); }
	/** Populates Anim->Bridge with ship-world HOTAS/console IK and gaze targets for a seated crew station. */
	void SyncSeatedCrewAnimBridge(USpaceAnimInstance* Anim, int32 StationIndex, const FVector& ViewerWorldCm) const;
	/** Loads prop_interaction_registry.json once and registers ship stations, bunks, doors, and elevators. */
	void RebuildShipSmartObjects();
	/** Refreshes registered ship Smart-Object slot world transforms to match current GetActorTransform(). */
	void RefreshShipSmartObjectTransforms();

	/** Populates any Seam A compatible telemetry struct (e.g. FSpaceMfdTelemetry) without header coupling. */
	template<typename TTelemetry>
	void FillMfdTelemetry(TTelemetry& Out) const
	{
		const FMfdTelemetry Snap = BuildMfdTelemetry();
		Out.bPowerPlantOnline = Snap.bPowerPlantOnline;
		Out.bEnginesOnline = Snap.bEnginesOnline;
		Out.bShieldsOnline = Snap.bShieldsOnline;
		Out.bWeaponsOnline = Snap.bWeaponsOnline;
		Out.bGearDown = Snap.bGearDown;
		Out.bRampOpen = Snap.bRampOpen;
		Out.bDoorsLocked = Snap.bDoorsLocked;
		Out.CabinLightMode = Snap.CabinLightMode;
		Out.bNavLightsOn = Snap.bNavLightsOn;
		Out.bGearFloodsOn = Snap.bGearFloodsOn;
		Out.bForwardBeamOn = Snap.bForwardBeamOn;
		for (int32 i = 0; i < 3; ++i) { Out.PowerPips[i] = Snap.PowerPips[i]; }
		for (int32 i = 0; i < 4; ++i) { Out.ShieldFaces[i] = Snap.ShieldFaces[i]; }
		Out.CoreHeat01 = Snap.CoreHeat01;
		Out.GunHeat01 = Snap.GunHeat01;
		Out.JumpFuel01 = Snap.JumpFuel01;
		Out.JumpCharge01 = Snap.JumpCharge01;
		Out.SpeedMps = Snap.SpeedMps;
		Out.AltitudeM = Snap.AltitudeM;
	}

	void SetPowerPlantOnline(bool bOnline);
	bool IsPowerPlantOnline() const { return bPowerPlantOnline; }
	double PowerBootProgress() const { return PowerBootAlpha; }

	void SetEnginesOnline(bool bOnline);
	bool IsEnginesOnline() const { return bEnginesOnline; }
	double EngineSpoolProgress() const { return EngineSpoolAlpha; }

	void SetShieldsOnline(bool bOnline);
	bool IsShieldsOnline() const { return bShieldsOnline; }

	void SetWeaponsOnline(bool bOnline);
	bool IsWeaponsOnline() const { return bWeaponsOnline; }

	void SetDoorsLocked(bool bLocked);
	bool AreDoorsLocked() const { return bDoorsLocked; }

	/** Sets the reactor power triangle pips (clamped 0..4 each, normalized to sum == 6). */
	void SetPowerTriangle(int32 EngPips, int32 WepPips, int32 ShdPips);

	/** Transfers shield energy to FaceIndex (0=Fore, 1=Aft, 2=Port, 3=Stbd), or equalizes all faces when FaceIndex < 0. */
	void BoostShieldFace(int32 FaceIndex);
	float ShieldFaceLevel(int32 FaceIndex) const;

	/** Unified ship thermal load (0..1) and active emergency radiator vent. */
	double CoreHeat() const { return ShipCoreHeat; }
	bool IsVentingHeat() const { return HeatVentClock > 0.0; }
	void TriggerEmergencyHeatVent();

	/** Independent 4-channel lighting controls (Cabin, NavStrobes, GearFloods, ForwardBeam). */
	void SetLightChannel(ELightChannel Channel, int32 Mode);
	void SetLightChannel(int32 ChannelIndex, int32 Mode);

	/** Smooth C^2 quintic seat / turret camera transition state. */
	EShipSeatPhase SeatTransitionPhase() const { return SeatPhase; }
	double SeatTransitionProgress() const;
	bool IsSeatTransitioning() const { return SeatPhase != EShipSeatPhase::None && SeatPhase != EShipSeatPhase::Seated; }
	bool PilotChairMoving() const { return bMovingChair; }
	const wyvern::chair::Pose& PilotChairPose() const { return ChairMotion; }
	const UStaticMeshComponent* PilotChairMesh() const { return WyvernChair; }
	const FSpaceWyvernTransfer* TransferEquipment() const { return WyvernTransfer.Get(); }
	double PilotGlance() const;
	void StepSeatTransition(double Dt);

	/** Active turret mount count, manual shot trigger (works with or without ASpaceBattle), and live recoil offset. */
	int32 ActiveTurretMountCount() const { return TurretBases.Num(); }
	bool FireTurretManualShot(int32 TurretIndex);
	double TurretRecoilOffsetM(int32 TurretIndex) const;
	/** Instantly slews a split turret mount to local Yaw/Pitch degrees (clamped to mount limits) for deterministic inspection/testing. */
	void SetTurretAimInstant(int32 TurretIndex, double YawDeg, double PitchDeg);

	/** Physicalized shared manufacturer interior bulkhead doors (Track A1). */
	int32 InteriorDoorCount() const { return InteriorDoors.Num(); }
	FVector InteriorDoorLocalCm(int32 DoorIndex) const
	{
		return InteriorDoors.IsValidIndex(DoorIndex) ? InteriorDoors[DoorIndex].CenterLocalCm : FVector::ZeroVector;
	}
	double InteriorDoorOpenAlpha(int32 DoorIndex) const;
	/** Instantly sets an interior bulkhead door leaf opening alpha [0..1] (0=closed, 1=open). */
	void SetInteriorDoorAlpha(int32 DoorIndex, double Alpha);
	/**
	 * The captain at one of her turrets herself (at its gunner's post, F): its guns hers to aim with the mouse and fire
	 * with the left button, her view from the turret, whoever flies her (her helmsman, by her orders). F again leaves it.
	 */
	bool IsGunning() const { return Gunner != nullptr; }
	int32 GunnerTurret() const { return MannedTurret; }
	void TakeTurret(ASpaceCharacter* Character, int32 Turret);
	void LeaveTurret();
	/** The turret whose gunner's post a point aboard is at (within reach of its seat), -1 for none. */
	int32 TurretPostAt(const FVector& WorldCm) const;
	/** A shell: another ship's decks put where she lies, to be fought through on foot (nothing here is flown or worked). */
	bool bShell = false;
	/** Action stations: her cabin lamps turn red and pulse while it lasts. */
	void SetAlarm(const bool bOn) { bAlarm = bOn; }
	/** A fire's glow in a compartment of her (one per compartment, by its index): where, and how bad (0 puts it out). */
	void SetFireGlow(int32 Index, const FVector& AtM, double Level);
	bool IsAlarmed() const { return bAlarm; }
	int32 GlowingSurfaces() const { return LightGlows.Num(); }
	void SetLights(int32 Mode);
	/** How far off others can make her out, metres: by her lights (running dark, a third as far), her drive (burning
	 *  or in cruise, further) and her guns (firing, at least as far as a lit ship, and twice her usual for a while). */
	double SeenAtM() const;
	/** What the O key does now, for the key bar (orders to the player's host, when it is out with her); empty if nothing. */
	FString OrdersHint;
	/** In a fleet battle: the battle map (U) is open, the mouse is on it (not on the stick or the guns). */
	bool bTacticalMap = false;
	bool bFleetBattle = false;
	/** At a post under someone else's command in a fleet battle: their last orders, and the ship they put her on. */
	FString FleetOrders;
	TWeakObjectPtr<AActor> FleetTarget;
	/** Running dark: no lights at all. */
	bool IsDark() const { return Lights == 0; }

private:
	FCommands ReadInput();
	bool bHoldPrimaryUntilRelease = false;

	UPROPERTY()
	TObjectPtr<USceneComponent> Frame;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Hull;

	/** Optional non-Nanite translucent canopy/viewport glass overlay (SM_<ship>_v7_glass) so main Hull stays 100% opaque Nanite. */
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> HullGlassOverlay;

	// Optional V7 Wyvern trim. The original split hull still owns the canopy,
	// moving-part transforms, collision, cockpit screens and interaction anchors.
	bool bWyvernRefit = false;
	TSharedPtr<FSpaceWyvernCabin> WyvernCabin;
	TSharedPtr<FSpaceWyvernNavigator> WyvernNavigator;
	int32 PortSlot = INDEX_NONE;
	bool PortPostOpen(const FString& Post) const;
	bool TakePortPost(const FString& Post);
	void ReturnPortPost(FVector& StandM);
	void YieldPilotAisle(double Dt);
	TSharedPtr<FSpaceWyvernAttitude> WyvernAttitude;
	TSharedPtr<FSpaceWyvernTransfer> WyvernTransfer;
	TSharedPtr<FSpaceWyvernAero> WyvernAero;
	TSharedPtr<FSpaceWyvernEntry> WyvernEntry;
	friend struct FSpaceWyvernFinish;
	friend struct FSpaceSeatLevel;
	TSharedPtr<FSpaceWyvernFinish> WyvernFinish;
	friend struct FSpaceCourierRack;
	bool bCourierIssued = false;
	friend struct FSpaceWyvernFitter;
	TSharedPtr<FSpaceWyvernFitter> GroundCheck;
	TSharedPtr<FSpaceWyvernSound> WyvernSound;
	TSharedPtr<FSpaceWyvernLift> WyvernLift;
	TSharedPtr<FSpaceWyvernLanding> WyvernLanding;
	TSharedPtr<FSpaceWyvernGlass> WyvernGlass;
	void TickWyvernSound(double Dt);
	void StopWyvernSound();
	void BuildWyvernRefit();
	void TickWyvern(double Dt);
	void DrawWyvernDrive(class ASpaceEffects& Effects) const;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> PortSpoiler;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> StarboardSpoiler;
	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> WyvernLights;
	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> WyvernCanopy;
	FVector2D SpoilerDegrees = FVector2D::ZeroVector;
	int32 WyvernLightMask = INDEX_NONE;
	float WyvernCoreGlow = -1.f;
	void TickWyvernHelm(double Dt);
	void ResetPilotChair();
	void PositionPilotChair();
	void BeginPilotWalkUp(const ASpaceCharacter& Character);
	bool BeginPilotRise();
	void StepPilotChair();
	void SupportPilotHands(USpaceAnimInstance& Anim, FSpaceShipErgonomicPoseTarget& Pose) const;
	bool CanMovePilotChair() const;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> WyvernChair;
	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> ChairIndicator;
	wyvern::chair::Pose ChairMotion;
	bool bMovingChair = false;
	int32 ChairLight = INDEX_NONE;
	FVector SeatStartBodyM = FVector::ZeroVector;
	FQuat SeatStartBodyQuat = FQuat::Identity;
	void ConsumeWyvernSwitch(FCommands& Commands);
	void TapWyvernControl(int32 Key);
	bool CanTouchWyvernPanel(const FCommands& Commands) const;
	void InspectWyvernDial(const FCommands& Commands);
	void StepWyvernControl(FCommands& Commands,double Dt);
	void BeginWyvernContact(int32 Slot,bool bHeld);
	void BeginWindowSwitch(int32 Key,bool bHeld);
	void MoveWindowSwitch(int32 Slot,double Before,double Remaining);
	void MoveScreenTouch(int32 Slot,double Before,double Remaining);
	void MatchWyvernHands(FSpaceShipErgonomicPoseTarget& Pose) const;
	void PickWyvernSwitch(const FVector& Origin, const FVector& Ray, double NearestCm, bool bClick);
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> WyvernStick;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> WyvernThrottle;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> WyvernStops;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> WyvernBurnGate;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> WyvernHoldKey;
	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> WyvernThumbLamps;
	FVector2D WyvernThumbPress = FVector2D(-1., -1.);
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> WyvernBank;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> WyvernFaceplate;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> WyvernInk;
	// Carries every instrument in front of the pilot, at the size and place given in SpaceWyvernConsole.h.
	UPROPERTY()
	TObjectPtr<USceneComponent> WyvernConsole;
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> WyvernSwitches;
	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> WyvernIndicators;
	int32 FocusedSwitch = INDEX_NONE;
	int32 PendingSwitch = INDEX_NONE;
	int32 TouchedSwitch[2] = {INDEX_NONE, INDEX_NONE};
	int32 IndicatorMask = INDEX_NONE;
	double WyvernRollRad = 0.;
	double LimitDialDeg = 120.;
	double CabinDialDeg = 0.;
	double FilterDialDeg = 0.;
	double FilterFromDeg = 0.;
	double FilterToDeg = 0.;
	double FilterWristDeg = 0.;
	bool WindowQueued[2] = {};

	// The two external service points refer to the same fitted bays as the
	// internal machinery. No secondary simulation or inventory for the hatch.
	void ResetServiceHatch();
	void TickServiceHatch(double Dt);
	void ToggleServiceHatch();
	bool PickServiceHatch(const FVector& LocalEyeM, const FVector& LocalDir, FSpaceFault& Out) const;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> ServiceBody;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> ServiceDoor;
	UPROPERTY()
	TObjectPtr<class USpotLightComponent> ServiceWorkLight;
	UPROPERTY()
	TObjectPtr<UBoxComponent> ServiceQuery;
	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> ServiceLamps;
	int32 ServiceIndicators = INDEX_NONE;
	double ServiceAlpha = 0.0;
	bool bServiceOpen = false;
	bool bMendingAtServiceHatch = false;

	UPROPERTY()
	TObjectPtr<UCameraComponent> Eye;

	UPROPERTY()
	TObjectPtr<APlanetActor> Planet;

	UPROPERTY()
	TObjectPtr<ASpaceCharacter> Pilot;

	FVector VelocityCm = FVector::ZeroVector; // through the world, centimetres a second
	bool bLanded = true;
	double TopSpeedCm = 2500.0;
	TSharedPtr<FSpaceShipCourse> Circuit;
	void SetFlightCourse(bool bStart);
	void TickFlightCourse(double Dt);
	void SurveyCourse(FSpaceShipCourse& Run) const;
	TSharedPtr<FSpaceReturnRoute> ReturnRoute;
	void SetReturnGuidance(bool bEnable);
	void TickReturnGuidance(const spaceflight::Environment& Env, double Dt, const FVector& BeforeCm);

	void TickPower(const FCommands& Commands, float DeltaSeconds);
	void TickMap(const FCommands& Commands);
	void TickGuns(const FCommands& Commands, float DeltaSeconds);
	/** Runs the jump, if one is under way. Returns true while it has the helm. */
	bool TickJump(const FCommands& Commands, float DeltaSeconds, FQuat& Attitude);
	/** Lands the ship by itself. Returns true while it has the helm, filling in what it asks of the engines. */
	bool TickAutoLand(double Dt, FQuat& Attitude);
	void ResetClearance();
	void TickClearance(FCommands& Commands, double Dt);
	void SelectRadioContact();
	void ReadTransponder();
	void TickDisplays();
	void BuildParts();
	void TickParts(const FCommands& Commands, double Dt);
	void PlaceParts();
	void BuildOutsideLights();
	void ShowOutsideLights();
	void BuildGuns();
	void BuildDisplays();
	void Say(const FString& Words);
	/** Stops the ship against whatever solid stands in its way between two places; returns where it gets to. */
	FVector MoveThroughWorld(const FVector& From, const FVector& To, const FQuat& Attitude);
	/** What is under the gear: how far below, and which way its surface faces. False if nothing within reach. */
	bool SurfaceBelow(const FVector& At, const FQuat& Attitude, double ReachCm, double& OutBelowCm, FVector& OutNormal) const;
	/** How many of her feet have nothing under them where she is. (Only ships whose feet are known, SpaceShipStance.h.) */
	int32 HangingFeet(const FVector& At, const FQuat& Attitude) const;

	FSpaceSystem* System = nullptr;

	UPROPERTY()
	TObjectPtr<UTexture2D> PlanetPicture;

	TArray<FPad> Pads;
	static constexpr double PadReachCm = 400000.;

	// Navigation and hyperspace.
	int32 Target = -1;
	planet::Vec3d ArriveM;  // where the ship comes out, metres from the planet's centre
	planet::Vec3d FaceM;    // what its nose points at there
	planet::Vec3d TopDir;   // which way its roof is there
	EJump Jump = EJump::None;
	double JumpClock = 0.0;
	bool bJumped = false;   // the move itself has been made, half way through the tunnel
	double Fuel = 1.0;
	double DriveReady = 1.0;
	bool bRefuelling = false;

	// Cruise, the flight computer, and the hand on the stick.
	spaceflight::State Flight;
	spaceflight::MouseStick PilotMouse;
	spaceflight::entry::Thermal EdgeHeat;
	spaceflight::induction::Circuit Induction;
	spaceflight::profile::Trace TerrainTrace;
	spaceflight::profile::Latch TerrainAlert;
	spaceflight::Controls LastHelmControls;
	FVector CrossingFromPlanetCm = FVector::ZeroVector;
	double ProfileTime = 0.;
	double LastProfileMs = 0.;
	spaceflight::field::Survey Survey;
	double LastSurveyMs = 0.;
	double SurveyTime = 0.;
	double SurveyRest = 5.;
	void TickLandingSurvey(double Dt);
	void TickGroundProfile(const spaceflight::Environment& Env, double Dt);
	void ResetHelm();
	/** Advance the manual helm and return the integrated world displacement (cm). */
	FVector FlyByWire(const FCommands& Commands, const spaceflight::Environment& Env, double FrameDt, double MotionDt, FQuat& Attitude);
	spaceflight::Environment FlightEnvironment() const;
	bool bCruise = false;
	double Throttle = 0.0;
	bool bDecoupled = false;
	bool bAutoLand = false;
	spaceflight::landing::Route AutoRoute;
	FPad AutoLandPad;
	double LandingSlotSec = 0.;
	double DepartureSec = 0.;
	bool bMfdLanding = false;
	bool bMfdJump = false;
	bool bMfdHail = false;
	TWeakObjectPtr<ASpaceRaider> RadioShip;
	TWeakObjectPtr<ASpaceRaider> ScannedShip;
	double Clearance = 0.0;
	double DriveRoom = 0.0; // the same as the drives feel it (see FSpaceSystem::DriveRoomM)
	double ThrustNow = 0.0;
	FVector TurnRate = FVector::ZeroVector; // radians a second about the ship's own axes: X roll, Y pitch, Z yaw
	FVector2D Head = FVector2D::ZeroVector;  // the pilot's head: X turned right, Y tipped up, radians
	wyvern::navigator::Recenter PortLook;
	FVector HeadShift = FVector::ZeroVector; // and where it is thrown by the ship's motion, centimetres from rest
	FVector LastVelocityCm = FVector::ZeroVector;
	bool bDeckCruised = false; // in cruise at the last frame
	FVector DeckSlow = FVector::ZeroVector; // what the deck plating has already made up for, m/s2
	FVector DeckPulse = FVector::ZeroVector;
	FVector DeckNow = FVector::ZeroVector;
	double ShakeClock = 0.0;
	spaceflight::head::State PilotHead; // how it is thrown about and tipped, on a neck
	FString NoticeText;
	double NoticeClock = 0.0;

	// The map.
	FChart Chart;
	int32 HoverStar = -1;
	bool bLaneJump = false;
	bool bMapOpen = false;
	bool bFlightHints = true;
	double HintReminderSec = 0.;
	EMapView View = EMapView::System;
	FVector2D Cursor = FVector2D::ZeroVector;
	int32 Hover = -1;

	// The gear and the ramp.
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Moving;
	TMap<FString, double> DriveNow;
	TMap<FString, double> DriveWant;
	struct FLiftNow
	{
		double OffsetM = 0.0;
		int32 Want = 0;
	};
	TArray<FLiftNow> LiftNow;
	void TickDrives(double Dt);

	// Multi-deck physicalized ship elevators (Track E2 / Track A1).
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> ShipElevatorCabMeshes;
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> ShipElevatorAuxMeshes;
	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> ShipElevatorAuxMats;
	TArray<FShipElevatorRuntime> ShipElevatorRuntimes;

	// Physicalized shared manufacturer interior sliding bulkhead doors (Track A1).
	struct FShipInteriorDoorRuntime
	{
		FString Name;
		FVector CenterLocalCm = FVector::ZeroVector;
		FVector NormalLocal = FVector::ForwardVector;
		FVector SlideAxisLocal = FVector::RightVector;
		FQuat ClosedRotLocal = FQuat::Identity;
		double SlideDistCm = 72.0;
		double RawAlpha = 0.0;
		double SmoothAlpha = 0.0;
		double HoldOpenClock = 0.0;
		bool bWasOpening = false;
		bool bWasClosing = false;
		double DeniedSoundCooldown = 0.0;
		TWeakObjectPtr<UStaticMeshComponent> LeafL;
		TWeakObjectPtr<UStaticMeshComponent> LeafR;
	};
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> InteriorDoorMeshes;
	TArray<FShipInteriorDoorRuntime> InteriorDoors;
	void BuildInteriorDoors();
	void TickInteriorDoors(double Dt);
	void UpdateInteriorDoorVisuals(FShipInteriorDoorRuntime& Door);

	FString ActiveHullMeshPath;
	void BuildShipElevators();
	void PopulateShipElevators(const TArray<FSpaceShipElevatorSpec>& Specs);
	FTransform ShipElevatorCabLocalTransform(const FShipElevatorRuntime& Elev, double VisualZOffsetCm = 0.0) const;
	bool IsPointInsideShipElevatorCab(const FShipElevatorRuntime& Elev, const FVector& LocalPosCm) const;
	void UpdateShipElevatorVisuals(FShipElevatorRuntime& Elev);
	/** Landed, she keeps the ground under her hull and her ramp clear of what grows there; lifting off (or become another ship, or moved), she gives it back. */
	void TickClearing();
	/**
	 * The ground she would stand on where she is, as a plane: how high it is under her own middle (metres above the
	 * planet's sea level) and which way it faces. For most ships that is the ground under her middle, and straight up;
	 * for one long enough that the ground differs from one end of her to the other, the plane through the ground
	 * under her four quarters, raised to clear the highest of them and the foot of her ramp (so no leg is buried).
	 */
	void GroundPlane(const FVector& AtCm, const FQuat& Attitude, double& OutHeightM, FVector& OutUp) const;
	/** What she is stood on when she is put somewhere: the same plane that carries her from then on. */
	void StandPlane(const FVector& AtCm, const FQuat& Attitude, double& OutHeightM, FVector& OutUp) const;
	/** The three fighters' own ground (-SlopeLanding): the plane of their feet, how steep it is, and the highest ground under the hull. */
	bool FeetPlane(const FVector& AtCm, const FQuat& Attitude, double& OutHeightM, FVector& OutUp, double& OutSlopeDeg, double& OutHighM) const;
	double SteepHoldM = 0.0;       // how far off a hillside that refuses her she is kept
	bool bSteepRefused = false;
	double SteepClock = 0.0;
	TArray<int32> Clearings;
	TWeakObjectPtr<class APlanetActor> ClearedOn;
	FVector ClearedAt = FVector::ZeroVector;
	FString ClearedAs;
	double DriveOf(const FSpacePartSpec& Part) const;
	double GearNow = 1.0;
	double GearWant = 1.0;
	double RampNow = 1.0;
	double RampWant = 1.0;
	double GearHandClock = 0.0; // the pilot worked the gear by hand lately: the assist leaves it alone
	spaceflight::Suspension GearSuspension;
	double GroundGapM = 1.e9;
	double DeckGapM = 1.e9;
	int32 Lights = 1;
	int32 CabinLights = 1;      // 0=Off, 1=Normal, 2=TacticalRed
	bool bNavLightsWant = true;
	bool bGearFloodsWant = false;
	int32 ForwardBeamWant = 0;  // 0=Off, 1=180k cd, 2=240k cd high-beam
	bool bLampsShown = false;
	bool bForwardBeamShown = false;
	UPROPERTY()
	TArray<TObjectPtr<class UMaterialInstanceDynamic>> LightGlows;
	UPROPERTY()
	TArray<TObjectPtr<class USpotLightComponent>> LandingLamps;
	UPROPERTY()
	TObjectPtr<class USpotLightComponent> ForwardBeamLight;
	void ApplyCabinLightState();

	// Track S-FULL breakers, startup sweeps, 4-quadrant shields, unified core heat & C^2 seat transitions.
	bool bPowerPlantOnline = true;
	bool bEnginesOnline = true;
	bool bShieldsOnline = true;
	bool bWeaponsOnline = true;
	bool bDoorsLocked = false;
	double PowerBootAlpha = 1.0;
	double EngineSpoolAlpha = 1.0;
	double ShieldFace[4] = {1.0, 1.0, 1.0, 1.0}; // 0=Fore, 1=Aft, 2=Port, 3=Stbd
	double ShipCoreHeat = 0.0;
	double HeatVentClock = 0.0;
	EShipSeatPhase SeatPhase = EShipSeatPhase::None;
	double SeatPhaseClock = 0.0;
	double SeatPhaseDuration = 0.65;
	bool bSeatTargetIsTurret = false;
	FVector SeatStartEyeM = FVector::ZeroVector;
	double SeatStartFovDeg = 75.;
	FVector SeatGoalEyeM = FVector::ZeroVector;
	FQuat SeatStartQuat = FQuat::Identity;
	FQuat SeatGoalQuat = FQuat::Identity;
	void BeginSeatTransition(EShipSeatPhase NewPhase, const FVector& StartEyeM, const FVector& GoalEyeM,
		const FQuat& StartRot, const FQuat& GoalRot, double DurationSec, bool bForTurret);
	// Universal 1P Cockpit <-> 3P External Ship Chase camera state (toggled via V).
	void UpdateShipCamera(float DeltaTime, bool bSnapImmediate);
	void ResetShipCameraState();
	bool bShipAuthGameModePrereqAdded = false;
	uint64 LastShipCameraFrame = 0;
	bool bShipCameraCached = false;
	FVector LastShakeLocalCm = FVector::ZeroVector;
	double ChaseOcclusionFraction = 1.0;
	double ChaseUnblockHoldSec = 0.0;
	double LastBlockedChaseFraction = 1.0;
	double SmoothedGroundLiftCm = 0.0;
	bool bThirdPersonCamera = false;
	float ThirdPersonCameraBlend01 = 0.0f;
	FVector2D ChaseOrbitRad = FVector2D::ZeroVector;
	double ChaseReturnSec = 0.;
	double ViewSettleSec = 1.;
	FVector SmoothedChaseLagLocalCm = FVector::ZeroVector;
	double SmoothedChaseRollDeg = 0.0;
	double CurrentChaseDistCm = 2400.0;
	double SmoothedShipFovDeg = 75.0;
	bool bShipFovInitialized = false;
	bool bWasLanded = true;
	int32 Bellies = 0;
	double ScrapeClock = 0.0;
	double NoRoomClock = 0.0; // for how long the pilot has pressed down on something that does not take her wheels
	// Fighting and digging.
	UPROPERTY()
	TObjectPtr<ASpaceBattle> Battle;

	TWeakObjectPtr<ASpaceRaider> Locked;
	double Integrity = 1.0;
	double HitClock = 100.0;   // seconds since the last hit taken
	double HostileCm = 1.0e12;
	double TurretClock = 0.0;
	bool bRefuelAllowed = true;
	bool bMineMode = false;
	FSpaceShipSystems Systems;
	bool bFiredLately = false;
	double SinceFiredS = 1.0e6;
	double SinceBurnS = 1.0e6;

	// Mending by hand: the lamps at each bay's panel and each line's junction, what the player
	// is working on, and the parts each job has used a share of so far.
	void BuildLamps();
	void TickLamps(double Dt);
	void TickAlarm(double Dt);
	bool bAlarm = false;
	double BraceLeft = 0.0;
	UPROPERTY()
	TObjectPtr<ASpaceCharacter> Gunner;
	int32 MannedTurret = -1;
	FVector2D GunnerAim = FVector2D::ZeroVector;
	bool bGunnerFiring = false;
	void TickGunner(double Dt);
	UPROPERTY()
	TArray<TObjectPtr<class UPointLightComponent>> FireLamps;
	TArray<double> FireLevels;
	double LockOnLeft = 0.0;
	double AlarmGlow = 0.0;   // 0 her lamps as they are .. 1 red
	double AlarmClock = 0.0;
	void TickMending(double Dt);
	static int32 FaultKey(const FSpaceFault& Fault) { return Fault.bConduit ? 1000 + Fault.Index : Fault.Index; }

	/** Her turrets: turned toward whatever their gunners are shooting at, and fired. */
	void TickTurrets(double Dt);

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> TurretBases;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> TurretGuns;

	TArray<FVector2D> TurretAim;   // each turret's yaw and pitch, radians, in its mount's own axes
	TArray<double> TurretClocks;
	TArray<double> TurretRecoilM;
	TArray<double> TurretRecoilVel;
	TArray<int32> TurretNextMuzzle;
	int32 Gunners = 0;

	/** Gives the actor the model, lamps and displays of her class; bAfresh after the class has changed. */
	void Dress(bool bAfresh);

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Shell;

	UPROPERTY()
	TArray<TObjectPtr<class UPointLightComponent>> CabinLamps;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Plates;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Lamps;

	UPROPERTY()
	TArray<TObjectPtr<class UMaterialInstanceDynamic>> LampLooks;

	TMap<int32, float> PartsOwed;
	bool bMending = false;
	FSpaceFault MendTarget;
	FString MendName;
	double MendHealth = 1.0;
	int32 WorkedKey = -1;
	double WorkedClock = 0.0;
	double LampClock = 0.0;
	int32 GunnerSkill = 0;
	int32 PilotSkill = 0;
	int32 PilotGunnery = 0;
	int32 PilotMining = 0;
	int32 EngineerSkill = 0;
	int32 NavigatorSkill = 0;
	double Mined[static_cast<int32>(ESpaceGood::Count)] = {};
	FString MineName;
	double MineLeft = 0.0;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Beam;

	// The dash displays.
	UPROPERTY()
	TArray<TObjectPtr<UTextureRenderTarget2D>> Displays;
	UPROPERTY()
	TArray<TObjectPtr<USpaceDiegeticScreenComponent>> CockpitMfds;
	double CockpitMfdSyncAccumSec = 0.0;
	void DestroyCockpitMfds();
	void RefreshCockpitMfdTelemetry();
	FVector ResolveMfdViewerWorldCm() const;
	void ResetCockpitInput();
	void TickCockpitInput(const FCommands& Commands, double Dt);
	int32 FocusedMfdSlot = INDEX_NONE;
	bool bInspectingDash = false;
	int32 CoolingTouchSlot = INDEX_NONE;
	double MfdPressSec[2] = {};
	FVector2D MfdPressUV[2] = {FVector2D::ZeroVector, FVector2D::ZeroVector};
	mutable FSpaceShipErgonomicSolver PilotErgonomics;

	// Phase B V7 Ship Smart-Object Registry (stations[], bunks[], doors[], elevators[]).
	struct FShipSmartStationSpec
	{
		FString Name;
		FString Role;
		FVector SeatM = FVector::ZeroVector;
		FVector StandM = FVector::ZeroVector;
		FVector Faces = FVector::ForwardVector;
		bool bIsPilotHelm = false;
	};
	struct FShipSmartBunkSpec
	{
		FVector StandM = FVector::ZeroVector;
		FVector BedM = FVector::ZeroVector;
		FVector Faces = -FVector::RightVector;
	};
	struct FShipSmartDoorSpec
	{
		FString Name;
		FVector AtM = FVector::ZeroVector;
		FVector Facing = FVector::ForwardVector;
	};
	struct FShipSmartElevatorSpec
	{
		FString ShaftId;
		FVector CabPosM = FVector::ZeroVector;
		FVector Facing = FVector::ForwardVector;
	};
	FSpaceSmartObjectRegistry ShipSmartObjectRegistry;
	bool bShipSmartRegistryDefsLoaded = false;
	FString ShipSmartObjectsClassId;
	FName ShipSmartSiteKey = NAME_None;
	FTransform LastShipSmartObjectsXf = FTransform::Identity;
	TArray<FShipSmartStationSpec> ShipSmartStations;
	TArray<FShipSmartBunkSpec> ShipSmartBunks;
	TArray<FShipSmartDoorSpec> ShipSmartDoors;
	TArray<FShipSmartElevatorSpec> ShipSmartElevators;
	void EnsureShipSmartRegistryDefinitionsLoaded();

	int32 NextDisplay = 0;
	// Whether the displays have been blanked since the seat was left (they are dark with nobody in it).
	bool bDisplaysDark = false;
	bool bDrawAllDisplays = false;
public:
	// (A measuring switch: the dash displays keep their last pictures and are not drawn.)
	bool bHoldDisplays = false;
private:

	// Systems.
	int32 Power[3] = {2, 2, 2};
	double Charge = 1.0;
	double GunHeat = 0.0;
	double ShieldLevel = 1.0;
	double GunCooldown = 0.0;
	int32 NextMuzzle = 0;
	int32 Shots = 0;
	int32 Hits = 0;

	struct FBolt
	{
		FVector AtCm;
		FVector VelocityCm;
		double Age = 0.0;
	};
	struct FBurst
	{
		FVector AtCm;
		double Age = 0.0;
	};
	TArray<FBolt> Bolts;
	TArray<FBurst> Bursts;

	UPROPERTY()
	TObjectPtr<class UInstancedStaticMeshComponent> BoltMeshes;

	UPROPERTY()
	TObjectPtr<class UInstancedStaticMeshComponent> BurstMeshes;

	UPROPERTY()
	TObjectPtr<class UPointLightComponent> BurstLight;

	UPROPERTY()
	TObjectPtr<class UPointLightComponent> MuzzleLight;
};
