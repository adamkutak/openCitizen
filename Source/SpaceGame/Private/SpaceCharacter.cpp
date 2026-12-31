#include "SpaceCharacter.h"
#include "SpaceFootHud.h"
#include "SpaceHeadView.h"
#include "SpaceBenchWorld.h"
#include "SpaceRampHelp.h"
#include "SpaceStreetcar.h"
#include "SpaceShuttle.h"
#include "SpaceRainHouse.h"
#include "SpaceArcades.h"
#include "SpaceStreetLife.h"
#include "SpaceCourierTransfer.h"

#include "SpaceOptions.h"
#include "SpaceGunCounter.h"
#include "SpaceGameMode.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "AnimationRuntime.h"
#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PlanetActor.h"
#include "PlanetUnreal.h"
#include "SpaceAnimInstance.h"
#include "SpacePlayerStride.h"
#include "SpacePlayerCrouch.h"
#include "SpaceDiegeticScreen.h"
#include "SpaceInteract.h"
#include "SpaceMetaHuman.h"
#include "SpaceNpcSchedule.h"
#include "SpaceProps.h"
#include "SpaceShip.h"
#include "SpaceSite.h"

namespace
{
	constexpr double MouseRadPerCount = 0.0022;
	constexpr double WalkCmPerS = 320.0;
	constexpr double RunCmPerS = 650.0;
	constexpr double ShotReachCm = 60000.0;
	constexpr double UseReachCm = 300.0;
	static_assert(UseReachCm == SpaceTalkFocus::ReachCm);
	constexpr double FlashHoldSeconds = 0.05;
	constexpr int32 MarkCount = 24;
	const FVector EyeCm(10.5, 0.0, 80.0); // from the middle of the body: 1.68 m above the feet, behind the visor

	/** One thing that can be in hand. The guns are modelled with +X to the muzzle and the origin at the grip. */
	struct FItemSpec
	{
		const TCHAR* Mesh;
		ESpaceStance Stance;
		double ShotSeconds;   // least time between shots
		bool bAutomatic;      // keeps firing while the trigger is held
		double ImpulseCm;     // push given to what a shot strikes
		FVector MuzzleCm;     // in the gun's own space
		double KickRad;       // how far a shot tips the aim up
		float FlashLumens;
	};
	const FItemSpec Items[3] = {
		{nullptr, ESpaceStance::Unarmed, 0.0, false, 0.0, FVector::ZeroVector, 0.0, 0.f},
		{TEXT("/Game/Weapons/Space/SM_pistol.SM_pistol"), ESpaceStance::Pistol, 0.15, false, 1400.0, FVector(17.5, 0.0, 8.7), 0.011, 35000.f},
		{TEXT("/Game/Weapons/Space/SM_rifle.SM_rifle"), ESpaceStance::Rifle, 0.105, true, 2500.0, FVector(51.0, 0.0, 10.7), 0.004, 60000.f},
	};

	/**
	 * Where each gun sits: in the right hand (relative to the skeleton's grip socket) and put
	 * away (relative to a bone of the suit). Centimetres and degrees. Each can be overridden
	 * from the command line while fitting a new model, as -HandRifle=x,y,z,pitch,yaw,roll.
	 */
	FTransform Fit(const TCHAR* Name, const FVector& At, const FRotator& Turn)
	{
		FString Text;
		TArray<FString> Parts;
		if (FParse::Value(FCommandLine::Get(), *FString::Printf(TEXT("-%s="), Name), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 6)
		{
			return FTransform(FRotator(FCString::Atod(*Parts[3]), FCString::Atod(*Parts[4]), FCString::Atod(*Parts[5])),
				FVector(FCString::Atod(*Parts[0]), FCString::Atod(*Parts[1]), FCString::Atod(*Parts[2])));
		}
		return FTransform(Turn, At);
	}
	const FName BackBone(TEXT("spine_05"));
	const FName HipBone(TEXT("thigh_r"));

	constexpr float PlayerSmartPreviewRadiusM = 2.2f;
	constexpr float PlayerSmartClaimRadiusM = 2.4f;
	constexpr float PlayerCoverClaimRadiusM = 3.2f;
	constexpr double PlayerCoverMaxDetachDistCm = 175.0;
	constexpr float StandingCapsuleHalfHeightCm = USpaceAnimInstance::HighCoverCapsuleHalfHeightCm;
	constexpr float LowCoverCapsuleHalfHeightCm = USpaceAnimInstance::LowCoverCapsuleHalfHeightCm;
	constexpr double PlayerSmartExitMoveThreshold = 0.35;
	constexpr uint32 CivilianSmartInteractMask = ESpaceSmartSlotKind::All & ~ESpaceSmartSlotKind::CoverAny;

	FName SmartSlotKindNameFromMask(const uint32 Mask)
	{
		if ((Mask & ESpaceSmartSlotKind::SitDinerBooth) != 0u)        { return FName(TEXT("sit_diner_booth")); }
		if ((Mask & ESpaceSmartSlotKind::SitBarStoolHigh) != 0u)      { return FName(TEXT("sit_bar_stool_high")); }
		if ((Mask & ESpaceSmartSlotKind::SitPlazaBench) != 0u)        { return FName(TEXT("sit_plaza_bench")); }
		if ((Mask & ESpaceSmartSlotKind::SitFloorCushion) != 0u)      { return FName(TEXT("sit_floor_cushion")); }
		if ((Mask & ESpaceSmartSlotKind::SitLoungeLow) != 0u)         { return FName(TEXT("sit_lounge_low")); }
		if ((Mask & ESpaceSmartSlotKind::SitOfficeChair) != 0u)       { return FName(TEXT("sit_office_chair")); }
		if ((Mask & ESpaceSmartSlotKind::SitTransitBench) != 0u)      { return FName(TEXT("sit_transit_bench")); }
		if ((Mask & ESpaceSmartSlotKind::LieBunkSleep) != 0u)         { return FName(TEXT("lie_bunk_sleep")); }
		if ((Mask & ESpaceSmartSlotKind::StandVendorCounter) != 0u)   { return FName(TEXT("stand_vendor_counter")); }
		if ((Mask & ESpaceSmartSlotKind::StandKioskBrowse) != 0u)     { return FName(TEXT("stand_kiosk_browse")); }
		if ((Mask & ESpaceSmartSlotKind::StandConsoleOperate) != 0u)  { return FName(TEXT("stand_console_operate")); }
		if ((Mask & ESpaceSmartSlotKind::StandWorkbenchRepair) != 0u) { return FName(TEXT("stand_workbench_repair")); }
		if ((Mask & ESpaceSmartSlotKind::StandButtonPress) != 0u)     { return FName(TEXT("stand_button_press")); }
		if ((Mask & ESpaceSmartSlotKind::StandCratePickupDrop) != 0u) { return FName(TEXT("stand_crate_pickup_drop")); }
		if ((Mask & ESpaceSmartSlotKind::StandElevatorRide) != 0u)    { return FName(TEXT("stand_elevator_ride")); }
		if ((Mask & ESpaceSmartSlotKind::SitPilotHelm) != 0u)         { return FName(TEXT("sit_pilot_helm")); }
		if ((Mask & ESpaceSmartSlotKind::SitEngineeringChair) != 0u)  { return FName(TEXT("sit_engineering_chair")); }
		if ((Mask & ESpaceSmartSlotKind::CombatCoverLow) != 0u)       { return FName(TEXT("combat_cover_low")); }
		if ((Mask & ESpaceSmartSlotKind::CombatCoverHigh) != 0u)      { return FName(TEXT("combat_cover_high")); }
		if ((Mask & ESpaceSmartSlotKind::SitTurretGunner) != 0u)      { return FName(TEXT("sit_turret_gunner")); }
		return NAME_None;
	}

	FString FormatPlayerSmartObjectPrompt(const FSpaceSmartObjectClaim& SlotInfo)
	{
		const uint32 Mask = SlotInfo.SlotKindMask;
		if ((Mask & ESpaceSmartSlotKind::SitDinerBooth) != 0u)        { return TEXT("Sit at Diner Booth"); }
		if ((Mask & ESpaceSmartSlotKind::SitBarStoolHigh) != 0u)      { return TEXT("Sit at Bar Stool"); }
		if ((Mask & ESpaceSmartSlotKind::SitPlazaBench) != 0u)        { return TEXT("Sit on Bench"); }
		if ((Mask & ESpaceSmartSlotKind::SitFloorCushion) != 0u)      { return TEXT("Sit on Floor Cushion"); }
		if ((Mask & ESpaceSmartSlotKind::SitLoungeLow) != 0u)         { return TEXT("Sit in Lounge"); }
		if ((Mask & ESpaceSmartSlotKind::SitOfficeChair) != 0u)       { return TEXT("Sit in Chair"); }
		if ((Mask & ESpaceSmartSlotKind::SitTransitBench) != 0u)      { return TEXT("Sit on Transit Bench"); }
		if ((Mask & ESpaceSmartSlotKind::LieBunkSleep) != 0u)         { return TEXT("Rest in Bunk"); }
		if ((Mask & ESpaceSmartSlotKind::StandWorkbenchRepair) != 0u) { return TEXT("Use Workbench"); }
		if ((Mask & ESpaceSmartSlotKind::StandConsoleOperate) != 0u)  { return TEXT("Operate Console"); }
		if ((Mask & ESpaceSmartSlotKind::StandKioskBrowse) != 0u)     { return TEXT("Browse Kiosk"); }
		if ((Mask & ESpaceSmartSlotKind::StandVendorCounter) != 0u)   { return TEXT("Step Up to Counter"); }
		if ((Mask & ESpaceSmartSlotKind::StandButtonPress) != 0u)     { return TEXT("Press Intercom"); }
		if ((Mask & ESpaceSmartSlotKind::StandCratePickupDrop) != 0u) { return TEXT("Handle Cargo Crate"); }
		if ((Mask & ESpaceSmartSlotKind::SitPilotHelm) != 0u)         { return TEXT("Sit at Helm"); }
		if ((Mask & ESpaceSmartSlotKind::SitEngineeringChair) != 0u)  { return TEXT("Sit at Engineering"); }
		return TEXT("Interact");
	}
}

ASpaceCharacter::ASpaceCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	GetCapsuleComponent()->InitCapsuleSize(34.f, 88.f);

	UCharacterMovementComponent* Movement = GetCharacterMovement();
	Movement->MaxWalkSpeed = WalkCmPerS;
	Movement->JumpZVelocity = 430.f;
	Movement->AirControl = 0.3f;
	Movement->BrakingDecelerationWalking = 1400.f;
	Movement->MaxStepHeight = 45.f;
	Movement->SetWalkableFloorAngle(60.f);
	Movement->bOrientRotationToMovement = false;
	// MovementComponent normally adds the inverse dependency when it registers.
	// Input is produced here, then integrated, then read by CalcCamera.
	Movement->bTickBeforeOwner = false;
	Movement->AddTickPrerequisiteActor(this);

	Eye = CreateDefaultSubobject<UCameraComponent>(TEXT("Eye"));
	// (Shots are traced along the line of sight: the body must be in their way.)
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Eye->SetupAttachment(GetCapsuleComponent());
	Eye->SetUsingAbsoluteLocation(true);
	Eye->SetUsingAbsoluteRotation(true);
	Eye->SetRelativeLocation(EyeCm);
	Eye->bUsePawnControlRotation = false;
	Eye->SetFieldOfView(75.f);
	Eye->SetConstraintAspectRatio(false);

	MuzzleFlash = CreateDefaultSubobject<UPointLightComponent>(TEXT("MuzzleFlash"));
	MuzzleFlash->SetupAttachment(GetCapsuleComponent());
	MuzzleFlash->SetIntensityUnits(ELightUnits::Lumens);
	MuzzleFlash->SetIntensity(0.f);
	MuzzleFlash->SetLightColor(FLinearColor(1.f, 0.75f, 0.4f));
	MuzzleFlash->SetAttenuationRadius(900.f);
	MuzzleFlash->SetCastShadows(false);
}

float ASpaceCharacter::StepViewBlendAlpha(
	const float CurrentAlpha,
	const bool bTargetThirdPerson,
	const float DeltaSeconds,
	const float BlendDurationSec)
{
	const float SafeDuration = FMath::Max(BlendDurationSec, 0.01f);
	const float SafeDt = FMath::Clamp(DeltaSeconds, 0.0f, 0.05f);
	const float Step = SafeDt / SafeDuration;
	if (bTargetThirdPerson)
	{
		return FMath::Min(CurrentAlpha + Step, 1.0f);
	}
	return FMath::Max(CurrentAlpha - Step, 0.0f);
}

double ASpaceCharacter::ComputeContextBoomDistanceCm(
	const bool bAiming,
	const bool bIndoorOrAboard,
	const bool bOrbitActive,
	const double FallbackBoomCm)
{
	if (bOrbitActive)
	{
		return FallbackBoomCm > 0.0 ? FallbackBoomCm : ThirdPersonBoomFallbackCm;
	}
	if (bAiming)
	{
		return ThirdPersonBoomAdsCm;
	}
	if (bIndoorOrAboard)
	{
		return ThirdPersonBoomIndoorCm;
	}
	return ThirdPersonBoomExplorationCm;
}

double ASpaceCharacter::StepDampedBoomLengthCm(
	const double InCurrentBoomCm,
	const double TargetBoomCm,
	const double HitBoomCm,
	const bool bHitObstacle,
	const float DeltaSeconds)
{
	const double SafeDt = FMath::Clamp(static_cast<double>(DeltaSeconds), 0.0, 0.05);
	const double ClampedTarget = FMath::Max(TargetBoomCm, 40.0);
	if (bHitObstacle)
	{
		const double SafeHit = FMath::Clamp(HitBoomCm, 34.0, ClampedTarget);
		if (SafeHit < InCurrentBoomCm)
		{
			// Smooth fast damped retract (prevents violent 1-frame snap-in jumps on transient geometry).
			return FMath::FInterpTo(InCurrentBoomCm, SafeHit, SafeDt, 22.0);
		}
		return FMath::FInterpTo(InCurrentBoomCm, SafeHit, SafeDt, 8.0);
	}
	return FMath::FInterpTo(InCurrentBoomCm, ClampedTarget, SafeDt, 6.5);
}

float ASpaceCharacter::ComputeTargetFovDeg(const float BaseFovDeg, const bool bAiming, const bool bSprinting)
{
	const float Delta = bAiming ? AdsFovDeltaDeg : (bSprinting ? SprintFovDeltaDeg : 0.0f);
	return FMath::Clamp(BaseFovDeg + Delta, 45.0f, 115.0f);
}

void ASpaceCharacter::ClampSeatedFreelook(double& InOutYawRad, double& InOutPitchRad)
{
	const double MaxYawRad = FMath::DegreesToRadians(static_cast<double>(SeatedFreelookMaxYawDeg));
	const double MinPitchRad = FMath::DegreesToRadians(static_cast<double>(SeatedFreelookMinPitchDeg));
	const double MaxPitchRad = FMath::DegreesToRadians(static_cast<double>(SeatedFreelookMaxPitchDeg));
	InOutYawRad = FMath::Clamp(InOutYawRad, -MaxYawRad, MaxYawRad);
	InOutPitchRad = FMath::Clamp(InOutPitchRad, MinPitchRad, MaxPitchRad);
}

FVector ASpaceCharacter::ComputeCarriedCrateLocationCm(
	const FVector& HeadCm,
	const FVector& FacingCm,
	const FVector& UpCm)
{
	const FVector SafeUp = UpCm.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	const FVector LevelFacing = (FacingCm - SafeUp * FVector::DotProduct(FacingCm, SafeUp))
		.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
	return HeadCm + LevelFacing * CarriedCrateForwardCm - SafeUp * CarriedCrateDownFromHeadCm;
}

void ASpaceCharacter::ApplyFirstPersonNeckVisibility(const bool bFirstPerson)
{
	if (USkeletalMeshComponent* Body = GetMesh())
	{
		static const FName Neck01Bone(TEXT("neck_01"));
		static const FName Neck02Bone(TEXT("neck_02"));
		if (bMetaHumanBody)
		{
			// Never hide bones on the master MetaHuman BodyMesh: FaceComp, ExposedSkinComp, and
			// CustomUniformComp copy BodyMesh->GetComponentSpaceTransforms(), so zero-scaling neck_02
			// on BodyMesh can corrupt child relative transforms. ExposedSkinComp hides neck_01 cleanly
			// inside SpaceMetaHuman::SetFirstPersonHeadHidden().
			if (Body->GetBoneIndex(Neck01Bone) != INDEX_NONE)
			{
				Body->UnHideBoneByName(Neck01Bone);
			}
			if (Body->GetBoneIndex(Neck02Bone) != INDEX_NONE)
			{
				Body->UnHideBoneByName(Neck02Bone);
			}
		}
		else if (Body->GetBoneIndex(Neck02Bone) != INDEX_NONE)
		{
			if (bFirstPerson)
			{
				Body->HideBoneByName(Neck02Bone, PBO_None);
			}
			else
			{
				Body->UnHideBoneByName(Neck02Bone);
			}
		}
	}
}

void ASpaceCharacter::ResetCameraSmoothing()
{
	bEyeSpringInitialized = false;
	bThirdPersonPivotInitialized = false;
	bCamAnchorInitialized = false;
	bThirdPersonAnchorInitialized = false;
	bRoofHysteresisInitialized = false;
	bCachedCameraValid = false;
	SmoothedStepUpOffsetCm = 0.0;
	SmoothedThirdPersonAnchorVelCm = FVector::ZeroVector;
	RoofHysteresisTimerSec = 0.0;
	BoomUnblockHoldSec = 0.0;
	LastCameraUpdateFrame = 0;
}

void ASpaceCharacter::SetFirstPerson(const bool bFirstPerson)
{
	bThirdPerson = !bFirstPerson;
	bLastThirdPerson = bThirdPerson;
	// While it is their view that changes the camera is still on its way: UpdatePlayerCamera changes the head over when it is there.
	static const bool bPriorHead = FParse::Param(FCommandLine::Get(), TEXT("PriorHeadView"));
	const APlayerController* Sees = Cast<APlayerController>(GetController());
	if (!bPriorHead && bCachedCameraValid && !bRiding && !bSeatedInShip && Sees && Sees->GetViewTarget() == this)
	{
		bHeadDue = true;
		return;
	}
	bHeadDue = false;
	if (bMetaHumanBody)
	{
		// Strands nobody can see still cost a full shadow pass on foot. The hidden head keeps casting its own shadow.
		SpaceMetaHuman::SetSeatHair(MetaHumanParts, bFirstPerson, SeatHair);
		SpaceMetaHuman::SetFirstPersonHeadHidden(MetaHumanParts, bFirstPerson);
	}
	ApplyFirstPersonNeckVisibility(bFirstPerson);
}

void ASpaceCharacter::SetPilotHeadHidden(const bool bHidden)
{
	bHeadDue = false;
	if (bMetaHumanBody)
	{
		// Restore the bound pilot hair before any external view of the
		// chair. First-person flight suppresses the groom proxies.
		SpaceMetaHuman::SetSeatHair(MetaHumanParts,bHidden,SeatHair);
		SpaceMetaHuman::SetFirstPersonHeadHidden(MetaHumanParts, bHidden);
	}
	ApplyFirstPersonNeckVisibility(bHidden);
}

void ASpaceCharacter::SetManualCrouch(const bool bInCrouch)
{
	const bool bAllowed = bInCrouch && !bPlayerSmartClaimActive && !bPlayerCoverClaimActive && !bRiding && !bSeatedInShip && !Carried && !IsDown();
	bManualCrouch = bAllowed;
	TargetCapsuleHalfHeightCm = bManualCrouch ? LowCoverCapsuleHalfHeightCm : StandingCapsuleHalfHeightCm;
}

void ASpaceCharacter::ReleaseClaimsForShipSeat()
{
	StowDrink();
	StowReceiver();
	CancelTraversal();
	ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/false);
	ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
	SetManualCrouch(false);
	ReloadTimerSec = 0.0;
	if (Item != ESpaceItem::Hands)
	{
		Hold(ESpaceItem::Hands);
	}
	FinishPendingWeaponSwapImmediately();
}

bool ASpaceCharacter::HasVisibleBackKit() const
{
	return Rifle && Rifle->IsVisible() && Rifle->GetAttachParent()==GetMesh()
		&& VisualItemInHand!=ESpaceItem::Rifle;
}

// A seat can snap the body through a turn before the camera catches up.
// Keep the stowed prop out of that sweep, and remember whether it was
// actually visible. Switching directly between seats must not unhide it.
void ASpaceCharacter::SyncSeatBackKit()
{
	if (bSeatedInShip || (bPlayerSmartClaimActive && ActivePlayerSmartClaim.bHasSeatHip))
	{
		if (Rifle && Rifle->IsVisible())
		{
			bBackKitShownBeforeSeat = true;
			Rifle->SetVisibility(false);
		}
	}
	else if (bBackKitShownBeforeSeat)
	{
		bBackKitShownBeforeSeat = false;
		if (Rifle) { Rifle->SetVisibility(true); }
	}
}

void ASpaceCharacter::SetSeatedInShip(const bool bInSeatedInShip)
{
	if (bMetaHumanBody || SeatHair)
	{
		SpaceMetaHuman::SetSeatHair(MetaHumanParts,bInSeatedInShip,SeatHair);
	}
	SpaceMetaHuman::SetBackUnitDocked(MetaHumanParts,bInSeatedInShip);
	if (bInSeatedInShip)
	{
		CancelTraversal();
		if (!bSeatedInShip)
		{
			bPreSeatThirdPerson = bThirdPerson;
		}
		bSeatedInShip = true;
		bManualCrouch = false;
		TargetCapsuleHalfHeightCm = StandingCapsuleHalfHeightCm;
		ReloadTimerSec = 0.0;
		FinishPendingWeaponSwapImmediately();
		FirstPersonAdsAlpha = 0.0f;
		ThirdPersonBlend01 = 0.0f;
		SetFirstPerson(true);
	}
	else
	{
		bSeatedInShip = false;
		ResetCameraSmoothing();
		bBodyHeadingInitialized = false;
		SeatedFreelookYawRad = 0.0;
		SeatedFreelookPitchRad = 0.0;
		if (USpaceAnimInstance* AnimInst = Animation())
		{
			AnimInst->Ride.bOn = false;
			AnimInst->Bridge.bInSmartObjectSlot = false;
			AnimInst->Bridge.ActiveSlotKind = NAME_None;
			AnimInst->Bridge.ContextualAnimAssetPath.Reset();
			AnimInst->Bridge.bHasSeatHipTarget = false;
			AnimInst->Bridge.SeatHipTargetWorldCm = FVector::ZeroVector;
			AnimInst->Bridge.LeftHandIKWorldCm = FVector::ZeroVector;
			AnimInst->Bridge.RightHandIKWorldCm = FVector::ZeroVector;
			AnimInst->Bridge.HandIKAlpha = 0.0f;
			AnimInst->LeftHandIKTargetWorld = FVector::ZeroVector;
			AnimInst->LeftHandIKRotationWorld = FRotator::ZeroRotator;
			AnimInst->LeftHandIKAlpha = 0.0f;
			AnimInst->SeatPelvisOffsetZ = 0.0f;
			AnimInst->SetShipErgonomicPose(FSpaceShipErgonomicPoseTarget());
		}
		SetFirstPerson(!bPreSeatThirdPerson);
		ThirdPersonBlend01 = bThirdPerson ? 1.0f : 0.0f;
	}
	SyncSeatBackKit();
}

void ASpaceCharacter::BuildBody()
{
	bBodyBuilt = true;
	// Loaded here, not in the constructor: assets a class holds from start-up cannot be rebuilt
	// by the content step.
	USkeletalMeshComponent* Body = GetMesh();
	// The mannequin/MetaHuman skeleton stands on the ground facing +Y; the capsule's middle is the actor.
	Body->SetRelativeLocationAndRotation(FVector(0.0, 0.0, -GetCapsuleComponent()->GetScaledCapsuleHalfHeight()), FRotator(0.0, -90.0, 0.0));
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Body->SetBoundsScale(1.5f);

	// Prefer an assembled UE 5.8 MetaHuman pilot when /Game/MetaHumans is built; otherwise fall back to SK_pilot / SK_armor.
	TArray<USceneComponent*> ExtraParts;
	bMetaHumanBody = SpaceMetaHuman::ApplyToCharacter(Body, this, TEXT("pilot"), 0, !bThirdPerson, ExtraParts);
	bLastThirdPerson = bThirdPerson;
	if (bMetaHumanBody)
	{
		MetaHumanParts.Reset();
		const bool bSkyBounce = !FParse::Param(FCommandLine::Get(), TEXT("NoPortraitBounce"));
		Body->SetLightingChannels(true, bSkyBounce, false);
		for (USceneComponent* Part : ExtraParts)
		{
			if (UPrimitiveComponent* Surface = Cast<UPrimitiveComponent>(Part); bSkyBounce && Surface)
			{
				Surface->SetLightingChannels(true, true, false);
			}
			MetaHumanParts.Add(Part);
		}
		if (const USkeletalMesh* BodyAsset = Body->GetSkeletalMeshAsset())
		{
			const FReferenceSkeleton& RefSkel = BodyAsset->GetRefSkeleton();
			const int32 HeadIdx = RefSkel.FindBoneIndex(FName(TEXT("head")));
			if (HeadIdx != INDEX_NONE)
			{
				const FVector HeadRef = FAnimationRuntime::GetComponentSpaceTransformRefPose(RefSkel, HeadIdx).GetLocation();
				HeadRestCm = HeadRef;
				EyeAt = FVector(HeadRef.Y + 10.5, 0.0, HeadRef.Z + 8.0 - GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
			}
		}
	}
	else
	{
		// The pilot in ordinary clothes, when that body has been built; the armoured suit until then.
		const TCHAR* PilotPath = TEXT("/Game/Characters/People/SK_pilot.SK_pilot");
		USkeletalMesh* Figure = FPackageName::DoesPackageExist(TEXT("/Game/Characters/People/SK_pilot")) ? LoadObject<USkeletalMesh>(nullptr, PilotPath) : nullptr;
		if (Figure)
		{
			// Its maker's report says where its eyes are and where its holster hangs
			// (Tools/blender/make_people.py; the body faces -Y there, with +X its left and Z up, metres).
			FString Text;
			TSharedPtr<FJsonObject> Report;
			const TSharedPtr<FJsonObject>* Pilot = nullptr;
			if (FFileHelper::LoadFileToString(Text, *(FPaths::ProjectContentDir() / TEXT("Characters/people.json")))
				&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Report) && Report.IsValid() && Report->TryGetObjectField(TEXT("pilot"), Pilot))
			{
				const auto Triple = [](const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FVector& Out)
				{
					const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
					if (!Object->TryGetArrayField(Field, Values) || Values->Num() < 3)
					{
						return false;
					}
					Out = FVector((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber(), (*Values)[2]->AsNumber());
					return true;
				};
				FVector EyeM;
				if (Triple(*Pilot, TEXT("eye"), EyeM))
				{
					// (A finger's breadth forward of the eyes themselves, so the brow is behind the view.)
					EyeAt = FVector(-EyeM.Y * 100.0 + 2.0, 0.0, EyeM.Z * 100.0 - GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
				}
				const TSharedPtr<FJsonObject>* Holster = nullptr;
				FVector Plate, Muzzle, Out;
				if ((*Pilot)->TryGetObjectField(TEXT("holster"), Holster) && Triple(*Holster, TEXT("position_cm"), Plate) && Triple(*Holster, TEXT("muzzle_axis"), Muzzle)
					&& Triple(*Holster, TEXT("outward_axis"), Out))
				{
					const FMatrix Turn = FRotationMatrix::MakeFromXY(Muzzle, Out);
					HipMount = FTransform(Turn.Rotator(), Plate + Turn.GetUnitAxis(EAxis::X) * -4.4 + Turn.GetUnitAxis(EAxis::Y) * 2.0);
					bHipMountGiven = true;
				}
			}
		}
		else
		{
			Figure = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Armor/SK_armor.SK_armor"));
		}
		if (Figure)
		{
			Body->SetSkeletalMesh(Figure);
		}
		else
		{
			UE_LOG(LogTemp, Error, TEXT("The player's body is missing; run python3 Tools/ue.py content."));
		}
	}
	UClass* BodyAnimClass = bMetaHumanBody ? SpaceMetaHuman::ResolveBodyAnimClass() : USpaceAnimInstance::StaticClass();
	Body->SetAnimInstanceClass(BodyAnimClass ? BodyAnimClass : USpaceAnimInstance::StaticClass());
	ApplyFirstPersonNeckVisibility(!bThirdPerson);

	const auto Gun = [this](const ESpaceItem Which) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(this);
		Piece->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, Items[static_cast<int32>(Which)].Mesh));
		// (The smoothing over several frames kept the tint of the sight's window: a pale square stood in the grass wherever it had just been. So the pane is
		// drawn once the picture is smoothed. Without that material the pane stays the one it was.)
		static const bool bPriorGunGlass = FParse::Param(FCommandLine::Get(), TEXT("PriorGunGlass"));
		const int32 Pane = Piece->GetMaterialIndex(TEXT("gun_glass"));
		if (!bPriorGunGlass && Pane != INDEX_NONE)
		{
			UMaterialInterface* Late = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Weapons/Space/M_gun_glass_late.M_gun_glass_late"));
			if (Late) { Piece->SetMaterial(Pane, Late); }
			else { UE_LOG(LogTemp, Warning, TEXT("[gun glass] M_gun_glass_late is missing (Tools/unreal/import_gun_glass.py makes it): the old pane stays")); }
		}
		Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Piece->SetupAttachment(GetMesh());
		Piece->RegisterComponent();
		return Piece;
	};
	// The eye rides in the helmet, which is fixed to the chest: where that is, in the chest bone's own axes.
	if (const USkeletalMesh* Suit = Body->GetSkeletalMeshAsset())
	{
		const FReferenceSkeleton& Skeleton = Suit->GetRefSkeleton();
		int32 Chest = Skeleton.FindBoneIndex(BackBone);
		if (Chest == INDEX_NONE)
		{
			Chest = Skeleton.FindBoneIndex(FName(TEXT("spine_03")));
		}
		if (Chest != INDEX_NONE)
		{
			// (In the body's own space it faces +Y and stands on the origin.)
			EyeInChest = FAnimationRuntime::GetComponentSpaceTransformRefPose(Skeleton, Chest).InverseTransformPosition(FVector(0.0, EyeAt.X, GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + EyeAt.Z));
		}
	}
	Pistol = Gun(ESpaceItem::Pistol);
	Rifle = Gun(ESpaceItem::Rifle);
	PlaceWeapons();

	// The streak of a shot and the marks shots leave stay where they are in the world, so they
	// belong to the planet, not to the hand.
	if (Planet)
	{
		USceneComponent* World = Planet->GetRootComponent();
		Tracer = SpaceBuild::AddShape(Planet, World, TEXT("Cylinder"), FVector(1.0), FVector::ZeroVector, FRotator::ZeroRotator,
			FLinearColor::Black, 0.f, 1.f, FLinearColor(300.f, 160.f, 40.f));
		Tracer->SetCastShadow(false);
		Tracer->SetVisibility(false);
		for (int32 Index = 0; Index < MarkCount; ++Index)
		{
			UStaticMeshComponent* Mark = SpaceBuild::AddShape(Planet, World, TEXT("Sphere"), FVector(5.0), FVector::ZeroVector,
				FRotator::ZeroRotator, FLinearColor(0.01f, 0.01f, 0.01f), 0.f, 0.9f);
			Mark->SetCastShadow(false);
			Mark->SetVisibility(false);
			Marks.Add(Mark);
		}
	}
}

USpaceAnimInstance* ASpaceCharacter::Animation() const
{
	return GetMesh() ? Cast<USpaceAnimInstance>(GetMesh()->GetAnimInstance()) : nullptr;
}

void ASpaceCharacter::PlaceWeapons()
{
	if (!Pistol || !Rifle)
	{
		return;
	}
	// Lyra-calibrated hand mounts matching SpaceMetaHuman::HeldPropMountCatalog() (cancels hand_r wrist rake/cant
	// so SM_rifle seats snugly in the right shoulder pocket dead-level in ADS and SM_pistol aligns level in Weaver ADS).
	static const FTransform HandPistol = Fit(TEXT("HandPistol"), FVector(0.0, 0.0, 0.0), FRotator(-11.5, 86.0, -10.5));
	static const FTransform HandRifle = Fit(TEXT("HandRifle"), FVector(0.0, 0.0, 0.0), FRotator(-11.57, 88.54, -11.37));
	// Put away, a weapon lies flat against a plate of the armour: the holster on the right thigh,
	// the lock on the back of the pack. Tools/blender/make_armor.py reports where each plate is
	// (in the bone's own space), which way the muzzle should point and which way is out.
	const auto Against = [](const FVector& Plate, const FVector& Muzzle, const FVector& Out, const double Along, const double Proud)
	{
		const FMatrix Turn = FRotationMatrix::MakeFromXY(Muzzle, Out);
		return FTransform(Turn.Rotator(), Plate + Turn.GetUnitAxis(EAxis::X) * Along + Turn.GetUnitAxis(EAxis::Y) * Proud);
	};
	static const FTransform HipDefault = Against(FVector(23.56, -3.54, 10.51), FVector(0.9939, -0.0109, -0.1099), FVector(0.1073, -0.1394, 0.9844), -4.4, 2.0);
	static const FTransform BackDefault = Against(FVector(-0.32, -26.09, 0.0), FVector(0.9362, 0.1673, -0.309), FVector(0.176, -0.9844, 0.0), -11.0, -4.0)
		* FTransform(FVector(0., 0., 11.));
	static const FTransform HipPistol = Fit(TEXT("HipPistol"), HipDefault.GetLocation(), HipDefault.Rotator());
	static const FTransform BackRifle = Fit(TEXT("BackRifle"), BackDefault.GetLocation(), BackDefault.Rotator());
	const FName GripSocket = SpaceMetaHuman::HandGripSocket(GetMesh());
	const bool bNeedsHandRBridge = (GripSocket != FName(TEXT("HandGrip_R")));
	const FTransform HandRBridge = bNeedsHandRBridge ? SpaceMetaHuman::CanonicalHandGripInHandR() : FTransform::Identity;
	CachedPistolHandRelXf = bNeedsHandRBridge ? (HandPistol * HandRBridge) : HandPistol;
	CachedRifleHandRelXf = bNeedsHandRBridge ? (HandRifle * HandRBridge) : HandRifle;
	bAdsTransformApplied = false;
	const auto Put = [this, GripSocket](UStaticMeshComponent* Gun, const bool bInHand, const FTransform& InHandRel, const FName Holster, const FName HolsterFallback, const FTransform& Away)
	{
		FName TargetSocket = GripSocket;
		if (!bInHand)
		{
			if (GetMesh()->DoesSocketExist(Holster))
			{
				TargetSocket = Holster;
			}
			else if (GetMesh()->DoesSocketExist(HolsterFallback))
			{
				TargetSocket = HolsterFallback;
			}
			else
			{
				TargetSocket = FName(TEXT("pelvis"));
			}
		}
		Gun->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, TargetSocket);
		Gun->SetRelativeTransform(bInHand ? InHandRel : Away);
	};
	Put(Pistol, VisualItemInHand == ESpaceItem::Pistol, CachedPistolHandRelXf, HipBone, FName(TEXT("pelvis")), bHipMountGiven ? HipMount : HipPistol);
	Put(Rifle, VisualItemInHand == ESpaceItem::Rifle, CachedRifleHandRelXf, BackBone, FName(TEXT("spine_03")), BackRifle);
}

void ASpaceCharacter::FinishPendingWeaponSwapImmediately()
{
	UnequipTimerSec = 0.0;
	EquipTimerSec = 0.0;
	bPendingWeaponSwap = false;
	bWeaponSocketSwappedAtMidpoint = true;
	PendingEquipItem = Item;
	if (VisualItemInHand != Item)
	{
		VisualItemInHand = Item;
		PlaceWeapons();
	}
}

void ASpaceCharacter::Hold(const ESpaceItem NewItem)
{
	if (NewItem != ESpaceItem::Hands) { StowDrink(); StowReceiver(); }
	if (NewItem == Item || Carried)
	{
		return; // both hands are full while carrying
	}
	ReloadTimerSec = 0.0;
	const bool bCanAnimateSwap = bBodyBuilt && !bRiding && !bSeatedInShip;
	if (!bCanAnimateSwap)
	{
		Item = NewItem;
		PendingEquipItem = NewItem;
		VisualItemInHand = NewItem;
		bPendingWeaponSwap = false;
		bWeaponSocketSwappedAtMidpoint = true;
		UnequipTimerSec = 0.0;
		EquipTimerSec = 0.0;
		PlaceWeapons();
		return;
	}

	if (VisualItemInHand != ESpaceItem::Hands)
	{
		// Smooth holster / weapon swap: play 0.22 s unequip -> swap weapon socket at midpoint -> 0.28 s draw if armed.
		Item = NewItem;
		PendingEquipItem = NewItem;
		bPendingWeaponSwap = true;
		bWeaponSocketSwappedAtMidpoint = false;
		UnequipTimerSec = UnequipTransitionDurationSec;
		EquipTimerSec = 0.0;
	}
	else
	{
		// Drawing from empty hands: attach to hand socket immediately and drive 0.28 s equip draw.
		Item = NewItem;
		PendingEquipItem = NewItem;
		VisualItemInHand = NewItem;
		bPendingWeaponSwap = false;
		bWeaponSocketSwappedAtMidpoint = true;
		UnequipTimerSec = 0.0;
		PlaceWeapons();
		EquipTimerSec = EquipDrawDurationSec;
	}
}

void ASpaceCharacter::Carry(ASpaceCrate* Crate)
{
	if (!Crate || Carried)
	{
		return;
	}
	CancelTraversal();
	ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
	SetManualCrouch(false);
	ReloadTimerSec = 0.0;
	StowDrink();
	StowReceiver();
	ItemBeforeCarrying = Item;
	Hold(ESpaceItem::Hands);
	FinishPendingWeaponSwapImmediately();
	Carried = Crate;
	Carried->SetCarried(true);
	FSpaceCourierTransfer::Begin(*this);
}

void ASpaceCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (Courier) { FSpaceCourierTransfer::Finish(*this,false); }
	CancelTraversal();
	ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/false);
	ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/false);
	Super::EndPlay(EndPlayReason);
}

void ASpaceCharacter::Place(APlanetActor* InPlanet, const planet::Vec3d& GroundDir, const planet::Vec3d& InHeading)
{
	CancelTraversal();
	ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/false);
	ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
	SetManualCrouch(false);
	Planet = InPlanet;
	bAboard = false;
	Heading = InHeading;
	BodyHeading = InHeading;
	bBodyHeadingInitialized = true;
	ResetCameraSmoothing();
	PitchRad = 0.0;
	bGroundFound = false;
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const planet::Vec3d Up = planet::normalized(GroundDir);
	const double HalfHeightM = GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 0.01;
	WaitAtCm = Planet->FromPlanetM(Up * (Terrain.radiusM() + Terrain.heightAt(Up) + HalfHeightM + 0.3));
	SetActorLocation(WaitAtCm);
	GetCharacterMovement()->StopMovementImmediately();
	GetCharacterMovement()->SetMovementMode(MOVE_None);
	UpdatePlayerCamera(0.0f, /*bSnapImmediate=*/true);
}

void ASpaceCharacter::PlaceOnFloor(APlanetActor* InPlanet, const FVector& FloorCm, const FVector& FacingCm)
{
	CancelTraversal();
	ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/false);
	ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
	SetManualCrouch(false);
	Planet = InPlanet;
	Heading = planet::normalized(PlanetUnreal::ToPlanetPosition(FacingCm.GetSafeNormal() * 100.0));
	BodyHeading = Heading;
	bBodyHeadingInitialized = true;
	ResetCameraSmoothing();
	PitchRad = 0.0;
	// (No looking for the ground from above: that would find the roof.)
	bGroundFound = true;
	bAboard = IsValid(Ship) && !Ship->IsHidden() && Ship->IsInCabin(FloorCm);
	bool bDeck = false;
	const FVector Up = WalkUpAt(FloorCm, &bDeck);
	if (bAboard)
	{
		HeadingInShip = Ship->GetActorQuat().UnrotateVector(FacingCm).GetSafeNormal2D(UE_SMALL_NUMBER, FVector::ForwardVector);
	}
	GetCharacterMovement()->SetGravityDirection(-Up);
	GetCharacterMovement()->GravityScale = bDeck ? 1.f : static_cast<float>(Planet->SurfaceGravityCm / 981.0);
	SetActorLocationAndRotation(FloorCm + Up * (GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 4.0),
		FRotationMatrix::MakeFromZX(Up, FacingCm).ToQuat(), false, nullptr, ETeleportType::TeleportPhysics);
	GetCharacterMovement()->StopMovementImmediately();
	GetCharacterMovement()->SetMovementMode(MOVE_Falling);
	UpdatePlayerCamera(0.0f, /*bSnapImmediate=*/true);
}

void ASpaceCharacter::SetShip(ASpaceShip* InShip)
{
	Ship = InShip;
	if (Ship)
	{
		// The ship moves first each frame, then whoever stands in it.
		AddTickPrerequisiteActor(Ship);
	}
}

void ASpaceCharacter::StartRiding(AActor* Vehicle, const FVector& PlaceCm, const FSpaceRidePose& Pose)
{
	CancelTraversal();
	ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/false);
	ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
	SetManualCrouch(false);
	if (!bBodyBuilt)
	{
		BuildBody();
	}
	Hold(ESpaceItem::Hands);
	FinishPendingWeaponSwapImmediately();
	StowDrink();
	StowReceiver();
	bRiding = true;
	SetFirstPerson(true);
	GetCharacterMovement()->DisableMovement();
	SetActorEnableCollision(false);
	AttachToActor(Vehicle, FAttachmentTransformRules::KeepWorldTransform);
	SetActorRelativeLocation(PlaceCm);
	SetActorRelativeRotation(FRotator::ZeroRotator);
	if (USpaceAnimInstance* Anim = Animation())
	{
		Anim->Ride = Pose;
		Anim->Ride.bOn = true;
	}
}

void ASpaceCharacter::StopRiding()
{
	bRiding = false;
	ResetCameraSmoothing();
	DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	SetActorEnableCollision(true);
	if (USpaceAnimInstance* Anim = Animation())
	{
		Anim->Ride.bOn = false;
	}
}

void ASpaceCharacter::CutView() const
{
	// What was gathered over the last frames shows another place: the smoothing is to begin anew, or it leaves a ghost of it standing.
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorViewCut"));
	const APlayerController* Sees = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!bPrior && Sees && Sees->PlayerCameraManager) { Sees->PlayerCameraManager->SetGameCameraCutThisFrame(); }
}

void ASpaceCharacter::StandUpAboard(const FVector& ForwardCm)
{
	Heading = planet::normalized(PlanetUnreal::ToPlanetPosition(ForwardCm.GetSafeNormal() * 100.0));
	BodyHeading = Heading;
	bBodyHeadingInitialized = true;
	ResetCameraSmoothing();
	// (Facing the way asked, in her own axes, so that it turns with her.)
	HeadingInShip = Ship ? Ship->GetActorQuat().UnrotateVector(ForwardCm).GetSafeNormal2D(UE_SMALL_NUMBER, FVector::ForwardVector) : FVector::ForwardVector;
	bAboard = true;
	PitchRad = 0.0;
	bGroundFound = true;
	GetCharacterMovement()->SetMovementMode(MOVE_Falling);
	UpdatePlayerCamera(0.0f, /*bSnapImmediate=*/true);
}

planet::Vec3d ASpaceCharacter::EyePositionM() const
{
	return PlanetUnreal::ToPlanetPosition(Eye->GetComponentLocation());
}

double ASpaceCharacter::FeetAboveGroundM() const
{
	const planet::Vec3d Centre = Planet->ToPlanetM(GetActorLocation());
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double HalfHeightM = GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 0.01;
	return planet::length(Centre) - HalfHeightM - (Terrain.radiusM() + Terrain.heightAt(planet::normalized(Centre)));
}

ASpaceCharacter::FCommands ASpaceCharacter::ReadInput() const
{
	FCommands Commands;
	const APlayerController* Player = Cast<APlayerController>(GetController());
	if (!Player || ASpaceGameMode::IsMenuOpen(this))
	{
		return Commands;
	}
	float MouseX = 0.f;
	float MouseY = 0.f;
	Player->GetInputMouseDelta(MouseX, MouseY);
	const FSpaceOptions& Options = FSpaceOptions::Get();
	Commands.YawRad = static_cast<double>(MouseX) * MouseRadPerCount * Options.LookSpeed;
	Commands.PitchRad = Options.Pitch(static_cast<double>(MouseY)) * MouseRadPerCount * Options.LookSpeed;
	const auto Held = [Player](const FKey& Key) { return Player->IsInputKeyDown(Key) ? 1.0 : 0.0; };
	Commands.Forward = Held(EKeys::W) - Held(EKeys::S);
	Commands.Right = Held(EKeys::D) - Held(EKeys::A);
	Commands.bRun = Player->IsInputKeyDown(EKeys::LeftShift);
	Commands.bWalk = Player->IsInputKeyDown(EKeys::LeftAlt);
	Commands.bToggleDrink = Player->WasInputKeyJustPressed(EKeys::Four);
	Commands.bToggleReceiver = Player->WasInputKeyJustPressed(EKeys::Five);
	Commands.bJump = Player->IsInputKeyDown(EKeys::SpaceBar);
	Commands.bFire = Player->IsInputKeyDown(EKeys::LeftMouseButton);
	Commands.bAim = Player->IsInputKeyDown(EKeys::RightMouseButton);
	Commands.bUse = Player->WasInputKeyJustPressed(EKeys::F) || Player->WasInputKeyJustPressed(EKeys::E);
	Commands.bToggleCover = Player->WasInputKeyJustPressed(EKeys::C);
	Commands.bToggleCrouch = Player->WasInputKeyJustPressed(EKeys::LeftControl);
	Commands.bReload = Player->WasInputKeyJustPressed(EKeys::R);
	Commands.bMelee = Player->WasInputKeyJustPressed(EKeys::Q);
	Commands.bSwapView = Player->WasInputKeyJustPressed(EKeys::V);
	Commands.bSwapShoulder = Player->WasInputKeyJustPressed(EKeys::H);
	const FKey Numbers[3] = {EKeys::One, EKeys::Two, EKeys::Three};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		if (Player->WasInputKeyJustPressed(Numbers[Index]))
		{
			Commands.Select = Index;
		}
	}
	return Commands;
}

void ASpaceCharacter::Tick(const float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bAuthGameModePrereqAdded)
	{
		if (AGameModeBase* AuthGM = GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr)
		{
			AddTickPrerequisiteActor(AuthGM);
			bAuthGameModePrereqAdded = true;
		}
	}
	SpaceGunCounter::Show(Rifle, Rounds, MaxMagazineRounds());
	if (PanelStroke.Active() && (!Planet || bRiding || bSeatedInShip || IsHidden()))
	{
		// A vehicle owns the pose until dismount, even if that happens
		// minutes after the last on-foot animation tick.
		if (USpaceAnimInstance* Pose = Animation()) { Pose->Panel.Touch = {}; }
		PanelStroke = {};
		TouchedPanel.Reset();
	}
	if (!Planet)
	{
		return;
	}
	if (!bBodyBuilt)
	{
		BuildBody();
	}
	if (bRiding || bSeatedInShip)
	{
		return; // the vehicle or ship seat carries the body and drives its seated AnimBridge
	}
	UCharacterMovementComponent* Movement = GetCharacterMovement();
	// The world they stand on is whichever is nearest: its ground, its "down", and how hard it pulls.
	const ASpaceGameMode* Realm = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	if (APlanetActor* Near = Realm && bGroundFound ? Realm->BodyAt(GetActorLocation()) : nullptr)
	{
		Planet = Near;
	}
	const planet::TerrainModel& Terrain = Planet->Terrain();
	double HalfHeightCm = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();

	// Down is toward the planet's centre, which is the world's origin; aboard the ship it is the
	// ship's own down, whichever way the ship is flying.
	if (!bGroundFound)
	{
		// The solid ground under a new arrival takes a while to be prepared. Until it is there
		// the character hangs where it was put: being possessed switches falling back on, and
		// with nothing to land on that fall would never end.
		Movement->SetMovementMode(MOVE_None);
		Movement->StopMovementImmediately();
		SetActorLocation(WaitAtCm);
	}
	FVector Location = GetActorLocation();
	const bool bWasAboard = bAboard;
	auto IsAboardShip = [&Location](const ASpaceShip* Candidate) -> bool
	{
		if (!IsValid(Candidate) || Candidate->IsHidden())
		{
			return false;
		}
		if (Candidate->IsInCabin(Location) || Candidate->IsInsideShipElevator(Location))
		{
			return true;
		}
		if (!Candidate->ShipElevators().IsEmpty())
		{
			int32 ElevIdx = INDEX_NONE;
			int32 NextStopIdx = INDEX_NONE;
			FString UnusedPrompt;
			if (Candidate->FindNearbyShipElevator(Location, ElevIdx, NextStopIdx, UnusedPrompt))
			{
				return true;
			}
		}
		return false;
	};
	bAboard = IsAboardShip(Ship);
	bool bOnDeck = false;
	const FVector UpCm = WalkUpAt(Location, &bOnDeck);
	Movement->GravityScale = bOnDeck ? 1.f : static_cast<float>(Planet->SurfaceGravityCm / 981.0);
	planet::Vec3d Up = planet::normalized(PlanetUnreal::ToPlanetPosition(UpCm * 100.0));
	Movement->SetGravityDirection(-UpCm);
	if (bAboard && bWasAboard)
	{
		// The heading is remembered in the ship's axes, so it turns as the ship turns.
		Heading = planet::normalized(PlanetUnreal::ToPlanetPosition(Ship->GetActorTransform().TransformVectorNoScale(HeadingInShip) * 100.0));
		if (!bBodyHeadingInitialized)
		{
			BodyHeading = Heading;
			bBodyHeadingInitialized = true;
		}
	}

	if (!bGroundFound)
	{
		FHitResult Hit;
		FCollisionQueryParams Query(FName(TEXT("FindGround")), false, this);
		if (GetWorld()->LineTraceSingleByChannel(Hit, Location + UpCm * 400.0, Location - UpCm * 800.0, ECC_WorldStatic, Query))
		{
			bGroundFound = true;
			SetActorLocation(Hit.ImpactPoint + UpCm * (HalfHeightCm + 3.0));
			Movement->SetMovementMode(MOVE_Falling);
		}
	}

	const auto* PadInput = !Script.IsSet() && Realm ? Realm->Menu().CurrentPad() : nullptr;
	// The menu ticks first. A reply that closes the stack must not also
	// start a new conversation or board a shuttle on the very same press.
	const bool bMenuFrame = PadInput && PadInput->Menu;
	FCommands Commands = Script.IsSet() ? Script.GetValue() : bMenuFrame ? FCommands() : ReadInput();
	if (PadInput && !bMenuFrame && !Realm->Menu().IsOpen() && IsPlayerControlled() &&
		!(bPlayerSmartClaimActive && FSpaceShuttle::Owns(ActivePlayerSmartClaim)))
	{
		const FSpaceOptions& Settings = FSpaceOptions::Get();
		PadInput->ApplyTo(Commands,DeltaSeconds,Settings.LookSpeed,Settings.bInvertLook);
	}
	if (!Script.IsSet() && !bMenuFrame && Realm && Realm->StarlingPost())
	{
		Realm->StarlingPost()->PadControls(*this,DeltaSeconds,Commands.YawRad,Commands.PitchRad,Commands.bUse);
	}
	if (Courier) { FSpaceCourierTransfer::Input(*this,Commands,DeltaSeconds,UpCm); }
	TickReceiver(Commands, DeltaSeconds);
	TickRefreshment(Commands, DeltaSeconds);
	const double MoveInputMag = FVector2D(Commands.Forward, Commands.Right).Size();
	AimHoldSeconds = FMath::Max(0.0, AimHoldSeconds - static_cast<double>(DeltaSeconds));
	MeleeGuardWindowSec = FMath::Max(0.0, MeleeGuardWindowSec - static_cast<double>(DeltaSeconds));
	MeleeStrikeActiveSec = FMath::Max(0.0, MeleeStrikeActiveSec - static_cast<double>(DeltaSeconds));
	MeleeCooldownSec = FMath::Max(0.0, MeleeCooldownSec - static_cast<double>(DeltaSeconds));
	if (UnequipTimerSec > 0.0)
	{
		UnequipTimerSec = FMath::Max(0.0, UnequipTimerSec - static_cast<double>(DeltaSeconds));
		if (bPendingWeaponSwap && !bWeaponSocketSwappedAtMidpoint && UnequipTimerSec <= UnequipTransitionDurationSec * 0.5)
		{
			// Midpoint of unequip/holster animation: swap weapon sockets cleanly onto hip/back sling or into hand.
			VisualItemInHand = PendingEquipItem;
			bWeaponSocketSwappedAtMidpoint = true;
			PlaceWeapons();
		}
		if (UnequipTimerSec <= 0.0)
		{
			if (bPendingWeaponSwap && !bWeaponSocketSwappedAtMidpoint)
			{
				VisualItemInHand = PendingEquipItem;
				bWeaponSocketSwappedAtMidpoint = true;
				PlaceWeapons();
			}
			bPendingWeaponSwap = false;
			if (PendingEquipItem != ESpaceItem::Hands && bBodyBuilt && !bRiding && !bSeatedInShip)
			{
				EquipTimerSec = EquipDrawDurationSec;
			}
		}
	}
	else
	{
		EquipTimerSec = FMath::Max(0.0, EquipTimerSec - static_cast<double>(DeltaSeconds));
	}
	LandRecoverySec = FMath::Max(0.0, LandRecoverySec - static_cast<double>(DeltaSeconds));
	BreathClockSec += static_cast<double>(DeltaSeconds);
	WeaponRecoilKickAlpha = FMath::FInterpTo(WeaponRecoilKickAlpha, 0.0f, DeltaSeconds, 12.0f);

	// Timed reload countdown & completion.
	if (ReloadTimerSec > 0.0)
	{
		ReloadTimerSec = FMath::Max(0.0, ReloadTimerSec - static_cast<double>(DeltaSeconds));
		if (ReloadTimerSec <= 0.0)
		{
			ConsumeChargePackForReload();
		}
	}

	// Jump / Fall / Land recovery tracking.
	const bool bJumpJustPressed = Commands.bJump && !bWasJumpHeld;
	bWasJumpHeld = Commands.bJump;
	const bool bFallingNow = !bPlayerSmartClaimActive && !TraversalController.IsActive() && Movement->IsFalling();
	if (bFallingNow)
	{
		AirborneDurationSec += static_cast<double>(DeltaSeconds);
	}
	else if (bWasFalling)
	{
		if (AirborneDurationSec > 0.25)
		{
			LandRecoverySec = FMath::Clamp(AirborneDurationSec * 0.35, 0.14, 0.40);
		}
		AirborneDurationSec = 0.0;
	}
	bWasFalling = bFallingNow;

	bool bConsumedSmartExit = false;
	if (bPlayerSmartClaimActive)
	{
		ASpaceSite* SmartSitePtr = ActivePlayerSmartSite.Get();
		const bool bSkySeat=FSpaceShuttle::Owns(ActivePlayerSmartClaim);
		// The Skylark carries a real seat independent of either port's draw range.
		// While in flight, keep F from also firing a passing world interaction.
		bConsumedSmartExit=bSkySeat && Commands.bUse;
		if (bConsumedSmartExit && !FSpaceShuttle::CanStand(*this))
		{
			if (auto* Line=FSpaceShuttle::For(*this)) { Line->ReadDial(*this); }
		}
		if (!IsValid(SmartSitePtr) || (!bSkySeat && SmartSitePtr->IsHidden()) || !ActivePlayerSmartClaim.IsValid() || bAboard || IsDown()
			|| (ActivePlayerSmartClaim.MovingSeatIndex != INDEX_NONE &&
				!(bSkySeat ? FSpaceShuttle::Refresh(ActivePlayerSmartClaim) : FSpaceStreetcar::RefreshSeat(*this, ActivePlayerSmartClaim))))
		{
			ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/false);
		}
		else if (BenchMove.Active())
		{
			bConsumedSmartExit = Commands.bUse;
			// Walking up while pressing use should not also stand the
			// player back up. A new movement command can request a rise.
			if (MoveInputMag<=PlayerSmartExitMoveThreshold) { bBenchMoveArmed = true; }
			BenchMove.Tick(DeltaSeconds,Commands.bUse || Commands.bJump ||
				(bBenchMoveArmed && MoveInputMag>PlayerSmartExitMoveThreshold));
			if (BenchMove.Done())
			{
				ReleasePlayerSmartObjectClaim(true);
				Location = GetActorLocation();
			}
			else
			{
				const auto Phase = BenchPose();
				SmartObjectBlendAlpha = static_cast<float>(Phase.Contact);
				Location = SpaceBench::FloorAt(ActivePlayerSmartClaim,UpCm,Phase.Root) + UpCm*HalfHeightCm;
				SetActorLocation(Location);
			}
		}
		else if ((!bSkySeat || FSpaceShuttle::CanStand(*this)) &&
			((MoveInputMag > PlayerSmartExitMoveThreshold && (!bSkySeat || SmartObjectBlendAlpha>.98f)) || Commands.bJump || Commands.bUse))
		{
			bConsumedSmartExit = Commands.bUse;
			ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/true);
			Location = GetActorLocation();
		}
		else
		{
			SmartObjectBlendAlpha = FMath::FInterpTo(SmartObjectBlendAlpha, 1.0f, DeltaSeconds, 8.0f);
			FVector SlotAnchorCm = ActivePlayerSmartClaim.EntryStandWorldCm + UpCm * (HalfHeightCm + 2.0);
			if (ActivePlayerSmartClaim.bHasSeatHip)
			{
				// Project SeatHipWorldCm horizontally onto the seat's floor plane so the character's
				// SkeletalMesh root (offset -HalfHeightCm) stays ON THE FLOOR while SeatPelvisOffsetZ
				// aligns pelvis height to SeatHipWorldCm!
				const double HipAboveFloorCm = FMath::Clamp(
					FVector::DotProduct(ActivePlayerSmartClaim.SeatHipWorldCm - ActivePlayerSmartClaim.EntryStandWorldCm, UpCm),
					10.0, 95.0);
				const FVector SeatFloorCm = ActivePlayerSmartClaim.SeatHipWorldCm - UpCm * HipAboveFloorCm;
				SlotAnchorCm = SeatFloorCm + UpCm * HalfHeightCm;
			}
			const FVector BlendedLocationCm = FMath::VInterpTo(Location, SlotAnchorCm, DeltaSeconds, 10.0f);
			Movement->StopMovementImmediately();
			Movement->SetMovementMode(MOVE_None);
			SetActorLocation(BlendedLocationCm);
			Location = BlendedLocationCm;
		}
	}

	if (Commands.bToggleCover && !bPlayerSmartClaimActive && !TraversalController.IsActive())
	{
		if (!TryTogglePlayerCover())
		{
			SetManualCrouch(!bManualCrouch);
		}
		Location = GetActorLocation();
	}
	if (Commands.bToggleCrouch && !bPlayerSmartClaimActive && !bPlayerCoverClaimActive && !TraversalController.IsActive())
	{
		SetManualCrouch(!bManualCrouch);
	}
	if (bManualCrouch && (bPlayerSmartClaimActive || bPlayerCoverClaimActive || TraversalController.IsActive() || Carried != nullptr || IsDown()
		|| Commands.bJump || (Commands.bRun && MoveInputMag > 0.1)))
	{
		SetManualCrouch(false);
	}
	const float SafeDt = FMath::Clamp(DeltaSeconds, 0.0f, 0.05f);
	if (!bPlayerCoverClaimActive && !bPlayerSmartClaimActive && !TraversalController.IsActive())
	{
		if (UCapsuleComponent* CapsuleComp = GetCapsuleComponent())
		{
			const float CurHalfCm = CapsuleComp->GetScaledCapsuleHalfHeight();
			const float DesiredHalfCm = bManualCrouch ? LowCoverCapsuleHalfHeightCm : StandingCapsuleHalfHeightCm;
			if (!FMath::IsNearlyEqual(CurHalfCm, DesiredHalfCm, 0.25f))
			{
				const float NextHalfCm = FMath::FInterpTo(CurHalfCm, DesiredHalfCm, SafeDt, 12.0f);
				const float DeltaHalfCm = NextHalfCm - CurHalfCm;
				CapsuleComp->SetCapsuleHalfHeight(NextHalfCm, true);
				Location += UpCm * static_cast<double>(DeltaHalfCm);
				SetActorLocation(Location);
				if (USkeletalMeshComponent* BodyComp = GetMesh())
				{
					BodyComp->SetRelativeLocation(FVector(0.0, 0.0, -NextHalfCm));
				}
				HalfHeightCm = static_cast<double>(NextHalfCm);
			}
		}
	}

	if (bPlayerCoverClaimActive)
	{
		ASpaceSite* CoverSitePtr = ActivePlayerCoverSite.Get();
		const double DistToCoverAnchorCm = ActivePlayerCoverClaim.IsValid()
			? FVector::Dist(Location, ActivePlayerCoverClaim.EntryStandWorldCm)
			: 1.0e9;
		const bool bMovingAwayFromCover = Commands.Forward < -0.55;
		if (!IsValid(CoverSitePtr) || CoverSitePtr->IsHidden() || !ActivePlayerCoverClaim.IsValid()
			|| bAboard || IsDown() || Carried != nullptr || Commands.bRun || Commands.bJump
			|| bMovingAwayFromCover || DistToCoverAnchorCm > PlayerCoverMaxDetachDistCm)
		{
			ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
			Location = GetActorLocation();
		}
		else
		{
			const bool bWantCoverPeek = Commands.bAim || Commands.bFire || AimHoldSeconds > 0.0;
			if (!bWantCoverPeek)
			{
				PlayerCoverPeekMode = 0;
				PlayerCoverPeekWorldCm = FVector::ZeroVector;
			}
			else if (IsInLowCover())
			{
				if (Commands.Right < -0.25 && ActivePlayerCoverClaim.bAllowLeftPeek)
				{
					PlayerCoverPeekMode = 2;
					PlayerCoverPeekWorldCm = ActivePlayerCoverClaim.LeftPeekWorldCm;
				}
				else if (Commands.Right > 0.25 && ActivePlayerCoverClaim.bAllowRightPeek)
				{
					PlayerCoverPeekMode = 3;
					PlayerCoverPeekWorldCm = ActivePlayerCoverClaim.RightPeekWorldCm;
				}
				else if (ActivePlayerCoverClaim.bAllowPopupFire)
				{
					PlayerCoverPeekMode = 1;
					PlayerCoverPeekWorldCm = ActivePlayerCoverClaim.PopupPeekWorldCm;
				}
				else if (ActivePlayerCoverClaim.bAllowRightPeek)
				{
					PlayerCoverPeekMode = 3;
					PlayerCoverPeekWorldCm = ActivePlayerCoverClaim.RightPeekWorldCm;
				}
				else if (ActivePlayerCoverClaim.bAllowLeftPeek)
				{
					PlayerCoverPeekMode = 2;
					PlayerCoverPeekWorldCm = ActivePlayerCoverClaim.LeftPeekWorldCm;
				}
			}
			else
			{
				if (Commands.Right < -0.15 && ActivePlayerCoverClaim.bAllowLeftPeek)
				{
					PlayerCoverPeekMode = 2;
					PlayerCoverPeekWorldCm = ActivePlayerCoverClaim.LeftPeekWorldCm;
				}
				else if (ActivePlayerCoverClaim.bAllowRightPeek)
				{
					PlayerCoverPeekMode = 3;
					PlayerCoverPeekWorldCm = ActivePlayerCoverClaim.RightPeekWorldCm;
				}
				else if (ActivePlayerCoverClaim.bAllowLeftPeek)
				{
					PlayerCoverPeekMode = 2;
					PlayerCoverPeekWorldCm = ActivePlayerCoverClaim.LeftPeekWorldCm;
				}
			}
		}
	}

	// Warp-driven GASP Obstacle Traversal (0.50-2.15 m Hurdle / Vault / Mantle on Jump press).
	if (bJumpJustPressed && !TraversalController.IsActive() && bGroundFound && !bPlayerSmartClaimActive)
	{
		if (TryStartTraversal())
		{
			HalfHeightCm = GetCapsuleComponent()
				? static_cast<double>(GetCapsuleComponent()->GetScaledCapsuleHalfHeight())
				: HalfHeightCm;
			Location = GetActorLocation();
		}
	}

	bool bTraversalTickedThisFrame = false;
	FSpaceTraversalAnimSnapshot TraversalSnapThisFrame;
	if (TraversalController.IsActive())
	{
		TraversalSnapThisFrame = TraversalController.Tick(DeltaSeconds);
		bTraversalTickedThisFrame = true;

		const FVector WarpedCapsuleCm = TraversalSnapThisFrame.WarpedActorLocationCm + UpCm * HalfHeightCm;
		SetActorLocationAndRotation(
			WarpedCapsuleCm,
			TraversalSnapThisFrame.WarpedActorRotation,
			/*bSweep=*/false,
			nullptr,
			ETeleportType::TeleportPhysics);
		Location = WarpedCapsuleCm;

		const FVector WarpedFwdCm = FSpaceTraversalProber::ProjectOntoTangentPlane(
			TraversalSnapThisFrame.WarpedActorRotation.Vector(),
			UpCm).GetSafeNormal(UE_SMALL_NUMBER, GetActorForwardVector());
		if (!WarpedFwdCm.IsNearlyZero())
		{
			BodyHeading = planet::normalized(PlanetUnreal::ToPlanetPosition(WarpedFwdCm * 100.0));
			bBodyHeadingInitialized = true;
			if (bAboard && Ship)
			{
				HeadingInShip = Ship->GetActorTransform().InverseTransformVectorNoScale(WarpedFwdCm);
			}
		}

		if (TraversalSnapThisFrame.bActive)
		{
			Movement->StopMovementImmediately();
			Movement->SetMovementMode(MOVE_None);
		}
		else if (TraversalSnapThisFrame.bCompleted)
		{
			Movement->SetMovementMode(MOVE_Walking);
			Movement->Velocity = WarpedFwdCm * static_cast<double>(TraversalSnapThisFrame.ExitSpeedCmS);
		}
	}

	// Select weapon before aiming/camera evaluation so ADS state reflects current frame.
	if (Commands.Select >= 0 && Commands.Select < 3)
	{
		// A gun can only be drawn if one is carried.
		const ESpaceItem Wanted = static_cast<ESpaceItem>(Commands.Select);
		if (Wanted != ESpaceItem::Hands && Carries(Wanted) < 0)
		{
			Hear(TEXT(""), Wanted == ESpaceItem::Pistol ? TEXT("No pistol in your pack.") : TEXT("No rifle in your pack."));
		}
		else
		{
			Hold(Wanted);
		}
	}
	if (Commands.bReload && !TraversalController.IsActive())
	{
		StartReload();
	}

	bFireCommandActive = Commands.bFire;
	bPlayerAiming = Commands.bAim && (Item == ESpaceItem::Rifle || Item == ESpaceItem::Pistol)
		&& !Carried && !bPlayerSmartClaimActive && !TraversalController.IsActive()
		&& ReloadTimerSec <= 0.0 && EquipTimerSec <= 0.0 && UnequipTimerSec <= 0.0;
	bPlayerSprinting = Commands.bRun && MoveInputMag > 0.2 && !bPlayerAiming && !bManualCrouch
		&& !Carried && !bPlayerSmartClaimActive && !bPlayerCoverClaimActive && !TraversalController.IsActive();

	// Heading, Turn-In-Place (+/-55 deg deadzone), and Seated Smart-Object rotation lock + clamped freelook.
	const bool bSeatedSmartSlot = bPlayerSmartClaimActive && ActivePlayerSmartClaim.IsValid()
		&& (ActivePlayerSmartClaim.bHasSeatHip || (ActivePlayerSmartClaim.SlotKindMask & ESpaceSmartSlotKind::SitAny) != 0u);
	FVector HeadingCm = FVector::ForwardVector;
	FVector SideCm = FVector::RightVector;
	FVector BodyHeadingCm = FVector::ForwardVector;
	FVector BodySideCm = FVector::RightVector;
	FVector LookCm = FVector::ForwardVector;

	if (bSeatedSmartSlot)
	{
		// Lock actor body rotation strictly to seat facing; route mouse look into clamped freelook (+/-75 deg yaw, -45..+60 deg pitch).
		const SpaceBench::FSample Phase = BenchPose();
		const FVector RawSeatFace = Phase.Active ? SpaceBench::Facing(ActivePlayerSmartClaim,UpCm,Phase.Root)
			: ActivePlayerSmartClaim.FacingWorld.IsNearlyZero()
			? GetActorForwardVector()
			: ActivePlayerSmartClaim.FacingWorld;
		BodyHeadingCm = (RawSeatFace - UpCm * FVector::DotProduct(RawSeatFace, UpCm))
			.GetSafeNormal(UE_SMALL_NUMBER, GetActorForwardVector());
		BodySideCm = FVector::CrossProduct(UpCm, BodyHeadingCm).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);

		SeatedFreelookYawRad += Commands.YawRad;
		SeatedFreelookPitchRad += Commands.PitchRad;
		const double RequestedPitch = SeatedFreelookPitchRad;
		ClampSeatedFreelook(SeatedFreelookYawRad, SeatedFreelookPitchRad);
		SeatedFreelookPitchRad = SpaceBench::LapView(RequestedPitch,SeatedFreelookPitchRad,Phase);

		const double EyeYaw = SeatedFreelookYawRad + FMath::DegreesToRadians(Phase.EyeYaw);
		HeadingCm = (BodyHeadingCm * FMath::Cos(EyeYaw) + BodySideCm * FMath::Sin(EyeYaw))
			.GetSafeNormal(UE_SMALL_NUMBER, BodyHeadingCm);
		SideCm = FVector::CrossProduct(UpCm, HeadingCm).GetSafeNormal(UE_SMALL_NUMBER, BodySideCm);
		PitchRad = FMath::Clamp(SeatedFreelookPitchRad + BenchEntryPitch*Phase.KeepPitch - .22*Phase.Lean,-1.5,1.5);
		LookCm = (HeadingCm * FMath::Cos(PitchRad) + UpCm * FMath::Sin(PitchRad)).GetSafeNormal();
		Heading = planet::normalized(PlanetUnreal::ToPlanetPosition(HeadingCm * 100.0));
		BodyHeading = planet::normalized(PlanetUnreal::ToPlanetPosition(BodyHeadingCm * 100.0));
		bBodyHeadingInitialized = true;
		CachedFacingYawDeltaRad = static_cast<float>(EyeYaw);
		SetActorRotation(FRotationMatrix::MakeFromXZ(BodyHeadingCm, UpCm).Rotator());
	}
	else
	{
		// "Up" changes as the character walks round the planet; the heading is kept level against it.
		Heading = planet::normalized(Heading - Up * planet::dot(Heading, Up));
		planet::Vec3d Side = planet::cross(Heading, Up);
		Heading = planet::normalized(Heading * FMath::Cos(Commands.YawRad) + Side * FMath::Sin(Commands.YawRad));
		Side = planet::cross(Heading, Up);
		PitchRad = FMath::Clamp(PitchRad + Commands.PitchRad, -1.5, 1.5);
		const planet::Vec3d Look = Heading * FMath::Cos(PitchRad) + Up * FMath::Sin(PitchRad);
		HeadingCm = PlanetUnreal::Direction(Heading);
		SideCm = PlanetUnreal::Direction(Side);
		LookCm = PlanetUnreal::Direction(Look);

		if (!bBodyHeadingInitialized)
		{
			BodyHeading = Heading;
			bBodyHeadingInitialized = true;
		}
		BodyHeading = planet::normalized(BodyHeading - Up * planet::dot(BodyHeading, Up));
		planet::Vec3d BodySideVec = planet::cross(BodyHeading, Up);
		const double ForwardDot = FMath::Clamp(planet::dot(Heading, BodyHeading), -1.0, 1.0);
		const double RightDot = planet::dot(Heading, BodySideVec);
		const double YawDeltaRad = FMath::Atan2(RightDot, ForwardDot);
		const FVector CurVel = GetVelocity();
		const double GroundSpeedCm = (CurVel - UpCm * FVector::DotProduct(CurVel, UpCm)).Size();
		const bool bForceBodyAlign = IsSurveying() || Courier.IsValid() || (MoveInputMag > 0.05) || (GroundSpeedCm > 15.0)
			|| bPlayerAiming || Commands.bFire || FlashSeconds > 0.0
			|| bPlayerCoverClaimActive || bPlayerSmartClaimActive || !FMath::IsNearlyZero(OrbitRad);
		const double DeadzoneRad = FMath::DegreesToRadians(static_cast<double>(TurnInPlaceDeadzoneDeg));

		// Hysteresis lets the torso finish a turn in a single fluid
		// movement instead of catching the edge of the dead band every
		// few frames and leaving the neck twisted when input stops.
		if (bForceBodyAlign || FMath::Abs(YawDeltaRad) < .062) { bSteppingTurn = false; }
		else if (FMath::Abs(YawDeltaRad) > DeadzoneRad) { bSteppingTurn = true; }

		if (bForceBodyAlign)
		{
			const double StepAlpha = FMath::Clamp(static_cast<double>(SafeDt) * 14.0, 0.0, 1.0);
			const double RotStep = (FMath::Abs(YawDeltaRad) < 0.015) ? YawDeltaRad : (YawDeltaRad * StepAlpha);
			BodyHeading = planet::normalized(BodyHeading * FMath::Cos(RotStep) + BodySideVec * FMath::Sin(RotStep));
		}
		else if (bSteppingTurn)
		{
			const double MaxTurnStep = 2.52 * static_cast<double>(SafeDt);
			const double RotStep = FMath::Clamp(YawDeltaRad * (1. - FMath::Exp(-6.4 * SafeDt)), -MaxTurnStep, MaxTurnStep);
			BodyHeading = planet::normalized(BodyHeading * FMath::Cos(RotStep) + BodySideVec * FMath::Sin(RotStep));
		}
		BodySideVec = planet::cross(BodyHeading, Up);
		BodyHeadingCm = PlanetUnreal::Direction(BodyHeading);
		BodySideCm = PlanetUnreal::Direction(BodySideVec);
		CachedFacingYawDeltaRad = static_cast<float>(YawDeltaRad);

		if (bAboard)
		{
			HeadingInShip = Ship->GetActorTransform().InverseTransformVectorNoScale(HeadingCm);
		}
		if (!bTraversalTickedThisFrame)
		{
			SetActorRotation(FRotationMatrix::MakeFromXZ(BodyHeadingCm, UpCm).Rotator());
		}
	}

	// The view: mode/shoulder toggles are processed in Tick; final camera placement runs post-movement
	// in CalcCamera() (TG_PostUpdateWork) strictly AFTER CharacterMovementComponent & physics settle.
	if (Commands.bSwapView)
	{
		SetFirstPerson(bThirdPerson);
	}
	else if (bThirdPerson != bLastThirdPerson)
	{
		SetFirstPerson(!bThirdPerson);
	}
	if (Commands.bSwapShoulder)
	{
		TargetShoulderSign = -TargetShoulderSign;
	}

	const double LandingDipCm = (LandRecoverySec > 0.0)
		? (-3.2 * FMath::Sin(FMath::Clamp(LandRecoverySec / 0.30, 0.0, 1.0) * UE_PI))
		: 0.0;
	const FVector CamPos1P = Location
		+ BodyHeadingCm * SmoothedEyeLocalCm.X
		+ BodySideCm * SmoothedEyeLocalCm.Y
		+ UpCm * (SmoothedEyeLocalCm.Z + LandingDipCm);
	const FVector HeadCm = CamPos1P;
	const bool bOrbitShowcase = !FMath::IsNearlyZero(OrbitRad);
	const FVector AimCm = (!bOrbitShowcase && ThirdPersonBlend01 > 0.5f && bCachedCameraValid && !CachedAimCm.IsNearlyZero())
		? CachedAimCm
		: LookCm; // where shots and the F key reach, from the head

	// 1st-person ADS sight alignment + subtle procedural breathing sway & recoil kickback.
	const bool bWantFirstPersonAds = bPlayerAiming && !bThirdPerson && ThirdPersonBlend01 < 0.25f;
	// (Let go, it was out of the picture within one frame, and its ghost stood in the grass for five more: the smoothing over several frames only knows that
	// something has gone from a place if it is still to be seen somewhere else. So it is lowered as fast as arms do it, and stays in view on its way.)
	static const bool bPriorLetGo = FParse::Param(FCommandLine::Get(), TEXT("PriorLetGo"));
	if (bWantFirstPersonAds || bPriorLetGo) { FirstPersonAdsAlpha = FMath::FInterpTo(FirstPersonAdsAlpha, bWantFirstPersonAds ? 1.0f : 0.0f, SafeDt, 14.0f); }
	else
	{
		// (Whoever wants something else from it, to run, to jump, to fire from the hip, to load or take another, does not wait for that.)
		const bool bHaste = bPlayerSprinting || Commands.bFire || Commands.bJump || Movement->IsFalling() || ReloadTimerSec > 0. || EquipTimerSec > 0. || UnequipTimerSec > 0.;
		FirstPersonAdsAlpha = FMath::FInterpConstantTo(FirstPersonAdsAlpha, 0.0f, SafeDt, bHaste ? 8.f : 3.33f);
	}
	UStaticMeshComponent* ActiveGunComp = (Item == ESpaceItem::Rifle)
		? Rifle.Get()
		: (Item == ESpaceItem::Pistol ? Pistol.Get() : nullptr);
	if (ActiveGunComp && FirstPersonAdsAlpha > 0.005f)
	{
		const bool bIsRifle = (Item == ESpaceItem::Rifle);
		// The middle of the rifle's sight window has to lie on the middle of the screen, where the shot goes (seen in pictures, not worked out);
		// SM_pistol v3 iron-sight notch sits at local Z=+10.6 cm above grip origin.
		const double SightForwardCm = bIsRifle ? 24.0 : 28.0;
		const double SightDropCm = bIsRifle ? 17.1 : 10.6;
		const double RecoilBackCm = static_cast<double>(WeaponRecoilKickAlpha) * (bIsRifle ? 2.6 : 1.8);
		const double RecoilPitchRad = FMath::DegreesToRadians(static_cast<double>(WeaponRecoilKickAlpha) * (bIsRifle ? 2.2 : 3.2));
		const double SwayLatCm = FMath::Sin(BreathClockSec * 1.45) * 0.28;
		const double SwayVertCm = FMath::Sin(BreathClockSec * 2.90 + 0.7) * 0.20;
		// Only decided here: it is put in place once the camera is, or whatever the arms do in between (each shot's kick) shows as a gap.
		AdsInView = FTransform(FRotator(FMath::RadiansToDegrees(RecoilPitchRad), 0., 0.), FVector(SightForwardCm - RecoilBackCm, SwayLatCm, SwayVertCm - SightDropCm));
		bAdsTransformApplied = true;
	}
	else if (bAdsTransformApplied)
	{
		if (Rifle && Item == ESpaceItem::Rifle)
		{
			Rifle->SetRelativeTransform(CachedRifleHandRelXf);
		}
		if (Pistol && Item == ESpaceItem::Pistol)
		{
			Pistol->SetRelativeTransform(CachedPistolHandRelXf);
		}
		bAdsTransformApplied = false;
	}

	{
		const double AimFwdDot = FVector::DotProduct(AimCm, BodyHeadingCm);
		const double AimRightDot = FVector::DotProduct(AimCm, BodySideCm);
		const double AimUpDot = FVector::DotProduct(AimCm, UpCm);
		const double AimHoriz = FMath::Sqrt(AimFwdDot * AimFwdDot + AimRightDot * AimRightDot);
		AimOffsetYawDegCached = FMath::Clamp(
			static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(AimRightDot, FMath::Max(AimFwdDot, 1.0e-4)))),
			-USpaceAnimInstance::AimOffsetYawLimitDeg,
			USpaceAnimInstance::AimOffsetYawLimitDeg);
		AimOffsetPitchDegCached = FMath::Clamp(
			static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(AimUpDot, FMath::Max(AimHoriz, 1.0e-4)))),
			USpaceAnimInstance::AimOffsetPitchMinDeg,
			USpaceAnimInstance::AimOffsetPitchMaxDeg);
	}

	if (Courier) { FSpaceCourierTransfer::Animate(*this,DeltaSeconds); }
	const FItemSpec& InHand = Items[static_cast<int32>(Item)];
	if (USpaceAnimInstance* Pose = Animation())
	{
		Pose->bIsPlayerControlled = true;
		const FVector Velocity = (bPlayerSmartClaimActive || bTraversalTickedThisFrame) ? FVector::ZeroVector : GetVelocity();
		Pose->GroundVelocity = FVector2D(FVector::DotProduct(Velocity, BodyHeadingCm), FVector::DotProduct(Velocity, BodySideCm)) * 0.01;
		Pose->bInAir = (bPlayerSmartClaimActive || bTraversalTickedThisFrame) ? false : Movement->IsFalling();
		Pose->AimPitchRad = static_cast<float>(PitchRad);
		Pose->Bridge.Respiration.Advance(DeltaSeconds,Pose->GroundVelocity.Size()*100.,101u,
			!Pose->bInAir && !bSeatedSmartSlot && !bTraversalTickedThisFrame);
		Pose->Stance = InHand.Stance;
		if (bSeatedSmartSlot)
		{
			Pose->HeadYawRad = static_cast<float>(SeatedFreelookYawRad);
			Pose->HeadPitchRad = static_cast<float>(SeatedFreelookPitchRad);
		}
		else
		{
			Pose->HeadYawRad = FMath::Clamp(CachedFacingYawDeltaRad, -1.2f, 1.2f);
			Pose->HeadPitchRad = static_cast<float>(FMath::Clamp(PitchRad, -0.7, 0.85));
		}
		SyncSmartObjectAnimBridge(Pose, UpCm, BodySideCm, Pose->GroundVelocity);
		FSpaceCourierTransfer::SyncPose(*this,*Pose);
		if (PanelStroke.Active() || Pose->Panel.Touch.Weight>0.) { TickPanel(*Pose,DeltaSeconds); }
		if (bTraversalTickedThisFrame)
		{
			Pose->SetTraversalSnapshot(TraversalSnapThisFrame);
		}
		// In third person both eyes follow the player's view, with the
		// shoulders free to move through the gait or a seated turn.
		Pose->Bridge.Attention = bMetaHumanBody && (bThirdPerson || ThirdPersonBlend01 > .05f) &&
			!bTraversalTickedThisFrame && !bPlayerAiming && InHand.Stance == ESpaceStance::Unarmed
			? .86f : 0.f;
		if (bSeatedSmartSlot || Pose->Bridge.Attention > 0.f)
		{
			Pose->Bridge.LookAtWorldCm = IsSurveying() && Scanner
				? FMath::Lerp(HeadCm + LookCm * 40., Scanner->GetComponentLocation(), SurveyProgress() > 0. ? .28 : .86)
				: HeadCm + LookCm * (bSeatedSmartSlot ? 240. : 540.);
			if (Pose->Panel.Touch.Weight>0.)
			{
				Pose->Bridge.LookAtWorldCm = FMath::Lerp(Pose->Bridge.LookAtWorldCm,
					Pose->Panel.Glass.GetLocation(),Pose->Panel.Touch.Weight);
			}
			Pose->Bridge.bHasLookAtTarget = true;
		}
		else
		{
			// On-foot player head tracks player camera aim/look cleanly (zero autonomous NPC look-around).
			Pose->Bridge.bHasLookAtTarget = false;
		}
		// Drive MetaHuman RigLogic facial expressions & natural blinking when visible in 3rd-person view.
		if (bMetaHumanBody && (bThirdPerson || ThirdPersonBlend01 > 0.05f))
		{
			const FVector ViewerCamPos = bCachedCameraValid
				? CachedCamPosCm
				: (Eye ? Eye->GetComponentLocation() : HeadCm);
			Pose->Bridge.ViewerDistanceCm = static_cast<float>(FVector::Dist(ViewerCamPos, HeadCm));
			Pose->Bridge.Mood = (bPlayerAiming || FlashSeconds > 0.0)
				? ESpaceConversationMood::Defensive
				: ESpaceConversationMood::Neutral;
			Pose->Bridge.FacialWeights.BrowFurrow = bPlayerAiming ? 0.35f : 0.0f;
			// Hearing a nearby speaker does not animate the listener's jaw.
			Pose->Bridge.bIsSpeaking = false;
			SpaceMetaHuman::UpdateFaceLodAndRigLogic(this, Pose->Bridge, /*ActiveNearFaceCount=*/0);
		}
	}

	if (bGroundFound && !bPlayerSmartClaimActive && !bTraversalTickedThisFrame && !TraversalController.IsActive())
	{
		double MoveCapCmPerSec = bPlayerSprinting ? RunCmPerS : Commands.bWalk ? 156. : WalkCmPerS;
		if (Carried != nullptr)
		{
			MoveCapCmPerSec = 110.0;
		}
		else if (IsInTacticalCover())
		{
			MoveCapCmPerSec = IsInLowCover() ? 90.0 : 105.0;
		}
		else if (bManualCrouch)
		{
			MoveCapCmPerSec = 155.0;
		}
		else if (bPlayerAiming)
		{
			MoveCapCmPerSec = (Item == ESpaceItem::Pistol) ? 135.0 : 125.0;
		}
		if (LandRecoverySec > 0.0)
		{
			MoveCapCmPerSec *= 0.78;
		}
		Movement->MaxWalkSpeed = static_cast<float>(MoveCapCmPerSec);
		// Out of a sprint nobody stands within a tenth of a second: they run out over a long step (SpacePlayerStride::FRunOut), unless the player wants
		// anything else, or something is in the way, or the ground ends there.
		static const bool bPriorRunOut = FParse::Param(FCommandLine::Get(), TEXT("PriorRunOut"));
		const double Runs = FVector::VectorPlaneProject(Movement->Velocity, GetActorUpVector()).Size();
		const bool bPushes = FMath::Abs(Commands.Forward)+FMath::Abs(Commands.Right) >= .05;
		const bool bLetGo = !bPriorRunOut && !bPushes && !Commands.bJump && !Commands.bUse && !Commands.bMelee && !Commands.bToggleCrouch && !Commands.bToggleCover
			&& !bManualCrouch && !bPlayerAiming && !Commands.bAim && !Carried && !IsInTacticalCover() && Movement->IsMovingOnGround();
		if (!bLetGo || Runs < 8.) { RunOutA = 0.; }
		// (Nor out of a jog: one step more, 40 cm at most (60 took .37 s: whoever lets go wants to stand). They stood within a hand's breadth.)
		else if (static const bool bPriorJogOut = FParse::Param(FCommandLine::Get(), TEXT("PriorJogOut")); !bRunOutSpent && Runs > (bPriorJogOut ? 456. : 240.))
		{
			USpaceAnimInstance* Shown = GetMesh() ? Cast<USpaceAnimInstance>(GetMesh()->GetAnimInstance()) : nullptr;
			if (const double Way = Shown ? Shown->RunOutCm(Runs) : 0.; Way > 1.) { RunOutA = Runs*Runs/(2.*Way); }
		}
		bRunOutSpent = !bPushes; // (once each time they let go: what ended it early stays ended)
		if (RunOutA > 0. && !RunOutClear(RunOutToGoCm())) { RunOutA = 0.; }
		Movement->BrakingFrictionFactor = RunOutA > 0. ? 0.f : 2.f;
		Movement->BrakingDecelerationWalking = RunOutA > 0. ? static_cast<float>(RunOutA) : 1400.f;
		AddMovementInput(HeadingCm, static_cast<float>(Commands.Forward));
		AddMovementInput(SideCm, static_cast<float>(Commands.Right));
		// (Whoever pushes on along the ramp and does not get in is taken over what holds them.)
		static FSpaceRampHelp RampHelp;
		RampHelp.Tick(*this, Ship, HeadingCm * Commands.Forward + SideCm * Commands.Right, DeltaSeconds);
		if (Commands.bJump)
		{
			Jump();
		}
		else
		{
			StopJumping();
		}

		// Whatever else happens, never end up under the ground (unless standing on a built site floor
		// or riding a subterranean elevator shaft such as a Deep Mine lift).
		if (!bOnDeck && FeetAboveGroundM() < -1.0)
		{
			bool bOnSiteStructure = Movement->IsMovingOnGround();
			if (!bOnSiteStructure)
			{
				FHitResult FloorHit;
				FCollisionQueryParams FloorQuery(FName(TEXT("UndergroundSiteCheck")), false, this);
				if (GetWorld()->LineTraceSingleByChannel(FloorHit, Location, Location - UpCm * 600.0, ECC_Visibility, FloorQuery)
					&& Cast<ASpaceSite>(FloorHit.GetActor()) != nullptr)
				{
					bOnSiteStructure = true;
				}
			}
			if (!bOnSiteStructure)
			{
				for (TActorIterator<ASpaceSite> It(GetWorld()); It; ++It)
				{
					if (!It->IsHidden() && It->IsInsideElevator(Location))
					{
						bOnSiteStructure = true;
						break;
					}
				}
			}
			if (!bOnSiteStructure)
			{
				for (TActorIterator<ASpaceShip> It(GetWorld()); It; ++It)
				{
					if (!It->IsHidden() && (It->IsInCabin(Location) || It->IsInsideShipElevator(Location)))
					{
						bOnSiteStructure = true;
						break;
					}
				}
			}
			if (!bOnSiteStructure)
			{
				SetActorLocation(Planet->FromPlanetM(Up * (Terrain.radiusM() + Terrain.heightAt(Up) + HalfHeightCm * 0.01 + 0.2)));
				Movement->StopMovementImmediately();
			}
		}
	}

	FlashSeconds -= DeltaSeconds;
	if (FlashSeconds <= 0.0)
	{
		MuzzleFlash->SetIntensity(0.f);
		if (Tracer)
		{
			Tracer->SetVisibility(false);
		}
	}
	// Hurt mends by itself, once out of the fight a few seconds.
	HurtClock += DeltaSeconds;
	if (HurtClock > 6.0 && Health > 0.0)
	{
		Health = FMath::Min(100.0, Health + 9.0 * DeltaSeconds);
	}
	FireCooldown -= DeltaSeconds;
	const bool bPulled = Commands.bFire && (InHand.bAutomatic || !bTriggerWasHeld);
	bTriggerWasHeld = Commands.bFire;
	if (bPulled && InHand.Mesh && FireCooldown <= 0.0 && !Carried && !TraversalController.IsActive()
		&& ReloadTimerSec <= 0.0 && EquipTimerSec <= 0.0 && UnequipTimerSec <= 0.0)
	{
		if (Rounds > 0)
		{
			--Rounds;
			Fire(HeadCm, AimCm);
			FireCooldown = InHand.ShotSeconds;
			if (Rounds <= 0 && HasChargePackInBelt())
			{
				StartReload();
			}
		}
		else if (StartReload())
		{
			FireCooldown = 0.25;
		}
		else
		{
			FireCooldown = 0.6;
			if (USpaceAnimInstance* DryPose = Animation())
			{
				DryPose->DryFire();
			}
			Hear(TEXT(""), TEXT("Out of charge packs."));
		}
	}
	else if ((Commands.bMelee || (bPulled && Item == ESpaceItem::Hands))
		&& !Carried && !bPlayerSmartClaimActive && !TraversalController.IsActive() && MeleeCooldownSec <= 0.0)
	{
		TriggerPlayerMeleeStrike();
	}

	FindFocus(HeadCm, AimCm);
	if (Commands.bUse && !bConsumedSmartExit)
	{
		if (Courier)
		{
			FSpaceCourierTransfer::Use(*this,Commands.bRun);
		}
		else if (Carried)
		{
			// Put it down with a push, and take back whatever was in hand before.
			Carried->SetCarried(false);
			Carried->Body()->SetPhysicsLinearVelocity(GetVelocity() + AimCm * 450.0);
			Carried = nullptr;
			Hold(ItemBeforeCarrying);
		}
		else if (USpaceDiegeticScreenComponent* ActiveScreen = FocusedScreen.Get())
		{
			FString ClickedBtnId;
			const FVector2D Contact = FocusedScreenUV;
			// Selection updates the live display immediately. Remember the
			// action before the next floor or door state replaces its label.
			const FString LiftReceipt=ActiveScreen->LiftAction(true);
			if (ActiveScreen->ClickAtUV(Contact, &ClickedBtnId) && !ClickedBtnId.IsEmpty())
			{
				if (IsValid(ActiveScreen)) { PressPanel(*ActiveScreen,Contact); }
				if (!LiftReceipt.IsEmpty())
				{
					if (TouchedPanel.Get()==ActiveScreen && PanelStroke.Active()) { Prompt.Reset(); }
					Hear(TEXT("LIFT"), LiftReceipt);
				}
				else { Hear(TEXT("TERMINAL"), FString::Printf(TEXT("Activated %s"), *ClickedBtnId)); }
			}
		}
		else if (ISpaceInteractable* Thing = Cast<ISpaceInteractable>(Focus))
		{
			const ASpaceShip* InteractedShip = Cast<ASpaceShip>(Focus);
			const FString UsedPrompt = Prompt;
			Thing->Interact(*this);
			if (InteractedShip && IsHidden())
			{
				ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/false);
				ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
				Prompt.Reset();
				return; // seated at helm or turret: the ship has the controls now
			}
			if (InteractedShip && bSeatedInShip)
			{
				ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/false);
				ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
				Prompt.Reset();
				return; // visibly seated MetaHuman pilot or turret gunner: the ship has the controls now
			}
			if (UsedPrompt.StartsWith(TEXT("ELEVATOR -> ")) || UsedPrompt.StartsWith(TEXT("CALL ELEVATOR -> ")))
			{
				Hear(TEXT("ELEVATOR"), UsedPrompt);
			}
		}
		else if (FocusedSmartSite.IsValid())
		{
			TryBeginPlayerSmartObjectInteract();
		}
	}
	if (Carried && !Courier)
	{
		Carried->SetActorLocationAndRotation(ComputeCarriedCrateLocationCm(HeadCm, BodyHeadingCm, UpCm), GetActorRotation());
	}

	// Keep Eye fresh only when another camera is the active ViewTarget (cutscenes/headless tests);
	// when this character IS the ViewTarget, APlayerCameraManager calls CalcCamera() in TG_PostUpdateWork
	// strictly AFTER CharacterMovementComponent & physics have settled for the frame.
	const APlayerController* ActivePC = Cast<APlayerController>(GetController());
	const bool bIsActiveViewTarget = (ActivePC != nullptr && ActivePC->GetViewTarget() == this);
	if (!bIsActiveViewTarget)
	{
		UpdatePlayerCamera(DeltaSeconds, /*bSnapImmediate=*/false);
	}
}

bool ASpaceCharacter::RunOutClear(const double Way) const
{
	const UWorld* World = GetWorld();
	const FVector Up = GetActorUpVector(), Dir = FVector::VectorPlaneProject(GetVelocity(), Up).GetSafeNormal();
	if (!World || Dir.IsNearlyZero()) { return false; }
	const double Wide = GetCapsuleComponent()->GetScaledCapsuleRadius();
	const FVector Feet = GetActorLocation()-Up*GetCapsuleComponent()->GetScaledCapsuleHalfHeight(), Side = FVector::CrossProduct(Up, Dir);
	FCollisionQueryParams Query(FName(TEXT("RunOut")), false, this);
	double High[3] = {0., 0., 0.};
	FVector Chest = Feet+Up*95.;
	for (double Far = 0.;;)
	{
		Far = FMath::Min(Far+25., Way+Wide+12.);
		double Middle = 0.;
		for (int32 I = 0; I < 3; ++I)
		{
			const FVector At = Feet+Dir*Far+Side*((I-1)*.7*Wide)+Up*High[I];
			FHitResult Hit;
			// (No further down or up than they would step while walking.)
			if (!World->LineTraceSingleByChannel(Hit, At+Up*70., At-Up*45., ECC_Pawn, Query)) { return false; }
			const double Rise = FVector::DotProduct(Hit.ImpactPoint-At, Up);
			if (Hit.bStartPenetrating || Rise > 45.) { return false; }
			High[I] += Rise; Middle += High[I]/3.;
		}
		const FVector Next = Feet+Dir*Far+Up*(Middle+95.);
		if (World->SweepTestByChannel(Chest, Next, FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(.8*Wide), Query)) { return false; }
		Chest = Next;
		if (Far >= Way+Wide+12.) { break; }
	}
	for (TActorIterator<ASpaceNpc> It(World); It; ++It)
	{
		if (It->IsHidden()) { continue; }
		const FVector Gap = It->GetActorLocation()-GetActorLocation();
		const double On = FMath::Clamp(Gap.Dot(Dir), 0., Way);
		if (FMath::Abs(Gap.Dot(Up)) < 170. && FVector::VectorPlaneProject(Gap-Dir*On, Up).Size() < Wide+34.) { return false; }
	}
	return true;
}

void ASpaceCharacter::UpdatePlayerCamera(const float DeltaTime, const bool bSnapImmediate)
{
	if (bRiding || bSeatedInShip || !Planet || !Eye)
	{
		return;
	}
	if (!bSnapImmediate && bCachedCameraValid && LastCameraUpdateFrame == GFrameCounter)
	{
		return;
	}
	LastCameraUpdateFrame = GFrameCounter;

	const float SafeDt = bSnapImmediate ? 0.0f : FMath::Clamp(DeltaTime, 0.0f, 0.05f);
	const FVector PostMoveLoc = GetActorLocation();
	const double HalfHeightCm = GetCapsuleComponent()
		? static_cast<double>(GetCapsuleComponent()->GetScaledCapsuleHalfHeight())
		: static_cast<double>(StandingCapsuleHalfHeightCm);
	const bool bAboardNow = bAboard && IsValid(Ship);
	const FVector UpCm = WalkUpAt(PostMoveLoc);

	// Derive orthonormal post-movement aim & body bases against true post-movement UpCm.
	FVector HeadingCm = FVector::ForwardVector;
	if (bAboardNow)
	{
		const FVector ShipFwdWorld = Ship->GetActorTransform().TransformVectorNoScale(HeadingInShip);
		HeadingCm = (ShipFwdWorld - UpCm * FVector::DotProduct(ShipFwdWorld, UpCm))
			.GetSafeNormal(UE_SMALL_NUMBER, Ship->GetActorForwardVector());
	}
	else
	{
		const FVector RawHeadingCm = PlanetUnreal::Direction(Heading);
		HeadingCm = (RawHeadingCm - UpCm * FVector::DotProduct(RawHeadingCm, UpCm))
			.GetSafeNormal(UE_SMALL_NUMBER, GetActorForwardVector());
	}
	const FVector SideCm = FVector::CrossProduct(UpCm, HeadingCm).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);

	const FVector RawBodyHeadingCm = bBodyHeadingInitialized ? PlanetUnreal::Direction(BodyHeading) : HeadingCm;
	const FVector BodyHeadingCm = (RawBodyHeadingCm - UpCm * FVector::DotProduct(RawBodyHeadingCm, UpCm))
		.GetSafeNormal(UE_SMALL_NUMBER, HeadingCm);
	const FVector BodySideCm = FVector::CrossProduct(UpCm, BodyHeadingCm).GetSafeNormal(UE_SMALL_NUMBER, SideCm);
	const FVector LookCm = (HeadingCm * FMath::Cos(PitchRad) + UpCm * FMath::Sin(PitchRad)).GetSafeNormal(UE_SMALL_NUMBER, HeadingCm);

	// Vertical step-up Z damping (planet-radial): absorbs sudden CharacterMovement MaxStepHeight pops
	// in both 1P and 3P without introducing any horizontal velocity lag.
	const FVector CurLocalShipCm = bAboardNow
		? Ship->GetActorTransform().InverseTransformPosition(PostMoveLoc)
		: FVector::ZeroVector;
	const bool bTeleported = !bCamAnchorInitialized
		|| bSnapImmediate
		|| (bAboardNow != bLastCamAboard)
		|| (bAboardNow
			? (FVector::DistSquared(CurLocalShipCm, LastCamActorLocalShipCm) > (180.0 * 180.0))
			: (FVector::DistSquared(PostMoveLoc, LastCamActorLocWorldCm) > (180.0 * 180.0)));
	if (bTeleported)
	{
		SmoothedStepUpOffsetCm = 0.0;
		StepView = {};
		bCamAnchorInitialized = true;
		bThirdPersonAnchorInitialized = false;
		bRoofHysteresisInitialized = false;
		BoomUnblockHoldSec = 0.0;
	}
	else if (SafeDt > 0.0f)
	{
		const double StepDeltaZ = bAboardNow
			? (CurLocalShipCm.Z - LastCamActorLocalShipCm.Z)
			: FVector::DotProduct(PostMoveLoc - LastCamActorLocWorldCm, UpCm);
		const UCharacterMovementComponent* MoveComp = GetCharacterMovement();
		const bool bGrounded = MoveComp && MoveComp->IsMovingOnGround()
			&& !bPlayerSmartClaimActive
			&& !TraversalController.IsActive();
		if (SpacePlayerStride::Enabled())
		{
			const USpaceAnimInstance* Pose = Animation();
			const bool bGrade = Pose && Pose->FootingFrame==GFrameCounter;
			const double Speed = FVector::VectorPlaneProject(GetVelocity(),UpCm).Size();
			if (bGrounded)
			{
				SmoothedStepUpOffsetCm = StepView.Follow(DeltaTime,SmoothedStepUpOffsetCm,StepDeltaZ,
					bGrade ? Pose->FootingCenterCm : 0., bGrade ? Pose->FootingRiseCmPerSec : 0.);
			}
			else
			{
				StepView.Velocity = 0.;
				SmoothedStepUpOffsetCm *= FMath::Exp(-18.*SafeDt);
			}
			StepView.Balance(DeltaTime,Speed,bGrounded && !bThirdPerson && !bPlayerAiming && !Courier
				&& !Carried && Item==ESpaceItem::Hands && !IsSurveying());
		}
		else if (bGrounded)
		{
			SmoothedStepUpOffsetCm = FMath::Clamp(SmoothedStepUpOffsetCm - StepDeltaZ, -55.0, 55.0);
			SmoothedStepUpOffsetCm = FMath::FInterpTo(SmoothedStepUpOffsetCm, 0.0, static_cast<double>(SafeDt), 14.0);
		}
		else
		{
			SmoothedStepUpOffsetCm = FMath::FInterpTo(SmoothedStepUpOffsetCm, 0.0, static_cast<double>(SafeDt), 18.0);
		}
	}
	LastCamActorLocWorldCm = PostMoveLoc;
	LastCamActorLocalShipCm = CurLocalShipCm;
	bLastCamAboard = bAboardNow;

	const FVector StabilizedAnchorCm = PostMoveLoc + UpCm * SmoothedStepUpOffsetCm;

	BlendedShoulderSign = bSnapImmediate
		? TargetShoulderSign
		: FMath::FInterpTo(BlendedShoulderSign, TargetShoulderSign, SafeDt, 10.0f);

	const bool bOrbitShowcase = !FMath::IsNearlyZero(OrbitRad);
	if (bOrbitShowcase && bThirdPerson)
	{
		ThirdPersonBlend01 = 1.0f;
	}
	else if (bSnapImmediate)
	{
		ThirdPersonBlend01 = bThirdPerson ? 1.0f : 0.0f;
	}
	else
	{
		ThirdPersonBlend01 = StepViewBlendAlpha(ThirdPersonBlend01, bThirdPerson, SafeDt);
	}

	// Stabilized 1P eye height anchored cleanly to post-movement capsule (zero head-bone walk/sprint bob).
	const double CapsuleDeltaFromStandingCm = HalfHeightCm - static_cast<double>(StandingCapsuleHalfHeightCm);
	double TargetEyeZCm = EyeAt.Z + CapsuleDeltaFromStandingCm;
	double TargetEyeForwardCm = EyeAt.X, EyeFollow = 12.;
	TOptional<FVector2D> OwnEyeCm; // bent over a load: where their own eyes are, forward and up
	if (CapsuleDeltaFromStandingCm<-.25 && bMetaHumanBody && !bPlayerSmartClaimActive && !bPlayerCoverClaimActive
		&& !TraversalController.IsActive() && !Courier && !Carried && !IsDown() && !Refreshment.bOut
		&& Item==ESpaceItem::Hands && !IsSurveying() && SpacePlayerCrouch::Enabled())
	{
		TargetEyeForwardCm += SpacePlayerCrouch::EyeOffset(-CapsuleDeltaFromStandingCm,
			StandingCapsuleHalfHeightCm-LowCoverCapsuleHalfHeightCm);
	}
	if (Courier)
	{
		static const bool bPriorEye = FParse::Param(FCommandLine::Get(), TEXT("PriorHeadView"));
		const auto& Act = Courier->Motion();
		if (bMetaHumanBody && GetMesh() && !HeadRestCm.IsZero())
		{
			// (The body faces +Y in its own axes.)
			const FVector Gone = GetMesh()->GetSocketTransform(FName(TEXT("head")), RTS_Component).GetLocation() - HeadRestCm;
			const double Share = SpaceHeadView::WithHead(Act.Bend, wyvern::courier::IsRack(Courier->Step()) ? Act.Reach : 0.);
			if (Share >= 1.) { OwnEyeCm = FVector2D(EyeAt.X + Gone.Y, EyeAt.Z + Gone.Z); }
			if (!bPriorEye) { TargetEyeZCm += Gone.Z*Share; TargetEyeForwardCm += Gone.Y*Share; EyeFollow = SpaceHeadView::FollowPerSec; }
		}
		if (bPriorEye || !bMetaHumanBody || HeadRestCm.IsZero())
		{
			TargetEyeZCm -= 46.*Act.Bend;
			TargetEyeForwardCm += 17.*Act.Bend;
		}
	}
	if (bPlayerSmartClaimActive && BenchMove.Active())
	{
		const auto Phase = BenchPose();
		const double Cushion = (ActivePlayerSmartClaim.SeatHipWorldCm-ActivePlayerSmartClaim.EntryStandWorldCm).Dot(UpCm);
		TargetEyeZCm += (Cushion-88.)*Phase.Contact - 13.*Phase.Lean;
		TargetEyeForwardCm += 4.*Phase.Contact + 31.*Phase.Lean;
	}
	else if (bPlayerSmartClaimActive && ActivePlayerSmartClaim.bHasSeatHip)
	{
		TargetEyeZCm = FMath::Clamp(EyeAt.Z - 42.0, 26.0, 52.0);
		TargetEyeForwardCm = EyeAt.X + 4.0;
	}
	const FVector RawEyeLocal(TargetEyeForwardCm, 0.0, TargetEyeZCm);
	if (!bEyeSpringInitialized || bSnapImmediate || FVector::DistSquared(SmoothedEyeLocalCm, RawEyeLocal) > (120.0 * 120.0))
	{
		SmoothedEyeLocalCm = RawEyeLocal;
		bEyeSpringInitialized = true;
	}
	else if (SafeDt > 0.0f)
	{
		SmoothedEyeLocalCm.X = FMath::FInterpTo(SmoothedEyeLocalCm.X, RawEyeLocal.X, static_cast<double>(SafeDt), EyeFollow);
		SmoothedEyeLocalCm.Y = FMath::FInterpTo(SmoothedEyeLocalCm.Y, RawEyeLocal.Y, static_cast<double>(SafeDt), EyeFollow);
		SmoothedEyeLocalCm.Z = FMath::FInterpTo(SmoothedEyeLocalCm.Z, RawEyeLocal.Z, static_cast<double>(SafeDt), EyeFollow);
	}
	if (OwnEyeCm && Courier) { Courier->EyeGapCm = FMath::Max(Courier->EyeGapCm, FVector2D::Distance(FVector2D(SmoothedEyeLocalCm.X, SmoothedEyeLocalCm.Z), *OwnEyeCm)); }
	const double LandingDipCm = (LandRecoverySec > 0.0)
		? (-3.2 * FMath::Sin(FMath::Clamp(LandRecoverySec / 0.30, 0.0, 1.0) * UE_PI))
		: 0.0;
	const FVector CamPos1P = StabilizedAnchorCm
		+ BodyHeadingCm * (SmoothedEyeLocalCm.X + StepView.Forward)
		+ BodySideCm * SmoothedEyeLocalCm.Y
		+ UpCm * (SmoothedEyeLocalCm.Z + LandingDipCm + StepView.Dip);
	const FRotator CamRot1P = FRotationMatrix::MakeFromXZ(LookCm, UpCm).Rotator();
	const FVector HeadCm = CamPos1P;
	FVector AimCm = LookCm;

	// 3P damped collision spring arm with critically-damped pivot follow, hysteretic roof check & ECC_Camera sweep.
	FVector CamPos3P = CamPos1P;
	FRotator CamRot3P = CamRot1P;
	if (ThirdPersonBlend01 > 0.001f || bThirdPerson)
	{
		FCollisionQueryParams Query(FName(TEXT("Boom")), false, this);
		TArray<AActor*> AttachedActors;
		GetAttachedActors(AttachedActors);
		Query.AddIgnoredActors(AttachedActors);
		if (Carried)
		{
			Query.AddIgnoredActor(Carried);
		}

		bool bIndoorOrAboard = bAboardNow || bPlayerSmartClaimActive;
		if (!bIndoorOrAboard && !bOrbitShowcase && GetWorld())
		{
			FHitResult RoofHit;
			const bool bRawRoofHit = GetWorld()->LineTraceSingleByChannel(
				RoofHit, HeadCm, HeadCm + UpCm * 450.0, ECC_WorldStatic, Query);
			if (!bRoofHysteresisInitialized || bSnapImmediate)
			{
				bHystereticRoofAbove = bRawRoofHit;
				RoofHysteresisTimerSec = 0.0;
				bRoofHysteresisInitialized = true;
			}
			else if (bRawRoofHit != bHystereticRoofAbove)
			{
				RoofHysteresisTimerSec += static_cast<double>(SafeDt);
				if (RoofHysteresisTimerSec >= 0.28)
				{
					bHystereticRoofAbove = bRawRoofHit;
					RoofHysteresisTimerSec = 0.0;
				}
			}
			else
			{
				RoofHysteresisTimerSec = 0.0;
			}
			bIndoorOrAboard = bHystereticRoofAbove;
		}
		else
		{
			bHystereticRoofAbove = bIndoorOrAboard;
			RoofHysteresisTimerSec = 0.0;
			bRoofHysteresisInitialized = true;
		}

		const double TargetBoomCm = ComputeContextBoomDistanceCm(bPlayerAiming, bIndoorOrAboard, bOrbitShowcase, BoomCm);
		const FVector Level = HeadingCm * FMath::Cos(OrbitRad) + SideCm * FMath::Sin(OrbitRad);
		const double Tilt = !bOrbitShowcase ? PitchRad : -0.12;
		const FVector ViewCm = Level * FMath::Cos(Tilt) + UpCm * FMath::Sin(Tilt);
		const double TargetShoulderHeightCm = FMath::Clamp(HalfHeightCm - 26.0, 36.0, 62.0);
		if (!bThirdPersonPivotInitialized || bSnapImmediate)
		{
			SmoothedThirdPersonPivotZCm = TargetShoulderHeightCm;
			bThirdPersonPivotInitialized = true;
		}
		else if (SafeDt > 0.0f)
		{
			SmoothedThirdPersonPivotZCm = FMath::FInterpTo(SmoothedThirdPersonPivotZCm, TargetShoulderHeightCm, static_cast<double>(SafeDt), 12.0);
		}

		// Anchor 3P directly to the post-movement, step-up-smoothed character pivot (zero horizontal
		// spring lag or dt-coupled discretization jitter while keeping vertical step-up damping active).
		SmoothedThirdPersonAnchorCm = bAboardNow
			? Ship->GetActorTransform().InverseTransformPosition(StabilizedAnchorCm)
			: StabilizedAnchorCm;
		SmoothedThirdPersonAnchorVelCm = FVector::ZeroVector;
		bThirdPersonAnchorInitialized = true;
		const FVector ThirdPersonBaseCm = StabilizedAnchorCm;

		const double ShoulderLatCm = !bOrbitShowcase ? (42.0 * static_cast<double>(BlendedShoulderSign)) : 0.0;
		const FVector Shoulder = ThirdPersonBaseCm + UpCm * SmoothedThirdPersonPivotZCm + SideCm * ShoulderLatCm;
		const FVector DesiredFrom = Shoulder - ViewCm * TargetBoomCm;
		FHitResult Blocked;
		// Sweep on ECC_Camera (ignores Pawns, foliage, and visibility-only props while colliding cleanly with terrain, buildings & ship hulls).
		const bool bHitObstacle = GetWorld() && GetWorld()->SweepSingleByChannel(
			Blocked, Shoulder, DesiredFrom, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(14.f), Query);
		const double HitDistCm = bHitObstacle ? FVector::Dist(Shoulder, Blocked.Location) : TargetBoomCm;
		if (bOrbitShowcase || bSnapImmediate)
		{
			CurrentBoomCm = bHitObstacle ? HitDistCm : TargetBoomCm;
			LastBlockedBoomCm = CurrentBoomCm;
			BoomUnblockHoldSec = 0.0;
		}
		else
		{
			bool bEffectiveBlocked = bHitObstacle;
			double EffectiveHitCm = HitDistCm;
			if (bHitObstacle)
			{
				LastBlockedBoomCm = HitDistCm;
				BoomUnblockHoldSec = 0.18;
			}
			else if (BoomUnblockHoldSec > 0.0)
			{
				BoomUnblockHoldSec = FMath::Max(0.0, BoomUnblockHoldSec - static_cast<double>(SafeDt));
				if (LastBlockedBoomCm < TargetBoomCm)
				{
					bEffectiveBlocked = true;
					EffectiveHitCm = LastBlockedBoomCm;
				}
			}
			CurrentBoomCm = StepDampedBoomLengthCm(CurrentBoomCm, TargetBoomCm, EffectiveHitCm, bEffectiveBlocked, SafeDt);
		}
		CamPos3P = Shoulder - ViewCm * CurrentBoomCm;
		CamRot3P = FRotationMatrix::MakeFromXZ(ViewCm, UpCm).Rotator();
		if (!bOrbitShowcase && ThirdPersonBlend01 > 0.5f && GetWorld())
		{
			// The dot on screen is on the camera's line, not the head's: aim the head at what it covers.
			FHitResult Seen;
			const FVector Far = CamPos3P + ViewCm * ShotReachCm;
			const bool bSeen = GetWorld()->LineTraceSingleByChannel(Seen, CamPos3P + ViewCm * (CurrentBoomCm + 60.0), Far, ECC_Visibility, Query);
			AimCm = ((bSeen ? Seen.ImpactPoint : Far) - HeadCm).GetSafeNormal();
		}
	}

	const float SmoothViewAlpha = FMath::SmoothStep(0.0f, 1.0f, ThirdPersonBlend01);
	const FVector FinalCamPos = FMath::Lerp(CamPos1P, CamPos3P, static_cast<double>(SmoothViewAlpha));
	if (bHeadDue && SpaceHeadView::MayChange(!bThirdPerson, FVector::Dist(FinalCamPos, CamPos1P), ThirdPersonBlend01))
	{
		SetPilotHeadHidden(!bThirdPerson);
		if (!bThirdPerson) { CutView(); } // (it filled the picture the frame before)
	}
	const FRotator FinalCamRot = FQuat::Slerp(CamRot1P.Quaternion(), CamRot3P.Quaternion(), static_cast<double>(SmoothViewAlpha)).GetNormalized().Rotator();

	// Smooth FOV blend (base FOV -> ADS -15 deg, sprint +6 deg).
	const float BaseFovDeg = static_cast<float>(FSpaceOptions::Get().View);
	const float TargetFovDeg = ComputeTargetFovDeg(BaseFovDeg, bPlayerAiming, bPlayerSprinting);
	if (!bFovInitialized || bSnapImmediate)
	{
		CurrentFovDeg = TargetFovDeg;
		bFovInitialized = true;
	}
	else if (SafeDt > 0.0f)
	{
		CurrentFovDeg = FMath::FInterpTo(CurrentFovDeg, TargetFovDeg, SafeDt, 10.0f);
	}

	Eye->SetWorldLocationAndRotation(FinalCamPos, FinalCamRot);
	Eye->SetFieldOfView(CurrentFovDeg);
	if (bAdsTransformApplied && FirstPersonAdsAlpha > 0.005f)
	{
		UStaticMeshComponent* Gun = Item == ESpaceItem::Rifle ? Rifle.Get() : Item == ESpaceItem::Pistol ? Pistol.Get() : nullptr;
		if (Gun)
		{
			// (The hand carries it up and it leaves the hand only for the last of the way: going ahead of the hand, it was out of it for the first frames.)
			static const bool bPriorHand = FParse::Param(FCommandLine::Get(), TEXT("PriorOwnGun"));
			const double Share = bPriorHand ? FirstPersonAdsAlpha : FMath::Pow(static_cast<double>(FirstPersonAdsAlpha), 4.);
			const double Round = bPriorHand ? Share : 1.-FMath::Square(1.-FirstPersonAdsAlpha); // (its place waits for the hand, its line does not)
			const FTransform Base = Item == ESpaceItem::Rifle ? CachedRifleHandRelXf : CachedPistolHandRelXf;
			AdsInBody = (AdsInView*FTransform(FinalCamRot, FinalCamPos)).GetRelativeTransform(GetMesh()->GetComponentTransform());
			const FTransform Sighted = (AdsInView*FTransform(FinalCamRot, FinalCamPos)).GetRelativeTransform(GetMesh()->GetSocketTransform(Gun->GetAttachSocketName()));
			Gun->SetRelativeTransform(FTransform(FQuat::Slerp(Base.GetRotation(), Sighted.GetRotation(), Round).GetNormalized(),
				FMath::Lerp(Base.GetLocation(), Sighted.GetLocation(), Share), Base.GetScale3D()));
		}
	}

	CachedCamPosCm = FinalCamPos;
	CachedCamRot = FinalCamRot;
	CachedHeadCm = HeadCm;
	CachedAimCm = AimCm;
	bCachedCameraValid = true;
}

float ASpaceCharacter::SightedGun(FTransform& InBody, FTransform& InHand) const
{
	if (!bAdsTransformApplied || (Item != ESpaceItem::Rifle && Item != ESpaceItem::Pistol)) { return 0.f; }
	InHand = Item == ESpaceItem::Rifle ? CachedRifleHandRelXf : CachedPistolHandRelXf;
	InBody = AdsInBody;
	static const bool bPriorHand = FParse::Param(FCommandLine::Get(), TEXT("PriorOwnGun"));
	return AdsInBody.Equals(FTransform::Identity) ? 0.f : bPriorHand ? FirstPersonAdsAlpha : 1.f-FMath::Square(1.f-FirstPersonAdsAlpha); // (where the gun was by then)
}

void ASpaceCharacter::CalcCamera(const float DeltaTime, FMinimalViewInfo& OutResult)
{
	if (bRiding || bSeatedInShip || !Planet || !Eye)
	{
		Super::CalcCamera(DeltaTime, OutResult);
		return;
	}
	UpdatePlayerCamera(DeltaTime, /*bSnapImmediate=*/false);
	Eye->GetCameraView(DeltaTime, OutResult);
	OutResult.Location = CachedCamPosCm;
	OutResult.Rotation = CachedCamRot;
	OutResult.FOV = CurrentFovDeg;
	if (Refreshment.IsSipping() && ThirdPersonBlend01 < .98f)
	{
		// A short downward glance on the lift and a small lift of the
		// chin at the swallow. Keep input pitch and aim unchanged.
		const auto Cup = SpaceRefreshment::PoseAt(Refreshment.Time);
		const double Weight = 1. - FMath::SmoothStep(.02, .98, static_cast<double>(ThirdPersonBlend01));
		const double Lift = Cup.Lift;
		const double Arc = FMath::Sin(UE_DOUBLE_PI * Lift);
		const FQuat Basis = CachedCamRot.Quaternion();
		const double Room = FMath::SmoothStep(-1.31, -.63, PitchRad);
		const double Nod = (Arc*.21 + Lift*.074 - .097*Cup.Tilt + .044*Cup.Swallow) * Weight * Room;
		OutResult.Location -= Basis.GetAxisX() * ((2.9 * Lift + 1.65 * Arc) * Weight);
		OutResult.Rotation = (FQuat(Basis.GetAxisY(), Nod)*Basis).Rotator();
	}
	if (ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>())
	{
		Game->FrameDialogue(DeltaTime, OutResult);
	}
}

void ASpaceCharacter::FindFocus(const FVector& From, const FVector& Along)
{
	if (USpaceDiegeticScreenComponent* PrevScreen = FocusedScreen.Get())
	{
		PrevScreen->ClearHover();
		PrevScreen->SetFocused(false);
	}
	FocusedScreen.Reset();
	FocusedSmartSite.Reset();
	FocusedSlot = INDEX_NONE;
	const AActor* Previous = Focus.Get();
	Focus = nullptr;
	Prompt.Reset();
	if (bPlayerSmartClaimActive && ActivePlayerSmartClaim.IsValid())
	{
		Prompt = FSpaceShuttle::Owns(ActivePlayerSmartClaim) ? FSpaceShuttle::SeatPrompt(*this) : FString(TEXT("Stand Up / Leave"));
		return;
	}
	if (Carried)
	{
		Prompt = Courier ? Courier->Prompt(*this) : FString(TEXT("Put down crate"));
		return;
	}
	if (const auto* Line=FSpaceShuttle::For(*this))
	{
		if (ASpaceSite* Port=Line->Focus(*this,Prompt)) { Focus=Port; return; }
	}
	// Star-Citizen diegetic 3D world-space screen raycast (panels, elevator directories, airlock keypads, ship MFDs).
	if (UWorld* CurWorld = GetWorld())
	{
		USpaceDiegeticScreenComponent* BestScreen = nullptr;
		FVector2D BestUV(0.5, 0.5);
		double BestDistCm = 280.0;
		auto ScanActorScreens = [&](AActor* CandidateActor)
		{
			if (!IsValid(CandidateActor))
			{
				return;
			}
			TInlineComponentArray<USpaceDiegeticScreenComponent*, 8> ScreenComps;
			CandidateActor->GetComponents<USpaceDiegeticScreenComponent>(ScreenComps);
			for (USpaceDiegeticScreenComponent* ScreenComp : ScreenComps)
			{
				if (!IsValid(ScreenComp))
				{
					continue;
				}
				FVector2D HitUV = FVector2D::ZeroVector;
				double HitDistCm = 0.0;
				if (ScreenComp->IntersectRay(From, Along, HitUV, HitDistCm, BestDistCm))
				{
					BestDistCm = HitDistCm;
					BestUV = HitUV;
					BestScreen = ScreenComp;
				}
			}
		};
		if (bAboard && Ship)
		{
			ScanActorScreens(Ship);
		}
		for (TActorIterator<ASpaceSite> SiteIt(CurWorld); SiteIt; ++SiteIt)
		{
			if (IsValid(*SiteIt) && !SiteIt->IsHidden())
			{
				ScanActorScreens(*SiteIt);
			}
		}
		if (BestScreen && BestDistCm > 10.)
		{
			// Ignore the bezel directly under the panel, but respect walls
			// and people between the player and the screen.
			FCollisionQueryParams Occlusion(TEXT("ScreenSight"), true, this);
			if (CurWorld->LineTraceTestByChannel(From, From + Along * (BestDistCm - 10.), ECC_Visibility, Occlusion))
			{
				BestScreen = nullptr;
			}
		}
		if (BestScreen)
		{
			FocusedScreen = BestScreen;
			FocusedScreenUV = BestUV;
			BestScreen->SetFocused(true);
			BestScreen->HoverAtUV(BestUV);
			const FString HoveredBtn = BestScreen->HoveredButtonId();
			const bool Lift = BestScreen->ScreenKind()==ESpaceDiegeticScreenKind::ElevatorCall
				|| BestScreen->ScreenKind()==ESpaceDiegeticScreenKind::ElevatorCab;
			Prompt = !BestScreen->IsPowered()
				? TEXT("TERMINAL OFFLINE // NO POWER")
				: Lift ? (PanelStroke.Active() && TouchedPanel.Get()==BestScreen ? FString() : BestScreen->LiftAction())
				: (!HoveredBtn.IsEmpty()
					? FString::Printf(TEXT("CLICK TERMINAL: %s"), *HoveredBtn)
					: TEXT("USE TERMINAL SCREEN"));
			return;
		}
	}
	if (bAboard && Ship)
	{
		Prompt = Ship->InteractPrompt(*this);
		if (!Prompt.IsEmpty())
		{
			Focus = Ship;
			return;
		}
	}
	FHitResult Hit;
	FCollisionQueryParams Query(FName(TEXT("Use")), false, this);
	// Honour a direct hit before extending the aim assist. A passer-by
	// brushing the edge of the sweep should not steal a button under the
	// reticle. A person directly in the way is still the first visible hit.
	auto TryTarget = [this, &From, &Along](AActor* Target)
	{
		if (const ASpaceNpc* Person = Cast<ASpaceNpc>(Target))
		{
			if (Person->CanConverse())
			{
				// A capsule can touch the sweep from beside or beneath the
				// camera, especially on a bar stool. Verify the actual head.
				const FVector ToFace = Person->TalkPoint()-From;
				if (ToFace.Dot(Along) < .67*ToFace.Size() || !Person->ClearToSpeak(*this,From)) { return false; }
			}
		}
		if (const ISpaceInteractable* Thing = Cast<ISpaceInteractable>(Target))
		{
			Prompt = Thing->InteractPrompt(*this);
			if (!Prompt.IsEmpty())
			{
				Focus = Target;
				return true;
			}
		}
		return false;
	};
	const FVector End = From + Along * UseReachCm;
	if (GetWorld()->LineTraceSingleByChannel(Hit, From, End, ECC_Visibility, Query)
		&& TryTarget(Hit.GetActor()))
	{
		return;
	}
	// A moving shuttle or a glass gauge has no solid collision mesh. Test
	// its own visible face before extending the sweep to a neighbouring prop.
	if (ASpaceSite* Workshop=FSpaceRainHouse::Focus(*this,Prompt)) { Focus=Workshop; return; }
	if (ASpaceSite* Streets=FSpaceStreetLife::Focus(*this,Prompt)) { Focus=Streets; return; }
	if (ASpaceSite* Arcade=FSpaceArcades::Focus(*this,Prompt)) { Focus=Arcade; return; }
	if (GetWorld()->SweepSingleByChannel(Hit, From, End, FQuat::Identity, ECC_Visibility,
		FCollisionShape::MakeSphere(18.f), Query) && TryTarget(Hit.GetActor()))
	{
		return;
	}
	// A ship climbed into from the ground: her ladder has no solid mesh and a slim hull can pass over or under the reticle, so whoever
	// stands at its foot and looks at the cockpit or the ladder is offered the climb.
	if (!bAboard && !bRiding && Ship && !Ship->IsHidden() && !Ship->Class().bWalkIn && Ship->IsBySeat(GetActorLocation()))
	{
		const FVector Foot = Ship->Class().BoardM, Seat = Ship->Class().SeatM;
		const FVector Low = Ship->FromShipM(FVector(FMath::Lerp(Foot.X, Seat.X, .4), FMath::Lerp(Foot.Y, Seat.Y, .4), Foot.Z + 1.2)) - From;
		const FVector High = Ship->FromShipM(Seat + FVector(0., 0., .7)) - From;
		if (FMath::Max(Low.GetSafeNormal().Dot(Along), High.GetSafeNormal().Dot(Along)) > .6)
		{
			Prompt = Ship->InteractPrompt(*this);
			if (!Prompt.IsEmpty()) { Focus = Ship; return; }
		}
	}
	// A short head-height sweep can miss a seated person or someone
	// crossing the reticle. Search the nearby pawns and require clear
	// line of sight to the speaker, even if they were selected last frame.
	if (!bRiding && !IsDown() && !bPlayerAiming)
	{
		TArray<FOverlapResult> Overlaps;
		if (GetWorld()->OverlapMultiByObjectType(Overlaps, From, FQuat::Identity,
			FCollisionObjectQueryParams(ECC_Pawn), FCollisionShape::MakeSphere(UseReachCm), Query))
		{
			double Best = SpaceTalkFocus::Miss;
			ASpaceNpc* Listener = nullptr;
			for (const FOverlapResult& Result : Overlaps)
			{
				ASpaceNpc* Other = Cast<ASpaceNpc>(Result.GetActor());
				if (!IsValid(Other) || !Other->CanConverse() || !Other->HasAppearance()) { continue; }
				const FVector Head = Other->TalkPoint();
				const FVector Gap = Head - From;
				const double Cost = SpaceTalkFocus::Cost(Gap.Size(), FVector::DotProduct(Gap.GetSafeNormal(), Along), Previous == Other);
				if (Cost >= Best) { continue; }
				if (!Other->ClearToSpeak(*this,From)) { continue; }
				Best = Cost;
				Listener = Other;
			}
			if (Listener)
			{
				Prompt = Listener->InteractPrompt(*this);
				if (!Prompt.IsEmpty()) { Focus = Listener; return; }
			}
		}
	}
	// Proximity check for physicalized multi-deck ship elevators (works inside glass/open cabs or next
	// to deck call panels on any docked, boarded, or showcase ship without requiring crosshair aim).
	{
		int32 ShipElevIdx = INDEX_NONE;
		int32 ShipNextStopIdx = INDEX_NONE;
		FString ShipElevPrompt;
		auto TryShipElevator = [&](ASpaceShip* Candidate) -> bool
		{
			if (!IsValid(Candidate) || Candidate->IsHidden() || Candidate->ShipElevators().IsEmpty())
			{
				return false;
			}
			if (!Candidate->FindNearbyShipElevator(GetActorLocation(), ShipElevIdx, ShipNextStopIdx, ShipElevPrompt))
			{
				return false;
			}
			const FString CandidatePrompt = Candidate->InteractPrompt(*this);
			if (CandidatePrompt.IsEmpty())
			{
				return false;
			}
			Prompt = CandidatePrompt;
			Focus = Candidate;
			return true;
		};
		if (TryShipElevator(Ship))
		{
			return;
		}
		for (TActorIterator<ASpaceShip> It(GetWorld()); It; ++It)
		{
			if (*It != Ship && TryShipElevator(*It))
			{
				return;
			}
		}
	}
	// Proximity check for physicalized site elevators (works inside glass-walled cabs or next to call panels
	// without requiring the crosshair to aim straight at the shaft geometry).
	ASpaceSite* ElevSite = nullptr;
	if (const ASpaceGameMode* Realm = GetWorld()->GetAuthGameMode<ASpaceGameMode>())
	{
		ElevSite = Realm->FindElevatorSiteNear(GetActorLocation());
	}
	if (!ElevSite)
	{
		int32 ElevIdx = INDEX_NONE;
		int32 NextStopIdx = INDEX_NONE;
		FString ElevPrompt;
		for (TActorIterator<ASpaceSite> It(GetWorld()); It; ++It)
		{
			if (!It->IsHidden() && !It->Elevators().IsEmpty()
				&& It->FindNearbyElevator(GetActorLocation(), ElevIdx, NextStopIdx, ElevPrompt))
			{
				ElevSite = *It;
				break;
			}
		}
	}
	if (ElevSite)
	{
		Prompt = ElevSite->InteractPrompt(*this);
		Focus = Prompt.IsEmpty() ? nullptr : ElevSite;
		if (Focus)
		{
			return;
		}
	}
	// Phase B Smart-Object contextual use prompt (lowest priority after crate/screen/ship/elevator).
	if (!bRiding && !bAboard && !IsDown())
	{
		ASpaceSite* CandidateSmartSite = nullptr;
		FString CandidateSmartPrompt;
		if (PreviewNearbyPlayerSmartObject(CandidateSmartSite, CandidateSmartPrompt, FocusedSlot))
		{
			FocusedSmartSite = CandidateSmartSite;
			Prompt = CandidateSmartPrompt;
		}
	}
}

bool ASpaceCharacter::PreviewNearbyPlayerSmartObject(ASpaceSite*& OutSite, FString& OutPrompt, int32& OutId) const
{
	OutSite = nullptr;
	OutId = INDEX_NONE;
	OutPrompt.Reset();
	UWorld* CurWorld = GetWorld();
	if (!CurWorld) { return false; }
	const FVector Here = GetActorLocation();
	const FVector Up = GetActorUpVector();
	const FVector SightOrigin = InteractionHeadCm();
	const FVector Aim = InteractionAim().GetSafeNormal();
	const FVector Feet = Here - Up * GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	double BestCost = TNumericLimits<double>::Max();
	FCollisionQueryParams Sight(TEXT("FurnitureSight"), true, this);
	for (TActorIterator<ASpaceSite> It(CurWorld); It; ++It)
	{
		ASpaceSite* Site = *It;
		if (!IsValid(Site) || Site->IsHidden() || Site->RegisteredSmartObjectSlotCount() == 0) { continue; }
		const FSpaceSmartObjectRegistry& Slots = Site->SmartObjects();
		Slots.VisitOpenSlots(Here, PlayerSmartPreviewRadiusM, CivilianSmartInteractMask, true,
			[&](const int32 Id, const double DistSq)
		{
			FSpaceSmartObjectClaim Option;
			if (!Slots.GetSlotInfo(Id, Option)) { return; }
			const FVector Entry = Option.EntryStandWorldCm;
			if (FMath::Abs(FVector::DotProduct(Entry - Feet, Up)) > 70.) { return; }
			const FVector Target = Option.bHasSeatHip ? Option.SeatHipWorldCm + Up * 20. :
				(Option.bHasHandIK ? Option.HandIKTargetWorldCm : Entry + Up * 116. + Option.FacingWorld * 40.);
			const double Alignment = FVector::DotProduct((Target - SightOrigin).GetSafeNormal(), Aim);
			const double Range = FMath::Sqrt(DistSq);
			if (Alignment < (Range < 116. ? -.08 : .27)) { return; }
			const double Cost = Range * .48 + (1. - Alignment) * 161.;
			if (Cost >= BestCost) { return; }
			// A nearby entry marker on the far side of a partition is out
			// of reach. Test the approach and the top of the chosen seat.
			if (CurWorld->LineTraceTestByChannel(SightOrigin, Entry + Up * 108., ECC_Visibility, Sight)) { return; }
			if (Option.bHasSeatHip && CurWorld->LineTraceTestByChannel(SightOrigin, Target, ECC_Visibility, Sight)) { return; }
			BestCost = Cost;
			OutId = Id;
			OutSite = Site;
			OutPrompt = FormatPlayerSmartObjectPrompt(Option);
		});
	}
	return OutSite != nullptr;
}

bool ASpaceCharacter::TryBeginPlayerSmartObjectInteract()
{
	if (bPlayerSmartClaimActive || bRiding || bAboard || Carried != nullptr || IsDown())
	{
		return false;
	}
	// The slot behind the current prompt is the only one the player
	// accepted. If someone just sat down there, let focus refresh.
	ASpaceSite* TargetSite = FocusedSmartSite.Get();
	FSpaceSmartObjectClaim ClaimedSlot;
	if (!IsValid(TargetSite) || TargetSite->IsHidden() || FocusedSlot == INDEX_NONE
		|| !TargetSite->SmartObjects().GetSlotInfo(FocusedSlot, ClaimedSlot)
		|| FVector::DistSquared(GetActorLocation(), ClaimedSlot.EntryStandWorldCm) > FMath::Square(100. * PlayerSmartClaimRadiusM)
		|| !TargetSite->SmartObjects().ClaimSlotById(FocusedSlot, PlayerSmartClaimantId, ClaimedSlot, true))
	{
		return false;
	}
	return EnterPlayerSmartObject(TargetSite, ClaimedSlot);
}

bool ASpaceCharacter::EnterPlayerSmartObject(ASpaceSite* TargetSite, const FSpaceSmartObjectClaim& ClaimedSlot)
{
	SetManualCrouch(false);
	Hold(ESpaceItem::Hands);
	FinishPendingWeaponSwapImmediately();
	ActivePlayerSmartSite = TargetSite;
	ActivePlayerSmartClaim = ClaimedSlot;
	bPlayerSmartClaimActive = true;
	SyncSeatBackKit();
	SmartObjectBlendAlpha = 0.0f;
	SeatedFreelookYawRad = 0.0;
	SeatedFreelookPitchRad = 0.0;

	const FVector LocalUpCm = WalkUpAt(GetActorLocation());
	const FVector TangentFaceCm = (ClaimedSlot.FacingWorld - LocalUpCm * FVector::DotProduct(ClaimedSlot.FacingWorld, LocalUpCm)).GetSafeNormal();
	BenchMove = {};
	bBenchMoveArmed = false;
	BenchEntryPitch = PitchRad;
	const USpaceAnimInstance* Rig = Animation();
	const double HalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	if (bMetaHumanBody && Rig && Rig->HasPilotChairClips() && HalfHeight>86.)
	{
		SpaceBench::Begin(BenchMove,ClaimedSlot,*this,LocalUpCm,HalfHeight,GetMesh()->GetComponentScale().Z,2.,Rig->HasPlazaTurns());
	}
	if (!BenchMove.Active() && !TangentFaceCm.IsNearlyZero())
	{
		FaceAlong(TangentFaceCm);
	}
	const FVector BodyForwardCm = !TangentFaceCm.IsNearlyZero() ? TangentFaceCm : GetActorForwardVector();
	const FVector BodyRightCm = FVector::CrossProduct(LocalUpCm, BodyForwardCm).GetSafeNormal(UE_SMALL_NUMBER, GetActorRightVector());
	if (UCharacterMovementComponent* MoveComp = GetCharacterMovement())
	{
		MoveComp->StopMovementImmediately();
		MoveComp->SetMovementMode(MOVE_None);
	}
	if (USpaceAnimInstance* AnimInst = Animation())
	{
		SyncSmartObjectAnimBridge(AnimInst, LocalUpCm, BodyRightCm, FVector2D::ZeroVector);
	}
	Prompt = TEXT("Stand Up / Leave");
	return true;
}

void ASpaceCharacter::ReleasePlayerSmartObjectClaim(const bool bStepToEntryStand)
{
	if (!bPlayerSmartClaimActive && !ActivePlayerSmartClaim.IsValid())
	{
		return;
	}
	const bool bVehicleSeat = ActivePlayerSmartClaim.MovingSeatIndex != INDEX_NONE;
	const bool bSkySeat = FSpaceShuttle::Owns(ActivePlayerSmartClaim);
	if (bSkySeat && bStepToEntryStand && !FSpaceShuttle::CanStand(*this)) { return; }
	const bool bHadValidEntry = ActivePlayerSmartClaim.IsValid() &&
		(!bVehicleSeat || (bSkySeat ? FSpaceShuttle::Refresh(ActivePlayerSmartClaim) : FSpaceStreetcar::RefreshSeat(*this, ActivePlayerSmartClaim)));
	if (bVehicleSeat && bStepToEntryStand && bHadValidEntry &&
		!(bSkySeat ? FSpaceShuttle::FindAisle(*this, ActivePlayerSmartClaim) : FSpaceStreetcar::FindAisle(*this, ActivePlayerSmartClaim)))
	{
		// Another passenger is standing in the aisle. Keep the seat and
		// let the player stand when there's room on the moving deck.
		return;
	}
	const FVector ExitEntryCm = ActivePlayerSmartClaim.EntryStandWorldCm;

	if (ASpaceSite* SitePtr = ActivePlayerSmartSite.Get(); !bVehicleSeat && IsValid(SitePtr) && ActivePlayerSmartClaim.IsValid())
	{
		SitePtr->SmartObjects().ReleaseClaim(ActivePlayerSmartClaim.ClaimHandle, PlayerSmartClaimantId);
	}

	bPlayerSmartClaimActive = false;
	BenchMove = {};
	SmartObjectBlendAlpha = 0.0f;
	SeatedFreelookYawRad = 0.0;
	SeatedFreelookPitchRad = 0.0;
	ActivePlayerSmartClaim = FSpaceSmartObjectClaim();
	ActivePlayerSmartSite.Reset();
	SyncSeatBackKit();

	if (bVehicleSeat && (!bStepToEntryStand || !bHadValidEntry) && !bAboard && !bRiding && !IsDown())
	{
		if (UCharacterMovementComponent* MoveComp = GetCharacterMovement(); MoveComp && MoveComp->MovementMode == MOVE_None)
		{
			MoveComp->SetMovementMode(MOVE_Falling);
		}
	}
	if (bStepToEntryStand && bHadValidEntry && !bRiding && !IsHidden())
	{
		const FVector LocalUpCm = WalkUpAt(ExitEntryCm);
		const double CapsuleHalfCm = GetCapsuleComponent() ? GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 88.0;
		SetActorLocation(ExitEntryCm + LocalUpCm * (CapsuleHalfCm + 2.0));
		if (UCharacterMovementComponent* MoveComp = GetCharacterMovement())
		{
			MoveComp->StopMovementImmediately();
			MoveComp->SetMovementMode(MOVE_Walking);
		}
	}

	if (USpaceAnimInstance* AnimInst = Animation())
	{
		const FVector BridgeUpCm = WalkUpAt(GetActorLocation());
		SyncSmartObjectAnimBridge(AnimInst, BridgeUpCm, GetActorRightVector(), FVector2D::ZeroVector);
	}
}

bool ASpaceCharacter::TryTogglePlayerCover()
{
	if (bPlayerCoverClaimActive)
	{
		ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
		return true;
	}
	if (bPlayerSmartClaimActive || bRiding || bAboard || Carried != nullptr || IsDown())
	{
		return false;
	}
	UWorld* CurWorld = GetWorld();
	if (!CurWorld)
	{
		return false;
	}

	const FVector PlayerLocCm = GetActorLocation();
	const FVector LookDirWorld = LookDirection().GetSafeNormal(UE_SMALL_NUMBER, GetActorForwardVector());
	const FVector VirtualThreatCm = PlayerLocCm + LookDirWorld * 1200.0;

	ASpaceSite* ClaimedSite = nullptr;
	FSpaceSmartObjectClaim ClaimedCover;
	FVector ClaimedPeekWorldCm = FVector::ZeroVector;
	uint8 ClaimedPeekMode = 0;
	bool bGotCover = false;

	for (TActorIterator<ASpaceSite> SiteIt(CurWorld); SiteIt; ++SiteIt)
	{
		ASpaceSite* CandidateSite = *SiteIt;
		if (!IsValid(CandidateSite) || CandidateSite->IsHidden() || CandidateSite->SmartObjects().LiveSlotCount() <= 0)
		{
			continue;
		}
		if (CandidateSite->SmartObjects().ClaimBestTacticalCover(
			PlayerLocCm,
			VirtualThreatCm,
			PlayerCoverClaimRadiusM,
			PlayerCoverClaimantId,
			ClaimedCover,
			ClaimedPeekWorldCm,
			ClaimedPeekMode,
			/*bForPlayer=*/true,
			ESpaceSmartSlotKind::CoverAny))
		{
			ClaimedSite = CandidateSite;
			bGotCover = true;
			break;
		}
		if (CandidateSite->SmartObjects().ClaimNearestSlot(
			PlayerLocCm,
			PlayerCoverClaimRadiusM,
			ESpaceSmartSlotKind::CoverAny,
			PlayerCoverClaimantId,
			ClaimedCover,
			/*bForPlayer=*/true))
		{
			ClaimedSite = CandidateSite;
			bGotCover = true;
			break;
		}
	}
	if (!bGotCover || !IsValid(ClaimedSite) || !ClaimedCover.IsValid())
	{
		return false;
	}

	ActivePlayerCoverSite = ClaimedSite;
	ActivePlayerCoverClaim = ClaimedCover;
	bPlayerCoverClaimActive = true;
	bManualCrouch = false;

	const FVector LocalUpCm = WalkUpAt(PlayerLocCm);
	const FVector RawCoverFace = ClaimedCover.FacingWorld.IsNearlyZero() ? LookDirWorld : ClaimedCover.FacingWorld;
	PlayerCoverNormalWorld = USpaceAnimInstance::ProjectCoverNormalToTangentPlane(RawCoverFace, LocalUpCm);
	PlayerCoverPeekWorldCm = bPlayerAiming ? ClaimedPeekWorldCm : FVector::ZeroVector;
	PlayerCoverPeekMode = bPlayerAiming ? ClaimedPeekMode : 0;

	const bool bLow = (ClaimedCover.SlotKindMask & ESpaceSmartSlotKind::CombatCoverLow) != 0u;
	if (UCapsuleComponent* CapsuleComp = GetCapsuleComponent())
	{
		CapsuleComp->SetCapsuleHalfHeight(bLow ? LowCoverCapsuleHalfHeightCm : StandingCapsuleHalfHeightCm, true);
		if (USkeletalMeshComponent* BodyComp = GetMesh())
		{
			BodyComp->SetRelativeLocation(FVector(0.0, 0.0, -CapsuleComp->GetScaledCapsuleHalfHeight()));
		}
	}

	const double TargetHalfCm = GetCapsuleComponent() ? GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : (bLow ? 62.0 : 88.0);
	SetActorLocation(ClaimedCover.EntryStandWorldCm + LocalUpCm * (TargetHalfCm + 2.0));
	if (!PlayerCoverNormalWorld.IsNearlyZero())
	{
		FaceAlong(PlayerCoverNormalWorld);
	}
	if (UCharacterMovementComponent* MoveComp = GetCharacterMovement())
	{
		MoveComp->StopMovementImmediately();
	}
	if (USpaceAnimInstance* AnimInst = Animation())
	{
		const FVector BodyFwd = !PlayerCoverNormalWorld.IsNearlyZero() ? PlayerCoverNormalWorld : GetActorForwardVector();
		const FVector BodyRight = FVector::CrossProduct(LocalUpCm, BodyFwd).GetSafeNormal(UE_SMALL_NUMBER, GetActorRightVector());
		SyncSmartObjectAnimBridge(AnimInst, LocalUpCm, BodyRight, FVector2D::ZeroVector);
	}
	return true;
}

void ASpaceCharacter::ReleasePlayerCoverClaim(const bool bRestoreStandingCapsule)
{
	if (!bPlayerCoverClaimActive && !ActivePlayerCoverClaim.IsValid())
	{
		return;
	}

	if (ASpaceSite* SitePtr = ActivePlayerCoverSite.Get(); IsValid(SitePtr) && ActivePlayerCoverClaim.IsValid())
	{
		SitePtr->SmartObjects().ReleaseClaim(ActivePlayerCoverClaim.ClaimHandle, PlayerCoverClaimantId);
	}

	bPlayerCoverClaimActive = false;
	ActivePlayerCoverClaim = FSpaceSmartObjectClaim();
	ActivePlayerCoverSite.Reset();
	PlayerCoverNormalWorld = FVector::ZeroVector;
	PlayerCoverPeekWorldCm = FVector::ZeroVector;
	PlayerCoverPeekMode = 0;

	if (bRestoreStandingCapsule && !bRiding)
	{
		if (UCapsuleComponent* CapsuleComp = GetCapsuleComponent())
		{
			const float OldHalfCm = CapsuleComp->GetScaledCapsuleHalfHeight();
			if (OldHalfCm < StandingCapsuleHalfHeightCm - 0.5f)
			{
				const FVector LocalUpCm = WalkUpAt(GetActorLocation());
				const float LiftCm = StandingCapsuleHalfHeightCm - OldHalfCm;
				CapsuleComp->SetCapsuleHalfHeight(StandingCapsuleHalfHeightCm, true);
				SetActorLocation(GetActorLocation() + LocalUpCm * LiftCm);
				if (USkeletalMeshComponent* BodyComp = GetMesh())
				{
					BodyComp->SetRelativeLocation(FVector(0.0, 0.0, -CapsuleComp->GetScaledCapsuleHalfHeight()));
				}
			}
		}
	}

	if (USpaceAnimInstance* AnimInst = Animation())
	{
		const FVector BridgeUpCm = WalkUpAt(GetActorLocation());
		SyncSmartObjectAnimBridge(AnimInst, BridgeUpCm, GetActorRightVector(), FVector2D::ZeroVector);
	}
}

bool ASpaceCharacter::TriggerPlayerMeleeStrike()
{
	if (Item != ESpaceItem::Hands || Carried != nullptr || bRiding || bPlayerSmartClaimActive || IsDown())
	{
		return false;
	}
	++PlayerMeleeActionId;
	MeleeGuardWindowSec = 2.0;
	MeleeStrikeActiveSec = 0.48;
	MeleeCooldownSec = 0.44;

	if (UWorld* CurWorld = GetWorld())
	{
		const FVector LocalUpCm = WalkUpAt(GetActorLocation());
		const FVector PunchStartCm = GetActorLocation() + LocalUpCm * 48.0;
		const FVector PunchDir = LookDirection().GetSafeNormal(UE_SMALL_NUMBER, GetActorForwardVector());
		FHitResult PunchHit;
		FCollisionQueryParams PunchQuery(FName(TEXT("PlayerMelee")), false, this);
		if (CurWorld->SweepSingleByChannel(
			PunchHit,
			PunchStartCm,
			PunchStartCm + PunchDir * 115.0,
			FQuat::Identity,
			ECC_Visibility,
			FCollisionShape::MakeSphere(24.f),
			PunchQuery))
		{
			if (ISpaceDamageable* TargetHurt = Cast<ISpaceDamageable>(PunchHit.GetActor()))
			{
				TargetHurt->TakeHit(18.0, PunchHit.ImpactPoint, this);
			}
		}
	}

	if (USpaceAnimInstance* AnimInst = Animation())
	{
		AnimInst->Bridge.MeleeActionId = PlayerMeleeActionId;
		AnimInst->Bridge.ActiveCombatMontageSlot = FName(TEXT("UpperBody.MeleeStrike"));
	}
	return true;
}

bool ASpaceCharacter::TryStartTraversal()
{
	if (TraversalController.IsActive()
		|| !bGroundFound
		|| bRiding
		|| bSeatedInShip
		|| bPlayerSmartClaimActive
		|| Carried != nullptr
		|| IsDown())
	{
		return false;
	}

	UCharacterMovementComponent* MoveComp = GetCharacterMovement();
	if (!MoveComp || MoveComp->IsFalling())
	{
		return false;
	}

	UWorld* CurWorld = GetWorld();
	if (!CurWorld)
	{
		return false;
	}

	const FVector ActorLocCm = GetActorLocation();
	const FVector LocalUpCm = WalkUpAt(ActorLocCm);
	const FVector SafeUpCm = LocalUpCm.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	const double CapsuleHalfCm = GetCapsuleComponent()
		? static_cast<double>(GetCapsuleComponent()->GetScaledCapsuleHalfHeight())
		: static_cast<double>(StandingCapsuleHalfHeightCm);
	const FVector FeetLocCm = ActorLocCm - SafeUpCm * CapsuleHalfCm;

	const FVector HeadingDirWorldCm = PlanetUnreal::Direction(Heading);
	const FVector ForwardTangentCm = FSpaceTraversalProber::ProjectOntoTangentPlane(HeadingDirWorldCm, SafeUpCm)
		.GetSafeNormal(UE_SMALL_NUMBER, GetActorForwardVector());
	const FVector CurVelWorldCm = GetVelocity();
	const float ApproachSpeedCmS = static_cast<float>(
		FSpaceTraversalProber::ProjectOntoTangentPlane(CurVelWorldCm, SafeUpCm).Size());

	FSpaceTraversalProbeParams ProbeParams;
	ProbeParams.ActorFeetLocationCm = FeetLocCm;
	ProbeParams.ForwardDir = ForwardTangentCm;
	ProbeParams.UpVector = SafeUpCm;
	ProbeParams.ApproachSpeedCmS = ApproachSpeedCmS;
	ProbeParams.MaxProbeDistanceCm = SpaceTraversalConstants::DefaultMaxProbeDistanceCm;
	ProbeParams.CapsuleRadiusCm = GetCapsuleComponent()
		? GetCapsuleComponent()->GetScaledCapsuleRadius()
		: SpaceTraversalConstants::StandingCapsuleRadiusCm;

	const FSpaceTraversalProbeResult ProbeResult = FSpaceTraversalProber::ProbeWorld(CurWorld, ProbeParams, this);
	if (!ProbeResult.bValid
		|| ProbeResult.Action == ESpaceTraversalAction::None
		|| ProbeResult.ObstacleHeightCm < SpaceTraversalConstants::HurdleMinHeightCm
		|| ProbeResult.ObstacleHeightCm > SpaceTraversalConstants::MantleMaxHeightCm)
	{
		return false;
	}

	if (bPlayerCoverClaimActive)
	{
		ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
	}
	if (bManualCrouch)
	{
		SetManualCrouch(false);
	}
	if (UCapsuleComponent* CapsuleComp = GetCapsuleComponent())
	{
		const float CurHalfCm = CapsuleComp->GetScaledCapsuleHalfHeight();
		if (CurHalfCm < StandingCapsuleHalfHeightCm - 0.5f)
		{
			const float LiftCm = StandingCapsuleHalfHeightCm - CurHalfCm;
			CapsuleComp->SetCapsuleHalfHeight(StandingCapsuleHalfHeightCm, true);
			SetActorLocation(GetActorLocation() + SafeUpCm * static_cast<double>(LiftCm));
			if (USkeletalMeshComponent* BodyComp = GetMesh())
			{
				BodyComp->SetRelativeLocation(FVector(0.0, 0.0, -StandingCapsuleHalfHeightCm));
			}
		}
	}

	const double ActiveHalfCm = GetCapsuleComponent()
		? static_cast<double>(GetCapsuleComponent()->GetScaledCapsuleHalfHeight())
		: static_cast<double>(StandingCapsuleHalfHeightCm);
	const FVector StartFeetCm = GetActorLocation() - SafeUpCm * ActiveHalfCm;

	FSpaceTraversalStartParams StartParams;
	StartParams.StartLocationCm = StartFeetCm;
	StartParams.StartRotation = GetActorRotation();
	StartParams.ApproachSpeedCmS = ApproachSpeedCmS;
	StartParams.Probe = ProbeResult;
	StartParams.Style = (Item == ESpaceItem::Hands && !bPlayerSprinting)
		? ESpaceTraversalStyle::Relaxed
		: ESpaceTraversalStyle::Neutral;
	StartParams.LeadFoot = ((FMath::FloorToInt32(BreathClockSec * 2.0) & 1) == 0)
		? ESpaceTraversalFoot::Left
		: ESpaceTraversalFoot::Right;
	StartParams.bUseV2Variant = (ProbeResult.ObstacleHeightCm >= SpaceTraversalConstants::HurdleTallVariantHeightCm);

	if (!TraversalController.StartTraversal(StartParams))
	{
		return false;
	}

	MoveComp->StopMovementImmediately();
	MoveComp->SetMovementMode(MOVE_None);

	if (USpaceAnimInstance* AnimInst = Animation())
	{
		AnimInst->SetTraversalSnapshot(TraversalController.GetLastSnapshot());
	}
	return true;
}

void ASpaceCharacter::CancelTraversal()
{
	const bool bWasActive = TraversalController.IsActive();
	TraversalController.Reset();
	if (!bWasActive)
	{
		return;
	}

	if (UCharacterMovementComponent* MoveComp = GetCharacterMovement())
	{
		if (MoveComp->MovementMode == MOVE_None && bGroundFound && !bRiding && !bSeatedInShip && !bPlayerSmartClaimActive)
		{
			MoveComp->SetMovementMode(MOVE_Walking);
		}
	}
	if (USpaceAnimInstance* AnimInst = Animation())
	{
		const FSpaceTraversalAnimSnapshot InactiveSnap;
		AnimInst->SetTraversalSnapshot(InactiveSnap);
	}
}

void ASpaceCharacter::SyncSmartObjectAnimBridge(
	USpaceAnimInstance* AnimInst,
	const FVector& PlanetUpWorldCm,
	const FVector& BodyRightWorldCm,
	const FVector2D& GroundVelLocalMps) const
{
	if (!AnimInst)
	{
		return;
	}
	const FVector SafeUpCm = PlanetUpWorldCm.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	const FVector SafeRightCm = BodyRightWorldCm.GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);

	FSpaceNpcAnimBridgeState& Br = AnimInst->Bridge;
	AnimInst->Bench = SpaceBench::AnimatedPose(BenchMove);
	Br.RoundHand={};
	if (const ASpaceGameMode* Session=GetWorld()->GetAuthGameMode<ASpaceGameMode>())
	{
		Br.RoundHand=Session->HandThrow(this,Br.ToPartnerWorldCm);
	}
	Br.bMetaHumanPipelineActive = bMetaHumanBody;
	Br.PlanetUpWorld = SafeUpCm;
	Br.DesiredGroundVelLocalCm = GroundVelLocalMps * 100.0;
	Br.FacingYawDeltaRad = CachedFacingYawDeltaRad;
	Br.ViewerDistanceCm = 0.0f;

	// Reset calibrated Left-Hand IK outputs and additive VS2 combat fields before filling active mode.
	AnimInst->LeftHandIKTargetWorld = FVector::ZeroVector;
	AnimInst->LeftHandIKRotationWorld = FRotator::ZeroRotator;
	AnimInst->LeftHandIKAlpha = 0.0f;

	Br.CoverNormalWorld = FVector::ZeroVector;
	Br.CoverPeekWorldCm = FVector::ZeroVector;
	Br.CoverPeekMode = 0;
	Br.bWeaponPistol = false;
	Br.AimOffsetYawDeg = 0.0f;
	Br.AimOffsetPitchDeg = 0.0f;
	Br.WeaponForegripIKAlpha = 0.0f;
	Br.RecoilPulseId = PlayerRecoilPulseId;
	Br.MeleeActionId = PlayerMeleeActionId;
	Br.ActiveCombatMontageSlot = NAME_None;

	const bool bReloadingNow = ReloadTimerSec > 0.0;
	const bool bUnequippingNow = UnequipTimerSec > 0.0;
	const bool bEquippingNow = !bUnequippingNow && EquipTimerSec > 0.0;
	const bool bSuppressWeaponIK = bReloadingNow || bEquippingNow || bUnequippingNow;
	const bool bAimOrFiring = !bSuppressWeaponIK
		&& (bPlayerAiming || bFireCommandActive || bTriggerWasHeld || FlashSeconds > 0.0 || AimHoldSeconds > 0.0);
	const bool bInCover = bPlayerCoverClaimActive && ActivePlayerCoverClaim.IsValid();
	const bool bInCivilianSlot = bPlayerSmartClaimActive && ActivePlayerSmartClaim.IsValid();
	const bool bCarryingCrate = (Carried != nullptr);
	const bool bInMeleeGuard = (Item == ESpaceItem::Hands) && !bCarryingCrate && !bInCivilianSlot
		&& (MeleeGuardWindowSec > 0.0 || MeleeStrikeActiveSec > 0.0);

	// Sync upper-body reload, unequip/holster, equip/draw, and 1P/3P comfort-scaled directional hit-reacts.
	AnimInst->bPlayingReload = bReloadingNow;
	AnimInst->ReloadNormalizedTime = bReloadingNow
		? FMath::Clamp(static_cast<float>(1.0 - ReloadTimerSec / ReloadDurationSec), 0.0f, 1.0f)
		: 0.0f;
	AnimInst->bPlayingUnequip = bUnequippingNow;
	AnimInst->UnequipNormalizedTime = bUnequippingNow
		? FMath::Clamp(static_cast<float>(1.0 - UnequipTimerSec / UnequipTransitionDurationSec), 0.0f, 1.0f)
		: 0.0f;
	AnimInst->bPlayingEquip = bEquippingNow;
	AnimInst->EquipNormalizedTime = bEquippingNow
		? FMath::Clamp(static_cast<float>(1.0 - EquipTimerSec / EquipDrawDurationSec), 0.0f, 1.0f)
		: 0.0f;

	// 1P Hit-React Camera Comfort: 0.35x flinch weight in 1P, full 1.0x directional flinch in 3P.
	const float PlayerHitScale = FMath::Lerp(FirstPersonHitReactScale, 1.0f, FMath::Clamp(ThirdPersonBlend01, 0.0f, 1.0f));
	AnimInst->HitReactPulseId = PlayerHitReactPulseId;
	AnimInst->HitReactDirLocal = PlayerHitReactDirLocal;
	AnimInst->HitReactSeverity = PlayerHitReactSeverity;
	AnimInst->HitReactWeightScale = PlayerHitScale;

	// Calibrated weapon Left-Hand IK helper (single-source-of-truth from SpaceMetaHuman::FindHeldPropMountSpec).
	const auto ApplyCalibratedWeaponLeftHandIK = [&](const ESpaceItem WeaponItem, const bool bAimOrFireNow)
	{
		const FName PropId = (WeaponItem == ESpaceItem::Rifle)
			? FName(TEXT("weapon_rifle"))
			: (WeaponItem == ESpaceItem::Pistol ? FName(TEXT("weapon_pistol")) : NAME_None);
		const UStaticMeshComponent* GunComp = (WeaponItem == ESpaceItem::Rifle)
			? Rifle.Get()
			: (WeaponItem == ESpaceItem::Pistol ? Pistol.Get() : nullptr);
		if (PropId == NAME_None)
		{
			Br.LeftHandIKWorldCm = FVector::ZeroVector;
			Br.RightHandIKWorldCm = FVector::ZeroVector;
			Br.HandIKAlpha = 0.0f;
			Br.HeldPropId = NAME_None;
			return;
		}
		Br.HeldPropId = PropId;
		float Alpha = 0.0f;
		if (!bSuppressWeaponIK)
		{
			if (WeaponItem == ESpaceItem::Rifle)
			{
				Alpha = bAimOrFireNow ? 1.0f : 0.95f;
			}
			else if (WeaponItem == ESpaceItem::Pistol)
			{
				Alpha = bAimOrFireNow ? 0.95f : 0.0f;
			}
		}
		Br.WeaponForegripIKAlpha = Alpha;
		if (GunComp)
		{
			FSpaceHeldPropMountSpec MountSpec;
			const bool bHasSpec = SpaceMetaHuman::FindHeldPropMountSpec(PropId, MountSpec);
			const FVector ForegripLocalCm = bHasSpec
				? MountSpec.LeftHandForegripLocalCm
				: (WeaponItem == ESpaceItem::Rifle ? FVector(24.5, 0.0, 4.0) : FVector(-1.2, 0.0, -2.0));
			const FRotator ForegripLocalRot = bHasSpec ? MountSpec.LeftHandForegripLocalRotDeg : FRotator::ZeroRotator;
			const FTransform GunWorldXf = GunComp->GetComponentTransform();
			const FQuat ForegripWorldQuat = (GunWorldXf.GetRotation() * ForegripLocalRot.Quaternion()).GetNormalized();
			const FVector PalmWorldCm = GunWorldXf.TransformPosition(ForegripLocalCm);
			const FVector ForegripWorldCm = !ForegripLocalRot.IsNearlyZero(1.0e-3f)
				? (PalmWorldCm - ForegripWorldQuat.RotateVector(SpaceMetaHuman::CanonicalHandGripInHandL().GetLocation()))
				: PalmWorldCm;
			const FRotator ForegripWorldRot = ForegripWorldQuat.Rotator();
			Br.RightHandIKWorldCm = GunWorldXf.GetLocation();
			Br.LeftHandIKWorldCm = (Alpha > 0.01f) ? ForegripWorldCm : FVector::ZeroVector;
			Br.HandIKAlpha = Alpha;
			AnimInst->LeftHandIKTargetWorld = (Alpha > 0.01f) ? ForegripWorldCm : FVector::ZeroVector;
			AnimInst->LeftHandIKRotationWorld = ForegripWorldRot;
			AnimInst->LeftHandIKAlpha = Alpha;
		}
		else
		{
			Br.LeftHandIKWorldCm = FVector::ZeroVector;
			Br.RightHandIKWorldCm = FVector::ZeroVector;
			Br.HandIKAlpha = 0.0f;
		}
	};

	// 1. Resolve canonical Phase B locomotion & combat overlay layer from player runtime context.
	FSpaceLocomotionContext LocoCtx;
	LocoCtx.Activity = bCarryingCrate ? ESpaceNpcActivity::CarryCargo
		: ((Item == ESpaceItem::Rifle || Item == ESpaceItem::Pistol) ? ESpaceNpcActivity::Patrol : ESpaceNpcActivity::Commute);
	LocoCtx.bInActiveSlot = bInCivilianSlot;
	LocoCtx.ActiveSlotKind = bInCivilianSlot ? SmartSlotKindNameFromMask(ActivePlayerSmartClaim.SlotKindMask) : NAME_None;
	LocoCtx.bCarryingCargoCrate = bCarryingCrate;
	LocoCtx.bHoldingDrink = Refreshment.bOut;
	LocoCtx.bSprintingOrJogging = bPlayerSprinting && !bCarryingCrate && !bInCover && !bManualCrouch && !bAimOrFiring;
	LocoCtx.bHurrying = GroundVelLocalMps.Size() > 1.55;

	if (bInCover)
	{
		LocoCtx.CoverState = IsInLowCover() ? ESpaceNpcCoverState::LowCover : ESpaceNpcCoverState::HighCover;
	}
	else if (bManualCrouch && !bCarryingCrate && !bInCivilianSlot)
	{
		LocoCtx.CoverState = ESpaceNpcCoverState::LowCover;
	}
	if (!bCarryingCrate && !bInCivilianSlot)
	{
		if (Item == ESpaceItem::Rifle || Item == ESpaceItem::Pistol)
		{
			// Lowered-Gun Patrol vs ADS: when armed and not aiming/firing, drive ArmedPatrolRifleLow (HipfireAimGrid + lowered barrel);
			// smoothly transition into ArmedAimRifle on aim or fire in both 1P and 3P!
			LocoCtx.ArmedState = bAimOrFiring ? ESpaceNpcArmedState::RifleAiming : ESpaceNpcArmedState::RifleLowReady;
		}
		else if (bInMeleeGuard)
		{
			LocoCtx.ArmedState = ESpaceNpcArmedState::HandToHand;
		}
	}
	Br.LayerSpec = FSpaceNpcDailySchedule::ResolveLocomotionLayer(LocoCtx);
	if (!bCarryingCrate && !bInCivilianSlot && !bInCover && !bManualCrouch
		&& (Item == ESpaceItem::Rifle || Item == ESpaceItem::Pistol))
	{
		Br.LayerSpec.Overlay = bAimOrFiring
			? ESpaceLocomotionOverlay::ArmedAimRifle
			: ESpaceLocomotionOverlay::ArmedPatrolRifleLow;
	}

	// 2. Populate mode-specific Smart-Object, Cargo Crate, Cover, Weapon & CQC IK / montage targets.
	if (bInCivilianSlot)
	{
		AnimInst->Ride.bOn = false;
		Br.bInSmartObjectSlot = true;
		Br.ActiveSlotKind = SmartSlotKindNameFromMask(ActivePlayerSmartClaim.SlotKindMask);
		Br.ContextualAnimAssetPath = ActivePlayerSmartClaim.ContextualAnimPath;
		Br.bHasSeatHipTarget = ActivePlayerSmartClaim.bHasSeatHip;
		Br.SeatHipTargetWorldCm = ActivePlayerSmartClaim.bHasSeatHip ? ActivePlayerSmartClaim.SeatHipWorldCm : FVector::ZeroVector;
		if (ActivePlayerSmartClaim.bHasHandIK)
		{
			constexpr uint32 TwoHandMask =
				ESpaceSmartSlotKind::StandWorkbenchRepair
				| ESpaceSmartSlotKind::StandConsoleOperate
				| ESpaceSmartSlotKind::StandCratePickupDrop
				| ESpaceSmartSlotKind::SitPilotHelm
				| ESpaceSmartSlotKind::SitEngineeringChair;
			if ((ActivePlayerSmartClaim.SlotKindMask & TwoHandMask) != 0u)
			{
				Br.LeftHandIKWorldCm = ActivePlayerSmartClaim.HandIKTargetWorldCm - SafeRightCm * 14.0;
				Br.RightHandIKWorldCm = ActivePlayerSmartClaim.HandIKTargetWorldCm + SafeRightCm * 14.0;
				AnimInst->LeftHandIKTargetWorld = Br.LeftHandIKWorldCm;
				AnimInst->LeftHandIKAlpha = FMath::Clamp(SmartObjectBlendAlpha, 0.0f, 1.0f);
			}
			else
			{
				Br.LeftHandIKWorldCm = FVector::ZeroVector;
				Br.RightHandIKWorldCm = ActivePlayerSmartClaim.HandIKTargetWorldCm;
			}
			Br.HandIKAlpha = FMath::Clamp(SmartObjectBlendAlpha, 0.0f, 1.0f);
		}
		else
		{
			Br.LeftHandIKWorldCm = FVector::ZeroVector;
			Br.RightHandIKWorldCm = FVector::ZeroVector;
			Br.HandIKAlpha = 0.0f;
		}
		Br.HeldPropId = !ActivePlayerSmartClaim.HeldPropPool.IsEmpty()
			? FName(*ActivePlayerSmartClaim.HeldPropPool[0])
			: NAME_None;
	}
	else if (bCarryingCrate)
	{
		Br.bInSmartObjectSlot = false;
		Br.ActiveSlotKind = NAME_None;
		Br.ContextualAnimAssetPath.Reset();
		Br.bHasSeatHipTarget = false;
		Br.SeatHipTargetWorldCm = FVector::ZeroVector;
		const FTransform CrateXf = Carried->GetActorTransform();
		// Dual-hand CrateHandle_L / CrateHandle_R world IK targets directly from ergonomic chest-carried crate (+/-26 cm lateral, +8 cm up).
		Br.LeftHandIKWorldCm = CrateXf.TransformPositionNoScale(FVector(0.0, -26.0, 8.0));
		Br.RightHandIKWorldCm = CrateXf.TransformPositionNoScale(FVector(0.0, 26.0, 8.0));
		Br.HandIKAlpha = 1.0f;
		Br.HeldPropId = FName(TEXT("prop_cargo_crate_small"));
		AnimInst->LeftHandIKTargetWorld = Br.LeftHandIKWorldCm;
		AnimInst->LeftHandIKRotationWorld = CrateXf.GetRotation().Rotator();
		AnimInst->LeftHandIKAlpha = 1.0f;
	}
	else if (bInCover)
	{
		AnimInst->Ride.bOn = false;
		Br.bInSmartObjectSlot = true;
		Br.ActiveSlotKind = SmartSlotKindNameFromMask(ActivePlayerCoverClaim.SlotKindMask);
		Br.ContextualAnimAssetPath = ActivePlayerCoverClaim.ContextualAnimPath;
		Br.bHasSeatHipTarget = false;
		Br.SeatHipTargetWorldCm = FVector::ZeroVector;
		Br.CoverNormalWorld = USpaceAnimInstance::ProjectCoverNormalToTangentPlane(PlayerCoverNormalWorld, SafeUpCm);
		Br.CoverPeekWorldCm = PlayerCoverPeekWorldCm;
		Br.CoverPeekMode = PlayerCoverPeekMode;
		Br.bWeaponPistol = (Item == ESpaceItem::Pistol);
		Br.AimOffsetYawDeg = AimOffsetYawDegCached;
		Br.AimOffsetPitchDeg = AimOffsetPitchDegCached;
		// Drive calibrated Left-Hand foregrip IK continuously during cover & cover-peeking (never zero out!).
		ApplyCalibratedWeaponLeftHandIK(Item, bAimOrFiring);
		if (bReloadingNow)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponReload"));
		}
		else if (PlayerCoverPeekMode != 0)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("FullBody.CoverPeek"));
		}
		else if (FlashSeconds > 0.0)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.AdditiveRecoil"));
		}
		else if (bEquippingNow || bUnequippingNow)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponEquip"));
		}
	}
	else if (Item == ESpaceItem::Rifle)
	{
		Br.bInSmartObjectSlot = false;
		Br.ActiveSlotKind = NAME_None;
		Br.ContextualAnimAssetPath.Reset();
		Br.bHasSeatHipTarget = false;
		Br.SeatHipTargetWorldCm = FVector::ZeroVector;
		Br.bWeaponPistol = bUnequippingNow && (VisualItemInHand == ESpaceItem::Pistol);
		Br.AimOffsetYawDeg = AimOffsetYawDegCached;
		Br.AimOffsetPitchDeg = AimOffsetPitchDegCached;
		ApplyCalibratedWeaponLeftHandIK(ESpaceItem::Rifle, bAimOrFiring);
		if (bReloadingNow)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponReload"));
		}
		else if (FlashSeconds > 0.0)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.AdditiveRecoil"));
		}
		else if (bEquippingNow || bUnequippingNow)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponEquip"));
		}
	}
	else if (Item == ESpaceItem::Pistol)
	{
		Br.bInSmartObjectSlot = false;
		Br.ActiveSlotKind = NAME_None;
		Br.ContextualAnimAssetPath.Reset();
		Br.bHasSeatHipTarget = false;
		Br.SeatHipTargetWorldCm = FVector::ZeroVector;
		Br.bWeaponPistol = !(bUnequippingNow && (VisualItemInHand == ESpaceItem::Rifle));
		Br.AimOffsetYawDeg = AimOffsetYawDegCached;
		Br.AimOffsetPitchDeg = AimOffsetPitchDegCached;
		ApplyCalibratedWeaponLeftHandIK(ESpaceItem::Pistol, bAimOrFiring);
		if (bReloadingNow)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponReload"));
		}
		else if (FlashSeconds > 0.0)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.AdditiveRecoil"));
		}
		else if (bEquippingNow || bUnequippingNow)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponEquip"));
		}
	}
	else
	{
		Br.bInSmartObjectSlot = false;
		Br.ActiveSlotKind = NAME_None;
		Br.ContextualAnimAssetPath.Reset();
		Br.bHasSeatHipTarget = false;
		Br.SeatHipTargetWorldCm = FVector::ZeroVector;
		Br.LeftHandIKWorldCm = FVector::ZeroVector;
		Br.RightHandIKWorldCm = FVector::ZeroVector;
		Br.HandIKAlpha = 0.0f;
		Br.HeldPropId = NAME_None;
		if (bUnequippingNow)
		{
			Br.bWeaponPistol = (VisualItemInHand == ESpaceItem::Pistol);
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponEquip"));
		}
		else if (MeleeStrikeActiveSec > 0.0)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.MeleeStrike"));
		}
		else if (bEquippingNow)
		{
			Br.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponEquip"));
		}
	}
	SyncDrinkPose(Br);
	UpdateReceiverPose(Br);
}

void ASpaceCharacter::Fire(const FVector& From, const FVector& Along)
{
	const FItemSpec& InHand = Items[static_cast<int32>(Item)];
	const UStaticMeshComponent* Gun = Item == ESpaceItem::Pistol ? Pistol : Rifle;
	++ShotsFired;
	if (ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>())
	{
		Game->Noise(From, this, 9000.0);
	}
	FHitResult Hit;
	FCollisionQueryParams Query(FName(TEXT("Shot")), true, this);
	FVector End = From + Along * ShotReachCm;
	if (GetWorld()->LineTraceSingleByChannel(Hit, From, End, ECC_Visibility, Query))
	{
		++ShotsHit;
		End = Hit.ImpactPoint;
		if (ISpaceDamageable* Hurt = Cast<ISpaceDamageable>(Hit.GetActor()))
		{
			const ASpaceNpc* Person = Cast<ASpaceNpc>(Hit.GetActor());
			const bool bStood = Person && !Person->IsOutOfIt();
			Hurt->TakeHit(ShotDamage(), End, this);
			if (bStood) { SpaceFootHud::Struck(Person->IsOutOfIt()); }
		}
		if (!Marks.IsEmpty())
		{
			UStaticMeshComponent* Mark = Marks[NextMark];
			NextMark = (NextMark + 1) % Marks.Num();
			Mark->SetWorldLocation(End);
			Mark->SetVisibility(true);
		}
		if (UPrimitiveComponent* Struck = Hit.GetComponent(); Struck && Struck->IsSimulatingPhysics())
		{
			Struck->AddImpulseAtLocation(Along * InHand.ImpulseCm, End);
		}
	}

	ASpaceNpc::Whistle(GetWorld(), From, End, this);
	// A bright streak from the muzzle to where the shot landed, for an instant.
	const FVector Muzzle = Gun ? Gun->GetComponentTransform().TransformPosition(InHand.MuzzleCm) : From;
	const FVector Path = End - Muzzle;
	if (Tracer)
	{
		Tracer->SetWorldLocationAndRotation((Muzzle + End) * 0.5, FRotationMatrix::MakeFromZ(Path.GetSafeNormal()).Rotator());
		Tracer->SetWorldScale3D(FVector(0.012, 0.012, Path.Size() / 100.0));
		Tracer->SetVisibility(true);
	}
	MuzzleFlash->SetWorldLocation(Muzzle + Path.GetSafeNormal() * 8.0);
	MuzzleFlash->SetIntensity(InHand.FlashLumens);
	FlashSeconds = FlashHoldSeconds;
	AimHoldSeconds = 0.65;
	WeaponRecoilKickAlpha = 1.0f;
	++PlayerRecoilPulseId;
	PitchRad += InHand.KickRad;
	if (USpaceAnimInstance* Pose = Animation())
	{
		Pose->Bridge.bWeaponPistol = (Item == ESpaceItem::Pistol);
		Pose->Bridge.RecoilPulseId = PlayerRecoilPulseId;
		Pose->Bridge.ActiveCombatMontageSlot = FName(TEXT("UpperBody.AdditiveRecoil"));
		Pose->Fire();
	}
}

void ASpaceCharacter::Hear(const FString& Who, const FString& Words, const double HoldSec)
{
	Speaker = Who;
	Speech = Words;
	// Long enough to read: a couple of seconds and a little more for every word.
	SpeechUntil = GetWorld()->GetTimeSeconds() + HoldSec + 0.06 * Words.Len();
}

double ASpaceCharacter::HeardFresh() const
{
	return Speech.IsEmpty() ? 0.0 : FMath::Clamp((SpeechUntil - GetWorld()->GetTimeSeconds()) / 0.6, 0.0, 1.0);
}

int32 ASpaceCharacter::Carries(const ESpaceItem Which) const
{
	const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	if (!Game || Which == ESpaceItem::Hands)
	{
		return -1;
	}
	// The best of its kind in the pack: pistols and rifles are told apart by their picture.
	const TCHAR* Kind = Which == ESpaceItem::Pistol ? TEXT("pistol") : TEXT("rifle");
	int32 Best = -1;
	double BestPower = 0.0;
	const FSpaceInventory& Pack = Game->Pack();
	for (int32 Index = 0; Index < Pack.Num(); ++Index)
	{
		const FSpaceItemType& Type = SpaceItems::Type(Pack.Stacks()[Index].Type);
		const double Power = Type.Power * (0.6 + 0.4 * Pack.Stacks()[Index].Condition);
		if (Type.Kind == ESpaceItemKind::Weapon && Type.Glyph == Kind && Power > BestPower)
		{
			Best = Index;
			BestPower = Power;
		}
	}
	return Best;
}

double ASpaceCharacter::ShotDamage() const
{
	const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	const int32 Stack = Carries(Item);
	if (!Game || Stack < 0)
	{
		return Item == ESpaceItem::Pistol ? 22.0 : 16.0;
	}
	const FSpaceStack& Gun = Game->Pack().Stacks()[Stack];
	// (The player's own hand is steadier and surer with practice; anyone else's is as it is.)
	const double Practice = Game->IsPlayerCharacter(this) ? 1.0 + 0.04 * Game->Skills().Level(ESpaceSkill::Marksmanship) : 1.0;
	return SpaceItems::Type(Gun.Type).Power * (0.6 + 0.4 * Gun.Condition) * Practice;
}

int32 ASpaceCharacter::MaxMagazineRounds() const
{
	const int32 Pack = SpaceItems::Find(TEXT("charge_pack"));
	const int32 PackSize = Pack >= 0 ? static_cast<int32>(SpaceItems::Type(Pack).Power) : 30;
	return FMath::Max(PackSize, 12);
}

bool ASpaceCharacter::HasChargePackInBelt() const
{
	const UWorld* CurWorld = GetWorld();
	const ASpaceGameMode* Game = CurWorld ? CurWorld->GetAuthGameMode<ASpaceGameMode>() : nullptr;
	if (!Game)
	{
		return true;
	}
	const int32 Pack = SpaceItems::Find(TEXT("charge_pack"));
	return Pack >= 0 && Game->Pack().Count(Pack) > 0;
}

bool ASpaceCharacter::ConsumeChargePackForReload()
{
	const UWorld* CurWorld = GetWorld();
	ASpaceGameMode* Game = CurWorld ? CurWorld->GetAuthGameMode<ASpaceGameMode>() : nullptr;
	const int32 Pack = SpaceItems::Find(TEXT("charge_pack"));
	if (!Game || (Pack >= 0 && Game->Pack().Remove(Pack, 1) > 0))
	{
		Rounds = MaxMagazineRounds();
		return true;
	}
	return false;
}

bool ASpaceCharacter::StartReload()
{
	if (ReloadTimerSec > 0.0 || UnequipTimerSec > 0.0 || Item == ESpaceItem::Hands || Carried != nullptr
		|| bRiding || bSeatedInShip || bPlayerSmartClaimActive || IsDown())
	{
		return false;
	}
	if (Rounds >= MaxMagazineRounds())
	{
		return false;
	}
	if (!HasChargePackInBelt())
	{
		return false;
	}
	ReloadTimerSec = ReloadDurationSec;
	if (USpaceAnimInstance* Pose = Animation())
	{
		Pose->Bridge.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponReload"));
	}
	return true;
}

bool ASpaceCharacter::Loaded()
{
	if (Rounds > 0)
	{
		--Rounds;
		return true;
	}
	if (ConsumeChargePackForReload() && Rounds > 0)
	{
		--Rounds;
		return true;
	}
	return false;
}

void ASpaceCharacter::TakeHit(const double Damage, const FVector& AtCm, AActor* By)
{
	if (Health > 0.0)
	{
		// What is worn stops some of it, and is the worse for it.
		double Stopped = 0.0;
		if (ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>())
		{
			const int32 Worn = Game->Pack().Best(ESpaceItemKind::Apparel);
			if (Worn >= 0)
			{
				Stopped = SpaceItems::Type(Game->Pack().Stacks()[Worn].Type).Power * (0.4 + 0.6 * Game->Pack().Stacks()[Worn].Condition);
				Game->Pack().Wear(Worn, static_cast<float>(Damage * 0.002));
			}
		}
		Health = FMath::Max(0.0, Health - Damage * (1.0 - Stopped));
		HurtClock = 0.0;
		if (By && By != this) { SpaceFootHud::Hurt(By->GetActorLocation()); }
		if (Health <= 0.0)
		{
			CancelTraversal();
			ReleasePlayerSmartObjectClaim(/*bStepToEntryStand=*/false);
			ReleasePlayerCoverClaim(/*bRestoreStandingCapsule=*/true);
			SetManualCrouch(false);
			ReloadTimerSec = 0.0;
		}
		else
		{
			// Directional hit-react flinch (scaled to 0.35x in 1P for camera comfort, full 1.0x in 3P).
			const FVector SourceWorldCm = By ? By->GetActorLocation() : AtCm;
			const FVector ToSource = (SourceWorldCm - GetActorLocation()).GetSafeNormal();
			FVector LocalHitDir(1.0, 0.0, 0.0);
			if (!ToSource.IsNearlyZero())
			{
				LocalHitDir = FVector(
					FVector::DotProduct(ToSource, GetActorForwardVector()),
					FVector::DotProduct(ToSource, GetActorRightVector()),
					FVector::DotProduct(ToSource, GetActorUpVector()));
				if (LocalHitDir.IsNearlyZero(1.0e-4))
				{
					LocalHitDir = FVector(1.0, 0.0, 0.0);
				}
				else
				{
					LocalHitDir.Normalize();
				}
			}
			PlayerHitReactDirLocal = LocalHitDir;
			PlayerHitReactSeverity = (Damage >= 24.0) ? 2 : ((Damage >= 12.0) ? 1 : 0);
			// Through their own eyes a flinching body is an arm across the lens and a gun gone from view: the gun is knocked instead, and the display says from where.
			static const bool bPriorFlinch = FParse::Param(FCommandLine::Get(), TEXT("PriorEyeFlinch"));
			const bool bOwnView = ThirdPersonBlend01 < .5f && !bPriorFlinch;
			if (bOwnView) { WeaponRecoilKickAlpha = FMath::Max(WeaponRecoilKickAlpha, Damage >= 24. ? 1.f : .6f); }
			else { ++PlayerHitReactPulseId; }
			if (USpaceAnimInstance* Pose = bOwnView ? nullptr : Animation())
			{
				const float HitScale = FMath::Lerp(FirstPersonHitReactScale, 1.0f, FMath::Clamp(ThirdPersonBlend01, 0.0f, 1.0f));
				Pose->HitReactDirLocal = PlayerHitReactDirLocal;
				Pose->HitReactSeverity = PlayerHitReactSeverity;
				Pose->HitReactWeightScale = HitScale;
				Pose->HitReactPulseId = PlayerHitReactPulseId;
			}
		}
	}
}

void ASpaceCharacter::Revive()
{
	Health = 100.0;
	HurtClock = 100.0;
}

FVector ASpaceCharacter::LookDirection() const
{
	const planet::Vec3d Up = planet::normalized(PlanetUnreal::ToPlanetPosition(GetActorUpVector() * 100.0));
	return PlanetUnreal::Direction(Heading * FMath::Cos(PitchRad) + Up * FMath::Sin(PitchRad));
}
