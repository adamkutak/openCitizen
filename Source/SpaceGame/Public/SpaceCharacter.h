#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "PlanetTypes.h"
#include "SpaceBattle.h"
#include "SpaceSmartObjectRegistry.h"
#include "SpaceTraversalSystem.h"
#include "PlanetUnreal.h"
#include "SpaceRefreshment.h"
#include "SpaceStrideView.h"
#include "SpacePanelTouch.h"
#include "SpaceBench.h"
#include "SpaceCharacter.generated.h"

class APlanetActor;
class ASpaceCrate;
class ASpaceShip;
class ASpaceSite;
class UCameraComponent;
class UPointLightComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;
class USpaceAnimInstance;
class USpaceDiegeticScreenComponent;
struct FSpaceRidePose;
struct FSpaceCourierTransfer;
struct FSpaceReceiver;
namespace SpaceMetaHuman { struct FSeatHair; }

/** What the player has in hand. Both guns are always carried; the one not in hand is holstered. */
enum class ESpaceItem : uint8
{
	Hands,
	Pistol,
	Rifle,
};

/**
 * The player on foot on a round world: "down" is toward the planet's centre wherever they
 * stand. Movement is the engine's character movement with its gravity direction pointed at the
 * centre every frame.
 *
 * The body is a pressure suit on Epic's mannequin skeleton, animated by USpaceAnimInstance. The
 * view is from its head, so looking down shows the suit, and the arms and weapon in view are
 * the body's own; V steps the camera back over the shoulder.
 *
 *   mouse        look
 *   W S A D      walk          Shift  run          Space  jump
 *   1 2 3        empty hands, pistol, rifle        left button  fire
 *   F            use what the prompt names: pick up or put down a crate, switch a lamp, fly the ship
 *   V            first or third person
 */
UCLASS()
class SPACEGAME_API ASpaceCharacter : public ACharacter, public ISpaceDamageable
{
	GENERATED_BODY()

public:
	/** What the player is asking for this frame. Filled from the keyboard and mouse, or by a script for automatic checks. */
	struct FCommands
	{
		double Forward = 0.0;  // -1 back .. 1 forward
		double Right = 0.0;
		double YawRad = 0.0;   // turn this frame
		double PitchRad = 0.0;
		bool bRun = false;
		bool bWalk = false; // held Alt on foot, for shop entrances and company
		bool bJump = false;
		bool bFire = false;        // held
		bool bAim = false;         // held right mouse: rifle / pistol ADS
		bool bUse = false;         // pressed this frame
		bool bToggleReceiver = false; // 5, draw or stow the hand scanner
		bool bToggleDrink = false; // 4, put a drink away or take it back out
		bool bToggleCover = false; // pressed this frame [C]: snap into / leave tactical cover (or crouch outside cover)
		bool bToggleCrouch = false; // pressed this frame [LeftCtrl]: manual crouch outside cover
		bool bReload = false;       // pressed this frame [R]: manual weapon reload
		bool bMelee = false;        // pressed this frame [Q] (or fire with empty hands): CQC strike
		int32 Select = -1;          // 0 hands, 1 pistol, 2 rifle; -1 keep what is held
		bool bSwapView = false;     // pressed this frame [V]: first or third person
		bool bSwapShoulder = false; // pressed this frame [H]: swap 3P over-the-shoulder side
	};

	ASpaceCharacter();

	virtual void Tick(float DeltaSeconds) override;
	virtual void CalcCamera(float DeltaTime, struct FMinimalViewInfo& OutResult) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** Stands the character on the ground at a point, facing along Heading. */
	void Place(APlanetActor* InPlanet, const planet::Vec3d& GroundDir, const planet::Vec3d& InHeading);
	/** Stands the character at a point of a floor that is already there (in a hall, under a roof), feet on it, facing a way. */
	void PlaceOnFloor(APlanetActor* InPlanet, const FVector& FloorCm, const FVector& FacingCm);
	/** Shared reference for the capsule, camera, smart seats, and animation. */
	FVector WalkUpAt(const FVector& PositionCm, bool* bOutDeck = nullptr) const;

	/** The ship this character can board. Aboard it, "down" is the ship's down and the ship carries them. */
	void SetShip(ASpaceShip* InShip);
	bool IsAboard() const { return bAboard; }
	/** The ship they are aboard (or can board): their own, or a prize they have gone across to. */
	ASpaceShip* ShipOf() const { return Ship; }

	/**
	 * Sits the character on a vehicle: fixed to it at a place in the vehicle's own space (where
	 * the middle of the body goes, centimetres), limbs laid as the pose says, no longer walking.
	 */
	void StartRiding(AActor* Vehicle, const FVector& PlaceCm, const FSpaceRidePose& Pose);
	/** Lets go of the vehicle. The caller then stands the character somewhere (Place or StandUpAboard). */
	void StopRiding();
	bool IsRiding() const { return bRiding; }

	/** Marks the character visibly seated in a ship pilot or turret seat (driven by ASpaceShip::SyncSeatedCrewAnimBridge). */
	void EnsureBodyBuilt() { if (!bBodyBuilt) { BuildBody(); } }
	void ReleaseClaimsForShipSeat();
	void SetSeatedInShip(bool bInSeatedInShip);
	bool IsSeatedInShip() const { return bSeatedInShip; }
	bool HasVisibleBackKit() const;
	USpaceAnimInstance* Animation() const;

	/** Called by the ship when the pilot leaves the seat: on their feet, facing along Forward. */
	void StandUpAboard(const FVector& ForwardCm);

	/** Turns the character to face along a level direction of the world. */
	void FaceAlong(const FVector& ForwardCm)
	{
		Heading = planet::normalized(PlanetUnreal::ToPlanetPosition(ForwardCm.GetSafeNormal() * 100.0));
		BodyHeading = Heading;
		bBodyHeadingInitialized = true;
	}

	/** Follow a turning deck without changing pitch or closing the gap
	 * between the direction of the body and the direction of the gaze. */
	void FollowDeckTurn(const FQuat& WorldTurn)
	{
		const auto Rotate = [&WorldTurn](const planet::Vec3d& Direction)
		{
			return planet::normalized(PlanetUnreal::ToPlanetPosition(
				WorldTurn.RotateVector(PlanetUnreal::Direction(Direction)) * 100.));
		};
		Heading = Rotate(Heading);
		if (bBodyHeadingInitialized) { BodyHeading = Rotate(BodyHeading); }
	}

	/** The eye's position, in metres from the planet's centre. */
	planet::Vec3d EyePositionM() const;

	/** Height of the feet above the terrain, in metres; about zero when standing. */
	double FeetAboveGroundM() const;

	/** When set, these commands are used instead of the keyboard and mouse. */
	TOptional<FCommands> Script;

	bool IsCarrying() const { return Carried != nullptr; }
	const ASpaceCrate* CarriedCrate() const { return Carried; }
	const FSpaceCourierTransfer* KitTransfer() const { return Courier.Get(); }
	bool IsSurveying() const;
	int32 SurveyCount() const;
	double SurveyProgress() const;
	FString ScannerStatus() const;
	bool AcceptDrink(SpaceRefreshment::EDrink Type, class ASpaceNpc* Server = nullptr);
	bool ReceivingDrinkFrom(const ASpaceNpc* Server) const;
	const SpaceRefreshment::FPortion& Drink() const { return Refreshment; }
	const UStaticMeshComponent* HandItem() const { return PersonalItem.Get(); }
	FString DrinkName() const;

	/** Takes a crate in both hands (putting any weapon away first). */
	void Carry(ASpaceCrate* Crate);

	ESpaceItem Held() const { return Item; }
	/** The stack of the pack that holds the best gun of a kind, or -1 if none is carried. */
	int32 Carries(ESpaceItem Which) const;
	/** What a shot from the gun in hand does. */
	double ShotDamage() const;
	int32 ShotsLanded() const { return ShotsHit; }
	/** Shots left before another charge pack is wanted. */
	int32 RoundsLeft() const { return Rounds; }

	/** What pressing F or E would do right now, for the screen; empty when nothing is in reach. */
	FString FocusPrompt() const { return Prompt; }
	const AActor* FocusTarget() const { return Focus.Get(); }
	bool IsFocusingOn(const AActor* Other) const { return Other && Focus.Get() == Other; }
	/** Ship-local controls use the same crouch height and over-shoulder aim as terminal screens. */
	FVector InteractionHeadCm() const
	{
		const FVector Local = bEyeSpringInitialized ? SmoothedEyeLocalCm : FVector(0.,0.,64.);
		return GetActorTransform().TransformPositionNoScale(Local);
	}
	/** How far ahead of the middle of the body their own eyes are, cm. */
	double OwnEyesAheadCm() const { return SmoothedEyeLocalCm.X+StepView.Forward; }
	FVector InteractionAim() const
	{
		return ThirdPersonBlend01 > .5f && bCachedCameraValid && !CachedAimCm.IsNearlyZero() ? CachedAimCm : LookDirection();
	}

	/** Phase B Smart-Object contextual [E] interaction state & lifecycle. */
	bool IsInSmartObjectSlot() const { return bPlayerSmartClaimActive && ActivePlayerSmartClaim.IsValid(); }
	const FSpaceSmartObjectClaim& ActiveSmartObjectClaim() const { return ActivePlayerSmartClaim; }
	SpaceBench::FSample BenchPose() const { return BenchMove.Sample(); }
	bool TryBeginPlayerSmartObjectInteract();
	void ReleasePlayerSmartObjectClaim(bool bStepToEntryStand = true);

	/** Phase B VS2 contextual tactical cover ([C]) & CQC melee state & lifecycle. */
	/** Running out at the end of a sprint: cm until they stand; below 0 otherwise. */
	double RunOutToGoCm() const { return RunOutA > 0. ? FMath::Square(FVector::VectorPlaneProject(GetVelocity(), GetActorUpVector()).Size())/(2.*RunOutA) : -1.; }
	bool IsInTacticalCover() const { return bPlayerCoverClaimActive && ActivePlayerCoverClaim.IsValid(); }
	bool IsInLowCover() const { return IsInTacticalCover() && ((ActivePlayerCoverClaim.SlotKindMask & ESpaceSmartSlotKind::CombatCoverLow) != 0u); }
	uint8 ActiveCoverPeekMode() const { return PlayerCoverPeekMode; }
	const FSpaceSmartObjectClaim& ActiveCoverClaim() const { return ActivePlayerCoverClaim; }
	bool IsAiming() const { return bPlayerAiming; }
	uint32 RecoilPulseCounter() const { return PlayerRecoilPulseId; }
	uint32 MeleeActionCounter() const { return PlayerMeleeActionId; }
	bool TryTogglePlayerCover();
	void ReleasePlayerCoverClaim(bool bRestoreStandingCapsule = true);
	bool TriggerPlayerMeleeStrike();

	/** Warp-driven GASP obstacle traversal (0.50-2.15 m Hurdle / Vault / Mantle). */
	FSpaceTraversalController TraversalController;
	bool IsTraversing() const { return TraversalController.IsActive(); }
	const FSpaceTraversalAnimSnapshot& ActiveTraversalSnapshot() const { return TraversalController.GetLastSnapshot(); }
	bool TryStartTraversal();
	void CancelTraversal();

	/** Shot: health goes, and comes back by itself after a few seconds out of the fight. */
	virtual void TakeHit(double Damage, const FVector& AtCm, AActor* By) override;
	double HealthShare() const { return Health / 100.0; }
	/** Seconds since last hurt. */
	double SinceHurt() const { return HurtClock; }
	/** Health gone: out of the fight until the game picks the character up (see Revive). */
	bool IsDown() const { return Health <= 0.0; }
	void Revive();
	/** Gives back so many points of health (a medical kit). */
	void Heal(const double Points) { Health = FMath::Clamp(Health + Points, 0.0, 100.0); }
	/** Which way the eye looks, in the world, and how far above level, radians. */
	FVector LookDirection() const;
	double LookPitchRad() const { return PitchRad; }

	/** Someone has spoken to the character: who, and what they said. Shown for a few seconds. */
	void Hear(const FString& Who, const FString& Words, double HoldSec = 2.5);
	const FString& HeardFrom() const { return Speaker; }
	const FString& HeardWords() const { return Speech; }
	/** 1 while the words are fresh, falling to 0 as they go. */
	double HeardFresh() const;

	/** Third person: the camera stands back from the body. Orbit turns it round the body (0 behind, pi in front). */
	bool bThirdPerson = false;
	double OrbitRad = 0.0;
	double BoomCm = 330.0;
	/** Switches between first-person (hiding MetaHuman head/hair and neck_01 on skin overlay) and third-person views. */
	void SetFirstPerson(bool bFirstPerson);
	/** Directly hides/shows the pilot's MetaHuman head/face/hair/neck while seated in a ship (1P cockpit vs 3P chase). */
	void SetPilotHeadHidden(bool bHidden);

	/** Manual crouch, timed reload, timed equip/holster, and smooth 1P<->3P camera telemetry. */
	bool IsManualCrouching() const { return bManualCrouch; }
	void SetManualCrouch(bool bInCrouch);
	bool IsReloading() const { return ReloadTimerSec > 0.0; }
	/** How far the change of magazine has got, 0 to 1; and what a full one holds. */
	double ReloadShare() const { return ReloadTimerSec > 0.0 ? FMath::Clamp(1.0 - ReloadTimerSec / ReloadDurationSec, 0.0, 1.0) : 0.0; }
	int32 MagazineSize() const { return MaxMagazineRounds(); }
	bool StartReload();
	void Equip(ESpaceItem NewItem) { Hold(NewItem); }
	bool IsUnequipping() const { return UnequipTimerSec > 0.0; }
	bool IsEquipping() const { return EquipTimerSec > 0.0 || UnequipTimerSec > 0.0; }
	float ViewBlendAlpha() const { return ThirdPersonBlend01; }
	/** Aiming through the sight with their own eyes: how far into it they are, where the gun is then (as the body sees it) and how it lies in the hand. */
	float SightedGun(FTransform& InBody, FTransform& InHand) const;
	float ShoulderSideSign() const { return TargetShoulderSign; }
	double CurrentCameraBoomCm() const { return CurrentBoomCm; }
	double SeatedFreelookYawRadians() const { return SeatedFreelookYawRad; }
	double SeatedFreelookPitchRadians() const { return SeatedFreelookPitchRad; }

	/** Canonical AAA 1P/3P camera, seated freelook, weapon/carry reach & timing constants. */
	static constexpr float ViewBlendDurationSec = 0.22f;
	static constexpr double ThirdPersonBoomExplorationCm = 220.0;
	static constexpr double ThirdPersonBoomIndoorCm = 165.0;
	static constexpr double ThirdPersonBoomAdsCm = 125.0;
	static constexpr double ThirdPersonBoomFallbackCm = 330.0;
	static constexpr float AdsFovDeltaDeg = -15.0f;
	static constexpr float SprintFovDeltaDeg = 6.0f;
	static constexpr float SeatedFreelookMaxYawDeg = 75.0f;
	static constexpr float SeatedFreelookMinPitchDeg = -45.0f;
	static constexpr float SeatedFreelookMaxPitchDeg = 60.0f;
	static constexpr float TurnInPlaceDeadzoneDeg = 55.0f;
	static constexpr double CarriedCrateForwardCm = 52.0;
	static constexpr double CarriedCrateDownFromHeadCm = 15.0;
	static constexpr double MaxArmReachEnvelopeCm = 92.0;
	static constexpr double ReloadDurationSec = 2.2;
	static constexpr double EquipTransitionDurationSec = 0.45;
	static constexpr double UnequipTransitionDurationSec = 0.22;
	static constexpr double EquipDrawDurationSec = 0.28;
	static constexpr float FirstPersonHitReactScale = 0.35f;

	/** Pure deterministic AAA 1P/3P camera, freelook, and crate carry helpers (tested headlessly). */
	static float StepViewBlendAlpha(
		float CurrentAlpha,
		bool bTargetThirdPerson,
		float DeltaSeconds,
		float BlendDurationSec = ViewBlendDurationSec);
	static double ComputeContextBoomDistanceCm(
		bool bAiming,
		bool bIndoorOrAboard,
		bool bOrbitActive = false,
		double FallbackBoomCm = ThirdPersonBoomFallbackCm);
	static double StepDampedBoomLengthCm(
		double InCurrentBoomCm,
		double TargetBoomCm,
		double HitBoomCm,
		bool bHitObstacle,
		float DeltaSeconds);
	static float ComputeTargetFovDeg(float BaseFovDeg, bool bAiming, bool bSprinting);
	static void ClampSeatedFreelook(double& InOutYawRad, double& InOutPitchRad);
	static FVector ComputeCarriedCrateLocationCm(const FVector& HeadCm, const FVector& FacingCm, const FVector& UpCm);

	int32 ShotsFired = 0;
	int32 ShotsHit = 0;
	bool bGroundFound = false;
	/** Hangs the character at a place of the world until something solid is found under it there (a deck, a floor). */
	void StandAt(const FVector& WorldCm)
	{
		CancelTraversal();
		ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/false);
		ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
		SetManualCrouch(false);
		WaitAtCm = WorldCm;
		bGroundFound = false;
		ResetCameraSmoothing();
		SetActorLocation(WorldCm);
	}

private:
	bool bRiding = false;
	bool bSeatedInShip = false;
	bool bPreSeatThirdPerson = false;
	bool bBackKitShownBeforeSeat = false;
	void SyncSeatBackKit();
	FCommands ReadInput() const;
	void Fire(const FVector& From, const FVector& Along);
	void FindFocus(const FVector& From, const FVector& Along);
	void BuildBody();
	void Hold(ESpaceItem NewItem);
	void TickRefreshment(FCommands& Input, float Dt);
	void StowDrink();
	void TickReceiver(FCommands& Input, float Dt);
	void StowReceiver();
	void UpdateReceiverPose(struct FSpaceNpcAnimBridgeState& State) const;
	void PressPanel(USpaceDiegeticScreenComponent& Screen, FVector2D UV);
	void TickPanel(USpaceAnimInstance& Pose, double Dt);
	bool CanTouchPanel() const;
	TWeakObjectPtr<USpaceDiegeticScreenComponent> TouchedPanel;
	SpacePanelTouch::FStroke PanelStroke;
	bool MountReceiver();
	TSharedPtr<FSpaceReceiver> Receiver;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Scanner;
	UPROPERTY(Transient)
	TObjectPtr<class UProceduralMeshComponent> ScannerGlass;
	UPROPERTY(Transient)
	TObjectPtr<class UTextureRenderTarget2D> ScannerPage;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> ScannerDisplay;
	bool CanHoldDrink() const;
	bool ShowDrink(SpaceRefreshment::EDrink Type);
	void SyncDrinkPose(struct FSpaceNpcAnimBridgeState& State) const;
	SpaceRefreshment::FPortion Refreshment;
	bool bDrinkButtonDown = false;
	double OrderStart = -100.;
	TWeakObjectPtr<ASpaceNpc> OrderServer;
	FVector OrderEdge = FVector::ZeroVector;
	FVector OrderFront = FVector::ZeroVector;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> PersonalItem;
	void FinishPendingWeaponSwapImmediately();
	void PlaceWeapons();
	friend struct FSpaceStreetcar;
	friend struct FSpaceShuttle;
	bool EnterPlayerSmartObject(ASpaceSite* TargetSite, const FSpaceSmartObjectClaim& ClaimedSlot);
	bool PreviewNearbyPlayerSmartObject(ASpaceSite*& OutSite, FString& OutPrompt, int32& OutId) const;
	void SyncSmartObjectAnimBridge(
		USpaceAnimInstance* AnimInst,
		const FVector& PlanetUpWorldCm,
		const FVector& BodyRightWorldCm,
		const FVector2D& GroundVelLocalMps) const;
	void ApplyFirstPersonNeckVisibility(bool bFirstPerson);
	void UpdatePlayerCamera(float DeltaTime, bool bSnapImmediate);
	void CutView() const;
	void ResetCameraSmoothing();
	int32 MaxMagazineRounds() const;
	bool HasChargePackInBelt() const;
	bool ConsumeChargePackForReload();

	static constexpr int32 PlayerSmartClaimantId = -7001;
	static constexpr int32 PlayerCoverClaimantId = -7003;

	UPROPERTY()
	TObjectPtr<UCameraComponent> Eye;

	/** The two guns. Each hangs from the hand that holds it or from its holster on the suit. */
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Pistol;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Rifle;

	/** The thing F would use, if any. */
	UPROPERTY()
	TObjectPtr<AActor> Focus;

	/** The 3D diegetic screen currently targeted by the player's gaze ray, if any. */
	TWeakObjectPtr<USpaceDiegeticScreenComponent> FocusedScreen;
	FVector2D FocusedScreenUV = FVector2D(0.5, 0.5);

	/** Phase B player Smart-Object interaction focus & active reservation. */
	TWeakObjectPtr<ASpaceSite> FocusedSmartSite;
	int32 FocusedSlot = INDEX_NONE;
	TWeakObjectPtr<ASpaceSite> ActivePlayerSmartSite;
	FSpaceSmartObjectClaim ActivePlayerSmartClaim;
	bool bPlayerSmartClaimActive = false;
	float SmartObjectBlendAlpha = 0.0f;
	SpaceBench::FState BenchMove;
	double BenchEntryPitch = 0.;
	bool bBenchMoveArmed = false;

	/** Phase B VS2 player tactical cover claim, weapon ADS/recoil & CQC melee state. */
	TWeakObjectPtr<ASpaceSite> ActivePlayerCoverSite;
	FSpaceSmartObjectClaim ActivePlayerCoverClaim;
	bool bPlayerCoverClaimActive = false;
	FVector PlayerCoverNormalWorld = FVector::ZeroVector;
	FVector PlayerCoverPeekWorldCm = FVector::ZeroVector;
	uint8 PlayerCoverPeekMode = 0; // 0=Hidden, 1=PopUp, 2=LeanLeft, 3=LeanRight
	bool bPlayerAiming = false;
	bool bPlayerSprinting = false;
	bool RunOutClear(double Way) const; // ground all the way, and nothing and nobody on it
	bool bRunOutSpent = false;
	double RunOutA = 0.; // how hard they brake at the end of a sprint, cm/s2; 0: it is none
	double AimHoldSeconds = 0.0;
	float AimOffsetYawDegCached = 0.0f;
	float AimOffsetPitchDegCached = 0.0f;
	uint32 PlayerRecoilPulseId = 0u;
	uint32 PlayerMeleeActionId = 0u;
	double MeleeGuardWindowSec = 0.0;
	double MeleeStrikeActiveSec = 0.0;
	double MeleeCooldownSec = 0.0;

	UPROPERTY()
	TObjectPtr<UPointLightComponent> MuzzleFlash;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Tracer;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Marks;

	UPROPERTY()
	TArray<TObjectPtr<USceneComponent>> MetaHumanParts;
	TSharedPtr<SpaceMetaHuman::FSeatHair> SeatHair;

	UPROPERTY()
	TObjectPtr<APlanetActor> Planet;

	UPROPERTY()
	TObjectPtr<ASpaceCrate> Carried;
	friend struct FSpaceCourierTransfer;
	friend struct FSpaceFieldTake;
	friend struct FSpacePanelTake;
	TSharedPtr<FSpaceCourierTransfer> Courier;

	UPROPERTY()
	TObjectPtr<ASpaceShip> Ship;

	bool bAboard = false;
	FVector HeadingInShip = FVector::ForwardVector; // the heading while aboard, in the ship's own axes, so it turns with the ship

	planet::Vec3d Heading{1.0, 0.0, 0.0};
	double PitchRad = 0.0;
	double FireCooldown = 0.0;
	double FlashSeconds = 0.0;
	int32 NextMark = 0;
	ESpaceItem Item = ESpaceItem::Hands;
	ESpaceItem ItemBeforeCarrying = ESpaceItem::Hands;
	FString Prompt;
	bool bTriggerWasHeld = false;
	bool bBodyBuilt = false;
	bool bMetaHumanBody = false;
	bool bLastThirdPerson = false;
	FVector EyeInChest = FVector::ZeroVector; // the eye point inside the helmet, in the chest bone's axes
	FVector HeadRestCm = FVector::ZeroVector; // the head joint of the standing body, in the body's own axes
	bool bHeadDue = false; // the view is changing: the head comes or goes once the camera is there
	FVector EyeAt = FVector(10.5, 0.0, 80.0); // the eye from the middle of the body, forward and up, cm: the body's own report says where
	FTransform HipMount = FTransform::Identity; // where the pistol hangs when put away, in the thigh bone's axes
	bool bHipMountGiven = false;
	FVector WaitAtCm = FVector::ZeroVector; // where the character hangs until the ground under it is solid

	FString Speaker;
	FString Speech;
	double SpeechUntil = 0.0;

	double Health = 100.0;
	double HurtClock = 100.0;
	int32 Rounds = 30;
	/** Takes a shot's worth of charge: from the pack in the gun, or a fresh one from the belt. False when there is none. */
	bool Loaded();

	// --- AAA 1P/3P Camera, Crouch, Reload, Equip, Turn-In-Place & Seated Freelook State ---
	bool bManualCrouch = false;
	float TargetCapsuleHalfHeightCm = 88.0f;
	double ReloadTimerSec = 0.0;
	double EquipTimerSec = 0.0;
	double UnequipTimerSec = 0.0;
	ESpaceItem PendingEquipItem = ESpaceItem::Hands;
	ESpaceItem VisualItemInHand = ESpaceItem::Hands;
	bool bPendingWeaponSwap = false;
	bool bWeaponSocketSwappedAtMidpoint = false;
	bool bFireCommandActive = false;
	int32 PlayerHitReactPulseId = 0;
	FVector PlayerHitReactDirLocal = FVector(1.0, 0.0, 0.0);
	int32 PlayerHitReactSeverity = 0;
	bool bWasFalling = false;
	bool bWasJumpHeld = false;
	double AirborneDurationSec = 0.0;
	double LandRecoverySec = 0.0;

	float ThirdPersonBlend01 = 0.0f;
	double CurrentBoomCm = 220.0;
	float TargetShoulderSign = 1.0f;
	float BlendedShoulderSign = 1.0f;
	float CurrentFovDeg = 75.0f;
	bool bFovInitialized = false;
	FVector SmoothedEyeLocalCm = FVector(10.5, 0.0, 80.0);
	bool bEyeSpringInitialized = false;
	double SmoothedThirdPersonPivotZCm = 62.0;
	bool bThirdPersonPivotInitialized = false;
	bool bAuthGameModePrereqAdded = false;
	uint64 LastCameraUpdateFrame = 0;
	bool bCamAnchorInitialized = false;
	bool bLastCamAboard = false;
	FVector LastCamActorLocWorldCm = FVector::ZeroVector;
	FVector LastCamActorLocalShipCm = FVector::ZeroVector;
	double SmoothedStepUpOffsetCm = 0.0;
	SpaceStrideView::FResponse StepView;
	FVector SmoothedThirdPersonAnchorCm = FVector::ZeroVector;
	FVector SmoothedThirdPersonAnchorVelCm = FVector::ZeroVector;
	bool bThirdPersonAnchorInitialized = false;
	bool bHystereticRoofAbove = false;
	double RoofHysteresisTimerSec = 0.0;
	bool bRoofHysteresisInitialized = false;
	double BoomUnblockHoldSec = 0.0;
	double LastBlockedBoomCm = 220.0;
	FVector CachedCamPosCm = FVector::ZeroVector;
	FRotator CachedCamRot = FRotator::ZeroRotator;
	FVector CachedHeadCm = FVector::ZeroVector;
	FVector CachedAimCm = FVector::ForwardVector;
	bool bCachedCameraValid = false;

	float FirstPersonAdsAlpha = 0.0f;
	double BreathClockSec = 0.0;
	float WeaponRecoilKickAlpha = 0.0f;
	FTransform CachedRifleHandRelXf = FTransform::Identity;
	FTransform CachedPistolHandRelXf = FTransform::Identity;
	bool bAdsTransformApplied = false;
	FTransform AdsInBody = FTransform::Identity;
	FTransform AdsInView = FTransform::Identity; // where the gun is to be, as the camera sees it

	planet::Vec3d BodyHeading{1.0, 0.0, 0.0};
	bool bBodyHeadingInitialized = false;
	bool bSteppingTurn = false;
	float CachedFacingYawDeltaRad = 0.0f;
	double SeatedFreelookYawRad = 0.0;
	double SeatedFreelookPitchRad = 0.0;
};
