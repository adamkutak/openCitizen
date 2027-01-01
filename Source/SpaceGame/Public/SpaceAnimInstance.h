#pragma once

#include "Animation/AnimInstance.h"
#include "Animation/TrajectoryTypes.h"
#include "CoreMinimal.h"
#include "SpaceCoverSystem.h"
#include "SpaceCheckout.h"
#include "SpaceAttention.h"
#include "SpaceRespiration.h"
#include "SpaceCounterService.h"
#include "SpaceNpcSchedule.h"
#include "SpaceShipErgonomicAnim.h"
#include "SpaceSpeech.h"
#include "SpaceBench.h"
#include "SpacePanelTouch.h"
#include "SpaceSeaLegs.h"
#include "SpaceHandGame.h"
#include "SpaceRefreshment.h"
#include "SpaceSeatedLife.h"
#include "SpaceTraversalSystem.h"
#include "SpaceCoverBody.h"
#include "SpaceFightBody.h"
#include "SpaceBodyTalk.h"
#include "SpaceBodyTalkMoves.h"
#include "SpaceBodyStep.h"
#include "SpaceBodyLittle.h"
#include "SpaceAnimInstance.generated.h"

class UAnimSequence;
class UPoseSearchDatabase;
class UStaticMesh;
class UStaticMeshComponent;

/**
 * Sitting astride something (the speeder bike): no clip is played; the limbs are simply laid
 * to the saddle, pegs and handlebars. Places are in the body's own space, centimetres:
 * X to its left, Y forward, Z up from the soles of its feet as it stands.
 */
struct FSpaceRidePose
{
	bool bOn = false;
	bool bLegsOnly = false;   // only the legs are laid (a crouch): the rest of the body keeps what its clips give it
	bool bThrown = false;     // laid on the ground by a fight: gone into, and out of, from however they were
	bool bGun = false;        // and with a weapon still in the hand
	bool bStill = false;      // and has come to rest: whatever arm still stands up goes down
	FVector HipsCm = FVector::ZeroVector;   // and then: where the hips belong in the world,
	FVector HipsFrom = FVector::ZeroVector; // and where in the body they were taken to be for the limbs below
	FVector FloorCm = FVector::ZeroVector, FloorUp = FVector::ZeroVector; // the ground they come down on, in the world
	const class UAnimSequence* Clip = nullptr; // going down as somebody was filmed doing it: which clip, how far into it, how much of it, and how the hips are turned, in the world
	float ClipAt = 0.f, ClipWeight = 0.f;
	FQuat ClipHips = FQuat::Identity;
	float LeanDeg = 0.f;      // how far the back leans forward
	FVector Knee[2] = {FVector::ZeroVector, FVector::ZeroVector};   // left, right
	FVector Ankle[2] = {FVector::ZeroVector, FVector::ZeroVector};
	FVector Elbow[2] = {FVector::ZeroVector, FVector::ZeroVector};
	FVector Wrist[2] = {FVector::ZeroVector, FVector::ZeroVector};
};

/** What the character is holding, which decides how it stands and moves. */
enum class ESpaceStance : uint8
{
	Unarmed,
	Pistol,
	Rifle,
};

/**
 * Seam A (Lane 2 B2-Anim <-> Lane 3 B3-World): Pure POD bridge between civilian/player
 * Smart-Object simulation, circadian schedules, and MetaHuman Motion Matching / FBIK / RigLogic.
 */
struct SPACEGAME_API FSpaceNpcAnimBridgeState
{
	// --- Planet-Up & Motion Matching Trajectory (Character-Local Tangent Frame) ---
	bool bMetaHumanPipelineActive = false; // Disables legacy StraightenSpine() when true!
	FVector PlanetUpWorld = FVector::UpVector;
	FVector2D DesiredGroundVelLocalCm = FVector2D::ZeroVector; // +X Forward, +Y Right in tangent plane
	float FacingYawDeltaRad = 0.0f;                            // Desired turn-in-place / pivot delta
	FSpaceLocomotionLayerSpec LayerSpec;                       // From FSpaceNpcDailySchedule::ResolveLocomotionLayer()

	// --- Active Smart-Object Contextual Anim & Control Rig IK ---
	bool bInSmartObjectSlot = false;
	FName ActiveSlotKind = NAME_None;          // Canonical 17 slot_kinds (e.g., "sit_diner_booth")
	FString ContextualAnimAssetPath;           // "/Game/Animation/Contextual/CA_*"
	FVector SeatHipTargetWorldCm = FVector::ZeroVector;
	bool bHasSeatHipTarget = false;
	FVector LeftHandIKWorldCm = FVector::ZeroVector;
	FVector RightHandIKWorldCm = FVector::ZeroVector;
	float HandIKAlpha = 0.0f;                  // [0..1] smooth ease into < 5 mm hand contact
	SpaceRefreshment::FPose CupMotion;
	FTransform ScannerInActor = FTransform::Identity;
	float ScannerGrip = 0.f;
	float ScannerPress = 0.f;
	float ScannerDial = 0.f;
	bool bOperateScanner = false;
	SpaceCheckout::FTurn Checkout;
	float GreetingSecondsLeft = 0.f;
	SpaceHandGame::FThrow RoundHand;
	FVector ToPartnerWorldCm=FVector::ZeroVector;
	SpaceCounterService::FPose Table;
	FVector ServiceFront = FVector::ZeroVector;
	FVector ReceiveTargetWorldCm = FVector::ZeroVector;
	float ReceiveAlpha = 0.f;
	FName HeldPropId = NAME_None;              // Matches prop_interaction_registry.json held_prop_pool

	// --- MetaHuman Gaze, RigLogic Mood & LOD Tiering ---
	FVector LookAtWorldCm = FVector::ZeroVector;
	bool bHasLookAtTarget = false;
	ESpaceConversationMood Mood = ESpaceConversationMood::Neutral;
	ESpaceConversationGesture Gesture = ESpaceConversationGesture::IdleListen;
	FSpaceConversationFacialWeights FacialWeights; // Smile, BrowFurrow, JawTalk, HeadNod, PostureOpenness [0..1]
	bool bIsSpeaking = false;
	bool bSpeakingToPlayer = false;
	bool bInStreetTalk = false;
	SpaceAttention::FEncounter Encounter;
	FVector FixationOffsetCm = FVector::ZeroVector;
	SpaceRespiration::FCycle Respiration;
	bool bStandingAtRest = false;
	float Attention = 0.f;   // recover the gaze from the pose, even when the clip looks away
	float ReplyTime = 0.f;
	SpaceSpeech::FCue SpeechCue;
	FVector3f Articulation = FVector3f::ZeroVector;
	SpaceSpeech::FViseme Form;
	bool bYieldingToPlayer = false;
	float ViewerDistanceCm = 0.0f;             // Drives Near (< 18 m) / Mid (18-45 m) / Far (> 45 m) Face & URO LOD

	// --- Phase B VS2 Additive Combat, Cover & Weapon Stance State (Zero VS1 Breakage) ---
	FVector CoverNormalWorld = FVector::ZeroVector;          // Projected onto character-local tangent plane
	FVector CoverPeekWorldCm = FVector::ZeroVector;          // Resolved left/right/popup peek target
	uint8 CoverPeekMode = 0;                                 // 0=Hidden, 1=PopUp, 2=LeanLeft, 3=LeanRight
	bool bWeaponPistol = false;                              // Distinguishes Pistol vs Rifle when ArmedState != Unarmed
	float AimOffsetYawDeg = 0.0f;                            // [-90..+90] for 8-way MH_Rifle_ADS_AimOffset / Pistol AO
	float AimOffsetPitchDeg = 0.0f;                          // [-65..+70] for 8-way AimOffset
	float WeaponForegripIKAlpha = 0.0f;                      // [0..1] Left-hand foregrip / two-hand pistol support IK
	uint32 RecoilPulseId = 0u;                               // Monotonic trigger for UpperBody.AdditiveRecoil montage
	uint32 MeleeActionId = 0u;                               // Monotonic trigger for CQC melee montage slot
	FName ActiveCombatMontageSlot = NAME_None;               // e.g. "UpperBody.MeleeStrike", "FullBody.CoverPeek"
};

/**
 * Pure deterministic output of the Phase B VS2 Combat, Cover, Weapon, Crate & CQC overlay solver.
 * Consumed by USpaceAnimInstance Blueprint/ControlRig output pins, live procedural MetaHuman
 * skeletal pose evaluation, and pure unit tests (zero live UWorld dependency).
 */
struct SPACEGAME_API FSpaceCombatOverlayEval
{
	bool bCombatOrCarryActive = false;
	float Spine02BlendWeight = 0.0f;
	float ClavicleBlendWeight = 0.0f;
	float RightHandIKWeight = 0.0f;
	float LeftHandIKWeight = 0.0f;
	FVector RightHandOffsetLocalM = FVector::ZeroVector;     // Character local (+X Fwd, +Y Right, +Z Up), metres
	FVector LeftHandOffsetLocalM = FVector::ZeroVector;      // Character local (+X Fwd, +Y Right, +Z Up), metres
	FName RightHandSocketName = NAME_None;
	FName LeftHandSocketName = NAME_None;
	FName CoverBraceSocketName = NAME_None;
	float MuzzlePitchDeg = 0.0f;                             // -28 deg low-ready; 0 deg ADS
	float MuzzleYawDeg = 0.0f;                               // +22 deg rifle low-ready; 0 deg ADS
	float ClampedAimYawDeg = 0.0f;                           // [-90..+90]
	float ClampedAimPitchDeg = 0.0f;                         // [-65..+70]
	float CapsuleHalfHeightCm = 88.0f;                       // 62 cm LowCover crouch vs 88 cm standing/HighCover
	float CoverPelvisDropCm = 0.0f;                          // 26 cm pelvis drop in LowCover (88 -> 62 cm)
	FVector CoverPeekOffsetLocalM = FVector::ZeroVector;     // PopUp +0.32 m Z, LeanLeft -0.42 m Y, LeanRight +0.42 m Y
	bool bUseTwoHandGrip = false;
	bool bIsLowCover = false;
	bool bIsHighCover = false;
	bool bIsHandToHandGuard = false;
	bool bIsCrateCarry = false;
	bool bIsWeaponPistol = false;
};

/**
 * Animates characters in code AND serves as the Blueprintable C++ base class for
 * ABP_SpaceMetaHuman_Body (Phase B Motion Matching + Planet-Up Control Rig FBIK).
 *
 * Preserves full round-planet & banking-ship tangent-plane local gravity so locomotion,
 * trajectory prediction, Foot-Lock IK (-PlanetUpWorld), and Hand-IK work identically at the
 * poles, equator, and aboard rolling V7 ships.
 */
UCLASS(Transient, Blueprintable)
class SPACEGAME_API USpaceAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	/** Which captured wait they stand in (INDEX_NONE: none), where in it, and how much of them it has: for the face. */
	float WaitShown(int32& Wait, float& At) const { Wait = OwnWait; At = OwnWaitAt; return OwnWait >= 0 ? OwnStandBlend : 0.f; }
	/** Velocity over the ground, metres a second, forward and to the right of where the body faces. */
	FVector2D GroundVelocity = FVector2D::ZeroVector;
	/** Where a resident's body was, and how much something keeps it from going where its legs go (0 to 1). */
	FVector StoodCm = FVector::ZeroVector;
	float HeldUp = 0.f;
	/** What they are turning to and have not come round to yet, rad to their right: the eyes go there first, then the head, then the rest. */
	float TurnAheadRad = 0.f;
	/** A take that moves them itself (SpaceBodySteps.h), for as long as Frame keeps up; and, from the animation, whether they could play one. */
	struct FStepping
	{
		const UAnimSequence* Clip = nullptr;
		float Time = 0.f, Phase = 0.f;
		uint64 Frame = 0;
		bool bCan = false;
		// With a weapon in hand (SpaceFightSteps.h): how far they still have to come round, rad to their right, and how far each ankle is from where
		// the clip has it (aside, ahead, round), since a foot that stands stays where it is.
		bool bArmed = false, bArms = true, bGoes = false, bPistol = false, bStrolls = false; // (bArms: filmed with one in hand; bGoes: it takes them somewhere)
		float Left = 0.f;
		FVector Feet[2] = {FVector::ZeroVector, FVector::ZeroVector};
		bool On() const { return Clip && Frame && GFrameCounter-Frame <= 1; }
	} Stepping;
	// How far they still have to come round to where they want to face, rad, and how long they have stood since they last walked (SpaceBodyLittle.h).
	uint64 RoundFrame = 0;
	double RoundLeft = 0., StoodFor = 9.;
	SpaceBody::FLittle Little;
	// Somebody who stands takes one step over to a place beside them: how far they were moved for it since the last picture, and what is still to go (FSpaceBodySteps::Over).
	uint64 OverFrame = 0;
	FVector OverWent = FVector::ZeroVector, OverLeft = FVector::ZeroVector;
	// One-frame camera guide from the local player's terrain probes.
	uint64 FootingFrame = 0;
	double FootingCenterCm = 0.;
	double FootingRiseCmPerSec = 0.;
	// What somebody in no hurry goes on the steps before them or under them (SpaceBodyStairs.h).
	uint64 FlightFrame = 0;
	double FlightPaceCm = 0.;
	bool bInAir = false;
	/** Where the eye is looking: radians above (positive) or below level. */
	float AimPitchRad = 0.f;
	ESpaceStance Stance = ESpaceStance::Unarmed;

	/** The head turned from where the clips have it, radians: to the body's right, and up. For people who look at whoever comes near. */
	float HeadYawRad = 0.f;
	float HeadPitchRad = 0.f;

	/** Set while the character sits astride a vehicle (speeder bike); retired for Smart-Object slots. */
	FSpaceRidePose Ride;
	/** How their weight left them lying, bone by bone in the mesh's own order, and the hips in the world: the clips take it up from there. */
	TArray<FTransform> LooseLocal;
	FTransform LooseHips;
	uint32 LooseSerial = 0;

	/** Phase B Seam A runtime bridge (populated by SpaceNpcLife / SpaceCharacter / showcases). */
	FSpaceNpcAnimBridgeState Bridge;
	// Resident-only clocks. The game thread resolves conversation, facing
	// and clearance before copying the resulting pose to its worker.
	SpaceAttention::FAddress Address;
	SpaceAttention::FStance WeightShift;
	SpaceAttention::FFixation Fixation;
	SpaceAttention::FRounding Corner;
	SpaceAttention::FPassing Passer;
	FVector PasserTarget=FVector::ZeroVector;
	bool bLocalAttention = false;

	/** Opt-in flag reserving legacy StraightenSpine strictly for sealed hard-suit EVA meshes. */
	bool bSealedHardSuitOptIn = false;

	// --- UHT-Safe BlueprintReadOnly Properties (Synced in NativeUpdateAnimation for ABP_SpaceMetaHuman_Body) ---
	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	bool bBpMetaHumanActive = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	FVector BpPlanetUpWorld = FVector::UpVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	float BpGroundSpeedCmPerSec = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	float BpGroundDirectionDeg = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	FName BpOverlayName = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	bool bBpInSmartObjectSlot = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	FName BpActiveSlotKind = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	FVector BpSeatHipTargetWorldCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	bool bBpHasSeatHipTarget = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	FVector BpLeftHandIKWorldCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	FVector BpRightHandIKWorldCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	float BpHandIKAlpha = 0.f;

	// --- Calibrated Two-Hand Left-Hand IK & Seated Pelvis Surface Alignment (Consumed by ABP_SpaceMetaHuman_Body) ---
	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|IK")
	FVector LeftHandIKTargetWorld = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|IK")
	FRotator LeftHandIKRotationWorld = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|IK")
	float LeftHandIKAlpha = 0.f;

	/** Gap between the support wrist and the weapon's forward grip in the last
	 * evaluated pose, cm. Negative when no two-handed weapon is being held. */
	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|IK")
	float SupportGripErrorCm = -1.f;

	/** Where the weapon in hand should point, in the world. Zero leaves it to the clip. The player's own look is read directly. */
	FVector AimDirectionWorld = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|IK")
	float SeatPelvisOffsetZ = 0.f;

	/** A ship clock samples a short section of either bench take. The
	 * powered spindle and hands stay aligned under variable frame times. */
	struct FChairAnimation
	{
		float Seconds = 0.f;
		float Weight = 0.f;
		float Sitting = 1.f;
		float Grasp[2] = {1.f, 1.f};
		float Armrest[2] = {};
		bool bTransfer = false;
		bool bRising = false;
		bool bPassenger = false;
	};
	FChairAnimation PilotChair;
	/** Somebody of the crew in a seat for a long watch: where their eyes are and how they sit. */
	SpaceSeatedLife::FLife SeatedLife;
	double SeatedLifeAt = -1.;
	/** A stationary plaza bench owns its approach and departure until the
	 * final step. The pose clock and seat contact arrive as one snapshot. */
	SpaceBench::FSample Bench;
	/** Behind something solid in a fight, and out from it to shoot. */
	SpaceCoverBody::FPose Cover;
	uint64 PutFrame = 0; // (a test scene has set them down elsewhere: no leap, and nothing to ease)
	/** What the fight is doing to them: hits, the kick of the weapon, wounds, what the free hand is about. */
	SpaceFightBody::FPose Fight;
	/** The two rails share one rigid frame. The proxy converts the frame
	 * to body space before the evaluated stride and floor contacts. */
	struct FKitAnimation
	{
		FTransform CaseFrame;
		bool RelativeToPlayer = false;
		float Reach = 0.f;
		float Grip = 0.f;
		float Bend = 0.f;
		bool Active = false;
	};
	FKitAnimation FieldKit;
	struct FPanelAnimation
	{
		FTransform Glass = FTransform::Identity;
		SpacePanelTouch::FSample Touch;
	};
	FPanelAnimation Panel;
	/** Aboard a ship: how they are keeping their feet, just now. */
	SpaceSeaLegs::FPose Sea;
	/** A tablet in the left hand: up to be read or carried at their side, and whether their eyes are off it.
	 * While it is up, the taps in Panel fall on its glass and Panel.Glass is not used. */
	struct FTabletAnimation { bool bHeld = false, bReading = false, bAway = false; };
	FTabletAnimation Tablet;
	bool HasPilotChairClips() const { return PilotSitClip && PilotRiseClip && BenchSitIdleClip; }
	bool HasPlazaTurns() const { return BenchLeftClip && BenchRightClip; }

	/** Exact Body-Component-Space seated pelvis Z target (cm = seat_surface_z + 8.5 cm sit-bone thickness). */
	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|IK")
	bool bHasTargetSeatedPelvisZ = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|IK")
	float TargetSeatedPelvisZCm = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|IK")
	float TargetSeatSurfaceZCm = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	FVector BpLookAtWorldCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	bool bBpHasLookAtTarget = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	FName BpMoodName = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	FName BpGestureName = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	bool bBpIsSpeaking = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	bool bBpEnableFootLock = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	float BpLeftFootOffsetCm = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	float BpRightFootOffsetCm = 0.f;

	/** Planet-up character-local tangent trajectory samples for PoseSearch Motion Matching. */
	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	TArray<FVector2D> BpTrajectoryPositionsCm;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|PhaseB")
	TArray<float> BpTrajectoryYawRad;

	// --- Phase B VS2 UHT-Safe Combat, Cover & Weapon Stance Mirrors (Strictly int32/float/bool/FVector/FName) ---
	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	FVector BpCoverNormalTangentWorld = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	FVector BpCoverPeekWorldCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	int32 BpCoverPeekMode = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	bool bBpWeaponPistol = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpAimOffsetYawDeg = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpAimOffsetPitchDeg = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpWeaponForegripIKAlpha = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpSpine02BlendWeight = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpClavicleBlendWeight = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpRightHandIKWeight = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpLeftHandIKWeight = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpRecoilKickbackCm = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpRecoilPitchDeg = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpCoverCapsuleHalfHeightCm = 88.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpCoverPeekBlendAlpha = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	FVector BpCoverPeekOffsetLocalCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	int32 BpRecoilPulseCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	int32 BpMeleeActionCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	float BpMeleeStrikeAlpha = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	FName BpActiveCombatMontageSlot = NAME_None;

	// --- Phase B Native UE 5.8 PoseSearch Motion Matching Runtime Telemetry ---
	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|MotionMatching")
	bool bBpMotionMatchingActive = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|MotionMatching")
	FName BpMotionMatchedDatabaseName = NAME_None;

	/** How far the barrel is off its mark because the body could not follow it (degrees; SpaceBodyHold.h). For the game's thread: nobody fires with more than about 3. */
	float BarrelOffDeg = 0.f;
	/** Going down or up, how far of the way the hips are shown to have come: 0 just setting off, 1 there (SpaceBodySink.h; always 1 without -CalmSquat). As of the last picture. */
	float HipsThere = 1.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|MotionMatching")
	FName BpMotionMatchedClipName = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|MotionMatching")
	float BpMotionMatchPoseCost = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|MotionMatching")
	int32 BpMotionMatchSearchCount = 0;

	// --- AAA Upper-Body Bone-Masked Overlay Triggers & Telemetry ---
	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	bool bPlayingReload = false;

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	float ReloadNormalizedTime = 0.f;

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	bool bPlayingEquip = false;

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	float EquipNormalizedTime = 0.f;

	/** Putting one weapon away and drawing the other: seconds since it began, or less than none. The arms alone, whatever the rest is at. */
	float SwapFor = -1.f;
	bool bSwapToSide = false;
	/** Throwing with all of the body, by the clip. */
	bool FightThrows() const { return !bInAir && Fight.bOn && Fight.Haul == 0 && (Fight.Throws == 1 || Fight.Throws == 2) && GFrameCounter <= Fight.LiveFrame+2; }
	const UAnimSequence* SwapClip(const bool bPistol) const { return Clips[bPistol ? 1 : 2].Equip; }

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	bool bPlayingUnequip = false;

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	float UnequipNormalizedTime = 0.f;

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	int32 HitReactPulseId = 0;

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	FVector HitReactDirLocal = FVector(1.0, 0.0, 0.0);

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	int32 HitReactSeverity = 0;

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	float HitReactWeightScale = 1.0f;

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|UpperBody")
	bool bConversingGesture = false;

	/** True when driving the live player character (suppresses autonomous NPC idle-break look-around & casual pilot fidgets). */
	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|Player")
	bool bIsPlayerControlled = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|UpperBody")
	FName BpUpperBodyOverlayClipName = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|UpperBody")
	float BpUpperBodyOverlayWeight = 0.f;

	// --- Verified Lyra Directional Death Playback (MH_MM_Death_* / MM_Death_*) ---
	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|Combat")
	bool bIsDead = false;

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|Combat")
	float DeathElapsedSec = 0.f;

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|Combat")
	FVector DeathDirLocal = FVector(1.0, 0.0, 0.0);

	UPROPERTY(BlueprintReadWrite, Category = "SpaceAnim|Combat")
	int32 DeathSeed = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Combat")
	FName BpDeathClipName = NAME_None;

	// --- Division Tactical Cover Snapshot Mirrors (Consumed by ABP_SpaceMetaHuman_Body / Control Rig) ---
	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|DivisionCover")
	bool bBpDivisionCoverActive = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|DivisionCover")
	ESpaceCoverState BpDivisionCoverState = ESpaceCoverState::Exposed;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|DivisionCover")
	ESpaceCoverFacing BpDivisionCoverFacingShoulder = ESpaceCoverFacing::RightShoulder;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|DivisionCover")
	float BpDivisionCoverPeekAlpha = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|DivisionCover")
	float BpDivisionCoverCrouchAlpha = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|DivisionCover")
	float BpDivisionCoverBlindFireAlpha = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|DivisionCover")
	bool bBpDivisionBackFlushToWall = false;

	// --- GASP Obstacle Traversal Snapshot Mirrors (Vault / Hurdle / Mantle + Hand-Plant IK) ---
	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Traversal")
	bool bBpTraversalActive = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Traversal")
	ESpaceTraversalAction BpTraversalAction = ESpaceTraversalAction::None;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Traversal")
	FString BpTraversalClipPath;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Traversal")
	float BpTraversalNormalizedTime = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Traversal")
	float BpTraversalWarpAlpha = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Traversal")
	FVector BpTraversalHandPlantWorldCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Traversal")
	FVector BpTraversalLeftHandPlantWorldCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Traversal")
	FVector BpTraversalRightHandPlantWorldCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|Traversal")
	float BpTraversalHandPlantIKAlpha = 0.f;

	// --- Ship Cockpit / Turret / Engineering / Bunk / Ladder / EVA Ergonomic IK Mirrors ---
	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	bool bBpShipErgonomicActive = false;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	ESpaceShipStationAnimMode BpShipStationMode = ESpaceShipStationAnimMode::None;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	FVector BpShipRightHandTargetCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	FRotator BpShipRightHandRot = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	float BpShipRightHandWeight = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	FVector BpShipLeftHandTargetCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	FRotator BpShipLeftHandRot = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	float BpShipLeftHandWeight = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	FVector BpShipLeftFootTargetCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	FRotator BpShipLeftFootRot = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	float BpShipLeftFootWeight = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	FVector BpShipRightFootTargetCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	FRotator BpShipRightFootRot = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	float BpShipRightFootWeight = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	FVector BpShipHeadLookTargetCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	float BpShipSpineBreathPitchDeg = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	float BpShipSpineCounterLeanRollDeg = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	ESpaceErgonomicFingerGripPreset BpShipLeftHandGripPreset = ESpaceErgonomicFingerGripPreset::Neutral;

	UPROPERTY(BlueprintReadOnly, Category = "SpaceAnim|ShipErgonomic")
	ESpaceErgonomicFingerGripPreset BpShipRightHandGripPreset = ESpaceErgonomicFingerGripPreset::Neutral;

	/** Explicitly supplies a calibrated world-space left-hand IK target for this frame (preserved over Bridge fallback). */
	void SetExplicitLeftHandIKTarget(const FVector& InTargetWorld, const FRotator& InRotWorld, float InAlpha);

	/** Applies a live Division tactical cover snapshot (zero perturbation when CoverState == Exposed). */
	void SetDivisionCoverSnapshot(const FSpaceCoverAnimSnapshot& Snapshot);

	/** Applies a live GASP obstacle traversal snapshot (Vault / Hurdle / Mantle) for clip playback & ledge hand-plant IK. */
	void SetTraversalSnapshot(const FSpaceTraversalAnimSnapshot& Snapshot);

	/** Applies a live ship station / HOTAS / MFD / turret / bunk / ladder / EVA ergonomic IK pose target. */
	void SetShipErgonomicPose(const FSpaceShipErgonomicPoseTarget& PoseTarget);

	// --- Canonical Phase B VS2 Posture, Cover & Recoil Constants (combat_cover_and_weapon_stances.json) ---
	static constexpr float LowCoverCapsuleHalfHeightCm = 62.0f;
	static constexpr float HighCoverCapsuleHalfHeightCm = 88.0f;
	static constexpr float RifleRecoilKickbackCm = 2.4f;
	static constexpr float RifleRecoilPitchDeg = 3.2f;
	static constexpr float RifleRecoilRecoverySec = 0.16f;
	static constexpr float LowCoverPopUpOffsetM = 0.32f;
	static constexpr float CoverSideLeanOffsetM = 0.42f;
	static constexpr float AimOffsetYawLimitDeg = 90.0f;
	static constexpr float AimOffsetPitchMinDeg = -65.0f;
	static constexpr float AimOffsetPitchMaxDeg = 70.0f;

	/** Call when a shot is fired; plays the recoil. */
	void Fire();

	/** Call when the trigger is pulled on an empty magazine; plays dry-fire click. */
	void DryFire();

	virtual void NativeInitializeAnimation() override;
	virtual void NativeUninitializeAnimation() override;
	/** Told to stand in the middle of a sprint: how far the take that fits this stride runs out; 0 where it cannot be shown. */
	double RunOutCm(double Speed);
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;
	virtual void NativePostEvaluateAnimation() override;

	// --- Pure Planet-Up Tangent Math, Retirement Guards & Pipeline Telemetry ---
	static FVector2D ProjectVelocityToPlanetTangent(
		const FVector& WorldVelCm,
		const FVector& ActorForward,
		const FVector& PlanetUpWorld);

	static void BuildLocalTangentTrajectory(
		const FVector2D& CurrentVelLocalCm,
		const FVector2D& DesiredVelLocalCm,
		float FacingYawDeltaRad,
		TArray<FVector2D>& OutSamplePositionsCm,
		TArray<float>& OutSampleYawRad);

	/**
	 * Builds a 7-sample UE 5.8 FTransformTrajectory (-0.4, -0.2, -0.1, 0.0, 0.2, 0.4, 0.6 s)
	 * strictly in character-local tangent space (+X Forward, +Y Right, +Z Planet-Up) for PoseSearch.
	 */
	static FTransformTrajectory BuildTangentTrajectory(
		const FVector2D& DesiredVelLocalCm,
		float FacingYawDeltaRad,
		float CurrentSpeedCm);

	/**
	 * Deterministically maps active locomotion / carry / combat / cover / CQC state to one of our
	 * 11 canonical /Game/Animation/GASP/Databases/PSD_* assets (or empty for fixed Smart-Objects).
	 */
	static FString SelectMotionMatchingDatabasePath(
		const FSpaceNpcAnimBridgeState& Bridge,
		ESpaceStance Stance,
		float SpeedCmPerSec);

	/** Returns all 11 canonical /Game/Animation/GASP/Databases/PSD_* Motion Matching database paths. */
	static TArray<FString> GetAllCanonicalMotionMatchingDatabasePaths();

	static void ComputeClampedLookAtAngles(
		const FVector& ActorLocationCm,
		const FVector& ActorForward,
		const FVector& PlanetUpWorld,
		const FVector& LookAtWorldCm,
		float& OutYawRad,
		float& OutPitchRad);

	// --- Phase B VS2 Pure Combat, Cover, Weapon, Crate & CQC Solvers (Zero World Dependency) ---
	static FVector ProjectCoverNormalToTangentPlane(
		const FVector& CoverNormalWorld,
		const FVector& PlanetUpWorld);

	static FSpaceCombatOverlayEval ComputeCombatOverlayWeights(const FSpaceNpcAnimBridgeState& InBridge);

	static void StepRecoilRecovery(
		float& InOutRecoilTimerSec,
		float DeltaSeconds,
		float& OutKickbackCm,
		float& OutPitchDeg,
		float RecoveryDurationSec = RifleRecoilRecoverySec);

	static void StepMeleeStrikePulse(
		float& InOutStrikeTimerSec,
		float DeltaSeconds,
		float& OutStrikeAlpha,
		float StrikeDurationSec = 0.48f);

	/** Strips leading "MH_" prefix (case-insensitive) from retargeted MetaHuman clip asset names. */
	static FName NormalizeMetaHumanClipAlias(FName InAssetName);

	/**
	 * Resolves the highest-priority available clip name from CandidateNames against AvailableNames.
	 * When bPreferMetaHuman is true, prefers MH_-prefixed MetaHuman retargeted clips before unprefixed fallbacks.
	 */
	static FName ResolvePreferredClipName(
		const TArray<FName>& CandidateNames,
		const TSet<FName>& AvailableNames,
		bool bPreferMetaHuman);

	static bool ShouldApplyStraightenSpine(bool bMetaHumanPipelineActive, bool bSealedHardSuitOptIn = false);
	static bool ShouldApplySitAstride(bool bRideOn, bool bInSmartObjectSlot);

	static int32 GetStraightenSpineMetaHumanCallCount();
	static int32 GetSitAstrideSmartObjectCallCount();
	static int32 GetMotionMatchSearchCallCount();
	static int32 GetMotionMatchHitCallCount();
	static void ResetPipelineTelemetryCounters();

	/** One clip's share of the pose this frame. */
	struct FSample
	{
		const UAnimSequence* Clip = nullptr;
		float Time = 0.f;
		float Weight = 0.f;
		bool bSpeakingGesture = false;
		SpaceSpeech::EHands Hands = SpaceSpeech::EHands::Legacy;
		float GestureLift = 0.f;
		float GestureSweep = 0.f;
		bool bKeepHold = false; // a flinch with a weapon up: the back takes it, the arms stay as they hold the weapon
	};
	/** Mixed into one pose by weight, then the additive ones are laid on top in order. */
	TArray<FSample> BaseSamples;
	TArray<FSample> AdditiveSamples;
	/** Active upper-body bone-masked overlay (Reload, Equip, Melee, HitReact, Conversational Gesture). */
	FSample UpperBodySample;
	/** Active periodic standing idle-break or seated bench-twitch sample (anti-sync variety). */
	FSample IdleBreakSample;

	/** Damped look-at angles (radians, clamped to +/-70 deg) consumed by 4-segment MetaHuman gaze solver. */
	float DampedLookYawRad = 0.f;
	float DampedLookPitchRad = 0.f;

	/** Smoothed low-cover crouch pelvis drop (cm) read by FSpaceAnimProxy::PreUpdate. */
	float GetSmoothedCoverPelvisDropCm() const { return SmoothedCoverPelvisDropCm; }

	/** True when real retargeted Epic GASP/Lyra mocap clips are supplying the active pose base. */
	bool HasSeatedMocapBase() const { return bHasSeatedMocapBase; }
	bool HasCrouchMocapBase() const { return bHasCrouchMocapBase; }
	bool IsBlendingGaits() const
	{
		return (LowBlend > .001f && LowBlend < .999f) || (MoveBlend > .055f && MoveBlend < .945f)
			|| (AirBlend > .03f && AirBlend < .97f);
	}
	/** They stand as somebody captured did: a search for the ordinary way to stand would put that in its place. */
	bool StandsAsCaptured() const { return bStandsAsCaptured; }
	bool bStandsAsCaptured = false;
	bool HasMeleeMocapBase() const { return bHasMeleeMocapBase; }
	bool HasArmedMocapBase() const { return bHasArmedMocapBase; }
	bool HasDeathMocapClip() const { return !DeathClips.IsEmpty(); }
	/** Of the one being played, or last played, in seconds. */
	float DeathClipSec() const { return DeathClipLength; }
	bool IsDeathPoseActive() const { return bIsDead && ActiveDeathClip != nullptr; }

	/** Read-only runtime accessors consumed by FSpaceAnimProxy on Game Thread PreUpdate. */
	const UPoseSearchDatabase* GetActiveMotionMatchingDatabase() const { return ActiveMotionMatchingDatabase.Get(); }
	const FTransformTrajectory& GetMotionMatchingTrajectory() const { return CachedMotionMatchingTrajectory; }
	FVector2D GetDesiredGroundVelLocalCm() const { return CachedDesiredVelLocalCm; }
	FVector GetLeftFootGroundNormalWorld() const { return LeftFootGroundNormalWorld; }
	FVector GetRightFootGroundNormalWorld() const { return RightFootGroundNormalWorld; }
	ESpaceStance GetEffectiveStance() const { return EffectiveStanceCached; }
	float GetInitialPhaseOffsetSec() const { return InitialPhaseOffsetSec; }
	float GetUpperBodyWeaponIKSuppressAlpha() const { return UpperBodyWeaponIKSuppressAlpha; }

	bool IsDivisionCoverSnapshotActive() const { return bDivisionCoverSnapshotActive; }
	const FSpaceCoverAnimSnapshot& GetDivisionCoverSnapshot() const { return DivisionCoverSnapshot; }

	bool IsTraversalSnapshotActive() const { return TraversalSnapshot.bActive; }
	const FSpaceTraversalAnimSnapshot& GetTraversalSnapshot() const { return TraversalSnapshot; }
	const UAnimSequence* GetActiveTraversalClip() const { return ActiveTraversalClip.Get(); }

	/** A whole-body clip for someone settled at a job: at a bench, in a berth, on a seat. It fades in over
	 * whatever stands under it, loops without a seam, and fades out again on ClearWork or when they walk off. */
	void SetWork(const FString& ClipPath, bool bLoop = true, float BlendSec = .38f);
	void ClearWork() { bWorkWanted = false; }
	bool IsAtWork() const { return WorkWeight > .001f; }
	/** Set by whoever moves them: down on one knee at something on the floor, or huddled with their arms over their head. */
	bool bAttending = false; // busy with something in front of them: no looking about, no gestures at nobody
	bool bKneelToJob = false, bHuddled = false;
	/** Given up: on one knee, back straight, both hands behind the head. */
	bool bYielding = false;
	/** How far a clip that plays once has got, from 0 to 1. */
	double WorkProgress() const;

	bool IsShipErgonomicPoseActive() const { return bShipErgonomicPoseActive; }
	const FSpaceShipErgonomicPoseTarget& GetShipErgonomicPose() const { return ShipErgonomicPose; }

	/** Game-Thread telemetry sync invoked by FSpaceAnimProxy::PostUpdate / PreUpdate. */
	void SyncMotionMatchingTelemetryFromProxy(
		bool bInActive,
		FName InDatabaseName,
		FName InClipName,
		float InPoseCost,
		int32 InSearchCount);

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;

private:
	struct FStanceClips
	{
		const UAnimSequence* Idle = nullptr;
		const UAnimSequence* IdleHipfire = nullptr;
		const UAnimSequence* Walk[8] = {};
		const UAnimSequence* Jog[8] = {};
		const UAnimSequence* Sprint[8] = {};
		const UAnimSequence* CrouchIdle = nullptr;
		const UAnimSequence* CrouchWalk[8] = {};
		const UAnimSequence* Fall = nullptr;
		const UAnimSequence* AimUp = nullptr;
		const UAnimSequence* AimLevel = nullptr;
		const UAnimSequence* AimDown = nullptr;
		// Full 9-point 2D AimOffset grids: [Yaw: 0=Left, 1=Center, 2=Right][Pitch: 0=Down, 1=Center, 2=Up]
		const UAnimSequence* AimGrid[3][3] = {};
		const UAnimSequence* CrouchAimGrid[3][3] = {};
		const UAnimSequence* HipfireAimGrid[3][3] = {};
		const UAnimSequence* Fire = nullptr;
		const UAnimSequence* DryFire = nullptr;
		const UAnimSequence* Reload = nullptr;
		const UAnimSequence* Equip = nullptr;
		const UAnimSequence* Unequip = nullptr;
		const UAnimSequence* Melee = nullptr;
	};

	void UpdatePlanetUpFootLockTraces(float DeltaSeconds, const FVector& SafePlanetUp);
	void EnsureMotionMatchingDatabasesLoaded();
	UAnimSequence* ResolveTraversalClip(const FString& AssetPath);

	/** Every clip in the animation library, by name. Held so they stay loaded. */
	UPROPERTY()
	TMap<FName, TObjectPtr<UAnimSequence>> Library;

	/** Lazily loaded GC-rooted cache of all 11 canonical UPoseSearchDatabase assets (zero per-frame disk I/O). */
	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UPoseSearchDatabase>> PoseSearchDatabases;

	/** Currently routed UPoseSearchDatabase for FSpaceAnimProxy native Motion Matching (or null). */
	UPROPERTY(Transient)
	TObjectPtr<UPoseSearchDatabase> ActiveMotionMatchingDatabase = nullptr;

	bool bMotionMatchingDatabasesAttemptedLoad = false;
	FTransformTrajectory CachedMotionMatchingTrajectory;
	FVector2D CachedDesiredVelLocalCm = FVector2D::ZeroVector;

	FStanceClips Clips[3];

	// Retargeted Epic GASP / Lyra civilian social, seated bench, and unarmed CQC mocap clips (GC-rooted in Library).
	const UAnimSequence* BenchSitIdleClip = nullptr;
	const UAnimSequence* PilotSitClip = nullptr;
	const UAnimSequence* PilotRiseClip = nullptr;
	const UAnimSequence* BenchLeftClip = nullptr;
	const UAnimSequence* BenchRightClip = nullptr;
	const UAnimSequence* BenchSitConvoLClip = nullptr;
	const UAnimSequence* BenchSitConvoRClip = nullptr;
	const UAnimSequence* StandingConvoAgreeClip = nullptr;
	const UAnimSequence* StandingConvoDisagreeClip = nullptr;
	const UAnimSequence* StandingConvoExplainClip = nullptr;
	const UAnimSequence* CqcStrikePrimaryClip = nullptr;
	const UAnimSequence* CqcStrikeSecondaryClip = nullptr;

	// Retargeted HitReact, Standing/Armed Idle-Break, and Seated Bench Twitch clips (GC-rooted in Library).
	// Directional HitReact buckets: [Quadrant: 0=Front, 1=Back, 2=Left, 3=Right][Severity: 0=Light, 1=Med, 2=Heavy].
	TArray<const UAnimSequence*> DirectionalHitReacts[4][3];
	TArray<const UAnimSequence*> HitReactClips;
	// Verified Lyra directional Death buckets: [Quadrant: 0=Front, 1=Back, 2=Left, 3=Right] (GC-rooted in Library).
	TArray<const UAnimSequence*> DirectionalDeathClips[4];
	TArray<const UAnimSequence*> DeathClips;
	const UAnimSequence* ActiveDeathClip = nullptr;
	float DeathClipLength = 1.5f;
	bool bWasDeadLastFrame = false;
	TArray<const UAnimSequence*> StandingIdleBreakClips;
	const UAnimSequence* PistolIdleBreakClip = nullptr;
	const UAnimSequence* RifleIdleBreakClip = nullptr;
	TArray<const UAnimSequence*> BenchSitTwitchClips;

	float IdleTime = 0.f;
	float OverlayClipTime = 0.f;
	float InitialPhaseOffsetSec = 0.f;
	double StrideStep = 0.;     // shared physical gait phase in strides
	float LowBlend = 0.f;      // stand to low locomotion transition
	float FallTime = 0.f;
	float AirBlend = 0.f;      // 0 on the ground .. 1 falling
	float MoveBlend = 0.f;     // 0 standing .. 1 moving
	SpaceBody::FStepPace StepPace; // how long a step is at their pace
	float StepTakes = 0.f;     // how far a captured start, turn or stop had them last
	float FireTime = -1.f;     // seconds since the last shot; negative when none is playing
	float DryFireTime = -1.f;  // seconds since the last empty-chamber click; negative when none is playing
	float Direction = 0.f;     // radians, 0 forward, positive to the right; held while standing

	/** Takes the magazine out of the held weapon for a change and puts it in the support hand. */
	void ShowMagazine(float DeltaSeconds);
	TWeakObjectPtr<UStaticMeshComponent> MagazineGun;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Magazine;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> MagazineWhole;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> MagazineOpen;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> MagazineMesh;
	FVector MagazineSpeed = FVector::ZeroVector;
	bool bMagazinePistol = false;
	bool bMagazineDropped = false;

	// Flags set in NativeUpdateAnimation so FSpaceAnimProxy skips redundant procedural double-bends over real mocap.
	bool bHasSeatedMocapBase = false;
	bool bHasCrouchMocapBase = false;
	bool bHasMeleeMocapBase = false;
	bool bHasArmedMocapBase = false;

	// Phase B VS2 combat pulse & cover transition runtime state.
	uint32 LastProcessedRecoilPulseId = 0u;
	uint32 LastProcessedMeleeActionId = 0u;
	float RecoilRecoveryTimerSec = 0.f;
	float MeleeStrikeTimerSec = 0.f;
	float SmoothedCoverPeekAlpha = 0.f;
	FVector SmoothedCoverPeekOffsetLocalCm = FVector::ZeroVector;
	float SmoothedCoverPelvisDropCm = 0.f;
	FSpaceCombatOverlayEval CachedCombatEval;

	// AAA Upper-Body overlay, anti-sync idle breaks, ground normals, and explicit-vs-bridge Left-Hand IK state.
	int32 LastProcessedHitReactPulseId = 0;
	const UAnimSequence* ActiveHitReactClip = nullptr;
	float HitReactElapsedSec = 0.f;
	float UpperBodyGestureBlend = 0.f;
	SpaceBody::FTalkHands PassingHands; // a word in passing (-PriorPassingTalk)
	SpaceBody::FTalkMoves TalkMoves; // captured gestures of whoever speaks (SpaceBodyTalkPlay.h)
	SpaceBody::FNodding TalkNods; // and the nods of whoever listens
	float TalkYawWas = 0.f;
	uint8 TalkRole = 0; // 1: speaks, 2: listens
	float UpperBodyWeaponIKSuppressAlpha = 0.f;

	float NextIdleBreakCooldownSec = 8.f;
	const UAnimSequence* ActiveIdleBreakClip = nullptr;
	float IdleBreakElapsedSec = 0.f;
	bool bNewBody = true; // nothing has been shown yet: they are met in the middle of whatever they do, and do not begin with it
	const UAnimSequence* ActWalk = nullptr; // the walk of a captured act (SpaceDailyCapture keeps the clips)
	const UAnimSequence* OwnStand = nullptr; // how they stand when they have nothing to do, as they walk (SpaceWalks keeps the clips)
	int32 OwnStandKind = INDEX_NONE;
	float OwnStandBlend = 0.f;
	int32 OwnWait = INDEX_NONE; // that stand is one of the captured waits (SpaceBodyWaits.h), and where they are in it
	float OwnWaitAt = 0.f;
	float OwnWaitFor = 0.f; // for how long they have been at it
	float WaitUnder = 0.f; // 0..1, the wait goes on under something their hands do (SpaceWaits::Under)
	float WaitRan = 0.f, WaitLacks = 0.f; // -WaitTrace: for how long it has been on
	bool bWaitDrawn = false; // for this stop
	bool bWaitOver = false; // enough of this one: out of it, and into another
	float IdleBreakYield = 0.f; // 0..1, on the way out because the hands are wanted
	const UAnimSequence* SeatedNow = nullptr; // the clip a sitter is in, and the one they were in before it
	const UAnimSequence* SeatedBefore = nullptr;
	float SeatedSwap = 1.f; // 0..1, from the one into the other
	int32 IdleBreakCursor = 0;
	bool bIdleBreakWasSeated = false;

	FVector LeftFootGroundNormalWorld = FVector::UpVector;
	FVector RightFootGroundNormalWorld = FVector::UpVector;

	bool bExplicitLeftHandIKSetThisFrame = false;
	bool bLastFrameUsedBridgeLeftHandIK = false;
	FVector LastBridgeSyncedLeftHandTargetWorld = FVector::ZeroVector;
	float LastBridgeSyncedLeftHandAlpha = 0.f;
	ESpaceStance EffectiveStanceCached = ESpaceStance::Unarmed;

	// Division tactical cover, GASP obstacle traversal, and Ship ergonomic IK snapshot runtime state.
	bool bDivisionCoverSnapshotActive = false;
	FSpaceCoverAnimSnapshot DivisionCoverSnapshot;

	FSpaceTraversalAnimSnapshot TraversalSnapshot;
	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UAnimSequence>> TraversalClipCache;
	TSet<FName> AttemptedTraversalClipPaths;
	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> ActiveTraversalClip = nullptr;
	FString CachedTraversalClipPath;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> WorkClip = nullptr;
	FString WorkPath;
	double WorkSeconds = 0.;
	float WorkWeight = 0.f;
	bool bWorkWanted = false;
	bool bWorkLoops = true;
	float WorkBlendSec = .38f;

	bool bShipErgonomicPoseActive = false;
	FSpaceShipErgonomicPoseTarget ShipErgonomicPose;

public:
	/** What their hands are at of an ordinary day (SpaceDailyPose.h). Null for whoever that does not concern. */
	TSharedPtr<struct FSpaceDailyPose> Daily;
	/** How long since their hands were last busy with an act, seconds. */
	float DailyQuiet = 60.f;
};
