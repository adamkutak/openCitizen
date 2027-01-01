#include "SpaceAnimInstance.h"
#include "SpaceDailyLife.h"
#include "SpaceReceiverMotion.h"
#include "SpaceShoulderRig.h"
#include "SpaceBenchWorld.h"
#include "SpaceBenchFeet.h"
#include "SpaceDayTrip.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SpaceCharacter.h"
#include "SpaceMetaHuman.h"
#include "SpaceReload.h"
#include "SpaceBenchWork.h"
#include "SpaceGroundPose.h"
#include "SpaceDailyPose.h"
#include "SpaceDailySolve.h"
#include "SpaceGait.h"
#include "SpaceBodyTape.h"
#include "SpaceDailyCapture.h"
#include "SpaceWalks.h"
#include "SpaceBodyWaits.h"
#include "SpaceBodyHands.h"
#include "SpaceBodyHold.h"
#include "SpaceFightHold.h"
#include "SpaceFightNet.h"
#include "SpaceFightSling.h"
#include "SpaceFightLegs.h"
#include "SpaceFightArmsDown.h"
#include "SpaceBodyGuard.h"
#include "SpaceBodySink.h"
#include "SpaceFightCost.h"
#include "SpaceFightFall.h"
#include "SpaceBodyEase.h"
#include "SpaceBodyFeet.h"
#include "SpaceBodyAhead.h"
#include "SpaceBodyRest.h"
#include "SpaceBodyBlend.h"
#include "SpaceBodyLegs.h"
#include "SpaceBodyDescend.h"
#include "SpaceBodyStairs.h"
#include "SpaceBodyLevel.h"
#include "SpaceBodyHinge.h"
#include "SpaceBodyPace.h"
#include "SpaceBodyWrist.h"
#include "SpaceBodyRise.h"
#include "SpaceBodyGun.h"
#include "SpaceBodyOwn.h"
#include "SpaceBodyLies.h"
#include "SpaceBodySlack.h"
#include "SpaceBodyUpright.h"
#include "SpaceBodyPalm.h"
#include "SpaceBodyKnee.h"
#include "SpaceBodyNeck.h"
#include "SpaceBodyChin.h"
#include "SpaceBodyRound.h"
#include "SpaceBodyBearing.h"
#include "SpaceBodySwivel.h"
#include "SpaceBodyHeft.h"
#include "SpaceBodyReach.h"
#include "SpaceBodyManner.h"
#include "SpaceBodyStance.h"
#include "SpaceBodyStep.h"
#include "SpaceBodySeat.h"
#include "SpaceBodySteps.h"
#include "SpacePlayerStride.h"
#include "SpacePlayerCrouch.h"
#include "SpaceGroundProfile.h"
#include "SpaceResidentStride.h"
#include "SpaceWyvernHelm.h"
#include "SpaceWyvernTransfer.h"
#include "SpaceCourierMotion.h"
#include "SpaceSite.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/Skeleton.h"
#include "AnimationRuntime.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "BonePose.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/MemStack.h"
#include "Misc/PackageName.h"
#include "PoseSearch/PoseSearchDatabase.h"
#if WITH_EDITOR
#include "PoseSearch/PoseSearchDerivedData.h"
#endif
#include "PoseSearch/PoseSearchHistory.h"
#include "PoseSearch/PoseSearchLibrary.h"
#include "PoseSearch/PoseSearchSchema.h"
#include <atomic>
#include <initializer_list>

bool SpacePlayerStride::Enabled()
{
	static const bool bEnabled = !FParse::Param(FCommandLine::Get(), TEXT("LegacyPlayerMotion"));
	return bEnabled;
}

bool SpaceResidentStride::Enabled()
{
	static const bool bEnabled = !FParse::Param(FCommandLine::Get(), TEXT("LegacyResidentStride"));
	return bEnabled;
}

bool SpaceResidentStride::IndividualWalks()
{
	static const bool bVaried = !FParse::Param(FCommandLine::Get(), TEXT("UniformResidentWalk"));
	return bVaried && Enabled();
}

bool SpaceAttention::WalkingTurns()
{
	static const bool bTurns = !FParse::Param(FCommandLine::Get(), TEXT("LegacyWalkTurns"));
	return bTurns && SpaceResidentStride::Enabled();
}

bool SpacePlayerCrouch::Enabled()
{
	static const bool bEnabled = !FParse::Param(FCommandLine::Get(), TEXT("LegacyPilotCrouch"));
	return bEnabled && SpacePlayerStride::Enabled();
}

namespace { bool HandsWanted(const ASpaceNpc* Who, bool bAct, bool bHeld, bool bBagsMay = false); } // (further down)

namespace
{
	FName ResidentWalkTake()
	{
		static const FName Take(TEXT("MH_M_Neutral_Walk_Loop_F"));
		return Take;
	}

	FName PilotCrouchTake(bool Lower)
	{
		static const FName Entry(TEXT("MH_MM_Unarmed_Crouch_Entry"));
		static const FName Exit(TEXT("MH_MM_Unarmed_Crouch_Exit"));
		return Lower ? Entry : Exit;
	}

	FName PilotStrideTake(SpacePlayerStride::ETake Take)
	{
		static const FName Names[] = {
			NAME_None,
			TEXT("MH_M_Relaxed_Walk_Start_F_Lfoot"), TEXT("MH_M_Relaxed_Walk_Start_F_Rfoot"),
			TEXT("MH_M_Relaxed_Run_Start_F_Lfoot"), TEXT("MH_M_Relaxed_Run_Start_F_Rfoot"),
			TEXT("MH_M_Relaxed_Sprint_Start_F_Lfoot"), TEXT("MH_M_Relaxed_Sprint_Start_F_Rfoot"),
			TEXT("MH_M_Relaxed_Walk_Stop_F_Lfoot"), TEXT("MH_M_Relaxed_Walk_Stop_F_Rfoot"),
			TEXT("MH_M_Relaxed_Run_Stop_F_Lfoot"), TEXT("MH_M_Relaxed_Run_Stop_F_Rfoot"),
			TEXT("MH_M_Relaxed_Sprint_Stop_F_Lfoot"), TEXT("MH_M_Relaxed_Sprint_Stop_F_Rfoot"),
			TEXT("MH_M_Relaxed_Stand_Turn_090_L"), TEXT("MH_M_Relaxed_Stand_Turn_090_R")
		};
		static_assert(UE_ARRAY_COUNT(Names)==static_cast<int32>(SpacePlayerStride::ETake::Count));
		return Names[static_cast<int32>(Take)];
	}

	FName PilotGradeTake(bool bUp, bool bRun)
	{
		static const FName Names[] = {
			TEXT("MH_M_Relaxed_Walk_Slope_down_Loop_F"), TEXT("MH_M_Relaxed_Walk_Slope_up_Loop_F"),
			TEXT("MH_M_Relaxed_Run_Slope_down_Loop_F"), TEXT("MH_M_Relaxed_Run_Slope_up_Loop_F")
		};
		return Names[(bUp ? 1 : 0)+(bRun ? 2 : 0)];
	}

	struct FPilotGround
	{
		SpaceGround::FProfile Surface;
		SpaceGround::FGrade Source;
		bool bStable = false;
		bool bForward = false;
		bool bLanding = false;

		bool TracksTread() const { return bStable && (Surface.Stairs() || bLanding); }

		// Only called for the moving character's grounded body on the
		// game thread. The worker gets this immutable surface in mesh space.
		void Sample(const AActor& Walker, const FTransform& Mesh, SpaceGround::FFlight Flight,
			SpaceResidentStride::FSurvey* Survey = nullptr)
		{
			const UWorld* World = Walker.GetWorld();
			if (Survey) { Survey->Support=SpaceResidentStride::ESupport::Sweep; }
			if (!World) { Surface = {}; return; }
			FCollisionQueryParams Query(TEXT("PilotFooting"),false,&Walker);
			FCollisionResponseParams Responses;
			Responses.CollisionResponse.SetResponse(ECC_Pawn,ECR_Ignore);
			const auto Probe = [&](double X,double Y)
			{
				FHitResult Hit;
				SpaceGround::FPlane Plane;
				const FVector Start = Mesh.TransformPosition(FVector(X,Y,82.));
				const FVector End = Mesh.TransformPosition(FVector(X,Y,-92.));
				if (World->LineTraceSingleByChannel(Hit,Start,End,ECC_Visibility,Query,Responses) && !Hit.bStartPenetrating)
				{
					const FVector Normal = Mesh.InverseTransformVectorNoScale(Hit.ImpactNormal);
					if (Normal.Z>.73)
					{
						Plane = {Mesh.InverseTransformPosition(Hit.ImpactPoint).Z,-Normal.X/Normal.Z,-Normal.Y/Normal.Z,true};
					}
				}
				return Plane;
			};
			const auto Vertical = [&](double Y) { return Probe(0.,Y); };
			const auto Riser = [&](double A, double B, double ZA, double ZB)
			{
				const double Z = .5*(ZA+ZB);
				const FVector Low = Mesh.TransformPosition(FVector(0.,ZA<ZB ? A : B,Z));
				const FVector High = Mesh.TransformPosition(FVector(0.,ZA<ZB ? B : A,Z));
				FHitResult Hit;
				if (World->LineTraceSingleByChannel(Hit,Low,High,ECC_Visibility,Query,Responses) && !Hit.bStartPenetrating)
				{
					const FVector N = Mesh.InverseTransformVectorNoScale(Hit.ImpactNormal);
					if (FMath::Abs(N.Y)>.6)
					{
						return SpaceGround::FEdge{Mesh.InverseTransformPosition(Hit.ImpactPoint).Y,-N.X/N.Y};
					}
				}
				// Open risers have no vertical face. Locate the edge of the
				// next tread to within two centimetres instead.
				for (int32 J=0; J<2; ++J)
				{
					const double Mid = .5*(A+B);
					const auto Plane = Vertical(Mid);
					if (!Plane.Hit) { break; }
					if (FMath::Abs(Plane.Z-ZA)<2.) { A=Mid; } else { B=Mid; }
				}
				return SpaceGround::FEdge{.5*(A+B),0.};
			};
			static const bool bPriorBevel = SpaceGround::bPriorBevel = FParse::Param(FCommandLine::Get(),TEXT("PriorBevel"));
			Surface.Trace(Vertical,Riser,Flight,Survey!=nullptr);
			if (Flight.Run>0. && !Surface.Valid) { Surface.FollowStairs(Vertical,Riser,Flight); }
			if (Survey)
			{
				Survey->Support=SpaceResidentStride::Fit(Surface,[&](double X){ return Probe(X,0.); });
			}
		}
	};

	const TCHAR* ClipFolder = TEXT("/Game/Characters/Mannequins/Anims");
	const TCHAR* MetaHumanClipFolder = TEXT("/Game/Animation/MetaHuman/Locomotion");
	const TCHAR* MetaHumanRetargetedFolder = TEXT("/Game/Animation/MetaHuman/Retargeted");

	// All 11 canonical Epic GASP + Lyra UPoseSearchDatabase asset paths (lazily loaded once on Game Thread).
	const TCHAR* DbPathUnarmedWalkRelaxed = TEXT("/Game/Animation/GASP/Databases/PSD_Unarmed_WalkRelaxed");
	const TCHAR* DbPathUnarmedWalkBrisk   = TEXT("/Game/Animation/GASP/Databases/PSD_Unarmed_WalkBrisk");
	const TCHAR* DbPathUnarmedJogSprint   = TEXT("/Game/Animation/GASP/Databases/PSD_Unarmed_JogSprint");
	const TCHAR* DbPathCarryCargoCrate    = TEXT("/Game/Animation/GASP/Databases/PSD_Carry_CargoCrate");
	const TCHAR* DbPathSeatedSocial       = TEXT("/Game/Animation/GASP/Databases/PSD_Seated_CivilianSocial");
	const TCHAR* DbPathSeatedShipCrew     = TEXT("/Game/Animation/GASP/Databases/PSD_Seated_ShipCrew");
	const TCHAR* DbPathArmedRifleLowReady = TEXT("/Game/Animation/GASP/Databases/PSD_Armed_Rifle_LowReady");
	const TCHAR* DbPathArmedRifleADS      = TEXT("/Game/Animation/GASP/Databases/PSD_Armed_Rifle_ADS");
	const TCHAR* DbPathCombatCoverLow     = TEXT("/Game/Animation/GASP/Databases/PSD_Combat_CoverLow");
	const TCHAR* DbPathCombatCoverHigh    = TEXT("/Game/Animation/GASP/Databases/PSD_Combat_CoverHigh");
	const TCHAR* DbPathCombatUnarmedCQC   = TEXT("/Game/Animation/GASP/Databases/PSD_Combat_UnarmedCQC");

	const TCHAR* AllPopulatedMotionMatchingDatabases[11] = {
		DbPathUnarmedWalkRelaxed,
		DbPathUnarmedWalkBrisk,
		DbPathUnarmedJogSprint,
		DbPathCarryCargoCrate,
		DbPathSeatedSocial,
		DbPathSeatedShipCrew,
		DbPathArmedRifleLowReady,
		DbPathArmedRifleADS,
		DbPathCombatCoverLow,
		DbPathCombatCoverHigh,
		DbPathCombatUnarmedCQC,
	};

	FTransformTrajectory ConvertCharTrajectoryToMeshCompSpace(const FTransformTrajectory& InCharLocal)
	{
		FTransformTrajectory Out;
		Out.Samples.Reserve(InCharLocal.Samples.Num());
		for (const FTransformTrajectorySample& Sample : InCharLocal.Samples)
		{
			FTransformTrajectorySample CompSample;
			// Character Actor Local (+X Forward, +Y Right, +Z Planet-Up) ->
			// MetaHuman Body Component Space (+X Left, +Y Forward, +Z Planet-Up).
			CompSample.Position = FVector(-Sample.Position.Y, Sample.Position.X, Sample.Position.Z);
			CompSample.Facing = Sample.Facing;
			CompSample.TimeInSeconds = Sample.TimeInSeconds;
			Out.Samples.Add(CompSample);
		}
		return Out;
	}

	// Travel directions the clips come in, clockwise from straight ahead, 45 degrees apart.
	const TCHAR* DirectionNames[8] = {TEXT("Fwd"), TEXT("Fwd_Right"), TEXT("Right"), TEXT("Bwd_Right"), TEXT("Bwd"), TEXT("Bwd_Left"),
		TEXT("Left"), TEXT("Fwd_Left")};

	// Speeds, metres a second: below WalkFull the idle is mixed in; between JogStart and JogFull
	// walking gives way to jogging. The clips are played faster or slower to match the ground.
	// Full translation at a deliberate walk. A 3.2 m/s player is already
	// jogging. Holding the walk/run midpoint there blended incompatible
	// support phases and made both feet skate.
	constexpr float WalkFull = .77f;
	constexpr float JogStart = 2.15f;
	constexpr float JogFull = 3.1f;
	constexpr float WalkClipSpeed = 1.62f;
	constexpr float JogClipSpeed = 4.05f;
	constexpr float AimRangeRad = 1.05f; // the aim poses are for about 60 degrees up and down
	constexpr float MaxLookAtRad = 70.0f * (UE_PI / 180.0f); // +/-70 deg comfortable MetaHuman look cone

	// Foot-lock IK sphere-sweep envelope along -PlanetUpWorld (15 cm foot sole diameter bridges open catwalk grates).
	constexpr double FootTraceUpCm = 26.0;
	constexpr double FootTraceDownCm = 42.0;
	constexpr float MaxFootOffsetCm = 18.0f;
	constexpr float FootSoleSweepRadiusCm = 7.5f;
	constexpr double MinFootWalkableNormalDot = 0.65; // ~49.5 deg max slope; rejects handrails, walls, and vertical curb sides
	constexpr float FootLedgeDropGuardCm = 16.0f;
	constexpr float MaxFootPelvisDropCm = 14.0f;

	std::atomic<int32> GStraightenSpineMetaHumanCalls{0};
	std::atomic<int32> GSitAstrideSmartObjectCalls{0};
	std::atomic<int32> GMotionMatchSearchCalls{0};
	std::atomic<int32> GMotionMatchHitCalls{0};

	FName OverlayToName(const ESpaceLocomotionOverlay InOverlay)
	{
		switch (InOverlay)
		{
		case ESpaceLocomotionOverlay::RelaxedWalk:                return FName(TEXT("RelaxedWalk"));
		case ESpaceLocomotionOverlay::BriskWalk:                  return FName(TEXT("BriskWalk"));
		case ESpaceLocomotionOverlay::Jog:                        return FName(TEXT("Jog"));
		case ESpaceLocomotionOverlay::CarryCargoCrateTwoHand:     return FName(TEXT("CarryCargoCrateTwoHand"));
		case ESpaceLocomotionOverlay::HoldDrinkGlass:             return FName(TEXT("HoldDrinkGlass"));
		case ESpaceLocomotionOverlay::ArmedPatrolRifleLow:        return FName(TEXT("ArmedPatrolRifleLow"));
		case ESpaceLocomotionOverlay::ArmedAimRifle:              return FName(TEXT("ArmedAimRifle"));
		case ESpaceLocomotionOverlay::CombatCoverLow:             return FName(TEXT("CombatCoverLow"));
		case ESpaceLocomotionOverlay::CombatCoverHigh:            return FName(TEXT("CombatCoverHigh"));
		case ESpaceLocomotionOverlay::HandToHandGuard:            return FName(TEXT("HandToHandGuard"));
		case ESpaceLocomotionOverlay::SeatedPilotPrimary:         return FName(TEXT("SeatedPilotPrimary"));
		case ESpaceLocomotionOverlay::SeatedEngineeringSecondary: return FName(TEXT("SeatedEngineeringSecondary"));
		case ESpaceLocomotionOverlay::SeatedBarDrink:             return FName(TEXT("SeatedBarDrink"));
		case ESpaceLocomotionOverlay::SeatedDinerEat:             return FName(TEXT("SeatedDinerEat"));
		case ESpaceLocomotionOverlay::SeatedTransitIdle:          return FName(TEXT("SeatedTransitIdle"));
		case ESpaceLocomotionOverlay::OperateWallPanel:           return FName(TEXT("OperateWallPanel"));
		default:                                                  return FName(TEXT("RelaxedWalk"));
		}
	}

	FName GestureToName(const ESpaceConversationGesture InGesture)
	{
		switch (InGesture)
		{
		case ESpaceConversationGesture::IdleListen:         return FName(TEXT("IdleListen"));
		case ESpaceConversationGesture::NodAgree:           return FName(TEXT("NodAgree"));
		case ESpaceConversationGesture::ExplainHands:       return FName(TEXT("ExplainHands"));
		case ESpaceConversationGesture::LaughCheerful:      return FName(TEXT("LaughCheerful"));
		case ESpaceConversationGesture::CrossArmsDefensive: return FName(TEXT("CrossArmsDefensive"));
		case ESpaceConversationGesture::PointArgumentAngry: return FName(TEXT("PointArgumentAngry"));
		case ESpaceConversationGesture::SipDrink:           return FName(TEXT("SipDrink"));
		case ESpaceConversationGesture::EatBite:            return FName(TEXT("EatBite"));
		case ESpaceConversationGesture::CheckDatapad:       return FName(TEXT("CheckDatapad"));
		default:                                            return FName(TEXT("IdleListen"));
		}
	}

	void BuildPlanetTangentBasis(
		const FVector& ActorForward,
		const FVector& PlanetUpWorld,
		FVector& OutTangentFwd,
		FVector& OutTangentRight,
		FVector& OutSafeUp)
	{
		OutSafeUp = PlanetUpWorld.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		FVector FwdProj = ActorForward - OutSafeUp * FVector::DotProduct(ActorForward, OutSafeUp);
		if (FwdProj.IsNearlyZero(1.0e-5))
		{
			const FVector RefAxis = (FMath::Abs(OutSafeUp.Z) < 0.9) ? FVector::UpVector : FVector::ForwardVector;
			FwdProj = FVector::CrossProduct(RefAxis, OutSafeUp);
		}
		OutTangentFwd = FwdProj.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
		OutTangentRight = FVector::CrossProduct(OutSafeUp, OutTangentFwd).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);
	}

	bool IsClipCompatible(const UAnimSequence* Clip, const FBoneContainer& Bones)
	{
		if (!Clip || !Bones.IsValid())
		{
			return false;
		}
		const USkeleton* ClipSkel = Clip->GetSkeleton();
		const USkeleton* PoseSkel = Bones.GetSkeletonAsset();
		if (!ClipSkel || !PoseSkel)
		{
			return false;
		}
		if (ClipSkel == PoseSkel)
		{
			return true;
		}
		if (const USkeletalMesh* PoseMesh = Bones.GetSkeletalMeshAsset())
		{
			return ClipSkel->IsCompatibleMesh(PoseMesh);
		}
		return false;
	}

	bool IsClipCompatibleWithOwner(
		const UAnimSequence* Clip,
		const USkeletalMesh* OwnerMesh,
		const USkeleton* OwnerSkel)
	{
		if (!Clip)
		{
			return false;
		}
		if (!OwnerMesh && !OwnerSkel)
		{
			return true;
		}
		const USkeleton* ClipSkel = Clip->GetSkeleton();
		if (!ClipSkel)
		{
			return false;
		}
		if (OwnerSkel && ClipSkel == OwnerSkel)
		{
			return true;
		}
		if (OwnerMesh)
		{
			return ClipSkel->IsCompatibleMesh(OwnerMesh);
		}
		return false;
	}

	/**
	 * Legacy spacesuit spine straightening (disabled for MetaHumans via ShouldApplyStraightenSpine).
	 */
	void StraightenSpine(FCompactPose& Pose, const float Keep)
	{
		const FBoneContainer& Bones = Pose.GetBoneContainer();
		if (!Bones.IsValid() || Pose.GetNumBones() <= 0)
		{
			return;
		}
		const auto Find = [&Bones](const TCHAR* Name)
		{
			const int32 Mesh = Bones.GetPoseBoneIndexForBoneName(FName(Name));
			return Mesh == INDEX_NONE ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh));
		};
		const auto MeshRotation = [&Pose](FCompactPoseBoneIndex Bone)
		{
			FQuat Rotation = Pose[Bone].GetRotation();
			for (FCompactPoseBoneIndex Parent = Pose.GetParentBoneIndex(Bone); Parent.IsValid(); Parent = Pose.GetParentBoneIndex(Parent))
			{
				Rotation = Pose[Parent].GetRotation() * Rotation;
			}
			return Rotation;
		};
		const TCHAR* SpineNames[5] = {TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03"), TEXT("spine_04"), TEXT("spine_05")};
		const TCHAR* KeptNames[3] = {TEXT("clavicle_l"), TEXT("clavicle_r"), TEXT("neck_01")};
		FCompactPoseBoneIndex Kept[3] = {Find(KeptNames[0]), Find(KeptNames[1]), Find(KeptNames[2])};
		FCompactPoseBoneIndex Chest = Find(SpineNames[4]);
		if (!Chest.IsValid())
		{
			Chest = Find(SpineNames[2]);
		}
		if (!Chest.IsValid())
		{
			return;
		}
		FQuat Aimed[3];
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Aimed[Index] = Kept[Index].IsValid() ? MeshRotation(Kept[Index]) : FQuat::Identity;
		}
		for (const TCHAR* Name : SpineNames)
		{
			const FCompactPoseBoneIndex Bone = Find(Name);
			if (Bone.IsValid())
			{
				Pose[Bone].SetRotation(FQuat::Slerp(Pose.GetRefPose(Bone).GetRotation(), Pose[Bone].GetRotation(), Keep));
			}
		}
		const FQuat ChestNow = MeshRotation(Chest);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (Kept[Index].IsValid() && Pose.GetParentBoneIndex(Kept[Index]) == Chest)
			{
				Pose[Kept[Index]].SetRotation((ChestNow.Inverse() * Aimed[Index]).GetNormalized());
			}
		}
	}

	/**
	 * Lays the body astride a speeder bike saddle (retired for Smart-Object slots via ShouldApplySitAstride).
	 */
	void SitAstride(FCompactPose& Pose, const FSpaceRidePose& Ride)
	{
		const FBoneContainer& Bones = Pose.GetBoneContainer();
		if (!Bones.IsValid() || Pose.GetNumBones() <= 0)
		{
			return;
		}
		const auto Find = [&Bones](const FString& Name)
		{
			const int32 Mesh = Bones.GetPoseBoneIndexForBoneName(FName(*Name));
			return Mesh == INDEX_NONE ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh));
		};
		const auto InBody = [&Pose](FCompactPoseBoneIndex Bone)
		{
			FTransform Out = Pose[Bone];
			for (FCompactPoseBoneIndex Parent = Pose.GetParentBoneIndex(Bone); Parent.IsValid(); Parent = Pose.GetParentBoneIndex(Parent))
			{
				Out = Out * Pose[Parent];
			}
			return Out;
		};
		const auto Turn = [&Pose, &InBody](FCompactPoseBoneIndex Bone, const FQuat& InBodyRotation)
		{
			const FCompactPoseBoneIndex Parent = Pose.GetParentBoneIndex(Bone);
			const FQuat Above = Parent.IsValid() ? InBody(Parent).GetRotation() : FQuat::Identity;
			Pose[Bone].SetRotation((Above.Inverse() * InBodyRotation).GetNormalized());
		};
		const auto Aim = [&](const FString& BoneName, const FString& NextName, const FVector& Toward)
		{
			const FCompactPoseBoneIndex Bone = Find(BoneName);
			const FCompactPoseBoneIndex NextBone = Find(NextName);
			if (!Bone.IsValid() || !NextBone.IsValid())
			{
				return;
			}
			const FTransform Now = InBody(Bone);
			const FVector Along = (InBody(NextBone).GetLocation() - Now.GetLocation()).GetSafeNormal();
			const FVector Want = (Toward - Now.GetLocation()).GetSafeNormal();
			if (!Along.IsNearlyZero() && !Want.IsNearlyZero())
			{
				// (combat) A thigh goes by way of straight ahead. The shortest turn from hanging down to pointing up is any of them: the legs of people
				// thrown through the air rolled over by 170 degrees in one frame, five frames running.
				static const bool bPriorRoll = FParse::Param(FCommandLine::Get(), TEXT("PriorThrownRoll"));
				if (!bPriorRoll && Ride.bThrown && BoneName.StartsWith(TEXT("thigh")))
				{
					const FVector Ahead(0., 1., 0.);
					Turn(Bone, FQuat::FindBetweenNormals(Ahead, Want) * FQuat::FindBetweenNormals(Along, Ahead) * Now.GetRotation());
					return;
				}
				Turn(Bone, FQuat::FindBetweenNormals(Along, Want) * Now.GetRotation());
			}
		};

		const TCHAR* Sides[2] = {TEXT("l"), TEXT("r")};
		FQuat FootStanding[2];
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FCompactPoseBoneIndex Foot = Find(FString::Printf(TEXT("foot_%s"), Sides[Side]));
			FootStanding[Side] = Foot.IsValid() ? InBody(Foot).GetRotation() : FQuat::Identity;
		}
		const double Lean = FMath::DegreesToRadians(Ride.LeanDeg);
		const FQuat Forward = FQuat::FindBetweenNormals(FVector::UpVector, FVector(0.0, FMath::Sin(Lean), FMath::Cos(Lean)));
		const FQuat Back = FQuat::FindBetweenNormals(FVector(0.0, FMath::Sin(Lean * 0.8), FMath::Cos(Lean * 0.8)), FVector::UpVector);
		if (const FCompactPoseBoneIndex Spine = Find(TEXT("spine_01")); Spine.IsValid() && !Ride.bLegsOnly)
		{
			Turn(Spine, Forward * InBody(Spine).GetRotation());
		}
		if (const FCompactPoseBoneIndex Neck = Find(TEXT("neck_01")); Neck.IsValid() && !Ride.bLegsOnly)
		{
			Turn(Neck, Back * InBody(Neck).GetRotation());
		}
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FString S = Sides[Side];
			Aim(TEXT("thigh_") + S, TEXT("calf_") + S, Ride.Knee[Side]);
			Aim(TEXT("calf_") + S, TEXT("foot_") + S, Ride.Ankle[Side]);
			if (const FCompactPoseBoneIndex Foot = Find(TEXT("foot_") + S); Foot.IsValid())
			{
				Turn(Foot, FootStanding[Side]);
			}
			if (!Ride.bLegsOnly)
			{
				Aim(TEXT("upperarm_") + S, TEXT("lowerarm_") + S, Ride.Elbow[Side]);
				Aim(TEXT("lowerarm_") + S, TEXT("hand_") + S, Ride.Wrist[Side]);
			}
		}
	}

	void ApplyDistributedLookAt(
		FCompactPose& Pose,
		const float YawRad,
		const float PitchRad,
		const TCHAR* const* BoneNames,
		const float* BoneShares,
		const int32 BoneCount,
		const float RollRad = 0.f)
	{
		const FBoneContainer& Bones = Pose.GetBoneContainer();
		for (int32 Index = 0; Index < BoneCount; ++Index)
		{
			const int32 MeshIdx = Bones.GetPoseBoneIndexForBoneName(FName(BoneNames[Index]));
			if (MeshIdx == INDEX_NONE)
			{
				continue;
			}
			const FCompactPoseBoneIndex Bone = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIdx));
			if (!Bone.IsValid())
			{
				continue;
			}
			FQuat Above = FQuat::Identity;
			for (FCompactPoseBoneIndex Parent = Pose.GetParentBoneIndex(Bone); Parent.IsValid(); Parent = Pose.GetParentBoneIndex(Parent))
			{
				Above = Pose[Parent].GetRotation() * Above;
			}
			FQuat Turn = FQuat(FVector::UpVector, YawRad * BoneShares[Index])
				* FQuat(FVector::ForwardVector, PitchRad * BoneShares[Index]);
			if (RollRad != 0.f) { Turn *= FQuat(FVector::RightVector, RollRad * BoneShares[Index]); }
			Pose[Bone].SetRotation((Above.Inverse() * Turn * Above * Pose[Bone].GetRotation()).GetNormalized());
		}
	}

	/** A clip whose head hangs (SpaceWalks::LiftOf): more of it from the foot of the neck, which came too far forward as well. */
	void LiftHead(FCompactPose& Pose, const float Rad)
	{
		static const TCHAR* const Neck[] = {TEXT("neck_01"), TEXT("neck_02")};
		static const float Shares[] = {.57f, .43f};
		if (Rad != 0.f) { ApplyDistributedLookAt(Pose, 0.f, Rad, Neck, Shares, 2); }
	}

	// In a close conversation an authored glance away should carry the hands
	// and shoulders, with the eyes returning to the visitor. Work in mesh space
	// (+Y faces forward) so the correction also holds on the far side of a moon.
	void AttendToSpeaker(FCompactPose& Pose, const float Yaw, const float Pitch, const float Weight,
		const SpaceSpeech::FCue& Cue, const float Resting)
	{
		const FBoneContainer& Bones = Pose.GetBoneContainer();
		const int32 MeshIdx = Bones.GetPoseBoneIndexForBoneName(TEXT("head"));
		if (MeshIdx == INDEX_NONE) { return; }
		FQuat Rest = FQuat::Identity;
		FQuat Posed = FQuat::Identity;
		const FCompactPoseBoneIndex Head = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIdx));
		if (!Head.IsValid()) { return; }
		for (auto Joint = Head; Joint.IsValid(); Joint = Pose.GetParentBoneIndex(Joint))
		{
			Rest = Bones.GetRefPoseTransform(Joint).GetRotation() * Rest;
			Posed = Pose[Joint].GetRotation() * Posed;
		}
		const FQuat Current = (Posed * Rest.Inverse()).GetNormalized();
		const FVector Looking = Current.RotateVector(FVector::RightVector);
		const float ActualYaw = static_cast<float>(FMath::Atan2(-Looking.X, Looking.Y));
		const float ActualPitch = static_cast<float>(FMath::Atan2(Looking.Z, Looking.Size2D()));
		const FQuat Upright = FQuat(FVector::UpVector,ActualYaw)*FQuat(FVector::ForwardVector,ActualPitch);
		const FVector ActualUp = Upright.UnrotateVector(Current.GetUpVector());
		const float ActualRoll = static_cast<float>(FMath::Atan2(ActualUp.X,ActualUp.Z));

		// Pitch about the turned head's side axis. A pitch about world X when
		// looking sideways produces a very visible sideways kink instead.
		const float Turn = FMath::Clamp(FMath::UnwindRadians(.74f*Yaw + Cue.Yaw - ActualYaw),-1.18f,1.18f);
		const float Lift = FMath::Clamp(.76f*Pitch + Cue.Pitch - ActualPitch,-.73f,.73f);
		// A standing worker can keep watching their task between glances.
		// Recover only the excessive head cant left by the base clip, using
		// the skull frame itself so yaw never turns into a lateral bend.
		const float Limit = FMath::Lerp(.135f, .061f, Weight);
		const float Lean = FMath::Clamp(ActualRoll*(1.f-.69f*Weight),-Limit,Limit) + Cue.Roll;
		const float Strength = FMath::Max(Weight,Resting);
		const float Gaze = Weight/FMath::Max(.001f,Strength);
		const FQuat Desired = FQuat(FVector::UpVector,ActualYaw+Turn*Gaze)
			* FQuat(FVector::ForwardVector,ActualPitch+Lift*Gaze) * FQuat(FVector::RightVector,Lean);
		const FQuat Correction = (Desired * Current.Inverse()).GetNormalized();
		const TCHAR* Chain[] = {TEXT("spine_05"),TEXT("neck_01"),TEXT("neck_02"),TEXT("head")};
		const bool bPinned = Cue.bConversation && !Cue.bHandsFree;
		const float Shares[] = {bPinned ? 0.f : .09f,bPinned ? .35f : .26f,.27f,.32f};
		float Carry = 0.f;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Chain); ++Index)
		{
			Carry += Shares[Index];
			const int32 JointIdx = Bones.GetPoseBoneIndexForBoneName(FName(Chain[Index]));
			if (JointIdx == INDEX_NONE) { continue; }
			const FCompactPoseBoneIndex Joint = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(JointIdx));
			if (!Joint.IsValid()) { continue; }
			FQuat Above = FQuat::Identity;
			for (auto Parent = Pose.GetParentBoneIndex(Joint); Parent.IsValid(); Parent = Pose.GetParentBoneIndex(Parent))
			{
				Above = Pose[Parent].GetRotation() * Above;
			}
			const FQuat Step = FQuat::Slerp(FQuat::Identity,Correction,Strength*Carry);
			Pose[Joint].SetRotation((Above.Inverse()*Step*Above*Pose[Joint].GetRotation()).GetNormalized());
			Carry = 0.f;
		}
	}

	enum class EServiceCarry : uint8 { None, Cup, Tray, Reader };

	struct FSmartObjectPoseParams
	{
		USpaceAnimInstance::FKitAnimation FieldKit;
		USpaceAnimInstance::FPanelAnimation Panel;
		float TabletHold = 0.f, TabletRead = 0.f, TabletGlance = 0.f;
		FTransform ScannerInMesh = FTransform::Identity;
		float ScannerGrip = 0.f;
		float ScannerPress = 0.f;
		float ScannerDial = 0.f;
		bool bOperateScanner = false;
		EServiceCarry CarryKind = EServiceCarry::None;
		bool bCarryFromChest = false;
		SpaceRefreshment::FPose CupMotion;
		SpaceCheckout::FTurn Checkout;
		float GreetingSecondsLeft = 0.f;
		SpaceHandGame::FThrow RoundHand;
		FVector ToPartner=FVector::ZeroVector;
		SpaceBenchWork::FPose Work;
		SpaceCounterService::FPose Table;
		FVector BarFront = FVector::ZeroVector;
		FVector PickupLocal = FVector::ZeroVector;
		float ReceiveAlpha = 0.f;
		FTransform ItemInWrist = FTransform::Identity;
		FQuat GripInWrist = FQuat::Identity;
		FVector RimCm = FVector::ZeroVector;
		FVector LipInHead = FVector::ZeroVector;
		bool bMetaHumanActive = false;
		bool bInSmartObject = false;
		bool bHasSeatHipTarget = false;
		FName ActiveSlotKind = NAME_None;
		ESpaceLocomotionOverlay Overlay = ESpaceLocomotionOverlay::RelaxedWalk;
		ESpaceConversationGesture Gesture = ESpaceConversationGesture::IdleListen;
		bool bIsSpeaking = false;
		bool bHasLeftHandLocal = false;
		bool bHasRightHandLocal = false;
		float FacesWork = 1.f; // 1 before what the hands are at, 0 turned well away from it
		FVector LeftHandLocalCm = FVector::ZeroVector;
		FVector RightHandLocalCm = FVector::ZeroVector;
		float HandIKAlpha = 0.0f;
		float GroundSpeedCm = 0.0f;
		float FreeHandWeight = 0.f;
		float StridePhase = 0.0f;
		float IdlePhaseSec = 0.0f;
		float LeftFootOffsetCm = 0.0f;
		float RightFootOffsetCm = 0.0f;

		// Phase B VS2 Combat, Cover, Weapon & CQC Pose Parameters
		FSpaceCombatOverlayEval CombatEval;
		uint8 CoverPeekMode = 0;
		float CoverPeekBlendAlpha = 0.0f;
		FVector CoverPeekOffsetLocalCm = FVector::ZeroVector;
		float CoverPelvisDropCm = 0.0f;
		FVector CoverNormalComp = FVector::ZeroVector;
		float RecoilKickbackCm = 0.0f;
		float RecoilPitchDeg = 0.0f;
		int32 MeleeActionCount = 0;
		float MeleeStrikeAlpha = 0.0f;

		// Real retargeted Epic GASP / Lyra mocap base flags (prevent double-bend over authentic mocap).
		bool bHasSeatedMocapBase = false;
		bool bHasCrouchMocapBase = false;
		bool bBlendingGaits = false;
		bool bHasMeleeMocapBase = false;
		bool bHasArmedMocapBase = false;

		// Calibrated Two-Hand Weapon/Prop Left-Hand IK & Seated Pelvis Surface Alignment
		bool bHasLeftHandIKTarget = false;
		FVector LeftHandIKTargetCompCm = FVector::ZeroVector;
		bool bHasLeftHandIKRot = false;
		FQuat LeftHandIKRotComp = FQuat::Identity;
		// Left wrist on the weapon's forward grip, in the space of hand_r.
		// The weapon hangs from that hand, so this holds in any pose.
		bool bSupportInHandR = false;
		FTransform SupportInHandR = FTransform::Identity;
		// The weapon in the holding hand, the point of it that stays put when it is
		// turned (its butt, or none for a sidearm) and where it should be pointing.
		bool bWeaponInHandR = false;
		bool bWeaponShouldered = false;
		FTransform WeaponInHandR = FTransform::Identity;
		FVector ButtCm = FVector::ZeroVector;
		FVector SightCm = FVector::ZeroVector;
		FVector AimComp = FVector::ZeroVector;
		bool bTakesAim = false; // crouched or in cover, but on target
		SpaceCoverBody::FPose Cover; // as the body sees it
		SpaceFightBody::FPose Fight; // and what the fight does to it
		bool bNotPlayer = false; // somebody who is not the player: over a wall from exactly how they ran, and on again
		FVector TravelComp = FVector::ZeroVector; // which way they are going, cm/s
		FTransform BodyToWorld = FTransform::Identity;
		bool bFighting = false;      // their fight is at work on them, behind something or on the way there
		double EyeHold = 0.;         // aiming through the sight, first person: how much the hands go by the gun
		FTransform EyeGun = FTransform::Identity;
		FVector GazeComp = FVector::ZeroVector; // where the head is turned, if not along the weapon
		bool bOwnEyes = false; // drawn from inside this head
		double EyesAhead = 0.; // how far from the middle of the body, cm
		double ReloadAt = -1.; // fraction of a magazine change, negative when none is going on
		const UAnimSequence* SwapClip = nullptr; // one weapon put away and the other drawn: the arms alone
		double SwapTime = 0., SwapWeight = 0.;
		bool bSwapThrows = false; // the left arm alone, and the trunk after it
		float LeftHandIKAlpha = 0.0f;
		float SeatPelvisOffsetZ = 0.0f;
		float PilotSitting = 1.f;
		float BenchFootRest = 1.f;
		SpaceBench::FFeet BenchFeet;
		bool bPassengerMount = false;
		FVector PassengerPelvis = FVector::ZeroVector;
		bool bHasTargetSeatedPelvisZ = false;
		float TargetSeatedPelvisZCm = 0.0f;
		float TargetSeatSurfaceZCm = 0.0f;

		// Universal Planet-Up Foot-Lock IK, Finger Grip Archetype & Upper-Body Weapon Suppression
		bool bInAir = false;
		bool bEnableFootLock = false;
		FTransform MeshInSupport = FTransform::Identity;
		double ContactDeltaSeconds = 0.;
		bool bPlayerStride = false;
		bool bResidentStride = false; // the same measured walk, but somebody else's
		const UAnimSequence* OwnArms = nullptr; // through a captured turn or stop the hands stay in the pockets, or folded, or behind the back
		float OwnArmsAt = 0.f, OwnArmsShare = 0.f;
		bool bOwnNeck = false; // and the neck and the head with them
		float StepSize = 1.f, StepWalks = 0.f, StepWay = 0.f; // the clip's step at their pace, how far they walk at all, and which way (radians to their right): SpaceBodyStep.h
		float Waits = 0.f; // how much a captured stand has them: it breathes and shifts its weight itself
		float ArmsOnBody = 0.f; // how much a captured walk has them folded, in the pockets, behind the back
		bool bLevelWalk = false;
		bool bEaseToeOff = false;
		bool bMeasureToeSpeed = false;
		bool bReturnToRest = false;
		SpaceAttention::FWeight Standing;
		float WalkBank = 0.f, WalkTwist = 0.f;
		SpacePlayerCrouch::FFrame Posture;
		SpacePlayerStride::FSample Transition;
		bool bGiven = false; // by a take that moves them itself: nothing turns or steps on top of that
		double HipsGive = 0.; // so far round over feet that stay, rad (SpaceBodyLittle.h)
		const UAnimSequence* FightTake = nullptr; // and with a weapon in hand, which (SpaceFightSteps.h): how far into it, how far still to come round, and the ankles
		const UAnimSequence* FightArms = nullptr; // (filmed with empty hands: the arms are this one's, which has the weapon in them)
		float FightTakeTime = 0.f, FightTakeLeft = 0.f;
		FVector FightFeet[2] = {FVector::ZeroVector, FVector::ZeroVector};
		const FPilotGround* Ground = nullptr;
		FVector LeftFootNormalComp = FVector::UpVector;
		FVector RightFootNormalComp = FVector::UpVector;
		FName HeldPropId = NAME_None;
		ESpaceStance EffectiveStance = ESpaceStance::Unarmed;
		float UpperBodySuppressWeaponIKAlpha = 0.0f;

		// Division Tactical Cover, GASP Obstacle Traversal & Ship Ergonomic Flags
		bool bDivisionCoverActive = false;
		float DivisionCoverPeekAlpha = 0.0f;
		float DivisionCoverCrouchAlpha = 0.0f;
		float DivisionCoverBlindFireAlpha = 0.0f;
		bool bDivisionBackFlushToWall = false;
		ESpaceCoverFacing DivisionCoverFacingShoulder = ESpaceCoverFacing::RightShoulder;
		bool bTraversalActive = false;
		bool bShipErgonomicActive = false;
	};

	struct FShipErgonomicProxyParams
	{
		bool bActive = false;
		ESpaceShipStationAnimMode Mode = ESpaceShipStationAnimMode::None;
		bool bHasValidCompTargets = false;
		bool bPalmFrames = false;
		bool bPassenger = false;
		bool bTransfer = false;
		float TransferStance = 0.f;
		float TransferSeated = 0.f;
		float Armrest[2] = {};
		FVector2D ThumbPress = FVector2D(-1., -1.);
		float GripAmount[2] = {1.f, 1.f};
		float LeftReach = 0.f;
		float RightReach = 0.f;

		FVector RightHandCompCm = FVector::ZeroVector;
		FQuat RightHandRotComp = FQuat::Identity;
		float RightHandWeight = 0.0f;

		FVector LeftHandCompCm = FVector::ZeroVector;
		FQuat LeftHandRotComp = FQuat::Identity;
		float LeftHandWeight = 0.0f;

		FVector LeftFootCompCm = FVector::ZeroVector;
		FQuat LeftFootRotComp = FQuat::Identity;
		float LeftFootWeight = 0.0f;

		FVector RightFootCompCm = FVector::ZeroVector;
		FQuat RightFootRotComp = FQuat::Identity;
		float RightFootWeight = 0.0f;

		float SpineBreathPitchDeg = 0.0f;
		float SpineCounterLeanRollDeg = 0.0f;
		FRotator HeadTiltOffset = FRotator::ZeroRotator;
		bool bSuppressHeadTilt = false;
		ESpaceErgonomicFingerGripPreset LeftHandGripPreset = ESpaceErgonomicFingerGripPreset::Neutral;
		ESpaceErgonomicFingerGripPreset RightHandGripPreset = ESpaceErgonomicFingerGripPreset::Neutral;
	};

	FVector CharLocalMetersToBodyCompCm(const FVector& CharLocalM, const FVector& ReferenceCompCm)
	{
		// Character Actor Local (+X Fwd, +Y Right, +Z Up) -> MetaHuman Body Component Space (+X Left, +Y Forward, +Z Up)
		return ReferenceCompCm + FVector(-CharLocalM.Y * 100.0, CharLocalM.X * 100.0, CharLocalM.Z * 100.0);
	}

	FCompactPoseBoneIndex FindCompactBone(const FCompactPose& Pose, const FName BoneName)
	{
		const FBoneContainer& Bones = Pose.GetBoneContainer();
		const int32 MeshIdx = Bones.GetPoseBoneIndexForBoneName(BoneName);
		return MeshIdx == INDEX_NONE ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIdx));
	}

	FTransform GetBoneCompTransform(const FCompactPose& Pose, const FCompactPoseBoneIndex Bone)
	{
		FTransform Out = Pose[Bone];
		for (FCompactPoseBoneIndex Parent = Pose.GetParentBoneIndex(Bone); Parent.IsValid(); Parent = Pose.GetParentBoneIndex(Parent))
		{
			Out = Out * Pose[Parent];
		}
		return Out;
	}

	void SetBoneCompRotation(FCompactPose& Pose, const FCompactPoseBoneIndex Bone, const FQuat& CompRotation)
	{
		if (!Bone.IsValid())
		{
			return;
		}
		const FCompactPoseBoneIndex Parent = Pose.GetParentBoneIndex(Bone);
		const FQuat ParentRot = Parent.IsValid() ? GetBoneCompTransform(Pose, Parent).GetRotation() : FQuat::Identity;
		Pose[Bone].SetRotation((ParentRot.Inverse() * CompRotation).GetNormalized());
	}

	void ApplyCompSpaceDeltaRotation(FCompactPose& Pose, const FName BoneName, const FQuat& DeltaCompRot)
	{
		const FCompactPoseBoneIndex Bone = FindCompactBone(Pose, BoneName);
		if (!Bone.IsValid())
		{
			return;
		}
		const FQuat CurrentCompRot = GetBoneCompTransform(Pose, Bone).GetRotation();
		SetBoneCompRotation(Pose, Bone, (DeltaCompRot * CurrentCompRot).GetNormalized());
	}

	// Apply breathing before the reach and grip solves so a planted
	// hand or a carried cup can keep its authored target. Counter-rotate
	// the neck to leave the eyes level through a full inspiration.
	void ApplyBreath(FCompactPose& Pose, const SpaceRespiration::FPose& Breath)
	{
		static const FName Spine(TEXT("spine_03"));
		static const FName Neck(TEXT("neck_01"));
		static const FName Keys[] = {TEXT("clavicle_l"),TEXT("clavicle_r")};
		const double Rise = FMath::DegreesToRadians(double(Breath.ChestDeg-Breath.SlumpDeg));
		ApplyCompSpaceDeltaRotation(Pose,Spine,FQuat(FVector::ForwardVector,Rise));
		ApplyCompSpaceDeltaRotation(Pose,Neck,FQuat(FVector::ForwardVector,-.83*Rise));
		const FVector Lift(0.,.24*Breath.ShoulderCm,Breath.ShoulderCm);
		for (const auto& Name : Keys)
		{
			const auto Index = FindCompactBone(Pose,Name);
			if (!Index.IsValid()) { continue; }
			const auto Parent = Pose.GetParentBoneIndex(Index);
			if (Parent.IsValid())
			{
				Pose[Index].AddToTranslation(GetBoneCompTransform(Pose,Parent).InverseTransformVector(Lift));
			}
		}
	}

	/**
	 * Analytic 2-bone limb IK solver in Body Component Space (+X Left, +Y Forward, +Z Up).
	 * Cleanly drives thighs/calves or upperarms/lowerarms with zero hyperextension, zero NaN,
	 * and smooth alpha blending (completely independent of legacy SitAstride / StraightenSpine).
	 */
	/**
	 * Which way a limb bends, once its line from root to end is turned to Line. The bend goes round with the line: laid flat against the new one
	 * as it stood, it points the other way as soon as a foot is ahead of dropped hips, and the knee folds backwards for a few frames.
	 */
	FVector BendAlong(const FVector& Root, const FVector& Middle, const FVector& End, const FVector& Line, const FVector& Else)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorKneeTurns"));
		const FVector Had = bPrior ? Line : (End-Root).GetSafeNormal(1.e-4, Line);
		const FVector Bend = FVector::VectorPlaneProject(Middle-Root, Had).GetSafeNormal(1.e-4, FVector::ZeroVector);
		return FVector::VectorPlaneProject(FQuat::FindBetweenNormals(Had, Line).RotateVector(Bend), Line).GetSafeNormal(1.e-4, Else);
	}

	void SolveTwoBoneLimbIK(
		FCompactPose& Pose,
		const FName RootBoneName,
		const FName MidBoneName,
		const FName EndBoneName,
		const FVector& TargetCompCm,
		const FVector& PoleDirComp,
		const float BlendAlpha)
	{
		const float Alpha = FMath::Clamp(BlendAlpha, 0.0f, 1.0f);
		if (Alpha <= 1.0e-4f)
		{
			return;
		}
		const FCompactPoseBoneIndex RootBone = FindCompactBone(Pose, RootBoneName);
		const FCompactPoseBoneIndex MidBone = FindCompactBone(Pose, MidBoneName);
		const FCompactPoseBoneIndex EndBone = FindCompactBone(Pose, EndBoneName);
		if (!RootBone.IsValid() || !MidBone.IsValid() || !EndBone.IsValid())
		{
			return;
		}

		const FQuat SavedRootLocal = Pose[RootBone].GetRotation();
		const FQuat SavedMidLocal = Pose[MidBone].GetRotation();

		const FTransform RootXf = GetBoneCompTransform(Pose, RootBone);
		const FTransform MidXf = GetBoneCompTransform(Pose, MidBone);
		const FTransform EndXf = GetBoneCompTransform(Pose, EndBone);

		const FVector RootPos = RootXf.GetLocation();
		const FVector MidPos = MidXf.GetLocation();
		const FVector EndPos = EndXf.GetLocation();

		const double L1 = FVector::Dist(RootPos, MidPos);
		const double L2 = FVector::Dist(MidPos, EndPos);
		if (L1 < 1.0 || L2 < 1.0)
		{
			return;
		}

		const FVector RawToTarget = TargetCompCm - RootPos;
		const double RawDist = RawToTarget.Size();
		if (RawDist < 1.0e-3)
		{
			return;
		}

		const double MinDist = FMath::Abs(L1 - L2) + 1.5;
		const double MaxDist = (L1 + L2) * 0.992;
		const double ClampedDist = FMath::Clamp(RawDist, MinDist, MaxDist);
		const FVector DirToTarget = RawToTarget / RawDist;

		FVector BendNormal = PoleDirComp - DirToTarget * FVector::DotProduct(PoleDirComp, DirToTarget);
		if (BendNormal.SizeSquared() < 1.0e-5)
		{
			BendNormal = FVector::CrossProduct(DirToTarget, FVector::UpVector);
			if (BendNormal.SizeSquared() < 1.0e-5)
			{
				BendNormal = FVector::ForwardVector;
			}
		}
		BendNormal.Normalize();

		const double CosRoot = FMath::Clamp(
			(L1 * L1 + ClampedDist * ClampedDist - L2 * L2) / (2.0 * L1 * ClampedDist),
			-0.9999,
			0.9999);
		const double SinRoot = FMath::Sqrt(FMath::Max(0.0, 1.0 - CosRoot * CosRoot));
		const FVector DesiredMidPos = RootPos + (DirToTarget * CosRoot + BendNormal * SinRoot) * L1;
		const FVector ClampedEndPos = RootPos + DirToTarget * ClampedDist;

		const FVector CurUpperDir = (MidPos - RootPos).GetSafeNormal();
		const FVector WantUpperDir = (DesiredMidPos - RootPos).GetSafeNormal();
		if (!CurUpperDir.IsNearlyZero() && !WantUpperDir.IsNearlyZero())
		{
			const FQuat UpperSwing = FQuat::FindBetweenNormals(CurUpperDir, WantUpperDir);
			SetBoneCompRotation(Pose, RootBone, (UpperSwing * RootXf.GetRotation()).GetNormalized());
		}

		const FTransform UpdatedMidXf = GetBoneCompTransform(Pose, MidBone);
		const FTransform UpdatedEndXf = GetBoneCompTransform(Pose, EndBone);
		const FVector CurLowerDir = (UpdatedEndXf.GetLocation() - UpdatedMidXf.GetLocation()).GetSafeNormal();
		const FVector WantLowerDir = (ClampedEndPos - UpdatedMidXf.GetLocation()).GetSafeNormal();
		if (!CurLowerDir.IsNearlyZero() && !WantLowerDir.IsNearlyZero())
		{
			const FQuat LowerSwing = FQuat::FindBetweenNormals(CurLowerDir, WantLowerDir);
			SetBoneCompRotation(Pose, MidBone, (LowerSwing * UpdatedMidXf.GetRotation()).GetNormalized());
		}

		if (Alpha < 0.999f)
		{
			Pose[RootBone].SetRotation(FQuat::Slerp(SavedRootLocal, Pose[RootBone].GetRotation(), Alpha).GetNormalized());
			Pose[MidBone].SetRotation(FQuat::Slerp(SavedMidLocal, Pose[MidBone].GetRotation(), Alpha).GetNormalized());
		}
	}

	/** The clip's step made as long as anybody's is at their pace, the hips as high as the legs that carry them allow (SpaceBodyStep.h). Before the feet are held to the ground. */
	void FitStep(FCompactPose& Pose, SpaceBody::FStep& Step, const float Size, const float Walks, const float Way, const float ArmsFree, const float Dt)
	{
		if (Walks < .001f && Size > .999f) { Step.Low = 0.; return; }
		static const FName Names[2][4] = {{FName(TEXT("thigh_l")), FName(TEXT("calf_l")), FName(TEXT("foot_l")), FName(TEXT("ball_l"))}, {FName(TEXT("thigh_r")), FName(TEXT("calf_r")), FName(TEXT("foot_r")), FName(TEXT("ball_r"))}};
		SpaceBody::FStep::FLeg Leg[2]; FTransform Was[2]; FVector Pole[2];
		const auto Of = [](const FVector& V) { return SpaceBody::FV{V.X, V.Y, V.Z}; };
		const FCompactPoseBoneIndex Hips = FindCompactBone(Pose, TEXT("pelvis"));
		if (!Hips.IsValid()) { return; }
		for (int32 S = 0; S < 2; ++S)
		{
			FVector At[4];
			for (int32 J = 0; J < 4; ++J)
			{
				const FCompactPoseBoneIndex Bone = FindCompactBone(Pose, Names[S][J]);
				if (!Bone.IsValid()) { return; }
				const FTransform X = GetBoneCompTransform(Pose, Bone); At[J] = X.GetLocation();
				if (J == 2) { Was[S] = X; }
			}
			Leg[S] = {Of(At[0]), Of(At[1]), Of(At[2]), Of(At[3])};
			// (The knee goes on pointing where it did.)
			const FVector Line = (At[2]-At[0]).GetSafeNormal(), Bend = At[1]-At[0]-Line*((At[1]-At[0]) | Line);
			Pole[S] = Bend.Size() > .5 ? Bend.GetSafeNormal() : FVector(0., 1., 0.);
		}
		SpaceBody::FV Foot[2];
		const double Rise = Step.Fit(Leg, Size, {-FMath::Sin(static_cast<double>(Way)), FMath::Cos(static_cast<double>(Way)), 0.}, Walks, Dt, Foot);
		const FCompactPoseBoneIndex Above = Pose.GetParentBoneIndex(Hips);
		const FVector Up(0., 0., Rise);
		Pose[Hips].AddToTranslation(Above.IsValid() ? GetBoneCompTransform(Pose, Above).InverseTransformVector(Up) : Up);
		for (int32 S = 0; S < 2; ++S)
		{
			SolveTwoBoneLimbIK(Pose, Names[S][0], Names[S][1], Names[S][2], FVector(Foot[S].X, Foot[S].Y, Foot[S].Z), Pole[S], 1.f);
			SetBoneCompRotation(Pose, FindCompactBone(Pose, Names[S][2]), Was[S].GetRotation());
		}
		if (Size > .995f || ArmsFree < .01f) { return; }
		static const FName Arms[2][2] = {{FName(TEXT("upperarm_l")), FName(TEXT("lowerarm_l"))}, {FName(TEXT("upperarm_r")), FName(TEXT("lowerarm_r"))}};
		for (int32 S = 0; S < 2; ++S)
		{
			const FCompactPoseBoneIndex Upper = FindCompactBone(Pose, Arms[S][0]), Lower = FindCompactBone(Pose, Arms[S][1]);
			if (!Upper.IsValid() || !Lower.IsValid()) { continue; }
			const FTransform Is = GetBoneCompTransform(Pose, Upper);
			const double Turn = SpaceBody::ArmFor(Of(GetBoneCompTransform(Pose, Lower).GetLocation()-Is.GetLocation()), Size)*ArmsFree;
			SetBoneCompRotation(Pose, Upper, (FQuat(FVector::ForwardVector, Turn)*Is.GetRotation()).GetNormalized());
		}
	}

	/** The ankles, moved from where the clip has them by so much aside, ahead and round: a foot that stands stays where it is while a take bent to fit turns over it. */
	void PutFightFeet(FCompactPose& Pose, const FVector (&Off)[2])
	{
		static const FName Names[2][3] = {{FName(TEXT("thigh_l")), FName(TEXT("calf_l")), FName(TEXT("foot_l"))}, {FName(TEXT("thigh_r")), FName(TEXT("calf_r")), FName(TEXT("foot_r"))}};
		for (int32 S = 0; S < 2; ++S)
		{
			if (Off[S].Size2D() < .05 && FMath::Abs(Off[S].Z) < .003) { continue; }
			const FCompactPoseBoneIndex Hip = FindCompactBone(Pose, Names[S][0]), Knee = FindCompactBone(Pose, Names[S][1]), Foot = FindCompactBone(Pose, Names[S][2]);
			if (!Hip.IsValid() || !Knee.IsValid() || !Foot.IsValid()) { continue; }
			const FTransform Was = GetBoneCompTransform(Pose, Foot);
			const FVector From = GetBoneCompTransform(Pose, Hip).GetLocation(), To = Was.GetLocation()+FVector(Off[S].X, Off[S].Y, 0.);
			const FVector Bend = BendAlong(From, GetBoneCompTransform(Pose, Knee).GetLocation(), Was.GetLocation(), (To-From).GetSafeNormal(1.e-4, -FVector::UpVector), FVector(0., 1., 0.));
			// (The knee goes half as far round as the foot does.)
			SolveTwoBoneLimbIK(Pose, Names[S][0], Names[S][1], Names[S][2], To, FQuat(FVector::UpVector, .5*Off[S].Z).RotateVector(Bend), 1.f);
			SetBoneCompRotation(Pose, Foot, (FQuat(FVector::UpVector, Off[S].Z)*Was.GetRotation()).GetNormalized());
		}
	}

	bool IsSeatedSlotKind(const FName SlotKind)
	{
		return SlotKind == SpaceNpcSlotIds::SitDinerBooth()
			|| SlotKind == SpaceNpcSlotIds::SitBarStoolHigh()
			|| SlotKind == SpaceNpcSlotIds::SitPlazaBench()
			|| SlotKind == SpaceNpcSlotIds::SitTransitBench()
			|| SlotKind == SpaceNpcSlotIds::SitOfficeChair()
			|| SlotKind == SpaceNpcSlotIds::SitLoungeLow()
			|| SlotKind == SpaceNpcSlotIds::SitFloorCushion()
			|| SlotKind == SpaceNpcSlotIds::SitPilotHelm()
			|| SlotKind == SpaceNpcSlotIds::SitEngineeringChair()
			|| SlotKind == FName(TEXT("sit_turret_gunner"));
	}

	/**
	 * Resolves a validated hand IK target in Body Component Space, falling back to an ergonomic
	 * default if no world target is active or if the world target lies outside anatomical reach.
	 */
	FVector ResolveErgonomicHandTarget(
		const FCompactPose& Pose,
		const FName ShoulderBoneName,
		const bool bHasWorldTarget,
		const FVector& WorldTargetCompCm,
		const FVector& FallbackCompCm,
		const float HandAlpha)
	{
		if (!bHasWorldTarget || HandAlpha <= 0.1f)
		{
			return FallbackCompCm;
		}
		const FCompactPoseBoneIndex ShoulderBone = FindCompactBone(Pose, ShoulderBoneName);
		const FVector ShoulderPos = ShoulderBone.IsValid()
			? GetBoneCompTransform(Pose, ShoulderBone).GetLocation()
			: FVector(FallbackCompCm.X, 0.0, 140.0);
		const double ReachCm = FVector::Dist(ShoulderPos, WorldTargetCompCm);
		// Accept exact world target when anatomically reachable in front/beside the body.
		if (ReachCm >= 12.0 && ReachCm <= 92.0 && WorldTargetCompCm.Y >= -15.0)
		{
			return FMath::Lerp(FallbackCompCm, WorldTargetCompCm, FMath::Clamp(HandAlpha, 0.0f, 1.0f));
		}
		return FallbackCompCm;
	}

	#include "SpaceServicePose.inl"
	#include "SpaceCourierGrip.inl"
	#include "SpaceCheckoutPose.inl"
	#include "SpaceRampGreeting.inl"
	#include "SpaceRoundPose.inl"
	#include "SpaceBenchPose.inl"
	#include "SpaceBenchWorkPose.inl"

	/**
	 * Phase B Procedural Smart-Object & MetaHuman Pose Layer (pre-GASP mocap fallback + IK hand contact).
	 * Runs strictly outside SitAstride() and StraightenSpine() so telemetry counters remain 0.
	 */
	void ApplySmartObjectAndMetaHumanPoseLayer(
		FCompactPose& Pose,
		const FSmartObjectPoseParams& Params,
		const bool bHasBaseClipPose)
	{
		if (!Params.bMetaHumanActive)
		{
			return;
		}

		static const FName BonePelvis(TEXT("pelvis"));
		static const FName BoneSpine01(TEXT("spine_01"));
		static const FName BoneSpine02(TEXT("spine_02"));
		static const FName BoneSpine03(TEXT("spine_03"));
		static const FName BoneClavL(TEXT("clavicle_l"));
		static const FName BoneClavR(TEXT("clavicle_r"));
		static const FName BoneUpperL(TEXT("upperarm_l"));
		static const FName BoneLowerL(TEXT("lowerarm_l"));
		static const FName BoneHandL(TEXT("hand_l"));
		static const FName BoneUpperR(TEXT("upperarm_r"));
		static const FName BoneLowerR(TEXT("lowerarm_r"));
		static const FName BoneHandR(TEXT("hand_r"));
		static const FName BoneThighL(TEXT("thigh_l"));
		static const FName BoneCalfL(TEXT("calf_l"));
		static const FName BoneFootL(TEXT("foot_l"));
		static const FName BoneThighR(TEXT("thigh_r"));
		static const FName BoneCalfR(TEXT("calf_r"));
		static const FName BoneFootR(TEXT("foot_r"));

		const auto ApplySpinePitch = [&](const double PitchRad)
		{
			const FQuat LeanQ = FQuat::FindBetweenNormals(
				FVector::UpVector,
				FVector(0.0, FMath::Sin(PitchRad), FMath::Cos(PitchRad)));
			ApplyCompSpaceDeltaRotation(Pose, BoneSpine01, FQuat::Slerp(FQuat::Identity, LeanQ, 0.45));
			ApplyCompSpaceDeltaRotation(Pose, BoneSpine02, FQuat::Slerp(FQuat::Identity, LeanQ, 0.35));
			ApplyCompSpaceDeltaRotation(Pose, BoneSpine03, FQuat::Slerp(FQuat::Identity, LeanQ, 0.20));
		};

		const auto RelaxShoulders = [&](const double DropDeg)
		{
			const double DropRad = FMath::DegreesToRadians(DropDeg);
			const FQuat DropL = FQuat::FindBetweenNormals(
				FVector(1.0, 0.0, 0.0),
				FVector(FMath::Cos(DropRad), 0.0, -FMath::Sin(DropRad)));
			const FQuat DropR = FQuat::FindBetweenNormals(
				FVector(-1.0, 0.0, 0.0),
				FVector(-FMath::Cos(DropRad), 0.0, -FMath::Sin(DropRad)));
			ApplyCompSpaceDeltaRotation(Pose, BoneClavL, DropL);
			ApplyCompSpaceDeltaRotation(Pose, BoneClavR, DropR);
		};

		const FVector ElbowPoleL(0.48, -0.36, -0.80);
		const FVector ElbowPoleR(-0.48, -0.36, -0.80);
		const FVector KneePoleL(0.10, 0.98, 0.14);
		const FVector KneePoleR(-0.10, 0.98, 0.14);

		// ---------------------------------------------------------------------
		// 1. Active Smart-Object Slot (Seated, Button Press, Workbench, Crate)
		//    (Cover Smart-Object slots route cleanly to Section 2B Tactical Cover!)
		// ---------------------------------------------------------------------
		const bool bCoverSmartSlot = Params.CombatEval.bIsLowCover || Params.CombatEval.bIsHighCover
			|| Params.ActiveSlotKind == FName(TEXT("combat_cover_low"))
			|| Params.ActiveSlotKind == FName(TEXT("combat_cover_high"));
		if (Params.bInSmartObject && !bCoverSmartSlot)
		{
			const FName Slot = Params.ActiveSlotKind;
			const bool bSeated = Params.bHasSeatHipTarget || IsSeatedSlotKind(Slot);

			if (bSeated)
			{
				const bool bTurretGunner = (Slot == FName(TEXT("sit_turret_gunner")));
				const bool bPilotOrEng = (Slot == SpaceNpcSlotIds::SitPilotHelm()
					|| Slot == SpaceNpcSlotIds::SitEngineeringChair()
					|| bTurretGunner);
				const bool bFloorCushion = (Slot == SpaceNpcSlotIds::SitFloorCushion());
				const bool bBarStool = (Slot == SpaceNpcSlotIds::SitBarStoolHigh());
				const bool bDinerOrDesk = (Slot == SpaceNpcSlotIds::SitDinerBooth() || Slot == SpaceNpcSlotIds::SitOfficeChair());
				const bool bActiveSeatedMocap = bHasBaseClipPose && Params.bHasSeatedMocapBase && !bFloorCushion;

				const FCompactPoseBoneIndex ThighIdxL = FindCompactBone(Pose, BoneThighL);
				const FCompactPoseBoneIndex ThighIdxR = FindCompactBone(Pose, BoneThighR);
				const FCompactPoseBoneIndex PelvisIdx = FindCompactBone(Pose, BonePelvis);
				const FCompactPoseBoneIndex FootIdxL = FindCompactBone(Pose, BoneFootL);
				const FCompactPoseBoneIndex FootIdxR = FindCompactBone(Pose, BoneFootR);

				FVector PelvisShift = FVector::ZeroVector;

				if (bActiveSeatedMocap)
				{
					// GASP's M_interaction_bench_idle_loop keeps root at the standing approach edge while
					// offsetting pelvis horizontally onto the bench. Recenter pelvis (X, Y) onto the
					// ref-pose capsule origin AND lock pelvis Z directly to exact TargetSeatedPelvisZCm
					// (seat_surface_z + 8.5 cm sit-bone thickness on canonical m_med_nrw) so hips rest
					// flush ON every chair, booth, bench, and barstool within +/- 1 cm!
					if (PelvisIdx.IsValid())
					{
						FTransform PelvisLocal = Pose[PelvisIdx];
						const FVector RefPelvisLoc = Pose.GetRefPose(PelvisIdx).GetLocation();
						FVector PelvisLoc = PelvisLocal.GetLocation();
						// Retain the lateral weight shift during walk-in. Lock
						// the hips only as the cushion takes the pilot's weight.
						PelvisLoc.X = FMath::Lerp(PelvisLoc.X, RefPelvisLoc.X, Params.PilotSitting);
						PelvisLoc.Y = FMath::Lerp(PelvisLoc.Y, RefPelvisLoc.Y, Params.PilotSitting);
						if (Params.bHasTargetSeatedPelvisZ && !Params.bShipErgonomicActive)
						{
							PelvisLoc.Z = FMath::Lerp(PelvisLoc.Z,static_cast<double>(Params.TargetSeatedPelvisZCm),Params.PilotSitting);
						}
						else
						{
							PelvisLoc.Z += static_cast<double>(Params.SeatPelvisOffsetZ);
						}
						if (Params.bPassengerMount)
						{
							// Retain the authored lateral sit and rise until
							// the guest's weight transfers onto the cushion.
							PelvisLoc = FMath::Lerp(PelvisLoc, Params.PassengerPelvis,
								FMath::SmoothStep(.49, .985, double(Params.PilotSitting)));
						}
						PelvisShift = PelvisLoc-PelvisLocal.GetLocation();
						PelvisLocal.SetLocation(PelvisLoc);
						Pose[PelvisIdx] = PelvisLocal;
					}

					// Counteract GASP's slouched park-bench recline on upright seats (diner booths,
					// office chairs, bar stools, ship helm/tactical seats, and planter benches) so backs
					// and shoulders never clip backward into backrests or planter walls!
					const double UprightPitchDeg = bPilotOrEng
						? 11.5
						: ((bDinerOrDesk || bBarStool) ? 10.5 : 5.5);
					ApplySpinePitch(FMath::DegreesToRadians(UprightPitchDeg * Params.PilotSitting));
				}
				else
				{
					// Procedural fallback when no seated GASP mocap clip is active (or bespoke cross-legged desert cushion).
					// Set pelvis directly to exact TargetSeatedPelvisZCm (zero double-drop drift!) or calibrated fallback.
					if (PelvisIdx.IsValid())
					{
						FTransform PelvisLocal = Pose[PelvisIdx];
						const FVector RefPelvisLoc = Pose.GetRefPose(PelvisIdx).GetLocation();
						FVector PelvisLoc = PelvisLocal.GetLocation();
						PelvisLoc.X = RefPelvisLoc.X;
						PelvisLoc.Y = RefPelvisLoc.Y;
						if (Params.bHasTargetSeatedPelvisZ && !Params.bShipErgonomicActive)
						{
							PelvisLoc.Z = static_cast<double>(Params.TargetSeatedPelvisZCm);
						}
						else
						{
							// MetaHuman standing pelvis rests near Z~93.5 cm above floor:
							// - Floor cushion (~18 cm top + 10 cm = 28 cm) -> drop 65.5 cm
							// - High barstool (~76 cm top + 8.5 cm = 84.5 cm) -> drop 9.0 cm
							// - Pilot/Eng seat (~56 cm) -> drop 34 cm; standard dining/bench (~56.5 cm) -> drop 37 cm
							const double PelvisDropCm = bFloorCushion ? 65.5 : (bBarStool ? 9.0 : (bPilotOrEng ? 34.0 : 37.0));
							PelvisLoc.Z = RefPelvisLoc.Z - PelvisDropCm + static_cast<double>(Params.SeatPelvisOffsetZ);
						}
						PelvisLocal.SetLocation(PelvisLoc);
						Pose[PelvisIdx] = PelvisLocal;
					}

					// Subtle natural torso posture & dropped shoulders.
					const double TorsoPitchDeg = bPilotOrEng ? -6.0 : (bDinerOrDesk ? 4.5 : (bFloorCushion ? 6.0 : -1.5));
					ApplySpinePitch(FMath::DegreesToRadians(TorsoPitchDeg));
					RelaxShoulders(4.5);
				}

				// Universal Exact Seated Leg & Foot-Plant 2-Bone IK (canonical m_med_nrw: foot_l/r ankle Z = 8.6 cm -> sole Z = 0.0 cm):
				// Runs on BOTH GASP seated mocap AND procedural seated poses whenever Ship Ergonomic IK is not active,
				// preventing floating feet on raised barstools, floor-sunk feet on low benches, and knee-table clipping!
				if (!Params.bShipErgonomicActive && !(bActiveSeatedMocap && Params.BenchFeet.Active))
				{
					FQuat RefFootFlatL = SeatFootReference(Pose,FootIdxL);
					FQuat RefFootFlatR = SeatFootReference(Pose,FootIdxR);
					const double LiveHipZ = ThighIdxL.IsValid()
						? GetBoneCompTransform(Pose, ThighIdxL).GetLocation().Z
						: (ThighIdxR.IsValid() ? GetBoneCompTransform(Pose, ThighIdxR).GetLocation().Z : 56.5);
					const bool bHighSeat = bBarStool || (Params.bHasTargetSeatedPelvisZ && Params.TargetSeatSurfaceZCm > 58.0f);

					constexpr double CanonicalAnkleFloorZCm = 8.6; // Exact m_med_nrw standing ankle Z -> sole flush at 0.0 cm
					FVector AnkleTargetL(14.0, 40.0, CanonicalAnkleFloorZCm);
					FVector AnkleTargetR(-14.0, 40.0, CanonicalAnkleFloorZCm);
					FVector LegPoleL = KneePoleL;
					FVector LegPoleR = KneePoleR;

					if (bFloorCushion)
					{
						// Authentic Mos Karran cross-legged tea seating: knees splayed outward, ankles tucked in front on rug/cushion.
						const double CrossAnkleZ = FMath::Max(10.0, LiveHipZ - 15.0);
						AnkleTargetL = FVector(-6.0, 27.0, CrossAnkleZ);
						AnkleTargetR = FVector(6.0, 31.0, CrossAnkleZ - 1.5);
						LegPoleL = FVector(0.82, 0.56, 0.08).GetSafeNormal();
						LegPoleR = FVector(-0.82, 0.56, 0.08).GetSafeNormal();
					}
					else if (bHighSeat)
					{
						// High cantina/noodle barstool: tuck heels cleanly onto footrest ring (~22..32 cm above floor,
						// 8 cm forward right under stool front rim so thighs slope down and knees clear the bar kick-panel!).
						const double FootrestAnkleZ = FMath::Clamp(LiveHipZ - 54.0, 22.0, 32.0);
						AnkleTargetL = FVector(13.0, 8.0, FootrestAnkleZ);
						AnkleTargetR = FVector(-13.0, 8.0, FootrestAnkleZ);
					}
					else if (bPilotOrEng)
					{
						// Cockpit / engineering / turret chair: boots forward on rudder pedals.
						AnkleTargetL = FVector(14.0, 48.0, FMath::Max(CanonicalAnkleFloorZCm, LiveHipZ - 42.0));
						AnkleTargetR = FVector(-14.0, 48.0, FMath::Max(CanonicalAnkleFloorZCm, LiveHipZ - 42.0));
					}
					else if (bDinerOrDesk)
					{
						// Diner booth / cafe chair / dining chair / desk: soles dead flat at Z=0.0 cm,
						// compact Y=34 cm stance so knees stay <= 57 cm (clearing 64..72 cm table undersides with ease!)
						// and boots never collide with center pedestals or opposite booth patrons.
						AnkleTargetL = FVector(13.5, 34.0, CanonicalAnkleFloorZCm);
						AnkleTargetR = FVector(-13.5, 34.0, CanonicalAnkleFloorZCm);
					}

					if (bActiveSeatedMocap && Params.BenchFootRest<1.f)
					{
						static const FName BallL(TEXT("ball_l")), BallR(TEXT("ball_r"));
						FitBenchLeg(Pose,BoneThighL,BoneCalfL,BoneFootL,BallL,PelvisShift,Params.BenchFootRest,
							AnkleTargetL,LegPoleL,RefFootFlatL);
						FitBenchLeg(Pose,BoneThighR,BoneCalfR,BoneFootR,BallR,PelvisShift,Params.BenchFootRest,
							AnkleTargetR,LegPoleR,RefFootFlatR);
					}
					SolveTwoBoneLimbIK(Pose, BoneThighL, BoneCalfL, BoneFootL, AnkleTargetL, LegPoleL, 1.0f);
					SolveTwoBoneLimbIK(Pose, BoneThighR, BoneCalfR, BoneFootR, AnkleTargetR, LegPoleR, 1.0f);

					if (FootIdxL.IsValid())
					{
						SetBoneCompRotation(Pose, FootIdxL, RefFootFlatL);
					}
					if (FootIdxR.IsValid())
					{
						SetBoneCompRotation(Pose, FootIdxR, RefFootFlatR);
					}
				}

				const double HipZ = ThighIdxL.IsValid()
					? GetBoneCompTransform(Pose, ThighIdxL).GetLocation().Z
					: (ThighIdxR.IsValid() ? GetBoneCompTransform(Pose, ThighIdxR).GetLocation().Z : 62.0);

				// When Ship Ergonomic IK is driving this seated station (PilotHotas, CopilotMfdOps,
				// TurretGunnerConsole), yield hand & rudder-pedal IK cleanly to ApplyShipErgonomicPoseLayer.
				if (Params.bShipErgonomicActive)
				{
					return;
				}

				if (bActiveSeatedMocap && !bPilotOrEng && !bDinerOrDesk && !bBarStool)
				{
					// Pure Epic GASP seated bench / lounge mocap: preserve authentic full-body animation
					// and only blend subtle Hand IK when an explicit world prop contact target is active.
					if (Params.HandIKAlpha > 0.5f && Params.bHasLeftHandLocal)
					{
						const FVector HandL = ResolveErgonomicHandTarget(
							Pose, BoneUpperL, true, Params.LeftHandLocalCm, FVector(19.0, 26.0, HipZ + 8.0), Params.HandIKAlpha);
						SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, HandL, ElbowPoleL, 0.65f);
					}
					if (Params.HandIKAlpha > 0.5f && Params.bHasRightHandLocal)
					{
						const FVector HandR = ResolveErgonomicHandTarget(
							Pose, BoneUpperR, true, Params.RightHandLocalCm, FVector(-19.0, 26.0, HipZ + 8.0), Params.HandIKAlpha);
						SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, HandR, ElbowPoleR, 0.65f);
					}
					return;
				}

				// Seated upper-body arm & hand contact IK (HOTAS stick/throttle, turret grips, diner mug/table, bench fallback).
				FVector DefaultHandL(19.0, 26.0, HipZ + 8.0);
				FVector DefaultHandR(-19.0, 26.0, HipZ + 8.0);
				if (bTurretGunner)
				{
					DefaultHandL = FVector(22.0, 38.0, HipZ + 22.0);  // twin-coupled left turret grip
					DefaultHandR = FVector(-22.0, 38.0, HipZ + 22.0); // twin-coupled right turret grip
				}
				else if (bPilotOrEng)
				{
					DefaultHandL = FVector(22.0, 33.0, HipZ + 12.0);  // left hand on throttle quadrant (clear of console lip)
					DefaultHandR = FVector(-20.0, 34.0, HipZ + 13.0); // right hand on HOTAS flight stick
				}
				else if (bDinerOrDesk || bBarStool)
				{
					DefaultHandL = FVector(16.0, 30.0, HipZ + 22.0);  // forearms cleanly above booth tabletop / bar top
					DefaultHandR = FVector(-16.0, 31.0, HipZ + 23.0); // gripping mug / bowl / datapad
				}
				else if (bFloorCushion)
				{
					DefaultHandL = FVector(22.0, 24.0, HipZ + 4.0);
					DefaultHandR = FVector(-15.0, 30.0, HipZ + 16.0); // spice tea cup
				}

				// Subtle live conversational hand gesture when speaking in a seated booth/bench/cushion cluster.
				if (Params.bIsSpeaking && !bPilotOrEng && !bActiveSeatedMocap)
				{
					const double Wave = FMath::Sin(static_cast<double>(Params.IdlePhaseSec) * 3.1);
					const double LiftCm = (Params.Gesture == ESpaceConversationGesture::PointArgumentAngry) ? 14.0 : 8.5;
					DefaultHandR.Z += LiftCm + 3.0 * Wave;
					DefaultHandR.Y += 6.0;
					DefaultHandL.Z += 4.5 - 2.0 * Wave;
				}

				// Seated hand IK surface clearance: SmartObject HandIKTargetWorldCm stores the exact tabletop/bar-top
				// surface plane, so lift wrist bones +6.0 cm above the surface (and clamp >= HipZ + 22 cm on dining/bar
				// tables) so forearms & palms rest naturally OVER the tabletop instead of clipping inside it!
				FVector SeatedHandLocalL = Params.LeftHandLocalCm;
				FVector SeatedHandLocalR = Params.RightHandLocalCm;
				if (bDinerOrDesk || bBarStool)
				{
					const double MinTableWristZ = HipZ + 23.0;
					if (Params.bHasLeftHandLocal)
					{
						SeatedHandLocalL.Z = FMath::Max(SeatedHandLocalL.Z + 6.0, MinTableWristZ);
					}
					if (Params.bHasRightHandLocal)
					{
						SeatedHandLocalR.Z = FMath::Max(SeatedHandLocalR.Z + 6.5, MinTableWristZ);
					}
				}
				else if (bFloorCushion)
				{
					if (Params.bHasLeftHandLocal)
					{
						SeatedHandLocalL.Z += 5.0;
					}
					if (Params.bHasRightHandLocal)
					{
						SeatedHandLocalR.Z += 6.0;
					}
				}

				const FVector HandTargetL = ResolveErgonomicHandTarget(
					Pose, BoneUpperL, Params.bHasLeftHandLocal, SeatedHandLocalL, DefaultHandL, Params.HandIKAlpha);
				const FVector HandTargetR = ResolveErgonomicHandTarget(
					Pose, BoneUpperR, Params.bHasRightHandLocal, SeatedHandLocalR, DefaultHandR, Params.HandIKAlpha);

				const float SeatedHandWeight = (bActiveSeatedMocap && !bPilotOrEng && !bDinerOrDesk && !bBarStool) ? 0.65f : 1.0f;
				SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, HandTargetL, ElbowPoleL, SeatedHandWeight);
				SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, HandTargetR, ElbowPoleR, SeatedHandWeight);
				return;
			}

			// Standing Smart-Object Interactions (Intercom Button, Workbench Repair, Console, Cargo Crate).
			RelaxShoulders(4.0);

			if (Slot == SpaceNpcSlotIds::StandButtonPress())
			{
				ApplySpinePitch(FMath::DegreesToRadians(4.0));
				const FVector DefaultButtonR(-14.0, 48.0, 134.0);
				const FVector RelaxedLeft(22.0, 6.0, 88.0);
				const FVector TargetR = ResolveErgonomicHandTarget(
					Pose, BoneUpperR, Params.bHasRightHandLocal, Params.RightHandLocalCm, DefaultButtonR, FMath::Max(Params.HandIKAlpha, 0.85f));
				SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, TargetR, FVector(-0.32, -0.20, -0.92).GetSafeNormal(), 1.0f);
				SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, RelaxedLeft, ElbowPoleL, 1.0f);
				return;
			}

			if (Slot == SpaceNpcSlotIds::StandWorkbenchRepair()
				|| Slot == SpaceNpcSlotIds::StandConsoleOperate()
				|| Slot == SpaceNpcSlotIds::StandKioskBrowse()
				|| Slot == SpaceNpcSlotIds::StandVendorCounter())
			{
				if (Params.Checkout.Active && Params.Checkout.Natural)
				{
					// Leave the arms clear for the contact solve after look-at.
					ApplySpinePitch(FMath::DegreesToRadians(4.13 + 1.19*Params.Checkout.Read
						+ 2.92*Params.Checkout.Arrival));
					return;
				}
				if (Params.Table.Active)
				{
					// Reserve the wrists for the final contact solve, after
					// the look-at and dialogue layers have rotated the chest.
					ApplySpinePitch(FMath::DegreesToRadians(1.33 + 3.45*Params.Table.Scrub
						+ 10.52*Params.Table.Reach - 2.86*Params.Table.Attention));
					return;
				}
				if (Params.Work.On() && Params.bHasLeftHandLocal && Params.bHasRightHandLocal)
				{
					ApplyBenchTrunk(Pose, Params);
					return;
				}
				ApplySpinePitch(FMath::DegreesToRadians(5.0));
				const double WorkOsc = FMath::Sin(static_cast<double>(Params.IdlePhaseSec) * 3.8);
				const bool bIsCounter = (Slot == SpaceNpcSlotIds::StandVendorCounter());
				const FVector DefaultWorkL(17.0, 38.0, bIsCounter ? 114.0 : 106.0);
				const FVector DefaultWorkR(-17.0, 40.0 + 3.0 * WorkOsc, (bIsCounter ? 116.0 : 108.0) + 2.0 * WorkOsc);
				// Lift wrist targets +8.0 cm above counter/workbench surface plane so forearms operate cleanly ABOVE it.
				FVector WorkLocalL = Params.LeftHandLocalCm;
				FVector WorkLocalR = Params.RightHandLocalCm;
				const double MinWorkWristZ = bIsCounter ? 104.0 : 100.0;
				if (Params.bHasLeftHandLocal)
				{
					WorkLocalL.Z = FMath::Max(WorkLocalL.Z + 8.0, MinWorkWristZ);
				}
				if (Params.bHasRightHandLocal)
				{
					WorkLocalR.Z = FMath::Max(WorkLocalR.Z + 9.0 + 2.0 * WorkOsc, MinWorkWristZ + 1.0);
				}
				const FVector TargetL = ResolveErgonomicHandTarget(
					Pose, BoneUpperL, Params.bHasLeftHandLocal, WorkLocalL, DefaultWorkL, Params.HandIKAlpha);
				const FVector TargetR = ResolveErgonomicHandTarget(
					Pose, BoneUpperR, Params.bHasRightHandLocal, WorkLocalR, DefaultWorkR, Params.HandIKAlpha);
				// (One finger on a terminal: the other arm hangs as the clip has it.)
				const bool bOneHand = Slot == SpaceNpcSlotIds::StandKioskBrowse() && Params.bHasRightHandLocal && !Params.bHasLeftHandLocal;
				SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, TargetL, ElbowPoleL, bOneHand ? 0.f : Params.FacesWork);
				SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, TargetR, ElbowPoleR, Params.FacesWork);
				return;
			}

			if (Slot == SpaceNpcSlotIds::StandCratePickupDrop())
			{
				ApplySpinePitch(FMath::DegreesToRadians(5.0));
				const FVector DefaultCrateL(20.0, 34.0, 106.0);
				const FVector DefaultCrateR(-20.0, 34.0, 106.0);
				const FVector TargetL = ResolveErgonomicHandTarget(
					Pose, BoneUpperL, Params.bHasLeftHandLocal, Params.LeftHandLocalCm, DefaultCrateL, Params.HandIKAlpha);
				const FVector TargetR = ResolveErgonomicHandTarget(
					Pose, BoneUpperR, Params.bHasRightHandLocal, Params.RightHandLocalCm, DefaultCrateR, Params.HandIKAlpha);
				SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, TargetL, ElbowPoleL, 1.0f);
				SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, TargetR, ElbowPoleR, 1.0f);
				return;
			}

			// Other standing Smart-Object slots (e.g. StandElevatorRide): relaxed natural arms-down stance.
			SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, FVector(22.0, 6.0, 88.0), ElbowPoleL, 1.0f);
			SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, FVector(-22.0, 6.0, 88.0), ElbowPoleR, 1.0f);
			return;
		}

		// ---------------------------------------------------------------------
		// 2. Active Mobile Carry Overlays (Two-Hand Crate Carry / Hold Drink)
		// ---------------------------------------------------------------------
		if (Params.Overlay == ESpaceLocomotionOverlay::CarryCargoCrateTwoHand)
		{
			if (Params.FieldKit.Active) { return; } // The moving case is fitted after foot locking.
			RelaxShoulders(3.5);
			ApplySpinePitch(FMath::DegreesToRadians(-2.5)); // slight counterweight lean carrying heavy cargo
			if (Params.bCarryFromChest) { return; } // Evaluate both grips after the torso turn.
			const FVector CrateRefCompCm(0.0, 6.0, 98.0);
			const FVector DefaultCrateL = CharLocalMetersToBodyCompCm(Params.CombatEval.LeftHandOffsetLocalM, CrateRefCompCm);
			const FVector DefaultCrateR = CharLocalMetersToBodyCompCm(Params.CombatEval.RightHandOffsetLocalM, CrateRefCompCm);
			const bool bUseCalibratedLeft = Params.bHasLeftHandIKTarget && Params.LeftHandIKAlpha > 0.05f;
			const FVector RawLeftTarget = bUseCalibratedLeft ? Params.LeftHandIKTargetCompCm : Params.LeftHandLocalCm;
			const float RawLeftAlpha = bUseCalibratedLeft
				? Params.LeftHandIKAlpha
				: FMath::Max(Params.HandIKAlpha, Params.CombatEval.LeftHandIKWeight);
			const FVector TargetCrateL = ResolveErgonomicHandTarget(
				Pose, BoneUpperL, bUseCalibratedLeft || Params.bHasLeftHandLocal, RawLeftTarget, DefaultCrateL, RawLeftAlpha);
			const FVector TargetCrateR = ResolveErgonomicHandTarget(
				Pose, BoneUpperR, Params.bHasRightHandLocal, Params.RightHandLocalCm, DefaultCrateR, FMath::Max(Params.HandIKAlpha, Params.CombatEval.RightHandIKWeight));
			SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, TargetCrateL, ElbowPoleL, bUseCalibratedLeft ? Params.LeftHandIKAlpha : Params.CombatEval.LeftHandIKWeight);
			SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, TargetCrateR, ElbowPoleR, Params.CombatEval.RightHandIKWeight);
			if (bUseCalibratedLeft && Params.bHasLeftHandIKRot)
			{
				const FCompactPoseBoneIndex HandLIdx = FindCompactBone(Pose, BoneHandL);
				if (HandLIdx.IsValid())
				{
					const FQuat CurHandL = GetBoneCompTransform(Pose, HandLIdx).GetRotation();
					SetBoneCompRotation(Pose, HandLIdx, FQuat::Slerp(CurHandL, Params.LeftHandIKRotComp, FMath::Clamp(Params.LeftHandIKAlpha, 0.0f, 1.0f)).GetNormalized());
				}
			}
		}
		else if (Params.Overlay == ESpaceLocomotionOverlay::HoldDrinkGlass)
		{
			SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, FVector(-15.0, 27.0, 118.0), ElbowPoleR, 1.0f);
		}
		// ---------------------------------------------------------------------
		// 2B. Phase B VS2 Combat, Tactical Cover, Weapon & CQC Procedural Layer
		// ---------------------------------------------------------------------
		else if (Params.CombatEval.bCombatOrCarryActive)
		{
			const FSpaceCombatOverlayEval& CE = Params.CombatEval;

			// A. Tactical Low / High Cover Posture (Crouch Pelvis Drop + PopUp/Side-Lean + Cover Brace IK)
			if (CE.bIsLowCover || CE.bIsHighCover)
			{
				const bool bActiveCrouchMocap = bHasBaseClipPose && Params.bHasCrouchMocapBase && CE.bIsLowCover;
				const bool bActiveArmedMocap = bHasBaseClipPose && Params.bHasArmedMocapBase;
				const double PopUpLiftCm = (CE.bIsLowCover && Params.CoverPeekMode == 1)
					? static_cast<double>(Params.CoverPeekOffsetLocalCm.Z)
					: 0.0;
				const double RawCoverDropCm = Params.bDivisionCoverActive
					? (static_cast<double>(Params.CoverPelvisDropCm) * static_cast<double>(FMath::Clamp(Params.DivisionCoverCrouchAlpha, 0.0f, 1.0f)))
					: static_cast<double>(Params.CoverPelvisDropCm);
				const double EffectiveDropCm = bActiveCrouchMocap
					? 0.0
					: FMath::Max(0.0, RawCoverDropCm - PopUpLiftCm);
				const double LeanLateralBodyXCm = -static_cast<double>(Params.CoverPeekOffsetLocalCm.Y); // +Y Right -> -X BodyComp
				const double LeanFwdBodyYCm = static_cast<double>(Params.CoverPeekOffsetLocalCm.X);

				const FCompactPoseBoneIndex PelvisIdx = FindCompactBone(Pose, BonePelvis);
				if (PelvisIdx.IsValid() && (EffectiveDropCm > 0.5 || FMath::Abs(LeanLateralBodyXCm) > 0.5))
				{
					FTransform PelvisLocal = Pose[PelvisIdx];
					FVector PelvisLoc = PelvisLocal.GetLocation();
					PelvisLoc.Z -= EffectiveDropCm;
					PelvisLoc.X += LeanLateralBodyXCm * 0.35;
					PelvisLoc.Y += LeanFwdBodyYCm * 0.35;
					PelvisLocal.SetLocation(PelvisLoc);
					Pose[PelvisIdx] = PelvisLocal;
				}

				if (EffectiveDropCm > 2.0)
				{
					// Procedural low-cover crouch leg flexion only when no crouch mocap clip is active.
					const FCompactPoseBoneIndex FootIdxL = FindCompactBone(Pose, BoneFootL);
					const FCompactPoseBoneIndex FootIdxR = FindCompactBone(Pose, BoneFootR);
					const FQuat FootStandL = FootIdxL.IsValid() ? GetBoneCompTransform(Pose, FootIdxL).GetRotation() : FQuat::Identity;
					const FQuat FootStandR = FootIdxR.IsValid() ? GetBoneCompTransform(Pose, FootIdxR).GetRotation() : FQuat::Identity;
					SolveTwoBoneLimbIK(Pose, BoneThighL, BoneCalfL, BoneFootL, FVector(15.0, 12.0, 9.0), KneePoleL, 1.0f);
					SolveTwoBoneLimbIK(Pose, BoneThighR, BoneCalfR, BoneFootR, FVector(-15.0, -14.0, 9.0), KneePoleR, 1.0f);
					if (FootIdxL.IsValid()) { SetBoneCompRotation(Pose, FootIdxL, FootStandL); }
					if (FootIdxR.IsValid()) { SetBoneCompRotation(Pose, FootIdxR, FootStandR); }
				}

				if (!bActiveCrouchMocap)
				{
					const double CoverSpinePitchDeg = CE.bIsLowCover ? (12.0 * (1.0 - static_cast<double>(Params.CoverPeekBlendAlpha)) + 4.0) : 5.0;
					ApplySpinePitch(FMath::DegreesToRadians(CoverSpinePitchDeg));
				}
				if (FMath::Abs(LeanLateralBodyXCm) > 1.0)
				{
					const double LeanRollRad = FMath::DegreesToRadians(FMath::Clamp(LeanLateralBodyXCm * 0.45, -22.0, 22.0));
					const FQuat SideLeanQ = FQuat(FVector(0.0, 1.0, 0.0), LeanRollRad);
					ApplyCompSpaceDeltaRotation(Pose, BoneSpine02, FQuat::Slerp(FQuat::Identity, SideLeanQ, 0.55));
					ApplyCompSpaceDeltaRotation(Pose, BoneSpine03, FQuat::Slerp(FQuat::Identity, SideLeanQ, 0.45));
				}

				// Division Tactical Cover: back-flush-to-wall shoulder orientation & automatic corner shoulder flip.
				if (Params.bDivisionCoverActive && Params.bDivisionBackFlushToWall)
				{
					const float FlushAlpha = FMath::Clamp(
						1.0f - FMath::Max(Params.DivisionCoverPeekAlpha, Params.DivisionCoverBlindFireAlpha),
						0.0f,
						1.0f);
					if (FlushAlpha > 0.05f)
					{
						const double ShoulderSign = (Params.DivisionCoverFacingShoulder == ESpaceCoverFacing::LeftShoulder) ? -1.0 : 1.0;
						const double FlushYawRad = FMath::DegreesToRadians(ShoulderSign * 22.0 * static_cast<double>(FlushAlpha));
						const FQuat FlushYawQ(FVector::UpVector, FlushYawRad);
						ApplyCompSpaceDeltaRotation(Pose, BoneSpine01, FQuat::Slerp(FQuat::Identity, FlushYawQ, 0.40));
						ApplyCompSpaceDeltaRotation(Pose, BoneSpine02, FQuat::Slerp(FQuat::Identity, FlushYawQ, 0.35));
						ApplyCompSpaceDeltaRotation(Pose, BoneSpine03, FQuat::Slerp(FQuat::Identity, FlushYawQ, 0.25));
					}
				}

				const double TorsoHeightCm = (bActiveCrouchMocap ? 106.0 : (132.0 - EffectiveDropCm));
				const bool bBlindFiring = Params.bDivisionCoverActive && (Params.DivisionCoverBlindFireAlpha > 0.05f);
				const bool bPeeking = !bBlindFiring && (Params.CoverPeekMode != 0) && (Params.CoverPeekBlendAlpha > 0.25f);
				const float CoverLeftIKAllow = FMath::Clamp(1.0f - Params.UpperBodySuppressWeaponIKAlpha, 0.0f, 1.0f);
				const double AimYawRad = FMath::DegreesToRadians(static_cast<double>(CE.ClampedAimYawDeg));
				const double AimPitchRadLocal = FMath::DegreesToRadians(static_cast<double>(CE.ClampedAimPitchDeg + Params.RecoilPitchDeg));
				const double KickCm = static_cast<double>(Params.RecoilKickbackCm);

				if (bBlindFiring)
				{
					// Division Blind-Fire: head/torso remain tucked behind cover while arms elevate muzzle clear of cover lip/corner.
					const float BlindAlpha = FMath::Clamp(Params.DivisionCoverBlindFireAlpha, 0.0f, 1.0f);
					const double BlindShoulderSign = (Params.DivisionCoverFacingShoulder == ESpaceCoverFacing::LeftShoulder) ? 1.0 : -1.0;
					const FVector BlindGripR = CE.bIsLowCover
						? FVector(-12.0, 28.0 - KickCm, TorsoHeightCm + 24.0)
						: FVector(BlindShoulderSign * 30.0, 32.0 - KickCm, TorsoHeightCm + 6.0);
					const FVector BlindSupportL = BlindGripR + FVector(CE.bIsWeaponPistol ? 3.0 : 2.0, CE.bIsWeaponPistol ? -3.0 : 24.0, -2.0);
					SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, BlindGripR, ElbowPoleR, CE.RightHandIKWeight * BlindAlpha);
					if (CoverLeftIKAllow > 0.05f)
					{
						SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, BlindSupportL, ElbowPoleL, CE.LeftHandIKWeight * BlindAlpha * CoverLeftIKAllow);
					}
				}
				else if (bPeeking)
				{
					if (bActiveArmedMocap)
					{
						// Real Lyra weapon mocap active: apply subtle AimOffset spine twist & recoil pitch cleanly.
						const FQuat PeekAimQ = FQuat(FVector::UpVector, AimYawRad * 0.45)
							* FQuat(FVector::ForwardVector, AimPitchRadLocal * 0.35);
						ApplyCompSpaceDeltaRotation(Pose, BoneSpine02, FQuat::Slerp(FQuat::Identity, PeekAimQ, 0.5));
						ApplyCompSpaceDeltaRotation(Pose, BoneSpine03, FQuat::Slerp(FQuat::Identity, PeekAimQ, 0.5));
					}
					else
					{
						const FVector AimDirComp(-FMath::Sin(AimYawRad) * FMath::Cos(AimPitchRadLocal), FMath::Cos(AimYawRad) * FMath::Cos(AimPitchRadLocal), FMath::Sin(AimPitchRadLocal));
						const FVector GripR = FVector(-14.0 + LeanLateralBodyXCm * 0.65, 22.0 + LeanFwdBodyYCm * 0.5, TorsoHeightCm + 4.0) - AimDirComp * KickCm;
						const FVector SupportL = GripR + AimDirComp * (CE.bIsWeaponPistol ? 5.0 : 29.0) + FVector(CE.bIsWeaponPistol ? 2.0 : 3.0, 0.0, -1.5);
						SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, GripR, ElbowPoleR, CE.RightHandIKWeight);
						if (CoverLeftIKAllow > 0.05f)
						{
							SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, SupportL, ElbowPoleL, CE.LeftHandIKWeight * CoverLeftIKAllow);
						}
					}
				}
				else if (Params.EffectiveStance != ESpaceStance::Unarmed
					&& (!bActiveArmedMocap || Params.bHasLeftHandLocal) && CoverLeftIKAllow > 0.05f)
				{
					// Hidden in cover: weapon tucked compactly across chest + support hand on CoverLipBrace_L / CoverWallBrace_L
					// (automatically yields completely during crouched cover reload/equip/holster so off-hand mag-swaps never clip).
					const FVector DefaultBraceL = CE.bIsLowCover
						? FVector(16.0, 36.0, TorsoHeightCm - 10.0)   // CoverLipBrace_L on low cover ledge
						: FVector(22.0, 34.0, TorsoHeightCm + 6.0);   // CoverWallBrace_L on vertical bulkhead
					const FVector TargetBraceL = ResolveErgonomicHandTarget(
						Pose, BoneUpperL, Params.bHasLeftHandLocal, Params.LeftHandLocalCm, DefaultBraceL, Params.HandIKAlpha);
					if (!bActiveArmedMocap)
					{
						const FVector TuckR(-13.0, 22.0, TorsoHeightCm - 4.0);
						SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, TuckR, ElbowPoleR, CE.RightHandIKWeight);
					}
					SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, TargetBraceL, ElbowPoleL, (bActiveArmedMocap ? 0.70f : CE.LeftHandIKWeight) * CoverLeftIKAllow);
				}
			}
			// B. Hand-to-Hand CQC Guard & Dynamic Melee Strike Pulse (Jab_L / Cross_R)
			else if (CE.bIsHandToHandGuard)
			{
				const bool bActiveMeleeMocap = bHasBaseClipPose && Params.bHasMeleeMocapBase;
				if (!bActiveMeleeMocap)
				{
					ApplySpinePitch(FMath::DegreesToRadians(8.0));
					const FQuat BladeYaw = FQuat(FVector::UpVector, FMath::DegreesToRadians(-14.0));
					ApplyCompSpaceDeltaRotation(Pose, BoneSpine02, FQuat::Slerp(FQuat::Identity, BladeYaw, 0.65));

					const FVector ChestOriginCm(0.0, 4.0, 126.0);
					FVector GuardL = CharLocalMetersToBodyCompCm(CE.LeftHandOffsetLocalM, ChestOriginCm);
					FVector GuardR = CharLocalMetersToBodyCompCm(CE.RightHandOffsetLocalM, ChestOriginCm);

					if (Params.MeleeStrikeAlpha > 1.0e-3f)
					{
						const double PunchExtendCm = 34.0 * FMath::Sin(static_cast<double>(Params.MeleeStrikeAlpha) * UE_PI);
						const bool bLeftJab = ((Params.MeleeActionCount & 1) != 0);
						if (bLeftJab)
						{
							GuardL.Y += PunchExtendCm;
							GuardL.X -= 6.0 * (PunchExtendCm / 34.0);
						}
						else
						{
							GuardR.Y += PunchExtendCm * 1.12;
							GuardR.X += 8.0 * (PunchExtendCm / 34.0);
						}
					}

					SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, GuardL, FVector(0.55, -0.35, -0.75).GetSafeNormal(), 1.0f);
					SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, GuardR, FVector(-0.55, -0.35, -0.75).GetSafeNormal(), 1.0f);
				}
			}
			// C. Armed Rifle / Pistol Patrol (Low-Ready) & Aimed (8-Way ADS + Recoil)
			else
			{
				const bool bIsAds = (Params.Overlay == ESpaceLocomotionOverlay::ArmedAimRifle);
				const bool bActiveArmedMocap = bHasBaseClipPose && Params.bHasArmedMocapBase;
				const float WeaponLeftIKAllow = FMath::Clamp(1.0f - Params.UpperBodySuppressWeaponIKAlpha, 0.0f, 1.0f);
				const double AimYawRad = FMath::DegreesToRadians(static_cast<double>(CE.ClampedAimYawDeg));
				const double AimPitchRadLocal = FMath::DegreesToRadians(static_cast<double>(CE.ClampedAimPitchDeg + Params.RecoilPitchDeg));
				const double KickCm = static_cast<double>(Params.RecoilKickbackCm);

				if (bIsAds)
				{
					ApplySpinePitch(FMath::DegreesToRadians((bActiveArmedMocap ? 0.0 : 5.0) - static_cast<double>(Params.RecoilPitchDeg) * 0.45));
					const FQuat UpperAimQ = FQuat(FVector::UpVector, AimYawRad * 0.45)
						* FQuat(FVector::ForwardVector, AimPitchRadLocal * 0.35);
					ApplyCompSpaceDeltaRotation(Pose, BoneSpine02, FQuat::Slerp(FQuat::Identity, UpperAimQ, static_cast<double>(CE.Spine02BlendWeight) * 0.5));
					ApplyCompSpaceDeltaRotation(Pose, BoneSpine03, FQuat::Slerp(FQuat::Identity, UpperAimQ, static_cast<double>(CE.Spine02BlendWeight) * 0.5));

					if (bActiveArmedMocap)
					{
						// Real Lyra Rifle/Pistol ADS mocap active: preserve natural arm posture and only apply
						// explicit world-space left-hand weapon foregrip target when supplied.
						if (Params.bHasLeftHandLocal && Params.HandIKAlpha > 0.25f && WeaponLeftIKAllow > 0.05f)
						{
							const FVector TargetL = ResolveErgonomicHandTarget(
								Pose, BoneUpperL, true, Params.LeftHandLocalCm, Params.LeftHandLocalCm, Params.HandIKAlpha);
							SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, TargetL, ElbowPoleL, CE.LeftHandIKWeight * Params.HandIKAlpha * WeaponLeftIKAllow);
						}
					}
					else
					{
						const FVector AimDirComp(
							-FMath::Sin(AimYawRad) * FMath::Cos(AimPitchRadLocal),
							FMath::Cos(AimYawRad) * FMath::Cos(AimPitchRadLocal),
							FMath::Sin(AimPitchRadLocal));

						if (CE.bIsWeaponPistol)
						{
							// Pistol ADS: two-hand Weaver/Isosceles support grip (`PistolSupport_L`, 0.95 weight).
							const FVector PistolGripR = FVector(-4.0, 20.0, 138.0) + AimDirComp * (26.0 - KickCm);
							const FVector PistolSupportL = PistolGripR + FVector(2.0, -3.5, -1.0);
							const FVector TargetL = ResolveErgonomicHandTarget(
								Pose, BoneUpperL, Params.bHasLeftHandLocal, Params.LeftHandLocalCm, PistolSupportL, FMath::Max(Params.HandIKAlpha, CE.LeftHandIKWeight));
							SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, PistolGripR, ElbowPoleR, CE.RightHandIKWeight);
							SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, TargetL, ElbowPoleL, CE.LeftHandIKWeight * WeaponLeftIKAllow);
						}
						else
						{
							// Rifle ADS: shoulder-wedged WeaponGrip_R + extended WeaponForegrip_L ([0.31, -0.01, -0.015] m).
							const FVector RifleGripR = FVector(-14.0, 18.0, 136.0) + AimDirComp * (8.0 - KickCm);
							const FVector RifleForegripL = RifleGripR + AimDirComp * 31.0 + FVector(1.0, 0.0, -1.5);
							const FVector TargetL = ResolveErgonomicHandTarget(
								Pose, BoneUpperL, Params.bHasLeftHandLocal, Params.LeftHandLocalCm, RifleForegripL, FMath::Max(Params.HandIKAlpha, CE.LeftHandIKWeight));
							SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, RifleGripR, ElbowPoleR, CE.RightHandIKWeight);
							SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, TargetL, FVector(0.35, -0.45, -0.82).GetSafeNormal(), CE.LeftHandIKWeight * WeaponLeftIKAllow);
						}
					}
				}
				else if (!bActiveArmedMocap)
				{
					// Procedural pre-mocap Low-Ready Patrol: muzzle disciplined -28 deg pitch / +22 deg yaw.
					ApplySpinePitch(FMath::DegreesToRadians(3.5));
					if (CE.bIsWeaponPistol)
					{
						// Pistol Low-Ready Patrol: single-hand right low-ready, relaxed left arm.
						const FVector PistolPatrolR(-14.0, 26.0, 108.0);
						const FVector RelaxedSideL(22.0, 8.0, 90.0);
						SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, PistolPatrolR, ElbowPoleR, CE.RightHandIKWeight);
						SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, RelaxedSideL, ElbowPoleL, 0.85f * WeaponLeftIKAllow);
					}
					else
					{
						// Rifle Low-Ready Patrol: WeaponGrip_R (0.95) + WeaponForegrip_L (1.0, [0.28, 0, -0.02] m) across chest.
						const double MuzzlePitchRad = FMath::DegreesToRadians(static_cast<double>(CE.MuzzlePitchDeg));
						const double MuzzleYawRad = FMath::DegreesToRadians(static_cast<double>(CE.MuzzleYawDeg));
						const FVector LowDirComp(
							FMath::Sin(MuzzleYawRad) * FMath::Cos(MuzzlePitchRad),
							FMath::Cos(MuzzleYawRad) * FMath::Cos(MuzzlePitchRad),
							FMath::Sin(MuzzlePitchRad));
						const FVector RiflePatrolR(-15.0, 20.0, 118.0);
						const FVector RiflePatrolL = RiflePatrolR + LowDirComp * 28.0 + FVector(0.0, 0.0, -2.0);
						const FVector TargetL = ResolveErgonomicHandTarget(
							Pose, BoneUpperL, Params.bHasLeftHandLocal, Params.LeftHandLocalCm, RiflePatrolL, FMath::Max(Params.HandIKAlpha, CE.LeftHandIKWeight));
						SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, RiflePatrolR, ElbowPoleR, CE.RightHandIKWeight);
						SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, TargetL, ElbowPoleL, CE.LeftHandIKWeight * WeaponLeftIKAllow);
					}
				}
				else if (bActiveArmedMocap && !CE.bIsWeaponPistol)
				{
					// Real Lyra Rifle Low-Ready Patrol: Lyra's MM_Rifle_Walk_Fwd / Idle_Hipfire holds the rifle
					// horizontally ready to fire. Apply an anatomical Low-Ready Rifle Lowering Pose (tilting
					// muzzle ~30 deg downward and ~10 deg inward across torso) when patrolling without aiming,
					// firing, or reloading so ArmedPatrolRifleLow visibly lowers the weapon into relaxed carry!
					const float RecoilFade = 1.0f - FMath::Clamp(Params.RecoilKickbackCm / 0.5f, 0.0f, 1.0f);
					const float LowReadyAlpha = (Params.EffectiveStance == ESpaceStance::Rifle
						&& Params.Overlay == ESpaceLocomotionOverlay::ArmedPatrolRifleLow)
						? (WeaponLeftIKAllow * RecoilFade)
						: 0.0f;
					if (LowReadyAlpha > 0.05f)
					{
						const double DownRad = FMath::DegreesToRadians(30.0 * static_cast<double>(LowReadyAlpha));
						const double InwardRad = FMath::DegreesToRadians(10.0 * static_cast<double>(LowReadyAlpha));
						const FVector LowReadyDir(
							FMath::Sin(InwardRad) * FMath::Cos(DownRad),
							FMath::Cos(InwardRad) * FMath::Cos(DownRad),
							-FMath::Sin(DownRad));
						const FQuat LowReadyTiltQ = FQuat::FindBetweenNormals(
							FVector(0.0, 1.0, 0.0),
							LowReadyDir.GetSafeNormal());
						// Cumulative parent->child weights sum to 1.00 on hand_r so SM_rifle tilts cleanly 30 deg down.
						ApplyCompSpaceDeltaRotation(Pose, BoneClavR, FQuat::Slerp(FQuat::Identity, LowReadyTiltQ, 0.20));
						ApplyCompSpaceDeltaRotation(Pose, BoneUpperR, FQuat::Slerp(FQuat::Identity, LowReadyTiltQ, 0.55));
						ApplyCompSpaceDeltaRotation(Pose, BoneLowerR, FQuat::Slerp(FQuat::Identity, LowReadyTiltQ, 0.15));
						ApplyCompSpaceDeltaRotation(Pose, BoneHandR, FQuat::Slerp(FQuat::Identity, LowReadyTiltQ, 0.10));
					}

					if (Params.bHasLeftHandLocal && Params.HandIKAlpha > 0.25f && WeaponLeftIKAllow > 0.05f)
					{
						// Real Lyra Rifle Low-Ready / Hipfire mocap active + explicit world foregrip lock.
						const FVector TargetL = ResolveErgonomicHandTarget(
							Pose, BoneUpperL, true, Params.LeftHandLocalCm, Params.LeftHandLocalCm, Params.HandIKAlpha);
						SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, TargetL, ElbowPoleL, CE.LeftHandIKWeight * Params.HandIKAlpha * WeaponLeftIKAllow);
					}
				}
			}

			// D. Calibrated Two-Bone Left-Hand Weapon Foregrip / Support Lock (runs for ALL armed rifles,
			//    procedural pistol fallback, and cover peek stances so hand_l NEVER drifts off-weapon!
			//    For real retargeted Lyra MH_MM_Pistol_* clips, native two-handed Weaver support hand pose
			//    already wraps the right hand/grip cleanly without IK wrist twisting. Automatically yields
			//    during Reload/Equip upper-body animations and smoothly glides back onto foregrip at t=0.80..0.98.)
			const float ForegripAllow = FMath::Clamp(1.0f - Params.UpperBodySuppressWeaponIKAlpha, 0.0f, 1.0f);
			const bool bSkipPistolMocapLeftIK = CE.bIsWeaponPistol && bHasBaseClipPose && Params.bHasArmedMocapBase;
			if (!Params.bSupportInHandR
				&& CE.bUseTwoHandGrip && !CE.bIsCrateCarry && !CE.bIsHandToHandGuard && !bSkipPistolMocapLeftIK && ForegripAllow > 0.05f)
			{
				const FVector WeaponElbowPoleL = FVector(0.32, -0.45, -0.84).GetSafeNormal();
				const float EffectiveLeftAlpha = Params.LeftHandIKAlpha * ForegripAllow;
				const bool bHasCalibratedTarget = Params.bHasLeftHandIKTarget && EffectiveLeftAlpha > 0.05f;
				if (bHasCalibratedTarget)
				{
					const FVector TargetL = ResolveErgonomicHandTarget(
						Pose, BoneUpperL, true, Params.LeftHandIKTargetCompCm, Params.LeftHandIKTargetCompCm, EffectiveLeftAlpha);
					SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, TargetL, WeaponElbowPoleL, EffectiveLeftAlpha);
					if (Params.bHasLeftHandIKRot)
					{
						const FCompactPoseBoneIndex HandLIdx = FindCompactBone(Pose, BoneHandL);
						if (HandLIdx.IsValid())
						{
							const FQuat CurHandL = GetBoneCompTransform(Pose, HandLIdx).GetRotation();
							SetBoneCompRotation(Pose, HandLIdx, FQuat::Slerp(CurHandL, Params.LeftHandIKRotComp, FMath::Clamp(EffectiveLeftAlpha, 0.0f, 1.0f)).GetNormalized());
						}
					}
				}
				else if (CE.LeftHandIKWeight * ForegripAllow > 0.25f)
				{
					// Deterministic hand_r-anchored safety net: lock hand_l onto the rifle foregrip (or pistol
					// Weaver support grip) derived directly from the live animated hand_r bone position!
					const FCompactPoseBoneIndex HandRIdx = FindCompactBone(Pose, BoneHandR);
					if (HandRIdx.IsValid())
					{
						const float NetWeight = CE.LeftHandIKWeight * ForegripAllow;
						const FVector HandRPos = GetBoneCompTransform(Pose, HandRIdx).GetLocation();
						const double AimYawRad = FMath::DegreesToRadians(static_cast<double>(CE.ClampedAimYawDeg));
						const double AimPitchRadLocal = FMath::DegreesToRadians(static_cast<double>(CE.ClampedAimPitchDeg));
						const FVector AimDirComp(
							-FMath::Sin(AimYawRad) * FMath::Cos(AimPitchRadLocal),
							FMath::Cos(AimYawRad) * FMath::Cos(AimPitchRadLocal),
							FMath::Sin(AimPitchRadLocal));
						const FVector SafeTargetL = CE.bIsWeaponPistol
							? (HandRPos + FVector(3.5, -2.0, -1.5))
							: (HandRPos + AimDirComp * 26.0 + FVector(2.0, 0.0, -1.5));
						const FVector ClampedTargetL = ResolveErgonomicHandTarget(
							Pose, BoneUpperL, true, SafeTargetL, SafeTargetL, NetWeight);
						SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, ClampedTargetL, WeaponElbowPoleL, NetWeight);
					}
				}
			}
		}

		// ---------------------------------------------------------------------
		// 3. Pre-GASP Fallback When Base Clips Are Not Compatible With MetaHuman
		//    (Prevents static reference A-pose during plaza stroll / catwalk walk!)
		//    NOTE: Universal Planet-Up Foot-Lock IK + Pelvis Drop now runs OUTSIDE
		//    this block via ApplyUniversalFootLockIK() on EVERY grounded MetaHuman.
		// ---------------------------------------------------------------------
		if (!bHasBaseClipPose)
		{
			RelaxShoulders(5.0);
			const double BreathRad = FMath::DegreesToRadians(1.2 * FMath::Sin(static_cast<double>(Params.IdlePhaseSec) * 1.6));
			ApplySpinePitch(BreathRad);

			const float MoveWeight = FMath::Clamp(Params.GroundSpeedCm / 120.0f, 0.0f, 1.0f);
			const double PhaseRad = static_cast<double>(Params.StridePhase) * UE_TWO_PI;
			const double SinP = FMath::Sin(PhaseRad);
			const double CosP = FMath::Cos(PhaseRad);

			if (MoveWeight > 0.05f)
			{
				const FCompactPoseBoneIndex FootIdxL = FindCompactBone(Pose, BoneFootL);
				const FCompactPoseBoneIndex FootIdxR = FindCompactBone(Pose, BoneFootR);
				const FQuat FootStandingL = FootIdxL.IsValid() ? GetBoneCompTransform(Pose, FootIdxL).GetRotation() : FQuat::Identity;
				const FQuat FootStandingR = FootIdxR.IsValid() ? GetBoneCompTransform(Pose, FootIdxR).GetRotation() : FQuat::Identity;

				const double StrideLen = 28.0 * static_cast<double>(MoveWeight);
				const double LiftL = FMath::Max(0.0, CosP) * 10.0 * static_cast<double>(MoveWeight);
				const double LiftR = FMath::Max(0.0, -CosP) * 10.0 * static_cast<double>(MoveWeight);

				const FVector FootTargetL(11.0, StrideLen * SinP, 9.0 + LiftL);
				const FVector FootTargetR(-11.0, -StrideLen * SinP, 9.0 + LiftR);

				SolveTwoBoneLimbIK(Pose, BoneThighL, BoneCalfL, BoneFootL, FootTargetL, KneePoleL, MoveWeight);
				SolveTwoBoneLimbIK(Pose, BoneThighR, BoneCalfR, BoneFootR, FootTargetR, KneePoleR, MoveWeight);

				if (FootIdxL.IsValid())
				{
					SetBoneCompRotation(Pose, FootIdxL, FootStandingL);
				}
				if (FootIdxR.IsValid())
				{
					SetBoneCompRotation(Pose, FootIdxR, FootStandingR);
				}
			}

			// Natural arms down at sides (with gentle counter-swing while walking, unless carrying crate/drink or active combat stance).
			if (!Params.CombatEval.bCombatOrCarryActive && Params.Overlay != ESpaceLocomotionOverlay::CarryCargoCrateTwoHand)
			{
				const double ArmSwing = 16.0 * static_cast<double>(MoveWeight);
				const double SpeakLiftR = Params.bIsSpeaking ? (14.0 + 3.0 * FMath::Sin(static_cast<double>(Params.IdlePhaseSec) * 3.1)) : 0.0;
				const FVector HandL(22.0, 6.0 - ArmSwing * SinP, 88.0 + FMath::Abs(SinP) * 3.0 * MoveWeight);
				const FVector HandR(-22.0, 6.0 + ArmSwing * SinP + (Params.bIsSpeaking ? 16.0 : 0.0), 88.0 + SpeakLiftR + FMath::Abs(SinP) * 3.0 * MoveWeight);
				SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, HandL, ElbowPoleL, 1.0f);
				if (Params.Overlay != ESpaceLocomotionOverlay::HoldDrinkGlass)
				{
					SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, HandR, ElbowPoleR, 1.0f);
				}
			}
		}
	}

	/** Computes a bone's component-space Z height in the skeleton's reference pose. */
	double GetRefBoneCompZ(const FCompactPose& Pose, const FCompactPoseBoneIndex Bone)
	{
		if (!Bone.IsValid())
		{
			return 10.0;
		}
		FTransform Out = Pose.GetRefPose(Bone);
		for (FCompactPoseBoneIndex Parent = Pose.GetParentBoneIndex(Bone); Parent.IsValid(); Parent = Pose.GetParentBoneIndex(Parent))
		{
			Out = Out * Pose.GetRefPose(Parent);
		}
		return Out.GetLocation().Z;
	}

	// One anchor per foot. Only the game thread reads the mesh and its moving
	// support. Pose evaluation sees a value snapshot and owns the two anchors.
	struct FToeAnchor
	{
		SpaceGait::FContact Contact;
		SpaceGround::FTread Tread;
		FVector SupportPoint = FVector::ZeroVector;
		FVector RawPoint = FVector::ZeroVector;
		double LastLift = 0.;
		bool bValid = false;

		FVector Displacement(const FCompactPose& Pose, const FName ToeName, const FSmartObjectPoseParams& Params)
		{
			const FCompactPoseBoneIndex ToeIdx = FindCompactBone(Pose, ToeName);
			if (!ToeIdx.IsValid()) { *this = FToeAnchor{}; return FVector::ZeroVector; }
			const FVector Toe = GetBoneCompTransform(Pose, ToeIdx).GetTranslation();
			const double Reference = GetRefBoneCompZ(Pose, ToeIdx);
			const double Source = Params.Ground ? Params.Ground->Source.SourceHeight(Toe.Y,true) : 0.;
			const double Lift = Toe.Z - Source - FMath::Clamp(Reference, 0., 4.);
			const double Dt = Params.ContactDeltaSeconds;
			const double Rise = bValid && Dt > 1.e-4 ? (Lift - LastLift) / Dt : 0.;
			// Compare consecutive uncorrected samples relative to the
			// same floor or moving deck, in unscaled skeleton centimetres.
			const double TravelRate = Params.bMeasureToeSpeed && bValid && Dt>1.e-4 && Dt<.102
				? FVector::Dist2D(Toe,Params.MeshInSupport.InverseTransformPosition(RawPoint))/Dt : 0.;
			RawPoint = Params.MeshInSupport.TransformPosition(Toe);
			LastLift = Lift;
			bValid = true;
			FVector Shift = Contact.bPlanted ? Params.MeshInSupport.InverseTransformPosition(SupportPoint) - Toe : FVector::ZeroVector;
			Shift.Z = 0.;
			const double Alpha = Contact.Update(Dt, Lift, Shift.Size(), Params.GroundSpeedCm, Rise, TravelRate);
			const bool bTrackingTread = Params.Ground && Params.Ground->TracksTread();
			if (!(Dt>0. && Dt<.102) || (!bTrackingTread && (!Contact.bPlanted || Contact.bJustLanded || !Params.Ground)))
			{
				Tread = {};
			}
			if (Contact.bJustLanded)
			{
				SupportPoint = Params.MeshInSupport.TransformPosition(Toe);
			}
			if (Alpha <= 0.) { return FVector::ZeroVector; }
			return Shift.GetClampedToMaxSize(13.5) * Alpha;
		}
	};

	struct FStrideAnchors
	{
		FToeAnchor Left;
		FToeAnchor Right;
		SpaceGait::FTurn Turn;
		FVector Facing = FVector::ZeroVector;
		FVector Origin = FVector::ZeroVector;
		FTransform Flat[2];
		FTransform Lifted[2]; // (where the raised foot was)
		int32 Raised = INDEX_NONE;
		double Delta0 = 0.;    // (only for the log of -TurnFeet)
		FVector Shift[2] = {FVector::ZeroVector, FVector::ZeroVector};
		FQuat Tilt[2] = {FQuat::Identity, FQuat::Identity};
		double Side = 0.;
		double Drop = 0.;
		double ReachSink = 0.;
		bool bActive = false;

		SpaceGait::FTransfer Transfer;
		SpaceGait::FClearance Clearance[2];
		SpaceGait::FToeRelease Release[2];
		FVector LastToe[2] = {FVector::ZeroVector, FVector::ZeroVector};
		bool bHasToe[2] = {};
		FTransform LastAnkle[2];
		FTransform Initial[2];
		FTransform Rest[2];
		double IdleTime = 0.;
		bool bMeasuredRest = false;
		bool bRecovering = false;
		bool bLastAnkle = false;
		int32 FirstPlant = INDEX_NONE;
		bool bLanded[2] = {};
		SpacePlayerStride::FFootfall Catch[2];
		SpacePlayerCrouch::FPrints Prints;
		FQuat BeforePosture[2] = {FQuat::Identity,FQuat::Identity};

		// The regular branch snapshot is intentionally taken before IK.
		// A braking foot may be half a stride away from that authored
		// position. Start from the last two solved feet on the support.
		bool ChangePosture(const FSmartObjectPoseParams& Params, const FCompactPose& Pose,
			const FTransform& L,const FTransform& R)
		{
			const auto& Motion=Params.Posture;
			if (!Motion.Active() || !bLastAnkle || Params.ContactDeltaSeconds<=0. || Params.GroundSpeedCm>32.
				|| Params.Ground || FMath::Abs(Params.LeftFootOffsetCm)>3.
				|| FMath::Abs(Params.RightFootOffsetCm)>3.)
			{
				Prints.Valid=false;
				return false;
			}
			if (Motion.Mark)
			{
				const auto Print=[&](int32 I, FName Bone, const FTransform& Raw)
				{
					const auto Id=FindCompactBone(Pose,Bone);
					if (!Id.IsValid()) { return SpacePlayerCrouch::FToe{0.,0.,-1.}; }
					const FTransform Last=LastAnkle[I].GetRelativeTransform(Params.MeshInSupport);
					BeforePosture[I]=Last.GetRotation();
					const FVector Offset=Raw.InverseTransformPosition(GetBoneCompTransform(Pose,Id).GetLocation());
					const FVector Toe=Last.TransformPosition(Offset);
					const double Lift=FMath::Min(Toe.Z-2.44,Last.GetLocation().Z-7.85);
					return SpacePlayerCrouch::FToe{Toe.X,Toe.Y,FMath::Max(0.,Lift)};
				};
				Prints.Mark(Motion.Low,Print(0,TEXT("ball_l"),L),Print(1,TEXT("ball_r"),R));
			}
			if (!Prints.Valid) { return false; }
			const double Hold=Motion.Influence*(1.-SpacePlayerCrouch::Smooth(0.,.29,Motion.FootPhase));
			Tilt[0]=FQuat::Slerp(FQuat::Identity,BeforePosture[0]*L.GetRotation().Inverse(),Hold).GetNormalized();
			Tilt[1]=FQuat::Slerp(FQuat::Identity,BeforePosture[1]*R.GetRotation().Inverse(),Hold).GetNormalized();
			Transfer={};
			// If the next input starts a walk, Step must be ready to push
			// off these prints even as the torso finishes its crossfade.
			Transfer.Rest=.12;
			FirstPlant=INDEX_NONE;
			bRecovering=false;
			Side=Drop=0.;
			return true;
		}

		void Remember(const FTransform& Frame, const FTransform& L, const FTransform& R)
		{
			LastAnkle[0] = L * Frame;
			LastAnkle[1] = R * Frame;
			bLastAnkle = true;
		}

		// Blend the ankle in the support's frame. An idle-to-run crossfade
		// in bone space can drag a boot almost half a metre on a short start.
		// Sample the *solved* last ankle so that a deceleration begins at the
		// actual contact on the floor, including aboard a moving ship.
		bool Step(const FSmartObjectPoseParams& Params, const FTransform& L, const FTransform& R,
			FVector& PinLeft, FVector& PinRight)
		{
			const FTransform& Frame = Params.MeshInSupport;
			Transfer.Advance(Params.ContactDeltaSeconds, Params.GroundSpeedCm);
			const double Elapsed = Params.Transition.Elapsed;
			const bool bLevel = !Params.Ground || !Params.Ground->Surface.Valid;
			if (Params.bReturnToRest && bLevel && !Transfer.Active && Params.GroundSpeedCm<8.
				&& Params.Transition.Take==SpacePlayerStride::ETake::None)
			{
				IdleTime += Params.ContactDeltaSeconds;
				if (IdleTime>.075 && L.GetLocation().Size2D()<29. && R.GetLocation().Size2D()<29.
					&& FMath::Abs(L.GetLocation().Z-8.)<6. && FMath::Abs(R.GetLocation().Z-8.)<6.)
				{
					Rest[0]=L;
					Rest[1]=R;
					bMeasuredRest=true;
				}
			}
			else { IdleTime=0.; }
			if (!Params.Transition.Stops() || !bLevel || !Params.bReturnToRest) { bRecovering=false; }
			if (Params.Transition.Stops() && !Params.Transition.RunsOut && (Elapsed<SpacePlayerStride::FFootfall::Duration || bRecovering) && bLastAnkle
				&& Params.ContactDeltaSeconds > 0.)
			{
				Transfer.Active = false;
				Left = Right = FToeAnchor{};
				if (Params.Transition.Crossfade > 0. || FirstPlant == INDEX_NONE)
				{
					bRecovering = Params.bReturnToRest && bMeasuredRest && bLevel && Elapsed<.176;
					Initial[0] = LastAnkle[0];
					Initial[1] = LastAnkle[1];
					const auto Height = [&](int32 I)
					{
						const double Heel = Frame.InverseTransformPosition(Initial[I].GetLocation()).Z - 7.85;
						return bHasToe[I] ? FMath::Min(Heel, Frame.InverseTransformPosition(LastToe[I]).Z-2.44) : Heel;
					};
					FirstPlant = Height(0) < Height(1) ? 0 : 1;
					bLanded[0] = bLanded[1] = false;
					const FVector Prior = Frame.InverseTransformPosition(Initial[FirstPlant].GetLocation());
					bLanded[FirstPlant] = Prior.Size2D()<64. && Prior.Z<29.;
				}
				Side = Drop = 0.;
				for (int32 I=0; I<2; ++I)
				{
					const FTransform& Raw = I==0 ? L : R;
					FVector& Pin = I==0 ? PinLeft : PinRight;
					const bool bFirst = I==FirstPlant;
					const FTransform Foot = Initial[I].GetRelativeTransform(Frame);
					// If a sprint ended in flight or the old print has passed
					// beyond leg reach, let that boot travel into the landing.
					if (!bLanded[I])
					{
						if (Elapsed >= (bFirst ? .04 : .12))
						{
							Initial[I] = Raw * Frame;
							bLanded[I] = true;
						}
						Pin = FVector::ZeroVector;
						Tilt[I] = FQuat::Identity;
						Catch[I] = SpacePlayerStride::FFootfall::Brake(Elapsed,bFirst);
						continue;
					}
					if (bRecovering)
					{
						// Rest is a local pose. The loaded ankle is in the
						// frame of the floor, including a moving flight deck.
						const FTransform& Goal = Rest[I];
						const double Travel = FMath::Max(FVector::Dist2D(Goal.GetLocation(),Foot.GetLocation()),
							16.*Goal.GetRotation().AngularDistance(Foot.GetRotation()));
						const auto Motion = SpacePlayerStride::FFootfall::Recover(Elapsed,bFirst,Travel);
						Catch[I] = Motion;
						Pin = FMath::Lerp(Goal.GetLocation(),Foot.GetLocation(),Motion.Hold)-Raw.GetLocation();
						Pin.Z = 0.;
						const FQuat TurnTo = FQuat::Slerp(Goal.GetRotation(),Foot.GetRotation(),Motion.Hold);
						Tilt[I] = (TurnTo*Raw.GetRotation().Inverse()).GetNormalized();
						Drop = FMath::Max(Drop,SpacePlayerStride::FFootfall::Settle(Elapsed,Travel));
						Side += (I==0 ? -.20 : .20)*Motion.Arc;
						continue;
					}
					FVector Offset = Foot.GetLocation()-Raw.GetLocation();
					Offset.Z = 0.;
					Catch[I] = SpacePlayerStride::FFootfall::Brake(Elapsed,bFirst,Offset.Size());
					Pin = Offset*Catch[I].Hold;
					const FQuat Delta = (Foot.GetRotation()*Raw.GetRotation().Inverse()).GetNormalized();
					Tilt[I] = FQuat::Slerp(FQuat::Identity,Delta,Catch[I].Hold);
				}
				return true;
			}
			FirstPlant = INDEX_NONE;
			if (Params.Transition.Starts() || Params.Transition.Stops())
			{
				// Toe-off and recovery are already in these takes.
				Transfer.Active = false;
				return false;
			}
			if (!Transfer.Active || !bLastAnkle) { return false; }
			if (Transfer.JustBegan)
			{
				Initial[0] = LastAnkle[0];
				Initial[1] = LastAnkle[1];
				if (!Transfer.Moving)
				{
					const double LeftHeight = Frame.InverseTransformPosition(Initial[0].GetLocation()).Z;
					const double RightHeight = Frame.InverseTransformPosition(Initial[1].GetLocation()).Z;
					// Settle the airborne foot first. If both are down, catch
					// balance on the foot with the smaller placement error.
					Transfer.Swing = FMath::Abs(LeftHeight - RightHeight) > .7
						? (LeftHeight > RightHeight ? 0 : 1) : (Left.Contact.bPlanted ? 1 : 0);
				}
			}
			const FTransform Start[] = {Initial[0].GetRelativeTransform(Frame), Initial[1].GetRelativeTransform(Frame)};
			const double TravelL = FVector::Dist2D(Start[0].GetLocation(), L.GetLocation());
			const double TravelR = FVector::Dist2D(Start[1].GetLocation(), R.GetLocation());
			if (FMath::Max(TravelL, TravelR) > 158.)
			{
				Transfer = {};
				return false;
			}
			if (Transfer.Swing < 0 && (FMath::Max(TravelL, TravelR) > 5.5 || Transfer.Phase >= .34))
			{
				// Let the motion-matched clip choose the stepping side. The
				// foot moving farthest from its previous print swings first.
				Transfer.Swing = TravelL + FMath::Max(0., L.GetLocation().Z - Start[0].GetLocation().Z) >
					TravelR + FMath::Max(0., R.GetLocation().Z - Start[1].GetLocation().Z) ? 0 : 1;
			}
			const double Speed = Params.GroundSpeedCm;
			const double Fast = FMath::SmoothStep(235., 485., Speed);
			const double Span = FMath::Max(TravelL, TravelR);
			const double Balance = Transfer.Moving ? 1. : FMath::SmoothStep(3., 17., Span);
			Side = Drop = 0.;
			for (int32 I = 0; I < 2; ++I)
			{
				const auto Curve = Transfer.Step(I);
				const FTransform& Raw = I == 0 ? L : R;
				FVector& Pin = I == 0 ? PinLeft : PinRight;
				const FTransform& Foot = Start[I];
				const FVector At = Raw.GetLocation();
				const double Gap = I == 0 ? TravelL : TravelR;
				const double Strength = Transfer.Moving ? 1. : FMath::SmoothStep(2., 10., Gap);
				const double Hold = Curve.Hold * (1. - FMath::SmoothStep(49., 83., Foot.GetLocation().Size2D()));
				const FVector Desired = FMath::Lerp(At + Pin, Foot.GetLocation(), Hold);
				Pin = Desired - At;
				const double Arch = Curve.Lift * Strength * (1. - Fast * .16);
				// The capture may already contain toe-off. Do not add another
				// full arc to a high swing knee or a heel raised by a stair.
				Pin.Z += Arch * (1. - FMath::SmoothStep(10., 19., Desired.Z));
				const FQuat HoldRot = (Foot.GetRotation() * Raw.GetRotation().Inverse()).GetNormalized();
				Tilt[I] = (FQuat(FVector::ForwardVector, Curve.Rock * Strength)
					* FQuat::Slerp(FQuat::Identity, HoldRot, Hold)).GetNormalized();
				const double WeightShift = Curve.Lift * Balance;
				Side += (I == 0 ? 1. : -1.) * WeightShift * (Params.bPlayerStride ? -.185 : .185);
				Drop += WeightShift * .16;
			}
			return true;
		}

		// Integrate the change in yaw of the body relative to its support.
		// The animated upper body, idle breathing and gaze can all continue
		// independently while weight transfers between planted toes.
		bool Pivot(const FSmartObjectPoseParams& Params, const FTransform& L, const FTransform& R)
		{
			const FTransform& Frame = Params.MeshInSupport;
			const FVector Now = Frame.GetUnitAxis(EAxis::Y);
			const FVector At = Frame.GetLocation();
			const double Dt = Params.ContactDeltaSeconds;
			const bool bStable = Dt > 0. && Dt < .102 && !Facing.IsZero()
				&& FVector::DistSquared(Origin, At) < 4. * 4.;
			const double Delta = FMath::Atan2(FVector::DotProduct(FVector::CrossProduct(Facing, Now), Frame.GetUnitAxis(EAxis::Z)),
				FVector::DotProduct(Facing, Now));
			Facing = Now;
			Origin = At;
			Delta0 = Delta;
			// An idle pivot deliberately holds its last angles at rest.
			// A new posture can now inherit those solved prints instead
			// of holding a standing footprint throughout a squat.
			if (Params.Posture.Mark && FMath::Abs(Delta)<.011)
			{
				Turn = {};
				bActive = false;
			}
			if (!bStable || Params.GroundSpeedCm > 14.f || Params.bGiven)
			{
				Turn = {};
				Raised = INDEX_NONE;
				if (!bStable) { bActive = false; }
			}
			else
			{
				// The prints are taken as the turn begins. Somebody who stops and turns to whoever speaks to them was in mid-stride
				// then, and kept that stride for as long as they stood: so a foot far from the stance steps over to it.
				static const bool bPriorPrints = FParse::Param(FCommandLine::Get(), TEXT("PriorTurnPrints"));
				const bool bResettle = !bPriorPrints && (!Params.bPlayerStride || Params.bResidentStride) && bActive;
				const FTransform* Stance[] = {&L, &R};
				for (int32 I=0; I<2; ++I)
				{
					const double Off = FVector::Dist2D(Flat[I].GetLocation(), Stance[I]->GetLocation())+2.*FMath::Max(0., Flat[I].GetLocation().Z-Stance[I]->GetLocation().Z)+18.*Flat[I].GetRotation().AngularDistance(Stance[I]->GetRotation());
					Turn.Astray[I] = bResettle && Off > 7. ? FMath::Min(.16+.01*Off, .6) : 0.;
				}
				const bool bWas = Turn.bTurning;
				static const bool bPriorQuick = FParse::Param(FCommandLine::Get(), TEXT("PriorQuickTurn"));
				Turn.bQuick = !bPriorQuick;
				Turn.Gives = Params.HipsGive;
				Turn.Advance(Dt, Delta);
				if (!bPriorPrints && (!Params.bPlayerStride || Params.bResidentStride) && Turn.bTurning && !bWas && bLastAnkle)
				{
					// The feet are where they were last seen on the ground, not where the clip has them: braking, that is half a stride away.
					const FQuat Back(FVector::UpVector, Delta);
					for (int32 I=0; I<2; ++I)
					{
						const FTransform Seen = LastAnkle[I].GetRelativeTransform(Frame);
						// (On a slope the height comes from the ground, once.)
						FVector Print = Back.RotateVector(Seen.GetLocation());
						if (Params.Ground && FMath::Abs(Params.Ground->Surface.Center) > 1.5) { Print.Z = Stance[I]->GetLocation().Z; }
						Flat[I].SetLocation(Print);
						Flat[I].SetRotation((Back*Seen.GetRotation()).GetNormalized());
					}
				}
				if (Turn.Swing != Raised || (Raised != INDEX_NONE && Turn.Clock <= Dt*1.01))
				{
					if (bResettle && Raised != INDEX_NONE && Turn.Swing != Raised) { Flat[Raised].Blend(Lifted[Raised], *Stance[Raised], 1.f); }
					Raised = Turn.Swing;
					if (Raised != INDEX_NONE) { Lifted[Raised] = Flat[Raised]; }
				}
				if (bResettle && Raised != INDEX_NONE) { Flat[Raised].Blend(Lifted[Raised], *Stance[Raised], static_cast<float>(Turn.Placed)); }
			}
			if (!Turn.bTurning)
			{
				if (!bActive)
				{
					Flat[0] = L;
					Flat[1] = R;
					Side = Drop = 0.;
					return false;
				}
				// Dissolve the last pivot into the start of the next gait.
				const double Fade = FMath::Exp(-26. * Dt);
				Side *= Fade;
				Drop *= Fade;
				double Remaining = 0.;
				for (int32 I=0; I<2; ++I)
				{
					Shift[I] *= Fade;
					Tilt[I] = FQuat::Slerp(FQuat::Identity, Tilt[I], Fade);
					Remaining += Shift[I].Size() + 10.*Tilt[I].GetAngle();
				}
				bActive = Remaining > .04;
				return bActive;
			}
			bActive = true;
			Left = Right = FToeAnchor{};
			for (int32 I=0; I<2; ++I)
			{
				const FTransform& Foot = I == 0 ? L : R;
				const FQuat Rotate(FVector::UpVector, Turn.Yaw[I]);
				const FVector Target = Rotate.RotateVector(Flat[I].GetLocation()) + FVector::UpVector * Turn.Lift[I];
				Shift[I] = Target - Foot.GetLocation();
				Tilt[I] = (Rotate * FQuat(FVector::ForwardVector, Turn.Roll[I])
					* Flat[I].GetRotation() * Foot.GetRotation().Inverse()).GetNormalized();
			}
			Side = Turn.SideCm;
			Drop = Turn.DownCm;
			return true;
		}
	};

	/**
	 * AAA Upgrade 1: Universal Planet-Up Foot-Lock 2-Bone Leg IK + Pelvis Drop + Ankle Ground-Normal Alignment.
	 * Runs OUTSIDE `if (!bHasBaseClipPose)` so EVERY grounded MetaHuman (player + NPCs, Motion Matching +
	 * GASP/Lyra clips + fallback) plants both feet cleanly on stairs, slopes, ramps, and uneven catwalks,
	 * gated cleanly to zero when airborne, seated, or when a foot is mid-swing (> 12 cm above local ground).
	 */
	void ApplyUniversalFootLockIK(
		FCompactPose& Pose,
		const FSmartObjectPoseParams& Params,
		float& InOutSmoothedPelvisDropCm,
		FStrideAnchors& Anchors,
		const float DeltaSeconds)
	{
		const float SafeDt = FMath::Clamp(DeltaSeconds, 0.0f, 0.05f);
		const bool bAllowed = Params.bMetaHumanActive
			&& Params.bEnableFootLock
			&& !Params.bInAir
			&& !Params.bInSmartObject
			&& !Params.bHasSeatedMocapBase
			&& !Params.bTraversalActive
			&& !Params.bShipErgonomicActive
			&& !(Params.CombatEval.bIsLowCover && !Params.bHasCrouchMocapBase);

		if (!bAllowed)
		{
			Anchors = FStrideAnchors{};
			InOutSmoothedPelvisDropCm = FMath::FInterpTo(InOutSmoothedPelvisDropCm, 0.0f, SafeDt, 14.0f);
			return;
		}

		static const FName BonePelvis(TEXT("pelvis"));
		static const FName BoneThighL(TEXT("thigh_l"));
		static const FName BoneCalfL(TEXT("calf_l"));
		static const FName BoneFootL(TEXT("foot_l"));
		static const FName BoneThighR(TEXT("thigh_r"));
		static const FName BoneCalfR(TEXT("calf_r"));
		static const FName BoneFootR(TEXT("foot_r"));

		const FCompactPoseBoneIndex PelvisIdx = FindCompactBone(Pose, BonePelvis);
		const FCompactPoseBoneIndex ThighIdxL = FindCompactBone(Pose, BoneThighL);
		const FCompactPoseBoneIndex CalfIdxL = FindCompactBone(Pose, BoneCalfL);
		const FCompactPoseBoneIndex FootIdxL = FindCompactBone(Pose, BoneFootL);
		const FCompactPoseBoneIndex ThighIdxR = FindCompactBone(Pose, BoneThighR);
		const FCompactPoseBoneIndex CalfIdxR = FindCompactBone(Pose, BoneCalfR);
		const FCompactPoseBoneIndex FootIdxR = FindCompactBone(Pose, BoneFootR);

		if (!PelvisIdx.IsValid() || !FootIdxL.IsValid() || !FootIdxR.IsValid())
		{
			return;
		}

		const FVector SafeNormL = Params.LeftFootNormalComp.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		const FVector SafeNormR = Params.RightFootNormalComp.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);

		const bool bLeftFlat = (FMath::Abs(Params.LeftFootOffsetCm) < 0.25f) && (SafeNormL.Z > 0.998);
		const bool bRightFlat = (FMath::Abs(Params.RightFootOffsetCm) < 0.25f) && (SafeNormR.Z > 0.998);
		static const FName ToeL(TEXT("ball_l"));
		static const FName ToeR(TEXT("ball_r"));
		const FTransform OrigFootXfL = GetBoneCompTransform(Pose, FootIdxL);
		const FTransform OrigFootXfR = GetBoneCompTransform(Pose, FootIdxR);
		const bool bTurning = Anchors.Pivot(Params, OrigFootXfL, OrigFootXfR);
		FVector HoldL = bTurning ? Anchors.Shift[0] : Anchors.Left.Displacement(Pose, ToeL, Params);
		FVector HoldR = bTurning ? Anchors.Shift[1] : Anchors.Right.Displacement(Pose, ToeR, Params);
		if (bTurning) { Anchors.Transfer = {}; }
		if (bTurning) { Anchors.Prints.Valid=false; }
		const bool bPosture = !bTurning && Anchors.ChangePosture(Params,Pose,OrigFootXfL,OrigFootXfR);
		const bool bTransfer = !bTurning && !bPosture && Anchors.Step(Params, OrigFootXfL, OrigFootXfR, HoldL, HoldR);
		const bool bBalance = bTurning || bTransfer || bPosture;
		FQuat SurfaceTilt[2] = {FQuat::Identity,FQuat::Identity};
		double Load[2] = {};
		// Keep both ends of a boot on the same side of the ground.
		// A retargeted crossover can otherwise put the toe joint several
		// centimetres through a flat deck even with a valid ankle target.
		// (Where the stride is not matched to the ground, a loaded foot can slide enough to pass for a swinging one.
		// Whichever is lower carries them, so that one is never lifted.)
		double Bears[2] = {1.,1.};
		static const bool bPriorBearing = FParse::Param(FCommandLine::Get(),TEXT("PriorCarryWalk"));
		if (!bPriorBearing && !Params.bPlayerStride && !Params.Ground && !bBalance && Params.GroundSpeedCm < 260.f)
		{
			const auto Sole = [&Pose](FName Toe, const FTransform& Foot)
			{
				const auto Ball = FindCompactBone(Pose,Toe);
				return FMath::Min(Foot.GetLocation().Z-7.85, Ball.IsValid() ? GetBoneCompTransform(Pose,Ball).GetTranslation().Z-2.44 : 1.e3);
			};
			const double L = Sole(ToeL,OrigFootXfL), R = Sole(ToeR,OrigFootXfR), Low = FMath::Min(L,R);
			Bears[0] = FMath::SmoothStep(.3,2.6,L-Low);
			Bears[1] = FMath::SmoothStep(.3,2.6,R-Low);
		}
		const auto KeepSoleClear = [&Pose, &Bears, bBalance, bTurning, bPosture, &Params, &Anchors, &SurfaceTilt, &Load](int32 I, FName Toe,
			const FTransform& Foot, FVector& Hold)
		{
			const auto Ball = FindCompactBone(Pose, Toe);
			if (!Ball.IsValid()) { return; }
			const FVector FromAnkle = GetBoneCompTransform(Pose, Ball).GetTranslation() - Foot.GetLocation();
			const FVector Offset = bBalance ? Anchors.Tilt[I].RotateVector(FromAnkle) : FromAnkle;
			// Measure the target after horizontal planting, before leg reach
			// clamps or vertical correction. Keep the previous point in the
			// support frame and measure travel in the actor's tangent plane.
			FVector At = Foot.GetLocation() + Hold;
			FVector BallAt = At + Offset;
			const FTransform& Frame = Params.MeshInSupport;
			const bool bPrior = Anchors.bHasToe[I] && !bTurning;
			const FVector Prior = bPrior ? Frame.InverseTransformPosition(Anchors.LastToe[I]) : BallAt;
			FToeAnchor& Anchor = I==0 ? Anchors.Left : Anchors.Right;
			if (bPosture)
			{
				const auto& Motion=Params.Posture;
				const auto Goal=Anchors.Prints.Boot[I].At(Motion.FootPhase);
				const double Sole=FMath::Min(At.Z-7.85,BallAt.Z-2.44);
				const FVector Move(Goal.X-BallAt.X,Goal.Y-BallAt.Y,FMath::Clamp(Goal.Lift-Sole,-32.,32.));
				const FVector Correction=Move*Motion.Influence;
				Hold+=Correction;
				At+=Correction;
				BallAt+=Correction;
				if (Motion.Influence>.999)
				{
					Anchor.Contact={};
					Anchor.Contact.bPlanted=Goal.Lift<.45;
					Anchor.SupportPoint=Frame.TransformPosition(BallAt);
				}
			}
			const bool bStable = Params.Ground && Params.Ground->TracksTread() && !bBalance;
			const double ContactDt = Params.ContactDeltaSeconds;
			const bool bSame = bPrior && ContactDt>0. && ContactDt<.102;
			const bool bDownhill = bStable && Params.Ground->bForward && Params.Ground->Surface.Grade<0.
				&& Params.GroundSpeedCm>12.;
			if (bSame && (bDownhill || (Params.bLevelWalk && !bBalance)) && FMath::Abs(Prior.X-BallAt.X)<15.)
			{
				const double Source = bDownhill ? Params.Ground->Source.SourceHeight(Foot.GetLocation().Y+FromAnkle.Y,true) : 0.;
				const double Advance = SpaceGround::RetreatGuard(Prior.Y-BallAt.Y,BallAt.Z-2.44-Source,ContactDt);
				Hold.Y += Advance;
				At.Y += Advance;
				BallAt.Y += Advance;
			}
			const bool bFlat = Params.bEaseToeOff && Params.bLevelWalk && bSame && !bBalance
				&& !bStable && Params.GroundSpeedCm>60. && (!Params.Ground ||
					(!Params.Ground->Surface.Stairs() && FMath::Abs(Params.Ground->Surface.MotionGrade())<.075
						&& FMath::Abs(Params.Ground->Source.Blend)+FMath::Abs(Params.Ground->Source.Steps)<.01));
			auto& Release=Anchors.Release[I];
			// (That was for whoever walks dead straight at a fair pace only. A little off it, or slower, what held the boot was gone in one frame, and the boot stood still in the air.)
			static const bool bPriorRuns=FParse::Param(FCommandLine::Get(),TEXT("PriorToeRun"));
			const bool bRuns = !bPriorRuns && Params.bEaseToeOff && bSame && !bBalance && !bStable && Params.GroundSpeedCm>25. && (!Params.Ground ||
				(!Params.Ground->Surface.Stairs() && FMath::Abs(Params.Ground->Surface.MotionGrade())<.35));
			static const bool bPriorLet=FParse::Param(FCommandLine::Get(),TEXT("PriorToeLet"));
			if (double GoalX=0.,GoalY=0.; !bPriorLet && Release.Let(ContactDt,bFlat || bRuns,Anchor.Contact.bPlanted ? Anchor.Contact.Full : 0.,Params.GroundSpeedCm,Hold.X,Hold.Y,GoalX,GoalY))
			{
				// (Not back faster than half of what the boot goes forward meanwhile.)
				const FVector Carry(GoalX-Hold.X,FMath::Max(GoalY-Hold.Y,-.45*FMath::Max(0.,BallAt.Y-Prior.Y)),0.);
				Hold+=Carry;
				At+=Carry;
				BallAt+=Carry;
			}
			const double Weight=bPriorLet ? Release.Advance(ContactDt,bFlat,Anchor.Contact.bPlanted,Hold.X,Hold.Y) : 0.;
			if (Weight>0.)
			{
				// RetreatGuard can already supply part of the forward
				// correction on the first unloaded sample.
				const double Forward=Weight*Release.Y-Hold.Y;
				const double Room=.45*FMath::Max(0.,BallAt.Y-Prior.Y);
				const FVector Carry(Weight*Release.X,FMath::Max(Forward,-Room),0.);
				Hold+=Carry;
				At+=Carry;
				BallAt+=Carry;
			}
			if (bStable && bSame)
			{
				// Preserve the projected toe in support space even when the
				// clip transitions from approach to its first planted frame.
				if (Anchor.Tread.Held) { Anchor.Tread.ToeOffset += Prior.Y-BallAt.Y; }
			}
			else if (Params.Ground && Params.Ground->bStable) { Anchor.Tread = {}; }
			const double Travel = FVector::Dist2D(Prior,BallAt);
			Anchors.LastToe[I] = Frame.TransformPosition(BallAt);
			Anchors.bHasToe[I] = true;
			const double Minimum = Bears[I]*Anchors.Clearance[I].Advance(Params.ContactDeltaSeconds,Travel,Params.GroundSpeedCm);
			const double Clearance = bFlat
				? SpaceGait::LevelClearance(Minimum,Params.GroundSpeedCm,FMath::Min(At.Z-7.85,BallAt.Z-2.44))
				: Minimum;
			const bool bBrake = !bTurning && Params.Transition.Stops() && Anchors.FirstPlant != INDEX_NONE;
			if (const auto* Ground = Params.Ground)
			{
				// Sample the new pose after planting in XY. Traces at last
				// frame's ankle can be a whole stair behind during a run.
				const double RawY = Foot.GetLocation().Y;
				const double Gap = FMath::Min(At.Z-7.85-Ground->Source.SourceHeight(RawY,false),
					BallAt.Z-2.44-Ground->Source.SourceHeight(RawY+FromAnkle.Y,true));
				const auto Place = SpaceGround::FPlacement::Resolve(Ground->Surface,{At.X,At.Y,At.Z},
					{BallAt.X,BallAt.Y,BallAt.Z},Gap,Clearance,bBrake ? &Anchors.Catch[I] : nullptr,
					bStable || (!bBalance && Anchor.Contact.bPlanted) ? &Anchor.Tread : nullptr,bStable,ContactDt,FMath::Abs(Ground->Source.Steps));
				Load[I] = Place.Load;
				const FVector Axis = (Offset ^ FVector::UpVector).GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
				SurfaceTilt[I] = FQuat(Axis,Place.Pitch);
				if (Ground->Surface.Valid && !Ground->Surface.Stairs())
				{
					const FVector Across = Ground->Surface.Bank(At.X)*FVector::ForwardVector
						+ Ground->Surface.Incline(At.Y)*FVector::RightVector;
					const double Roll = -Place.Load*FMath::Atan(Across.Dot(Axis));
					const FVector Along = (FVector::UpVector ^ Axis).GetSafeNormal();
					SurfaceTilt[I] = FQuat(Along,Roll) * SurfaceTilt[I];
				}
				Hold.Y += Place.Shift;
				Hold.Z += Place.Raise(At.Z,At.Z+SurfaceTilt[I].RotateVector(Offset).Z);
			}
			else if (bBrake)
			{
				Hold.Z += Anchors.Catch[I].Place(FMath::Min(At.Z-7.85,BallAt.Z-2.44),Clearance);
			}
			else if (bPosture)
			{
				Hold.Z += (1.-Params.Posture.Influence)*SpaceGait::SoleCorrection(At.Z,BallAt.Z,Clearance);
			}
			else { Hold.Z += SpaceGait::SoleCorrection(At.Z, BallAt.Z, Clearance); }
		};
		KeepSoleClear(0, ToeL, OrigFootXfL, HoldL);
		KeepSoleClear(1, ToeR, OrigFootXfR, HoldR);
		const bool bLoaded = Params.Standing.Loaded();
		const bool bHoldLeft = Params.Ground || bBalance || bLoaded || HoldL.SizeSquared() > .0225;
		const bool bHoldRight = Params.Ground || bBalance || bLoaded || HoldR.SizeSquared() > .0225;
		if (!bHoldLeft && !bHoldRight && bLeftFlat && bRightFlat && FMath::Abs(InOutSmoothedPelvisDropCm) < 0.25f)
		{
			InOutSmoothedPelvisDropCm = 0.0f;
			Anchors.Remember(Params.MeshInSupport, OrigFootXfL, OrigFootXfR);
			return;
		}

		const double RefFootZL = GetRefBoneCompZ(Pose, FootIdxL);
		const double RefFootZR = GetRefBoneCompZ(Pose, FootIdxR);

		const float SwingLiftLCm = FMath::Max(0.0f, static_cast<float>(OrigFootXfL.GetLocation().Z - RefFootZL));
		const float SwingLiftRCm = FMath::Max(0.0f, static_cast<float>(OrigFootXfR.GetLocation().Z - RefFootZR));

		// Gate smoothly to strictly 0.0 when a foot is mid-swing (> 12 cm above local ground) so swing feet never drag.
		const float StanceWeightL = 1.0f - FMath::Clamp((SwingLiftLCm - 4.0f) / 8.0f, 0.0f, 1.0f);
		const float StanceWeightR = 1.0f - FMath::Clamp((SwingLiftRCm - 4.0f) / 8.0f, 0.0f, 1.0f);

		// Flat-deck / ledge-drop sanity guard: clamp foot offsets to [-16, +16] cm and smoothly fade
		// any drop deeper than 16 cm below the capsule ground plane (ledge overhang / large deck hole)
		// back toward 0.0 cm instead of dragging the character's pelvis down into a bent-knee crouch.
		const auto SanitizeFootOffsetCm = [](const float RawOffsetCm) -> float
		{
			if (RawOffsetCm < -FootLedgeDropGuardCm)
			{
				const float OverDropAlpha = FMath::Clamp((-RawOffsetCm - FootLedgeDropGuardCm) / 2.0f, 0.0f, 1.0f);
				return FMath::Lerp(-FootLedgeDropGuardCm, 0.0f, OverDropAlpha);
			}
			return FMath::Clamp(RawOffsetCm, -FootLedgeDropGuardCm, FootLedgeDropGuardCm);
		};

		const float ClampedOffL = SanitizeFootOffsetCm(Params.LeftFootOffsetCm);
		const float ClampedOffR = SanitizeFootOffsetCm(Params.RightFootOffsetCm);
		const bool bSettling = bTransfer && Anchors.bRecovering && Params.Transition.Stops() && Params.Transition.Elapsed>=.176;
		const float WeightedOffL = Params.Ground ? 0.f : ClampedOffL * (bSettling ? 1.f : StanceWeightL);
		const float WeightedOffR = Params.Ground ? 0.f : ClampedOffR * (bSettling ? 1.f : StanceWeightR);

		if (const auto* Ground = Params.Ground)
		{
			// Move the centre of mass along the mean tread line. Filtering
			// the offset relative to a jumping capsule would reintroduce the
			// same jump. Smooth only the extra flex required by leg reach.
			const double Level = FMath::Clamp(Ground->Surface.Center + FMath::Max(0.,Ground->Source.Blend)*2.7,-22.,9.);
			const bool bStable = Ground->bStable && Ground->Surface.Stairs();
			struct FLegReach { double Span, Length, Vertical; };
			FLegReach Limits[2] = {};
			const auto Reach = [&](int32 I, FCompactPoseBoneIndex Thigh, FCompactPoseBoneIndex Calf,
				const FTransform& Foot, const FVector& Hold)
			{
				if (!Thigh.IsValid() || !Calf.IsValid() || (!bStable && Load[I]<=0.)) { return 0.; }
				const FVector Hip = GetBoneCompTransform(Pose,Thigh).GetLocation();
				const FVector Knee = GetBoneCompTransform(Pose,Calf).GetLocation();
				const FVector Ankle = Foot.GetLocation();
				const FVector Goal = Ankle+Hold;
				const double Leg = FVector::Dist(Knee,Hip)+FVector::Dist(Knee,Ankle);
				const double Span = FVector::Dist2D(Hip,Goal);
				Limits[I] = {Span,Leg,Hip.Z-Goal.Z};
				return SpaceGround::ReachLimit(Span,.989*Leg,Hip.Z,Goal.Z,Load[I],Level);
			};
			const double Sink = FMath::Min(Reach(0,ThighIdxL,CalfIdxL,OrigFootXfL,HoldL),
				Reach(1,ThighIdxR,CalfIdxR,OrigFootXfR,HoldR));
			Anchors.ReachSink = bStable ? SpaceGround::Flex(Anchors.ReachSink,Sink,SafeDt)
				: Sink < Anchors.ReachSink ? Sink : FMath::Lerp(Anchors.ReachSink,Sink,1.-FMath::Exp(-13.*SafeDt));
			InOutSmoothedPelvisDropCm = static_cast<float>(FMath::Clamp(Level+Anchors.ReachSink,-32.,9.));
			if (bStable)
			{
				for (int32 I=0; I<2; ++I)
				{
					const auto& Leg = Limits[I];
					if (Leg.Length<=0.) { continue; }
					const double Distance = Leg.Vertical+InOutSmoothedPelvisDropCm-(bBalance ? Anchors.Drop : 0.);
					(I==0 ? HoldL : HoldR).Z += SpaceGround::PreserveTread(Leg.Span,.991*Leg.Length,Distance);
				}
			}
		}
		else
		{
			Anchors.ReachSink = 0.;
			const float TargetPelvisDropCm = FMath::Clamp(FMath::Min(WeightedOffL, WeightedOffR), -MaxFootPelvisDropCm, 0.0f);
			InOutSmoothedPelvisDropCm = FMath::FInterpTo(InOutSmoothedPelvisDropCm, TargetPelvisDropCm, SafeDt, 14.0f);
		}

		// Compute mocap-preserving knee pole vectors BEFORE pelvis drop.
		const auto ComputeLegKneePole = [&Pose](
			const FCompactPoseBoneIndex InThigh,
			const FCompactPoseBoneIndex InCalf,
			const FCompactPoseBoneIndex InFoot,
			const FVector& DefaultPole) -> FVector
		{
			if (!InThigh.IsValid() || !InCalf.IsValid() || !InFoot.IsValid())
			{
				return DefaultPole;
			}
			const FVector RootPos = GetBoneCompTransform(Pose, InThigh).GetLocation();
			const FVector MidPos = GetBoneCompTransform(Pose, InCalf).GetLocation();
			const FVector EndPos = GetBoneCompTransform(Pose, InFoot).GetLocation();
			const FVector LegDir = (EndPos - RootPos).GetSafeNormal();
			FVector BendVec = (MidPos - RootPos) - LegDir * FVector::DotProduct(MidPos - RootPos, LegDir);
			if (BendVec.SizeSquared() > 4.0)
			{
				BendVec.Normalize();
				if (BendVec.Y >= -0.15)
				{
					return (BendVec * 0.75 + DefaultPole * 0.25).GetSafeNormal();
				}
			}
			return DefaultPole;
		};

		const FVector KneePoleL = ComputeLegKneePole(ThighIdxL, CalfIdxL, FootIdxL, FVector(0.10, 0.98, 0.14).GetSafeNormal());
		const FVector KneePoleR = ComputeLegKneePole(ThighIdxR, CalfIdxR, FootIdxR, FVector(-0.10, 0.98, 0.14).GetSafeNormal());

		if (bBalance || bLoaded || FMath::Abs(InOutSmoothedPelvisDropCm) > 0.05f)
		{
			FTransform Hips = GetBoneCompTransform(Pose, PelvisIdx);
			Hips.AddToTranslation(FVector(bBalance ? Anchors.Side : 0., 0.,
				static_cast<double>(InOutSmoothedPelvisDropCm) - (bBalance ? Anchors.Drop : 0.)));
			if (bLoaded)
			{
				// Both ankle targets above were measured before moving the
				// pelvis. Re-solve toward those same contacts after the shift.
				Hips.AddToTranslation(FVector(Params.Standing.Side,Params.Standing.Forward,-Params.Standing.Down));
			}
			const FCompactPoseBoneIndex HipParent = Pose.GetParentBoneIndex(PelvisIdx);
			Pose[PelvisIdx] = HipParent.IsValid() ? Hips.GetRelativeTransform(GetBoneCompTransform(Pose, HipParent)) : Hips;
		}

		const auto BuildClampedAnkleSlopeTilt = [](const FVector& InNormalComp, const float Weight) -> FQuat
		{
			if (Weight <= 1.0e-3f)
			{
				return FQuat::Identity;
			}
			const FVector SafeN = InNormalComp.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
			const double CosAngle = FMath::Clamp(SafeN.Z, -1.0, 1.0);
			if (CosAngle >= 0.9995)
			{
				return FQuat::Identity;
			}
			const FVector TiltAxis = FVector::CrossProduct(FVector::UpVector, SafeN).GetSafeNormal();
			if (TiltAxis.IsNearlyZero(1.0e-5))
			{
				return FQuat::Identity;
			}
			const double MaxAnkleTiltRad = FMath::DegreesToRadians(35.0);
			const double ClampedAngle = FMath::Min(FMath::Acos(CosAngle), MaxAnkleTiltRad) * static_cast<double>(Weight);
			return FQuat(TiltAxis, ClampedAngle).GetNormalized();
		};

		if (bHoldLeft || (StanceWeightL > 0.01f && (!bLeftFlat || FMath::Abs(InOutSmoothedPelvisDropCm) > 0.1f)))
		{
			const FVector TargetFootL = OrigFootXfL.GetLocation() + HoldL + FVector(0.0, 0.0, static_cast<double>(WeightedOffL));
			SolveTwoBoneLimbIK(Pose, BoneThighL, BoneCalfL, BoneFootL, TargetFootL, KneePoleL, bHoldLeft ? 1.f : StanceWeightL);
			const FQuat AnkleTiltL = Params.Ground ? SurfaceTilt[0] : BuildClampedAnkleSlopeTilt(SafeNormL, StanceWeightL);
			SetBoneCompRotation(Pose, FootIdxL, (AnkleTiltL * (bBalance ? Anchors.Tilt[0] : FQuat::Identity) * OrigFootXfL.GetRotation()).GetNormalized());
		}

		if (bHoldRight || (StanceWeightR > 0.01f && (!bRightFlat || FMath::Abs(InOutSmoothedPelvisDropCm) > 0.1f)))
		{
			const FVector TargetFootR = OrigFootXfR.GetLocation() + HoldR + FVector(0.0, 0.0, static_cast<double>(WeightedOffR));
			SolveTwoBoneLimbIK(Pose, BoneThighR, BoneCalfR, BoneFootR, TargetFootR, KneePoleR, bHoldRight ? 1.f : StanceWeightR);
			const FQuat AnkleTiltR = Params.Ground ? SurfaceTilt[1] : BuildClampedAnkleSlopeTilt(SafeNormR, StanceWeightR);
			SetBoneCompRotation(Pose, FootIdxR, (AnkleTiltR * (bBalance ? Anchors.Tilt[1] : FQuat::Identity) * OrigFootXfR.GetRotation()).GetNormalized());
		}
		Anchors.Remember(Params.MeshInSupport, GetBoneCompTransform(Pose, FootIdxL), GetBoneCompTransform(Pose, FootIdxR));
	}

	/** 5 ergonomic finger grip archetypes for procedural MetaHuman finger curl. */
	enum class EFingerGripArchetype : uint8
	{
		None = 0,
		RifleTriggerAndForegrip,
		PistolWeaver,
		CylinderCup,
		FlatDatapad,
		CratePalms,
	};

	struct FHandFingerCurlSpec
	{
		float ThumbDeg[3] = {0.f, 0.f, 0.f};
		float IndexDeg[3] = {0.f, 0.f, 0.f};
		float MiddleDeg[3] = {0.f, 0.f, 0.f};
		float RingDeg[3] = {0.f, 0.f, 0.f};
		float PinkyDeg[3] = {0.f, 0.f, 0.f};
	};

	EFingerGripArchetype ResolveFingerGripArchetype(
		const FSmartObjectPoseParams& Params,
		bool& OutWantRightHand,
		bool& OutWantLeftHand)
	{
		OutWantRightHand = false;
		OutWantLeftHand = false;

		const FName Prop = Params.HeldPropId;
		const float ForegripAllow = FMath::Clamp(1.0f - Params.UpperBodySuppressWeaponIKAlpha, 0.0f, 1.0f);

		static const FName IdWeaponRifle(TEXT("weapon_rifle"));
		static const FName IdWeaponPistol(TEXT("weapon_pistol"));
		static const FName IdCrate(TEXT("prop_cargo_crate"));
		static const FName IdCrateSmall(TEXT("prop_cargo_crate_small"));
		static const FName IdCoffeeCup(TEXT("prop_coffee_cup"));
		static const FName IdTeaCup(TEXT("prop_tea_cup"));
		static const FName IdSpiceTeaCup(TEXT("prop_spice_tea_cup"));
		static const FName IdTinMug(TEXT("prop_tin_mug"));
		static const FName IdCocktailGlass(TEXT("prop_cocktail_glass"));
		static const FName IdWrench(TEXT("prop_wrench"));
		static const FName IdWrenchTool(TEXT("prop_wrench_tool"));
		static const FName IdScanner(TEXT("prop_scanner"));
		static const FName IdDatapad(TEXT("prop_datapad"));
		static const FName IdClipboard(TEXT("prop_clipboard"));
		static const FName IdNoodleBowl(TEXT("prop_noodle_bowl"));
		static const FName IdServingCloth(TEXT("prop_serving_cloth"));

		if (Prop == IdCrate || Prop == IdCrateSmall || Params.Overlay == ESpaceLocomotionOverlay::CarryCargoCrateTwoHand)
		{
			OutWantRightHand = true;
			OutWantLeftHand = true;
			return EFingerGripArchetype::CratePalms;
		}

		if (Prop == IdWeaponRifle
			|| (Prop.IsNone() && Params.EffectiveStance == ESpaceStance::Rifle && Params.CombatEval.bCombatOrCarryActive && !Params.CombatEval.bIsHandToHandGuard))
		{
			OutWantRightHand = true;
			OutWantLeftHand = (ForegripAllow > 0.2f) && (Params.CombatEval.bUseTwoHandGrip || Params.LeftHandIKAlpha > 0.1f);
			return EFingerGripArchetype::RifleTriggerAndForegrip;
		}

		if (Prop == IdWeaponPistol
			|| (Prop.IsNone() && Params.EffectiveStance == ESpaceStance::Pistol && Params.CombatEval.bCombatOrCarryActive && !Params.CombatEval.bIsHandToHandGuard))
		{
			OutWantRightHand = true;
			OutWantLeftHand = (ForegripAllow > 0.2f) && (Params.CombatEval.bUseTwoHandGrip || Params.LeftHandIKAlpha > 0.1f);
			return EFingerGripArchetype::PistolWeaver;
		}

		if (Prop == IdCoffeeCup || Prop == IdTeaCup || Prop == IdSpiceTeaCup || Prop == IdTinMug
			|| Prop == IdCocktailGlass || Prop == IdWrench || Prop == IdWrenchTool || Prop == IdScanner
			|| Params.Overlay == ESpaceLocomotionOverlay::HoldDrinkGlass)
		{
			OutWantRightHand = true;
			return EFingerGripArchetype::CylinderCup;
		}

		if (Prop == IdDatapad || Prop == IdClipboard || Prop == IdNoodleBowl || Prop == IdServingCloth)
		{
			OutWantRightHand = true;
			return EFingerGripArchetype::FlatDatapad;
		}

		return EFingerGripArchetype::None;
	}

	void ApplyOneHandFingerCurl(
		FCompactPose& Pose,
		const bool bRightHand,
		const FHandFingerCurlSpec& Spec,
		const float GripAlpha)
	{
		if (GripAlpha <= 0.01f)
		{
			return;
		}

		static const FName RightBones[15] = {
			FName(TEXT("thumb_01_r")),  FName(TEXT("thumb_02_r")),  FName(TEXT("thumb_03_r")),
			FName(TEXT("index_01_r")),  FName(TEXT("index_02_r")),  FName(TEXT("index_03_r")),
			FName(TEXT("middle_01_r")), FName(TEXT("middle_02_r")), FName(TEXT("middle_03_r")),
			FName(TEXT("ring_01_r")),   FName(TEXT("ring_02_r")),   FName(TEXT("ring_03_r")),
			FName(TEXT("pinky_01_r")),  FName(TEXT("pinky_02_r")),  FName(TEXT("pinky_03_r")),
		};
		static const FName LeftBones[15] = {
			FName(TEXT("thumb_01_l")),  FName(TEXT("thumb_02_l")),  FName(TEXT("thumb_03_l")),
			FName(TEXT("index_01_l")),  FName(TEXT("index_02_l")),  FName(TEXT("index_03_l")),
			FName(TEXT("middle_01_l")), FName(TEXT("middle_02_l")), FName(TEXT("middle_03_l")),
			FName(TEXT("ring_01_l")),   FName(TEXT("ring_02_l")),   FName(TEXT("ring_03_l")),
			FName(TEXT("pinky_01_l")),  FName(TEXT("pinky_02_l")),  FName(TEXT("pinky_03_l")),
		};

		const FName* FingerNames = bRightHand ? RightBones : LeftBones;
		const FName HandBoneName = bRightHand ? FName(TEXT("hand_r")) : FName(TEXT("hand_l"));

		const FCompactPoseBoneIndex HandIdx = FindCompactBone(Pose, HandBoneName);
		if (!HandIdx.IsValid())
		{
			return;
		}

		FCompactPoseBoneIndex Indices[15];
		FQuat SavedLocals[15];
		for (int32 i = 0; i < 15; ++i)
		{
			Indices[i] = FindCompactBone(Pose, FingerNames[i]);
			if (Indices[i].IsValid())
			{
				SavedLocals[i] = Pose[Indices[i]].GetRotation();
				// Reset finger phalanges cleanly to RefPose before applying calibrated curl to prevent double-curling.
				Pose[Indices[i]].SetRotation(Pose.GetRefPose(Indices[i]).GetRotation());
			}
		}

		const FCompactPoseBoneIndex Index01Idx = Indices[3];
		const FCompactPoseBoneIndex Middle01Idx = Indices[6];
		const FCompactPoseBoneIndex Pinky01Idx = Indices[12];
		if (!Index01Idx.IsValid() || !Middle01Idx.IsValid() || !Pinky01Idx.IsValid())
		{
			for (int32 i = 0; i < 15; ++i)
			{
				if (Indices[i].IsValid())
				{
					Pose[Indices[i]].SetRotation(SavedLocals[i]);
				}
			}
			return;
		}

		const FVector HandPos = GetBoneCompTransform(Pose, HandIdx).GetLocation();
		const FVector IndexPos = GetBoneCompTransform(Pose, Index01Idx).GetLocation();
		const FVector MiddlePos = GetBoneCompTransform(Pose, Middle01Idx).GetLocation();
		const FVector PinkyPos = GetBoneCompTransform(Pose, Pinky01Idx).GetLocation();

		const FVector HandFwd = (MiddlePos - HandPos).GetSafeNormal();
		const FVector AcrossKnuckles = (PinkyPos - IndexPos).GetSafeNormal();
		if (HandFwd.IsNearlyZero(1.0e-4) || AcrossKnuckles.IsNearlyZero(1.0e-4))
		{
			for (int32 i = 0; i < 15; ++i)
			{
				if (Indices[i].IsValid())
				{
					Pose[Indices[i]].SetRotation(SavedLocals[i]);
				}
			}
			return;
		}

		// Geometrically invariant palm-inward hinge axes:
		// Right hand: Cross(Pinky - Index, HandFwd) points into palm hollow.
		// Left hand:  Cross(Index - Pinky, HandFwd) points into palm hollow.
		const FVector FingerCurlAxis = bRightHand ? AcrossKnuckles : -AcrossKnuckles;
		const FVector ThumbOpposeAxis = bRightHand ? HandFwd : -HandFwd;
		const FVector ThumbFlexAxis = (FingerCurlAxis * 0.70 + ThumbOpposeAxis * 0.71).GetSafeNormal();

		const float AllAnglesDeg[15] = {
			Spec.ThumbDeg[0],  Spec.ThumbDeg[1],  Spec.ThumbDeg[2],
			Spec.IndexDeg[0],  Spec.IndexDeg[1],  Spec.IndexDeg[2],
			Spec.MiddleDeg[0], Spec.MiddleDeg[1], Spec.MiddleDeg[2],
			Spec.RingDeg[0],   Spec.RingDeg[1],   Spec.RingDeg[2],
			Spec.PinkyDeg[0],  Spec.PinkyDeg[1],  Spec.PinkyDeg[2],
		};

		// Apply parent-to-child (01 -> 02 -> 03) per finger around anatomical palm-inward hinge.
		for (int32 i = 0; i < 15; ++i)
		{
			if (!Indices[i].IsValid() || FMath::Abs(AllAnglesDeg[i]) < 0.1f)
			{
				continue;
			}
			const FVector& HingeAxis = (i == 0) ? ThumbOpposeAxis : ((i < 3) ? ThumbFlexAxis : FingerCurlAxis);
			const FQuat DeltaQ(HingeAxis, FMath::DegreesToRadians(static_cast<double>(AllAnglesDeg[i])));
			const FQuat CurCompRot = GetBoneCompTransform(Pose, Indices[i]).GetRotation();
			SetBoneCompRotation(Pose, Indices[i], (DeltaQ * CurCompRot).GetNormalized());
		}

		if (GripAlpha < 0.999f)
		{
			for (int32 i = 0; i < 15; ++i)
			{
				if (Indices[i].IsValid())
				{
					Pose[Indices[i]].SetRotation(FQuat::Slerp(SavedLocals[i], Pose[Indices[i]].GetRotation(), GripAlpha).GetNormalized());
				}
			}
		}
	}
	#include "SpaceBenchWorkHands.inl"
	#include "SpaceGroundPose.inl"
	#include "SpaceDailyPose.inl"
	#include "SpaceCarryPose.inl"
	#include "SpaceCoverPose.inl"


	#include "SpaceReceiverPose.inl"
	#include "SpacePanelPose.inl"
	#include "SpaceTabletPose.inl"
	#include "SpaceSeaLegsPose.inl"
	#include "SpaceStancePose.inl"
	#include "SpaceShoulderPose.inl"

	void RelaxWalkingHands(FCompactPose& Pose, const FSmartObjectPoseParams& Params)
	{
		if (SpaceShoulders::NaturalSwing()) { return; }
		if (Params.FreeHandWeight<=0.f || Params.bInAir || Params.bInSmartObject || Params.bIsSpeaking
			|| Params.GreetingSecondsLeft>0.f || Params.CarryKind!=EServiceCarry::None || !Params.HeldPropId.IsNone()
			|| Params.HandIKAlpha>.001f || Params.LeftHandIKAlpha>.001f || Params.ScannerGrip>.001f
			|| Params.bTraversalActive || Params.bShipErgonomicActive || Params.CombatEval.bCombatOrCarryActive
			|| Params.EffectiveStance!=ESpaceStance::Unarmed || Params.bHasMeleeMocapBase
			|| (Params.Overlay!=ESpaceLocomotionOverlay::RelaxedWalk && Params.Overlay!=ESpaceLocomotionOverlay::BriskWalk
				&& Params.Overlay!=ESpaceLocomotionOverlay::Jog)) { return; }
		const double Motion = SpacePlayerStride::Ease(12.,78.,Params.GroundSpeedCm);
		const double Weight = Params.FreeHandWeight*FMath::Max(Motion,Params.Transition.Stops() ? Params.Transition.Weight : 0.);
		if (Weight<=.001) { return; }

		// MetaHuman mirrors the bone translations. Both hands flex
		// about negative local Z. Work in local space so the wrist,
		// thumb, splay and the original wrist acceleration survive.
		static const FName Digits[][3] = {
			{TEXT("index_01_l"),TEXT("index_02_l"),TEXT("index_03_l")},
			{TEXT("middle_01_l"),TEXT("middle_02_l"),TEXT("middle_03_l")},
			{TEXT("ring_01_l"),TEXT("ring_02_l"),TEXT("ring_03_l")},
			{TEXT("pinky_01_l"),TEXT("pinky_02_l"),TEXT("pinky_03_l")},
			{TEXT("index_01_r"),TEXT("index_02_r"),TEXT("index_03_r")},
			{TEXT("middle_01_r"),TEXT("middle_02_r"),TEXT("middle_03_r")},
			{TEXT("ring_01_r"),TEXT("ring_02_r"),TEXT("ring_03_r")},
			{TEXT("pinky_01_r"),TEXT("pinky_02_r"),TEXT("pinky_03_r")}
		};
		const auto Flex = [&Pose](FCompactPoseBoneIndex Bone)
		{
			const FVector Along = Pose[Bone].GetRotation().GetAxisX();
			return -FMath::RadiansToDegrees(FMath::Atan2(Along.Y,Along.X));
		};
		const auto Bend = [&Pose,Weight](FCompactPoseBoneIndex Bone,double Degrees)
		{
			if (Degrees<.01) { return; }
			const FQuat Delta(FVector::UpVector,-FMath::DegreesToRadians(Degrees*Weight));
			Pose[Bone].SetRotation((Delta*Pose[Bone].GetRotation()).GetNormalized());
		};
		for (int32 I=0; I<8; ++I)
		{
			const auto Tip = FindCompactBone(Pose,Digits[I][2]);
			if (!Tip.IsValid()) { continue; }
			const auto Middle = FindCompactBone(Pose,Digits[I][1]);
			const auto Knuckle = FindCompactBone(Pose,Digits[I][0]);
			if (!Middle.IsValid() || !Knuckle.IsValid()) { continue; }
			const auto Adjust = SpacePlayerStride::FFreeFinger::Correction(I%4,Flex(Knuckle),Flex(Middle),Flex(Tip));
			Bend(Middle,Adjust.Middle);
			Bend(Tip,Adjust.Tip);
		}
	}

	bool BuildShipErgonomicFingerCurlSpec(
		const ESpaceErgonomicFingerGripPreset Preset,
		FHandFingerCurlSpec& OutSpec)
	{
		switch (Preset)
		{
		case ESpaceErgonomicFingerGripPreset::HotasTriggerGrip:
			OutSpec = FHandFingerCurlSpec{
				{24.f, 18.f, 12.f},
				{20.f, 30.f, 18.f},
				{50.f, 56.f, 34.f},
				{54.f, 58.f, 36.f},
				{56.f, 58.f, 36.f},
			};
			return true;

		case ESpaceErgonomicFingerGripPreset::ThrottlePalmGrip:
			OutSpec = FHandFingerCurlSpec{
				{18.f, 14.f, 10.f},
				{34.f, 38.f, 22.f},
				{38.f, 42.f, 24.f},
				{40.f, 44.f, 26.f},
				{42.f, 44.f, 26.f},
			};
			return true;

		case ESpaceErgonomicFingerGripPreset::MfdIndexPoint:
			// Extended index finger pressing diegetic touchscreen MFD while remaining fingers curl naturally.
			OutSpec = FHandFingerCurlSpec{
				{22.f, 16.f, 10.f},
				{ 4.f,  6.f,  4.f},
				{48.f, 56.f, 36.f},
				{52.f, 58.f, 38.f},
				{54.f, 60.f, 38.f},
			};
			return true;

		case ESpaceErgonomicFingerGripPreset::LadderRungGrip:
			OutSpec = FHandFingerCurlSpec{
				{26.f, 20.f, 14.f},
				{56.f, 62.f, 38.f},
				{58.f, 64.f, 40.f},
				{60.f, 64.f, 40.f},
				{60.f, 64.f, 40.f},
			};
			return true;

		case ESpaceErgonomicFingerGripPreset::ConsoleTypeHover:
			OutSpec = FHandFingerCurlSpec{
				{12.f,  8.f,  6.f},
				{16.f, 22.f, 14.f},
				{18.f, 24.f, 16.f},
				{20.f, 26.f, 16.f},
				{22.f, 26.f, 16.f},
			};
			return true;

		case ESpaceErgonomicFingerGripPreset::RelaxedSleep:
		case ESpaceErgonomicFingerGripPreset::EvaZeroGFloat:
			OutSpec = FHandFingerCurlSpec{
				{10.f,  8.f,  6.f},
				{14.f, 16.f, 10.f},
				{16.f, 18.f, 12.f},
				{18.f, 20.f, 12.f},
				{20.f, 22.f, 14.f},
			};
			return true;

		case ESpaceErgonomicFingerGripPreset::Neutral:
		default:
			return false;
		}
	}

	/**
	 * Applies GASP obstacle traversal hand-plant IK onto FrontLedgePoint (BodyComp space)
	 * during VaultCover, HurdleLow, and two-hand MantleMedium ledge contact windows.
	 */
	void ApplyTraversalHandPlantIK(
		FCompactPose& Pose,
		const ESpaceTraversalAction Action,
		const FVector& PrimaryPlantCompCm,
		const FVector& LeftPlantCompCm,
		const FVector& RightPlantCompCm,
		const float HandPlantAlpha)
	{
		const float Alpha = FMath::Clamp(HandPlantAlpha, 0.0f, 1.0f);
		if (Alpha <= 0.01f || Action == ESpaceTraversalAction::None || Action == ESpaceTraversalAction::StepUpLow)
		{
			return;
		}

		static const FName BoneUpperL(TEXT("upperarm_l"));
		static const FName BoneLowerL(TEXT("lowerarm_l"));
		static const FName BoneHandL(TEXT("hand_l"));
		static const FName BoneUpperR(TEXT("upperarm_r"));
		static const FName BoneLowerR(TEXT("lowerarm_r"));
		static const FName BoneHandR(TEXT("hand_r"));

		const FVector ElbowPoleL(0.48, -0.36, -0.80);
		const FVector ElbowPoleR(-0.48, -0.36, -0.80);

		const auto SolvePlantHand = [&](
			const FName UpperBone,
			const FName LowerBone,
			const FName HandBone,
			const FVector& TargetCompCm,
			const FVector& PoleDir,
			const float Weight)
		{
			if (Weight <= 0.01f || TargetCompCm.ContainsNaN())
			{
				return;
			}
			const FCompactPoseBoneIndex UpperIdx = FindCompactBone(Pose, UpperBone);
			if (!UpperIdx.IsValid())
			{
				return;
			}
			const FVector ShoulderPos = GetBoneCompTransform(Pose, UpperIdx).GetLocation();
			const double DistCm = FVector::Dist(ShoulderPos, TargetCompCm);
			if (DistCm >= 10.0 && DistCm <= 115.0)
			{
				SolveTwoBoneLimbIK(Pose, UpperBone, LowerBone, HandBone, TargetCompCm, PoleDir, Weight);
			}
		};

		if (Action == ESpaceTraversalAction::MantleMedium)
		{
			SolvePlantHand(BoneUpperL, BoneLowerL, BoneHandL, LeftPlantCompCm, ElbowPoleL, Alpha);
			SolvePlantHand(BoneUpperR, BoneLowerR, BoneHandR, RightPlantCompCm, ElbowPoleR, Alpha);
		}
		else if (Action == ESpaceTraversalAction::VaultCover)
		{
			SolvePlantHand(BoneUpperL, BoneLowerL, BoneHandL, LeftPlantCompCm, ElbowPoleL, Alpha);
			SolvePlantHand(BoneUpperR, BoneLowerR, BoneHandR, RightPlantCompCm, ElbowPoleR, Alpha * 0.55f);
		}
		else if (Action == ESpaceTraversalAction::HurdleLow)
		{
			SolvePlantHand(BoneUpperL, BoneLowerL, BoneHandL, PrimaryPlantCompCm, ElbowPoleL, Alpha);
		}
	}

	/**
	 * Applies calibrated Ship Ergonomic IK & posture targets (HOTAS flight stick/throttle,
	 * cockpit MFD0/MFD1 & overhead reach, rudder pedals, turret grips, engineering console,
	 * bunk sleep, boarding ladder, and zero-G EVA) directly onto the MetaHuman skeleton.
	 */
	void ApplyShipErgonomicPoseLayer(
		FCompactPose& Pose,
		const FShipErgonomicProxyParams& ShipParams)
	{
		if (!ShipParams.bActive || !ShipParams.bHasValidCompTargets)
		{
			return;
		}

		static const FName BoneSpine01(TEXT("spine_01"));
		static const FName BoneSpine02(TEXT("spine_02"));
		static const FName BoneSpine03(TEXT("spine_03"));
		static const FName BoneNeck01(TEXT("neck_01"));
		static const FName BoneHead(TEXT("head"));
		static const FName BoneUpperL(TEXT("upperarm_l"));
		static const FName BoneLowerL(TEXT("lowerarm_l"));
		static const FName BoneHandL(TEXT("hand_l"));
		static const FName BoneUpperR(TEXT("upperarm_r"));
		static const FName BoneLowerR(TEXT("lowerarm_r"));
		static const FName BoneHandR(TEXT("hand_r"));
		static const FName BoneThighL(TEXT("thigh_l"));
		static const FName BoneCalfL(TEXT("calf_l"));
		static const FName BoneFootL(TEXT("foot_l"));
		static const FName BoneThighR(TEXT("thigh_r"));
		static const FName BoneCalfR(TEXT("calf_r"));
		static const FName BoneFootR(TEXT("foot_r"));

		if (ShipParams.bTransfer && ShipParams.TransferStance>.001f)
		{
			// Sink just enough to keep the loaded heel down on the
			// approach. Do this before the arm and leg solves so the
			// support hand stays on the chair. No change once seated.
			const auto Step=[&Pose](FName Upper,FName Lower,FName Sole,const FVector& Target,float Weight)
			{
				if (Weight<=.01f || Target.ContainsNaN()) { return 0.; }
				const auto Hip=FindCompactBone(Pose,Upper);
				const auto Knee=FindCompactBone(Pose,Lower);
				const auto Heel=FindCompactBone(Pose,Sole);
				if (!Hip.IsValid() || !Knee.IsValid() || !Heel.IsValid()) { return 0.; }
				const FVector A=GetBoneCompTransform(Pose,Hip).GetLocation();
				const FVector B=GetBoneCompTransform(Pose,Knee).GetLocation();
				const FVector C=GetBoneCompTransform(Pose,Heel).GetLocation();
				const FVector D=A-Target;
				return Weight*wyvern::transfer::SinkCm(D.Z,D.SizeSquared2D(),FVector::Dist(A,B)+FVector::Dist(B,C));
			};
			const double Down=FMath::Max(
				Step(BoneThighL,BoneCalfL,BoneFootL,ShipParams.LeftFootCompCm,ShipParams.LeftFootWeight),
				Step(BoneThighR,BoneCalfR,BoneFootR,ShipParams.RightFootCompCm,ShipParams.RightFootWeight));
			static const FName Centre(TEXT("pelvis"));
			const auto Base=FindCompactBone(Pose,Centre);
			if (Base.IsValid() && Down>.001)
			{
				const auto Parent=Pose.GetParentBoneIndex(Base);
				const FVector Drop(0.,0.,-Down*ShipParams.TransferStance);
				Pose[Base].AddToTranslation(Parent.IsValid() ? GetBoneCompTransform(Pose,Parent).InverseTransformVector(Drop) : Drop);
			}
		}

		if (ShipParams.bTransfer)
		{
			// Adapt the bench take to the pilot's reclining bucket.
			// Measure before solving arms, preserving the hip, boots
			// and the two world-space hand contacts on the moving seat.
			static const FName Hips(TEXT("pelvis"));
			const auto Centre=FindCompactBone(Pose,Hips);
			const auto Left=FindCompactBone(Pose,BoneUpperL);
			const auto Right=FindCompactBone(Pose,BoneUpperR);
			if (Centre.IsValid() && Left.IsValid() && Right.IsValid())
			{
				const FVector Span=(GetBoneCompTransform(Pose,Left).GetLocation()
					+GetBoneCompTransform(Pose,Right).GetLocation())*.5-GetBoneCompTransform(Pose,Centre).GetLocation();
				const double Tilt=wyvern::transfer::SpineCorrection(Span.Y,Span.Z,ShipParams.TransferSeated);
				ApplyCompSpaceDeltaRotation(Pose,BoneSpine01,FQuat(FVector::ForwardVector,Tilt*.62));
				ApplyCompSpaceDeltaRotation(Pose,BoneSpine02,FQuat(FVector::ForwardVector,Tilt*.27));
				ApplyCompSpaceDeltaRotation(Pose,BoneSpine03,FQuat(FVector::ForwardVector,Tilt*.11));
				ApplyCompSpaceDeltaRotation(Pose,BoneNeck01,FQuat(FVector::ForwardVector,FMath::Clamp(-.64*Tilt,-.39,.29)));
			}
		}

		// 1. Living additive upper-spine breathing pitch (degrees).
		if (FMath::Abs(ShipParams.SpineBreathPitchDeg) > 1.0e-3f)
		{
			const double BreathRad = FMath::DegreesToRadians(FMath::Clamp(static_cast<double>(ShipParams.SpineBreathPitchDeg), -8.0, 8.0));
			const FQuat BreathQ = FQuat::FindBetweenNormals(
				FVector::UpVector,
				FVector(0.0, FMath::Sin(BreathRad), FMath::Cos(BreathRad)));
			ApplyCompSpaceDeltaRotation(Pose, BoneSpine01, FQuat::Slerp(FQuat::Identity, BreathQ, 0.30));
			ApplyCompSpaceDeltaRotation(Pose, BoneSpine02, FQuat::Slerp(FQuat::Identity, BreathQ, 0.40));
			ApplyCompSpaceDeltaRotation(Pose, BoneSpine03, FQuat::Slerp(FQuat::Identity, BreathQ, 0.30));
		}

		// 2. High-G flight bank torso counter-lean roll (around BodyComp +Y forward axis).
		if (FMath::Abs(ShipParams.SpineCounterLeanRollDeg) > 0.05f)
		{
			const double CounterRollRad = FMath::DegreesToRadians(FMath::Clamp(static_cast<double>(ShipParams.SpineCounterLeanRollDeg), -18.0, 18.0));
			const FQuat CounterRollQ(FVector(0.0, 1.0, 0.0), CounterRollRad);
			ApplyCompSpaceDeltaRotation(Pose, BoneSpine01, FQuat::Slerp(FQuat::Identity, CounterRollQ, 0.35));
			ApplyCompSpaceDeltaRotation(Pose, BoneSpine02, FQuat::Slerp(FQuat::Identity, CounterRollQ, 0.40));
			ApplyCompSpaceDeltaRotation(Pose, BoneSpine03, FQuat::Slerp(FQuat::Identity, CounterRollQ, 0.25));
		}

		const auto ReaderPole = [&ShipParams](double Side, double Reach)
		{
			if (ShipParams.bTransfer)
			{
				// When leaning on the release, bring the elbow around
				// the outside of the pad. The column and throttle need
				// a different bend plane once the hands swing forward.
				const double Brace=ShipParams.Armrest[Side>0. ? 0 : 1];
				return FMath::Lerp(FVector(Side*.32,-.38,-.97),FVector(Side*.86,.42,-.67),Brace);
			}
			if (!ShipParams.bPassenger) { return FVector(Side*.48,-.36,-.8); }
			const auto Arm = SpaceDayTrip::ReaderArm(1., Reach);
			return FVector(Side*Arm.PoleSide,Arm.PoleForward,-.8);
		};
		const FVector ElbowPoleL = ReaderPole(1.,ShipParams.LeftReach);
		const FVector ElbowPoleR = ReaderPole(-1.,ShipParams.RightReach);
		const FVector KneePoleL(0.10, 0.98, 0.14);
		const FVector KneePoleR(-0.10, 0.98, 0.14);

		// 3. Hand IK effectors (HOTAS stick/throttle, MFD0/MFD1, overhead breakers, turret grips, ladder rungs, EVA).
		if (ShipParams.RightHandWeight > 0.01f && !ShipParams.RightHandCompCm.ContainsNaN())
		{
			const FCompactPoseBoneIndex UpperRIdx = FindCompactBone(Pose, BoneUpperR);
			const double ReachR = UpperRIdx.IsValid()
				? FVector::Dist(GetBoneCompTransform(Pose, UpperRIdx).GetLocation(), ShipParams.RightHandCompCm)
				: 50.0;
			if (ReachR >= 8.0 && ReachR <= 130.0)
			{
				SolveTwoBoneLimbIK(Pose, BoneUpperR, BoneLowerR, BoneHandR, ShipParams.RightHandCompCm, ElbowPoleR, ShipParams.RightHandWeight);
			}
		}

		if (ShipParams.LeftHandWeight > 0.01f && !ShipParams.LeftHandCompCm.ContainsNaN())
		{
			const FCompactPoseBoneIndex UpperLIdx = FindCompactBone(Pose, BoneUpperL);
			const double ReachL = UpperLIdx.IsValid()
				? FVector::Dist(GetBoneCompTransform(Pose, UpperLIdx).GetLocation(), ShipParams.LeftHandCompCm)
				: 50.0;
			if (ReachL >= 8.0 && ReachL <= 130.0)
			{
				SolveTwoBoneLimbIK(Pose, BoneUpperL, BoneLowerL, BoneHandL, ShipParams.LeftHandCompCm, ElbowPoleL, ShipParams.LeftHandWeight);
			}
		}

		// 4. Foot IK effectors (rudder pedals, footrests, ladder rungs, bunk heels, EVA neutral bend).
		if (ShipParams.LeftFootWeight > 0.01f && !ShipParams.LeftFootCompCm.ContainsNaN())
		{
			const FCompactPoseBoneIndex ThighLIdx = FindCompactBone(Pose, BoneThighL);
			const double LegDistL = ThighLIdx.IsValid()
				? FVector::Dist(GetBoneCompTransform(Pose, ThighLIdx).GetLocation(), ShipParams.LeftFootCompCm)
				: 75.0;
			if (LegDistL >= 15.0 && LegDistL <= 135.0)
			{
				SolveTwoBoneLimbIK(Pose, BoneThighL, BoneCalfL, BoneFootL, ShipParams.LeftFootCompCm, KneePoleL, ShipParams.LeftFootWeight);
			}
		}

		if (ShipParams.RightFootWeight > 0.01f && !ShipParams.RightFootCompCm.ContainsNaN())
		{
			const FCompactPoseBoneIndex ThighRIdx = FindCompactBone(Pose, BoneThighR);
			const double LegDistR = ThighRIdx.IsValid()
				? FVector::Dist(GetBoneCompTransform(Pose, ThighRIdx).GetLocation(), ShipParams.RightFootCompCm)
				: 75.0;
			if (LegDistR >= 15.0 && LegDistR <= 135.0)
			{
				SolveTwoBoneLimbIK(Pose, BoneThighR, BoneCalfR, BoneFootR, ShipParams.RightFootCompCm, KneePoleR, ShipParams.RightFootWeight);
			}
		}

		if (ShipParams.bTransfer)
		{
			// The moving rudder plate supplies a full sole frame. In mesh
			// component space the reference shoe points along +Y, while
			// the board points along +X. Preserve the rig's ankle roll.
			const auto FitShoe=[&Pose](FName FootName,FName ToeName,const FQuat& Frame,float Weight)
			{
				if (Weight<=.01f || Frame.ContainsNaN()) { return; }
				const auto Ankle=FindCompactBone(Pose,FootName);
				if (!Ankle.IsValid()) { return; }
				const FQuat Goal=(Frame*FQuat(FVector::UpVector,-UE_HALF_PI)*SeatFootReference(Pose,Ankle)).GetNormalized();
				const FQuat Current=GetBoneCompTransform(Pose,Ankle).GetRotation();
				SetBoneCompRotation(Pose,Ankle,FQuat::Slerp(Current,Goal,Weight).GetNormalized());
				const auto Toe=FindCompactBone(Pose,ToeName);
				if (Toe.IsValid())
				{
					Pose[Toe].SetRotation(FQuat::Slerp(Pose[Toe].GetRotation(),Pose.GetRefPose(Toe).GetRotation(),Weight));
				}
			};
			FitShoe(BoneFootL,TEXT("ball_l"),ShipParams.LeftFootRotComp,ShipParams.LeftFootWeight);
			FitShoe(BoneFootR,TEXT("ball_r"),ShipParams.RightFootRotComp,ShipParams.RightFootWeight);
		}

		// 5. Crisp focused pilot head posture: for the player pilot, neutralize any residual casual bench-idle
		//    neck/head yaw or roll so the pilot faces cleanly forward (and tracks ONLY explicit cockpit freelook);
		//    for AI crew, apply subtle G-force / turning head tilt offset.
		if (ShipParams.bSuppressHeadTilt)
		{
			const FBoneContainer& Bones = Pose.GetBoneContainer();
			const FReferenceSkeleton& RefSkel = Bones.GetReferenceSkeleton();
			const TArray<FTransform>& RefPose = RefSkel.GetRefBonePose();
			static const FName Neck02Bone(TEXT("neck_02"));
			const FName NeutralHeadBones[3] = {BoneNeck01, Neck02Bone, BoneHead};
			for (const FName& BoneName : NeutralHeadBones)
			{
				const FCompactPoseBoneIndex CIdx = FindCompactBone(Pose, BoneName);
				if (CIdx.IsValid())
				{
					const int32 MeshIdx = Bones.MakeMeshPoseIndex(CIdx).GetInt();
					if (RefPose.IsValidIndex(MeshIdx))
					{
						Pose[CIdx].SetRotation(RefPose[MeshIdx].GetRotation());
					}
				}
			}
		}
		else if (!ShipParams.HeadTiltOffset.IsNearlyZero(0.05f))
		{
			const double TiltPitchRad = FMath::DegreesToRadians(FMath::Clamp(static_cast<double>(ShipParams.HeadTiltOffset.Pitch), -15.0, 15.0));
			const double TiltYawRad = FMath::DegreesToRadians(FMath::Clamp(static_cast<double>(ShipParams.HeadTiltOffset.Yaw), -15.0, 15.0));
			const double TiltRollRad = FMath::DegreesToRadians(FMath::Clamp(static_cast<double>(ShipParams.HeadTiltOffset.Roll), -15.0, 15.0));
			const FQuat HeadTiltQ = (FQuat(FVector::UpVector, TiltYawRad)
				* FQuat(FVector::ForwardVector, TiltPitchRad)
				* FQuat(FVector(0.0, 1.0, 0.0), TiltRollRad)).GetNormalized();
			ApplyCompSpaceDeltaRotation(Pose, BoneNeck01, FQuat::Slerp(FQuat::Identity, HeadTiltQ, 0.40));
			ApplyCompSpaceDeltaRotation(Pose, BoneHead, FQuat::Slerp(FQuat::Identity, HeadTiltQ, 0.60));
		}

		// The moving controls supply a wrist transform. Build the matching
		// anatomical axes from this skeleton so the palm wraps the grip
		// without relying on a fixed hand bone roll or a particular rig.
		if (ShipParams.bPalmFrames)
		{
			const auto FitPalm = [&Pose,&ShipParams](const bool bRight, const FName WristName, const FQuat& Goal,
				const float Weight, const float Reach)
			{
				const FCompactPoseBoneIndex Wrist = FindCompactBone(Pose, WristName);
				const FCompactPoseBoneIndex Index = FindCompactBone(Pose, bRight ? TEXT("index_01_r") : TEXT("index_01_l"));
				const FCompactPoseBoneIndex Middle = FindCompactBone(Pose, bRight ? TEXT("middle_01_r") : TEXT("middle_01_l"));
				const FCompactPoseBoneIndex Pinky = FindCompactBone(Pose, bRight ? TEXT("pinky_01_r") : TEXT("pinky_01_l"));
				if (!Wrist.IsValid() || !Index.IsValid() || !Middle.IsValid() || !Pinky.IsValid() || Weight <= .01f)
				{
					return;
				}
				if (ShipParams.bTransfer)
				{
					// Clear any residual knuckle spread from the civilian
					// animation before measuring the padded glove.
					const auto Ring=FindCompactBone(Pose,bRight ? TEXT("ring_01_r") : TEXT("ring_01_l"));
					for (const auto Finger : {Index,Middle,Ring,Pinky})
					{
						if (!Finger.IsValid()) { continue; }
						const auto Base=Pose.GetParentBoneIndex(Finger);
						if (Base.IsValid() && Pose.GetParentBoneIndex(Base)==Wrist)
						{
							Pose[Base].SetRotation(FQuat::Slerp(Pose[Base].GetRotation(),Pose.GetRefPose(Base).GetRotation(),Weight));
						}
					}
				}
				const FTransform Root = GetBoneCompTransform(Pose, Wrist);
				const FVector Along = GetBoneCompTransform(Pose, Middle).GetLocation() - Root.GetLocation();
				const FVector Across = (GetBoneCompTransform(Pose, Pinky).GetLocation()
					- GetBoneCompTransform(Pose, Index).GetLocation()) * (bRight ? 1. : -1.);
				if (!FVector::CrossProduct(Along, Across).IsNearlyZero())
				{
					const FQuat Current = FRotationMatrix::MakeFromXY(Along, Across).ToQuat();
					const FQuat Fitted = (Goal * Current.Inverse() * Root.GetRotation()).GetNormalized();
					SetBoneCompRotation(Pose, Wrist, FQuat::Slerp(Root.GetRotation(), Fitted, Weight));
				}
				FHandFingerCurlSpec Grasp, Touch;
				BuildShipErgonomicFingerCurlSpec(bRight ? ESpaceErgonomicFingerGripPreset::HotasTriggerGrip
					: ESpaceErgonomicFingerGripPreset::ThrottlePalmGrip, Grasp);
				BuildShipErgonomicFingerCurlSpec(ESpaceErgonomicFingerGripPreset::MfdIndexPoint, Touch);
				// The moulded grips use different widths and taper at
				// each knuckle. The fitted thumb rides the cap even as
				// the column banks or the quadrant crosses a detent.
				const auto& Fit = wyvern::helm::Grip(bRight);
				const float Travel = static_cast<float>(bRight ? ShipParams.ThumbPress.Y : ShipParams.ThumbPress.X);
				const auto Stroke=wyvern::transfer::Panel(bRight,Reach);
				const float Point=ShipParams.bTransfer ? static_cast<float>(Stroke.Point) : Reach;
				for (int32 Joint = 0; Joint < 3; ++Joint)
				{
					if (Travel >= 0.f)
					{
						Grasp.ThumbDeg[Joint] = wyvern::helm::ThumbCurl(Fit, Joint, Travel);
						Grasp.IndexDeg[Joint] = Fit.Curl[1][Joint];
						Grasp.MiddleDeg[Joint] = Fit.Curl[2][Joint];
						Grasp.RingDeg[Joint] = Fit.Curl[3][Joint];
						Grasp.PinkyDeg[Joint] = Fit.Curl[4][Joint];
					}
					if (ShipParams.bTransfer)
					{
						const float Hold=ShipParams.GripAmount[bRight ? 1 : 0]*(1.f-static_cast<float>(Stroke.Open));
						float* Angles[]={Grasp.ThumbDeg,Grasp.IndexDeg,Grasp.MiddleDeg,Grasp.RingDeg,Grasp.PinkyDeg};
						for (int32 Digit=0; Digit<5; ++Digit)
						{
							float& Angle=Angles[Digit][Joint];
							if (Joint==0) { Angle+=wyvern::transfer::GloveAllowance(bRight,Digit); }
							Angle=FMath::Lerp(wyvern::transfer::CushionCurl[Digit][Joint],Angle,Hold);
						}
					}
					Grasp.ThumbDeg[Joint] = FMath::Lerp(Grasp.ThumbDeg[Joint], Touch.ThumbDeg[Joint], Point);
					Grasp.IndexDeg[Joint] = FMath::Lerp(Grasp.IndexDeg[Joint], Touch.IndexDeg[Joint], Point);
					Grasp.MiddleDeg[Joint] = FMath::Lerp(Grasp.MiddleDeg[Joint], Touch.MiddleDeg[Joint], Point);
					Grasp.RingDeg[Joint] = FMath::Lerp(Grasp.RingDeg[Joint], Touch.RingDeg[Joint], Point);
					Grasp.PinkyDeg[Joint] = FMath::Lerp(Grasp.PinkyDeg[Joint], Touch.PinkyDeg[Joint], Point);
				}
				ApplyOneHandFingerCurl(Pose, bRight, Grasp, ShipParams.bTransfer ? Weight : Weight * ShipParams.GripAmount[bRight ? 1 : 0]);
				// The reference fingers already curl. Extend along the actual
				// knuckle chain, preserving each bone's length and axial twist.
				const double Extend = FMath::SmoothStep(.32f, .94f, Reach) * Weight;
				if (Extend <= .001) { return; }
				const FCompactPoseBoneIndex Bend = FindCompactBone(Pose, bRight ? TEXT("index_02_r") : TEXT("index_02_l"));
				const FCompactPoseBoneIndex End = FindCompactBone(Pose, bRight ? TEXT("index_03_r") : TEXT("index_03_l"));
				if (!Bend.IsValid() || !End.IsValid()) { return; }
				const auto Span = wyvern::helm::ContactFromWristCm(bRight);
				const FVector Pad = Root.GetLocation() + Goal.RotateVector(FVector(Span.x, Span.y, Span.z));
				const auto ExtendJoint = [&](const FCompactPoseBoneIndex Proximal, const FCompactPoseBoneIndex Distal, double Rise)
				{
					const FTransform Base = GetBoneCompTransform(Pose, Proximal);
					const FVector Bone = GetBoneCompTransform(Pose, Distal).GetLocation() - Base.GetLocation();
					const FVector Desired = Pad + Goal.GetUpVector()*Rise - Base.GetLocation();
					if (Bone.IsNearlyZero() || Desired.IsNearlyZero()) { return; }
					const FQuat Align = FQuat::FindBetweenNormals(Bone.GetSafeNormal(), Desired.GetSafeNormal());
					const FQuat Shift = FQuat::Slerp(FQuat::Identity, Align, Extend);
					SetBoneCompRotation(Pose, Proximal, (Shift * Base.GetRotation()).GetNormalized());
				};
				ExtendJoint(Index, Bend, .32);
				ExtendJoint(Bend, End, 0.);
			};
			FitPalm(true, BoneHandR, ShipParams.RightHandRotComp, ShipParams.RightHandWeight, ShipParams.RightReach);
			FitPalm(false, BoneHandL, ShipParams.LeftHandRotComp, ShipParams.LeftHandWeight, ShipParams.LeftReach);
			return;
		}

		// 6. Calibrated per-hand finger grip presets (HOTAS trigger, throttle palm, MFD index point, ladder rung, etc.).
		FHandFingerCurlSpec ShipRightCurl;
		if (BuildShipErgonomicFingerCurlSpec(ShipParams.RightHandGripPreset, ShipRightCurl))
		{
			ApplyOneHandFingerCurl(Pose, /*bRightHand=*/true, ShipRightCurl, FMath::Max(ShipParams.RightHandWeight, 0.75f));
		}
		FHandFingerCurlSpec ShipLeftCurl;
		if (BuildShipErgonomicFingerCurlSpec(ShipParams.LeftHandGripPreset, ShipLeftCurl))
		{
			ApplyOneHandFingerCurl(Pose, /*bRightHand=*/false, ShipLeftCurl, FMath::Max(ShipParams.LeftHandWeight, 0.75f));
		}
	}

	/**
	 * AAA Upgrade 2B: Procedural 5-Archetype Finger Grip Curl Solver.
	 * Drives thumb_01..03, index_01..03, middle_01..03, ring_01..03, pinky_01..03 on right hand
	 * (and left hand for rifle foregrip, pistol Weaver support, and two-handed cargo crate carry).
	 * Computes the exact anatomical palm-inward hinge axis from the live hand bones so fingers
	 * NEVER twist, invert, or double-curl across any MetaHuman skeleton or retargeted clip.
	 */
	void ApplyHeldPropFingerCurl(
		FCompactPose& Pose,
		const FSmartObjectPoseParams& Params,
		float& InOutRightGripAlpha,
		float& InOutLeftGripAlpha,
		const float DeltaSeconds)
	{
		if (!Params.bMetaHumanActive || Params.bShipErgonomicActive || Params.FieldKit.Active)
		{
			if (Params.bShipErgonomicActive)
			{
				InOutRightGripAlpha = 0.0f;
				InOutLeftGripAlpha = 0.0f;
			}
			return;
		}

		bool bWantRight = false;
		bool bWantLeft = false;
		const EFingerGripArchetype Archetype = ResolveFingerGripArchetype(Params, bWantRight, bWantLeft);

		// Real retargeted Epic Lyra Rifle/Pistol mocap clips already carry clean anatomical finger poses.
		// Never overwrite them from RefPose (preserves natural Lyra pistol Weaver & rifle trigger/foregrip fingers;
		// procedural finger curl remains active for cups, datapads, cargo crates, and non-mocap fallbacks).
		if (Params.bHasArmedMocapBase
			&& (Archetype == EFingerGripArchetype::RifleTriggerAndForegrip
				|| Archetype == EFingerGripArchetype::PistolWeaver))
		{
			InOutRightGripAlpha = 0.0f;
			InOutLeftGripAlpha = 0.0f;
			return;
		}

		const float SafeDt = FMath::Clamp(DeltaSeconds, 0.0f, 0.05f);
		InOutRightGripAlpha = FMath::FInterpTo(InOutRightGripAlpha, bWantRight ? 1.0f : 0.0f, SafeDt, 12.0f);
		InOutLeftGripAlpha = FMath::FInterpTo(InOutLeftGripAlpha, bWantLeft ? 1.0f : 0.0f, SafeDt, 12.0f);

		if (Archetype == EFingerGripArchetype::None || (InOutRightGripAlpha <= 0.01f && InOutLeftGripAlpha <= 0.01f))
		{
			return;
		}

		FHandFingerCurlSpec RightSpec;
		FHandFingerCurlSpec LeftSpec;

		switch (Archetype)
		{
		case EFingerGripArchetype::RifleTriggerAndForegrip:
			// Right hand: firm pistol grip wrap + curved trigger finger
			RightSpec = FHandFingerCurlSpec{
				{24.f, 18.f, 14.f},
				{22.f, 32.f, 18.f},
				{48.f, 56.f, 34.f},
				{52.f, 58.f, 36.f},
				{55.f, 58.f, 36.f},
			};
			// Left hand: firm C-clamp / cradle wrap hugging the 4 cm forward rifle handguard
			LeftSpec = FHandFingerCurlSpec{
				{24.f, 18.f, 12.f},
				{44.f, 52.f, 30.f},
				{48.f, 56.f, 32.f},
				{50.f, 56.f, 34.f},
				{52.f, 54.f, 32.f},
			};
			break;

		case EFingerGripArchetype::PistolWeaver:
			// Right hand: wrapped firmly on pistol grip, high thumb along slide frame
			RightSpec = FHandFingerCurlSpec{
				{16.f, 12.f,  8.f},
				{20.f, 30.f, 16.f},
				{52.f, 58.f, 36.f},
				{56.f, 60.f, 38.f},
				{58.f, 60.f, 38.f},
			};
			// Left hand: Weaver support cupped around right knuckles
			LeftSpec = FHandFingerCurlSpec{
				{14.f, 10.f,  6.f},
				{46.f, 52.f, 32.f},
				{48.f, 54.f, 34.f},
				{50.f, 54.f, 34.f},
				{52.f, 54.f, 34.f},
			};
			break;

		case EFingerGripArchetype::CylinderCup:
			// Natural curved cylinder wrap (~8-9 cm cup/mug/wrench/scanner)
			RightSpec = FHandFingerCurlSpec{
				{26.f, 20.f, 14.f},
				{36.f, 40.f, 26.f},
				{40.f, 44.f, 28.f},
				{42.f, 46.f, 30.f},
				{44.f, 46.f, 30.f},
			};
			break;

		case EFingerGripArchetype::FlatDatapad:
			// Flat pinch/cradle palm & opposing thumb across tablet/clipboard/bowl rim
			RightSpec = FHandFingerCurlSpec{
				{28.f, 16.f, 10.f},
				{16.f, 22.f, 18.f},
				{18.f, 24.f, 20.f},
				{22.f, 26.f, 22.f},
				{26.f, 28.f, 22.f},
			};
			break;

		case EFingerGripArchetype::CratePalms:
			// Open cupped palms gripping cargo crate sides on BOTH hands
			RightSpec = FHandFingerCurlSpec{
				{12.f, 10.f,  8.f},
				{18.f, 20.f, 14.f},
				{20.f, 22.f, 16.f},
				{22.f, 24.f, 16.f},
				{24.f, 26.f, 18.f},
			};
			LeftSpec = RightSpec;
			break;

		default:
			return;
		}

		ApplyOneHandFingerCurl(Pose, /*bRightHand=*/true, RightSpec, InOutRightGripAlpha);
		ApplyOneHandFingerCurl(Pose, /*bRightHand=*/false, LeftSpec, InOutLeftGripAlpha);
	}

	/**
	 * AAA Upgrade 3A: Upper-Body Bone-Masked Layered Blending.
	 * Blends an active upper-body overlay clip (Reload, Equip, Armed Melee, HitReact, Conversational Gesture)
	 * strictly above spine_01 / spine_02 (spine_01=0.35, spine_02=0.70, spine_03+/clavicles/arms/neck/head=1.0)
	 * so players & NPCs can reload, equip, react to hits, and gesture while walking, running, or crouching.
	 */
	/** (combat) Both arms through the change of weapons as Epic's people make it, on whatever the trunk is doing: behind something as well, where nothing of it was seen. */
	void SwapWeapons(FCompactPose& Pose, const FBlendedCurve& Curve, const FSmartObjectPoseParams& Params)
	{
		const FBoneContainer& Bones = Pose.GetBoneContainer();
		if (!Params.SwapClip || !IsClipCompatible(Params.SwapClip, Bones)) { return; }
		FCompactPose Made;
		FBlendedCurve Lines;
		UE::Anim::FStackAttributeContainer Extra;
		Made.SetBoneContainer(&Bones);
		Made.ResetToRefPose();
		Lines.InitFrom(Curve);
		FAnimationPoseData Data(Made, Lines, Extra);
		Params.SwapClip->GetAnimationPose(Data, FAnimExtractContext(FMath::Clamp(Params.SwapTime, 0., static_cast<double>(Params.SwapClip->GetPlayLength())), true));
		Made.NormalizeRotations();
		if (Params.bSwapThrows)
		{
			// What the back does in it from where it began, on top of how they are bent behind whatever it is.
			FCompactPose First;
			First.SetBoneContainer(&Bones);
			First.ResetToRefPose();
			FAnimationPoseData Begins(First, Lines, Extra);
			Params.SwapClip->GetAnimationPose(Begins, FAnimExtractContext(0., true));
			for (const TCHAR* Name : {TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03"), TEXT("spine_04"), TEXT("spine_05")})
			{
				const FCompactPoseBoneIndex Bone = FindCompactBone(Pose, FName(Name));
				if (!Bone.IsValid()) { continue; }
				const FQuat Goes = (First[Bone].GetRotation().Inverse()*Made[Bone].GetRotation()).GetNormalized();
				Pose[Bone].SetRotation((Pose[Bone].GetRotation()*FQuat::Slerp(FQuat::Identity, Goes, Params.SwapWeight)).GetNormalized());
			}
		}
		const FCompactPoseBoneIndex Collar[2] = {FindCompactBone(Pose, FName(TEXT("clavicle_l"))), FindCompactBone(Pose, FName(TEXT("clavicle_r")))};
		TArray<bool, TInlineAllocator<512>> InArm;
		InArm.Init(false, Pose.GetNumBones());
		for (const FCompactPoseBoneIndex Bone : Pose.ForEachBoneIndex())
		{
			const FCompactPoseBoneIndex Above = Bones.GetParentBoneIndex(Bone);
			InArm[Bone.GetInt()] = Bone == Collar[0] || Bone == Collar[1] || (Above.IsValid() && InArm[Above.GetInt()]);
			if (!InArm[Bone.GetInt()]) { continue; }
			if (Params.bSwapThrows && Bone == Collar[1]) { InArm[Bone.GetInt()] = false; continue; }
			Pose[Bone].SetRotation(FQuat::Slerp(Pose[Bone].GetRotation(), Made[Bone].GetRotation(), Params.SwapWeight).GetNormalized());
		}
	}

	void ApplyUpperBodyBoneMaskedLayer(
		FCompactPose& BasePose,
		const FBlendedCurve& BaseCurve,
		const USpaceAnimInstance::FSample& UpperSample)
	{
		const float LayerWeight = FMath::Clamp(UpperSample.Weight, 0.0f, 1.0f);
		if (!UpperSample.Clip || LayerWeight <= 1.0e-3f)
		{
			return;
		}
		const FBoneContainer& Bones = BasePose.GetBoneContainer();
		if (!Bones.IsValid() || !IsClipCompatible(UpperSample.Clip, Bones))
		{
			return;
		}

		FCompactPose UpperPose;
		FBlendedCurve UpperCurve;
		UE::Anim::FStackAttributeContainer UpperAttributes;
		UpperPose.SetBoneContainer(&Bones);
		UpperPose.ResetToRefPose();
		UpperCurve.InitFrom(BaseCurve);
		FAnimationPoseData UpperData(UpperPose, UpperCurve, UpperAttributes);
		UpperSample.Clip->GetAnimationPose(UpperData, FAnimExtractContext(static_cast<double>(UpperSample.Time), true));
		UpperPose.NormalizeRotations();

		const int32 NumBones = BasePose.GetNumBones();
		if (NumBones <= 0 || UpperPose.GetNumBones() != NumBones)
		{
			return;
		}

		static const FName BoneRoot(TEXT("root"));
		static const FName BonePelvis(TEXT("pelvis"));
		static const FName BoneThighL(TEXT("thigh_l"));
		static const FName BoneThighR(TEXT("thigh_r"));
		static const FName BoneSpine01(TEXT("spine_01"));
		static const FName BoneSpine02(TEXT("spine_02"));
		static const FName BoneSpine03(TEXT("spine_03"));
		static const FName BoneSpine04(TEXT("spine_04"));
		static const FName BoneSpine05(TEXT("spine_05"));
		static const FName BoneClavL(TEXT("clavicle_l"));
		static const FName BoneClavR(TEXT("clavicle_r"));
		static const FName BoneNeck01(TEXT("neck_01"));
		static const FName BoneHead(TEXT("head"));

		const FCompactPoseBoneIndex IdxRoot = FindCompactBone(BasePose, BoneRoot);
		const FCompactPoseBoneIndex IdxPelvis = FindCompactBone(BasePose, BonePelvis);
		const FCompactPoseBoneIndex IdxThighL = FindCompactBone(BasePose, BoneThighL);
		const FCompactPoseBoneIndex IdxThighR = FindCompactBone(BasePose, BoneThighR);
		const FCompactPoseBoneIndex IdxSpine01 = FindCompactBone(BasePose, BoneSpine01);
		const FCompactPoseBoneIndex IdxSpine02 = FindCompactBone(BasePose, BoneSpine02);
		const FCompactPoseBoneIndex IdxSpine03 = FindCompactBone(BasePose, BoneSpine03);
		const FCompactPoseBoneIndex IdxSpine04 = FindCompactBone(BasePose, BoneSpine04);
		const FCompactPoseBoneIndex IdxSpine05 = FindCompactBone(BasePose, BoneSpine05);
		const FCompactPoseBoneIndex IdxClavL = FindCompactBone(BasePose, BoneClavL);
		const FCompactPoseBoneIndex IdxClavR = FindCompactBone(BasePose, BoneClavR);
		const FCompactPoseBoneIndex IdxNeck01 = FindCompactBone(BasePose, BoneNeck01);
		const FCompactPoseBoneIndex IdxHead = FindCompactBone(BasePose, BoneHead);

		// Which way the chest points, before and in the clip. Running sideways turns the hips under a chest that stays
		// on its man; stacking the clip's spine on those hips swung the whole torso, and the rifle, off by the same angle.
		const auto Facing = [](const FCompactPose& Pose, FCompactPoseBoneIndex Bone)
		{
			FQuat Sum = FQuat::Identity;
			for (; Bone.IsValid(); Bone = Pose.GetParentBoneIndex(Bone)) { Sum = Pose[Bone].GetRotation()*Sum; }
			return Sum.GetNormalized();
		};
		static const bool bPriorLayer = FParse::Param(FCommandLine::Get(), TEXT("PriorHitTwist"));
		const bool bKeepFacing = !bPriorLayer && !UpperSample.bSpeakingGesture && IdxSpine05.IsValid();
		const FQuat ChestWas = bKeepFacing ? Facing(BasePose, IdxSpine05) : FQuat::Identity;
		const FQuat ChestWant = bKeepFacing ? FQuat::Slerp(ChestWas, Facing(UpperPose, IdxSpine05), LayerWeight).GetNormalized() : FQuat::Identity;

		using SpaceSpeech::EHands;
		const float LeftArm = SpaceSpeech::LeftArm(UpperSample.Hands, LayerWeight);
		const float Spine = UpperSample.Hands == EHands::Left ? .36f :
			(UpperSample.Hands == EHands::Both || UpperSample.Hands == EHands::Right ? .20f : .29f);
		// Single O(N) topological pass (in FCompactPose parent index is strictly < child index).
		TArray<float, TInlineAllocator<160>> BoneMasks;
		BoneMasks.SetNumZeroed(NumBones);

		for (int32 i = 0; i < NumBones; ++i)
		{
			const FCompactPoseBoneIndex BoneIdx(i);
			const FCompactPoseBoneIndex ParentIdx = BasePose.GetParentBoneIndex(BoneIdx);
			float Mask = (ParentIdx.IsValid() && ParentIdx.GetInt() < i) ? BoneMasks[ParentIdx.GetInt()] : 0.0f;

			if (BoneIdx == IdxRoot || BoneIdx == IdxPelvis || BoneIdx == IdxThighL || BoneIdx == IdxThighR)
			{
				Mask = 0.0f;
			}
			else if (BoneIdx == IdxSpine01)
			{
				Mask = 0.35f;
			}
			else if (BoneIdx == IdxSpine02)
			{
				Mask = 0.70f;
			}
			else if (BoneIdx == IdxSpine03 || BoneIdx == IdxSpine04 || BoneIdx == IdxSpine05
				|| BoneIdx == IdxClavL || BoneIdx == IdxClavR || BoneIdx == IdxNeck01 || BoneIdx == IdxHead)
			{
				Mask = 1.0f;
			}

			// The conversation clips are captured facing a partner at the
			// bench. Keep their arm phrasing, but leave eye contact and the
			// motion of the head to the actual speaker and listener.
			if (UpperSample.bSpeakingGesture)
			{
				if (BoneIdx == IdxNeck01 || BoneIdx == IdxHead) { Mask = 0.f; }
				else if (BoneIdx == IdxClavL) { Mask = LeftArm; }
				else if (BoneIdx == IdxClavR && UpperSample.Hands == EHands::Left) { Mask = 0.f; }
				else if (BoneIdx == IdxSpine01 || BoneIdx == IdxSpine02 || BoneIdx == IdxSpine03
					|| BoneIdx == IdxSpine04 || BoneIdx == IdxSpine05) { Mask *= Spine; }
			}
			if (UpperSample.bKeepHold && !bPriorLayer)
			{
				if (BoneIdx == IdxClavL || BoneIdx == IdxClavR) { Mask = 0.f; }
				else if (BoneIdx == IdxNeck01) { Mask = .7f; }
				else if (BoneIdx == IdxSpine03 || BoneIdx == IdxSpine04 || BoneIdx == IdxSpine05) { Mask = .75f; }
			}
			BoneMasks[i] = Mask;
			const float EffectiveW = Mask * LayerWeight;
			if (EffectiveW > 1.0e-4f)
			{
				const FQuat BlendedRot = FQuat::Slerp(
					BasePose[BoneIdx].GetRotation(),
					UpperPose[BoneIdx].GetRotation(),
					static_cast<double>(EffectiveW)).GetNormalized();
				BasePose[BoneIdx].SetRotation(BlendedRot);
			}
		}
		if (bKeepFacing)
		{
			FQuat Swing, Turn;
			(ChestWant*Facing(BasePose, IdxSpine05).Inverse()).ToSwingTwist(FVector::UpVector, Swing, Turn);
			const FQuat Off = Turn.W < 0. ? FQuat(-Turn.X, -Turn.Y, -Turn.Z, -Turn.W) : Turn;
			if (Off.GetAngle() > .01)
			{
				ApplyCompSpaceDeltaRotation(BasePose, BoneSpine01, FQuat::Slerp(FQuat::Identity, Off, .30));
				ApplyCompSpaceDeltaRotation(BasePose, BoneSpine02, FQuat::Slerp(FQuat::Identity, Off, .35));
				ApplyCompSpaceDeltaRotation(BasePose, BoneSpine03, FQuat::Slerp(FQuat::Identity, Off, .35));
			}
		}
		if (UpperSample.bSpeakingGesture && UpperSample.GestureLift > 0.f)
		{
			const FQuat Arc(FVector::ForwardVector, UpperSample.GestureLift * LayerWeight);
			static const FName UpperL(TEXT("upperarm_l"));
			static const FName UpperR(TEXT("upperarm_r"));
			if (LeftArm > 0.f)
			{
				ApplyCompSpaceDeltaRotation(BasePose, UpperL, FQuat::Slerp(FQuat::Identity, Arc, LeftArm));
			}
			else if (UpperSample.Hands == EHands::Right)
			{
				// The right-hand take turns the trunk across the hanging wrist.
				// Let that shoulder float forward just enough to clear the thigh.
				ApplyCompSpaceDeltaRotation(BasePose, UpperL, FQuat(FVector::ForwardVector, .046f * LayerWeight));
			}
			if (UpperSample.Hands != EHands::Left)
			{
				const FQuat Sweep(FVector::UpVector, UpperSample.GestureSweep * LayerWeight);
				ApplyCompSpaceDeltaRotation(BasePose, UpperR, Sweep * Arc);
			}
		}
	}

	/** Active pose evaluation branch used for 0.20s SmoothStep pose-snapshot mode crossfades. */
	enum class ESpacePoseBranch : uint8
	{
		None = 0,
		MotionMatching,
		Seated,
		Cover,
		CQC,
		Air,
		Traversal,
		ShipErgonomic,
		Death,
		FallbackLocomotion,
	};

	const SpaceGait::FCycle* MeasuredCycle(const UAnimSequence* Sequence)
	{
		static const TMap<FName, SpaceGait::FCycle> Table =
		{
#include "SpaceStrideLibrary.inl"
		};
		if (!Sequence) { return nullptr; }
		if (const SpaceGait::FCycle* Found = Table.Find(Sequence->GetFName())) { return Found; }
		// The simple bodies far off walk on the clips these were made from, step for step the same. (Unmeasured, a loop of two strides passed for one and began
		// with the other foot: at the change to the finer body the legs changed places. -PriorFarSteps)
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorFarSteps"));
		static const TMap<FName, const SpaceGait::FCycle*> Twins = []
		{
			TMap<FName, const SpaceGait::FCycle*> All;
			for (const auto& Each : Table) { const FString Name = Each.Key.ToString(); if (Name.StartsWith(TEXT("MH_MF_")) || Name.StartsWith(TEXT("MH_MM_"))) { All.Add(FName(*Name.RightChop(3)), &Each.Value); } }
			return All;
		}();
		const SpaceGait::FCycle* const* Twin = bPrior ? nullptr : Twins.Find(Sequence->GetFName());
		return Twin ? *Twin : nullptr;
	}

	// Adjacent clips share a physical stride clock regardless of their
	// playback lengths, initial support foot or number of recorded cycles.
	struct FGaitLane
	{
		const UAnimSequence* A = nullptr;
		const UAnimSequence* B = nullptr;
		SpaceGait::FCycle First;
		SpaceGait::FCycle Second;
		SpaceGait::FArc Mix = { 0., 160. };
		const UAnimSequence* Variation = nullptr;
		const SpaceGait::FCycle* Cycle = nullptr;
		double VariationShare = 0.;
		bool bVaryFirst = false;

		FGaitLane(const UAnimSequence* const* Gait, double Angle, double NominalSpeed)
		{
			const double Octant = FMath::Fmod(Angle / (UE_DOUBLE_PI / 4.) + 8., 8.);
			int32 I = FMath::FloorToInt32(Octant) & 7;
			int32 J = (I + 1) & 7;
			const int32 Diagonal = I | 1;
			// Four-way sets duplicate a cardinal in the diagonal slots.
			// Always blend across the full quadrant for these sets.
			if (!Gait[Diagonal] || Gait[Diagonal] == Gait[Diagonal-1] || Gait[Diagonal] == Gait[(Diagonal+1)&7])
			{
				I = Diagonal-1;
				J = (Diagonal+1)&7;
			}
			A = Gait[I] ? Gait[I] : Gait[J];
			B = Gait[J] ? Gait[J] : A;
			if (A == nullptr) { return; }
			const auto Profile = [NominalSpeed](const UAnimSequence* Seq, int32 Slot)
			{
				if (const auto* Found = MeasuredCycle(Seq)) { return *Found; }
				return SpaceGait::FCycle{ 1, FMath::Max(60., Seq->GetPlayLength() * NominalSpeed),
					0., Slot * (UE_DOUBLE_PI / 4.) };
			};
			First = Profile(A, I);
			Second = Profile(B, J);
			Mix = A == B ? SpaceGait::FArc{0., First.Distance} : SpaceGait::Interpolate(First, Second, Angle);
		}

		// A resident's longer stride participates in the same directional
		// solve as every diagonal. Keep both takes on the same support foot
		// during the brief transfer to or from grade locomotion.
		double VaryForward(const UAnimSequence* Original,const UAnimSequence* Other,double Share,double Angle)
		{
			if (!Original || !Other || Other==Original || (A!=Original && B!=Original)) { return 0.; }
			Cycle=MeasuredCycle(Other);
			if (!Cycle) { return 0.; }
			bVaryFirst=A==Original;
			auto& Forward=bVaryFirst ? First : Second;
			Forward.Distance=FMath::Lerp(Forward.Distance,Cycle->Distance,Share);
			Forward.Heading=FMath::Lerp(Forward.Heading,Cycle->Heading,Share);
			Mix=A==B ? SpaceGait::FArc{0.,First.Distance} : SpaceGait::Interpolate(First,Second,Angle);
			Variation=Other;
			VariationShare=Share*(bVaryFirst ? 1.-Mix.WeightB : Mix.WeightB);
			return VariationShare;
		}

		void Add(TArray<USpaceAnimInstance::FSample>& Samples, double Step, float Weight) const
		{
			if (!A || Weight <= 1.e-4f) { return; }
			float ShareB = static_cast<float>(Mix.WeightB) * Weight;
			float ShareA = Weight - ShareB;
			if (Variation && VariationShare>0.)
			{
				const float Share=static_cast<float>(VariationShare)*Weight;
				if (Share>1.e-4f)
				{
					Samples.Add({Variation,static_cast<float>(Cycle->NormalTime(Step)*Variation->GetPlayLength()),Share});
					(bVaryFirst ? ShareA : ShareB)-=Share;
				}
			}
			if (ShareA > 1.e-4f)
			{
				Samples.Add({A, static_cast<float>(First.NormalTime(Step) * A->GetPlayLength()), ShareA});
			}
			if (ShareB > 1.e-4f)
			{
				Samples.Add({B, static_cast<float>(Second.NormalTime(Step) * B->GetPlayLength()), ShareB});
			}
		}
	};

	/**
	 * Strict weapon-stance & posture guard for PoseSearch Motion Matching results.
	 * Shared armed databases (e.g. PSD_Armed_Rifle_LowReady / PSD_Armed_Rifle_ADS) mix Rifle, Pistol,
	 * Shotgun, Crouch, Pivot, and Reload clips. Rejecting mismatched clips here guarantees clean
	 * fallback into verified BindWeaponStance() 8-way Set.Walk / Set.Jog / Set.Idle clips.
	 */
	bool IsMotionMatchedClipAllowedForState(
		const UAnimSequence* Clip,
		const FSmartObjectPoseParams& Params,
		const FVector2D& InDesiredVelLocalCm)
	{
		if (!Clip)
		{
			return false;
		}
		const FString ClipName = Clip->GetName();

		// Always reject traversal, action-montage, additive, and override clips as continuous locomotion bases.
		static const TCHAR* DisallowedTraversalOrActionTokens[] = {
			TEXT("Prone"),
			TEXT("Slide"),
			TEXT("Mantle"),
			TEXT("Jump"),
			TEXT("Fall"),
			TEXT("Land"),
			TEXT("Reload"),
			TEXT("Equip"),
			TEXT("Unequip"),
			TEXT("HitReact"),
			TEXT("Melee"),
			TEXT("OverridePose"),
			TEXT("Emote"),
			TEXT("DryFire"),
			TEXT("Recoil"),
			TEXT("Gesture"),
			TEXT("Interact"),
			TEXT("_Entry"),
			TEXT("_Exit"),
			TEXT("Additive"),
			TEXT("_AO_"),
		};
		for (const TCHAR* Token : DisallowedTraversalOrActionTokens)
		{
			if (ClipName.Contains(Token, ESearchCase::IgnoreCase))
			{
				return false;
			}
		}

		// Posture guard: standing upright (!bWantsCrouch and not in low cover) must never play Crouch/Kneel clips.
		const bool bWantsCrouch = Params.CombatEval.bIsLowCover
			|| Params.Overlay == ESpaceLocomotionOverlay::CombatCoverLow
			|| Params.bHasCrouchMocapBase;
		if (bWantsCrouch && !ClipName.Contains(TEXT("Crouch")) && !ClipName.Contains(TEXT("Kneel")))
		{
			return false;
		}
		if (!bWantsCrouch)
		{
			if (ClipName.Contains(TEXT("Crouch"), ESearchCase::IgnoreCase)
				|| ClipName.Contains(TEXT("Kneel"), ESearchCase::IgnoreCase))
			{
				return false;
			}
		}

		// Strict weapon-stance guard: keep Rifle, Pistol, and Unarmed poses 100% isolated.
		const bool bArmedStance = (Params.EffectiveStance == ESpaceStance::Rifle
			|| Params.EffectiveStance == ESpaceStance::Pistol);
		if (Params.EffectiveStance == ESpaceStance::Rifle)
		{
			if (ClipName.Contains(TEXT("Pistol"), ESearchCase::IgnoreCase)
				|| ClipName.Contains(TEXT("Shotgun"), ESearchCase::IgnoreCase)
				|| ClipName.Contains(TEXT("Unarmed"), ESearchCase::IgnoreCase)
				|| !ClipName.Contains(TEXT("Rifle"), ESearchCase::IgnoreCase))
			{
				return false;
			}
		}
		else if (Params.EffectiveStance == ESpaceStance::Pistol)
		{
			if (ClipName.Contains(TEXT("Rifle"), ESearchCase::IgnoreCase)
				|| ClipName.Contains(TEXT("Shotgun"), ESearchCase::IgnoreCase)
				|| ClipName.Contains(TEXT("Unarmed"), ESearchCase::IgnoreCase)
				|| !ClipName.Contains(TEXT("Pistol"), ESearchCase::IgnoreCase))
			{
				return false;
			}
		}
		else
		{
			if (ClipName.Contains(TEXT("Rifle"), ESearchCase::IgnoreCase)
				|| ClipName.Contains(TEXT("Pistol"), ESearchCase::IgnoreCase)
				|| ClipName.Contains(TEXT("Shotgun"), ESearchCase::IgnoreCase))
			{
				return false;
			}
		}

		// Universal grounded locomotion gait & transition hygiene (both Unarmed and Armed):
		// reject GASP/Lyra Pivot/Start/Stop/Turn/Jump/Traversal clips that carry large pelvis XY/Z
		// root-motion shifts and cause 3P character snapping/jumping inside the capsule.
		// (The half turn out of a sprint goes down on one knee; carried on straight ahead at 4 m/s meanwhile, people skated along on it.)
		static const bool bPriorSprintTurn = FParse::Param(FCommandLine::Get(), TEXT("PriorSprintTurn"));
		if (ClipName.Contains(TEXT("Pivot"), ESearchCase::IgnoreCase)
			|| ClipName.Contains(TEXT("Start"), ESearchCase::IgnoreCase)
			|| ClipName.Contains(TEXT("Stop"), ESearchCase::IgnoreCase)
			|| ClipName.Contains(TEXT("TurnLeft"), ESearchCase::IgnoreCase)
			|| ClipName.Contains(TEXT("TurnRight"), ESearchCase::IgnoreCase)
			|| ClipName.Contains(TEXT("TurnInPlace"), ESearchCase::IgnoreCase)
			|| (!bPriorSprintTurn && ClipName.Contains(TEXT("_Turn_"), ESearchCase::IgnoreCase))
			|| ClipName.Contains(TEXT("Jump"), ESearchCase::IgnoreCase)
			|| ClipName.Contains(TEXT("Fall"), ESearchCase::IgnoreCase)
			|| ClipName.Contains(TEXT("Land"), ESearchCase::IgnoreCase)
			|| ClipName.Contains(TEXT("Vault"), ESearchCase::IgnoreCase)
			|| ClipName.Contains(TEXT("Mantle"), ESearchCase::IgnoreCase)
			|| ClipName.Contains(TEXT("Hurdle"), ESearchCase::IgnoreCase))
		{
			return false;
		}

		const double EffectiveSpeedCm = FMath::Max(
			static_cast<double>(Params.GroundSpeedCm),
			InDesiredVelLocalCm.Size());
		// PoseSearch can return excellent pose matches on a one-shot clip.
		// Only a travelling cycle can supply a continuous walking base.
		const bool bWalkCycle = ClipName.Contains(TEXT("Walk")) || ClipName.Contains(TEXT("Strafe"))
			|| (bWantsCrouch && ClipName.Contains(TEXT("Crouch_Loop_")));
		const bool bRunCycle = ClipName.Contains(TEXT("Run")) || ClipName.Contains(TEXT("Jog"));
		const bool bSprintCycle = ClipName.Contains(TEXT("Sprint"));
		if (EffectiveSpeedCm >= 15. && !bWalkCycle && !bRunCycle && !bSprintCycle) { return false; }
		if (EffectiveSpeedCm > 370. && bWalkCycle) { return false; }
		if (EffectiveSpeedCm < 330. && bSprintCycle) { return false; }
		if (EffectiveSpeedCm < 15.)
		{
			// Idle breaks are timed by the social layer. Picking one from
			// the travel search can snap into a stretch on the last step.
			// Nor is a shove, a takedown or the end of a step something to stand in: out of an aim the search found those.
			static const bool bPriorRest = FParse::Param(FCommandLine::Get(), TEXT("PriorRestClip"));
			const bool bRests = bPriorRest || bArmedStance || bWantsCrouch || Params.bHasSeatedMocapBase || Params.CombatEval.bIsHandToHandGuard
				|| (ClipName.Contains(TEXT("Idle")) && !ClipName.EndsWith(TEXT("_add"))
					// (Nor half a turn or a step aside, nor the long stride of the test clip that looks about.)
					&& !ClipName.Contains(TEXT("_turn")) && !ClipName.Contains(TEXT("_move")) && !ClipName.Contains(TEXT("LookAtPOI")));
			return bRests && !bWalkCycle && !bRunCycle && !bSprintCycle && !ClipName.Contains(TEXT("Break"));
		}
		if (const auto* Gait = MeasuredCycle(Clip))
		{
			const double Ratio = EffectiveSpeedCm / FMath::Max(1., Gait->Speed(Clip->GetPlayLength()));
			if (Ratio < .68 || Ratio > 1.39) { return false; }
		}
		if (ClipName.Contains(TEXT("Idle")) || (bArmedStance && bRunCycle && EffectiveSpeedCm < 240.)) { return false; }

		if (InDesiredVelLocalCm.SizeSquared() > 30.*30.)
		{
			// Signed local axes of GASP and Lyra cycles. Both left-foot and
			// right-foot leads (e.g. RL and RR) travel to the same side.
			FString Tag = ClipName;
			Tag.RemoveFromEnd(TEXT("_offset"));
			FVector2D Dir = FVector2D::ZeroVector;
			if (Tag.EndsWith(TEXT("_FR")) || Tag.EndsWith(TEXT("_Fwd_Right"))) { Dir = {1.,1.}; }
			else if (Tag.EndsWith(TEXT("_FL")) || Tag.EndsWith(TEXT("_Fwd_Left"))) { Dir = {1.,-1.}; }
			else if (Tag.EndsWith(TEXT("_BR")) || Tag.EndsWith(TEXT("_Bwd_Right"))) { Dir = {-1.,1.}; }
			else if (Tag.EndsWith(TEXT("_BL")) || Tag.EndsWith(TEXT("_Bwd_Left"))) { Dir = {-1.,-1.}; }
			else if (Tag.EndsWith(TEXT("_RR")) || Tag.EndsWith(TEXT("_RL")) || Tag.EndsWith(TEXT("_Right")) || Tag.EndsWith(TEXT("_R"))) { Dir = {0.,1.}; }
			else if (Tag.EndsWith(TEXT("_LL")) || Tag.EndsWith(TEXT("_LR")) || Tag.EndsWith(TEXT("_Left")) || Tag.EndsWith(TEXT("_L"))) { Dir = {0.,-1.}; }
			else if (Tag.EndsWith(TEXT("_B")) || Tag.EndsWith(TEXT("_Bwd"))) { Dir = {-1.,0.}; }
			else if (Tag.EndsWith(TEXT("_F")) || Tag.EndsWith(TEXT("_Fwd")) || Tag.Contains(TEXT("LookAtPOI"))) { Dir = {1.,0.}; }
			if (!Dir.IsNearlyZero()
				&& FVector2D::DotProduct(Dir.GetSafeNormal(), InDesiredVelLocalCm.GetSafeNormal()) < .80) { return false; }
		}

		return true;
	}

	float GaitPlayRate(const UAnimSequence& Clip, const float Speed)
	{
		if (const auto* Motion = MeasuredCycle(&Clip))
		{
			return static_cast<float>(SpaceGait::PlaybackRate(Speed, Motion->Speed(Clip.GetPlayLength())));
		}
		const FString Label = Clip.GetName();
		double SourceSpeed = 0.;
		if (Label.Contains(TEXT("Sprint"))) { SourceSpeed = 604.; }
		else if (Label.Contains(TEXT("Run")) || Label.Contains(TEXT("Jog"))) { SourceSpeed = JogClipSpeed * 100.; }
		else if (Label.Contains(TEXT("Walk")) || Label.Contains(TEXT("Crouch_Loop_")))
		{
			SourceSpeed = Label.Contains(TEXT("Crouch")) ? 126. : WalkClipSpeed * 100.;
		}
		return static_cast<float>(SpaceGait::PlaybackRate(Speed, SourceSpeed));
	}

	/** Reads where the held weapon really sits in hand_r and returns the left
	 * wrist for its forward grip in the same space. Game thread only. */
	bool IsWeaponMesh(const UStaticMeshComponent* Piece, const FName Whole)
	{
		if (!Piece || !Piece->GetStaticMesh()) { return false; }
		const FName Shown = Piece->GetStaticMesh()->GetFName();
		return Shown == Whole || Shown == FName(*(Whole.ToString() + TEXT("_open")));
	}

	bool FindSupportInHandR(const USkeletalMeshComponent& Body, const FName PropId, FTransform& Out, FTransform& OutWeapon, FVector& OutButtCm, FVector& OutSightCm)
	{
		static const FName SocketGripR(TEXT("HandGrip_R"));
		static const FName BoneHandR(TEXT("hand_r"));
		static const FName Weapons[] = {FName(TEXT("weapon_rifle")), FName(TEXT("weapon_pistol"))};
		if (PropId != Weapons[0] && PropId != Weapons[1]) { return false; }
		FSpaceHeldPropMountSpec Spec;
		if (!SpaceMetaHuman::FindHeldPropMountSpec(PropId, Spec) || !Spec.bTwoHanded || !Spec.MeshPath) { return false; }
		const FName MeshName(*FPackageName::ObjectPathToObjectName(FString(Spec.MeshPath)));
		for (const USceneComponent* Child : Body.GetAttachChildren())
		{
			const UStaticMeshComponent* Weapon = Cast<UStaticMeshComponent>(Child);
			if (!IsWeaponMesh(Weapon, MeshName)) { continue; }
			const FName Socket = Weapon->GetAttachSocketName();
			if (Socket != SocketGripR && Socket != BoneHandR) { continue; } // slung or holstered
			FTransform InHand = Weapon->GetRelativeTransform();
			// Aimed through the sight with their own eyes the gun is put before the eye and the hands go to it. Taking how it then
			// happens to lie from the hand for the way it is held, each shot's kick fed the next, and the arms flew about the view.
			static const bool bPriorEyeHold = FParse::Param(FCommandLine::Get(), TEXT("PriorEyeHold"));
			if (const ASpaceCharacter* Shooter = Cast<ASpaceCharacter>(Body.GetOwner()); Shooter && !bPriorEyeHold)
			{
				FTransform Before, Held;
				if (Shooter->SightedGun(Before, Held) > 0.f) { InHand = Held; }
			}
			if (Socket == SocketGripR)
			{
				const USkeletalMeshSocket* Grip = Body.GetSocketByName(SocketGripR);
				if (!Grip || Grip->BoneName != BoneHandR) { return false; }
				InHand = InHand * Grip->GetSocketLocalTransform();
			}
			OutWeapon = FTransform(InHand.GetRotation().GetNormalized(), InHand.GetLocation());
			const FBox Box = Weapon->GetStaticMesh()->GetBoundingBox();
			OutButtCm = PropId == Weapons[0] ? FVector(Box.Min.X, 0., Spec.LeftHandForegripLocalCm.Z) : FVector::ZeroVector;
			// Tools/blender/make_weapons.py reports both sight lines.
			OutSightCm = PropId == Weapons[0] ? FVector(6., 0., 15.45) : FVector(-6., 0., 10.05);
			const FQuat Wrist = (InHand.GetRotation() * Spec.LeftHandForegripLocalRotDeg.Quaternion()).GetNormalized();
			const FVector Palm = InHand.TransformPosition(Spec.LeftHandForegripLocalCm);
			Out = FTransform(Wrist, Palm - Wrist.RotateVector(SpaceMetaHuman::CanonicalHandGripInHandL().GetLocation()));
			return !Out.ContainsNaN();
		}
		return false;
	}

	/** Where the face points and the point between the eyes, from the skull itself. */
	bool FindFace(const FCompactPose& Pose, FQuat& Turn, FVector& Eyes)
	{
		static const FName Skull(TEXT("head"));
		const FCompactPoseBoneIndex Head = FindCompactBone(Pose, Skull);
		if (!Head.IsValid()) { return false; }
		FQuat Rest = FQuat::Identity;
		for (auto Joint = Head; Joint.IsValid(); Joint = Pose.GetParentBoneIndex(Joint))
		{
			Rest = Pose.GetBoneContainer().GetRefPoseTransform(Joint).GetRotation() * Rest;
		}
		const FTransform Now = GetBoneCompTransform(Pose, Head);
		Turn = (Now.GetRotation() * Rest.Inverse()).GetNormalized();
		Eyes = Now.GetLocation() + Turn.RotateVector(FVector(0., 9.5, 7.5));
		return true;
	}

	/** Someone with a weapon up looks where they mean to shoot, whatever the clip's neck
	 * was doing. The neck shares the turn; what is left over goes to the eyes. */
	void FaceAlong(FCompactPose& Pose, const FVector& Direction, const float Weight, const double CantDeg)
	{
		static const FName Joints[] = {FName(TEXT("neck_01")), FName(TEXT("neck_02")), FName(TEXT("head"))};
		static const double Shares[] = {.34, .5, 1.}; // each takes this much of what remains
		FQuat Turn; FVector Eyes;
		if (Weight <= .001f || Direction.IsNearlyZero() || !FindFace(Pose, Turn, Eyes)) { return; }
		// The mesh faces +Y. A neck reaches about 65 degrees to a side and 45 up or down.
		const FVector Want = Direction.GetSafeNormal();
		const double Yaw = FMath::Clamp(FMath::Atan2(-Want.X, Want.Y), -1.13, 1.13);
		const double Pitch = FMath::Clamp(FMath::Atan2(Want.Z, Want.Size2D()), -.78, .78);
		const FVector Ahead(-FMath::Sin(Yaw)*FMath::Cos(Pitch), FMath::Cos(Yaw)*FMath::Cos(Pitch), FMath::Sin(Pitch));
		const FVector Up = FQuat(Ahead, FMath::DegreesToRadians(CantDeg)).RotateVector(FVector::VectorPlaneProject(FVector::UpVector, Ahead).GetSafeNormal());
		const FQuat Goal = FRotationMatrix::MakeFromYZ(Ahead, Up).ToQuat();
		FQuat Left = Goal * Turn.Inverse();
		Left.EnforceShortestArcWith(FQuat::Identity);
		Left = FQuat::Slerp(FQuat::Identity, Left, static_cast<double>(Weight)).GetNormalized();
		for (int32 I = 0; I < 3; ++I)
		{
			if (!FindCompactBone(Pose, Joints[I]).IsValid()) { continue; }
			const FQuat Step = FQuat::Slerp(FQuat::Identity, Left, Shares[I]).GetNormalized();
			ApplyCompSpaceDeltaRotation(Pose, Joints[I], Step);
			Left = (Left * Step.Inverse()).GetNormalized();
		}
	}

	/**
	 * Someone frightened, down behind whatever there is: back rounded, face down, and both arms over the head.
	 * The crouch underneath is a gunman's, whose hands are round a rifle that is not there.
	 */
	void CoverHead(FCompactPose& Pose, const float Weight)
	{
		if (Weight <= .001f) { return; }
		static const FName Back[] = {FName(TEXT("spine_02")), FName(TEXT("spine_03")), FName(TEXT("spine_04"))};
		// The body faces +Y, so forward is a negative turn about its left.
		for (const FName& Each : Back) { ApplyCompSpaceDeltaRotation(Pose, Each, FQuat(FVector::ForwardVector, FMath::DegreesToRadians(-7.*Weight))); }
		FaceAlong(Pose, FVector(0., .74, -.68), Weight, 0.);
		FQuat Turn; FVector Eyes;
		const FCompactPoseBoneIndex Skull = FindCompactBone(Pose, FName(TEXT("head")));
		if (!Skull.IsValid() || !FindFace(Pose, Turn, Eyes)) { return; }
		const FVector Ahead = Turn.GetAxisY(), Crown = Turn.GetAxisZ(), Aside = Turn.GetAxisX();
		const FVector Middle = GetBoneCompTransform(Pose, Skull).GetLocation() + Crown*7. + Ahead*1.5;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const bool bRight = Side == 1;
			const double Out = bRight ? -1. : 1.;
			const FName Upper(bRight ? TEXT("upperarm_r") : TEXT("upperarm_l")), Lower(bRight ? TEXT("lowerarm_r") : TEXT("lowerarm_l"));
			const FName Hand(bRight ? TEXT("hand_r") : TEXT("hand_l"));
			// Wrists beside the crown, one a little higher than the other so the hands lie over each other behind it.
			const FVector Wrist = Middle + Aside*(Out*11.5) + Crown*(bRight ? 9.5 : 7.5) + Ahead*1.5;
			SolveTwoBoneLimbIK(Pose, Upper, Lower, Hand, Wrist, FVector(Out*.55, .78, -.3).GetSafeNormal(), Weight);
			const FCompactPoseBoneIndex Palm = FindCompactBone(Pose, Hand);
			if (!Palm.IsValid()) { continue; }
			const FVector Fingers = (Aside*(-Out*.62) - Ahead*.66 + Crown*.42).GetSafeNormal();
			const FVector Inward = FVector::VectorPlaneProject(Middle - GetBoneCompTransform(Pose, Palm).GetLocation(), Fingers).GetSafeNormal();
			if (Inward.IsNearlyZero()) { continue; }
			// The left hand has its fingers along +X and its palm to -Y. The right is its mirror.
			const FQuat Goal = FRotationMatrix::MakeFromXY(bRight ? -Fingers : Fingers, bRight ? Inward : -Inward).ToQuat();
			const FQuat Now = GetBoneCompTransform(Pose, Palm).GetRotation();
			SetBoneCompRotation(Pose, Palm, FQuat::Slerp(Now, Goal, static_cast<double>(Weight)).GetNormalized());
			ApplyOneHandFingerCurl(Pose, bRight, FHandFingerCurlSpec{{8.f, 8.f, 6.f}, {12.f, 16.f, 10.f}, {14.f, 18.f, 11.f}, {16.f, 19.f, 12.f}, {18.f, 20.f, 12.f}}, Weight);
		}
	}

	/** Hands laced behind the head, elbows wide, eyes on the floor a little way ahead; before that (Clasp 0) up beside it, open, for everybody to see. */
	double YieldGlance = 0.; // (they do look up and about now and then: held to one spot by the hands, they were a statue for half a minute)
	void HandsBehindHead(FCompactPose& Pose, const float Weight, const float Clasp)
	{
		if (Weight <= .001f) { return; }
		FaceAlong(Pose, FVector(FMath::Sin(YieldGlance)*.95, FMath::Cos(YieldGlance)*.95, -.30*Clasp+.38*FMath::Min(1., FMath::Abs(YieldGlance)/.3)), Weight*.8f, 0.);
		FQuat Turn; FVector Eyes;
		const FCompactPoseBoneIndex Skull = FindCompactBone(Pose, FName(TEXT("head")));
		if (!Skull.IsValid() || !FindFace(Pose, Turn, Eyes)) { return; }
		const FVector Ahead = Turn.GetAxisY(), Crown = Turn.GetAxisZ(), Aside = Turn.GetAxisX();
		const FVector Nape = GetBoneCompTransform(Pose, Skull).GetLocation() + Crown*4.5 - Ahead*9.;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const bool bRight = Side == 1;
			const double Out = bRight ? -1. : 1.;
			const FName Upper(bRight ? TEXT("upperarm_r") : TEXT("upperarm_l")), Lower(bRight ? TEXT("lowerarm_r") : TEXT("lowerarm_l"));
			const FName Hand(bRight ? TEXT("hand_r") : TEXT("hand_l"));
			// The way there goes round the shoulder and not through the face.
			const double Way = FMath::Sin(UE_DOUBLE_PI*Weight);
			const double Swing = FMath::Sin(UE_DOUBLE_PI*Clasp); // (and from beside the head to behind it round the ear)
			const FVector Open = Nape + Aside*(Out*(bRight ? 33. : 36.)) + Crown*(bRight ? -5. : -1.) + Ahead*21.;
			const FVector Laced = Nape + Aside*(Out*(12.5+13.*Way)) + Crown*(bRight ? 1.5 : 0.) + Ahead*(2.5+9.*Way);
			const FVector Wrist = FMath::Lerp(Open, Laced, static_cast<double>(Clasp)) + Aside*(Out*7.*Swing);
			SolveTwoBoneLimbIK(Pose, Upper, Lower, Hand, Wrist, FVector(Out, .18, -.42).GetSafeNormal(), Weight);
			const FCompactPoseBoneIndex Palm = FindCompactBone(Pose, Hand);
			if (!Palm.IsValid()) { continue; }
			const FVector Fingers = FMath::Lerp(Aside*(Out*.12) - Ahead*.10 + Crown*.98, Aside*(-Out*.88) - Ahead*.40 + Crown*.22, static_cast<double>(Clasp)).GetSafeNormal();
			const FVector Inward = FVector::VectorPlaneProject(Ahead, Fingers).GetSafeNormal();
			if (Inward.IsNearlyZero()) { continue; }
			const FQuat Goal = FRotationMatrix::MakeFromXY(bRight ? -Fingers : Fingers, bRight ? Inward : -Inward).ToQuat();
			SetBoneCompRotation(Pose, Palm, FQuat::Slerp(GetBoneCompTransform(Pose, Palm).GetRotation(), Goal, static_cast<double>(Weight)).GetNormalized());
			ApplyOneHandFingerCurl(Pose, bRight, FHandFingerCurlSpec{{10.f, 8.f, 6.f}, {16.f, 20.f, 14.f}, {18.f, 22.f, 15.f}, {19.f, 22.f, 15.f}, {20.f, 22.f, 15.f}}, Weight);
		}
	}

	/** Carries the eyes sideways or down by leaning the neck, keeping the face as it was. */
	void LeanEyes(FCompactPose& Pose, const FVector& Shift, const double MostDeg)
	{
		static const FName Neck(TEXT("neck_01")), Skull(TEXT("head"));
		const FCompactPoseBoneIndex NeckIdx = FindCompactBone(Pose, Neck);
		const FCompactPoseBoneIndex HeadIdx = FindCompactBone(Pose, Skull);
		FQuat Turn; FVector Eyes;
		if (!NeckIdx.IsValid() || !HeadIdx.IsValid() || Shift.IsNearlyZero(.01) || !FindFace(Pose, Turn, Eyes)) { return; }
		const FQuat Face = GetBoneCompTransform(Pose, HeadIdx).GetRotation();
		const FVector Root = GetBoneCompTransform(Pose, NeckIdx).GetLocation();
		const FVector Skullbase = GetBoneCompTransform(Pose, HeadIdx).GetLocation();
		// The face keeps its angle, so only the neck's own length moves the eyes.
		FQuat Lean = FQuat::FindBetweenVectors(Skullbase-Root, Skullbase-Root+Shift);
		FVector Axis; double Angle;
		Lean.ToAxisAndAngle(Axis, Angle);
		Lean = FQuat(Axis, FMath::Clamp(Angle, 0., FMath::DegreesToRadians(MostDeg)));
		ApplyCompSpaceDeltaRotation(Pose, Neck, Lean);
		SetBoneCompRotation(Pose, HeadIdx, Face);
	}

	/** What separates the eyes from the sight line, square to it. */
	FVector SightGap(const FCompactPose& Pose, const FSmartObjectPoseParams& Params)
	{
		static const FName HandR(TEXT("hand_r"));
		const FCompactPoseBoneIndex HandIdx = FindCompactBone(Pose, HandR);
		FQuat Turn; FVector Eyes;
		if (!HandIdx.IsValid() || Params.AimComp.IsNearlyZero() || !FindFace(Pose, Turn, Eyes)) { return FVector::ZeroVector; }
		// The right eye does the aiming; half the distance between the pupils is about 3.1 cm.
		Eyes += Turn.RotateVector(FVector(-3.1, 0., 0.));
		const FVector Sight = (Params.WeaponInHandR * GetBoneCompTransform(Pose, HandIdx)).TransformPosition(Params.SightCm);
		return FVector::VectorPlaneProject(Eyes-Sight, Params.AimComp.GetSafeNormal());
	}

	/** Hides the join when a new clip or weapon state takes over in a single frame. The
	 * difference at the join is carried forward and fades out over whatever plays next, so
	 * unlike a held snapshot the body never freezes. Works on the trunk, arms and head. */
	struct FPoseJoin
	{
		TArray<FQuat> Last, Gap, Raw, Spin; // (the last: how each was turning)
		TArray<double> Step, RawStep;
		double Quick = 420.; // degrees a second
		/** Tell a jump by what comes in alone. By what was shown, a quick movement can hold itself still: the join begins anew each frame. */
		bool bByRaw = false;
		TArray<bool> Mine;
		uint32 Key = 0;
		float Age = 10.f, Length = .24f;

		void Apply(FCompactPose& Pose, const uint32 NewKey, const float Dt)
		{
			const int32 N = Pose.GetNumBones();
			if (Last.Num() != N)
			{
				static const FName Trunk(TEXT("spine_01"));
				const FCompactPoseBoneIndex Root = FindCompactBone(Pose, Trunk);
				Last.SetNum(N); Gap.Init(FQuat::Identity, N); Step.Init(0., N); Mine.Init(false, N);
				for (int32 I = 0; I < N; ++I)
				{
					const FCompactPoseBoneIndex Bone(I), Parent = Pose.GetParentBoneIndex(Bone);
					Mine[I] = Bone == Root || (Parent.IsValid() && Mine[Parent.GetInt()]);
					Last[I] = Pose[Bone].GetRotation();
				}
				Raw = Last; RawStep.Init(0., N); Spin.Init(FQuat::Identity, N);
				Key = NewKey; Age = 10.f;
				return;
			}
			Age += FMath::Max(Dt, 0.f);
			const auto Share = [this] { return 1. - FMath::SmoothStep(0., 1., double(FMath::Min(Age/Length, 1.f))); };
			// A clip change with no announcement shows as several joints that all jump at once
			// from near rest. Fast but continuous motion builds up over a few frames.
			int32 Jumps = 0;
			const double Keep = Share();
			const double Limit = FMath::DegreesToRadians(FMath::Clamp(Quick*Dt, 6., 16.));
			for (int32 I = 0; I < N; ++I)
			{
				if (!Mine[I]) { continue; }
				const FQuat Shown = Age < Length ? FQuat::Slerp(FQuat::Identity, Gap[I], Keep)*Pose[FCompactPoseBoneIndex(I)].GetRotation() : Pose[FCompactPoseBoneIndex(I)].GetRotation();
				const FQuat Comes = Pose[FCompactPoseBoneIndex(I)].GetRotation();
				const double Went = Comes.AngularDistance(Raw[I]), Moved = bByRaw ? Went : Shown.AngularDistance(Last[I]);
				Jumps += Moved > Limit && Moved > 3.5*(bByRaw ? RawStep[I] : Step[I]);
				Raw[I] = Comes; RawStep[I] = Went;
			}
			if (Dt > 0.f && Dt < .12f && (NewKey != Key || Jumps >= 3))
			{
				// From where they would have been by now, and not from where they were: held still for a frame, a head on the move jerks.
				static const bool bPriorCarry = FParse::Param(FCommandLine::Get(), TEXT("PriorJoinCarry"));
				const bool bCarry = !bPriorCarry && Age >= Length;
				for (int32 I = 0; I < N; ++I)
				{
					const FQuat Due = Mine[I] && bCarry && Step[I] < .3 ? FQuat::Slerp(FQuat::Identity, Spin[I], .75)*Last[I] : Last[I];
					Gap[I] = Mine[I] ? (Due*Pose[FCompactPoseBoneIndex(I)].GetRotation().Inverse()).GetNormalized() : FQuat::Identity;
					Gap[I].EnforceShortestArcWith(FQuat::Identity);
				}
				Age = 0.f;
			}
			Key = NewKey;
			const double Now = Share();
			for (int32 I = 0; I < N; ++I)
			{
				if (!Mine[I]) { continue; }
				FTransform& Bone = Pose[FCompactPoseBoneIndex(I)];
				if (Age < Length) { Bone.SetRotation((FQuat::Slerp(FQuat::Identity, Gap[I], Now)*Bone.GetRotation()).GetNormalized()); }
				Step[I] = Bone.GetRotation().AngularDistance(Last[I]);
				Spin[I] = (Bone.GetRotation()*Last[I].Inverse()).GetNormalized();
				Spin[I].EnforceShortestArcWith(FQuat::Identity);
				Last[I] = Bone.GetRotation();
			}
		}

		/** Only keeps up with the pose, to have something to join on to. */
		void Follow(const FCompactPose& Pose)
		{
			if (Last.Num() != Pose.GetNumBones()) { return; }
			for (int32 I = 0; I < Last.Num(); ++I)
			{
				const FQuat Now = Pose[FCompactPoseBoneIndex(I)].GetRotation();
				Step[I] = Now.AngularDistance(Last[I]); Last[I] = Now;
				Raw[I] = Now; RawStep[I] = Step[I]; Spin[I] = FQuat::Identity;
			}
			Age = 10.f;
		}
	};

	/** On the run the hips and legs too go over from one clip into the next: nobody at full tilt is somewhere else a frame later. */
	struct FRunJoin
	{
		FVector Last = FVector::ZeroVector, Step = FVector::ZeroVector, Gap = FVector::ZeroVector, Raw = FVector::ZeroVector, RawStep = FVector::ZeroVector;
		FQuat Turn[7], Gaps[7], RawTurn[7];
		double RawTurned[7] = {};
		bool bHas = false, bBegan = false;
		float Age = 10.f;

		void Apply(FCompactPose& Pose, const double SpeedCm, const float Dt)
		{
			static const FName Names[7] = {FName(TEXT("pelvis")), FName(TEXT("thigh_l")), FName(TEXT("calf_l")), FName(TEXT("foot_l")), FName(TEXT("thigh_r")), FName(TEXT("calf_r")), FName(TEXT("foot_r"))};
			constexpr float Length = .22f;
			FCompactPoseBoneIndex Bones[7] = {FCompactPoseBoneIndex(INDEX_NONE), FCompactPoseBoneIndex(INDEX_NONE), FCompactPoseBoneIndex(INDEX_NONE), FCompactPoseBoneIndex(INDEX_NONE), FCompactPoseBoneIndex(INDEX_NONE), FCompactPoseBoneIndex(INDEX_NONE), FCompactPoseBoneIndex(INDEX_NONE)};
			for (int32 I = 0; I < 7; ++I) { Bones[I] = FindCompactBone(Pose, Names[I]); if (!Bones[I].IsValid()) { return; } }
			Age += FMath::Max(Dt, 0.f);
			const auto Keep = [this, Length] { return 1.-FMath::SmoothStep(0., 1., double(FMath::Min(Age/Length, 1.f))); };
			// The frame after a join is only measured. Held against the step from before it, it was one more jump, and so on for good: those
			// whose clip changed just as they set off glided along on still legs until they stopped.
			static const bool bPriorLatch = FParse::Param(FCommandLine::Get(), TEXT("PriorRunLatch"));
			const bool bTest = bPriorLatch || !bBegan;
			bBegan = false;
			// (Steps and turns are kept per second: who is only looked at now and then moves further from one look to the next, and is not jumping.)
			const double Sec = bPriorLatch ? 1. : FMath::Max(double(Dt), 1.e-3), Late = bPriorLatch ? 0. : FMath::Max(0., double(Dt)-.034);
			if (bHas && bTest && SpeedCm > 50. && Dt > 0.f && Dt < (bPriorLatch ? .12f : .25f))
			{
				// (Told by what comes in, not by what was shown: by that, the join would begin again at every frame.)
				// A clip that takes over unannounced shows as hips that do not carry on the way they were going, or legs that jump from near rest.
				const FVector Due = Last+(Step*Sec).GetClampedToMaxSize(4.+60.*Late)*.8, Off = Pose[Bones[0]].GetTranslation()-Raw-RawStep*Sec;
				int32 Jumps = 0;
				for (int32 I = 0; I < 7; ++I)
				{
					const double Moved = Pose[Bones[I]].GetRotation().AngularDistance(RawTurn[I]);
					Jumps += Moved > .28+5.*Late && Moved > 3.*RawTurned[I]*Sec;
				}
				if ((Off.Size() > 3.2+50.*Late || Jumps >= 2) && Off.Size() < 45.)
				{
					Gap = Due-Pose[Bones[0]].GetTranslation();
					for (int32 I = 0; I < 7; ++I) { Gaps[I] = (Turn[I]*Pose[Bones[I]].GetRotation().Inverse()).GetNormalized(); Gaps[I].EnforceShortestArcWith(FQuat::Identity); }
					Age = 0.f; bBegan = true;
				}
			}
			const FVector Comes = Pose[Bones[0]].GetTranslation();
			// (The jump itself is not how it was moving.)
			if (Age > 0.f) { RawStep = bHas ? (Comes-Raw)/Sec : FVector::ZeroVector; }
			Raw = Comes;
			const double Now = Keep();
			for (int32 I = 0; I < 7; ++I)
			{
				FTransform& Bone = Pose[Bones[I]];
				if (Age > 0.f) { RawTurned[I] = bHas ? Bone.GetRotation().AngularDistance(RawTurn[I])/Sec : 0.; }
				RawTurn[I] = Bone.GetRotation();
				if (Age < Length) { Bone.SetRotation((FQuat::Slerp(FQuat::Identity, Gaps[I], Now)*Bone.GetRotation()).GetNormalized()); }
				Turn[I] = Bone.GetRotation();
			}
			if (Age < Length) { Pose[Bones[0]].AddToTranslation(Gap*Now); }
			else { Gap = FVector::ZeroVector; for (FQuat& Each : Gaps) { Each = FQuat::Identity; } }
			const FVector At = Pose[Bones[0]].GetTranslation();
			Step = bHas ? (At-Last)/Sec : FVector::ZeroVector;
			Last = At;
			bHas = true;
		}
	};

	/** The first moments of a fall: from exactly how they were, legs and hips too, into the motion that takes them down. */
	struct FFallJoin
	{
		TArray<FQuat> Last;
		FVector Hips = FVector::ZeroVector;
		float Age = -1.f; // below zero while alive

		void Apply(FCompactPose& Pose, const bool bDead, const float Dt)
		{
			static const FName Pelvis(TEXT("pelvis"));
			const FCompactPoseBoneIndex Root = FindCompactBone(Pose, Pelvis);
			const int32 N = Pose.GetNumBones();
			if (!Root.IsValid()) { return; }
			if (!bDead)
			{
				Last.SetNumUninitialized(N, EAllowShrinking::No);
				for (int32 I = 0; I < N; ++I) { Last[I] = Pose[FCompactPoseBoneIndex(I)].GetRotation(); }
				Hips = Pose[Root].GetTranslation();
				Age = -1.f;
				return;
			}
			if (Last.Num() != N) { return; }
			constexpr float Length = .26f;
			Age = Age < 0.f ? FMath::Min(Dt, .02f) : Age+Dt;
			if (Age >= Length) { return; }
			const double Then = 1.-FMath::SmoothStep(0., 1., static_cast<double>(Age/Length));
			for (int32 I = 0; I < N; ++I)
			{
				FTransform& Bone = Pose[FCompactPoseBoneIndex(I)];
				Bone.SetRotation(FQuat::Slerp(Bone.GetRotation(), Last[I], Then).GetNormalized());
			}
			Pose[Root].SetTranslation(FMath::Lerp(Pose[Root].GetTranslation(), Hips, Then));
		}
	};

	/** Degrees between the barrel as posed and the line of aim. */
	double BarrelOff(const FCompactPose& Pose, const FSmartObjectPoseParams& Params)
	{
		static const FName HandR(TEXT("hand_r"));
		const FCompactPoseBoneIndex HandIdx = FindCompactBone(Pose, HandR);
		if (!HandIdx.IsValid() || Params.AimComp.IsNearlyZero()) { return 180.; }
		const FVector Barrel = (Params.WeaponInHandR * GetBoneCompTransform(Pose, HandIdx)).GetUnitAxis(EAxis::X);
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Barrel.Dot(Params.AimComp.GetSafeNormal()), -1., 1.)));
	}

	/** Puts the barrel on the line of aim. The clip decides how the weapon is carried and
	 * where it meets the shoulder; the weapon then turns about its butt (a sidearm about the
	 * shoulder joint) and the holding arm follows it. A support hand that a clip already
	 * placed keeps its place against the holding hand. */
	void AimWeapon(FCompactPose& Pose, const FSmartObjectPoseParams& Params, const float Weight, const FVector& Lift)
	{
		static const FName UpperR(TEXT("upperarm_r")), LowerR(TEXT("lowerarm_r")), HandR(TEXT("hand_r"));
		static const FName UpperL(TEXT("upperarm_l")), LowerL(TEXT("lowerarm_l")), HandL(TEXT("hand_l"));
		const FCompactPoseBoneIndex UpperIdx = FindCompactBone(Pose, UpperR);
		const FCompactPoseBoneIndex LowerIdx = FindCompactBone(Pose, LowerR);
		const FCompactPoseBoneIndex HandIdx = FindCompactBone(Pose, HandR);
		const FCompactPoseBoneIndex SupportIdx = FindCompactBone(Pose, HandL);
		const FCompactPoseBoneIndex SupportElbowIdx = FindCompactBone(Pose, LowerL);
		const FCompactPoseBoneIndex SupportShoulderIdx = FindCompactBone(Pose, UpperL);
		if (!UpperIdx.IsValid() || !LowerIdx.IsValid() || !HandIdx.IsValid() || !SupportIdx.IsValid()
			|| !SupportElbowIdx.IsValid() || !SupportShoulderIdx.IsValid() || Params.AimComp.IsNearlyZero()) { return; }
		const FTransform Hand = GetBoneCompTransform(Pose, HandIdx);
		const FTransform Support = GetBoneCompTransform(Pose, SupportIdx);
		const FTransform SupportInHand = Support.GetRelativeTransform(Hand);
		const FTransform Weapon = Params.WeaponInHandR * Hand;
		const FVector Barrel = Weapon.GetUnitAxis(EAxis::X);
		const FVector Aim = Params.AimComp.GetSafeNormal();
		// More than this is a clip that is not pointing the weapon at all (a draw or a reload).
		const double Off = FMath::Acos(FMath::Clamp(FVector::DotProduct(Barrel, Aim), -1., 1.));
		const double Fit = FMath::Max<double>(Params.Cover.Weight, 1. - FMath::SmoothStep(FMath::DegreesToRadians(78.), FMath::DegreesToRadians(105.), Off));
		if (Fit <= 0.) { return; }
		FQuat Turn = FQuat::FindBetweenNormals(Barrel, Aim);
		// Take out the cant as well, so that the sights stand up from the barrel.
		const FVector Top = FVector::VectorPlaneProject(Turn.RotateVector(Weapon.GetUnitAxis(EAxis::Z)), Aim).GetSafeNormal();
		const FVector Level = FVector::VectorPlaneProject(FVector::UpVector, Aim).GetSafeNormal();
		if (!Top.IsNearlyZero() && !Level.IsNearlyZero())
		{
			Turn = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Top, Level), .8) * Turn;
		}
		Turn = FQuat::Slerp(FQuat::Identity, Turn, static_cast<double>(Weight)*Fit).GetNormalized();
		const FVector Shoulder = GetBoneCompTransform(Pose, UpperIdx).GetLocation();
		const FVector Pivot = Params.bWeaponShouldered ? Weapon.TransformPosition(Params.ButtCm) : Shoulder;
		const FVector Wrist = Pivot + Turn.RotateVector(Hand.GetLocation() - Pivot) + Lift;
		const FQuat WristTurn = (Turn * Hand.GetRotation()).GetNormalized();
		const auto Pole = [](const FVector& Root, const FVector& Joint, const FVector& End)
		{
			// Keep the elbow on the side the performer had it.
			const FVector Line = (End-Root).GetSafeNormal();
			return FVector::VectorPlaneProject(Joint-Root, Line).GetSafeNormal(1.e-4, FVector(-.4, -.3, -.85).GetSafeNormal());
		};
		const FVector Elbow = GetBoneCompTransform(Pose, LowerIdx).GetLocation();
		const FVector SupportShoulder = GetBoneCompTransform(Pose, SupportShoulderIdx).GetLocation();
		const FVector SupportElbow = GetBoneCompTransform(Pose, SupportElbowIdx).GetLocation();
		SolveTwoBoneLimbIK(Pose, UpperR, LowerR, HandR, Wrist, Pole(Shoulder, Elbow, Hand.GetLocation()), 1.f);
		SetBoneCompRotation(Pose, HandIdx, WristTurn);
		if (!Params.bWeaponShouldered)
		{
			const FTransform Follow = SupportInHand * GetBoneCompTransform(Pose, HandIdx);
			SolveTwoBoneLimbIK(Pose, UpperL, LowerL, HandL, Follow.GetLocation(), Pole(SupportShoulder, SupportElbow, Support.GetLocation()), 1.f);
			SetBoneCompRotation(Pose, SupportIdx, Follow.GetRotation());
		}
	}

	/** Carrying a long gun ready, its stock belongs high in the shoulder with the muzzle low, not
	 * against the breastbone where the mannequin's narrower torso left it. Returns the move in cm. */
	FVector StockGap(const FCompactPose& Pose, const FSmartObjectPoseParams& Params)
	{
		static const FName UpperR(TEXT("upperarm_r")), UpperL(TEXT("upperarm_l")), HandR(TEXT("hand_r"));
		const FCompactPoseBoneIndex RightIdx = FindCompactBone(Pose, UpperR);
		const FCompactPoseBoneIndex LeftIdx = FindCompactBone(Pose, UpperL);
		const FCompactPoseBoneIndex HandIdx = FindCompactBone(Pose, HandR);
		if (!RightIdx.IsValid() || !LeftIdx.IsValid() || !HandIdx.IsValid()) { return FVector::ZeroVector; }
		const FVector Right = GetBoneCompTransform(Pose, RightIdx).GetLocation();
		const FVector Across = (GetBoneCompTransform(Pose, LeftIdx).GetLocation() - Right).GetSafeNormal();
		const FVector Front = FVector::CrossProduct(FVector::UpVector, Across).GetSafeNormal();
		const FVector Pocket = Right + Across*3.6 + Front*9.8 - FVector::UpVector*1.4;
		return Pocket - (Params.WeaponInHandR * GetBoneCompTransform(Pose, HandIdx)).TransformPosition(Params.ButtCm);
	}

	/** The gun is before the eye: the holding hand goes to its grip, wherever the clip had it. */
	void HoldToEye(FCompactPose& Pose, const FSmartObjectPoseParams& Params)
	{
		static const FName UpperR(TEXT("upperarm_r")), LowerR(TEXT("lowerarm_r")), HandR(TEXT("hand_r"));
		const FCompactPoseBoneIndex HandIdx = FindCompactBone(Pose, HandR);
		if (!HandIdx.IsValid() || !FindCompactBone(Pose, UpperR).IsValid() || !FindCompactBone(Pose, LowerR).IsValid()) { return; }
		const FTransform Now = GetBoneCompTransform(Pose, HandIdx), Want = Params.WeaponInHandR.Inverse()*FTransform(Params.EyeGun.GetRotation(), Params.EyeGun.GetLocation());
		SolveTwoBoneLimbIK(Pose, UpperR, LowerR, HandR, FMath::Lerp(Now.GetLocation(), Want.GetLocation(), Params.EyeHold), FVector(-.45, -.25, -.86).GetSafeNormal(), 1.f);
		SetBoneCompRotation(Pose, HandIdx, FQuat::Slerp(Now.GetRotation(), Want.GetRotation(), Params.EyeHold).GetNormalized());
	}

	/** Moves the holding hand without turning it. The elbow stays on the side the performer had it. */
	void CarryHand(FCompactPose& Pose, const FVector& Move)
	{
		static const FName UpperR(TEXT("upperarm_r")), LowerR(TEXT("lowerarm_r")), HandR(TEXT("hand_r"));
		const FCompactPoseBoneIndex UpperIdx = FindCompactBone(Pose, UpperR);
		const FCompactPoseBoneIndex LowerIdx = FindCompactBone(Pose, LowerR);
		const FCompactPoseBoneIndex HandIdx = FindCompactBone(Pose, HandR);
		if (!UpperIdx.IsValid() || !LowerIdx.IsValid() || !HandIdx.IsValid() || Move.IsNearlyZero(.02)) { return; }
		const FTransform Hand = GetBoneCompTransform(Pose, HandIdx);
		const FVector Shoulder = GetBoneCompTransform(Pose, UpperIdx).GetLocation();
		const FVector Elbow = GetBoneCompTransform(Pose, LowerIdx).GetLocation();
		const FVector Pole = FVector::VectorPlaneProject(Elbow-Shoulder, (Hand.GetLocation()-Shoulder).GetSafeNormal())
			.GetSafeNormal(1.e-4, FVector(-.4, -.3, -.85).GetSafeNormal());
		SolveTwoBoneLimbIK(Pose, UpperR, LowerR, HandR, Hand.GetLocation()+Move, Pole, 1.f);
		SetBoneCompRotation(Pose, HandIdx, Hand.GetRotation());
	}

	#include "SpaceFightPose.inl"
#include "SpaceFightAim.inl"
	#include "SpaceFightSlide.inl"
	#include "SpaceFightVault.inl"
	#include "SpaceFightProne.inl"

	/** Seats the support hand on the weapon after every layer that can move the
	 * right arm or the trunk. Returns the distance left between wrist and grip. */
	float SeatSupportHand(FCompactPose& Pose, const FTransform& SupportInHandR, const FVector& BarrelInHandR, const float Slide, const float Weight,
		const FVector& Elbow = FVector(.32, -.45, -.84))
	{
		static const FName Clavicle(TEXT("clavicle_l"));
		static const FName Upper(TEXT("upperarm_l"));
		static const FName Lower(TEXT("lowerarm_l"));
		static const FName Hand(TEXT("hand_l"));
		static const FName Holding(TEXT("hand_r"));
		const FCompactPoseBoneIndex ClavicleIdx = FindCompactBone(Pose, Clavicle);
		const FCompactPoseBoneIndex UpperIdx = FindCompactBone(Pose, Upper);
		const FCompactPoseBoneIndex LowerIdx = FindCompactBone(Pose, Lower);
		const FCompactPoseBoneIndex HandIdx = FindCompactBone(Pose, Hand);
		const FCompactPoseBoneIndex HoldingIdx = FindCompactBone(Pose, Holding);
		if (!ClavicleIdx.IsValid() || !UpperIdx.IsValid() || !LowerIdx.IsValid() || !HandIdx.IsValid() || !HoldingIdx.IsValid())
		{
			return 0.f;
		}
		FTransform Target = SupportInHandR * GetBoneCompTransform(Pose, HoldingIdx);
		const FVector Shoulder = GetBoneCompTransform(Pose, UpperIdx).GetLocation();
		const FVector Joint = GetBoneCompTransform(Pose, LowerIdx).GetLocation();
		const FVector Wrist = GetBoneCompTransform(Pose, HandIdx).GetLocation();
		const double Reach = (FVector::Dist(Shoulder, Joint) + FVector::Dist(Joint, Wrist)) * .97;
		const double Need = FVector::Dist(Shoulder, Target.GetLocation());
		if (Need > Reach)
		{
			// Bring the shoulder forward before the elbow locks straight.
			const FVector Root = GetBoneCompTransform(Pose, ClavicleIdx).GetLocation();
			const FVector From = (Shoulder - Root).GetSafeNormal();
			const FVector To = (Target.GetLocation() - Root).GetSafeNormal();
			const double Angle = FMath::Acos(FMath::Clamp(FVector::DotProduct(From, To), -1., 1.));
			if (Angle > 1.e-3)
			{
				const double Turn = FMath::Min3(Angle, FMath::DegreesToRadians(20.), (Need - Reach) / 14.);
				const FQuat Swing = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(From, To), Turn / Angle);
				ApplyCompSpaceDeltaRotation(Pose, Clavicle, FQuat::Slerp(FQuat::Identity, Swing, static_cast<double>(Weight)));
			}
		}
		if (Slide > 0.f)
		{
			// What the shoulder could not give, the hand takes by moving back along the handguard.
			const FVector From = GetBoneCompTransform(Pose, UpperIdx).GetLocation();
			const FVector Back = -GetBoneCompTransform(Pose, HoldingIdx).TransformVectorNoScale(BarrelInHandR).GetSafeNormal();
			const FVector To = Target.GetLocation() - From;
			const double Along = FVector::DotProduct(To, Back);
			const double Inside = Along*Along - To.SizeSquared() + Reach*Reach;
			if (To.SizeSquared() > Reach*Reach && Along < 0.)
			{
				const double Step = Inside > 0. ? -Along - FMath::Sqrt(Inside) : -Along;
				Target.AddToTranslation(Back * FMath::Clamp(Step, 0., double(Slide)));
			}
		}
		static const bool bPriorAside = FParse::Param(FCommandLine::Get(), TEXT("PriorElbowAside"));
		const FVector Joint1 = GetBoneCompTransform(Pose, UpperIdx).GetLocation(), To1 = Target.GetLocation();
		const SpaceBody::FV Out = SpaceFightHold::SupportElbow({Joint1.X, Joint1.Y, Joint1.Z}, {To1.X, To1.Y, To1.Z}, {Elbow.X, Elbow.Y, Elbow.Z});
		SolveTwoBoneLimbIK(Pose, Upper, Lower, Hand, To1, bPriorAside ? Elbow.GetSafeNormal() : FVector(Out.X, Out.Y, Out.Z), Weight);
		const FQuat Now = GetBoneCompTransform(Pose, HandIdx).GetRotation();
		SetBoneCompRotation(Pose, HandIdx, FQuat::Slerp(Now, Target.GetRotation(), static_cast<double>(Weight)).GetNormalized());
		return static_cast<float>(FVector::Dist(GetBoneCompTransform(Pose, HandIdx).GetLocation(), Target.GetLocation()));
	}

	/** Knuckle and middle joint of the trigger finger, in degrees. The other fingers keep the clip's hold. */
	void PressTrigger(FCompactPose& Pose, const FVector2f& Curl, const float Weight)
	{
		static const FName Hand[] = {TEXT("thumb_01_r"), TEXT("thumb_02_r"), TEXT("thumb_03_r"), TEXT("middle_01_r"), TEXT("middle_02_r"), TEXT("middle_03_r"),
			TEXT("ring_01_r"), TEXT("ring_02_r"), TEXT("ring_03_r"), TEXT("pinky_01_r"), TEXT("pinky_02_r"), TEXT("pinky_03_r")};
		FQuat Kept[UE_ARRAY_COUNT(Hand)];
		for (int32 I = 0; I < UE_ARRAY_COUNT(Hand); ++I)
		{
			const FCompactPoseBoneIndex Bone = FindCompactBone(Pose, Hand[I]);
			Kept[I] = Bone.IsValid() ? Pose[Bone].GetRotation() : FQuat::Identity;
		}
		FHandFingerCurlSpec Spec;
		Spec.IndexDeg[0] = Curl.X;
		Spec.IndexDeg[1] = Curl.Y;
		Spec.IndexDeg[2] = Curl.Y*.55f;
		ApplyOneHandFingerCurl(Pose, true, Spec, Weight);
		for (int32 I = 0; I < UE_ARRAY_COUNT(Hand); ++I)
		{
			const FCompactPoseBoneIndex Bone = FindCompactBone(Pose, Hand[I]);
			if (Bone.IsValid()) { Pose[Bone].SetRotation(Kept[I]); }
		}
	}

	/** The bend that lays the pad of the finger on the trigger. The weapon never moves in the hand, so once per weapon is enough. */
	FVector2f FindTrigger(const FCompactPose& Pose, const FSmartObjectPoseParams& Params)
	{
		static const FName HandR(TEXT("hand_r")), Tip(TEXT("index_03_r")), Middle(TEXT("index_02_r"));
		const FCompactPoseBoneIndex HandIdx = FindCompactBone(Pose, HandR), TipIdx = FindCompactBone(Pose, Tip), MiddleIdx = FindCompactBone(Pose, Middle);
		if (!HandIdx.IsValid() || !TipIdx.IsValid() || !MiddleIdx.IsValid()) { return FVector2f(20.f, 40.f); }
		// Tools/blender/make_weapons.py: the front of the blade, half way down.
		const FVector Trigger = (Params.WeaponInHandR*GetBoneCompTransform(Pose, HandIdx)).TransformPosition(Params.bWeaponShouldered ? FVector(5.3, 0., 4.1) : FVector(5.4, 0., 4.1));
		FVector2f Best(20.f, 40.f);
		double Least = TNumericLimits<double>::Max();
		FCompactPose Trial;
		Trial.CopyBonesFrom(Pose);
		for (float Knuckle = -8.f; Knuckle <= 64.f; Knuckle += 6.f)
		{
			for (float Bend = 6.f; Bend <= 90.f; Bend += 7.f)
			{
				Trial.CopyBonesFrom(Pose);
				PressTrigger(Trial, FVector2f(Knuckle, Bend), 1.f);
				const FVector Joint = GetBoneCompTransform(Trial, TipIdx).GetLocation();
				const FVector Along = (Joint-GetBoneCompTransform(Trial, MiddleIdx).GetLocation()).GetSafeNormal();
				const double Miss = FVector::DistSquared(Joint+Along*1.1, Trigger);
				if (Miss < Least) { Least = Miss; Best = FVector2f(Knuckle, Bend); }
			}
		}
		return Best;
	}

	/** The support hand's part of a magazine change. The clip under it moves the body, the head and the weapon. */
	/** A forearm turns the hand about 85 degrees either way and no further. What is over comes off, about the arm itself. */
	/** Held: what the wrist was turned by, if it is to take its time (Step: rad it may move on by) from one side of its limit to the other. */
	void EaseWristTurn(FCompactPose& Pose, const FName Lower, const FName Hand, const double MostDeg, double* Held = nullptr, const double Step = 0.)
	{
		const FCompactPoseBoneIndex LowerIdx = FindCompactBone(Pose, Lower), HandIdx = FindCompactBone(Pose, Hand);
		if (!LowerIdx.IsValid() || !HandIdx.IsValid()) { return; }
		const FQuat Fore = GetBoneCompTransform(Pose, LowerIdx).GetRotation(), Rest = Pose.GetRefPose(HandIdx).GetRotation();
		const FQuat Local = (Fore.Inverse()*GetBoneCompTransform(Pose, HandIdx).GetRotation()*Rest.Inverse()).GetNormalized();
		const double Turn = FMath::UnwindRadians(2.*FMath::Atan2(Local.X, Local.W));
		// (Eased into the stop over the last 20 degrees, so the hand does not catch on it.)
		const double Most = FMath::DegreesToRadians(MostDeg), Soft = FMath::DegreesToRadians(20.);
		const double Over = FMath::Abs(Turn)-(Most-Soft);
		double Kept = Over <= 0. ? Turn : FMath::Sign(Turn)*(Most-Soft+Soft*(1.-FMath::Exp(-Over/Soft)));
		if (Held)
		{
			// (Half a turn away from straight either side is as near: there the hand flipped over within one frame.)
			const double Way = MostDeg > 150. ? FMath::UnwindRadians(Kept-*Held) : Kept-*Held;
			Kept = *Held = FMath::UnwindRadians(*Held+FMath::Clamp(Way, -Step, Step));
		}
		else if (Over <= 0.) { return; }
		const FQuat Back(FVector::XAxisVector, Kept-Turn);
		SetBoneCompRotation(Pose, HandIdx, (Fore*Local*Back*Rest).GetNormalized());
	}

	void ChangeMagazine(FCompactPose& Pose, const FSmartObjectPoseParams& Params)
	{
		static const FName Pelvis(TEXT("pelvis"));
		static const FName Hand(TEXT("hand_l"));
		static const FName Holding(TEXT("hand_r"));
		const FCompactPoseBoneIndex PelvisIdx = FindCompactBone(Pose, Pelvis);
		const FCompactPoseBoneIndex HandIdx = FindCompactBone(Pose, Hand);
		const FCompactPoseBoneIndex HoldingIdx = FindCompactBone(Pose, Holding);
		if (!PelvisIdx.IsValid() || !HandIdx.IsValid() || !HoldingIdx.IsValid()) { return; }
		const FTransform Firing = GetBoneCompTransform(Pose, HoldingIdx);
		// (Sat on their heel, the belt is a hand's breadth off the ground behind the thigh, and the arm went through both to get there: down like that
		// the next one comes off the front of the vest.)
		static const bool bPriorVest = FParse::Param(FCommandLine::Get(), TEXT("PriorVestReload"));
		FVector Pouch = GetBoneCompTransform(Pose, PelvisIdx).GetLocation();
		double Aside = 0.;
		if (const FCompactPoseBoneIndex ChestIdx = FindCompactBone(Pose, FName(TEXT("spine_04"))); !bPriorVest && Params.bNotPlayer && ChestIdx.IsValid())
		{
			const FVector Trunk = (GetBoneCompTransform(Pose, ChestIdx).GetLocation()-Pouch).GetSafeNormal(1.e-4, FVector::UpVector);
			const FVector Ahead = FVector::VectorPlaneProject(FVector(0., 1., 0.), Trunk).GetSafeNormal(1.e-4, FVector(0., 1., 0.));
			const double Low = 1.-FMath::SmoothStep(48., 74., Pouch.Z);
			Pouch += (Trunk*27.+Ahead*17.+FVector(3., 0., 0.))*Low;
			// (Up there the wrist came within a forearm of its own shoulder, and the elbow had nowhere to go but through the ribs. Now it is reached beside the hip.)
			static const bool bPriorSide = FParse::Param(FCommandLine::Get(), TEXT("PriorPouchSide"));
			const FCompactPoseBoneIndex Near = FindCompactBone(Pose, FName(TEXT("upperarm_l"))), Far = FindCompactBone(Pose, FName(TEXT("upperarm_r")));
			if (!bPriorSide && Low > 0. && Near.IsValid() && Far.IsValid())
			{
				const FVector Joint = GetBoneCompTransform(Pose, Near).GetLocation();
				const FVector Left = FVector::VectorPlaneProject(Joint-GetBoneCompTransform(Pose, Far).GetLocation(), Trunk).GetSafeNormal(1.e-4, FVector::XAxisVector);
				const bool bPistol = !Params.bWeaponShouldered;
				const double Swap = SpaceReload::Beats(bPistol).Swap, Off = FMath::Abs(Params.ReloadAt-Swap);
				const FVector Wrist = SpaceReload::Reach(bPistol, Swap, FTransform::Identity, FTransform::Identity, FVector::ZeroVector).Hand.GetLocation();
				Pouch = FMath::Lerp(Pouch, Joint+Left*18.+(Trunk^Left)*12.-Trunk*32.-Wrist, Low);
				Aside = Low*(1.-FMath::SmoothStep(.05, .16, Off));
			}
		}
		SpaceReload::FReach Reach = SpaceReload::Reach(!Params.bWeaponShouldered, Params.ReloadAt, Params.WeaponInHandR*Firing,
			Params.SupportInHandR*Firing, Pouch);
		Reach.Elbow = FMath::Lerp(Reach.Elbow, FVector(.78, -.1, -.62), Aside);
		if (Reach.Weight <= .001) { return; }
		const FTransform Now = GetBoneCompTransform(Pose, HandIdx);
		FTransform Goal;
		Goal.Blend(FTransform(Now.GetRotation(), Now.GetLocation()), Reach.Hand, Reach.Weight);
		SeatSupportHand(Pose, Goal.GetRelativeTransform(Firing), Params.WeaponInHandR.GetUnitAxis(EAxis::X), 0.f, 1.f,
			FMath::Lerp(FVector(.32, -.45, -.84), Reach.Elbow, Reach.Weight));
		static const FName Forearm(TEXT("lowerarm_l"));
		EaseWristTurn(Pose, Forearm, Hand, FMath::Lerp(130., 88., Reach.Weight));
		FHandFingerCurlSpec Open, Shut;
		BuildShipErgonomicFingerCurlSpec(ESpaceErgonomicFingerGripPreset::RelaxedSleep, Open);
		BuildShipErgonomicFingerCurlSpec(ESpaceErgonomicFingerGripPreset::ThrottlePalmGrip, Shut);
		for (int32 Joint = 0; Joint < 3; ++Joint)
		{
			const float Close = static_cast<float>(Reach.Close);
			Open.ThumbDeg[Joint] = FMath::Lerp(Open.ThumbDeg[Joint], Shut.ThumbDeg[Joint], Close);
			Open.IndexDeg[Joint] = FMath::Lerp(Open.IndexDeg[Joint], Shut.IndexDeg[Joint], Close);
			Open.MiddleDeg[Joint] = FMath::Lerp(Open.MiddleDeg[Joint], Shut.MiddleDeg[Joint], Close);
			Open.RingDeg[Joint] = FMath::Lerp(Open.RingDeg[Joint], Shut.RingDeg[Joint], Close);
			Open.PinkyDeg[Joint] = FMath::Lerp(Open.PinkyDeg[Joint], Shut.PinkyDeg[Joint], Close);
		}
		ApplyOneHandFingerCurl(Pose, false, Open, static_cast<float>(Reach.Weight));
	}

	#include "SpaceBodyPose.inl"

	// A motion goes by the time that went by. Some people ten metres off were looked at twice in three frames and told that none had passed and then all of it: the
	// stride stood still and leapt by turns, and with no time passed a stop or a turn they were in was given up and taken up again (-PriorEvenClock).
	static float ByTheClock(const float Told, const double Since, const bool bPlayer)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorEvenClock"));
		return bPrior || bPlayer || !(Since > 1.e-4 && Since < .35) ? Told : static_cast<float>(Since);
	}

	struct FSpaceAnimProxy : public FAnimInstanceProxy
	{
		struct FPilotTravel
		{
			SpacePlayerStride::FState State;
			SpacePlayerStride::FFrame Frame;
			SpaceGait::FStrideBlend Blend;
			FPilotGround Footing;
			SpaceGround::FGrade Grade;
			FVector PreviousFacing = FVector::ZeroVector;
			FVector PreviousOrigin = FVector::ZeroVector;
			TWeakObjectPtr<const ASpaceShip> Deck;
			bool bGrounded = false;
		};
		FPilotTravel PilotTravel;
		SpacePlayerCrouch::FChange Crouch;

		// Character::Tick supplies input before CharacterMovement. The body
		// component ticks after it. Read travel here on the game thread so
		// the capsule, foot contacts and sampled pose describe the same move.
		bool ReadPilotTravel(USpaceAnimInstance& Owner, double Dt, const FVector& Up)
		{
			const ASpaceCharacter* Walker = Cast<ASpaceCharacter>(Owner.GetOwningActor());
			const UCharacterMovementComponent* Movement = Walker ? Walker->GetCharacterMovement() : nullptr;
			if (!Movement || !bMetaHumanActive || bTraversalActiveProxy || ShipErgonomicProxy.bActive
				|| bInSmartObject || bIsDeadProxy || Ride.bOn || SmartParams.CombatEval.bCombatOrCarryActive
				|| Owner.GetEffectiveStance() != ESpaceStance::Unarmed || Owner.HasMeleeMocapBase()
				|| !(Movement->IsMovingOnGround() || Movement->IsFalling()) || Dt <= 0.)
			{
				PilotTravel = {};
				return false;
			}
			const FVector2D VelocityCm = USpaceAnimInstance::ProjectVelocityToPlanetTangent(
				Walker->GetVelocity(),Walker->GetActorForwardVector(),Up);
			Owner.GroundVelocity = VelocityCm*.01;
			Owner.Bridge.DesiredGroundVelLocalCm = VelocityCm;
			Owner.bInAir = Movement->IsFalling();

			const FTransform& Support = SmartParams.MeshInSupport;
			const ASpaceShip* Deck = Walker->IsAboard() ? Walker->ShipOf() : nullptr;
			const FVector Facing = Support.GetUnitAxis(EAxis::Y);
			const FVector& Prev = PilotTravel.PreviousFacing;
			const FVector Step = Support.InverseTransformVectorNoScale(Support.GetLocation() - PilotTravel.PreviousOrigin);
			const double Speed = VelocityCm.Size();
			static const bool bStableFooting = !FParse::Param(FCommandLine::Get(),TEXT("LegacyFooting"));
			const bool bSameSurface = PilotTravel.bGrounded && !Owner.bInAir && PilotTravel.Deck.Get()==Deck;
			const double StepDt = bStableFooting && bSameSurface
				? SpaceGround::ContactTime(Dt,Step.Size2D(),Speed,Step.Z,Prev.Dot(Facing)) : Dt;
			const bool bContinuous = bSameSurface && StepDt<.102 && Step.Size2D()<StepDt*1020.+2. && FMath::Abs(Step.Z)<65.;
			if (!bContinuous) { PilotTravel.State = {}; }
			if (bContinuous && StepDt!=Dt && SmartParams.ContactDeltaSeconds>0.) { SmartParams.ContactDeltaSeconds = StepDt; }
			PilotTravel.Frame = { StepDt, bContinuous ? Step.Size2D() : Dt*Speed,
				bContinuous ? FMath::Atan2((Prev ^ Facing).Dot(Support.GetUnitAxis(EAxis::Z)), Prev.Dot(Facing)) : 0.,
				Speed, Movement->MaxWalkSpeed, Speed > 1. ? VelocityCm.X/Speed : 1.,
				!Movement->GetCurrentAcceleration().IsNearlyZero(1.), Walker->RunOutToGoCm() };
			PilotTravel.PreviousFacing = Facing;
			PilotTravel.PreviousOrigin = Support.GetLocation();
			PilotTravel.Deck = Deck;
			PilotTravel.bGrounded = !Owner.bInAir;
			SmartParams.bPlayerStride = true;
			static const bool bLegacyBraking = FParse::Param(FCommandLine::Get(),TEXT("LegacyBraking"));
			SmartParams.bReturnToRest = !bLegacyBraking && !Owner.bInAir;
			if (!bContinuous) { PilotTravel.Grade = {}; }
			const USkeletalMeshComponent* Mesh = Owner.GetSkelMeshComponent();
			if (Mesh && PilotTravel.bGrounded && Owner.Bridge.LayerSpec.bAllowFootLockIK)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SpacePlayerFooting);
				const SpaceGround::FFlight Flight = bStableFooting && bContinuous && FMath::Abs(PilotTravel.Frame.Yaw)<.07
					? PilotTravel.Footing.Surface.ContinueFlight(Step.X,Step.Y) : SpaceGround::FFlight{};
				PilotTravel.Footing.bStable = bStableFooting;
				PilotTravel.Footing.bForward = PilotTravel.Frame.Forward>.86;
				PilotTravel.Footing.Sample(*Walker,Mesh->GetComponentTransform(),Flight);
				const auto& Ground = PilotTravel.Footing.Surface;
				SmartParams.bLevelWalk = SmartParams.bMeasureToeSpeed && bContinuous
					&& PilotTravel.Frame.Forward>.91 && Speed>60. && FMath::Abs(PilotTravel.Frame.Yaw)<.067
					&& (!Ground.Valid || (!Ground.Stairs() && FMath::Abs(Ground.MotionGrade())<.12));
				if (Ground.Valid)
				{
					const double Across = Ground.Stairs() ? -Ground.Edges[0].Lateral*Ground.MotionGrade()
						: Ground.Samples[SpaceGround::FProfile::Radius].XGrade;
					Owner.FootingFrame = GFrameCounter;
					Owner.FootingCenterCm = Ground.Center;
					Owner.FootingRiseCmPerSec = Ground.MotionGrade()*VelocityCm.X-Across*VelocityCm.Y;
				}
				PilotTravel.Grade.Advance(PilotTravel.Footing.Surface,StepDt,PilotTravel.Frame.Forward,Speed);
				PilotTravel.Footing.Source = {};
				if (PilotTravel.Footing.Surface.Valid || PilotTravel.Grade.Blend!=0.)
				{
					SmartParams.Ground = &PilotTravel.Footing;
				}
			}
			else { PilotTravel.Grade = {}; PilotTravel.Footing = {}; }
			return true;
		}

		SpaceResidentStride::FSurvey ResidentSurvey;
		SpaceResidentStride::FMotion ResidentMotion;
		SpaceResidentStride::FWalk ResidentWalk;
		uint64 LastResidentFrame = 0;

		// A pedestrian's capsule is advanced directly by the route, not by
		// CharacterMovement. Read the resulting path in scaled body space.
		// Keep the rest of the locomotion stack (including the late ankle,
		// support and balance solves) identical to the local character.
		bool ReadResidentTravel(USpaceAnimInstance& Owner,double Dt,FVector2D& Velocity)
		{
			const ASpaceNpc* Walker = Cast<ASpaceNpc>(Owner.GetOwningActor());
			const USkeletalMeshComponent* Mesh = Owner.GetSkelMeshComponent();
			const bool bFollowing = PilotTravel.bGrounded && LastResidentFrame+1==GFrameCounter;
			// What is in the hands does not change what the feet do, and a deck is a floor like any other. Those with
			// a tablet or a crate, and everyone aboard, were on the old walk, whose stride did not fit the ground they
			// covered: both boots slid, both were taken for swinging, and they walked on air.
			static const bool bPriorHands = FParse::Param(FCommandLine::Get(),TEXT("PriorCarryWalk"));
			const bool bLoadOnly = !bPriorHands && SmartParams.CombatEval.bIsCrateCarry;
			const bool bHandsFull = bPriorHands && !Owner.Bridge.HeldPropId.IsNone();
			const bool bOldDeck = bPriorHands && Walker && Walker->ShipAboard();
			if (!Walker || !Mesh || Owner.Bridge.ViewerDistanceCm>(bFollowing ? 1620.f : 1280.f)
				|| !bMetaHumanActive || bTraversalActiveProxy || ShipErgonomicProxy.bActive
				|| bInSmartObject || bIsDeadProxy || Ride.bOn || (SmartParams.CombatEval.bCombatOrCarryActive && !bLoadOnly)
				|| Owner.GetEffectiveStance()!=ESpaceStance::Unarmed || Owner.HasMeleeMocapBase()
				|| Owner.bInAir || !Owner.Bridge.LayerSpec.bAllowFootLockIK || bHandsFull
				|| Walker->IsRemotePosePaused() || bOldDeck || Walker->OnFlightDeck() || Dt<=0.)
			{
				if (PilotTravel.bGrounded)
				{
					PilotTravel={};
					ResidentMotion={};
					ResidentSurvey={};
				}
				Owner.Corner={};
				Owner.Stepping.bCan=false;
				return false;
			}
			Owner.Stepping.bCan=CarriesOn() && !bLoadOnly;

			if (!bFollowing && SpaceResidentStride::IndividualWalks())
			{
				ResidentWalk=SpaceResidentStride::FWalk::Choose(Walker->GaitSeed());
				const int32 Mine=SpaceWalks::Choose(Walker->GetUniqueID(),Walker->GaitSeed(),Walker->GetActorLocation(),Walker->GetWorld()->GetTimeSeconds());
				if (Mine>=0) { ResidentWalk.LongStep=SpaceWalks::Kind(Mine).bLong; }
				// (They walk so from far off already: no arms that dive into the pockets as they come near.)
				if (SpaceWalks::Clip(Mine))
				{
					if (HandsWanted(Walker,Daily.bOn,!Owner.Bridge.HeldPropId.IsNone())) { ResidentWalk.HandsFree=0.; }
					ResidentWalk.Own=Mine; ResidentWalk.Kind=ResidentWalk.HandsFree>0. ? Mine : SpaceWalks::WithHandsFull(Mine); ResidentWalk.Blend=1.;
				}
				else if (Mine>=0 && ResidentWalk.LongStep) { ResidentWalk.Blend=1.; }
			}
			else if (ResidentWalk.Kind>=0) { SpaceWalks::Here(Walker->GetUniqueID(),Walker->GetActorLocation(),Walker->GetWorld()->GetTimeSeconds()); }
			LastResidentFrame = GFrameCounter;
			const FTransform& Support = SmartParams.MeshInSupport;
			const FVector Facing = Support.GetUnitAxis(EAxis::Y);
			const FVector& Prev = PilotTravel.PreviousFacing;
			// (Who only makes room goes on standing: FSpaceBodySteps::Over.)
			const FVector Step = Support.InverseTransformVector(Support.GetLocation()-PilotTravel.PreviousOrigin-Owner.OverWent);
			if (Owner.OverFrame && GFrameCounter-Owner.OverFrame<5) { Velocity=FVector2D::ZeroVector; }
			Owner.OverWent=FVector::ZeroVector;
			const double Yaw = bFollowing ? FMath::Atan2((Prev^Facing).Dot(Support.GetUnitAxis(EAxis::Z)),Prev.Dot(Facing)) : 0.;
			const double Scale = FMath::Max(.5,FMath::Abs(Support.GetScale3D().Y));
			static const bool bStops = SpaceResidentStride::bStopsThrough = !FParse::Param(FCommandLine::Get(), TEXT("PriorStopCut"));
			static const bool bSoft = SpaceDaily::bSoftReach = !FParse::Param(FCommandLine::Get(), TEXT("PriorSoftReach"));
			const bool bContinuous = ResidentMotion.Advance(Dt,Step.X,Step.Y,Step.Z,Yaw,
				100.*Velocity.X/Scale,100.*Velocity.Y/Scale,bFollowing);
			Velocity=FVector2D(ResidentMotion.ForwardCm,ResidentMotion.RightCm)*.01;
			PilotTravel.Frame=ResidentMotion.Frame;
			Owner.Little.Advance(Dt, Owner.RoundFrame+2>=GFrameCounter ? Owner.RoundLeft : -1., Yaw/Dt);
			PilotTravel.Frame.FeetStay=Owner.Little.Small();
			Owner.StoodFor=PilotTravel.Frame.Speed>25. ? 0. : FMath::Min(Owner.StoodFor+Dt,9.);
			if (Owner.Little.Known()) { PilotTravel.Frame.StopHolds=SpaceBody::FLittle::Stood; }
			SmartParams.HipsGive=Owner.Little.Small() ? SpaceBody::FLittle::Little : 0.;
			PilotTravel.PreviousFacing=Facing;
			PilotTravel.PreviousOrigin=Support.GetLocation();
			PilotTravel.bGrounded=true;
			if (!bContinuous)
			{
				PilotTravel.State={};
				PilotTravel.State.Left=ResidentWalk.Left;
				PilotTravel.Grade={};
			}
			if (SmartParams.ContactDeltaSeconds>0.)
			{
				SmartParams.ContactDeltaSeconds = bContinuous ? PilotTravel.Frame.Dt : 0.;
			}
			SmartParams.bPlayerStride=SmartParams.bResidentStride=true;
			SmartParams.bReturnToRest=true;
			auto& Footing=PilotTravel.Footing;
			Footing.bStable=true;
			Footing.bForward=PilotTravel.Frame.Forward>.86;
			if (ResidentSurvey.Probe(Dt,Step.Size2D(),Step.Z,Yaw,bContinuous))
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SpaceResidentFooting);
				const auto Flight = bContinuous && FMath::Abs(Yaw)<.07
					? Footing.Surface.ContinueFlight(Step.X,Step.Y) : SpaceGround::FFlight{};
				Footing.Sample(*Walker,Mesh->GetComponentTransform(),Flight,&ResidentSurvey);
			}
			const auto& Ground = Footing.Surface;
			if (SpaceStairs::On() && Ground.Stairs())
			{
				Owner.FlightFrame=GFrameCounter;
				Owner.FlightPaceCm=Scale*SpaceGround::FGrade::Pace(Ground,double(Walker->GaitSeed()*2654435769u>>16)/32767.5-1.);
			}
			if (Ground.Valid)
			{
				const double Across = Ground.Stairs() ? -Ground.Edges[0].Lateral*Ground.MotionGrade() : Ground.Bank(0.);
				Owner.FootingFrame=GFrameCounter;
				Owner.FootingCenterCm=Scale*Ground.Center;
				Owner.FootingRiseCmPerSec=Scale*(Ground.MotionGrade()*ResidentMotion.ForwardCm-Across*ResidentMotion.RightCm);
			}
			PilotTravel.Grade.Advance(Ground,PilotTravel.Frame.Dt,PilotTravel.Frame.Forward,PilotTravel.Frame.Speed,true);
			const auto& Floor = Ground.Samples[SpaceGround::FProfile::Radius];
			const bool bRollingOff = ResidentSurvey.OnLanding(Ground,Dt,bContinuous);
			Footing.bLanding = bRollingOff || (!Ground.Valid && PilotTravel.Grade.On()
				&& Floor.Hit && Floor.Flat() && FMath::Abs(Floor.Z)<1.);
			Footing.Source={};
			if (Ground.Valid || PilotTravel.Grade.On() || Footing.bLanding) { SmartParams.Ground=&Footing; }
			else if (bContinuous && ResidentSurvey.Support==SpaceResidentStride::ESupport::Level)
			{
				SmartParams.bLevelWalk=ResidentMotion.WalkingForward();
			}
			if (bContinuous && Owner.bLocalAttention && SpaceAttention::WalkingTurns() && !Ground.Stairs() && !Owner.Stepping.On())
			{
				Owner.Corner.Advance(Dt,Yaw,ResidentMotion.ForwardCm,ResidentMotion.RightCm);
				if (Owner.Corner.Active())
				{
					SmartParams.WalkBank=static_cast<float>(Owner.Corner.Bank);
					SmartParams.WalkTwist=static_cast<float>(Owner.Corner.Shoulders);
				}
			}
			else { Owner.Corner={}; }
			return true;
		}

		// UE calls PreUpdate before NativeUpdateAnimation. Republish the
		// completed samples while still on the game thread.
		void PublishPilotPose(const USpaceAnimInstance& Owner)
		{
			Base = Owner.BaseSamples;
			Additive = Owner.AdditiveSamples;
			UpperBody = Owner.UpperBodySample;
			IdleBreak = Owner.IdleBreakSample;
			DampedYaw = Owner.DampedLookYawRad;
			DampedPitch = Owner.DampedLookPitchRad;
			ActiveDatabase = Owner.GetActiveMotionMatchingDatabase();
			DesiredTrajectoryCharLocal = Owner.GetMotionMatchingTrajectory();
			DesiredVelLocalCm = Owner.GetDesiredGroundVelLocalCm();
			bInAirProxy = SmartParams.bInAir = Owner.bInAir;
			SmartParams.GroundSpeedCm = Owner.BpGroundSpeedCmPerSec;
			SmartParams.bBlendingGaits = Owner.IsBlendingGaits() || Owner.StandsAsCaptured();
			SmartParams.bHasCrouchMocapBase = Owner.HasCrouchMocapBase();
			SmartParams.bHasSeatedMocapBase = Owner.HasSeatedMocapBase();
			SmartParams.EffectiveStance = Owner.GetEffectiveStance();
			SmartParams.bEnableFootLock = Owner.bBpEnableFootLock;
			SmartParams.LeftFootOffsetCm = Owner.BpLeftFootOffsetCm;
			SmartParams.RightFootOffsetCm = Owner.BpRightFootOffsetCm;
			if (Owner.Bench.Active && Owner.Bridge.bInSmartObjectSlot && !Owner.IsShipErgonomicPoseActive())
			{
				SmartParams.PilotSitting = static_cast<float>(Owner.Bench.Contact);
				SmartParams.BenchFootRest = static_cast<float>(Owner.Bench.FootRest);
				SmartParams.BenchFeet = Owner.Bench.Feet;
				SmartParams.HandIKAlpha *= SmartParams.PilotSitting;
				SmartParams.SeatPelvisOffsetZ = Owner.SeatPelvisOffsetZ*SmartParams.PilotSitting;
				SmartParams.bHasTargetSeatedPelvisZ = Owner.bHasTargetSeatedPelvisZ;
				SmartParams.TargetSeatedPelvisZCm = Owner.TargetSeatedPelvisZCm;
				SmartParams.TargetSeatSurfaceZCm = Owner.TargetSeatSurfaceZCm;
			}
			if (const USkeletalMeshComponent* Body = Owner.GetSkelMeshComponent())
			{
				const FTransform& Mesh = Body->GetComponentTransform();
				SmartParams.LeftFootNormalComp = Mesh.InverseTransformVectorNoScale(Owner.GetLeftFootGroundNormalWorld());
				SmartParams.RightFootNormalComp = Mesh.InverseTransformVectorNoScale(Owner.GetRightFootGroundNormalWorld());
			}
		}

		explicit FSpaceAnimProxy(UAnimInstance* Instance)
			: FAnimInstanceProxy(Instance)
		{
			PoseHistory.Initialize_AnyThread(8, 0.05f);
		}

		virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override
		{
			FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
			USpaceAnimInstance* Owner = CastChecked<USpaceAnimInstance>(InAnimInstance);
			OwnerAnimObject = Owner;
			DeltaSeconds = ByTheClock(DeltaSeconds, (InAnimInstance->GetWorld() ? InAnimInstance->GetWorld()->GetTimeSeconds() : 0.)-LookedAt, Owner->bIsPlayerControlled);
			LastDeltaSeconds = FMath::Clamp(DeltaSeconds, 0.0f, 0.05f);
			TrueDeltaSeconds = FMath::Clamp(DeltaSeconds, 0.f, .35f); // (somebody far off is only looked at every few frames)
			{
				const double AtSeconds = InAnimInstance->GetWorld() ? InAnimInstance->GetWorld()->GetTimeSeconds() : 0.;
				if (AtSeconds-LookedAt > .8) { Looks = 0; }
				{ const USkeletalMeshComponent* Drawn = InAnimInstance->GetSkelMeshComponent(); BodyLast.bLoose = Drawn && Drawn->IsAnySimulatingPhysics(); } // (the tape and the net both ask)
				LookedAt = NowSeconds = AtSeconds;
				// What to play is chosen after this, for the next frame. Somebody just come into sight has nothing chosen yet, or something from
				// long ago: people at a table were shown standing, sunk to the height of the seat, for one frame. So it is chosen here once more.
				static const bool bPriorLate = FParse::Param(FCommandLine::Get(), TEXT("PriorLateChoice"));
				if (DeltaSeconds > 0.f)
				{
					if (!bPriorLate && !Owner->bIsPlayerControlled && AtSeconds-ChosenAt > .8) { Owner->NativeUpdateAnimation(0.f); }
					ChosenAt = AtSeconds;
				}
			}
			Base = Owner->BaseSamples;
			Additive = Owner->AdditiveSamples;
			UpperBody = Owner->UpperBodySample;
			IdleBreak = Owner->IdleBreakSample;
			Ride = Owner->Ride;
			if (LooseSerial != Owner->LooseSerial) { LooseSerial = Owner->LooseSerial; LooseLocal = Owner->LooseLocal; LooseHips = Owner->LooseHips; }
			HeadYaw = Owner->HeadYawRad;
			HeadPitch = Owner->HeadPitchRad;
			bMetaHumanActive = Owner->Bridge.bMetaHumanPipelineActive;
			bSealedHardSuit = Owner->bSealedHardSuitOptIn;
			bInSmartObject = Owner->Bridge.bInSmartObjectSlot;
			bHasLookTarget = Owner->Bridge.bHasLookAtTarget || Owner->bLocalAttention
				|| (Owner->IsShipErgonomicPoseActive() && !Owner->bIsPlayerControlled);
			bInAirProxy = Owner->bInAir;
			bIsDeadProxy = Owner->IsDeathPoseActive();
			bMeleeStrikeOverride = Owner->HasMeleeMocapBase() && (Owner->BpMeleeStrikeAlpha > 0.01f);
			DampedYaw = Owner->DampedLookYawRad;
			// (Only what the head has not been turned to by something else.)
			TurnAhead = Owner->TurnAheadRad > 0.f ? FMath::Max(0.f, Owner->TurnAheadRad-FMath::Max(0.f, DampedYaw)) : FMath::Min(0.f, Owner->TurnAheadRad-FMath::Min(0.f, DampedYaw));
			DampedPitch = Owner->DampedLookPitchRad;
			SpeechCue = SpaceSpeech::Follow(SpeechCue, Owner->Bridge.SpeechCue, DeltaSeconds);
			// PreUpdate can see a new claim one frame before the next sample
			// is built. Drop the carried stroke before solving a new contact.
			if (UpperBody.Hands != SpaceSpeech::EHands::Legacy &&
				(!SpeechCue.bHandsFree || !SpaceSpeech::FitsPosture(UpperBody.Hands, bInSmartObject)
					|| bInAirProxy || bIsDeadProxy || Owner->IsShipErgonomicPoseActive()))
			{
				UpperBody = {};
			}
			RestingPosture = FMath::FInterpTo(RestingPosture, Owner->Bridge.bStandingAtRest ? .84f : 0.f,
				FMath::Min(.1f, DeltaSeconds), Owner->Bridge.bStandingAtRest ? 4.5f : 9.f);
			Breathing = Owner->Bridge.Respiration.Pose;
			DialogueAttention = FMath::FInterpTo(DialogueAttention, Owner->Bridge.Attention,
				FMath::Min(0.1f, DeltaSeconds), 9.f);
			ActiveDatabase = Owner->GetActiveMotionMatchingDatabase();
			DesiredTrajectoryCharLocal = Owner->GetMotionMatchingTrajectory();
			DesiredVelLocalCm = Owner->GetDesiredGroundVelLocalCm();

			if (!bProxyClockSeeded)
			{
				bProxyClockSeeded = true;
				ProxyClockSec = Owner->GetInitialPhaseOffsetSec();
			}

			// Sync latest Motion Matching telemetry onto Owner on the Game Thread.
			Owner->SyncMotionMatchingTelemetryFromProxy(
				bProxyMotionMatchingActive,
				ProxyMatchedDatabaseName,
				ProxyMatchedClipName,
				ProxyLastPoseCost,
				ProxySearchCount);

			SmartParams = FSmartObjectPoseParams();
			Owner->BarrelOffDeg = static_cast<float>(FMath::RadiansToDegrees(FMath::Abs(BodyLast.Hold.Swung.At)));
			Owner->HipsThere = static_cast<float>(BodyLast.Sink.There());
			BodyLast.Over = Owner->OverFrame+1 >= GFrameCounter ? Owner->OverLeft : FVector::ZeroVector;
			BodyLast.Who = Owner->GetOwningActor() ? Owner->GetOwningActor()->GetUniqueID() : 0u;
			if (const ASpaceNpc* Someone = Cast<ASpaceNpc>(Owner->GetOwningActor())) { BodyLast.Self = Someone->GaitSeed() ? Someone->GaitSeed() : 1u; }
			Shoulders.Capture(Owner->GetSkelMeshComponent(),bMetaHumanActive,
				Owner->bIsPlayerControlled ? FName() : Owner->Bridge.HeldPropId);
			SmartParams.bMetaHumanActive = Owner->Bridge.bMetaHumanPipelineActive;
			SmartParams.bInSmartObject = Owner->Bridge.bInSmartObjectSlot;
			SmartParams.bHasSeatHipTarget = Owner->Bridge.bHasSeatHipTarget;
			SmartParams.ActiveSlotKind = Owner->Bridge.ActiveSlotKind;
			SmartParams.Overlay = Owner->Bridge.LayerSpec.Overlay;
			SmartParams.Gesture = Owner->Bridge.Gesture;
			SmartParams.bIsSpeaking = Owner->Bridge.bIsSpeaking;
			static const bool bLegacyHandSwing = FParse::Param(FCommandLine::Get(),TEXT("LegacyHandSwing"));
			if (!bLegacyHandSwing && SmartParams.bMetaHumanActive && !Owner->bConversingGesture)
			{
				SmartParams.FreeHandWeight = Owner->bIsPlayerControlled ? 1.f
					: 1.f-FMath::SmoothStep(285.f,560.f,Owner->Bridge.ViewerDistanceCm);
			}
			bCaptainProxy = Owner->bIsPlayerControlled;
			SmartParams.HandIKAlpha = FMath::Clamp(Owner->Bridge.HandIKAlpha, 0.0f, 1.0f);
			if (Owner->bLocalAttention && !bInSmartObject && !bInAirProxy && !bIsDeadProxy
				&& Owner->Bridge.HeldPropId.IsNone() && Owner->Bridge.GreetingSecondsLeft<=0.f
				&& SmartParams.HandIKAlpha<.001f && Owner->LeftHandIKAlpha<.001f
				&& !Owner->IsShipErgonomicPoseActive() && !Owner->FieldKit.Active)
			{
				SmartParams.Standing=Owner->WeightShift.Pose;
			}
			SmartParams.GroundSpeedCm = Owner->BpGroundSpeedCmPerSec;
			SmartParams.LeftFootOffsetCm = Owner->BpLeftFootOffsetCm;
			SmartParams.RightFootOffsetCm = Owner->BpRightFootOffsetCm;
			SmartParams.CombatEval = USpaceAnimInstance::ComputeCombatOverlayWeights(Owner->Bridge);
			SmartParams.CoverPeekMode = Owner->Bridge.CoverPeekMode;
			SmartParams.CoverPeekBlendAlpha = Owner->BpCoverPeekBlendAlpha;
			SmartParams.CoverPeekOffsetLocalCm = Owner->BpCoverPeekOffsetLocalCm;
			SmartParams.CoverPelvisDropCm = Owner->GetSmoothedCoverPelvisDropCm();
			SmartParams.RecoilKickbackCm = Owner->BpRecoilKickbackCm;
			SmartParams.RecoilPitchDeg = Owner->BpRecoilPitchDeg;
			SmartParams.MeleeActionCount = Owner->BpMeleeActionCount;
			SmartParams.MeleeStrikeAlpha = Owner->BpMeleeStrikeAlpha;
			SmartParams.bHasSeatedMocapBase = Owner->HasSeatedMocapBase();
			SmartParams.bHasCrouchMocapBase = Owner->HasCrouchMocapBase();
			SmartParams.bBlendingGaits = Owner->IsBlendingGaits() || Owner->IsAtWork() || Owner->StandsAsCaptured();
			SmartParams.bHasMeleeMocapBase = Owner->HasMeleeMocapBase();
			SmartParams.bHasArmedMocapBase = Owner->HasArmedMocapBase();
			SmartParams.LeftHandIKAlpha = FMath::Clamp(Owner->LeftHandIKAlpha, 0.0f, 1.0f);
			SmartParams.SeatPelvisOffsetZ = FMath::Clamp(Owner->SeatPelvisOffsetZ, -30.0f, 35.0f);
			SmartParams.PilotSitting = Owner->IsShipErgonomicPoseActive() ? Owner->PilotChair.Sitting : 1.f;
			SmartParams.SeatPelvisOffsetZ *= SmartParams.PilotSitting;
			SmartParams.bHasTargetSeatedPelvisZ = Owner->bHasTargetSeatedPelvisZ;
			SmartParams.TargetSeatedPelvisZCm = Owner->TargetSeatedPelvisZCm;
			SmartParams.TargetSeatSurfaceZCm = Owner->TargetSeatSurfaceZCm;
			SmartParams.bInAir = Owner->bInAir;
			SmartParams.bEnableFootLock = Owner->bBpEnableFootLock;
			SmartParams.HeldPropId = Owner->Bridge.HeldPropId;
			SmartParams.CupMotion = Owner->Bridge.CupMotion;
			SmartParams.Checkout = Owner->Bridge.Checkout;
			SmartParams.GreetingSecondsLeft = Owner->Bridge.GreetingSecondsLeft;
			SmartParams.RoundHand=Owner->Bridge.RoundHand;
			SmartParams.Table = Owner->Bridge.Table;
			{
				// At a bench or a counter with no service of its own going on: work of their own devising.
				static const bool bPriorBench = FParse::Param(FCommandLine::Get(), TEXT("PriorBench"));
				const FSpaceNpcAnimBridgeState& Now = Owner->Bridge;
				const FName Kind = Now.ActiveSlotKind;
				const bool bAt = !bPriorBench && bMetaHumanActive && !bIsDeadProxy && !Owner->bIsPlayerControlled && Now.bInSmartObjectSlot
					&& !Now.Checkout.Active && !Now.Table.Active && !Now.RoundHand.Active && !Owner->IsAtWork() && !Owner->IsShipErgonomicPoseActive()
					&& !(Owner->Daily && (Kind == SpaceNpcSlotIds::StandKioskBrowse() || Kind == SpaceNpcSlotIds::StandVendorCounter()));
				const SpaceBenchWork::EPlace Place = !bAt ? SpaceBenchWork::EPlace::None
					: Kind == SpaceNpcSlotIds::StandWorkbenchRepair() ? SpaceBenchWork::EPlace::Bench
					: Kind == SpaceNpcSlotIds::StandConsoleOperate() ? SpaceBenchWork::EPlace::Console
					: Kind == SpaceNpcSlotIds::StandKioskBrowse() ? SpaceBenchWork::EPlace::Kiosk
					: Kind == SpaceNpcSlotIds::StandVendorCounter() ? SpaceBenchWork::EPlace::Counter : SpaceBenchWork::EPlace::None;
				const bool bHeard = Now.bIsSpeaking || Now.bSpeakingToPlayer || Now.bInStreetTalk || Now.GreetingSecondsLeft > 0.f;
				const uint32 Who = GetTypeHash(Owner->GetInitialPhaseOffsetSec());
				BenchWork.Advance(DeltaSeconds, Place, Who, bHeard);
				SmartParams.Work = BenchWork.Now();
				// Down on a knee, or huddled. Each gets up before the other begins, and anyone who
				// has to be somewhere gets up a good deal faster than they got down.
				const bool bBody = bMetaHumanActive && !bIsDeadProxy && !Owner->bIsPlayerControlled;
				const bool bGoing = Owner->BpGroundSpeedCmPerSec > 25.f;
				// (Knocked down from a knee they came up again minutes later and were on it for one frame, hips and all.)
				static const bool bPriorKneeLaid = FParse::Param(FCommandLine::Get(), TEXT("PriorKneeLaid"));
				const bool bLain = !bPriorKneeLaid && Owner->Ride.bOn && Owner->Ride.bThrown;
				static const bool bPriorRushed = FParse::Param(FCommandLine::Get(), TEXT("PriorRushedYield"));
				const bool bKneelNow = bBody && !bLain && (Owner->bKneelToJob || (Owner->bYielding && (bPriorRushed || YieldFor > 1.15 || Kneeling > 0.f))) && !bGoing, bHuddleNow = bBody && !bLain && Owner->bHuddled && !bGoing;
				if (!bBody || bLain) { Kneeling = Huddling = 0.f; }
				// (A body made anew stood in the first frame and went down again: somebody cowering for a minute shot up and huddled four times over.)
				static const bool bPriorDownAnew = FParse::Param(FCommandLine::Get(), TEXT("PriorDownAnew"));
				if (!bPriorDownAnew && Looks < 1 && bBody) { Kneeling = bKneelNow && !bHuddleNow ? 1.f : 0.f; Huddling = bHuddleNow ? 1.f : 0.f; Yielding = Clasping = bBody && Owner->bYielding ? 1.f : 0.f; YieldFor = Yielding > 0.f ? 5. : 0.; }
				Kneeling = FMath::FInterpConstantTo(Kneeling, bKneelNow && Huddling <= 0.f ? 1.f : 0.f, DeltaSeconds, bGoing || bHuddleNow ? 1.f/.55f : 1.f/1.5f);
				Huddling = FMath::FInterpConstantTo(Huddling, bHuddleNow && Kneeling <= 0.f ? 1.f : 0.f, DeltaSeconds, bHuddleNow ? 1.f/.62f : 1.f/(bGoing ? .45f : .9f));
				Yielding = bBody ? FMath::FInterpConstantTo(Yielding, Owner->bYielding ? 1.f : 0.f, DeltaSeconds, 1.f/.8f) : 0.f;
				YieldFor = Yielding > 0.f ? YieldFor+DeltaSeconds : 0.;
				YieldPhase = (Who%97u)*.13;
				// (Weapon down, up, hands behind the head and onto the knees in one go took them a second and a bit: a drill, not somebody who has had enough.)
				Clasping = bPriorRushed ? 1.f : FMath::FInterpConstantTo(Clasping, bBody && Owner->bYielding && YieldFor > 1.3+.12*(Who%5u) ? 1.f : 0.f, DeltaSeconds, 1.f/.7f);
				{
					const bool bSat = SmartParams.bHasSeatedMocapBase || Owner->IsShipErgonomicPoseActive()
						|| (Now.bInSmartObjectSlot && (Now.bHasSeatHipTarget || IsSeatedSlotKind(Now.ActiveSlotKind)));
					Sea = bBody ? Owner->Sea : SpaceSeaLegs::FPose{};
					SeaStanding = FMath::FInterpConstantTo(SeaStanding, !bSat && !bGoing && Kneeling <= 0.f && Huddling <= 0.f ? 1.f : 0.f, DeltaSeconds, 4.f);
					SeaHands = bSat || BenchWork.Now().On() || Owner->Panel.Touch.Weight > .001 ? ESeaHands::AtWork
						: Now.HeldPropId != NAME_None || Owner->Tablet.bHeld || Yielding > 0.f ? ESeaHands::Holding : ESeaHands::Free;
				}
				FloorWork.Advance(DeltaSeconds, Kneeling > 0.f && Yielding <= 0.f ? SpaceBenchWork::EPlace::Floor : SpaceBenchWork::EPlace::None, Who+77u, bHeard);
			}
			SmartParams.EffectiveStance = Owner->GetEffectiveStance();
			SmartParams.UpperBodySuppressWeaponIKAlpha = FMath::Clamp(Owner->GetUpperBodyWeaponIKSuppressAlpha(), 0.0f, 1.0f);

			// Sync Division Tactical Cover snapshot state into proxy & pose params.
			SmartParams.bDivisionCoverActive = Owner->IsDivisionCoverSnapshotActive();
			if (SmartParams.bDivisionCoverActive)
			{
				const FSpaceCoverAnimSnapshot& DivSnap = Owner->GetDivisionCoverSnapshot();
				SmartParams.DivisionCoverPeekAlpha = FMath::Clamp(DivSnap.PeekAlpha, 0.0f, 1.0f);
				SmartParams.DivisionCoverCrouchAlpha = FMath::Clamp(DivSnap.CrouchAlpha, 0.0f, 1.0f);
				SmartParams.DivisionCoverBlindFireAlpha = FMath::Clamp(DivSnap.BlindFireAlpha, 0.0f, 1.0f);
				SmartParams.bDivisionBackFlushToWall = DivSnap.bBackFlushToWall;
				SmartParams.DivisionCoverFacingShoulder = DivSnap.FacingShoulder;
			}

			// Sync GASP Obstacle Traversal snapshot state & active clip into proxy.
			const FSpaceTraversalAnimSnapshot& TravSnap = Owner->GetTraversalSnapshot();
			bTraversalActiveProxy = TravSnap.bActive;
			SmartParams.bTraversalActive = bTraversalActiveProxy;
			TraversalClipProxy = bTraversalActiveProxy ? Owner->GetActiveTraversalClip() : nullptr;
			TraversalActionProxy = TravSnap.Action;
			TraversalClipTimeSecProxy = TravSnap.ClipPlayTimeSec;
			TraversalNormalizedTimeProxy = FMath::Clamp(TravSnap.NormalizedProgress, 0.0f, 1.0f);
			TraversalWarpAlphaProxy = FMath::Clamp(TravSnap.WarpAlpha, 0.0f, 1.0f);
			TraversalHandPlantIKAlphaProxy = FMath::Clamp(TravSnap.HandPlantIKAlpha, 0.0f, 1.0f);
			bHasTraversalHandPlantComp = false;

			// Sync Ship Ergonomic pose target into proxy (supports both World Space and Station-Local Deck Space).
			ShipErgonomicProxy = FShipErgonomicProxyParams();
			ShipErgonomicProxy.bActive = Owner->IsShipErgonomicPoseActive();
			SmartParams.bShipErgonomicActive = ShipErgonomicProxy.bActive;
			if (ShipErgonomicProxy.bActive)
			{
				const FSpaceShipErgonomicPoseTarget& ShipPose = Owner->GetShipErgonomicPose();
				ShipErgonomicProxy.Mode = ShipPose.Mode;
				ShipErgonomicProxy.bPalmFrames = ShipPose.bPalmFrames;
				ShipErgonomicProxy.bPassenger = Owner->PilotChair.bPassenger;
				ShipErgonomicProxy.bTransfer = Owner->PilotChair.bTransfer;
				ShipErgonomicProxy.TransferStance = static_cast<float>(wyvern::transfer::Stance(
					Owner->PilotChair.bRising, Owner->PilotChair.Seconds, Owner->PilotChair.Sitting));
				ShipErgonomicProxy.TransferSeated = Owner->PilotChair.Sitting;
				ShipErgonomicProxy.Armrest[0] = Owner->PilotChair.Armrest[0];
				ShipErgonomicProxy.Armrest[1] = Owner->PilotChair.Armrest[1];
				ShipErgonomicProxy.ThumbPress = FVector2D(ShipPose.LeftThumbPress,ShipPose.RightThumbPress);
				ShipErgonomicProxy.GripAmount[0] = Owner->PilotChair.Grasp[0];
				ShipErgonomicProxy.GripAmount[1] = Owner->PilotChair.Grasp[1];
				ShipErgonomicProxy.LeftReach = ShipPose.LeftMfdReachAlpha;
				ShipErgonomicProxy.RightReach = ShipPose.RightMfdReachAlpha;
				ShipErgonomicProxy.RightHandWeight = FMath::Clamp(ShipPose.RightHandTarget.Weight, 0.0f, 1.0f);
				ShipErgonomicProxy.LeftHandWeight = FMath::Clamp(ShipPose.LeftHandTarget.Weight, 0.0f, 1.0f);
				ShipErgonomicProxy.LeftFootWeight = FMath::Clamp(ShipPose.LeftFootTarget.Weight, 0.0f, 1.0f);
				ShipErgonomicProxy.RightFootWeight = FMath::Clamp(ShipPose.RightFootTarget.Weight, 0.0f, 1.0f);
				ShipErgonomicProxy.SpineBreathPitchDeg = Owner->bIsPlayerControlled ? (ShipPose.SpineBreathPitchDeg * 0.35f) : ShipPose.SpineBreathPitchDeg;
				ShipErgonomicProxy.SpineCounterLeanRollDeg = Owner->bIsPlayerControlled ? (ShipPose.SpineCounterLeanRollDeg * 0.45f) : ShipPose.SpineCounterLeanRollDeg;
				ShipErgonomicProxy.HeadTiltOffset = ShipPose.HeadTiltOffset;
				ShipErgonomicProxy.bSuppressHeadTilt = Owner->bIsPlayerControlled;
				ShipErgonomicProxy.LeftHandGripPreset = ShipPose.LeftHandGripPreset;
				ShipErgonomicProxy.RightHandGripPreset = ShipPose.RightHandGripPreset;
			}

			ProxyClockSec += LastDeltaSeconds;
			SmartParams.IdlePhaseSec = ProxyClockSec;
			if (Owner->BpGroundSpeedCmPerSec > 8.0f)
			{
				const float StepFreqHz = FMath::Clamp(Owner->BpGroundSpeedCmPerSec / 145.0f, 0.55f, 1.75f);
				ProxyStridePhase = FMath::Frac(ProxyStridePhase + LastDeltaSeconds * StepFreqHz);
			}
			SmartParams.StridePhase = ProxyStridePhase;

			const USkeletalMeshComponent* SkelComp = Cast<USkeletalMeshComponent>(Owner->GetOuter());
			if (SkelComp != nullptr)
			{
				CacheServiceGrip(SmartParams, SkelComp);
				const FTransform CompToWorld = SkelComp->GetComponentTransform();
				if (SmartParams.RoundHand.Active)
				{
					SmartParams.ToPartner=CompToWorld.InverseTransformVectorNoScale(Owner->Bridge.ToPartnerWorldCm);
				}
				if (ShipErgonomicProxy.bActive && Owner->PilotChair.bPassenger
					&& SmartParams.bHasSeatHipTarget && SkelComp->GetOwner())
				{
					const FVector Target = Owner->Bridge.SeatHipTargetWorldCm
						+ SkelComp->GetOwner()->GetActorForwardVector()*SpaceDayTrip::PelvisForwardCm
						+ Owner->Bridge.PlanetUpWorld*SpaceDayTrip::PelvisAboveCm;
					const FVector Local = CompToWorld.InverseTransformPosition(Target);
					if (!Local.ContainsNaN() && Local.Size2D()<65. && Local.Z>20. && Local.Z<92.)
					{
						SmartParams.PassengerPelvis = Local;
						SmartParams.bPassengerMount = true;
					}
				}
				if (Owner->Bridge.ScannerGrip > .001f && !ShipErgonomicProxy.bActive && SkelComp->GetOwner())
				{
					const FTransform Unit = Owner->Bridge.ScannerInActor * SkelComp->GetOwner()->GetActorTransform();
					SmartParams.ScannerInMesh = Unit.GetRelativeTransform(CompToWorld);
					SmartParams.ScannerGrip = Owner->Bridge.ScannerGrip;
					SmartParams.ScannerPress = Owner->Bridge.ScannerPress;
					SmartParams.ScannerDial = Owner->Bridge.ScannerDial;
					SmartParams.bOperateScanner = Owner->Bridge.bOperateScanner;
				}
				{
					const bool bTablet = Owner->Tablet.bHeld && !ShipErgonomicProxy.bActive && !bIsDeadProxy;
					TabletHold = bTablet ? FMath::FInterpConstantTo(TabletHold,1.f,DeltaSeconds,3.2f) : 0.f;
					TabletRead = FMath::FInterpConstantTo(TabletRead,bTablet && Owner->Tablet.bReading ? 1.f : 0.f,DeltaSeconds,1.35f);
					TabletGlance = FMath::FInterpTo(TabletGlance,Owner->Tablet.bAway ? 1.f : 0.f,DeltaSeconds,3.4f);
					SmartParams.TabletHold = TabletHold;
					SmartParams.TabletRead = TabletRead;
					SmartParams.TabletGlance = TabletGlance;
				}
				if (Owner->Panel.Touch.Weight>.001 && !ShipErgonomicProxy.bActive)
				{
					SmartParams.Panel = Owner->Panel;
					SmartParams.Panel.Glass = Owner->Panel.Glass.GetRelativeTransform(CompToWorld);
				}
				if (Owner->FieldKit.Active && !ShipErgonomicProxy.bActive)
				{
					SmartParams.FieldKit=Owner->FieldKit;
					const FTransform KitWorld = Owner->FieldKit.RelativeToPlayer && SkelComp->GetOwner()
						? Owner->FieldKit.CaseFrame*SkelComp->GetOwner()->GetActorTransform() : Owner->FieldKit.CaseFrame;
					SmartParams.FieldKit.CaseFrame=KitWorld.GetRelativeTransform(CompToWorld);
				}
				static const bool bNoStrideAnchors = FParse::Param(FCommandLine::Get(), TEXT("NoStrideAnchors"));
				static const bool bPriorFootContact = FParse::Param(FCommandLine::Get(), TEXT("PriorFootContact"));
				SmartParams.ContactDeltaSeconds = bNoStrideAnchors ? 0. : DeltaSeconds;
				SmartParams.bMeasureToeSpeed = !bPriorFootContact && !bNoStrideAnchors;
				static const bool bPriorToeOff=FParse::Param(FCommandLine::Get(),TEXT("PriorToeOff"));
				SmartParams.bEaseToeOff = SmartParams.bMeasureToeSpeed && !bPriorToeOff;
				const ASpaceShip* Deck = nullptr;
				if (const ASpaceCharacter* Walker = Cast<ASpaceCharacter>(SkelComp->GetOwner()))
				{
					if (Walker->IsAboard()) { Deck = Walker->ShipOf(); }
				}
				else if (const ASpaceNpc* Resident = Cast<ASpaceNpc>(SkelComp->GetOwner()))
				{
					Deck = FSpaceDailyLife::DeckOf(*Resident);
				}
				SmartParams.MeshInSupport = Deck ? CompToWorld.GetRelativeTransform(Deck->GetActorTransform()) : CompToWorld;
				if (!Owner->LeftHandIKTargetWorld.IsNearlyZero(1.0) && SmartParams.LeftHandIKAlpha > 0.01f)
				{
					SmartParams.LeftHandIKTargetCompCm = CompToWorld.InverseTransformPosition(Owner->LeftHandIKTargetWorld);
					SmartParams.bHasLeftHandIKTarget = true;
					if (!Owner->LeftHandIKRotationWorld.IsNearlyZero(1.0e-3f))
					{
						SmartParams.LeftHandIKRotComp = CompToWorld.InverseTransformRotation(Owner->LeftHandIKRotationWorld.Quaternion()).GetNormalized();
						SmartParams.bHasLeftHandIKRot = true;
					}
				}
				static const bool bPriorSupportHand = FParse::Param(FCommandLine::Get(), TEXT("PriorSupportHand"));
				SmartParams.bSupportInHandR = !bPriorSupportHand && bMetaHumanActive && !bIsDeadProxy && !ShipErgonomicProxy.bActive
					&& FindSupportInHandR(*SkelComp, SmartParams.HeldPropId, SmartParams.SupportInHandR, SmartParams.WeaponInHandR, SmartParams.ButtCm, SmartParams.SightCm);
				static const bool bPriorWeaponAim = FParse::Param(FCommandLine::Get(), TEXT("PriorWeaponAim"));
				SmartParams.bWeaponInHandR = SmartParams.bSupportInHandR && !bPriorWeaponAim;
				if (SmartParams.bWeaponInHandR) { LaidBarrel = SmartParams.WeaponInHandR.GetUnitAxis(EAxis::X); } // (kept for when they lie there with it)
				ReadDaily(Daily, bIsDeadProxy ? nullptr : Owner->Daily.Get(), CompToWorld, SmartParams.WeaponInHandR, SmartParams.bWeaponInHandR,
					Owner->BpGroundSpeedCmPerSec > 18.f, SmartParams.bHasSeatedMocapBase || (Owner->Bridge.bInSmartObjectSlot && Owner->Bridge.bHasSeatHipTarget));
				if (Owner->Daily) { for (int32 Side = 0; Side < 2; ++Side) { Owner->Daily->Short[Side] = DailyShort[Side]; Owner->Daily->Bent[Side] = DailyBent[Side]; } }
				SmartParams.bWeaponShouldered = !SmartParams.ButtCm.IsNearlyZero();
				SmartParams.AimComp = FVector::ZeroVector;
				SmartParams.bOwnEyes = false;
				SmartParams.EyeHold = 0.;
				const bool bInCover = SmartParams.Overlay == ESpaceLocomotionOverlay::CombatCoverLow
					|| SmartParams.Overlay == ESpaceLocomotionOverlay::CombatCoverHigh;
				SmartParams.bTakesAim = SmartParams.Overlay == ESpaceLocomotionOverlay::ArmedAimRifle;
				if (const ASpaceCharacter* Shooter = Cast<ASpaceCharacter>(SkelComp->GetOwner()))
				{
					SmartParams.AimComp = CompToWorld.InverseTransformVectorNoScale(Shooter->LookDirection());
					SmartParams.bOwnEyes = Shooter->ViewBlendAlpha() < .5f; SmartParams.EyesAhead = Shooter->OwnEyesAheadCm();
					SmartParams.bTakesAim |= Shooter->IsAiming();
					static const bool bPriorEyeHold = FParse::Param(FCommandLine::Get(), TEXT("PriorEyeHold"));
					FTransform Held;
					if (SmartParams.bOwnEyes && SmartParams.bWeaponInHandR && !bPriorEyeHold) { SmartParams.EyeHold = Shooter->SightedGun(SmartParams.EyeGun, Held); }
				}
				else if (!Owner->AimDirectionWorld.IsNearlyZero())
				{
					SmartParams.AimComp = CompToWorld.InverseTransformVectorNoScale(Owner->AimDirectionWorld);
					SmartParams.bTakesAim |= bInCover;
				}
				SmartParams.BodyToWorld = CompToWorld;
				SmartParams.bFighting = bMetaHumanActive && !bIsDeadProxy && !Owner->bIsPlayerControlled && GFrameCounter <= Owner->Cover.LiveFrame+2;
				if (Owner->PutFrame > 0 && GFrameCounter <= Owner->PutFrame+1) { BodyLast.Net.Drop(); BodyLast.Guard.Drop(); }
				// (Nor is anybody held by feet that were set somewhere else, or never: got up from the ground, two of fifteen were gone for a third of a second, at the middle of the world.)
				static const bool bPriorCoverHere = FParse::Param(FCommandLine::Get(), TEXT("PriorCoverHere"));
				const bool bElsewhere = !bPriorCoverHere && Owner->Cover.Weight > .001f && (FVector::Dist(Owner->Cover.Feet[0].AtCm, CompToWorld.GetLocation()) > 400. || FVector::Dist(Owner->Cover.WallCm, CompToWorld.GetLocation()) > 1500.);
				if (Owner->Cover.Weight > .001f && !bElsewhere && bMetaHumanActive && !bIsDeadProxy && !Owner->bIsPlayerControlled)
				{
					SmartParams.Cover = CoverInBody(Owner->Cover, CompToWorld);
					const FVector Plain = SmartParams.AimComp.GetSafeNormal(UE_SMALL_NUMBER, SmartParams.Cover.Aim), Held = CoverAim(SmartParams.Cover, !SmartParams.ButtCm.IsNearlyZero());
					SmartParams.AimComp = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Plain, Held), static_cast<double>(SmartParams.Cover.Weight)).RotateVector(Plain);
					SmartParams.GazeComp = FMath::Lerp(Plain, FMath::Lerp(SmartParams.Cover.Gaze, SmartParams.Cover.Aim, FMath::SmoothStep(.2, .8, SmartParams.Cover.Out)),
						static_cast<double>(SmartParams.Cover.Weight)).GetSafeNormal();
					SmartParams.bTakesAim = true;
				}
				if (Owner->Cover.Weight <= .001f) { SmartParams.GazeComp = FVector::ZeroVector; } // (what they last watched behind something is over)
				SmartParams.Fight = SpaceFightBody::FPose{};
				SmartParams.bNotPlayer = !Owner->bIsPlayerControlled;
				SmartParams.TravelComp = FVector(-Owner->GroundVelocity.Y, Owner->GroundVelocity.X, 0.)*100.;
				static const bool bPriorGive = FParse::Param(FCommandLine::Get(), TEXT("PriorFightGive"));
				if (!bPriorGive && bMetaHumanActive && !bIsDeadProxy && Owner->Fight.bOn && GFrameCounter <= Owner->Fight.LiveFrame+2)
				{
					SmartParams.Fight = FightInBody(Owner->Fight, CompToWorld);
					if (SmartParams.Fight.Low > .001 && !SmartParams.AimComp.IsNearlyZero())
					{
						// The weapon let down in the one hand, muzzle at the floor ahead of the other foot; the eyes stay on the fight.
						static const bool bPriorOverPistol = FParse::Param(FCommandLine::Get(), TEXT("PriorOverPistol"));
						// (Going over something they tip onto the left hand. A pistol sent down to their left went through the chest then: out on the right, away from it.)
						const double Out = bPriorOverPistol || !SmartParams.ButtCm.IsNearlyZero() ? 0. : FMath::SmoothStep(0., .6, SmartParams.Fight.Over);
						const FVector Mark = SmartParams.AimComp.GetSafeNormal(), Down = FMath::Lerp(FVector(.16, .60, -.78), FVector(-.46, .50, -.73), Out).GetSafeNormal();
						if (SmartParams.Cover.Weight <= .001f) { SmartParams.GazeComp = Mark; }
						SmartParams.AimComp = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Mark, Down), SmartParams.Fight.Low).RotateVector(Mark);
					}
				}
				// (People in a fight have the kick of it on springs: SpaceFightPose.inl. Turned into the aim as well it was smoothed until nothing was left.)
				static const bool bPriorRecoil = FParse::Param(FCommandLine::Get(), TEXT("PriorRecoil"));
				if (!SmartParams.AimComp.IsNearlyZero() && SmartParams.RecoilPitchDeg > .01f && (bPriorRecoil || !SmartParams.bNotPlayer || !SmartParams.Fight.bOn))
				{
					const FVector Side = FVector::CrossProduct(SmartParams.AimComp, FVector::UpVector).GetSafeNormal();
					SmartParams.AimComp = FQuat(Side, -FMath::DegreesToRadians(SmartParams.RecoilPitchDeg)).RotateVector(SmartParams.AimComp);
				}
				SmartParams.SwapWeight = 0.;
				SmartParams.bSwapThrows = false;
				if (bMetaHumanActive && !bIsDeadProxy && Owner->FightThrows()) { SmartParams.bWeaponInHandR = SmartParams.bSupportInHandR = false; } // (it goes with the hand, and the hand with the clip)
				else if (bMetaHumanActive && !bIsDeadProxy && SmartParams.Fight.Throws == FSpaceFightThrow::TossArm)
				{
					SmartParams.SwapClip = FSpaceFightThrow::Clip(FSpaceFightThrow::TossArm);
					SmartParams.SwapTime = SmartParams.Fight.ThrowAt;
					SmartParams.bSwapThrows = true;
					SmartParams.SwapWeight = SmartParams.SwapClip ? SpaceFightSling::Ease(SmartParams.Fight.ThrowAt, 0., .08)*SpaceFightSling::Ease(SmartParams.Fight.ThrowLeft, 0., .28) : 0.;
				}
				if (Owner->SwapFor >= 0.f && bMetaHumanActive && !bIsDeadProxy && !SmartParams.bSwapThrows)
				{
					using namespace SpaceFightSling;
					const double T = Owner->SwapFor*Rate, Whole = Beats(Owner->bSwapToSide).Whole;
					SmartParams.SwapClip = Owner->SwapClip(Owner->bSwapToSide);
					SmartParams.SwapTime = T;
					SmartParams.SwapWeight = SmartParams.SwapClip ? Ease(T, 0., .14)*(1.-Ease(T, Whole-.26, .26)) : 0.;
				}
				static const bool bPriorReload = FParse::Param(FCommandLine::Get(), TEXT("PriorReload"));
				SmartParams.ReloadAt = Owner->bPlayingReload && !bPriorReload && SmartParams.bWeaponInHandR ? Owner->ReloadNormalizedTime : -1.;
				if (SmartParams.Cover.Weight > .001f && SmartParams.ReloadAt >= 0.)
				{
					// Eyes down to the well while the hands are at it, and up again as it goes home.
					const double Down = FMath::SmoothStep(.04, .2, SmartParams.ReloadAt)*(1.-FMath::SmoothStep(.76, .9, SmartParams.ReloadAt))*SmartParams.Cover.Weight;
					SmartParams.GazeComp = FMath::Lerp(SmartParams.GazeComp, FVector(.42, .62, -.66), .8*Down).GetSafeNormal(UE_SMALL_NUMBER, SmartParams.GazeComp);
				}
				Owner->SupportGripErrorCm = SupportErrorCm;
				if (SmartParams.Table.Active)
				{
					SmartParams.BarFront = CompToWorld.InverseTransformVectorNoScale(Owner->Bridge.ServiceFront).GetSafeNormal();
				}
				if (Owner->Bridge.ReceiveAlpha > .001f)
				{
					SmartParams.PickupLocal = CompToWorld.InverseTransformPosition(Owner->Bridge.ReceiveTargetWorldCm);
					SmartParams.ReceiveAlpha = Owner->Bridge.ReceiveAlpha;
				}
				if (!Owner->Bridge.LeftHandIKWorldCm.IsNearlyZero(1.0))
				{
					SmartParams.LeftHandLocalCm = CompToWorld.InverseTransformPosition(Owner->Bridge.LeftHandIKWorldCm);
					SmartParams.bHasLeftHandLocal = true;
					// (The fore-end where the weapon was a moment ago: when an act swings it to their side, this arm went after it, through the body.)
					static const bool bPriorForeEnd = FParse::Param(FCommandLine::Get(), TEXT("PriorForeEnd"));
					if (Daily.bOn && SmartParams.bWeaponInHandR && !SmartParams.bInSmartObject && !bPriorForeEnd) { SmartParams.HandIKAlpha *= 1.f-FMath::SmoothStep(0.f, .3f, static_cast<float>(Daily.Weight)); }
				}
				if (!Owner->Bridge.RightHandIKWorldCm.IsNearlyZero(1.0))
				{
					SmartParams.RightHandLocalCm = CompToWorld.InverseTransformPosition(Owner->Bridge.RightHandIKWorldCm);
					SmartParams.bHasRightHandLocal = true;
				}
				SmartParams.FacesWork = 1.f;
				static const bool bPriorFaces = FParse::Param(FCommandLine::Get(), TEXT("PriorFacesWork"));
				if (SmartParams.bHasRightHandLocal && SmartParams.bInSmartObject && !bPriorFaces)
				{
					// Somebody who turns from a counter to talk takes the hands along: left where they were, an arm goes through the chest.
					// (One hand on a terminal is measured from its own shoulder.)
					const FVector To = SmartParams.bHasLeftHandLocal ? .5*(SmartParams.LeftHandLocalCm+SmartParams.RightHandLocalCm) : SmartParams.RightHandLocalCm+FVector(18., 0., 0.);
					SmartParams.FacesWork = 1.f-FMath::SmoothStep(.55f, 1.05f, static_cast<float>(FMath::Abs(FMath::Atan2(To.X, To.Y))));
				}
				if (!Owner->BpCoverNormalTangentWorld.IsNearlyZero(1.0e-4))
				{
					SmartParams.CoverNormalComp = CompToWorld.InverseTransformVectorNoScale(Owner->BpCoverNormalTangentWorld).GetSafeNormal();
				}
				SmartParams.LeftFootNormalComp = CompToWorld.InverseTransformVectorNoScale(Owner->GetLeftFootGroundNormalWorld()).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
				SmartParams.RightFootNormalComp = CompToWorld.InverseTransformVectorNoScale(Owner->GetRightFootGroundNormalWorld()).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);

				if (bTraversalActiveProxy && TraversalHandPlantIKAlphaProxy > 0.01f)
				{
					TraversalHandPlantCompCm = CompToWorld.InverseTransformPosition(TravSnap.HandPlantWorldTargetCm);
					TraversalLeftHandPlantCompCm = CompToWorld.InverseTransformPosition(TravSnap.LeftHandPlantWorldCm);
					TraversalRightHandPlantCompCm = CompToWorld.InverseTransformPosition(TravSnap.RightHandPlantWorldCm);
					bHasTraversalHandPlantComp = true;
				}
			}

			if (ShipErgonomicProxy.bActive)
			{
				const FSpaceShipErgonomicPoseTarget& ShipPose = Owner->GetShipErgonomicPose();
				const auto ConvertShipEffector = [SkelComp, &ShipPose](
					const FSpaceErgonomicEffectorTarget& InEff,
					FVector& OutLocComp,
					FQuat& OutRotComp)
				{
					if (ShipPose.bIsWorldSpace && SkelComp != nullptr)
					{
						const FTransform CompXf = SkelComp->GetComponentTransform();
						OutLocComp = CompXf.InverseTransformPosition(InEff.LocationCm);
						OutRotComp = CompXf.InverseTransformRotation(InEff.Rotation.Quaternion()).GetNormalized();
					}
					else
					{
						// Station-Local Deck (+X Forward, +Y Right, +Z Up) -> BodyComp (+X Left, +Y Forward, +Z Up).
						OutLocComp = FVector(-InEff.LocationCm.Y, InEff.LocationCm.X, InEff.LocationCm.Z);
						OutRotComp = (FQuat(FVector::UpVector, UE_HALF_PI) * InEff.Rotation.Quaternion()).GetNormalized();
					}
				};
				ConvertShipEffector(ShipPose.RightHandTarget, ShipErgonomicProxy.RightHandCompCm, ShipErgonomicProxy.RightHandRotComp);
				ConvertShipEffector(ShipPose.LeftHandTarget, ShipErgonomicProxy.LeftHandCompCm, ShipErgonomicProxy.LeftHandRotComp);
				ConvertShipEffector(ShipPose.LeftFootTarget, ShipErgonomicProxy.LeftFootCompCm, ShipErgonomicProxy.LeftFootRotComp);
				ConvertShipEffector(ShipPose.RightFootTarget, ShipErgonomicProxy.RightFootCompCm, ShipErgonomicProxy.RightFootRotComp);
				ShipErgonomicProxy.bHasValidCompTargets = true;
			}
		}

		virtual void PostUpdate(UAnimInstance* InAnimInstance) const override
		{
			FAnimInstanceProxy::PostUpdate(InAnimInstance);
			if (USpaceAnimInstance* Owner = Cast<USpaceAnimInstance>(InAnimInstance))
			{
				Owner->SyncMotionMatchingTelemetryFromProxy(
					bProxyMotionMatchingActive,
					ProxyMatchedDatabaseName,
					ProxyMatchedClipName,
					ProxyLastPoseCost,
					ProxySearchCount);
			}
		}

		void RecordPoseHistorySample(const FCompactPose& InLocalPose, const float InDeltaSeconds)
		{
			FCSPose<FCompactPose> CompSpacePose;
			CompSpacePose.InitPose(InLocalPose);
			UE::PoseSearch::FComponentSpacePoseProvider PoseProvider(CompSpacePose);
			static const TArray<FBoneIndexType> EmptyRequiredBones;
			PoseHistory.EvaluateComponentSpace_AnyThread(
				FMath::Max(InDeltaSeconds, 1.0e-3f),
				PoseProvider,
				/*bStoreScales=*/false,
				/*RootBoneRecoveryTime=*/0.0f,
				/*RootBoneTranslationRecoveryRatio=*/0.0f,
				/*RootBoneRotationRecoveryRatio=*/0.0f,
				/*bNeedsReset=*/bPoseHistoryNeedsReset,
				/*bCacheBones=*/true,
				EmptyRequiredBones);
			bPoseHistoryNeedsReset = false;
			bPoseHistorySeeded = true;
		}

		virtual bool Evaluate(FPoseContext& Output) override
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceBodyRig);
			// (What went by since they were last posed. The time told is lost when they come nearer or go further and are looked at more or less often:
			// two or three frames then counted as one, and every spring and limit of a body was that much too slow.)
			static const bool bPriorTrueStep = FParse::Param(FCommandLine::Get(), TEXT("PriorTrueStep"));
			// (And never more than went by: told one step and then three, for three in all, they were four on.)
			static const bool bPriorTold = FParse::Param(FCommandLine::Get(), TEXT("PriorToldStep"));
			if (!bPriorTrueStep && PosedAt > 0. && NowSeconds > PosedAt) { TrueDeltaSeconds = FMath::Clamp(static_cast<float>(NowSeconds-PosedAt), bPriorTold ? TrueDeltaSeconds : 0.f, .35f); }
			PosedAt = NowSeconds;
			Output.ResetToRefPose();
			const FBoneContainer& TargetBones = Output.Pose.GetBoneContainer();
			if (!TargetBones.IsValid() || Output.Pose.GetNumBones() <= 0)
			{
				return true;
			}
			if (USpaceAnimInstance::ShouldApplySitAstride(Ride.bOn, bInSmartObject) && !Ride.bLegsOnly)
			{
				if (bInSmartObject)
				{
					GSitAstrideSmartObjectCalls.fetch_add(1, std::memory_order_relaxed);
				}
				FSpaceRidePose Laid = Ride;
				if (Ride.bThrown)
				{
					// (The limbs were worked out from where the hips were last seen, which may have been down on a knee.)
					const FCompactPoseBoneIndex Root = FindCompactBone(Output.Pose, FName(TEXT("pelvis")));
					const FVector Other = Root.IsValid() ? GetBoneCompTransform(Output.Pose, Root).GetLocation()-Ride.HipsFrom : FVector::ZeroVector;
					for (int32 I = 0; I < 2; ++I) { Laid.Knee[I] += Other; Laid.Ankle[I] += Other; Laid.Elbow[I] += Other; Laid.Wrist[I] += Other; }
				}
				SitAstride(Output.Pose, Laid);
				Output.Pose.NormalizeRotations();
				if (Ride.bThrown && Ride.Clip && Ride.ClipWeight > .001f && IsClipCompatible(Ride.Clip, TargetBones)) { WearFall(Output, Ride, SmartParams.BodyToWorld); }
				if (Ride.bThrown)
				{
					const bool bOffWeight = LooseLocal.Num() > 0;
					if (LooseLocal.Num()) { LaidJoin.From(Output.Pose, LooseLocal, LooseHips); LooseLocal.Reset(); BodyLast.Net.Drop(); BodyLast.Guard.Drop(); } // (from how their weight left them, not from the clip that went on underneath)
					// (Off the end of the filmed fall into how they lie, both arms were elsewhere from one frame to the next: that is joined as well.)
					static const bool bPriorEnds = FParse::Param(FCommandLine::Get(), TEXT("PriorClipEnds"));
					LaidJoin.Apply(Output.Pose, SmartParams.BodyToWorld, bPriorEnds || (Ride.Clip && Ride.ClipWeight > .5f) ? 1 : 3, TrueDeltaSeconds, &Ride.HipsCm);
					LimbsOnFloor(Output.Pose, SmartParams.BodyToWorld, Ride);
					static const bool bPriorAnew = FParse::Param(FCommandLine::Get(), TEXT("PriorUpAnew"));
					if (!bPriorAnew) { BodyLast.Anew(); FightCarry.bHas = FightCarry.bHips = false; }
					static const bool bPriorOldJoin = FParse::Param(FCommandLine::Get(), TEXT("PriorKneelToes"));
					if (!bPriorOldJoin) { Join.Last.Reset(); RunJoin.bHas = false; } // (nor from how they stood before they were hit)
					FBodyLast::FNow Lies; Lies.Dt = TrueDeltaSeconds; Lies.bOther = true; Lies.bDead = bIsDeadProxy; Lies.Garment = Shoulders.Mesh;
					if (GFrameCounter > LegsFrame+8) { LegsOff.bFresh = true; }
					LegsFrame = GFrameCounter;
					const bool bLegsLaid = LegsBeside(Output.Pose, SmartParams.BodyToWorld, Ride, LegsOff, TrueDeltaSeconds);
					// (While their weight carried them nothing was laid aside, but how far it had been was still known, and went back on in one frame: a shoulder
					// turned 55 degrees in it. Down anew, or out of their weight, the arms lie where they lie.)
					static const bool bPriorLies = FParse::Param(FCommandLine::Get(), TEXT("PriorLiesAnew"));
					if (!bPriorLies && (bOffWeight || BodyLast.Lies.bFresh)) { BodyLast.Lies = SpaceBody::FLies(); }
					const bool bArmsDown = ArmsFallOn(Output.Pose, LaidJoin.Age <= 0.f || GFrameCounter > ArmsFrame+8);
					ArmsFrame = GFrameCounter;
					const bool bArmsLaid = BodyLast.Lay(Output.Pose, SmartParams, Ride, Lies);
					LaidGunDown(Output.Pose, SmartParams.BodyToWorld, Ride, LaidBarrel);
					const bool bCaught = SmartParams.bNotPlayer && BodyLast.CaughtLaid(Output.Pose, SmartParams.BodyToWorld, TrueDeltaSeconds, Ride.Clip, Ride.FloorUp);
					if (bLegsLaid || bArmsDown || bArmsLaid || bCaught || Ride.bGun) { LaidJoin.Drawn(Output.Pose, SmartParams.BodyToWorld); } // (and they get up from there)
					BodyLast.TapeLaid(Output.Pose, SmartParams, Daily, Lies);
				}
				return true;
			}

			const auto EvaluateFallbackBase = [this, &TargetBones, &Output](FAnimationPoseData& OutPoseData) -> float
			{
				float AccumulatedWeight = 0.f;
				for (const USpaceAnimInstance::FSample& Sample : Base)
				{
					if (!Sample.Clip || Sample.Weight <= 0.f || !IsClipCompatible(Sample.Clip, TargetBones))
					{
						continue;
					}
					if (AccumulatedWeight <= 0.f)
					{
						Sample.Clip->GetAnimationPose(OutPoseData, FAnimExtractContext(static_cast<double>(Sample.Time), true));
						LiftHead(OutPoseData.GetPose(), SpaceWalks::LiftOf(Sample.Clip));
					}
					else
					{
						FCompactPose Pose;
						FBlendedCurve Curve;
						UE::Anim::FStackAttributeContainer Attributes;
						Pose.SetBoneContainer(&TargetBones);
						Curve.InitFrom(Output.Curve);
						FAnimationPoseData Next(Pose, Curve, Attributes);
						Sample.Clip->GetAnimationPose(Next, FAnimExtractContext(static_cast<double>(Sample.Time), true));
						LiftHead(Pose, SpaceWalks::LiftOf(Sample.Clip));
						FAnimationRuntime::BlendTwoPosesTogetherInPlace(
							OutPoseData,
							Next,
							AccumulatedWeight / (AccumulatedWeight + Sample.Weight));
					}
					AccumulatedWeight += Sample.Weight;
				}
				return AccumulatedWeight;
			};

			FAnimationPoseData Result(Output);
			float Total = 0.f;

			// -----------------------------------------------------------------
			// TRUE UE 5.8 Native Runtime Motion Matching (UPoseSearchLibrary::MotionMatch)
			// -----------------------------------------------------------------
			const UPoseSearchDatabase* TargetDb = ActiveDatabase.Get();
			// A search can replace the calibrated take with a loop at an
			// unrelated phase. Keep support-relative travel through the gait.
			const bool bDrivenStride = SmartParams.bPlayerStride && (SmartParams.GroundSpeedCm > 15.f
				|| SmartParams.Transition.Weight > 0.);
			const bool bMotionMatchEligible = bMetaHumanActive
				&& !bDrivenStride
				&& !SmartParams.bBlendingGaits
				&& !bIsDeadProxy
				&& !bInSmartObject
				&& !bInAirProxy
				&& !bMeleeStrikeOverride
				&& !bTraversalActiveProxy
				&& !ShipErgonomicProxy.bActive
				&& SmartParams.EffectiveStance != ESpaceStance::Pistol
				&& OwnerAnimObject != nullptr
				&& TargetDb != nullptr
				&& TargetDb->Schema.Get() != nullptr
				&& TargetDb->GetNumAnimationAssets() > 0
				&& TargetDb->GetSearchIndex().GetNumPoses() > 0;

			if (bMetaHumanActive)
			{
				if (DesiredTrajectoryCharLocal.Samples.Num() > 0)
				{
					PoseHistory.SetTrajectory(ConvertCharTrajectoryToMeshCompSpace(DesiredTrajectoryCharLocal), 1.0f);
				}
				else
				{
					const FTransformTrajectory FallbackTraj = USpaceAnimInstance::BuildTangentTrajectory(
						DesiredVelLocalCm,
						0.0f,
						static_cast<float>(DesiredVelLocalCm.Size()));
					PoseHistory.SetTrajectory(ConvertCharTrajectoryToMeshCompSpace(FallbackTraj), 1.0f);
				}
			}

			const UAnimSequence* ActiveTravSeq = bTraversalActiveProxy ? TraversalClipProxy.Get() : nullptr;
			if (bTraversalActiveProxy && ActiveTravSeq != nullptr && IsClipCompatible(ActiveTravSeq, TargetBones))
			{
				bProxyMotionMatchingActive = false;
				CurrentMatchedClip.Reset();
				PrevMatchedClip.Reset();
				CurrentMatchedDatabase.Reset();
				BlendElapsedSec = BlendDurationSec;

				const float TravLen = FMath::Max(ActiveTravSeq->GetPlayLength(), 0.05f);
				const float TravSampleTime = FMath::Clamp(TraversalNormalizedTimeProxy * TravLen, 0.0f, TravLen);
				ActiveTravSeq->GetAnimationPose(Result, FAnimExtractContext(static_cast<double>(TravSampleTime), false));

				if (TraversalWarpAlphaProxy < 0.99f && !Base.IsEmpty())
				{
					FCompactPose LocoBlendPose;
					FBlendedCurve LocoBlendCurve;
					UE::Anim::FStackAttributeContainer LocoBlendAttrs;
					LocoBlendPose.SetBoneContainer(&TargetBones);
					LocoBlendPose.ResetToRefPose();
					LocoBlendCurve.InitFrom(Output.Curve);
					FAnimationPoseData LocoBlendData(LocoBlendPose, LocoBlendCurve, LocoBlendAttrs);
					if (EvaluateFallbackBase(LocoBlendData) > 0.0f)
					{
						FAnimationRuntime::BlendTwoPosesTogetherInPlace(
							Result,
							LocoBlendData,
							FMath::Clamp(TraversalWarpAlphaProxy, 0.0f, 1.0f));
					}
				}
				Total = 1.0f;
			}
			else if (SmartParams.FightTake != nullptr && bMetaHumanActive && !bIsDeadProxy && !bInSmartObject && !bMeleeStrikeOverride && !ShipErgonomicProxy.bActive && IsClipCompatible(SmartParams.FightTake, TargetBones))
			{
				SmartParams.FightTake->GetAnimationPose(Result, FAnimExtractContext(static_cast<double>(SmartParams.FightTakeTime), true));
				CurrentMatchedClip = SmartParams.FightTake; CurrentMatchedTime = SmartParams.FightTakeTime;
				PrevMatchedClip.Reset(); CurrentMatchedDatabase.Reset(); LastAttemptDatabase.Reset();
				BlendElapsedSec = BlendDurationSec; SearchCooldownSec = 0.f;
				ProxyMatchedClipName = SmartParams.FightTake->GetFName();
				bProxyMotionMatchingActive = true;
				Total = 1.0f;
				if (const UAnimSequence* Arms = SmartParams.FightArms; Arms && IsClipCompatible(Arms, TargetBones))
				{
					FCompactPose ArmsPose; FBlendedCurve ArmsCurve; UE::Anim::FStackAttributeContainer ArmsAttributes;
					ArmsPose.SetBoneContainer(&TargetBones);
					ArmsCurve.InitFrom(Output.Curve);
					FAnimationPoseData ArmsData(ArmsPose, ArmsCurve, ArmsAttributes);
					Arms->GetAnimationPose(ArmsData, FAnimExtractContext(FMath::Fmod(static_cast<double>(SmartParams.FightTakeTime), FMath::Max(static_cast<double>(Arms->GetPlayLength()), .05)), true));
					const FCompactPoseBoneIndex Collar[2] = {FindCompactBone(Output.Pose, FName(TEXT("clavicle_l"))), FindCompactBone(Output.Pose, FName(TEXT("clavicle_r")))};
					TArray<bool, TInlineAllocator<512>> InArm; InArm.Init(false, Output.Pose.GetNumBones());
					for (const FCompactPoseBoneIndex Bone : Output.Pose.ForEachBoneIndex())
					{
						const FCompactPoseBoneIndex Above = TargetBones.GetParentBoneIndex(Bone);
						InArm[Bone.GetInt()] = Bone == Collar[0] || Bone == Collar[1] || (Above.IsValid() && InArm[Above.GetInt()]);
						if (InArm[Bone.GetInt()]) { Output.Pose[Bone] = ArmsPose[Bone]; }
					}
				}
				PutFightFeet(Output.Pose, SmartParams.FightFeet);
			}
			else if (bMotionMatchEligible)
			{
				// Seed PoseHistory cleanly on Frame 0 so the very first MotionMatch query has valid bone transforms.
				if (!bPoseHistorySeeded)
				{
					FCompactPose SeedPose;
					FBlendedCurve SeedCurve;
					UE::Anim::FStackAttributeContainer SeedAttributes;
					SeedPose.SetBoneContainer(&TargetBones);
					SeedPose.ResetToRefPose();
					SeedCurve.InitFrom(Output.Curve);
					FAnimationPoseData SeedData(SeedPose, SeedCurve, SeedAttributes);
					const float SeedWeight = EvaluateFallbackBase(SeedData);
					SeedPose.NormalizeRotations();
					if (SeedWeight > 0.f && SeedPose.GetNumBones() > 0)
					{
						SeedPose[FCompactPoseBoneIndex(0)] = FTransform::Identity;
					}
					RecordPoseHistorySample(SeedPose, 0.05f);
				}

				const float StepDt = FMath::Max(LastDeltaSeconds, 0.0f);
				SearchCooldownSec = FMath::Max(0.0f, SearchCooldownSec - StepDt);

				bool bNearClipEnd = false;
				if (const UAnimSequence* CurSeqPre = CurrentMatchedClip.Get())
				{
					const float CurLen = FMath::Max(CurSeqPre->GetPlayLength(), 0.05f);
					CurrentMatchedTime += StepDt * GaitPlayRate(*CurSeqPre, SmartParams.GroundSpeedCm);
					if (CurrentMatchedTime >= CurLen - 0.05f)
					{
						bNearClipEnd = true;
						CurrentMatchedTime = FMath::Fmod(CurrentMatchedTime, CurLen);
					}
				}
				if (const UAnimSequence* PrevSeqPre = PrevMatchedClip.Get())
				{
					const float PrevLen = FMath::Max(PrevSeqPre->GetPlayLength(), 0.05f);
					PrevMatchedTime = FMath::Fmod(PrevMatchedTime + StepDt * GaitPlayRate(*PrevSeqPre, SmartParams.GroundSpeedCm), PrevLen);
					BlendElapsedSec += StepDt;
					if (BlendElapsedSec >= BlendDurationSec)
					{
						PrevMatchedClip.Reset();
					}
				}

				bool bSignificantDirChange = false;
				const double CurVelSq = DesiredVelLocalCm.SizeSquared();
				const double PrevVelSq = LastSearchDesiredVelLocalCm.SizeSquared();
				if (CurVelSq > 225.0 && PrevVelSq > 225.0)
				{
					const double CosAngle = FVector2D::DotProduct(
						DesiredVelLocalCm / FMath::Sqrt(CurVelSq),
						LastSearchDesiredVelLocalCm / FMath::Sqrt(PrevVelSq));
					// Immediate re-search if desired velocity direction shifts > 30 degrees.
					bSignificantDirChange = (CosAngle < 0.8660254);
				}
				else if (FMath::Abs(FMath::Sqrt(CurVelSq) - FMath::Sqrt(PrevVelSq)) > 60.0)
				{
					bSignificantDirChange = true;
				}

				// Purge any previously matched clip that no longer satisfies the active weapon-stance / posture guard.
				if (const UAnimSequence* ExistingSeq = CurrentMatchedClip.Get();
					ExistingSeq != nullptr && !IsMotionMatchedClipAllowedForState(ExistingSeq, SmartParams, DesiredVelLocalCm))
				{
					CurrentMatchedClip.Reset();
					PrevMatchedClip.Reset();
					CurrentMatchedDatabase.Reset();
					BlendElapsedSec = BlendDurationSec;
					ProxyMatchedClipName = NAME_None;
					bProxyMotionMatchingActive = false;
				}

				const UPoseSearchDatabase* PrevDbPtr = CurrentMatchedDatabase.Get();
				const bool bDatabaseChanged = (PrevDbPtr != TargetDb);
				const bool bRunSearch = (bDatabaseChanged && TargetDb != LastAttemptDatabase.Get())
					|| (SearchCooldownSec <= 0.0f)
					|| bSignificantDirChange
					|| bNearClipEnd;

				if (bRunSearch)
				{
					SearchCooldownSec = 0.10f;
					LastAttemptDatabase = TargetDb;
					LastSearchDesiredVelLocalCm = DesiredVelLocalCm;

					const UAnimSequence* CurSeq = CurrentMatchedClip.Get();
					FPoseSearchContinuingProperties ContinuingProps;
					ContinuingProps.PlayingAsset = CurSeq;
					ContinuingProps.PlayingAssetAccumulatedTime = CurSeq ? CurrentMatchedTime : 0.0f;
					ContinuingProps.bIsPlayingAssetMirrored = false;
					ContinuingProps.InterruptMode = bDatabaseChanged
						? EPoseSearchInterruptMode::InterruptOnDatabaseChange
						: EPoseSearchInterruptMode::DoNotInterrupt;
					ContinuingProps.PlayingAssetDatabase = PrevDbPtr;

					const FPoseSearchFutureProperties FutureProps{};
					const FPoseSearchEvent SearchEvent{};

					const UObject* AnimContextsArr[1] = { OwnerAnimObject };
					const UE::PoseSearch::FRole RolesArr[1] = { UE::PoseSearch::DefaultRole };
					const UE::PoseSearch::IPoseHistory* PoseHistoriesArr[1] = { &PoseHistory };
					const UObject* AssetsToSearchArr[1] = { TargetDb };

					FMemMark MotionMatchMemMark(FMemStack::Get());
PRAGMA_DISABLE_DEPRECATION_WARNINGS
					const UE::PoseSearch::FSearchResult SearchResult = UPoseSearchLibrary::MotionMatch(
						TArrayView<const UObject*>(AnimContextsArr, 1),
						TArrayView<const UE::PoseSearch::FRole>(RolesArr, 1),
						TArrayView<const UE::PoseSearch::IPoseHistory*>(PoseHistoriesArr, 1),
						TArrayView<const UObject*>(AssetsToSearchArr, 1),
						ContinuingProps,
						FutureProps,
						SearchEvent);
PRAGMA_ENABLE_DEPRECATION_WARNINGS

					++ProxySearchCount;
					GMotionMatchSearchCalls.fetch_add(1, std::memory_order_relaxed);

					bool bAcceptedMatchedSeq = false;
					if (SearchResult.IsValid())
					{
						if (const UAnimSequence* MatchedSeq = Cast<UAnimSequence>(SearchResult.GetCurrentResultAnimationAsset()))
						{
							if (IsClipCompatible(MatchedSeq, TargetBones)
								&& IsMotionMatchedClipAllowedForState(MatchedSeq, SmartParams, DesiredVelLocalCm))
							{
								bAcceptedMatchedSeq = true;
								GMotionMatchHitCalls.fetch_add(1, std::memory_order_relaxed);
								const float MatchedLen = FMath::Max(MatchedSeq->GetPlayLength(), 0.05f);
								const float MatchedTime = FMath::Clamp(SearchResult.GetAssetTime(), 0.0f, MatchedLen);
								const bool bShouldTransition = (!SearchResult.bIsContinuingPoseSearch)
									&& (MatchedSeq != CurSeq || FMath::Abs(MatchedTime - CurrentMatchedTime) > 0.20f);

								if (bShouldTransition)
								{
									if (CurSeq != nullptr && CarriesOn())
									{
										bMotionCut = true; // (SpaceBodyBlend.h takes it up at the end)
									}
									else if (CurSeq != nullptr)
									{
										PrevMatchedClip = CurSeq;
										PrevMatchedTime = CurrentMatchedTime;
										BlendElapsedSec = 0.0f;
										BlendDurationSec = 0.18f;
									}
									CurrentMatchedClip = MatchedSeq;
									CurrentMatchedTime = MatchedTime;
								}
								else if (CurSeq == nullptr)
								{
									CurrentMatchedClip = MatchedSeq;
									CurrentMatchedTime = MatchedTime;
								}

								CurrentMatchedDatabase = TargetDb;
								ProxyMatchedDatabaseName = TargetDb->GetFName();
								ProxyMatchedClipName = MatchedSeq->GetFName();
								ProxyLastPoseCost = static_cast<float>(SearchResult.PoseCost);
								bProxyMotionMatchingActive = true;
							}
						}
					}

					// Keep a valid continuing cycle when the best new result was
					// an action. Repeatedly resetting it breaks the support phase.
					if (!bAcceptedMatchedSeq && (!CurSeq || bDatabaseChanged || bSignificantDirChange))
					{
						// Rejected mismatched weapon-stance/posture clip (e.g. Pistol/Shotgun/Crouch/Pivot in armed DB):
						// clear matched clip so evaluation falls cleanly into BindWeaponStance() 8-way Walk/Jog/Idle.
						CurrentMatchedClip.Reset();
						PrevMatchedClip.Reset();
						CurrentMatchedDatabase.Reset();
						BlendElapsedSec = BlendDurationSec;
						ProxyMatchedClipName = NAME_None;
						bProxyMotionMatchingActive = false;
					}
				}

				if (const UAnimSequence* ActiveSeq = CurrentMatchedClip.Get();
					ActiveSeq != nullptr
					&& IsClipCompatible(ActiveSeq, TargetBones)
					&& IsMotionMatchedClipAllowedForState(ActiveSeq, SmartParams, DesiredVelLocalCm))
				{
					ActiveSeq->GetAnimationPose(Result, FAnimExtractContext(static_cast<double>(CurrentMatchedTime), true));

					if (const UAnimSequence* PrevSeq = PrevMatchedClip.Get();
						PrevSeq != nullptr
						&& BlendElapsedSec < BlendDurationSec
						&& IsClipCompatible(PrevSeq, TargetBones)
						&& IsMotionMatchedClipAllowedForState(PrevSeq, SmartParams, DesiredVelLocalCm))
					{
						FCompactPose PrevPose;
						FBlendedCurve PrevCurve;
						UE::Anim::FStackAttributeContainer PrevAttributes;
						PrevPose.SetBoneContainer(&TargetBones);
						PrevCurve.InitFrom(Output.Curve);
						FAnimationPoseData PrevData(PrevPose, PrevCurve, PrevAttributes);
						PrevSeq->GetAnimationPose(PrevData, FAnimExtractContext(static_cast<double>(PrevMatchedTime), true));

						const float RawAlpha = FMath::Clamp(BlendElapsedSec / FMath::Max(BlendDurationSec, 1.0e-3f), 0.0f, 1.0f);
						const float SmoothAlpha = FMath::SmoothStep(0.0f, 1.0f, RawAlpha);
						FAnimationRuntime::BlendTwoPosesTogetherInPlace(Result, PrevData, SmoothAlpha);
					}

					Total = 1.0f;
					bProxyMotionMatchingActive = true;

					// Anti-sync standing idle-break overlay over Motion Matching idle when stationary.
					if (IdleBreak.Clip != nullptr
						&& IdleBreak.Weight > 0.01f
						&& SmartParams.GroundSpeedCm < 12.0f
						&& IsClipCompatible(IdleBreak.Clip, TargetBones))
					{
						FCompactPose BreakPose;
						FBlendedCurve BreakCurve;
						UE::Anim::FStackAttributeContainer BreakAttributes;
						BreakPose.SetBoneContainer(&TargetBones);
						BreakCurve.InitFrom(Output.Curve);
						FAnimationPoseData BreakData(BreakPose, BreakCurve, BreakAttributes);
						IdleBreak.Clip->GetAnimationPose(BreakData, FAnimExtractContext(static_cast<double>(IdleBreak.Time), true));
						const float KeepBaseWeight = FMath::Clamp(1.0f - IdleBreak.Weight, 0.0f, 1.0f);
						FAnimationRuntime::BlendTwoPosesTogetherInPlace(Result, BreakData, KeepBaseWeight);
					}
				}
				else
				{
					CurrentMatchedClip.Reset();
					PrevMatchedClip.Reset();
					ProxyMatchedClipName = NAME_None;
					bProxyMotionMatchingActive = false;
					Total = EvaluateFallbackBase(Result);
				}
			}
			else
			{
				bProxyMotionMatchingActive = false;
				CurrentMatchedClip.Reset();
				PrevMatchedClip.Reset();
				CurrentMatchedDatabase.Reset();
				BlendElapsedSec = BlendDurationSec;
				Total = EvaluateFallbackBase(Result);
			}

			for (const USpaceAnimInstance::FSample& Sample : Additive)
			{
				if (!Sample.Clip || Sample.Weight <= 0.f || !Sample.Clip->IsValidAdditive() || !IsClipCompatible(Sample.Clip, TargetBones))
				{
					continue;
				}
				FCompactPose Pose;
				FBlendedCurve Curve;
				UE::Anim::FStackAttributeContainer Attributes;
				Pose.SetBoneContainer(&TargetBones);
				Curve.InitFrom(Output.Curve);
				FAnimationPoseData Extra(Pose, Curve, Attributes);
				Sample.Clip->GetAnimationPose(Extra, FAnimExtractContext(static_cast<double>(Sample.Time), true));
				FAnimationRuntime::AccumulateAdditivePose(Result, Extra, Sample.Weight, Sample.Clip->AdditiveAnimType);
			}
			Output.Pose.NormalizeRotations();
			if (Total > 0.f && Output.Pose.GetNumBones() > 0)
			{
				// Lock root bone (index 0) to Identity so root-motion Epic GASP clips
				// (M_Relaxed_Walk_Loop_*, M_Neutral_Run_Loop_*, M_interaction_bench_*, M_Neutral_Crouch_*)
				// evaluate cleanly in-place inside the physics-driven actor capsule with zero world drift!
				Output.Pose[FCompactPoseBoneIndex(0)] = FTransform::Identity;

				// Prevent any residual root-motion pelvis XY displacement during grounded locomotion
				// from jumping/shifting the 3P character laterally out of its physics capsule.
				if (bMetaHumanActive
					&& !bInSmartObject
					&& !bTraversalActiveProxy
					&& !ShipErgonomicProxy.bActive
					&& !bIsDeadProxy)
				{
					static const FName PelvisBoneName(TEXT("pelvis"));
					const FCompactPoseBoneIndex PelvisIdx = FindCompactBone(Output.Pose, PelvisBoneName);
					if (PelvisIdx.IsValid())
					{
						FTransform PelvisXf = Output.Pose[PelvisIdx];
						FVector PelvisLoc = PelvisXf.GetLocation();
						const double HorizDistSq = PelvisLoc.X * PelvisLoc.X + PelvisLoc.Y * PelvisLoc.Y;
						constexpr double SoftStartCm = 10.0;
						constexpr double MaxPelvisDriftCm = 14.0;
						if (HorizDistSq > (SoftStartCm * SoftStartCm))
						{
							const double HorizDist = FMath::Sqrt(HorizDistSq);
							const double Excess = HorizDist - SoftStartCm;
							const double Span = MaxPelvisDriftCm - SoftStartCm;
							// C^1 smooth asymptotic soft clamp: linear below SoftStartCm, approaches MaxPelvisDriftCm without a hard snap.
							const double ClampedDist = SoftStartCm + Span * (Excess / (Excess + Span));
							const double Scale = ClampedDist / HorizDist;
							PelvisLoc.X *= Scale;
							PelvisLoc.Y *= Scale;
							PelvisXf.SetLocation(PelvisLoc);
							Output.Pose[PelvisIdx] = PelvisXf;
						}
					}
				}
			}

			// Running out of a sprint over less ground than the performer had: shorter steps, and the foot on the ground stays there. (Or the other way about.)
			if (const auto& Runs = SmartParams.Transition; Runs.RunsOut && FMath::Abs(Runs.Steps-1.) > .01 && Total > 0.f && !bIsDeadProxy)
			{
				FVector Off[2];
				static const FName Ankles[2] = {TEXT("foot_l"), TEXT("foot_r")};
				for (int32 S = 0; S < 2; ++S)
				{
					const FCompactPoseBoneIndex Ankle = FindCompactBone(Output.Pose, Ankles[S]);
					Off[S] = FVector(0., Ankle.IsValid() ? FMath::Clamp(GetBoneCompTransform(Output.Pose, Ankle).GetLocation().Y*(Runs.Steps-1.), -45., 45.)*Runs.Weight : 0., 0.);
				}
				PutFightFeet(Output.Pose, Off);
			}

			// Record evaluated base locomotion pose into PoseHistory for subsequent Motion Matching queries.
			if (bMetaHumanActive)
			{
				RecordPoseHistorySample(Output.Pose, LastDeltaSeconds);
			}

			// AAA Upgrade 3A: Upper-Body Bone-Masked Layered Blending (strictly above spine_01 / spine_02)
			// so players & NPCs can reload, equip, react to hits, and gesture while walking/running/crouching.
			if (const UAnimSequence* Arms = SmartParams.OwnArms; Arms && SmartParams.OwnArmsShare > .001f && Total > 0.f && !bIsDeadProxy && IsClipCompatible(Arms, TargetBones))
			{
				FCompactPose Held; FBlendedCurve HeldCurve; UE::Anim::FStackAttributeContainer HeldAttributes;
				Held.SetBoneContainer(&TargetBones);
				HeldCurve.InitFrom(Output.Curve);
				FAnimationPoseData HeldData(Held, HeldCurve, HeldAttributes);
				Arms->GetAnimationPose(HeldData, FAnimExtractContext(static_cast<double>(SmartParams.OwnArmsAt), true));
				const FCompactPoseBoneIndex Collar[2] = {FindCompactBone(Output.Pose, FName(TEXT("clavicle_l"))), FindCompactBone(Output.Pose, FName(TEXT("clavicle_r")))};
				const FCompactPoseBoneIndex Nape = SmartParams.bOwnNeck ? FindCompactBone(Output.Pose, FName(TEXT("neck_01"))) : FCompactPoseBoneIndex(INDEX_NONE);
				TArray<bool, TInlineAllocator<512>> InArm; InArm.Init(false, Output.Pose.GetNumBones());
				for (const FCompactPoseBoneIndex Bone : Output.Pose.ForEachBoneIndex())
				{
					const FCompactPoseBoneIndex Above = TargetBones.GetParentBoneIndex(Bone);
					InArm[Bone.GetInt()] = Bone == Collar[0] || Bone == Collar[1] || (Nape.IsValid() && Bone == Nape) || (Above.IsValid() && InArm[Above.GetInt()]);
					if (InArm[Bone.GetInt()]) { Output.Pose[Bone].SetRotation(FQuat::Slerp(Output.Pose[Bone].GetRotation(), Held[Bone].GetRotation(), SmartParams.OwnArmsShare).GetNormalized()); }
				}
			}
			if (UpperBody.Clip != nullptr && UpperBody.Weight > 1.0e-3f)
			{
				ApplyUpperBodyBoneMaskedLayer(Output.Pose, Output.Curve, UpperBody);
				Output.Pose.NormalizeRotations();
			}
			if (SpeechCue.bHandsFree && SpeechCue.HasPosture() && bMetaHumanActive && !bIsDeadProxy
				&& !bInAirProxy && !ShipErgonomicProxy.bActive && !bTraversalActiveProxy
				&& (!UpperBody.Clip || UpperBody.bSpeakingGesture))
			{
				// Carry the breath and the change of speaker below the neck.
				// Leave both feet and the seated pelvis exactly on their base.
				const TCHAR* Chain[] = {TEXT("spine_02"), TEXT("spine_03"), TEXT("spine_04")};
				const float Shares[] = {.35f,.37f,.28f};
				ApplyDistributedLookAt(Output.Pose, SpeechCue.Turn, SpeechCue.Lean, Chain, Shares, 3, SpeechCue.Shift);
			}
			if (SmartParams.Standing.Loaded() && !bTraversalActiveProxy && SmartParams.bEnableFootLock)
			{
				const TCHAR* Chain[] = {TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03")};
				const float Shares[] = {.28f,.39f,.33f};
				ApplyDistributedLookAt(Output.Pose,static_cast<float>(SmartParams.Standing.Turn),0.f,Chain,Shares,3,
					static_cast<float>(SmartParams.Standing.Counter));
			}
			if ((SmartParams.WalkBank!=0.f || SmartParams.WalkTwist!=0.f) && !UpperBody.Clip && !bTraversalActiveProxy)
			{
				// Bring the inside shoulder into the turn. The neck keeps
				// the eyes level while the feet stay on their authored path.
				const TCHAR* Back[]={TEXT("spine_01"),TEXT("spine_02"),TEXT("spine_03")};
				const float Torso[]={.32f,.41f,.27f};
				ApplyDistributedLookAt(Output.Pose,SmartParams.WalkTwist,0.f,Back,Torso,3,SmartParams.WalkBank);
				const TCHAR* Neck[]={TEXT("neck_01"),TEXT("neck_02")};
				const float Lift[]={.58f,.42f};
				ApplyDistributedLookAt(Output.Pose,-.74f*SmartParams.WalkTwist,0.f,Neck,Lift,2,-.83f*SmartParams.WalkBank);
			}

			// A clothed Street mesh plays the same measured walk as its
			// close relative. Keep the trunk counter-rotation under the
			// shoulder swing when changing distance.
			const bool bStreetMotion = !bMetaHumanActive && !bSealedHardSuit && !bIsDeadProxy && !Ride.bOn
				&& Total>0.f && !bInSmartObject && JacketFollowsBody(Shoulders,SmartParams);
			if (!bStreetMotion && USpaceAnimInstance::ShouldApplyStraightenSpine(bMetaHumanActive, bSealedHardSuit))
			{
				if (bMetaHumanActive)
				{
					GStraightenSpineMetaHumanCalls.fetch_add(1, std::memory_order_relaxed);
				}
				StraightenSpine(Output.Pose, 0.3f);
			}

			// Phase B procedural Smart-Object & MetaHuman Pose Layer (active seated/standing IK + pre-GASP fallback).
			// Runs cleanly without ever calling SitAstride() or StraightenSpine().
			FSmartObjectPoseParams EffectiveSmartParams = SmartParams;
			EffectiveSmartParams.bCarryFromChest = bMetaHumanActive && Shoulders.Active && Shoulders.Load.Depth>0.
				&& SmartParams.Overlay==ESpaceLocomotionOverlay::CarryCargoCrateTwoHand
				&& SmartParams.EffectiveStance==ESpaceStance::Unarmed && !SmartParams.FieldKit.Active
				&& !SmartParams.bInSmartObject && !bTraversalActiveProxy && !ShipErgonomicProxy.bActive && !Ride.bOn;
			if (bMetaHumanActive && !bIsDeadProxy)
			{
				if (bProxyMotionMatchingActive)
				{
					if (EffectiveSmartParams.CombatEval.bIsLowCover
						&& !(EffectiveSmartParams.CoverPeekMode == 1 && EffectiveSmartParams.CoverPeekBlendAlpha > 0.5f))
					{
						EffectiveSmartParams.bHasCrouchMocapBase = true;
					}
					if (EffectiveSmartParams.CombatEval.bCombatOrCarryActive
						&& !EffectiveSmartParams.CombatEval.bIsCrateCarry
						&& !EffectiveSmartParams.CombatEval.bIsHandToHandGuard)
					{
						EffectiveSmartParams.bHasArmedMocapBase = true;
					}
				}
				if (Total>0.f && !ShipErgonomicProxy.bActive && !bTraversalActiveProxy &&
					FMath::Abs(Breathing.ChestDeg)>.001f)
				{
					// (Somebody with a weapon breathes too, and who aims holds it back.)
					static const bool bPriorFightBreath = FParse::Param(FCommandLine::Get(), TEXT("PriorFightBreath"));
					const bool bFights = EffectiveSmartParams.CombatEval.bCombatOrCarryActive;
					SpaceRespiration::FPose Breath = Breathing;
					if (bFights) { const float Held = bPriorFightBreath ? 0.f : FMath::Lerp(1.f, .35f, AimWeight); Breath.ChestDeg *= Held; Breath.ShoulderCm *= Held; Breath.SlumpDeg *= bPriorFightBreath ? 0.f : 1.f-AimWeight; }
					if (!bFights || !bPriorFightBreath) { ApplyBreath(Output.Pose,Breath); }
				}
				ApplySmartObjectAndMetaHumanPoseLayer(Output.Pose, EffectiveSmartParams, Total > 0.f);

				// GASP Obstacle Traversal Ledge Hand-Plant IK (Vault / Hurdle / Mantle).
				if (bTraversalActiveProxy && bHasTraversalHandPlantComp && TraversalHandPlantIKAlphaProxy > 0.01f)
				{
					ApplyTraversalHandPlantIK(
						Output.Pose,
						TraversalActionProxy,
						TraversalHandPlantCompCm,
						TraversalLeftHandPlantCompCm,
						TraversalRightHandPlantCompCm,
						TraversalHandPlantIKAlphaProxy);
				}

				// Ship Ergonomic Cockpit / HOTAS / MFD / Turret / Engineering / Bunk / Ladder / EVA IK Layer.
				if (ShipErgonomicProxy.bActive)
				{
					ApplyShipErgonomicPoseLayer(Output.Pose, ShipErgonomicProxy);
				}

				// AAA Upgrade 2B: Procedural 5-Archetype Finger Grip Curl Solver (Rifle/Pistol/Cup/Datapad/Crate).
				ApplyHeldPropFingerCurl(
					Output.Pose,
					EffectiveSmartParams,
					SmoothedRightFingerGripAlpha,
					SmoothedLeftFingerGripAlpha,
					LastDeltaSeconds);

				Output.Pose.NormalizeRotations();
			}

			if (bMetaHumanActive && !bIsDeadProxy)
			{
				// Damped 4-segment MetaHuman look-at clamped strictly inside +/-70 deg:
				// spine_04 (15%) + neck_01 (25%) + head (35%) = 75% skeletal, remaining 25% driven by MetaHuman eyes.
				const float TargetYaw = FMath::Clamp(bHasLookTarget ? DampedYaw : HeadYaw, -MaxLookAtRad, MaxLookAtRad);
				float TargetPitch = FMath::Clamp(bHasLookTarget ? DampedPitch : HeadPitch, -MaxLookAtRad, MaxLookAtRad);
				const bool bInWeaponAds = (SmartParams.Overlay == ESpaceLocomotionOverlay::ArmedAimRifle)
					&& (SmartParams.EffectiveStance == ESpaceStance::Rifle || SmartParams.EffectiveStance == ESpaceStance::Pistol);
				if (bInWeaponAds && TargetPitch < 0.0f)
				{
					// Never let LookAt pull the head downward below horizontal eye level during ADS!
					TargetPitch = 0.0f;
				}
				if (FMath::Abs(TargetYaw) > 1.0e-4f || FMath::Abs(TargetPitch) > 1.0e-4f)
				{
					const TCHAR* MetaNames[3] = {TEXT("spine_04"), TEXT("neck_01"), TEXT("head")};
					// A late spinal turn would displace both wrists after the
					// grip solve. On this helm route that share to the neck.
					const float TorsoShare = ShipErgonomicProxy.bPalmFrames ? 0.f : .15f;
					const float MetaShares[3] = {TorsoShare, .4f-TorsoShare, .35f};
					ApplyDistributedLookAt(Output.Pose, TargetYaw * (1.f - DialogueAttention), TargetPitch * (1.f - DialogueAttention), MetaNames, MetaShares, 3);
				}
				if (DialogueAttention > 0.01f || RestingPosture > .01f)
				{
					AttendToSpeaker(Output.Pose, TargetYaw, TargetPitch, DialogueAttention, SpeechCue, RestingPosture);
				}
				if (SmartParams.GreetingSecondsLeft > 0.f)
				{
					ApplyRampGreeting(Output.Pose, SmartParams.GreetingSecondsLeft);
				}
				ApplyServiceGrip(Output.Pose, SmartParams);
				// A full bowl is held level. Both palms on the counter would turn it over with the wrist.
				static const FName FullBowl(TEXT("prop_noodle_bowl"));
				if (SmartParams.CarryKind != EServiceCarry::None && SmartParams.HeldPropId == FullBowl) {}
				else if ((SmartParams.Checkout.Active || SmartParams.Table.Active) && SmartParams.bInSmartObject && SmartParams.bHasRightHandLocal &&
					SmartParams.bHasLeftHandLocal && SmartParams.HandIKAlpha > .01f)
				{
					ApplyCheckoutPose(Output.Pose, SmartParams);
				}
				else if (SmartParams.Work.On() && SmartParams.bInSmartObject && SmartParams.bHasLeftHandLocal && SmartParams.bHasRightHandLocal)
				{
					ApplyBenchHands(Output.Pose, SmartParams);
				}
				// A shopkeeper's right hand leaves and returns to the same
				// work surface. The supporting hand stays in contact.
				if (SmartParams.RoundHand.Active) { ApplyRoundHand(Output.Pose,SmartParams); }

				// Rifle ADS optic eye-line correction: Lyra's MH_MF_Rifle_Idle_ADS was authored for a low
				// iron-sight line (~+12.5 cm), craning neck_01/neck_02 forward and canting the cheek down
				// behind the receiver. SM_rifle v3's elevated top-rail holographic optic sits at +16.4..+17.1 cm
				// (+15.7..+18.5 cm window). Distribute +17.0 deg cervical/skull lift neck-first (neck_01 50%,
				// neck_02 35%, head 15%) plus gentle +4.0 deg upright un-cant (45% / 35% / 20%) so the head
				// rises naturally into a poised heads-up optic weld (~+2.05 cm higher than Pass 2's +9 deg,
				// ~+3.9 cm vs raw Lyra) without tilting the gaze skyward, clipping the stock, or affecting 1P ADS.
				if (bInWeaponAds
					&& SmartParams.EffectiveStance == ESpaceStance::Rifle
					&& !SmartParams.CombatEval.bIsWeaponPistol
					&& SmartParams.UpperBodySuppressWeaponIKAlpha < 0.5f)
				{
					const double AdsLiftAlpha = static_cast<double>(
						FMath::Clamp(1.0f - SmartParams.UpperBodySuppressWeaponIKAlpha * 2.0f, 0.0f, 1.0f));
					const double AdsHeadLiftRad = FMath::DegreesToRadians(17.0 * AdsLiftAlpha);
					const FQuat AdsHeadLiftQ = FQuat::FindBetweenNormals(
						FVector(0.0, 1.0, 0.0),
						FVector(0.0, FMath::Cos(AdsHeadLiftRad), FMath::Sin(AdsHeadLiftRad)));
					const double AdsUnrollRad = FMath::DegreesToRadians(4.0 * AdsLiftAlpha);
					const FQuat AdsUnrollQ = FQuat::FindBetweenNormals(
						FVector::UpVector,
						FVector(FMath::Sin(AdsUnrollRad), 0.0, FMath::Cos(AdsUnrollRad)));

					const bool bHasNeck02 = FindCompactBone(Output.Pose, FName(TEXT("neck_02"))).IsValid();
					if (bHasNeck02)
					{
						const FQuat Neck01Delta = (FQuat::Slerp(FQuat::Identity, AdsUnrollQ, 0.45)
							* FQuat::Slerp(FQuat::Identity, AdsHeadLiftQ, 0.50)).GetNormalized();
						const FQuat Neck02Delta = (FQuat::Slerp(FQuat::Identity, AdsUnrollQ, 0.35)
							* FQuat::Slerp(FQuat::Identity, AdsHeadLiftQ, 0.35)).GetNormalized();
						const FQuat HeadDelta = (FQuat::Slerp(FQuat::Identity, AdsUnrollQ, 0.20)
							* FQuat::Slerp(FQuat::Identity, AdsHeadLiftQ, 0.15)).GetNormalized();
						ApplyCompSpaceDeltaRotation(Output.Pose, FName(TEXT("neck_01")), Neck01Delta);
						ApplyCompSpaceDeltaRotation(Output.Pose, FName(TEXT("neck_02")), Neck02Delta);
						ApplyCompSpaceDeltaRotation(Output.Pose, FName(TEXT("head")), HeadDelta);
					}
					else
					{
						const FQuat Neck01Delta = (FQuat::Slerp(FQuat::Identity, AdsUnrollQ, 0.70)
							* FQuat::Slerp(FQuat::Identity, AdsHeadLiftQ, 0.75)).GetNormalized();
						const FQuat HeadDelta = (FQuat::Slerp(FQuat::Identity, AdsUnrollQ, 0.30)
							* FQuat::Slerp(FQuat::Identity, AdsHeadLiftQ, 0.25)).GetNormalized();
						ApplyCompSpaceDeltaRotation(Output.Pose, FName(TEXT("neck_01")), Neck01Delta);
						ApplyCompSpaceDeltaRotation(Output.Pose, FName(TEXT("head")), HeadDelta);
					}
				}
			}
			else if (!bMetaHumanActive && !bIsDeadProxy && (HeadYaw != 0.f || HeadPitch != 0.f))
			{
				// Legacy mannequin 2-bone neck/head gaze.
				const TCHAR* LegacyNames[2] = {TEXT("neck_01"), TEXT("head")};
				const float LegacyShares[2] = {0.4f, 0.6f};
				ApplyDistributedLookAt(Output.Pose, HeadYaw, HeadPitch, LegacyNames, LegacyShares, 2);
			}

			if (USpaceAnimInstance::ShouldApplySitAstride(Ride.bOn, bInSmartObject) && Ride.bLegsOnly)
			{
				if (bInSmartObject)
				{
					GSitAstrideSmartObjectCalls.fetch_add(1, std::memory_order_relaxed);
				}
				SitAstride(Output.Pose, Ride);
				Output.Pose.NormalizeRotations();
			}

			if (!bStreetMotion && !bMetaHumanActive && !bSealedHardSuit && !bIsDeadProxy && !Ride.bOn && !Daily.bSeated && Daily.Carry.On())
			{
				// Whatever else a plain figure is spared, a load is never without hands.
				ApplyCarry(Output.Pose, Daily, CarryKept, LastDeltaSeconds, DailyShort, DailyBent);
			}
			if (bStreetMotion)
			{
				// The jacket first, and what the hands are at after it, as on the body in full. The other way round it took the hands
				// for free and let them swing: boxes floated before people whose arms hung down.
				static const bool bPriorPlainHands = FParse::Param(FCommandLine::Get(), TEXT("PriorPlainHands"));
				if (!bPriorPlainHands) { FitJacket(Output.Pose,Shoulders,EffectiveSmartParams); }
				if (!bMetaHumanActive)
				{
					CarryKept.bLoad = false;
					if (Daily.Carry.On()) { ApplyCarry(Output.Pose, Daily, CarryKept, LastDeltaSeconds, DailyShort, DailyBent); }
					else { ApplyDaily(Output.Pose, Daily, false, DailyShort, DailyBent); }
				}
				if (bPriorPlainHands) { FitJacket(Output.Pose,Shoulders,EffectiveSmartParams); }
				Output.Pose.NormalizeRotations();
			}
			// AAA Upgrade 3C: Pose-Snapshot Mode-Transition Crossfade (0.20s SmoothStep)
			// Eliminates 1-frame pops whenever switching Motion Matching <-> Seated <-> Cover <-> CQC <-> Air.
			if (bMetaHumanActive)
			{
				const bool bIsSeatedBranch = SmartParams.bHasSeatedMocapBase
					|| (bInSmartObject && (SmartParams.bHasSeatHipTarget || IsSeatedSlotKind(SmartParams.ActiveSlotKind)));
				const bool bIsCoverBranch = SmartParams.CombatEval.bIsLowCover || SmartParams.CombatEval.bIsHighCover;
				const bool bIsCqcBranch = bMeleeStrikeOverride || SmartParams.CombatEval.bIsHandToHandGuard;

				ESpacePoseBranch CurrentBranch = ESpacePoseBranch::FallbackLocomotion;
				if (bIsDeadProxy)
				{
					CurrentBranch = ESpacePoseBranch::Death;
				}
				else if (bTraversalActiveProxy)
				{
					CurrentBranch = ESpacePoseBranch::Traversal;
				}
				else if (bInAirProxy)
				{
					CurrentBranch = ESpacePoseBranch::Air;
				}
				else if (ShipErgonomicProxy.bActive)
				{
					CurrentBranch = ESpacePoseBranch::ShipErgonomic;
				}
				else if (bIsSeatedBranch)
				{
					CurrentBranch = ESpacePoseBranch::Seated;
				}
				else if (bIsCoverBranch)
				{
					CurrentBranch = ESpacePoseBranch::Cover;
				}
				else if (bIsCqcBranch)
				{
					CurrentBranch = ESpacePoseBranch::CQC;
				}
				else if (bProxyMotionMatchingActive)
				{
					CurrentBranch = ESpacePoseBranch::MotionMatching;
				}

				const int32 NumBones = Output.Pose.GetNumBones();
				const float PilotFade = static_cast<float>(SmartParams.Transition.Crossfade);
				const auto OnFeet = [](const ESpacePoseBranch Branch) { return Branch == ESpacePoseBranch::MotionMatching || Branch == ESpacePoseBranch::FallbackLocomotion || Branch == ESpacePoseBranch::Cover || Branch == ESpacePoseBranch::CQC; };
				// (Bodies out of sight are taken away and made anew, or stand still unlooked at: how they are found is how they have been. Sitters used to stand for a moment and sink into the chair each time one turned round to them.)
				static const bool bPriorFound = FParse::Param(FCommandLine::Get(), TEXT("PriorFound"));
				const bool bFound = !bPriorFound && SmartParams.bNotPlayer && Looks < 3;
				if (LastDeltaSeconds > 0.f && Looks < 3) { ++Looks; }
				if (!bFound) { BodyLast.bTook = false; }
				// (And so with whatever fades in: aim, gaze and the hand on the weapon began at nothing, and the arms leapt into the hold at the second look.)
				static const bool bPriorFoundAim = FParse::Param(FCommandLine::Get(), TEXT("PriorFoundAim"));
				const bool bFoundAim = bFound && !bPriorFoundAim;
				// (Only the first look may show anything at all. What changes at the second or third is seen to change: whoever took fright as one turned to them was standing in one frame and crouching in the next.)
				static const bool bPriorFirstLook = FParse::Param(FCommandLine::Get(), TEXT("PriorFirstLook"));
				const bool bKnown = !bPriorFirstLook && bFound && Looks > 1 && CarriesOn() && OnFeet(LastPoseBranch) && OnFeet(CurrentBranch);
				// (combat) On the way to the ground and up from it, or in a slide, motions are not joined in the end. One aiming stance gave way to the other there and the hips turned by thirty degrees in one frame.
				static const bool bPriorLowSwap = FParse::Param(FCommandLine::Get(), TEXT("PriorLowSwap"));
				const bool bLowSwap = !bPriorLowSwap && !bFound && SmartParams.bNotPlayer && (SmartParams.Fight.Prone > .001 || SmartParams.Fight.Slide > .001 || SmartParams.Fight.Over > .001)
					&& LastShownClip.IsValid() && LastShownClip != CurrentMatchedClip && LastEvaluatedPoseLocal.Num() == NumBones;
				if (bLowSwap) { ModeFadeSnapshotLocal = LastEvaluatedPoseLocal; ModeFadeElapsedSec = 0.f; ModeFadeLength = .26f; }
				if (bFound && !bKnown)
				{
					ModeFadeElapsedSec = ModeFadeLength; bMotionCut = BodyLast.bTook;
					// (Whoever goes on from the simpler body they had is not found: begun anew at each of these looks, the join was gone after one frame.)
					if (!BodyLast.bTook) { BodyLast.Anew(); }
				}
				else if (CarriesOn() && OnFeet(LastPoseBranch) && OnFeet(CurrentBranch))
				{
					bMotionCut |= bKnown || LastPoseBranch != CurrentBranch || PilotFade > 0.f || SmartParams.Posture.Started;
				}
				else if (LastPoseBranch != ESpacePoseBranch::None
					&& (LastPoseBranch != CurrentBranch || PilotFade > 0.f || SmartParams.Posture.Started)
					&& LastEvaluatedPoseLocal.Num() == NumBones)
				{
					ModeFadeSnapshotLocal = LastEvaluatedPoseLocal;
					ModeFadeElapsedSec = 0.0f;
					const auto Locomotion = [](ESpacePoseBranch Branch)
					{
						return Branch == ESpacePoseBranch::MotionMatching || Branch == ESpacePoseBranch::FallbackLocomotion;
					};
					// A frozen pose consumes most of a footfall at running speed.
					// Body modes may take their time. Switching gait sources may not.
					ModeFadeLength = Locomotion(LastPoseBranch) && Locomotion(CurrentBranch)
						? FMath::Clamp(.14f-.00024f*SmartParams.GroundSpeedCm, .054f, .14f) : ModeFadeDurationSec;
					if (PilotFade > 0.f && Locomotion(LastPoseBranch) && Locomotion(CurrentBranch))
					{
						ModeFadeLength = PilotFade;
					}
					if (SmartParams.Posture.Started) { ModeFadeLength=.134f; }
				}
				LastPoseBranch = CurrentBranch;

				if (ModeFadeElapsedSec < ModeFadeLength && ModeFadeSnapshotLocal.Num() == NumBones)
				{
					ModeFadeElapsedSec += FMath::Max(LastDeltaSeconds, 0.0f);
					const float RawFadeT = FMath::Clamp(ModeFadeElapsedSec / ModeFadeLength, 0.0f, 1.0f);
					const float SmoothFadeT = FMath::SmoothStep(0.0f, 1.0f, RawFadeT);
					if (SmoothFadeT < 0.999f)
					{
						for (int32 i = 0; i < NumBones; ++i)
						{
							FTransform& Dst = Output.Pose[FCompactPoseBoneIndex(i)];
							const FTransform& Src = ModeFadeSnapshotLocal[i];
							Dst.SetTranslation(FMath::Lerp(Src.GetTranslation(), Dst.GetTranslation(), static_cast<double>(SmoothFadeT)));
							Dst.SetRotation(FQuat::Slerp(Src.GetRotation(), Dst.GetRotation(), static_cast<double>(SmoothFadeT)).GetNormalized());
							Dst.SetScale3D(FMath::Lerp(Src.GetScale3D(), Dst.GetScale3D(), static_cast<double>(SmoothFadeT)));
						}
					}
				}

				if (Total > 0.f && NumBones > 0)
				{
					Output.Pose[FCompactPoseBoneIndex(0)] = FTransform::Identity;
				}
				Output.Pose.NormalizeRotations();

				LastEvaluatedPoseLocal.SetNumUninitialized(NumBones);
				for (int32 i = 0; i < NumBones; ++i)
				{
					LastEvaluatedPoseLocal[i] = Output.Pose[FCompactPoseBoneIndex(i)];
				}

				// Keep the transition snapshot before the procedural foot pass.
				// Capturing the solved knees feeds the previous correction back
				// into the next frame. Blending after IK also releases a planted
				// boot as soon as the pose source changes at a stop or reversal.
				if (!bIsDeadProxy && !Ride.bOn)
				{
					if (bMetaHumanActive && CurrentBranch == ESpacePoseBranch::FallbackLocomotion) { FitStep(Output.Pose, PaceStep, SmartParams.StepSize, SmartParams.StepWalks, SmartParams.StepWay, 1.f-SmartParams.ArmsOnBody, LastDeltaSeconds); }
					static const bool bFeetCost = FParse::Param(FCommandLine::Get(), TEXT("FeetCost"));
					const uint64 FeetFrom = bFeetCost ? FPlatformTime::Cycles64() : 0;
					ApplyUniversalFootLockIK(Output.Pose, EffectiveSmartParams, SmoothedFootPelvisDropCm, StrideAnchors, LastDeltaSeconds);
					if (bFeetCost)
					{
						static std::atomic<uint64> Spent{0}; static std::atomic<int32> Times{0};
						Spent += FPlatformTime::Cycles64()-FeetFrom;
						if (const int32 N = ++Times; N % 3000 == 0) { UE_LOG(LogTemp, Display, TEXT("[feet cost] %.1f us a person (%d)"), FPlatformTime::ToMilliseconds64(Spent.exchange(0))*1000./3000., N); }
					}
					static const bool bTellFeet = FParse::Param(FCommandLine::Get(), TEXT("TurnFeet"));
					if (bTellFeet && LastDeltaSeconds > 0.f && SmartParams.GroundSpeedCm < 40.f)
					{
						const FVector At = SmartParams.MeshInSupport.GetLocation();
						const auto& A = StrideAnchors;
						const FCompactPoseBoneIndex L = FindCompactBone(Output.Pose, TEXT("ball_l")), R = FindCompactBone(Output.Pose, TEXT("ball_r"));
						const FVector Lp = L.IsValid() ? GetBoneCompTransform(Output.Pose, L).GetLocation() : FVector::ZeroVector, Rp = R.IsValid() ? GetBoneCompTransform(Output.Pose, R).GetLocation() : FVector::ZeroVector;
						UE_LOG(LogTemp, Display, TEXT("[feet] at %.0f %.0f %.0f v %.1f dt %.3f d %.3f turning %d active %d swing %d yaw %.2f %.2f shift %.1f %.1f transfer %d first %d take %d resident %d low %d stand %.2f clip %s balls %.1f %.1f %.1f | %.1f %.1f %.1f"),
							At.X, At.Y, At.Z, SmartParams.GroundSpeedCm, SmartParams.ContactDeltaSeconds, A.Delta0, A.Turn.bTurning, A.bActive, A.Turn.Swing, A.Turn.Yaw[0], A.Turn.Yaw[1], A.Shift[0].Size2D(), A.Shift[1].Size2D(),
							A.Transfer.Active, A.FirstPlant, int32(SmartParams.Transition.Take), SmartParams.bResidentStride, SmartParams.bEnableFootLock, StandJoin.Age, *GetNameSafe(CurrentMatchedClip.Get()), Lp.X, Lp.Y, Lp.Z, Rp.X, Rp.Y, Rp.Z);
					}
					BodyLast.ArmsWere(Output.Pose);
					FitJacket(Output.Pose,Shoulders,EffectiveSmartParams,UpperBody.bSpeakingGesture ? UpperBody.Weight : 0.f,
						Total>0.f ? FMath::Max(UpperBody.Weight,IdleBreak.Weight) : 1.f);
					if (CurrentBranch==ESpacePoseBranch::Seated && Total>0.f && EffectiveSmartParams.bHasSeatedMocapBase
						&& EffectiveSmartParams.BenchFeet.Active)
					{
						ApplyBenchContacts(Output.Pose,EffectiveSmartParams);
					}
					if (bMetaHumanActive && SmartParams.FieldKit.Active) { ApplyCourierGrip(Output.Pose,SmartParams.FieldKit); }
					else if (SmartParams.ScannerGrip > .001f) { ApplyReceiverGrip(Output.Pose,SmartParams); }
					else if (bMetaHumanActive && SmartParams.Panel.Touch.Weight>.001 && SmartParams.TabletRead <= .001f) { ApplyPanelPress(Output.Pose,SmartParams.Panel); }
					else if (Total>0.f && bMetaHumanActive && UpperBody.Weight<.001f && IdleBreak.Weight<.001f)
					{
						RelaxWalkingHands(Output.Pose,EffectiveSmartParams);
					}
					if (bMetaHumanActive && SmartParams.TabletHold > .001f)
					{
						ApplyTabletHold(Output.Pose, SmartParams.TabletHold, SmartParams.TabletRead, SmartParams.TabletGlance, SmartParams.Panel.Touch);
					}
					// A clip layer may hold the arms back part way (a crouch does). Only a reload,
					// a draw or another job for the hands takes the weapon off its line.
					const float Hands = 1.f - FMath::SmoothStep(.35f, .8f, SmartParams.UpperBodySuppressWeaponIKAlpha);
					const bool bArmed = SmartParams.bWeaponInHandR && !bTraversalActiveProxy && !SmartParams.CombatEval.bIsHandToHandGuard;
					// Behind cover the clips themselves say when the weapon comes up over the edge.
					const FCover& Cover = SmartParams.Cover;
					// (Nor is it brought up, or drawn, toward somebody behind them: they turn first. Drawn at that, a pistol came out at their back.)
					static const bool bPriorDrawTurn = FParse::Param(FCommandLine::Get(), TEXT("PriorDrawTurn"));
					const bool bComesRound = SmartParams.FightTake != nullptr && FMath::Abs(SmartParams.FightTakeLeft) > .5f; // (the feet bring it round, not the arms)
					// (And once up it does not stay on somebody they have since turned their back to: the right arm went through the chest after them. Down with it, and round first.)
					static const bool bPriorAimBehind = FParse::Param(FCommandLine::Get(), TEXT("PriorAimBehind"));
					const bool bStillFaced = bPriorAimBehind || FMath::Abs(FMath::Atan2(SmartParams.AimComp.X, SmartParams.AimComp.Y)) < 1.5;
					const bool bFaced = !bComesRound && (bPriorDrawTurn || !SmartParams.bNotPlayer || (AimWeight > .3f && bStillFaced) || Cover.Weight > .5f || SmartParams.AimComp.Size2D() < .3
						|| FMath::Abs(FMath::Atan2(SmartParams.AimComp.X, SmartParams.AimComp.Y)) < 1.05);
					const bool bPointing = bArmed && bFaced && SmartParams.bTakesAim
						&& (Cover.Weight > .5f || SmartParams.Overlay == ESpaceLocomotionOverlay::ArmedAimRifle || SmartParams.bOwnEyes || BarrelOff(Output.Pose, SmartParams) < 40.);
					static const bool bPriorJoin = FParse::Param(FCommandLine::Get(), TEXT("PriorPoseJoin"));
					if (bMetaHumanActive && !bPriorJoin && !CarriesOn() && CurrentBranch != ESpacePoseBranch::Seated && CurrentBranch != ESpacePoseBranch::ShipErgonomic)
					{
						const uint32 Key = static_cast<uint32>(SmartParams.Overlay) | static_cast<uint32>(SmartParams.EffectiveStance) << 8
							| (SmartParams.bWeaponInHandR ? 1u : 0u) << 16;
						Join.Apply(Output.Pose, Key, LastDeltaSeconds);
						static const bool bPriorRunJoin = FParse::Param(FCommandLine::Get(), TEXT("PriorRunJoin"));
						if (!bPriorRunJoin && !SmartParams.bOwnEyes) { static const bool bShortStep = FParse::Param(FCommandLine::Get(), TEXT("PriorRunLatch")); RunJoin.Apply(Output.Pose, SmartParams.GroundSpeedCm, bShortStep ? LastDeltaSeconds : TrueDeltaSeconds); }
					}
					else { Join.Last.Reset(); RunJoin.bHas = false; }
					// Behind something and not out from it, the weapon is not at the eye, and it keeps its line through a change of magazine.
					const float Line = FMath::Max(Hands, Cover.Weight);
					const double Sighted = (1.-Cover.Weight*(1.-FMath::SmoothStep(.45, .95, Cover.Out)))*(1.-SmartParams.Fight.Low);
					FClipFeet Clip;
					if (Cover.Weight > .001f || SmartParams.Fight.Over > .001 || SmartParams.Fight.OverLegs > .001 || SmartParams.Fight.Prone > .001) { Clip.Note(Output.Pose); }
					if (Cover.Weight > .001f) { CoverTrunk(Output.Pose, Cover, CoverKept.Room); }
					if (SmartParams.Fight.Over > .001) { FightOverTrunk(Output.Pose, SmartParams.Fight); }
					if (SmartParams.Fight.Prone > .001) { FightProneTrunk(Output.Pose, SmartParams.Fight); }
					{
						// Whatever the clip does with the back, on target they lean into the weapon. On the move the clip knows best.
						static const bool bPriorBrace = FParse::Param(FCommandLine::Get(), TEXT("PriorBrace"));
						const FVector Ahead = SmartParams.AimComp.GetSafeNormal2D();
						double Wanted = 0.;
						if (bPointing && !bPriorBrace && bMetaHumanActive && !SmartParams.bOwnEyes && !Ahead.IsZero()
							&& !SmartParams.CombatEval.bIsLowCover && !SmartParams.CombatEval.bIsHighCover)
						{
							const double Standing = 1.-FMath::SmoothStep(110.,260.,static_cast<double>(SmartParams.GroundSpeedCm));
							const double Goal = FMath::DegreesToRadians(SmartParams.CombatEval.bIsWeaponPistol ? 11.5 : 9.5);
							Wanted = FMath::Clamp(Goal-TrunkLean(Output.Pose,Ahead),-.03,.33)*Standing*Hands*(1.-Cover.Weight);
						}
						Brace = bFoundAim ? static_cast<float>(Wanted) : FMath::FInterpTo(Brace,static_cast<float>(Wanted),LastDeltaSeconds,7.f);
						// (With somebody behind them all at once, the lean they had went along with the line of aim: bent backwards in one frame, face to the sky.)
						static const bool bPriorLeanWay = FParse::Param(FCommandLine::Get(), TEXT("PriorLeanWay"));
						if (bPriorLeanWay || !SmartParams.bNotPlayer) { if (!Ahead.IsZero()) { BraceForward(Output.Pose,Ahead,Brace); } }
						else
						{
							BraceLean = bFoundAim ? Ahead*Wanted : FMath::VInterpTo(BraceLean,Ahead*Wanted,LastDeltaSeconds,7.f);
							const double Much = BraceLean.Size2D();
							if (Much > .002) { const bool bBack = (BraceLean | Ahead) < 0. && Wanted < 0.; const FVector Way = BraceLean.GetSafeNormal2D(); BraceForward(Output.Pose,bBack ? -Way : Way,bBack ? -Much : Much); }
						}
					}
					static const bool bPriorGaze = FParse::Param(FCommandLine::Get(), TEXT("PriorGaze"));
					GazeWeight = FMath::FInterpTo(GazeWeight, bArmed && !bPriorGaze && !SmartParams.AimComp.IsNearlyZero() ? Line*(bPointing ? 1.f : .85f) : 0.f,
						bFoundAim ? 10.f : LastDeltaSeconds, 9.f);
					FVector Looks = SmartParams.GazeComp.IsZero() ? SmartParams.AimComp : SmartParams.GazeComp;
					static const bool bPriorNeckPace = FParse::Param(FCommandLine::Get(), TEXT("PriorLeanWay"));
					if (SmartParams.bNotPlayer && !bPriorNeckPace && !Looks.IsNearlyZero())
					{
						// Round by the side and no faster than a neck goes. (The far way about behind them: whichever shoulder they look over already.)
						double Yaw = FMath::Atan2(-Looks.X, Looks.Y); const double Pitch = FMath::Atan2(Looks.Z, Looks.Size2D());
						if (FMath::Abs(Yaw) > 2.4 && bNeckKnown && NeckYaw*Yaw < 0.) { Yaw = -Yaw; }
						Yaw = FMath::Clamp(Yaw, -1.13, 1.13);
						const double Most = FMath::DegreesToRadians(430.)*TrueDeltaSeconds, Part = 1.-FMath::Exp(-16.*TrueDeltaSeconds);
						if (!bNeckKnown || bFoundAim || GazeWeight < .05f) { NeckYaw = Yaw; NeckPitch = Pitch; bNeckKnown = true; }
						else { NeckYaw += FMath::Clamp((Yaw-NeckYaw)*Part, -Most, Most); NeckPitch += FMath::Clamp((Pitch-NeckPitch)*Part, -Most, Most); }
						Looks = FVector(-FMath::Sin(NeckYaw)*FMath::Cos(NeckPitch), FMath::Cos(NeckYaw)*FMath::Cos(NeckPitch), FMath::Sin(NeckPitch));
					}
					else { bNeckKnown = false; }
					if (GazeWeight > .01f) { FaceAlong(Output.Pose, Looks, GazeWeight, SmartParams.bWeaponShouldered ? 5.*AimWeight*Sighted : 0.); }
					AimWeight = FMath::FInterpTo(AimWeight, bPointing ? Line : 0.f, LastDeltaSeconds, 14.f);
					// (Up from the ground they come into the finished stance: LaidJoin leads there. Faded in on top of that, the grip went after a rifle that still
					// hung, and for six frames the left arm swung round behind their back.)
					static const bool bPriorUpHold = FParse::Param(FCommandLine::Get(), TEXT("PriorUpHold"));
					const bool bUpAgain = SettleFor > 0 && !bPriorUpHold;
					if (SettleFor > 0 && LastDeltaSeconds > 0.f) { --SettleFor; }
					if (bUpAgain && bPointing) { AimWeight = Line; }
					if (bFoundAim) { AimWeight = bPointing ? Line : 0.f; }
					if (AimWeight > .01f && SmartParams.bWeaponInHandR)
					{
						if (SmartParams.bNotPlayer && bMetaHumanActive && SmartParams.Fight.Prone < .3) { KeepAim(Output.Pose, SmartParams, AimKept, TrueDeltaSeconds); }
						AimWeapon(Output.Pose, SmartParams, AimWeight, SightLift*AimWeight*Sighted);
						if (Cover.Weight > .001f) { CarryHand(Output.Pose, CoverLift(Output.Pose, SmartParams)*AimWeight); CoverPistol(Output.Pose, SmartParams, AimWeight); }
						if (!bPriorGaze && !SmartParams.bOwnEyes)
						{
							// The weapon comes up to the eye and the neck settles down onto the stock.
							const FVector Gap = SightGap(Output.Pose, SmartParams);
							const FVector Wanted = (SightLift+Gap*(SmartParams.bWeaponShouldered ? .6 : 1.)).GetClampedToMaxSize(SmartParams.bWeaponShouldered ? 7. : 16.)*Sighted;
							SightLift = FMath::VInterpTo(SightLift, Wanted, LastDeltaSeconds, 10.f);
							EyeLean = FMath::VInterpTo(EyeLean, SmartParams.bWeaponShouldered ? (-Gap*AimWeight).GetClampedToMaxSize(9.)*Sighted : FVector::ZeroVector, LastDeltaSeconds, 10.f);
						}
						else { SightLift = EyeLean = FVector::ZeroVector; }
					}
					else
					{
						SightLift = FVector::ZeroVector;
						AimKept.bHas = false; AimKept.Twist = 0.;
						EyeLean = FMath::VInterpTo(EyeLean, FVector::ZeroVector, LastDeltaSeconds, 10.f);
					}
					static const bool bPriorStock = FParse::Param(FCommandLine::Get(), TEXT("PriorStock"));
					{
						// Hold the stock in only while the barrel is roughly forward. A run carries it across the body.
						const bool bReady = bArmed && !bPointing && !bPriorStock && SmartParams.bWeaponShouldered && !SmartParams.AimComp.IsNearlyZero();
						const double Carry = bReady ? Hands*(1.-FMath::SmoothStep(40.,58.,BarrelOff(Output.Pose, SmartParams))) : 0.;
						FVector Move = Carry > .01 ? StockGap(Output.Pose, SmartParams).GetClampedToMaxSize(16.)*Carry : FVector::ZeroVector;
						if (bArmed && bPointing && !bPriorStock && SmartParams.bWeaponShouldered && !SmartParams.bOwnEyes && !SmartParams.AimComp.IsNearlyZero())
						{
							// On target the sights settle where the stock lies. What is left is to draw it back until it meets the shoulder.
							const FVector Back = -SmartParams.AimComp.GetSafeNormal();
							Move = Back*FMath::Clamp(FVector::DotProduct(StockGap(Output.Pose, SmartParams), Back), 0., 8.)*AimWeight*Sighted;
						}
						StockMove = FMath::VInterpTo(StockMove, Move, LastDeltaSeconds, 11.f);
						if (bArmed && SmartParams.bWeaponShouldered) { CarryHand(Output.Pose, StockMove); }
					}
					LeanEyes(Output.Pose, EyeLean, 24.);
					if (SmartParams.EyeHold > .001 && SmartParams.bWeaponInHandR) { HoldToEye(Output.Pose, SmartParams); }
					static const bool bPriorCarry = FParse::Param(FCommandLine::Get(), TEXT("PriorFightCarry"));
					// (And for a second beyond it. Let go of in the same moment as a vault or a run began, the hips sprang up by a foot in one frame.)
					static const bool bPriorCarriesOn = FParse::Param(FCommandLine::Get(), TEXT("PriorCarriesOn"));
					FightCarry.Past = SmartParams.bFighting ? 0. : FightCarry.Past+TrueDeltaSeconds;
					const bool bCarried = !bPriorCarry && (SmartParams.bFighting || (!bPriorCarriesOn && FightCarry.bHips && FightCarry.Past < 1.2 && bMetaHumanActive && !SmartParams.bOwnEyes));
					if (SmartParams.Fight.bOn && SmartParams.Fight.Up > .001) { FightUp(Output.Pose, SmartParams.Fight, SmartParams); }
					if (bCarried) { CarryOver(Output.Pose, FightCarry, SmartParams, TrueDeltaSeconds); }
					else { FightCarry.bHas = FightCarry.bHips = false; }
					if (SmartParams.Fight.bOn) { FightGive(Output.Pose, Give, SmartParams.Fight, SmartParams, TrueDeltaSeconds); }
					else if (Give.Hits >= 0) { Give.Rest(); }
					static const bool bPriorFace = FParse::Param(FCommandLine::Get(), TEXT("PriorFaceClear"));
					if (SmartParams.bFighting && SmartParams.bWeaponInHandR && !bPriorFace)
					{
						const FVector Clear = FaceGap(Output.Pose, SmartParams)*(1.-FMath::Clamp(AimWeight*Sighted, 0., 1.))*(1.-SmartParams.Fight.Over);
						FaceMove = FMath::VInterpTo(FaceMove, Clear, TrueDeltaSeconds, 20.f);
						if (FaceMove.SizeSquared() > .0025) { CarryHand(Output.Pose, FaceMove); }
					}
					else { FaceMove = FVector::ZeroVector; }
					const bool bLowPistol = SmartParams.CombatEval.bIsWeaponPistol && EffectiveSmartParams.bHasArmedMocapBase && !bPointing;
					// At a run it is held in both hands, close and low.
					static const bool bPriorRunPistol = FParse::Param(FCommandLine::Get(), TEXT("PriorRunPistol"));
					const bool bRunsPistol = bLowPistol && !bPriorRunPistol && SmartParams.bFighting && SmartParams.bWeaponInHandR && SmartParams.ReloadAt < 0. && Cover.Weight < .3f && SmartParams.Fight.Over < .1 && SmartParams.Fight.Slide < .1
						&& SmartParams.Fight.HandWeight < .1 && SmartParams.GroundSpeedCm > (PistolRun > .5f ? 110.f : 170.f);
					PistolRun = FMath::FInterpConstantTo(PistolRun, bRunsPistol ? 1.f : 0.f, TrueDeltaSeconds, 4.5f);
					if (PistolRun > .001f && SmartParams.bWeaponInHandR) { RunPistol(Output.Pose, SmartParams, FMath::SmoothStep(0., 1., static_cast<double>(PistolRun))); }
					// A lowered pistol is one-handed or two-handed as the clip has it. Where the other hand is all but there, it holds on.
					float LowHold = 1.f;
					if (bLowPistol && SmartParams.bSupportInHandR)
					{
						const FCompactPoseBoneIndex Holding = FindCompactBone(Output.Pose, FName(TEXT("hand_r"))), Other = FindCompactBone(Output.Pose, FName(TEXT("hand_l")));
						const double Gap = Holding.IsValid() && Other.IsValid() ? FVector::Dist((SmartParams.SupportInHandR*GetBoneCompTransform(Output.Pose, Holding)).GetLocation(),
							GetBoneCompTransform(Output.Pose, Other).GetLocation()) : 100.;
						LowHold = FMath::Max(PistolRun, 1.f-FMath::SmoothStep(10.f, 19.f, static_cast<float>(Gap)));
					}
					const float SupportWanted = (1.f-Daily.Weight)*LowHold*(1.f-static_cast<float>(FMath::Clamp(SmartParams.Fight.ProneUp, 0., 1.)))*(1.f-static_cast<float>(FMath::SmoothStep(0., .35, SmartParams.Fight.HandWeight)))*(1.f-static_cast<float>(SmartParams.SwapWeight))*(SmartParams.bSupportInHandR && !bTraversalActiveProxy
						&& (SmartParams.CombatEval.bUseTwoHandGrip || (bLowPistol && LowHold > .5f)) && !SmartParams.CombatEval.bIsCrateCarry && !SmartParams.CombatEval.bIsHandToHandGuard
						? Hands : 0.f)*(Cover.bLow && !OneHandOver(Cover, SmartParams.bWeaponShouldered) ? 1.f : 1.f-static_cast<float>(FMath::SmoothStep(.1, .5, Cover.Blind)*Cover.Weight));
					// (combat) Back to the weapon the hand takes its third of a second. (Half of the way in one frame: from the chest or a wound it was flung round behind the hip and up to the fore-end.)
					static const bool bPriorHandBack = FParse::Param(FCommandLine::Get(), TEXT("PriorHandBack"));
					const bool bEases = !bPriorHandBack && SmartParams.Fight.bOn && SmartParams.bNotPlayer && !bUpAgain && !bFoundAim && SupportWanted > SupportWeight;
					// (How far along it is, from what it has: smooth step, the other way about.)
					const float SupportBack = .5f-FMath::Sin(FMath::Asin(FMath::Clamp(1.f-2.f*SupportWeight, -1.f, 1.f))/3.f)+LastDeltaSeconds*3.2f;
					SupportWeight = bUpAgain || bFoundAim ? SupportWanted : bEases ? FMath::Min(SupportWanted, FMath::SmoothStep(0.f, 1.f, SupportBack)) : FMath::FInterpTo(SupportWeight, SupportWanted, LastDeltaSeconds, 16.f);
					if (SupportWeight > .01f && SmartParams.bSupportInHandR)
					{
						const float Error = SeatSupportHand(Output.Pose, SmartParams.SupportInHandR,
							SmartParams.WeaponInHandR.GetUnitAxis(EAxis::X), SmartParams.bWeaponShouldered ? 10.f : 0.f, SupportWeight);
						SupportErrorCm = SupportWeight > .98f ? Error : -1.f;
					}
					else { SupportErrorCm = -1.f; }
					if (SmartParams.ReloadAt >= 0.) { ChangeMagazine(Output.Pose, SmartParams); }
					// (A hand on a wound goes there once the legs are where they will be shown: put on a thigh that was still upright, it ended up inside the bent one.)
					static const bool bPriorWound = FParse::Param(FCommandLine::Get(), TEXT("PriorWoundHand"));
					const bool bHandLate = !bPriorWound && SmartParams.Fight.Hand == SpaceFightBody::EHand::Wound && SmartParams.ReloadAt < 0.;
					if (SmartParams.ReloadAt < 0. && SmartParams.Fight.HandWeight > .001 && !bHandLate) { FightHand(Output.Pose, SmartParams.Fight, SmartParams.Cover); }
					if (Cover.Weight > .001f) { CoverTuck(Output.Pose, Cover, SmartParams.bWeaponShouldered, SmartParams.Fight.Hand == SpaceFightBody::EHand::Wound ? SmartParams.Fight.HandWeight : 0.); CoverSettle(Output.Pose, SmartParams, CoverKept, FightCarry, Clip, !bCoverHeld, TrueDeltaSeconds); }
					else if (bCarried)
					{
						const FCompactPoseBoneIndex Hips = FindCompactBone(Output.Pose, FName(TEXT("pelvis")));
						if (Hips.IsValid())
						{
							const FVector Late = FightCarry.Hips(GetBoneCompTransform(Output.Pose, Hips).GetLocation(), SmartParams.BodyToWorld, FVector::ZeroVector, TrueDeltaSeconds);
							const FCompactPoseBoneIndex Above = Output.Pose.GetParentBoneIndex(Hips);
							Output.Pose[Hips].AddToTranslation(Above.IsValid() ? GetBoneCompTransform(Output.Pose, Above).InverseTransformVector(Late) : Late);
						}
					}
					bCoverHeld = Cover.Weight > .001f;
					if (SmartParams.SwapWeight > .001)
					{
						SwapWeapons(Output.Pose, Output.Curve, SmartParams);
						if (Cover.Weight > .001f) { CoverHandsOut(Output.Pose, SmartParams.Cover, SmartParams.bSwapThrows, SwapElbows, GFrameCounter > SwapElbowsFrame+8, TrueDeltaSeconds); SwapElbowsFrame = GFrameCounter; }
					}
					if (SmartParams.Fight.Slide > .001) { FightSlide(Output.Pose, SmartParams.Fight); }
					if (FMath::Max(SmartParams.Fight.Over, SmartParams.Fight.OverLegs) > .001) { FightOverLegs(Output.Pose, SmartParams.Fight, Cover.Weight > .001f ? nullptr : &Clip); }
					if (SmartParams.Fight.Prone > .001) { FightProneLegs(Output.Pose, SmartParams.Fight, Cover.Weight > .001f ? nullptr : &Clip); }
					if (SmartParams.Fight.ProneUp > .001) { FightProneHand(Output.Pose, SmartParams.Fight); }
					if (bHandLate && SmartParams.Fight.HandWeight > .001) { FightHand(Output.Pose, SmartParams.Fight, SmartParams.Cover); }
					if (SmartParams.Fight.Prone > .3) { FreeHandOnFloor(Output.Pose); }
					static const bool bPriorCower = FParse::Param(FCommandLine::Get(), TEXT("PriorCower"));
					ApplySeaLegs(Output.Pose, Sea, SeaStanding, SeaHands);
					if (Kneeling > 0.f)
					{
						SpaceBenchWork::FBody Bent = FloorWork.Now().Body;
						if (Yielding > 0.f)
						{
							// Straight up, but not a statue: out of breath to begin with, the trunk is never quite still, and now and then they look round at who has them.
							static const bool bPriorStill = FParse::Param(FCommandLine::Get(), TEXT("PriorYieldStill"));
							Bent = {}; Bent.Lean = -.60*Yielding;
							if (!bPriorStill)
							{
								const double T = YieldFor, Spent = FMath::Exp(-T/14.), Phase = YieldPhase;
								const double Look = FMath::Sin(T*.43+Phase)+.6*FMath::Sin(T*.71+Phase*2.3);
								BreathAt += TrueDeltaSeconds*FMath::Lerp(1.7, 3.6, Spent);
								Bent.Lean += Yielding*FMath::Lerp(.010, .032, Spent)*FMath::Sin(BreathAt);
								Bent.Turn += Yielding*.07*FMath::Sin(T*.31+Phase*1.7);
								Bent.Glance += Yielding*.38*FMath::Sign(Look)*FMath::SmoothStep(.55, 1.25, FMath::Abs(Look));
								Bent.Nod += Yielding*(.10+.05*FMath::Sin(T*.23+Phase));
								YieldGlance = .38*FMath::Sign(Look)*FMath::SmoothStep(.55, 1.25, FMath::Abs(Look));
							}
						}
						else if (Daily.bOn) { const SpaceDaily::FBody& B = Daily.Shown.Body; const double W = Daily.Weight; Bent.Lean = B.Lean*W; Bent.Turn = B.Turn*W; Bent.Side = B.Side*W; Bent.Glance = B.Glance*W; Bent.Nod = B.Nod*W; }
						ApplyGroundLegs(Output.Pose, true, Kneeling, Bent);
						ApplyGroundHands(Output.Pose, FloorWork.Now(), Kneeling*(1.f-Daily.Weight), SmartParams.HeldPropId != NAME_None);
					}
					else if (Huddling > 0.f) { ApplyGroundLegs(Output.Pose, false, Huddling, {}); }
					if (Yielding > 0.f) { HandsBehindHead(Output.Pose, FMath::SmoothStep(0.f, 1.f, Yielding), FMath::SmoothStep(0.f, 1.f, Clasping)); }
					CoverHead(Output.Pose, bPriorCower ? 0.f : FMath::SmoothStep(.12f, 1.f, Huddling));
					{
						// Nobody waits about on bent knees, busy or not. (With a weapon up they do.)
						static const bool bPriorTall = FParse::Param(FCommandLine::Get(), TEXT("PriorStandTall"));
						const bool bEasy = !bPriorTall && Daily.bKnown && !Daily.bWalking && !Daily.bSeated && Kneeling <= 0.f && Huddling <= 0.f && !bIsDeadProxy
							&& CurrentBranch != ESpacePoseBranch::Seated && SmartParams.GroundSpeedCm < 20.f && (Daily.bOn || !SmartParams.bWeaponInHandR);
						DailyTall = FMath::FInterpTo(DailyTall, bEasy ? 1.f : 0.f, LastDeltaSeconds, 6.f);
						Daily.Tall = CurrentBranch == ESpacePoseBranch::Seated ? 0.f : DailyTall;
					}
					CarryKept.bLoad = false;
					if (Daily.Carry.On() && Kneeling <= .5f && !Daily.bSeated) { ApplyCarry(Output.Pose, Daily, CarryKept, LastDeltaSeconds, DailyShort, DailyBent); }
					else { ApplyDaily(Output.Pose, Daily, Kneeling > .5f, DailyShort, DailyBent); }
					// What lies beneath an act may change with it (a stance, a clip, the hands of a kneeling job): one runs into the other.
					DailySince = Daily.bOn ? 0.f : DailySince+LastDeltaSeconds;
					if (DailySince < .5f && !CarriesOn())
					{
						static const bool bPriorHold = FParse::Param(FCommandLine::Get(), TEXT("PriorJoinHold"));
						DailyJoin.Quick = 240.; DailyJoin.Length = .34f;
						// (With a rifle, by what is shown: the aim beneath comes and goes in a tenth of a second, which is quick but no jump.)
						if (Daily.bOn) { DailyJoin.bByRaw = !bPriorHold && Daily.Shown.Item[0] != SpaceDaily::EItem::Gun && Daily.Shown.Item[1] != SpaceDaily::EItem::Gun; }
						// (An act fades by its own weight. Begun anew at its end, the join held a rising rifle still for a frame.)
						DailyJoin.Apply(Output.Pose, Kneeling > .5f ? 2u : 0u, LastDeltaSeconds);
						// (Straight from an act into a fight: the join carries each arm by itself, and the other hand came off the rifle.)
						if (!Daily.bOn && SupportWeight > .01f && SmartParams.bSupportInHandR && SmartParams.ReloadAt < 0.)
						{
							SeatSupportHand(Output.Pose, SmartParams.SupportInHandR, SmartParams.WeaponInHandR.GetUnitAxis(EAxis::X), SmartParams.bWeaponShouldered ? 10.f : 0.f, SupportWeight);
						}
					}
					else { DailyJoin.Follow(Output.Pose); }
					static const bool bPriorStand = FParse::Param(FCommandLine::Get(), TEXT("PriorStandJoin"));
					if (Daily.bKnown && !bPriorStand && !CarriesOn() && CurrentBranch != ESpacePoseBranch::Seated && !bIsDeadProxy)
					{
						StandJoin.Apply(Output.Pose, SmartParams.GroundSpeedCm < 20.f && Kneeling <= 0.f && Huddling <= 0.f, LastDeltaSeconds);
					}
					else { StandJoin.Last.Reset(); }
					TriggerWeight = FMath::FInterpTo(TriggerWeight, bPointing && !bPriorStock ? Hands : 0.f, LastDeltaSeconds, 13.f);
					if (TriggerWeight > .01f && SmartParams.bWeaponInHandR)
					{
						if (TriggerProp != SmartParams.HeldPropId)
						{
							TriggerProp = SmartParams.HeldPropId;
							TriggerCurl = FindTrigger(Output.Pose, SmartParams);
						}
						PressTrigger(Output.Pose, TriggerCurl, TriggerWeight);
					}
					Output.Pose.NormalizeRotations();
				}
				else { StrideAnchors = {}; SupportWeight = 0.f; AimWeight = 0.f; GazeWeight = 0.f; TriggerWeight = 0.f; SightLift = EyeLean = StockMove = FVector::ZeroVector; Join.Last.Reset(); SupportErrorCm = -1.f; SettleFor = Ride.bOn && Ride.bThrown ? 4 : 0; }
				if (bMetaHumanActive)
				{
					LaidJoin.Apply(Output.Pose, SmartParams.BodyToWorld, Ride.bOn && Ride.bThrown ? 1 : SmartParams.bNotPlayer && bTraversalActiveProxy ? 2 : 0, TrueDeltaSeconds);
					FallJoin.Apply(Output.Pose, bIsDeadProxy, LastDeltaSeconds);
				}
				{
					static const bool bPriorFidgets = FParse::Param(FCommandLine::Get(), TEXT("PriorFidgets"));
					FBodyLast::FNow Now;
					Now.Dt = TrueDeltaSeconds; Now.Aim = AimWeight; Now.Support = SupportWeight; Now.Kneel = FMath::Max(Kneeling, Huddling); Now.Seated = CurrentBranch == ESpacePoseBranch::Seated ? 1.f : 0.f; Now.Ahead = TurnAhead; Now.Fidget = IdleBreak.Clip != nullptr && !bPriorFidgets ? FMath::Clamp(IdleBreak.Weight, 0.f, 1.f) : 0.f; Now.Fidget = FMath::Max(Now.Fidget, SmartParams.Waits); Now.bOwnNeck = SmartParams.bOwnNeck && SmartParams.OwnArmsShare > .5f;
					static const bool bPriorFloorHands = FParse::Param(FCommandLine::Get(), TEXT("PriorFloorHands"));
					if (const auto& Work = FloorWork.Now(); !bPriorFloorHands && Kneeling > 0.f && Yielding <= 0.f && Work.On())
					{
						// (As ApplyGroundHands has them there. The left at rest over the other knee is no work: the last solve lays it down properly.)
						const double There = SpaceGroundPose::Ease((Kneeling*(1.f-Daily.Weight)-.52)/.46);
						Now.Floor[0] = static_cast<float>(There*Work.Left.On*(1.-SpaceGroundPose::Ease((Work.Left.Z-9.)/11.)));
						Now.Floor[1] = static_cast<float>(There*Work.Right.On);
					}
					Now.bGivesUp = Yielding > .5f && Clasping > .5f; Now.bDead = bIsDeadProxy; Now.bAir = bInAirProxy; Now.bOther = ShipErgonomicProxy.bActive || bTraversalActiveProxy || Ride.bOn || bMeleeStrikeOverride || SmartParams.Fight.Slide > .001 || SmartParams.Fight.Over > .001 || SmartParams.Fight.Prone > .001;
					Now.Righted = bMetaHumanActive && SmartParams.bNotPlayer ? LaidJoin.Righted() : 1.f;
					Now.Clip = CurrentMatchedClip.Get();
					if (!Now.Clip) { float Most = 0.f; for (const auto& Each : Base) { if (Each.Weight > Most) { Most = Each.Weight; Now.Clip = Each.Clip; } } } // (the one that shows)
					Now.Upper = UpperBody.Weight > .01f ? UpperBody.Clip : nullptr; Now.Garment = Shoulders.Mesh;
					const uint32 Manner = static_cast<uint32>(SmartParams.Overlay) | static_cast<uint32>(SmartParams.EffectiveStance) << 8 | (SmartParams.bWeaponInHandR ? 1u : 0u) << 16 | (Kneeling > .5f ? 1u : 0u) << 17;
					Now.LooksUp = FMath::Max(bHasLookTarget ? FMath::RadiansToDegrees(DampedPitch) : 0.f, Daily.bOn && Daily.Shown.Act == SpaceDaily::EAct::WatchSky ? 30.f*static_cast<float>(Daily.Weight) : 0.f); // (they watch the sky for a ship that is there)
					Now.bCarriesOn = CarriesOn(); Now.bCut = bMotionCut || Manner != LastManner || LastShownClip != CurrentMatchedClip;
					// (A motion begins once. Somebody ten metres off was told so at every look for a second and a half, through the whole of a stop: each foot flew on along its swing,
					// half a metre past where it was due and 30 cm to the side, and the hips sank after them.)
					if (const bool bAgain = Now.bCut && CutBefore(Now.Clip); Now.bCut)
					{
						if (bAgain && SpaceBodyTape::On() && CutRow == 1) { UE_LOG(LogTemp, Display, TEXT("[cut] frame %llu person %u told again (%s): motion %d manner %d clip %d, fade %.3f, posture %d, looks %d, given %d, step %.3f"), static_cast<uint64>(GFrameCounter), BodyLast.Who, *GetNameSafe(Now.Clip), bMotionCut, Manner != LastManner, LastShownClip != CurrentMatchedClip, SmartParams.Transition.Crossfade, SmartParams.Posture.Started, Looks, SmartParams.bGiven, LastDeltaSeconds); }
						++CutRow; CutOf = Now.Clip; Now.bCut = !bAgain;
					}
					else { CutRow = 0; }
					LastManner = Manner; LastShownClip = CurrentMatchedClip; bMotionCut = false;
					BodyLast.Apply(Output.Pose, EffectiveSmartParams, Daily, Now);
					static const bool bPriorDrawn = FParse::Param(FCommandLine::Get(), TEXT("PriorUpAnew"));
					if (bMetaHumanActive && SmartParams.bNotPlayer && !bPriorDrawn) { LaidJoin.Drawn(Output.Pose, SmartParams.BodyToWorld); }
				}
			}

			return true;
		}

		TArray<USpaceAnimInstance::FSample> Base;
		TArray<USpaceAnimInstance::FSample> Additive;
		USpaceAnimInstance::FSample UpperBody;
		USpaceAnimInstance::FSample IdleBreak;
		FSpaceRidePose Ride;
		TArray<FTransform> LooseLocal;
		FTransform LooseHips;
		uint32 LooseSerial = 0;
		float HeadYaw = 0.f;
		float HeadPitch = 0.f;
		bool bMetaHumanActive = false;
		bool bSealedHardSuit = false;
		bool bInSmartObject = false;
		bool bHasLookTarget = false;
		bool bInAirProxy = false;
		bool bIsDeadProxy = false;
		bool bMeleeStrikeOverride = false;
		float DampedYaw = 0.f, TurnAhead = 0.f;
		float DampedPitch = 0.f;
		float DialogueAttention = 0.f;
		SpaceRespiration::FPose Breathing;
		float RestingPosture = 0.f;
		SpaceSpeech::FCue SpeechCue;
		float ProxyClockSec = 0.f;
		bool bProxyClockSeeded = false;
		float ProxyStridePhase = 0.f;
		float LastDeltaSeconds = 0.016f, TrueDeltaSeconds = .016f;
		double LookedAt = -10., ChosenAt = -10., NowSeconds = 0., PosedAt = 0.; int32 Looks = 0; // (looks at them since they came into sight)
		FSmartObjectPoseParams SmartParams;
		SpaceShoulders::FRig Shoulders;

		// GASP Obstacle Traversal & Ship Ergonomic IK Proxy State
		bool bTraversalActiveProxy = false;
		TWeakObjectPtr<const UAnimSequence> TraversalClipProxy;
		ESpaceTraversalAction TraversalActionProxy = ESpaceTraversalAction::None;
		float TraversalClipTimeSecProxy = 0.0f;
		float TraversalNormalizedTimeProxy = 0.0f;
		float TraversalWarpAlphaProxy = 0.0f;
		float TraversalHandPlantIKAlphaProxy = 0.0f;
		bool bHasTraversalHandPlantComp = false;
		FVector TraversalHandPlantCompCm = FVector::ZeroVector;
		FVector TraversalLeftHandPlantCompCm = FVector::ZeroVector;
		FVector TraversalRightHandPlantCompCm = FVector::ZeroVector;
		FShipErgonomicProxyParams ShipErgonomicProxy;

		// AAA Universal Foot-Lock, Finger Grip & 0.20s Mode-Transition Crossfade Proxy State
		float SmoothedFootPelvisDropCm = 0.0f;
		FStrideAnchors StrideAnchors;
		SpaceBody::FStep PaceStep;
		float SupportWeight = 0.f;
		FVector BraceLean = FVector::ZeroVector; // the lean into the weapon, and which way
		double NeckYaw = 0., NeckPitch = 0.; bool bNeckKnown = false; // where the face is turned with a weapon up
		float PistolRun = 0.f; // how far a pistol is in both hands, close and low, for a run
		float AimWeight = 0.f;
		int32 SettleFor = 0; // frames after getting up from the ground in which the hold is there at once
		float GazeWeight = 0.f;
		FVector SightLift = FVector::ZeroVector;
		FVector EyeLean = FVector::ZeroVector;
		FVector StockMove = FVector::ZeroVector;
		FCoverCarry CoverKept;
		FVector FaceMove = FVector::ZeroVector; // the weapon kept clear of their own face
		FFightCarry FightCarry;
		FFightGive Give;
		FRunJoin RunJoin;
		bool bCoverHeld = false;
		FPoseJoin Join;
		FFallJoin FallJoin;
		FLaidJoin LaidJoin;
		double SwapElbows[2] = {0., 0.}; uint64 SwapElbowsFrame = 0; // the elbows of whoever throws or changes weapons behind something
		SpaceBody::FLegsOff LegsOff; uint64 LegsFrame = 0; // the shins of those on the ground, beside each other
		SpaceBody::FArmsDown ArmsDown; SpaceBody::FShape ArmsShape; FName ArmsGarment; uint64 ArmsFrame = 0; // and their arms, which go on falling

		/** Laid still while an arm was on its way, they lay with the forearm and the rifle standing up from the elbow until they got up. */
		bool ArmsFallOn(FCompactPose& Pose, const bool bAnew)
		{
			static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorArmsUp"));
			// (Joined to how they were last drawn, that is in it already.)
			if (bAnew) { ArmsDown.Drop(); }
			SpaceBody::FPose Is;
			if (bPrior || Ride.FloorUp.IsNearlyZero() || !FBodyLast::Read(Pose, Is)) { return false; }
			if (ArmsGarment != Shoulders.Mesh || !ArmsShape.bKnown) { ArmsGarment = Shoulders.Mesh; ArmsShape = SpaceBody::ShapeOf(TCHAR_TO_ANSI(*ArmsGarment.ToString())); ArmsShape.bKnown = true; }
			const FTransform& World = SmartParams.BodyToWorld;
			const FVector High = World.InverseTransformVectorNoScale(Ride.FloorUp).GetSafeNormal(), Floor = World.InverseTransformPosition(Ride.FloorCm);
			if (!ArmsDown.Solve(Is, ArmsShape, {High.X, High.Y, High.Z}, High | Floor, Ride.bStill, TrueDeltaSeconds)) { return false; }
			for (int32 Side = 0; Side < 2; ++Side) for (const int32 Part : {SpaceBody::Upper, SpaceBody::Lower, SpaceBody::Hand})
			{
				const SpaceBody::FQ& Q = Is.B[SpaceBody::Of(Part, Side)].R;
				SetBoneCompRotation(Pose, FBodyLast::Joint(Pose, SpaceBody::Of(Part, Side)), FQuat(Q.X, Q.Y, Q.Z, Q.W));
			}
			Pose.NormalizeRotations();
			return true;
		}
		FVector LaidBarrel = FVector::ZeroVector; // which way the weapon points, in the right hand
		FAimKeep AimKept;
		float SupportErrorCm = -1.f;
		float TriggerWeight = 0.f;
		float Kneeling = 0.f, Huddling = 0.f; // how far down they are, evenly in time
		float Yielding = 0.f, Clasping = 0.f; // hands up, and then behind the head
		double YieldFor = 0., YieldPhase = 0., BreathAt = 0.; // how long they have been on their knees, and how they breathe there
		FDailyIn Daily;
		FCarryKept CarryKept;
		FBodyLast BodyLast;
		/** One motion runs into the next in one place, at the very end (SpaceBodyBlend.h), and not in five by five rules. */
		bool CarriesOn() const { static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorDeadBlend")); 
			// (Through their own eyes a weapon has to be where it is pointed at once. With none the camera asks nothing of the pose, and the shadow and the legs below it jumped at every start.)
			static const bool bPriorOwn = FParse::Param(FCommandLine::Get(), TEXT("PriorOwnEyesJoin"));
			static const bool bPriorGun = FParse::Param(FCommandLine::Get(), TEXT("PriorOwnGun")); // (SpaceBodyGun.h)
			return !bPrior && bMetaHumanActive && !(SmartParams.bOwnEyes && (bPriorOwn || (bPriorGun && SmartParams.bWeaponInHandR)));
		}
		bool bMotionCut = false;
		int32 CutRow = 0; const UAnimSequence* CutOf = nullptr; // (told of a new motion so many looks running, and which)
		bool CutBefore(const UAnimSequence* Clip) const { static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorCutAgain")); return !bPrior && CutRow > 0 && CutOf == Clip; }
		const UAnimSequence* LastGiven = nullptr;
		void TakeGiven(const UAnimSequence* Clip) { SmartParams.bGiven = Clip != nullptr; if (Clip != LastGiven) { LastGiven = Clip; bMotionCut = true; } }
		uint32 LastManner = 0;
		TWeakObjectPtr<const UAnimSequence> LastShownClip;
		FPoseJoin DailyJoin;
		FStandJoin StandJoin;
		float DailySince = 10.f, DailyTall = 0.f;
		float DailyShort[2] = {0.f, 0.f}, DailyBent[2] = {0.f, 0.f};
		SpaceSeaLegs::FPose Sea;
		float SeaStanding = 0.f;
		ESeaHands SeaHands = ESeaHands::Free;
		SpaceBenchWork::FRoutine FloorWork;
		bool bCaptainProxy = false;
		SpaceBenchWork::FRoutine BenchWork;
		float Brace = 0.f;
		float TabletHold = 0.f, TabletRead = 0.f, TabletGlance = 0.f;
		FName TriggerProp = NAME_None;
		FVector2f TriggerCurl = FVector2f(20.f, 40.f);
		float SmoothedRightFingerGripAlpha = 0.0f;
		float SmoothedLeftFingerGripAlpha = 0.0f;
		ESpacePoseBranch LastPoseBranch = ESpacePoseBranch::None;
		TArray<FTransform> LastEvaluatedPoseLocal;
		TArray<FTransform> ModeFadeSnapshotLocal;
		float ModeFadeElapsedSec = 0.20f;
		static constexpr float ModeFadeDurationSec = 0.20f;
		float ModeFadeLength = ModeFadeDurationSec;

		// Native UE 5.8 PoseSearch Motion Matching proxy state
		const UObject* OwnerAnimObject = nullptr;
		TWeakObjectPtr<const UPoseSearchDatabase> ActiveDatabase;
		TWeakObjectPtr<const UPoseSearchDatabase> CurrentMatchedDatabase;
		TWeakObjectPtr<const UAnimSequence> CurrentMatchedClip;
		TWeakObjectPtr<const UAnimSequence> PrevMatchedClip;
		float CurrentMatchedTime = 0.0f;
		float PrevMatchedTime = 0.0f;
		float BlendElapsedSec = 0.18f;
		float BlendDurationSec = 0.18f;
		float SearchCooldownSec = 0.0f;
		FVector2D DesiredVelLocalCm = FVector2D::ZeroVector;
		FVector2D LastSearchDesiredVelLocalCm = FVector2D::ZeroVector;
		TWeakObjectPtr<const UPoseSearchDatabase> LastAttemptDatabase;
		FTransformTrajectory DesiredTrajectoryCharLocal;
		UE::PoseSearch::FPoseHistory PoseHistory;
		bool bPoseHistoryNeedsReset = true;
		bool bPoseHistorySeeded = false;

		// Telemetry mirrored back to USpaceAnimInstance on Game Thread
		bool bProxyMotionMatchingActive = false;
		FName ProxyMatchedDatabaseName = NAME_None;
		FName ProxyMatchedClipName = NAME_None;
		float ProxyLastPoseCost = 0.0f;
		int32 ProxySearchCount = 0;
	};
}

FAnimInstanceProxy* USpaceAnimInstance::CreateAnimInstanceProxy()
{
	return new FSpaceAnimProxy(this);
}

FVector2D USpaceAnimInstance::ProjectVelocityToPlanetTangent(
	const FVector& WorldVelCm,
	const FVector& ActorForward,
	const FVector& PlanetUpWorld)
{
	FVector TangentFwd = FVector::ForwardVector;
	FVector TangentRight = FVector::RightVector;
	FVector SafeUp = FVector::UpVector;
	BuildPlanetTangentBasis(ActorForward, PlanetUpWorld, TangentFwd, TangentRight, SafeUp);
	return FVector2D(
		FVector::DotProduct(WorldVelCm, TangentFwd),
		FVector::DotProduct(WorldVelCm, TangentRight));
}

void USpaceAnimInstance::BuildLocalTangentTrajectory(
	const FVector2D& CurrentVelLocalCm,
	const FVector2D& DesiredVelLocalCm,
	const float FacingYawDeltaRad,
	TArray<FVector2D>& OutSamplePositionsCm,
	TArray<float>& OutSampleYawRad)
{
	static constexpr float SampleTimesSec[6] = {-0.40f, -0.20f, 0.0f, 0.20f, 0.40f, 0.80f};
	static constexpr double VelEaseTauSec = 0.35;
	static constexpr double YawEaseTauSec = 0.35;

	OutSamplePositionsCm.Reset(6);
	OutSampleYawRad.Reset(6);

	const double ClampedYaw = FMath::Clamp(static_cast<double>(FacingYawDeltaRad), -static_cast<double>(UE_PI), static_cast<double>(UE_PI));
	for (int32 Idx = 0; Idx < 6; ++Idx)
	{
		const double T = static_cast<double>(SampleTimesSec[Idx]);
		if (T < 0.0)
		{
			OutSamplePositionsCm.Add(CurrentVelLocalCm * T);
			OutSampleYawRad.Add(0.0f);
		}
		else if (T <= 1.0e-6)
		{
			OutSamplePositionsCm.Add(FVector2D::ZeroVector);
			OutSampleYawRad.Add(0.0f);
		}
		else
		{
			const double DecayVel = 1.0 - FMath::Exp(-T / VelEaseTauSec);
			const FVector2D Pos = DesiredVelLocalCm * T + (CurrentVelLocalCm - DesiredVelLocalCm) * (VelEaseTauSec * DecayVel);
			const double DecayYaw = 1.0 - FMath::Exp(-T / YawEaseTauSec);
			OutSamplePositionsCm.Add(Pos);
			OutSampleYawRad.Add(static_cast<float>(ClampedYaw * DecayYaw));
		}
	}
}

FTransformTrajectory USpaceAnimInstance::BuildTangentTrajectory(
	const FVector2D& DesiredVelLocalCm,
	const float FacingYawDeltaRad,
	const float CurrentSpeedCm)
{
	static constexpr float SampleTimesSec[7] = {-0.4f, -0.2f, -0.1f, 0.0f, 0.2f, 0.4f, 0.6f};
	static constexpr double VelEaseTauSec = 0.35;
	static constexpr double YawEaseTauSec = 0.35;

	FTransformTrajectory Trajectory;
	Trajectory.Samples.Reserve(7);

	const double SafeCurrentSpeed = FMath::Max(static_cast<double>(CurrentSpeedCm), 0.0);
	const double DesiredSpeed = DesiredVelLocalCm.Size();
	FVector2D CurrentVelLocalCm = FVector2D::ZeroVector;
	if (SafeCurrentSpeed > 1.0e-3)
	{
		if (DesiredSpeed > 1.0e-3)
		{
			CurrentVelLocalCm = (DesiredVelLocalCm / DesiredSpeed) * SafeCurrentSpeed;
		}
		else
		{
			CurrentVelLocalCm = FVector2D(SafeCurrentSpeed, 0.0);
		}
	}

	const double ClampedYaw = FMath::Clamp(
		static_cast<double>(FacingYawDeltaRad),
		-static_cast<double>(UE_PI),
		static_cast<double>(UE_PI));

	for (int32 Idx = 0; Idx < 7; ++Idx)
	{
		const double T = static_cast<double>(SampleTimesSec[Idx]);
		FTransformTrajectorySample Sample;
		Sample.TimeInSeconds = SampleTimesSec[Idx];

		if (T < 0.0)
		{
			const FVector2D PastPos = CurrentVelLocalCm * T;
			Sample.Position = FVector(PastPos.X, PastPos.Y, 0.0);
			Sample.Facing = FQuat::Identity;
		}
		else if (T <= 1.0e-6)
		{
			Sample.Position = FVector::ZeroVector;
			Sample.Facing = FQuat::Identity;
		}
		else
		{
			const double DecayVel = 1.0 - FMath::Exp(-T / VelEaseTauSec);
			const FVector2D FuturePos = DesiredVelLocalCm * T + (CurrentVelLocalCm - DesiredVelLocalCm) * (VelEaseTauSec * DecayVel);
			const double DecayYaw = 1.0 - FMath::Exp(-T / YawEaseTauSec);
			Sample.Position = FVector(FuturePos.X, FuturePos.Y, 0.0);
			Sample.Facing = FQuat(FVector::UpVector, ClampedYaw * DecayYaw).GetNormalized();
		}

		Trajectory.Samples.Add(Sample);
	}

	return Trajectory;
}

FString USpaceAnimInstance::SelectMotionMatchingDatabasePath(
	const FSpaceNpcAnimBridgeState& InBridge,
	const ESpaceStance InStance,
	const float SpeedCmPerSec)
{
	// Fixed Smart-Object slots (seats, consoles, bunks, fixed cover peeks) use dedicated contextual clips + IK.
	if (InBridge.bInSmartObjectSlot)
	{
		return FString();
	}

	const ESpaceLocomotionOverlay Overlay = InBridge.LayerSpec.Overlay;
	if (Overlay == ESpaceLocomotionOverlay::SeatedPilotPrimary
		|| Overlay == ESpaceLocomotionOverlay::SeatedEngineeringSecondary
		|| Overlay == ESpaceLocomotionOverlay::SeatedBarDrink
		|| Overlay == ESpaceLocomotionOverlay::SeatedDinerEat
		|| Overlay == ESpaceLocomotionOverlay::SeatedTransitIdle
		|| Overlay == ESpaceLocomotionOverlay::OperateWallPanel)
	{
		return FString();
	}

	if (Overlay == ESpaceLocomotionOverlay::CarryCargoCrateTwoHand)
	{
		return FString(DbPathCarryCargoCrate);
	}
	if (Overlay == ESpaceLocomotionOverlay::CombatCoverHigh)
	{
		return FString(DbPathCombatCoverHigh);
	}
	if (Overlay == ESpaceLocomotionOverlay::CombatCoverLow)
	{
		return FString(DbPathCombatCoverLow);
	}
	if (Overlay == ESpaceLocomotionOverlay::HandToHandGuard)
	{
		return FString(DbPathCombatUnarmedCQC);
	}
	if (Overlay == ESpaceLocomotionOverlay::ArmedAimRifle)
	{
		return (SpeedCmPerSec >= 260.0f)
			? FString(DbPathArmedRifleLowReady)
			: FString(DbPathArmedRifleADS);
	}
	if (Overlay == ESpaceLocomotionOverlay::ArmedPatrolRifleLow
		|| InStance == ESpaceStance::Rifle
		|| InStance == ESpaceStance::Pistol)
	{
		return FString(DbPathArmedRifleLowReady);
	}

	if (SpeedCmPerSec >= 260.0f)
	{
		return FString(DbPathUnarmedJogSprint);
	}
	if (SpeedCmPerSec >= 140.0f)
	{
		return FString(DbPathUnarmedWalkBrisk);
	}
	return FString(DbPathUnarmedWalkRelaxed);
}

TArray<FString> USpaceAnimInstance::GetAllCanonicalMotionMatchingDatabasePaths()
{
	TArray<FString> Out;
	Out.Reserve(UE_ARRAY_COUNT(AllPopulatedMotionMatchingDatabases));
	for (const TCHAR* DbPath : AllPopulatedMotionMatchingDatabases)
	{
		Out.Add(FString(DbPath));
	}
	return Out;
}

void USpaceAnimInstance::SyncMotionMatchingTelemetryFromProxy(
	const bool bInActive,
	const FName InDatabaseName,
	const FName InClipName,
	const float InPoseCost,
	const int32 InSearchCount)
{
	bBpMotionMatchingActive = bInActive;
	BpMotionMatchedDatabaseName = InDatabaseName;
	BpMotionMatchedClipName = InClipName;
	BpMotionMatchPoseCost = InPoseCost;
	BpMotionMatchSearchCount = InSearchCount;
}

void USpaceAnimInstance::EnsureMotionMatchingDatabasesLoaded()
{
	if (bMotionMatchingDatabasesAttemptedLoad)
	{
		return;
	}
	bMotionMatchingDatabasesAttemptedLoad = true;
	PoseSearchDatabases.Reset();

	int32 LoadedCount = 0;
	int32 IndexedDbCount = 0;
	int32 TotalIndexedPoses = 0;
	for (const TCHAR* DbPath : AllPopulatedMotionMatchingDatabases)
	{
		const FString PathStr(DbPath);
		if (!FPackageName::DoesPackageExist(PathStr))
		{
			continue;
		}
		UPoseSearchDatabase* LoadedDb = FindObject<UPoseSearchDatabase>(nullptr, DbPath);
		if (!LoadedDb)
		{
			LoadedDb = LoadObject<UPoseSearchDatabase>(nullptr, DbPath, nullptr, LOAD_Quiet | LOAD_NoWarn);
		}
		if (IsValid(LoadedDb))
		{
			PoseSearchDatabases.Add(FName(DbPath), LoadedDb);
			++LoadedCount;
			if (IsValid(LoadedDb->Schema.Get()) && LoadedDb->GetNumAnimationAssets() > 0)
			{
				bool bIndexReady = true;
#if WITH_EDITOR
				const UE::PoseSearch::EAsyncBuildIndexResult BuildRes =
					UE::PoseSearch::FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(
						LoadedDb,
						UE::PoseSearch::ERequestAsyncBuildFlag::ContinueRequest);
				bIndexReady = (BuildRes == UE::PoseSearch::EAsyncBuildIndexResult::Success);
#endif
				if (bIndexReady)
				{
					const int32 NumPoses = LoadedDb->GetSearchIndex().GetNumPoses();
					if (NumPoses > 0)
					{
						++IndexedDbCount;
						TotalIndexedPoses += NumPoses;
					}
				}
			}
		}
	}

	static bool bLoggedMotionMatchingLoad = false;
	if (!bLoggedMotionMatchingLoad && LoadedCount > 0)
	{
		bLoggedMotionMatchingLoad = true;
		UE_LOG(LogTemp, Display,
			TEXT("[SpaceAnimInstance] PoseSearch runtime cache ready: %d/11 databases loaded, %d indexed (%d total poses)"),
			LoadedCount,
			IndexedDbCount,
			TotalIndexedPoses);
	}
}

void USpaceAnimInstance::ComputeClampedLookAtAngles(
	const FVector& ActorLocationCm,
	const FVector& ActorForward,
	const FVector& PlanetUpWorld,
	const FVector& LookAtWorldCm,
	float& OutYawRad,
	float& OutPitchRad)
{
	FVector TangentFwd = FVector::ForwardVector;
	FVector TangentRight = FVector::RightVector;
	FVector SafeUp = FVector::UpVector;
	BuildPlanetTangentBasis(ActorForward, PlanetUpWorld, TangentFwd, TangentRight, SafeUp);

	const FVector EyeOriginCm = ActorLocationCm + SafeUp * 68.0;
	const FVector Delta = LookAtWorldCm - EyeOriginCm;
	if (Delta.IsNearlyZero(1.0e-3))
	{
		OutYawRad = 0.0f;
		OutPitchRad = 0.0f;
		return;
	}

	const double FwdDot = FVector::DotProduct(Delta, TangentFwd);
	const double RightDot = FVector::DotProduct(Delta, TangentRight);
	const double UpDot = FVector::DotProduct(Delta, SafeUp);
	const double HorizCm = FMath::Sqrt(FwdDot * FwdDot + RightDot * RightDot);

	OutYawRad = FMath::Clamp(static_cast<float>(FMath::Atan2(RightDot, FwdDot)), -MaxLookAtRad, MaxLookAtRad);
	OutPitchRad = FMath::Clamp(static_cast<float>(FMath::Atan2(UpDot, FMath::Max(HorizCm, 1.0))), -MaxLookAtRad, MaxLookAtRad);
}

FVector USpaceAnimInstance::ProjectCoverNormalToTangentPlane(
	const FVector& CoverNormalWorld,
	const FVector& PlanetUpWorld)
{
	if (CoverNormalWorld.IsNearlyZero(1.0e-6))
	{
		return FVector::ZeroVector;
	}
	const FVector SafeUp = PlanetUpWorld.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	const FVector TangentProj = CoverNormalWorld - SafeUp * FVector::DotProduct(CoverNormalWorld, SafeUp);
	if (TangentProj.IsNearlyZero(1.0e-6))
	{
		return FVector::ZeroVector;
	}
	return TangentProj.GetSafeNormal();
}

FSpaceCombatOverlayEval USpaceAnimInstance::ComputeCombatOverlayWeights(const FSpaceNpcAnimBridgeState& InBridge)
{
	FSpaceCombatOverlayEval Out;
	Out.CapsuleHalfHeightCm = HighCoverCapsuleHalfHeightCm;
	Out.bIsWeaponPistol = InBridge.bWeaponPistol;

	const ESpaceLocomotionOverlay Overlay = InBridge.LayerSpec.Overlay;
	const bool bHasExplicitForegrip = InBridge.WeaponForegripIKAlpha > 0.0f;
	const float ExplicitForegrip = FMath::Clamp(InBridge.WeaponForegripIKAlpha, 0.0f, 1.0f);
	const float ClampedYaw = FMath::Clamp(InBridge.AimOffsetYawDeg, -AimOffsetYawLimitDeg, AimOffsetYawLimitDeg);
	const float ClampedPitch = FMath::Clamp(InBridge.AimOffsetPitchDeg, AimOffsetPitchMinDeg, AimOffsetPitchMaxDeg);

	switch (Overlay)
	{
	case ESpaceLocomotionOverlay::ArmedPatrolRifleLow:
		Out.bCombatOrCarryActive = true;
		Out.ClavicleBlendWeight = 1.0f;
		Out.RightHandIKWeight = 0.95f;
		Out.RightHandSocketName = FName(TEXT("WeaponGrip_R"));
		Out.ClampedAimYawDeg = ClampedYaw;
		Out.ClampedAimPitchDeg = ClampedPitch;
		if (InBridge.bWeaponPistol)
		{
			// Pistol low-ready patrol: single-hand right hold, left arm free.
			Out.Spine02BlendWeight = 0.95f;
			Out.LeftHandIKWeight = 0.0f;
			Out.LeftHandSocketName = NAME_None;
			Out.bUseTwoHandGrip = false;
			Out.MuzzlePitchDeg = -28.0f;
			Out.MuzzleYawDeg = 18.0f;
		}
		else
		{
			// Rifle low-ready patrol: WeaponGrip_R (0.95) + WeaponForegrip_L (1.0, [0.28, 0, -0.02] m).
			Out.Spine02BlendWeight = 0.90f;
			Out.LeftHandIKWeight = bHasExplicitForegrip ? ExplicitForegrip : 1.0f;
			Out.LeftHandSocketName = FName(TEXT("WeaponForegrip_L"));
			Out.LeftHandOffsetLocalM = FVector(0.28, 0.0, -0.02);
			Out.bUseTwoHandGrip = true;
			Out.MuzzlePitchDeg = -28.0f;
			Out.MuzzleYawDeg = 22.0f;
		}
		break;

	case ESpaceLocomotionOverlay::ArmedAimRifle:
		Out.bCombatOrCarryActive = true;
		Out.ClavicleBlendWeight = 1.0f;
		Out.RightHandIKWeight = 1.0f;
		Out.RightHandSocketName = FName(TEXT("WeaponGrip_R"));
		Out.ClampedAimYawDeg = ClampedYaw;
		Out.ClampedAimPitchDeg = ClampedPitch;
		Out.bUseTwoHandGrip = true;
		if (InBridge.bWeaponPistol)
		{
			// Pistol ADS: Weaver / Isosceles two-hand support grip (0.95 weight).
			Out.Spine02BlendWeight = 0.95f;
			Out.LeftHandIKWeight = bHasExplicitForegrip ? ExplicitForegrip : 0.95f;
			Out.LeftHandSocketName = FName(TEXT("PistolSupport_L"));
			Out.LeftHandOffsetLocalM = FVector(0.05, -0.02, -0.01);
		}
		else
		{
			// Rifle ADS: 8-way AimOffset + locked WeaponForegrip_L ([0.31, -0.01, -0.015] m).
			Out.Spine02BlendWeight = 1.0f;
			Out.LeftHandIKWeight = bHasExplicitForegrip ? ExplicitForegrip : 1.0f;
			Out.LeftHandSocketName = FName(TEXT("WeaponForegrip_L"));
			Out.LeftHandOffsetLocalM = FVector(0.31, -0.01, -0.015);
		}
		break;

	case ESpaceLocomotionOverlay::CarryCargoCrateTwoHand:
		Out.bCombatOrCarryActive = true;
		Out.bIsCrateCarry = true;
		Out.bUseTwoHandGrip = true;
		Out.Spine02BlendWeight = 1.0f;
		Out.ClavicleBlendWeight = 1.0f;
		Out.RightHandIKWeight = 1.0f;
		Out.LeftHandIKWeight = 1.0f;
		Out.RightHandSocketName = FName(TEXT("CrateHandle_R"));
		Out.LeftHandSocketName = FName(TEXT("CrateHandle_L"));
		Out.LeftHandOffsetLocalM = FVector(0.28, -0.26, 0.08);
		Out.RightHandOffsetLocalM = FVector(0.28, 0.26, 0.08);
		break;

	case ESpaceLocomotionOverlay::CombatCoverLow:
		Out.bCombatOrCarryActive = true;
		Out.bIsLowCover = true;
		Out.bUseTwoHandGrip = true;
		Out.Spine02BlendWeight = 0.85f;
		Out.ClavicleBlendWeight = 0.95f;
		Out.RightHandIKWeight = 0.90f;
		Out.LeftHandIKWeight = bHasExplicitForegrip ? ExplicitForegrip : 0.95f;
		Out.RightHandSocketName = FName(TEXT("WeaponGrip_R"));
		Out.LeftHandSocketName = InBridge.bWeaponPistol ? FName(TEXT("PistolSupport_L")) : FName(TEXT("WeaponForegrip_L"));
		Out.CoverBraceSocketName = FName(TEXT("CoverLipBrace_L"));
		Out.LeftHandOffsetLocalM = InBridge.bWeaponPistol ? FVector(0.05, -0.02, -0.01) : FVector(0.27, -0.01, -0.02);
		Out.CapsuleHalfHeightCm = LowCoverCapsuleHalfHeightCm;
		Out.CoverPelvisDropCm = HighCoverCapsuleHalfHeightCm - LowCoverCapsuleHalfHeightCm; // 26 cm crouch drop
		if (InBridge.CoverPeekMode == 1)
		{
			Out.CoverPeekOffsetLocalM = FVector(0.0, 0.0, static_cast<double>(LowCoverPopUpOffsetM));
			Out.ClampedAimYawDeg = ClampedYaw;
			Out.ClampedAimPitchDeg = ClampedPitch;
		}
		else if (InBridge.CoverPeekMode == 2)
		{
			Out.CoverPeekOffsetLocalM = FVector(0.18, -static_cast<double>(CoverSideLeanOffsetM), 0.10);
			Out.ClampedAimYawDeg = ClampedYaw;
			Out.ClampedAimPitchDeg = ClampedPitch;
		}
		else if (InBridge.CoverPeekMode == 3)
		{
			Out.CoverPeekOffsetLocalM = FVector(0.18, static_cast<double>(CoverSideLeanOffsetM), 0.10);
			Out.ClampedAimYawDeg = ClampedYaw;
			Out.ClampedAimPitchDeg = ClampedPitch;
		}
		else if (!InBridge.bInSmartObjectSlot)
		{
			// Manual crouch outside a fixed cover slot still drives CrouchAimGrid cleanly.
			Out.ClampedAimYawDeg = ClampedYaw;
			Out.ClampedAimPitchDeg = ClampedPitch;
		}
		break;

	case ESpaceLocomotionOverlay::CombatCoverHigh:
		Out.bCombatOrCarryActive = true;
		Out.bIsHighCover = true;
		Out.bUseTwoHandGrip = true;
		Out.Spine02BlendWeight = 0.90f;
		Out.ClavicleBlendWeight = 0.95f;
		Out.RightHandIKWeight = 0.95f;
		Out.LeftHandIKWeight = bHasExplicitForegrip ? ExplicitForegrip : 0.95f;
		Out.RightHandSocketName = FName(TEXT("WeaponGrip_R"));
		Out.LeftHandSocketName = InBridge.bWeaponPistol ? FName(TEXT("PistolSupport_L")) : FName(TEXT("WeaponForegrip_L"));
		Out.CoverBraceSocketName = FName(TEXT("CoverWallBrace_L"));
		Out.LeftHandOffsetLocalM = InBridge.bWeaponPistol ? FVector(0.05, -0.02, -0.01) : FVector(0.29, -0.01, -0.015);
		Out.CapsuleHalfHeightCm = HighCoverCapsuleHalfHeightCm;
		Out.CoverPelvisDropCm = 0.0f;
		if (InBridge.CoverPeekMode == 2)
		{
			Out.CoverPeekOffsetLocalM = FVector(0.18, -static_cast<double>(CoverSideLeanOffsetM), 0.0);
			Out.ClampedAimYawDeg = ClampedYaw;
			Out.ClampedAimPitchDeg = ClampedPitch;
		}
		else if (InBridge.CoverPeekMode == 3)
		{
			Out.CoverPeekOffsetLocalM = FVector(0.18, static_cast<double>(CoverSideLeanOffsetM), 0.0);
			Out.ClampedAimYawDeg = ClampedYaw;
			Out.ClampedAimPitchDeg = ClampedPitch;
		}
		break;

	case ESpaceLocomotionOverlay::HandToHandGuard:
		Out.bCombatOrCarryActive = true;
		Out.bIsHandToHandGuard = true;
		Out.bUseTwoHandGrip = false;
		Out.Spine02BlendWeight = 0.95f;
		Out.ClavicleBlendWeight = 1.0f;
		Out.RightHandIKWeight = 0.0f;
		Out.LeftHandIKWeight = 0.0f;
		Out.LeftHandOffsetLocalM = FVector(0.24, -0.14, 0.22);
		Out.RightHandOffsetLocalM = FVector(0.16, 0.15, 0.20);
		break;

	default:
		// All VS1 civilian / social / seated overlays stay strictly neutral (zero VS1 perturbation).
		break;
	}

	return Out;
}

void USpaceAnimInstance::StepRecoilRecovery(
	float& InOutRecoilTimerSec,
	const float DeltaSeconds,
	float& OutKickbackCm,
	float& OutPitchDeg,
	const float RecoveryDurationSec)
{
	const float SafeDur = FMath::Max(RecoveryDurationSec, 1.0e-3f);
	InOutRecoilTimerSec = FMath::Clamp(InOutRecoilTimerSec - FMath::Max(DeltaSeconds, 0.0f), 0.0f, SafeDur);
	const float Norm = InOutRecoilTimerSec / SafeDur;
	const float Ease = Norm * Norm; // Crisp exponential-feel quadratic recovery hitting exact 0 at SafeDur
	OutKickbackCm = RifleRecoilKickbackCm * Ease;
	OutPitchDeg = RifleRecoilPitchDeg * Ease;
}

void USpaceAnimInstance::StepMeleeStrikePulse(
	float& InOutStrikeTimerSec,
	const float DeltaSeconds,
	float& OutStrikeAlpha,
	const float StrikeDurationSec)
{
	const float SafeDur = FMath::Max(StrikeDurationSec, 1.0e-3f);
	InOutStrikeTimerSec = FMath::Clamp(InOutStrikeTimerSec - FMath::Max(DeltaSeconds, 0.0f), 0.0f, SafeDur);
	OutStrikeAlpha = (InOutStrikeTimerSec > 0.0f) ? (InOutStrikeTimerSec / SafeDur) : 0.0f;
}

FName USpaceAnimInstance::NormalizeMetaHumanClipAlias(const FName InAssetName)
{
	if (InAssetName.IsNone())
	{
		return NAME_None;
	}
	const FString NameStr = InAssetName.ToString();
	if (NameStr.Len() > 3 && NameStr.StartsWith(TEXT("MH_"), ESearchCase::IgnoreCase))
	{
		return FName(*NameStr.Mid(3));
	}
	return InAssetName;
}

FName USpaceAnimInstance::ResolvePreferredClipName(
	const TArray<FName>& CandidateNames,
	const TSet<FName>& AvailableNames,
	const bool bPreferMetaHuman)
{
	if (CandidateNames.IsEmpty() || AvailableNames.IsEmpty())
	{
		return NAME_None;
	}

	for (const FName Candidate : CandidateNames)
	{
		if (Candidate.IsNone())
		{
			continue;
		}
		const FName BaseAlias = NormalizeMetaHumanClipAlias(Candidate);
		const FName PrefixedName(*FString::Printf(TEXT("MH_%s"), *BaseAlias.ToString()));
		if (bPreferMetaHuman)
		{
			if (AvailableNames.Contains(PrefixedName))
			{
				return PrefixedName;
			}
			if (AvailableNames.Contains(Candidate))
			{
				return Candidate;
			}
			if (AvailableNames.Contains(BaseAlias))
			{
				return BaseAlias;
			}
		}
		else
		{
			const bool bIsMhPrefixed = Candidate.ToString().StartsWith(TEXT("MH_"), ESearchCase::IgnoreCase);
			if (!bIsMhPrefixed && AvailableNames.Contains(Candidate))
			{
				return Candidate;
			}
			if (AvailableNames.Contains(BaseAlias))
			{
				return BaseAlias;
			}
		}
	}
	return NAME_None;
}

bool USpaceAnimInstance::ShouldApplyStraightenSpine(const bool bInMetaHumanPipelineActive, const bool bInSealedHardSuitOptIn)
{
	if (bInMetaHumanPipelineActive)
	{
		return false;
	}
	return bInSealedHardSuitOptIn || !bInMetaHumanPipelineActive;
}

bool USpaceAnimInstance::ShouldApplySitAstride(const bool bRideOn, const bool bInSmartObjectSlot)
{
	return bRideOn && !bInSmartObjectSlot;
}

int32 USpaceAnimInstance::GetStraightenSpineMetaHumanCallCount()
{
	return GStraightenSpineMetaHumanCalls.load(std::memory_order_relaxed);
}

int32 USpaceAnimInstance::GetSitAstrideSmartObjectCallCount()
{
	return GSitAstrideSmartObjectCalls.load(std::memory_order_relaxed);
}

int32 USpaceAnimInstance::GetMotionMatchSearchCallCount()
{
	return GMotionMatchSearchCalls.load(std::memory_order_relaxed);
}

int32 USpaceAnimInstance::GetMotionMatchHitCallCount()
{
	return GMotionMatchHitCalls.load(std::memory_order_relaxed);
}

void USpaceAnimInstance::ResetPipelineTelemetryCounters()
{
	GStraightenSpineMetaHumanCalls.store(0, std::memory_order_relaxed);
	GSitAstrideSmartObjectCalls.store(0, std::memory_order_relaxed);
	GMotionMatchSearchCalls.store(0, std::memory_order_relaxed);
	GMotionMatchHitCalls.store(0, std::memory_order_relaxed);
}

namespace
{
	/** Coming near, people get a finer body, with an animation of its own that knew nothing of the other: runners stood for a moment, and their feet leapt by
	 * a hand's breadth or two. What the old one was at goes over to the new one. (-PriorNewBody: each begins from standing.) */
	struct FBodyBefore { uint64 Frame; double Stride; float Move, Low, Air, Overlay, Idle, StandBlend; int32 StandKind; TArray<FQuat4f> Turns; int32 Wait = INDEX_NONE; float WaitAt = 0.f, WaitFor = 0.f, Under = 0.f; }; // (Turns: as SpaceBody::EBone; empty when nobody saw it)
	TMap<uint32, FBodyBefore> BodiesBefore;
	bool HandsOver() { static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorNewBody")); return !bPrior; }
}

double USpaceAnimInstance::RunOutCm(const double Speed)
{
	const auto& Travel = GetProxyOnGameThread<FSpaceAnimProxy>().PilotTravel;
	if (!SpacePlayerStride::Enabled() || !Travel.bGrounded || bInAir || MoveBlend < .9f || Travel.Frame.Speed < 218. || Travel.Frame.Forward < .9 || Travel.State.Playing != SpacePlayerStride::ETake::None
		|| Travel.Footing.Surface.Stairs() || !Library.FindRef(PilotStrideTake(SpacePlayerStride::ETake::SprintStopL)) || !Library.FindRef(PilotStrideTake(SpacePlayerStride::ETake::SprintStopR))
		|| !Library.FindRef(PilotStrideTake(SpacePlayerStride::ETake::RunStopL)) || !Library.FindRef(PilotStrideTake(SpacePlayerStride::ETake::RunStopR))) { return 0.; }
	return SpacePlayerStride::FRunOut::Way(StrideStep-FMath::FloorToDouble(StrideStep), Speed);
}

void USpaceAnimInstance::NativeUninitializeAnimation()
{
	const ASpaceNpc* Who = Cast<ASpaceNpc>(GetOwningActor());
	if (Who && !bNewBody && IsInGameThread() && HandsOver())
	{
		if (BodiesBefore.Num() > 128) { BodiesBefore.Reset(); }
		BodiesBefore.Add(Who->GetUniqueID(), {GFrameCounter, StrideStep, MoveBlend, LowBlend, AirBlend, OverlayClipTime, IdleTime, OwnStandBlend, OwnStandKind, {}, OwnWait, OwnWaitAt, OwnWaitFor, WaitUnder});
		// (And how it stood: SpaceBodyBlend.h takes the new one from there.)
		static const bool bPriorSwap = FParse::Param(FCommandLine::Get(), TEXT("PriorSwapJoin"));
		if (const USkeletalMeshComponent* Mesh = GetSkelMeshComponent(); (!bPriorSwap || SpaceBodyTape::On()) && Mesh && Mesh->GetSkeletalMeshAsset() && Mesh->WasRecentlyRendered(.25f))
		{
			const TArray<FTransform>& Now = Mesh->GetComponentSpaceTransforms();
			TArray<FQuat4f>& Turns = BodiesBefore[Who->GetUniqueID()].Turns;
			Turns.Init(FQuat4f(0.f, 0.f, 0.f, 0.f), SpaceBody::Count);
			for (int32 I = 0; I < SpaceBody::Count; ++I) { if (const int32 Bone = Mesh->GetBoneIndex(FName(SpaceBody::BoneName(I))); Now.IsValidIndex(Bone)) { Turns[I] = FQuat4f(Now[Bone].GetRotation()); } }
		}
	}
	Super::NativeUninitializeAnimation();
}

void USpaceAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	bNewBody = true;

	// Guarantee a valid 7-sample character-local Planet-Up tangent trajectory from Frame 0
	// (covering all 6 UPoseSearchFeatureChannel_Trajectory offsets: -0.4, -0.2, 0.0, 0.2, 0.4, 0.6 s).
	CachedDesiredVelLocalCm = FVector2D::ZeroVector;
	CachedMotionMatchingTrajectory = BuildTangentTrajectory(FVector2D::ZeroVector, 0.0f, 0.0f);

	// AAA Upgrade 3D: Anti-sync per-instance phase randomization so crowds NEVER breathe/sway in lockstep.
	const uint32 InstHash = HashCombineFast(GetTypeHash(GetUniqueID()), GetTypeHash(GetOuter()));
	const float SeedFrac = static_cast<float>(InstHash & 0xFFFFu) / 65535.0f;
	OverlayClipTime = FMath::Fmod(SeedFrac * 23.7f + FMath::FRandRange(0.0f, 11.3f), 30.0f);
	IdleTime = FMath::Fmod(OverlayClipTime * 1.37f, 10.0f);
	InitialPhaseOffsetSec = OverlayClipTime;
	if (const auto* Walker=Cast<ASpaceNpc>(GetOwningActor()); Walker && SpaceResidentStride::IndividualWalks())
	{
		StrideStep=SpaceResidentStride::FWalk::Choose(Walker->GaitSeed()).Phase;
	}
	if (const AActor* Who = GetOwningActor(); Who && IsInGameThread() && Cast<ASpaceNpc>(Who))
	{
		FSpaceBodySteps::Before();
		auto& Had = GetProxyOnGameThread<FSpaceAnimProxy>().BodyLast.Had;
		Had.bOn = false; GetProxyOnGameThread<FSpaceAnimProxy>().BodyLast.bTook = false;
		if (const FBodyBefore* Was = BodiesBefore.Find(Who->GetUniqueID()); Was && Was->Turns.Num() == SpaceBody::Count && GFrameCounter <= Was->Frame+3)
		{
			for (int32 I = 0; I < SpaceBody::Count; ++I) { const FQuat4f& Q = Was->Turns[I]; Had.Has[I] = Q.SizeSquared() > .5f; Had.Turn[I] = {Q.X, Q.Y, Q.Z, Q.W}; }
			static const bool bPriorSwap = FParse::Param(FCommandLine::Get(), TEXT("PriorSwapJoin"));
			Had.bJoin = !bPriorSwap;
			Had.bOn = Had.Has[SpaceBody::Pelvis] && Had.Has[SpaceBody::Of(SpaceBody::Thigh, 0)];
		}
	}
	NextIdleBreakCooldownSec = 6.0f + SeedFrac * 12.0f;
	IdleBreakCursor = static_cast<int32>(InstHash % 17u);
	ActiveIdleBreakClip = nullptr;
	IdleBreakElapsedSec = 0.0f;
	ActiveHitReactClip = nullptr;
	HitReactElapsedSec = 0.0f;
	bIsDead = false;
	DeathElapsedSec = 0.0f;
	DeathDirLocal = FVector(1.0, 0.0, 0.0);
	DeathSeed = 0;
	BpDeathClipName = NAME_None;
	ActiveDeathClip = nullptr;
	bWasDeadLastFrame = false;
	DryFireTime = -1.f;
	UpperBodyGestureBlend = 0.0f;
	UpperBodySample = FSample(); // No carried stroke may outlive its clip library.
	UpperBodyWeaponIKSuppressAlpha = 0.0f;
	LeftFootGroundNormalWorld = FVector::UpVector;
	RightFootGroundNormalWorld = FVector::UpVector;
	bExplicitLeftHandIKSetThisFrame = false;
	bLastFrameUsedBridgeLeftHandIK = false;
	LastBridgeSyncedLeftHandTargetWorld = FVector::ZeroVector;
	LastBridgeSyncedLeftHandAlpha = 0.0f;

	bDivisionCoverSnapshotActive = false;
	DivisionCoverSnapshot = FSpaceCoverAnimSnapshot();
	bBpDivisionCoverActive = false;
	BpDivisionCoverState = ESpaceCoverState::Exposed;
	BpDivisionCoverFacingShoulder = ESpaceCoverFacing::RightShoulder;
	BpDivisionCoverPeekAlpha = 0.0f;
	BpDivisionCoverCrouchAlpha = 0.0f;
	BpDivisionCoverBlindFireAlpha = 0.0f;
	bBpDivisionBackFlushToWall = false;

	TraversalSnapshot = FSpaceTraversalAnimSnapshot();
	TraversalClipCache.Reset();
	AttemptedTraversalClipPaths.Reset();
	ActiveTraversalClip = nullptr;
	CachedTraversalClipPath.Reset();
	bBpTraversalActive = false;
	BpTraversalAction = ESpaceTraversalAction::None;
	BpTraversalClipPath.Reset();
	BpTraversalNormalizedTime = 0.0f;
	BpTraversalWarpAlpha = 0.0f;
	BpTraversalHandPlantWorldCm = FVector::ZeroVector;
	BpTraversalLeftHandPlantWorldCm = FVector::ZeroVector;
	BpTraversalRightHandPlantWorldCm = FVector::ZeroVector;
	BpTraversalHandPlantIKAlpha = 0.0f;

	bShipErgonomicPoseActive = false;
	ShipErgonomicPose = FSpaceShipErgonomicPoseTarget();
	bBpShipErgonomicActive = false;
	BpShipStationMode = ESpaceShipStationAnimMode::None;
	BpShipRightHandTargetCm = FVector::ZeroVector;
	BpShipRightHandRot = FRotator::ZeroRotator;
	BpShipRightHandWeight = 0.0f;
	BpShipLeftHandTargetCm = FVector::ZeroVector;
	BpShipLeftHandRot = FRotator::ZeroRotator;
	BpShipLeftHandWeight = 0.0f;
	BpShipLeftFootTargetCm = FVector::ZeroVector;
	BpShipLeftFootRot = FRotator::ZeroRotator;
	BpShipLeftFootWeight = 0.0f;
	BpShipRightFootTargetCm = FVector::ZeroVector;
	BpShipRightFootRot = FRotator::ZeroRotator;
	BpShipRightFootWeight = 0.0f;
	BpShipHeadLookTargetCm = FVector::ZeroVector;
	BpShipSpineBreathPitchDeg = 0.0f;
	BpShipSpineCounterLeanRollDeg = 0.0f;
	BpShipLeftHandGripPreset = ESpaceErgonomicFingerGripPreset::Neutral;
	BpShipRightHandGripPreset = ESpaceErgonomicFingerGripPreset::Neutral;

	// Auto-detect MetaHuman body meshes so StraightenSpine() is retired automatically on all 26 MetaHumans,
	// and isolate metahuman_base_skel retargeted clips cleanly from legacy SK_Mannequin spacesuit clips.
	const USkeletalMesh* OwnerMesh = nullptr;
	const USkeleton* OwnerSkel = nullptr;
	if (const USkeletalMeshComponent* SkelComp = Cast<USkeletalMeshComponent>(GetOuter()))
	{
		OwnerMesh = SkelComp->GetSkeletalMeshAsset();
		OwnerSkel = OwnerMesh ? OwnerMesh->GetSkeleton() : nullptr;
		if (OwnerMesh)
		{
			const FString MeshPath = OwnerMesh->GetPathName();
			const FString SkelName = OwnerSkel ? OwnerSkel->GetName() : FString();
			if (MeshPath.Contains(TEXT("/MetaHumans/"), ESearchCase::IgnoreCase)
				|| SkelName.Contains(TEXT("metahuman"), ESearchCase::IgnoreCase))
			{
				Bridge.bMetaHumanPipelineActive = true;
			}
		}
	}

	if (Bridge.bMetaHumanPipelineActive)
	{
		EnsureMotionMatchingDatabasesLoaded();
	}

	const bool bPreferMetaHuman = Bridge.bMetaHumanPipelineActive;
	Library.Reset();
	for (int32 StanceIdx = 0; StanceIdx < 3; ++StanceIdx)
	{
		Clips[StanceIdx] = FStanceClips();
	}
	BenchSitIdleClip = nullptr;
	PilotSitClip = nullptr;
	PilotRiseClip = nullptr;
	BenchLeftClip = BenchRightClip = nullptr;
	BenchSitConvoLClip = nullptr;
	BenchSitConvoRClip = nullptr;
	StandingConvoAgreeClip = nullptr;
	StandingConvoDisagreeClip = nullptr;
	StandingConvoExplainClip = nullptr;
	CqcStrikePrimaryClip = nullptr;
	CqcStrikeSecondaryClip = nullptr;
	for (int32 QuadIdx = 0; QuadIdx < 4; ++QuadIdx)
	{
		for (int32 SevIdx = 0; SevIdx < 3; ++SevIdx)
		{
			DirectionalHitReacts[QuadIdx][SevIdx].Reset();
		}
	}
	HitReactClips.Reset();
	for (int32 QuadIdx = 0; QuadIdx < 4; ++QuadIdx)
	{
		DirectionalDeathClips[QuadIdx].Reset();
	}
	DeathClips.Reset();
	StandingIdleBreakClips.Reset();
	PistolIdleBreakClip = nullptr;
	RifleIdleBreakClip = nullptr;
	BenchSitTwitchClips.Reset();

	// A cooked registry is immutable. Index a rig family once, keeping the
	// metadata and weak sequence references, never an instance's play state.
	// The editor can reimport while running so it gets a fresh index.
	struct FClipIndex
	{
		TMap<FName, FAssetData> Assets;
		TMap<FName, TWeakObjectPtr<UAnimSequence>> Loaded;
		int32 Retargeted = 0;
	};
	static FClipIndex CookedIndices[2];
	FClipIndex EditorIndex;
	FClipIndex& Index = FPlatformProperties::RequiresCookedData() && IsInGameThread()
		? CookedIndices[bPreferMetaHuman ? 1 : 0] : EditorIndex;
	TMap<FName, FAssetData>& AssetIndex = Index.Assets;
	int32& RetargetedIndexedCount = Index.Retargeted;
	if (AssetIndex.IsEmpty())
	{
		IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		if (!FPlatformProperties::RequiresCookedData())
		{
			TArray<FString> ScanFolders;
			if (bPreferMetaHuman)
			{
				ScanFolders.Add(FString(MetaHumanRetargetedFolder));
				ScanFolders.Add(FString(MetaHumanClipFolder));
			}
			ScanFolders.Add(FString(ClipFolder));
			Registry.ScanPathsSynchronous(ScanFolders);
		}
		TSet<FName> ExactIndexedKeys;
		const auto IndexFolderClips = [&Registry, &AssetIndex, &ExactIndexedKeys](
			const TCHAR* FolderPath,
			const bool bRegisterStrippedAlias,
			const bool bAllowOverwrite,
			int32* OutCount)
		{
			TArray<FAssetData> FoundAssets;
			Registry.GetAssetsByPath(FName(FolderPath), FoundAssets, /*bRecursive=*/true);
			const FTopLevelAssetPath AnimSeqClassPath = UAnimSequence::StaticClass()->GetClassPathName();
			for (const FAssetData& Asset : FoundAssets)
			{
				if (Asset.AssetClassPath != AnimSeqClassPath)
				{
					continue;
				}
				if (OutCount)
				{
					++(*OutCount);
				}
				const FName ExactName = Asset.AssetName;
				if (bAllowOverwrite || !AssetIndex.Contains(ExactName))
				{
					AssetIndex.Add(ExactName, Asset);
					ExactIndexedKeys.Add(ExactName);
				}
				if (bRegisterStrippedAlias)
				{
					const FName AliasName = NormalizeMetaHumanClipAlias(ExactName);
					if (!AliasName.IsNone() && AliasName != ExactName && (bAllowOverwrite || !ExactIndexedKeys.Contains(AliasName)))
					{
						if (bAllowOverwrite || !AssetIndex.Contains(AliasName))
						{
							AssetIndex.Add(AliasName, Asset);
						}
					}
				}
			}
		};

		if (bPreferMetaHuman)
		{
			IndexFolderClips(MetaHumanRetargetedFolder, /*bRegisterStrippedAlias=*/true, /*bAllowOverwrite=*/true, &RetargetedIndexedCount);
			IndexFolderClips(MetaHumanClipFolder, /*bRegisterStrippedAlias=*/true, /*bAllowOverwrite=*/false, nullptr);
			IndexFolderClips(ClipFolder, /*bRegisterStrippedAlias=*/false, /*bAllowOverwrite=*/false, nullptr);
		}
		else
		{
			IndexFolderClips(ClipFolder, /*bRegisterStrippedAlias=*/false, /*bAllowOverwrite=*/true, nullptr);
		}

	}
	if (AssetIndex.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("No animations indexed under %s / %s."), MetaHumanRetargetedFolder, ClipFolder);
	}

	TSet<const UAnimSequence*> BoundUniqueClips;
	TMap<const USkeleton*, bool> CompatibleSkeletons;
	const auto ResolveClipByName = [this, &Index, &AssetIndex, &BoundUniqueClips, &CompatibleSkeletons, OwnerMesh, OwnerSkel, bPreferMetaHuman](const FName InKey, bool bLoadedOnly=false) -> const UAnimSequence*
	{
		if (InKey.IsNone())
		{
			return nullptr;
		}
		if (const TObjectPtr<UAnimSequence>* Cached = Library.Find(InKey))
		{
			return Cached->Get();
		}
		const FAssetData* FoundData = AssetIndex.Find(InKey);
		if (!FoundData)
		{
			return nullptr;
		}
		TWeakObjectPtr<UAnimSequence>& Cached = Index.Loaded.FindOrAdd(FoundData->PackageName);
		UAnimSequence* LoadedClip = Cached.Get();
		if (!LoadedClip)
		{
			LoadedClip = Cast<UAnimSequence>(bLoadedOnly ? FoundData->FastGetAsset(false) : FoundData->GetAsset());
			Cached = LoadedClip;
		}
		if (!LoadedClip)
		{
			return nullptr;
		}
		const USkeleton* ClipSkeleton = LoadedClip->GetSkeleton();
		const bool* Compatible = CompatibleSkeletons.Find(ClipSkeleton);
		if (!Compatible)
		{
			Compatible = &CompatibleSkeletons.Add(ClipSkeleton, IsClipCompatibleWithOwner(LoadedClip, OwnerMesh, OwnerSkel));
		}
		if (!*Compatible)
		{
			return nullptr;
		}
		Library.Add(FoundData->AssetName, LoadedClip);
		if (bPreferMetaHuman)
		{
			const FName StrippedAlias = NormalizeMetaHumanClipAlias(FoundData->AssetName);
			if (!StrippedAlias.IsNone() && !Library.Contains(StrippedAlias))
			{
				Library.Add(StrippedAlias, LoadedClip);
			}
		}
		BoundUniqueClips.Add(LoadedClip);
		return LoadedClip;
	};

	const auto FindFirst = [&ResolveClipByName, bPreferMetaHuman](std::initializer_list<const TCHAR*> Candidates) -> const UAnimSequence*
	{
		for (const TCHAR* RawName : Candidates)
		{
			if (!RawName || !*RawName)
			{
				continue;
			}
			const FName CandName(RawName);
			if (bPreferMetaHuman)
			{
				const FName BaseAlias = NormalizeMetaHumanClipAlias(CandName);
				const FName PrefixedName(*FString::Printf(TEXT("MH_%s"), *BaseAlias.ToString()));
				if (const UAnimSequence* Hit = ResolveClipByName(PrefixedName))
				{
					return Hit;
				}
				if (const UAnimSequence* Hit = ResolveClipByName(CandName))
				{
					return Hit;
				}
				if (const UAnimSequence* Hit = ResolveClipByName(BaseAlias))
				{
					return Hit;
				}
			}
			else
			{
				const FString RawStr(RawName);
				if (!RawStr.StartsWith(TEXT("MH_"), ESearchCase::IgnoreCase))
				{
					if (const UAnimSequence* Hit = ResolveClipByName(CandName))
					{
						return Hit;
					}
				}
			}
		}
		return nullptr;
	};

	const auto FillMissingDiagonalsFromCardinals = [](const UAnimSequence* (&Gait)[8])
	{
		// Indices: 0=Fwd, 1=Fwd_Right, 2=Right, 3=Bwd_Right, 4=Bwd, 5=Bwd_Left, 6=Left, 7=Fwd_Left
		if (!Gait[1]) { Gait[1] = Gait[0] ? Gait[0] : Gait[2]; }
		if (!Gait[3]) { Gait[3] = Gait[4] ? Gait[4] : Gait[2]; }
		if (!Gait[5]) { Gait[5] = Gait[4] ? Gait[4] : Gait[6]; }
		if (!Gait[7]) { Gait[7] = Gait[0] ? Gait[0] : Gait[6]; }
	};

	// --- 0. Unarmed (Real Epic GASP Relaxed/Neutral 8-Way Locomotion -> Lyra Unarmed -> Mannequin) ---
	{
		const bool bResident = bPreferMetaHuman && SpaceResidentStride::Enabled() && Cast<ASpaceNpc>(GetOwningActor());
		if (bResident || (bPreferMetaHuman && SpacePlayerStride::Enabled() && Cast<ASpaceCharacter>(GetOwningActor())))
		{
			// Only the local character loads these takes. Residents share
			// already-resident compatible clips without synchronous I/O.
			for (int32 I=1; I<static_cast<int32>(SpacePlayerStride::ETake::Count); ++I)
			{
				ResolveClipByName(PilotStrideTake(static_cast<SpacePlayerStride::ETake>(I)),bResident);
			}
			for (int32 I=0; I<4; ++I)
			{
				ResolveClipByName(PilotGradeTake((I&1)!=0,I>=2),bResident);
			}
			if (SpaceResidentStride::IndividualWalks()) { ResolveClipByName(ResidentWalkTake(),bResident); }
			if (!bResident && SpacePlayerCrouch::Enabled())
			{
				ResolveClipByName(PilotCrouchTake(true));
				ResolveClipByName(PilotCrouchTake(false));
			}
		}
		FStanceClips& Unarmed = Clips[0];
		Unarmed.Idle = FindFirst({
			TEXT("MH_M_Relaxed_Stand_Idle_Loop"),
			TEXT("MH_M_Relaxed_Stand_Idle_Break_v01"),
			TEXT("MH_M_Neutral_Stand_Idle_Loop"),
			TEXT("MH_M_Neutral_Stand_Idle_Break_v01"),
			TEXT("MH_LookAtPOI_test_relaxed_idle_loop"),
			TEXT("MH_MM_Unarmed_Idle_Ready"),
			TEXT("MH_MF_Unarmed_Idle_Ready"),
			TEXT("MM_Idle")});
		Unarmed.IdleHipfire = Unarmed.Idle;
		Unarmed.Fall = FindFirst({TEXT("MH_MM_Unarmed_Jump_Fall_Loop"), TEXT("MM_Fall_Loop")});
		Unarmed.CrouchIdle = FindFirst({
			TEXT("MH_M_Neutral_Crouch_Idle_Loop"),
			TEXT("MH_M_Neutral_Crouch_Loop_F"),
			TEXT("MH_MM_Unarmed_Crouch_Idle"),
			TEXT("MH_LookAtPOI_test_crouch_loop")});

		Unarmed.Walk[0] = FindFirst({TEXT("MH_M_Relaxed_Walk_Loop_F"), TEXT("MH_M_Neutral_Walk_Loop_F"), TEXT("MH_MF_Unarmed_Walk_Fwd"), TEXT("MH_MM_Unarmed_Walk_Fwd"), TEXT("MH_LookAtPOI_test_walk_loop"), TEXT("MF_Unarmed_Walk_Fwd")});
		Unarmed.Walk[1] = FindFirst({TEXT("MH_M_Relaxed_Walk_Loop_FR"), TEXT("MH_M_Neutral_Walk_Loop_FR"), TEXT("MF_Unarmed_Walk_Fwd_Right")});
		Unarmed.Walk[2] = FindFirst({TEXT("MH_M_Relaxed_Walk_Loop_RL"), TEXT("MH_M_Relaxed_Walk_Loop_RR_offset"), TEXT("MH_M_Neutral_Walk_Loop_RR"), TEXT("MH_M_Neutral_Walk_Loop_RL"), TEXT("MH_M_Relaxed_Walk_Loop_R"), TEXT("MH_M_Neutral_Walk_Loop_R"), TEXT("MH_MF_Unarmed_Walk_Right"), TEXT("MH_MM_Unarmed_Walk_Right"), TEXT("MF_Unarmed_Walk_Right")});
		Unarmed.Walk[3] = FindFirst({TEXT("MH_M_Relaxed_Walk_Loop_BR"), TEXT("MH_M_Neutral_Walk_Loop_BR"), TEXT("MF_Unarmed_Walk_Bwd_Right")});
		Unarmed.Walk[4] = FindFirst({TEXT("MH_M_Relaxed_Walk_Loop_B"), TEXT("MH_M_Neutral_Walk_Loop_B"), TEXT("MH_MF_Unarmed_Walk_Bwd"), TEXT("MH_MM_Unarmed_Walk_Bwd"), TEXT("MF_Unarmed_Walk_Bwd")});
		Unarmed.Walk[5] = FindFirst({TEXT("MH_M_Relaxed_Walk_Loop_BL"), TEXT("MH_M_Neutral_Walk_Loop_BL"), TEXT("MF_Unarmed_Walk_Bwd_Left")});
		// (To the left with the hips turned that way, as to the right: in "LL" they point backwards, and coming round while walking swung them through 90 degrees and back.)
		static const bool bPriorLeftStep = FParse::Param(FCommandLine::Get(), TEXT("PriorLeftStep"));
		Unarmed.Walk[6] = FindFirst({bPriorLeftStep ? TEXT("MH_M_Relaxed_Walk_Loop_LL") : TEXT("MH_M_Neutral_Walk_Loop_LR"), TEXT("MH_M_Relaxed_Walk_Loop_LL"), TEXT("MH_M_Relaxed_Walk_Loop_LR_offset"), TEXT("MH_M_Neutral_Walk_Loop_LL"), TEXT("MH_M_Neutral_Walk_Loop_LR"), TEXT("MH_M_Relaxed_Walk_Loop_L"), TEXT("MH_M_Neutral_Walk_Loop_L"), TEXT("MH_MF_Unarmed_Walk_Left"), TEXT("MH_MM_Unarmed_Walk_Left"), TEXT("MF_Unarmed_Walk_Left")});
		Unarmed.Walk[7] = FindFirst({TEXT("MH_M_Relaxed_Walk_Loop_FL"), TEXT("MH_M_Neutral_Walk_Loop_FL"), TEXT("MF_Unarmed_Walk_Fwd_Left")});
		FillMissingDiagonalsFromCardinals(Unarmed.Walk);

		Unarmed.Jog[0] = FindFirst({TEXT("MH_M_Relaxed_Run_Loop_F"), TEXT("MH_M_Neutral_Run_Loop_F"), TEXT("MH_MF_Unarmed_Jog_Fwd"), TEXT("MH_MM_Unarmed_Jog_Fwd"), TEXT("MH_LookAtPOI_test_sprint_loop"), TEXT("MF_Unarmed_Jog_Fwd")});
		Unarmed.Jog[1] = FindFirst({TEXT("MH_M_Relaxed_Run_Loop_FR"), TEXT("MH_M_Neutral_Run_Loop_FR"), TEXT("MF_Unarmed_Jog_Fwd_Right")});
		Unarmed.Jog[2] = FindFirst({TEXT("MH_M_Relaxed_Run_Loop_RL"), TEXT("MH_M_Neutral_Run_Loop_RR"), TEXT("MH_M_Neutral_Run_Loop_RL"), TEXT("MH_M_Relaxed_Run_Loop_RR_offset"), TEXT("MH_M_Relaxed_Run_Loop_R"), TEXT("MH_M_Neutral_Run_Loop_R"), TEXT("MH_MF_Unarmed_Jog_Right"), TEXT("MH_MM_Unarmed_Jog_Right"), TEXT("MF_Unarmed_Jog_Right")});
		Unarmed.Jog[3] = FindFirst({TEXT("MH_M_Relaxed_Run_Loop_BR"), TEXT("MH_M_Neutral_Run_Loop_BR"), TEXT("MF_Unarmed_Jog_Bwd_Right")});
		Unarmed.Jog[4] = FindFirst({TEXT("MH_M_Relaxed_Run_Loop_B"), TEXT("MH_M_Neutral_Run_Loop_B"), TEXT("MH_MF_Unarmed_Jog_Bwd"), TEXT("MH_MM_Unarmed_Jog_Bwd"), TEXT("MF_Unarmed_Jog_Bwd")});
		Unarmed.Jog[5] = FindFirst({TEXT("MH_M_Relaxed_Run_Loop_BL"), TEXT("MH_M_Neutral_Run_Loop_BL"), TEXT("MF_Unarmed_Jog_Bwd_Left")});
		Unarmed.Jog[6] = FindFirst({bPriorLeftStep ? TEXT("MH_M_Relaxed_Run_Loop_LL") : TEXT("MH_M_Neutral_Run_Loop_LR"), TEXT("MH_M_Relaxed_Run_Loop_LL"), TEXT("MH_M_Neutral_Run_Loop_LL"), TEXT("MH_M_Neutral_Run_Loop_LR"), TEXT("MH_M_Relaxed_Run_Loop_LR_offset"), TEXT("MH_M_Relaxed_Run_Loop_L"), TEXT("MH_M_Neutral_Run_Loop_L"), TEXT("MH_MF_Unarmed_Jog_Left"), TEXT("MH_MM_Unarmed_Jog_Left"), TEXT("MF_Unarmed_Jog_Left")});
		Unarmed.Jog[7] = FindFirst({TEXT("MH_M_Relaxed_Run_Loop_FL"), TEXT("MH_M_Neutral_Run_Loop_FL"), TEXT("MF_Unarmed_Jog_Fwd_Left")});
		FillMissingDiagonalsFromCardinals(Unarmed.Jog);

		Unarmed.CrouchWalk[0] = FindFirst({TEXT("MH_M_Relaxed_Crouch_Loop_F"), TEXT("MH_M_Neutral_Crouch_Loop_F"), TEXT("MH_MM_Unarmed_Crouch_Walk_Fwd")});
		Unarmed.CrouchWalk[1] = FindFirst({TEXT("MH_M_Relaxed_Crouch_Loop_FR"), TEXT("MH_M_Neutral_Crouch_Loop_FR")});
		Unarmed.CrouchWalk[2] = FindFirst({TEXT("MH_M_Relaxed_Crouch_Loop_RR"), TEXT("MH_M_Neutral_Crouch_Loop_RR"), TEXT("MH_M_Relaxed_Crouch_Loop_RL"), TEXT("MH_M_Neutral_Crouch_Loop_RL"), TEXT("MH_MM_Unarmed_Crouch_Walk_Right")});
		Unarmed.CrouchWalk[3] = FindFirst({TEXT("MH_M_Relaxed_Crouch_Loop_BR"), TEXT("MH_M_Neutral_Crouch_Loop_BR")});
		Unarmed.CrouchWalk[4] = FindFirst({TEXT("MH_M_Relaxed_Crouch_Loop_B"), TEXT("MH_M_Neutral_Crouch_Loop_B"), TEXT("MH_MM_Unarmed_Crouch_Walk_Bwd")});
		Unarmed.CrouchWalk[5] = FindFirst({TEXT("MH_M_Relaxed_Crouch_Loop_BL"), TEXT("MH_M_Neutral_Crouch_Loop_BL")});
		Unarmed.CrouchWalk[6] = FindFirst({TEXT("MH_M_Relaxed_Crouch_Loop_LL"), TEXT("MH_M_Neutral_Crouch_Loop_LL"), TEXT("MH_M_Relaxed_Crouch_Loop_LR"), TEXT("MH_M_Neutral_Crouch_Loop_LR"), TEXT("MH_MM_Unarmed_Crouch_Walk_Left")});
		Unarmed.CrouchWalk[7] = FindFirst({TEXT("MH_M_Relaxed_Crouch_Loop_FL"), TEXT("MH_M_Neutral_Crouch_Loop_FL")});

		Unarmed.Sprint[0] = FindFirst({TEXT("MH_M_Neutral_Sprint_Loop_F"), TEXT("MH_M_Relaxed_Sprint_Loop_F")});
		Unarmed.Sprint[1] = FindFirst({TEXT("MH_M_Neutral_Sprint_Loop_FR"), TEXT("MH_M_Relaxed_Sprint_Loop_FR")});
		Unarmed.Sprint[7] = FindFirst({TEXT("MH_M_Neutral_Sprint_Loop_FL"), TEXT("MH_M_Relaxed_Sprint_Loop_FL")});
		FillMissingDiagonalsFromCardinals(Unarmed.CrouchWalk);
	}

	// --- 1. Pistol & 2. Rifle (Retargeted Epic Lyra MH_MM_* / MH_MF_* -> Legacy Mannequin) ---
	const auto BindWeaponStance = [&FindFirst, &FillMissingDiagonalsFromCardinals, &ResolveClipByName, bPreferMetaHuman](
		FStanceClips& TargetSet,
		const TCHAR* WeaponName,
		const bool bPreferFemaleAds)
	{
		const auto FindDirClip = [&ResolveClipByName, bPreferMetaHuman, WeaponName](const TCHAR* GaitTag, const TCHAR* DirName) -> const UAnimSequence*
		{
			const FName Candidates[3] = {
				FName(*FString::Printf(TEXT("MH_MM_%s_%s_%s"), WeaponName, GaitTag, DirName)),
				FName(*FString::Printf(TEXT("MH_MF_%s_%s_%s"), WeaponName, GaitTag, DirName)),
				FName(*FString::Printf(TEXT("MF_%s_%s_%s"), WeaponName, GaitTag, DirName)),
			};
			if (bPreferMetaHuman)
			{
				for (const FName Cand : Candidates)
				{
					if (const UAnimSequence* Hit = ResolveClipByName(Cand))
					{
						return Hit;
					}
				}
			}
			else
			{
				if (const UAnimSequence* Hit = ResolveClipByName(Candidates[2]))
				{
					return Hit;
				}
			}
			return nullptr;
		};

		for (int32 Way = 0; Way < 8; ++Way)
		{
			TargetSet.Walk[Way] = FindDirClip(TEXT("Walk"), DirectionNames[Way]);
			TargetSet.Jog[Way] = FindDirClip(TEXT("Jog"), DirectionNames[Way]);
			TargetSet.CrouchWalk[Way] = FindDirClip(TEXT("Crouch_Walk"), DirectionNames[Way]);
		}
		FillMissingDiagonalsFromCardinals(TargetSet.Walk);
		FillMissingDiagonalsFromCardinals(TargetSet.Jog);
		FillMissingDiagonalsFromCardinals(TargetSet.CrouchWalk);

		const FString MmAds = FString::Printf(TEXT("MH_MM_%s_Idle_ADS"), WeaponName);
		const FString MfAds = FString::Printf(TEXT("MH_MF_%s_Idle_ADS"), WeaponName);
		const FString LegacyAds = FString::Printf(TEXT("MF_%s_Idle_ADS"), WeaponName);
		TargetSet.Idle = bPreferFemaleAds
			? FindFirst({*MfAds, *MmAds, *LegacyAds})
			: FindFirst({*MmAds, *MfAds, *LegacyAds});

		const FString MmHip = FString::Printf(TEXT("MH_MM_%s_Idle_Hipfire"), WeaponName);
		const FString MfHip = FString::Printf(TEXT("MH_MF_%s_Idle_Hipfire"), WeaponName);
		TargetSet.IdleHipfire = FindFirst({*MmHip, *MfHip, *MmAds, *MfAds, *LegacyAds});

		const FString CrouchHip = FString::Printf(TEXT("MH_MM_%s_Crouch_Idle_Hipfire"), WeaponName);
		const FString CrouchStd = FString::Printf(TEXT("MH_MM_%s_Crouch_Idle"), WeaponName);
		const FString CrouchOvr = FString::Printf(TEXT("MH_MM_%s_Crouch_OverridePose"), WeaponName);
		TargetSet.CrouchIdle = FindFirst({*CrouchHip, *CrouchStd, *CrouchOvr, TEXT("MH_M_Neutral_Crouch_Loop_F"), TEXT("MH_M_Neutral_Crouch_Idle_Loop")});

		const FString MhFall = FString::Printf(TEXT("MH_MM_%s_Jump_Fall_Loop"), WeaponName);
		const FString LegacyFall = FString::Printf(TEXT("MM_%s_Jump_Fall_Loop"), WeaponName);
		TargetSet.Fall = FindFirst({*MhFall, *LegacyFall});

		const FString AoPrefixPrimary = bPreferFemaleAds
			? FString::Printf(TEXT("MH_MF_%s_Idle_ADS_AO_"), WeaponName)
			: FString::Printf(TEXT("MH_MM_%s_Idle_ADS_AO_"), WeaponName);
		const FString AoPrefixAlt = bPreferFemaleAds
			? FString::Printf(TEXT("MH_MM_%s_Idle_ADS_AO_"), WeaponName)
			: FString::Printf(TEXT("MH_MF_%s_Idle_ADS_AO_"), WeaponName);
		const FString LegacyAoPrefix = bPreferFemaleAds
			? FString::Printf(TEXT("MF_%s_Idle_ADS_AO_"), WeaponName)
			: FString::Printf(TEXT("MM_%s_Idle_ADS_AO_"), WeaponName);

		// Full 9-point 2D AimOffset grids: [Yaw: 0=Left, 1=Center, 2=Right][Pitch: 0=Down, 1=Center, 2=Up]
		const FString CrouchAoPrefix = FString::Printf(TEXT("MH_MM_%s_Crouch_Idle_AO_"), WeaponName);
		const FString HipfireAoPrefix = FString::Printf(TEXT("MH_MM_%s_Idle_Hipfire_AO_"), WeaponName);
		static const TCHAR* AoSuffixGrid[3][3] = {
			{TEXT("LD"), TEXT("LC"), TEXT("LU")},
			{TEXT("CD"), TEXT("CC"), TEXT("CU")},
			{TEXT("RD"), TEXT("RC"), TEXT("RU")},
		};
		for (int32 YawIdx = 0; YawIdx < 3; ++YawIdx)
		{
			for (int32 PitchIdx = 0; PitchIdx < 3; ++PitchIdx)
			{
				const TCHAR* Suffix = AoSuffixGrid[YawIdx][PitchIdx];
				const FString Ao1 = AoPrefixPrimary + Suffix;
				const FString Ao2 = AoPrefixAlt + Suffix;
				const FString Ao3 = LegacyAoPrefix + Suffix;
				TargetSet.AimGrid[YawIdx][PitchIdx] = FindFirst({*Ao1, *Ao2, *Ao3});

				const FString CrouchAo = CrouchAoPrefix + Suffix;
				TargetSet.CrouchAimGrid[YawIdx][PitchIdx] = FindFirst({*CrouchAo});

				const FString HipfireAo = HipfireAoPrefix + Suffix;
				TargetSet.HipfireAimGrid[YawIdx][PitchIdx] = FindFirst({*HipfireAo});
			}
		}
		TargetSet.AimDown = TargetSet.AimGrid[1][0];
		TargetSet.AimLevel = TargetSet.AimGrid[1][1];
		TargetSet.AimUp = TargetSet.AimGrid[1][2];

		const FString MhFire = FString::Printf(TEXT("MH_MM_%s_Fire"), WeaponName);
		const FString LegacyFire = FString::Printf(TEXT("MM_%s_Fire"), WeaponName);
		const FString MhDryFire = FString::Printf(TEXT("MH_MM_%s_DryFire"), WeaponName);
		const FString MhDryFireAdd = FString::Printf(TEXT("MH_MM_%s_DryFire_Additive"), WeaponName);
		const FString MhReload = FString::Printf(TEXT("MH_MM_%s_Reload"), WeaponName);
		const FString MhEquip = FString::Printf(TEXT("MH_MM_%s_Equip"), WeaponName);
		const FString MhUnequip = FString::Printf(TEXT("MH_MM_%s_Unequip"), WeaponName);
		const FString MhUnequipAlt = FString::Printf(TEXT("MH_MF_%s_Unequip"), WeaponName);
		const FString MhMelee = FString::Printf(TEXT("MH_MM_%s_Melee"), WeaponName);
		TargetSet.Fire = FindFirst({*MhFire, *LegacyFire});
		TargetSet.DryFire = FindFirst({*MhDryFire, *MhDryFireAdd});
		TargetSet.Reload = FindFirst({*MhReload});
		TargetSet.Equip = FindFirst({*MhEquip});
		TargetSet.Unequip = FindFirst({*MhUnequip, *MhUnequipAlt});
		TargetSet.Melee = FindFirst({*MhMelee});
	};

	BindWeaponStance(Clips[1], TEXT("Pistol"), /*bPreferFemaleAds=*/false);
	BindWeaponStance(Clips[2], TEXT("Rifle"), /*bPreferFemaleAds=*/false);

	// --- 2B. Verified Lyra Directional Death Clips (MH_MM_Death_* on MetaHumans, MM_Death_* on Mannequins) ---
	{
		const auto AddDirectionalDeath = [this, &FindFirst](const int32 QuadrantIdx, const TCHAR* MhName, const TCHAR* LegacyName)
		{
			if (const UAnimSequence* ClipPtr = FindFirst({MhName, LegacyName}))
			{
				DirectionalDeathClips[QuadrantIdx].AddUnique(ClipPtr);
				DeathClips.AddUnique(ClipPtr);
			}
		};
		AddDirectionalDeath(0, TEXT("MH_MM_Death_Front_01"), TEXT("MM_Death_Front_01"));
		AddDirectionalDeath(0, TEXT("MH_MM_Death_Front_02"), TEXT("MM_Death_Front_02"));
		AddDirectionalDeath(0, TEXT("MH_MM_Death_Front_03"), TEXT("MM_Death_Front_03"));
		AddDirectionalDeath(1, TEXT("MH_MM_Death_Back_01"),  TEXT("MM_Death_Back_01"));
		AddDirectionalDeath(2, TEXT("MH_MM_Death_Left_01"),  TEXT("MM_Death_Left_01"));
		AddDirectionalDeath(3, TEXT("MH_MM_Death_Right_01"), TEXT("MM_Death_Right_01"));
	}

	// --- 3. Retargeted Epic GASP Bench Sit, Seated/Standing Social Gestures & Unarmed CQC Strikes ---
	if (bPreferMetaHuman)
	{
		BenchSitIdleClip = FindFirst({
			TEXT("MH_M_interaction_bench_idle_loop"),
			TEXT("MH_int_sit_bench_sit_idle_loop")});
		PilotSitClip = FindFirst({TEXT("MH_int_sit_bench_sit_into_fwd")});
		PilotRiseClip = FindFirst({TEXT("MH_int_sit_bench_sit_out_stand")});
		if (SpaceBench::Enabled())
		{
			BenchLeftClip = FindFirst({TEXT("MH_int_sit_bench_sit_into_L_90")});
			BenchRightClip = FindFirst({TEXT("MH_int_sit_bench_sit_into_R_90")});
		}
		BenchSitConvoLClip = FindFirst({
			TEXT("MH_int_sit_bench_sit_convo_L"),
			TEXT("MH_M_interaction_bench_idle_loop"),
			TEXT("MH_int_sit_bench_sit_idle_loop")});
		BenchSitConvoRClip = FindFirst({
			TEXT("MH_int_sit_bench_sit_convo_R"),
			TEXT("MH_M_interaction_bench_idle_loop"),
			TEXT("MH_int_sit_bench_sit_idle_loop")});
		StandingConvoAgreeClip = FindFirst({TEXT("MH_LookAtPOI_test_relaxed_gesture_agree_v2")});
		StandingConvoDisagreeClip = FindFirst({TEXT("MH_LookAtPOI_test_relaxed_gesture_disagree_v2")});
		StandingConvoExplainClip = FindFirst({TEXT("MH_LookAtPOI_test_relaxed_gesture_come_on_in")});
		CqcStrikePrimaryClip = FindFirst({
			TEXT("MH_M_relaxed_ragdoll_shove_stand_F_A"),
			TEXT("MH_M_relaxed_ragdoll_shove_stand_F_A_"),
			TEXT("MH_M_relaxed_takedown_stand_F_A"),
			TEXT("MH_M_relaxed_takedown_stand_F_A_"),
			TEXT("MH_MM_Rifle_Melee")});
		CqcStrikeSecondaryClip = FindFirst({
			TEXT("MH_M_relaxed_takedown_stand_L_A"),
			TEXT("MH_M_relaxed_takedown_stand_L_A_"),
			TEXT("MH_M_relaxed_ragdoll_shove_stand_L_A"),
			TEXT("MH_M_relaxed_ragdoll_shove_stand_L_A_"),
			TEXT("MH_MM_Pistol_Melee")});

		// Load all 13 directional HitReact clips into [Quadrant: 0=Front,1=Back,2=Left,3=Right][Severity: 0=Lgt,1=Med,2=Hvy].
		const auto AddIfValid = [](TArray<const UAnimSequence*>& OutList, const UAnimSequence* ClipPtr)
		{
			if (ClipPtr != nullptr)
			{
				OutList.AddUnique(ClipPtr);
			}
		};
		const auto AddDirectionalHitReact = [this, &FindFirst, &AddIfValid](const int32 QuadrantIdx, const int32 SeverityIdx, const TCHAR* ClipName)
		{
			if (const UAnimSequence* ClipPtr = FindFirst({ClipName}))
			{
				AddIfValid(DirectionalHitReacts[QuadrantIdx][SeverityIdx], ClipPtr);
				AddIfValid(HitReactClips, ClipPtr);
			}
		};
		// Front (7 clips: 4 Light, 2 Med, 1 Heavy)
		AddDirectionalHitReact(0, 0, TEXT("MH_MM_HitReact_Front_Lgt_01"));
		AddDirectionalHitReact(0, 0, TEXT("MH_MM_HitReact_Front_Lgt_02"));
		AddDirectionalHitReact(0, 0, TEXT("MH_MM_HitReact_Front_Lgt_03"));
		AddDirectionalHitReact(0, 0, TEXT("MH_MM_HitReact_Front_Lgt_04"));
		AddDirectionalHitReact(0, 1, TEXT("MH_MM_HitReact_Front_Med_01"));
		AddDirectionalHitReact(0, 1, TEXT("MH_MM_HitReact_Front_Med_02"));
		AddDirectionalHitReact(0, 2, TEXT("MH_MM_HitReact_Front_Hvy_01"));
		// Back (2 clips: 1 Light, 1 Med)
		AddDirectionalHitReact(1, 0, TEXT("MH_MM_HitReact_Back_Lgt_01"));
		AddDirectionalHitReact(1, 1, TEXT("MH_MM_HitReact_Back_Med_01"));
		// Left (2 clips: 1 Light, 1 Med)
		AddDirectionalHitReact(2, 0, TEXT("MH_MM_HitReact_Left_Lgt_01"));
		AddDirectionalHitReact(2, 1, TEXT("MH_MM_HitReact_Left_Med_01"));
		// Right (2 clips: 1 Light, 1 Med)
		AddDirectionalHitReact(3, 0, TEXT("MH_MM_HitReact_Right_Lgt_01"));
		AddDirectionalHitReact(3, 1, TEXT("MH_MM_HitReact_Right_Med_01"));

		// Anti-sync standing idle breaks, armed idle fidgets, and seated bench twitches.
		AddIfValid(StandingIdleBreakClips, FindFirst({TEXT("MH_M_Relaxed_Stand_Idle_Break_v01")}));
		AddIfValid(StandingIdleBreakClips, FindFirst({TEXT("MH_M_Relaxed_Stand_Idle_Break_v02")}));
		AddIfValid(StandingIdleBreakClips, FindFirst({TEXT("MH_M_Relaxed_Stand_Idle_Break_v03")}));
		// (All twelve that were captured, and not three: they begin and end in the idle's own pose.)
		if (!FParse::Param(FCommandLine::Get(), TEXT("PriorFidgets")))
		{
			for (int32 I = 4; I <= 12; ++I) { AddIfValid(StandingIdleBreakClips, FindFirst({*FString::Printf(TEXT("MH_M_Relaxed_Stand_Idle_Break_v%02d"), I)})); }
		}
		AddIfValid(StandingIdleBreakClips, FindFirst({TEXT("MH_MM_Unarmed_IdleBreak_Scan")}));
		AddIfValid(StandingIdleBreakClips, FindFirst({TEXT("MH_MM_Unarmed_IdleBreak_Fidget")}));

		PistolIdleBreakClip = FindFirst({TEXT("MH_MF_Pistol_IdleBreak_Scan")});
		// (The clip itself has the left arm in the belly for three seconds of its ten: not used any more.)
		RifleIdleBreakClip = FParse::Param(FCommandLine::Get(), TEXT("PriorFightFidget")) ? FindFirst({TEXT("MH_Mf_Rifle_IdleBreak_Fidget"), TEXT("MH_MF_Rifle_IdleBreak_Fidget")}) : nullptr;

		AddIfValid(BenchSitTwitchClips, FindFirst({TEXT("MH_int_sit_bench_sit_idle_twitch_v1")}));
		AddIfValid(BenchSitTwitchClips, FindFirst({TEXT("MH_int_sit_bench_sit_idle_twitch_v2")}));
		AddIfValid(BenchSitTwitchClips, FindFirst({TEXT("MH_int_sit_bench_sit_idle_twitch_v3")}));

		static bool bLoggedMetaHumanLibrary = false;
		if (!bLoggedMetaHumanLibrary)
		{
			bLoggedMetaHumanLibrary = true;
			const auto ClipNameOrNone = [](const UAnimSequence* ClipPtr) -> FString
			{
				return ClipPtr ? ClipPtr->GetName() : FString(TEXT("NONE"));
			};
			UE_LOG(LogTemp, Display,
				TEXT("[SpaceAnimInstance] MetaHuman GASP/Lyra library loaded: %d compatible clips (%d indexed in Retargeted) (idle=%s, walk=%s, jog=%s, rifle=%s, pistol=%s, bench=%s, crouch=%s, cqc=%s)"),
				BoundUniqueClips.Num(),
				RetargetedIndexedCount,
				*ClipNameOrNone(Clips[0].Idle),
				*ClipNameOrNone(Clips[0].Walk[0]),
				*ClipNameOrNone(Clips[0].Jog[0]),
				*ClipNameOrNone(Clips[2].IdleHipfire ? Clips[2].IdleHipfire : Clips[2].Idle),
				*ClipNameOrNone(Clips[1].IdleHipfire ? Clips[1].IdleHipfire : Clips[1].Idle),
				*ClipNameOrNone(BenchSitIdleClip),
				*ClipNameOrNone(Clips[2].CrouchIdle ? Clips[2].CrouchIdle : Clips[0].CrouchIdle),
				*ClipNameOrNone(CqcStrikePrimaryClip));
		}
	}
}

void USpaceAnimInstance::Fire()
{
	FireTime = 0.f;
}

void USpaceAnimInstance::DryFire()
{
	DryFireTime = 0.f;
}

void USpaceAnimInstance::SetExplicitLeftHandIKTarget(
	const FVector& InTargetWorld,
	const FRotator& InRotWorld,
	const float InAlpha)
{
	LeftHandIKTargetWorld = InTargetWorld;
	LeftHandIKRotationWorld = InRotWorld;
	LeftHandIKAlpha = FMath::Clamp(InAlpha, 0.0f, 1.0f);
	bExplicitLeftHandIKSetThisFrame = true;
	bLastFrameUsedBridgeLeftHandIK = false;
}

UAnimSequence* USpaceAnimInstance::ResolveTraversalClip(const FString& AssetPath)
{
	if (AssetPath.IsEmpty())
	{
		return nullptr;
	}

	const FName PathKey(*AssetPath);
	if (const TObjectPtr<UAnimSequence>* CachedPtr = TraversalClipCache.Find(PathKey))
	{
		return CachedPtr->Get();
	}

	FString ShortAssetName = AssetPath;
	int32 LastSlashIdx = INDEX_NONE;
	if (AssetPath.FindLastChar(TEXT('/'), LastSlashIdx))
	{
		ShortAssetName = AssetPath.Mid(LastSlashIdx + 1);
	}
	int32 DotIdx = INDEX_NONE;
	if (ShortAssetName.FindChar(TEXT('.'), DotIdx))
	{
		ShortAssetName = ShortAssetName.Left(DotIdx);
	}

	if (!ShortAssetName.IsEmpty())
	{
		if (const TObjectPtr<UAnimSequence>* LibraryHit = Library.Find(FName(*ShortAssetName)))
		{
			if (UAnimSequence* FoundInLib = LibraryHit->Get())
			{
				TraversalClipCache.Add(PathKey, FoundInLib);
				return FoundInLib;
			}
		}
	}

	if (AttemptedTraversalClipPaths.Contains(PathKey))
	{
		return nullptr;
	}
	AttemptedTraversalClipPaths.Add(PathKey);

	FString PackagePath = AssetPath;
	FString ObjectPath = AssetPath;
	int32 PkgDotIdx = INDEX_NONE;
	if (AssetPath.FindChar(TEXT('.'), PkgDotIdx))
	{
		PackagePath = AssetPath.Left(PkgDotIdx);
	}
	else if (!ShortAssetName.IsEmpty())
	{
		ObjectPath = AssetPath + TEXT(".") + ShortAssetName;
	}

	if (!FPackageName::DoesPackageExist(PackagePath))
	{
		return nullptr;
	}

	UAnimSequence* LoadedSeq = FindObject<UAnimSequence>(nullptr, *ObjectPath);
	if (!LoadedSeq)
	{
		LoadedSeq = LoadObject<UAnimSequence>(nullptr, *ObjectPath, nullptr, LOAD_Quiet | LOAD_NoWarn);
	}
	if (!IsValid(LoadedSeq))
	{
		return nullptr;
	}

	const USkeletalMesh* OwnerMeshPtr = nullptr;
	const USkeleton* OwnerSkelPtr = nullptr;
	if (const USkeletalMeshComponent* OuterSkelComp = Cast<USkeletalMeshComponent>(GetOuter()))
	{
		OwnerMeshPtr = OuterSkelComp->GetSkeletalMeshAsset();
		OwnerSkelPtr = OwnerMeshPtr ? OwnerMeshPtr->GetSkeleton() : nullptr;
	}
	if (!IsClipCompatibleWithOwner(LoadedSeq, OwnerMeshPtr, OwnerSkelPtr))
	{
		return nullptr;
	}

	TraversalClipCache.Add(PathKey, LoadedSeq);
	return LoadedSeq;
}

void USpaceAnimInstance::SetWork(const FString& ClipPath, const bool bLoop, const float BlendSec)
{
	bWorkWanted = true;
	WorkBlendSec = FMath::Max(BlendSec, .1f);
	if (ClipPath == WorkPath && WorkClip) { return; }
	UAnimSequence* Next = ResolveTraversalClip(ClipPath);
	if (!Next) { bWorkWanted = false; return; }
	WorkClip = Next;
	WorkPath = ClipPath;
	WorkSeconds = 0.;
	bWorkLoops = bLoop;
}

double USpaceAnimInstance::WorkProgress() const
{
	return WorkClip ? FMath::Clamp(WorkSeconds/FMath::Max(static_cast<double>(WorkClip->GetPlayLength()), .05), 0., 1.) : 0.;
}

void USpaceAnimInstance::SetDivisionCoverSnapshot(const FSpaceCoverAnimSnapshot& Snapshot)
{
	DivisionCoverSnapshot = Snapshot;
	bDivisionCoverSnapshotActive = (Snapshot.CoverState != ESpaceCoverState::Exposed);
	bBpDivisionCoverActive = bDivisionCoverSnapshotActive;
	BpDivisionCoverState = Snapshot.CoverState;
	BpDivisionCoverFacingShoulder = Snapshot.FacingShoulder;

	if (!bDivisionCoverSnapshotActive)
	{
		BpDivisionCoverPeekAlpha = 0.0f;
		BpDivisionCoverCrouchAlpha = 0.0f;
		BpDivisionCoverBlindFireAlpha = 0.0f;
		bBpDivisionBackFlushToWall = false;
		return;
	}

	BpDivisionCoverPeekAlpha = FMath::Clamp(Snapshot.PeekAlpha, 0.0f, 1.0f);
	BpDivisionCoverCrouchAlpha = FMath::Clamp(Snapshot.CrouchAlpha, 0.0f, 1.0f);
	BpDivisionCoverBlindFireAlpha = FMath::Clamp(Snapshot.BlindFireAlpha, 0.0f, 1.0f);
	bBpDivisionBackFlushToWall = Snapshot.bBackFlushToWall;
}

void USpaceAnimInstance::SetTraversalSnapshot(const FSpaceTraversalAnimSnapshot& Snapshot)
{
	TraversalSnapshot = Snapshot;
	bBpTraversalActive = Snapshot.bActive;
	BpTraversalAction = Snapshot.Action;
	BpTraversalClipPath = Snapshot.ActiveClipPath;
	BpTraversalNormalizedTime = FMath::Clamp(Snapshot.NormalizedProgress, 0.0f, 1.0f);
	BpTraversalWarpAlpha = FMath::Clamp(Snapshot.WarpAlpha, 0.0f, 1.0f);
	BpTraversalHandPlantWorldCm = Snapshot.HandPlantWorldTargetCm;
	BpTraversalLeftHandPlantWorldCm = Snapshot.LeftHandPlantWorldCm;
	BpTraversalRightHandPlantWorldCm = Snapshot.RightHandPlantWorldCm;
	BpTraversalHandPlantIKAlpha = FMath::Clamp(Snapshot.HandPlantIKAlpha, 0.0f, 1.0f);

	if (!Snapshot.bActive || Snapshot.ActiveClipPath.IsEmpty())
	{
		ActiveTraversalClip = nullptr;
		CachedTraversalClipPath.Reset();
		return;
	}

	if (CachedTraversalClipPath != Snapshot.ActiveClipPath || !IsValid(ActiveTraversalClip))
	{
		CachedTraversalClipPath = Snapshot.ActiveClipPath;
		ActiveTraversalClip = ResolveTraversalClip(Snapshot.ActiveClipPath);
	}
}

void USpaceAnimInstance::SetShipErgonomicPose(const FSpaceShipErgonomicPoseTarget& PoseTarget)
{
	ShipErgonomicPose = PoseTarget;
	bShipErgonomicPoseActive = (PoseTarget.Mode != ESpaceShipStationAnimMode::None);
	bBpShipErgonomicActive = bShipErgonomicPoseActive;
	BpShipStationMode = PoseTarget.Mode;

	if (!bShipErgonomicPoseActive)
	{
		BpShipRightHandTargetCm = FVector::ZeroVector;
		BpShipRightHandRot = FRotator::ZeroRotator;
		BpShipRightHandWeight = 0.0f;
		BpShipLeftHandTargetCm = FVector::ZeroVector;
		BpShipLeftHandRot = FRotator::ZeroRotator;
		BpShipLeftHandWeight = 0.0f;
		BpShipLeftFootTargetCm = FVector::ZeroVector;
		BpShipLeftFootRot = FRotator::ZeroRotator;
		BpShipLeftFootWeight = 0.0f;
		BpShipRightFootTargetCm = FVector::ZeroVector;
		BpShipRightFootRot = FRotator::ZeroRotator;
		BpShipRightFootWeight = 0.0f;
		BpShipHeadLookTargetCm = FVector::ZeroVector;
		BpShipSpineBreathPitchDeg = 0.0f;
		BpShipSpineCounterLeanRollDeg = 0.0f;
		BpShipLeftHandGripPreset = ESpaceErgonomicFingerGripPreset::Neutral;
		BpShipRightHandGripPreset = ESpaceErgonomicFingerGripPreset::Neutral;
		return;
	}

	BpShipRightHandTargetCm = PoseTarget.RightHandTarget.LocationCm;
	BpShipRightHandRot = PoseTarget.RightHandTarget.Rotation;
	BpShipRightHandWeight = FMath::Clamp(PoseTarget.RightHandTarget.Weight, 0.0f, 1.0f);
	BpShipLeftHandTargetCm = PoseTarget.LeftHandTarget.LocationCm;
	BpShipLeftHandRot = PoseTarget.LeftHandTarget.Rotation;
	BpShipLeftHandWeight = FMath::Clamp(PoseTarget.LeftHandTarget.Weight, 0.0f, 1.0f);
	BpShipLeftFootTargetCm = PoseTarget.LeftFootTarget.LocationCm;
	BpShipLeftFootRot = PoseTarget.LeftFootTarget.Rotation;
	BpShipLeftFootWeight = FMath::Clamp(PoseTarget.LeftFootTarget.Weight, 0.0f, 1.0f);
	BpShipRightFootTargetCm = PoseTarget.RightFootTarget.LocationCm;
	BpShipRightFootRot = PoseTarget.RightFootTarget.Rotation;
	BpShipRightFootWeight = FMath::Clamp(PoseTarget.RightFootTarget.Weight, 0.0f, 1.0f);
	BpShipHeadLookTargetCm = PoseTarget.HeadLookTarget;
	BpShipSpineBreathPitchDeg = PoseTarget.SpineBreathPitchDeg;
	BpShipSpineCounterLeanRollDeg = PoseTarget.SpineCounterLeanRollDeg;
	BpShipLeftHandGripPreset = PoseTarget.LeftHandGripPreset;
	BpShipRightHandGripPreset = PoseTarget.RightHandGripPreset;
}

void USpaceAnimInstance::UpdatePlanetUpFootLockTraces(const float InDeltaSeconds, const FVector& SafePlanetUp)
{
	const float DeltaSeconds = FMath::Clamp(InDeltaSeconds, 0.0f, 0.05f);
	const bool bRunFootTraces = bBpEnableFootLock && !bInAir && !Bridge.bInSmartObjectSlot;
	if (!bRunFootTraces)
	{
		BpLeftFootOffsetCm = FMath::FInterpTo(BpLeftFootOffsetCm, 0.f, DeltaSeconds, 12.f);
		BpRightFootOffsetCm = FMath::FInterpTo(BpRightFootOffsetCm, 0.f, DeltaSeconds, 12.f);
		LeftFootGroundNormalWorld = FMath::VInterpTo(LeftFootGroundNormalWorld, SafePlanetUp, DeltaSeconds, 12.f).GetSafeNormal(UE_SMALL_NUMBER, SafePlanetUp);
		RightFootGroundNormalWorld = FMath::VInterpTo(RightFootGroundNormalWorld, SafePlanetUp, DeltaSeconds, 12.f).GetSafeNormal(UE_SMALL_NUMBER, SafePlanetUp);
		return;
	}

	const USkeletalMeshComponent* SkelComp = Cast<USkeletalMeshComponent>(GetOuter());
	UWorld* TraceWorld = SkelComp ? SkelComp->GetWorld() : nullptr;
	if (!TraceWorld || !SkelComp)
	{
		BpLeftFootOffsetCm = 0.f;
		BpRightFootOffsetCm = 0.f;
		LeftFootGroundNormalWorld = SafePlanetUp;
		RightFootGroundNormalWorld = SafePlanetUp;
		return;
	}

	const AActor* OwnerActor = SkelComp->GetOwner();
	const FVector CompOriginWorld = SkelComp->GetComponentLocation();
	FCollisionQueryParams QueryParams(FName(TEXT("SpaceMetaHumanFootLock")), false, OwnerActor);
	// (Nobody stands on their neighbour.)
	static const bool bPeopleAreGround = FParse::Param(FCommandLine::Get(), TEXT("PriorFootPeople"));
	FCollisionResponseParams Ground;
	if (!bPeopleAreGround) { Ground.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore); }
	const FCollisionShape FootSoleSphere = FCollisionShape::MakeSphere(FootSoleSweepRadiusCm);
	const auto TraceOneFoot = [&](const FName FootSocket, float& InOutOffsetCm, FVector& InOutGroundNormalWorld)
	{
		if (!SkelComp->DoesSocketExist(FootSocket))
		{
			InOutOffsetCm = FMath::FInterpTo(InOutOffsetCm, 0.f, DeltaSeconds, 12.f);
			InOutGroundNormalWorld = FMath::VInterpTo(InOutGroundNormalWorld, SafePlanetUp, DeltaSeconds, 12.f).GetSafeNormal(UE_SMALL_NUMBER, SafePlanetUp);
			return;
		}
		const FVector FootWorldCm = SkelComp->GetSocketLocation(FootSocket);
		// Project foot XY onto the character's component root plane (Z=0 in Body Component Space) so flat ground
		// yields exact 0.0 cm offset instead of pulling ankles down into the floor by anatomical ankle height!
		const FVector FootOnRootPlaneCm = FootWorldCm - SafePlanetUp * FVector::DotProduct(FootWorldCm - CompOriginWorld, SafePlanetUp);
		const FVector StartCm = FootOnRootPlaneCm + SafePlanetUp * FootTraceUpCm;
		const FVector EndCm = FootOnRootPlaneCm - SafePlanetUp * FootTraceDownCm;
		FHitResult Hit;
		float TargetOffsetCm = 0.f;
		FVector TargetNormalWorld = SafePlanetUp;
		// Use a 7.5 cm radius (~15 cm foot sole diameter) sphere sweep so open-grid steel catwalks, rebar grates,
		// and deck seams bridge cleanly instead of letting a 0-radius ray fall through gaps into a -22 cm pelvis drop.
		if (TraceWorld->SweepSingleByChannel(Hit, StartCm, EndCm, FQuat::Identity, ECC_Visibility, FootSoleSphere, QueryParams, Ground)
			&& !Hit.bStartPenetrating)
		{
			const FVector HitNorm = Hit.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER, SafePlanetUp);
			if (FVector::DotProduct(HitNorm, SafePlanetUp) >= MinFootWalkableNormalDot)
			{
				const double SignedDeltaCm = FVector::DotProduct(Hit.ImpactPoint - CompOriginWorld, SafePlanetUp);
				if (SignedDeltaCm < -static_cast<double>(FootLedgeDropGuardCm))
				{
					// Foot hanging off a ledge or over a large opening (> 16 cm below capsule ground plane):
					// smoothly fade foot offset back toward 0.0 cm rather than slamming the pelvis into a crouch.
					const double DropFadeAlpha = FMath::Clamp(
						(-SignedDeltaCm - static_cast<double>(FootLedgeDropGuardCm)) / 8.0,
						0.0,
						1.0);
					TargetOffsetCm = static_cast<float>(FMath::Lerp(
						-static_cast<double>(FootLedgeDropGuardCm),
						0.0,
						DropFadeAlpha));
				}
				else
				{
					TargetOffsetCm = FMath::Clamp(static_cast<float>(SignedDeltaCm), -MaxFootOffsetCm, MaxFootOffsetCm);
					if (SpaceBodyTape::On() && TargetOffsetCm > 12.f && InOutOffsetCm < 6.f)
					{
						const UStaticMeshComponent* Thing = Cast<UStaticMeshComponent>(Hit.GetComponent());
						const FVector Big = Thing && Thing->GetStaticMesh() ? Thing->GetStaticMesh()->GetBounds().BoxExtent*2.*Thing->GetComponentScale() : FVector::ZeroVector;
						UE_LOG(LogTemp, Display, TEXT("[step] %u f%llu %s up %.0f cm on %s of %s, %s size %.0f %.0f %.0f"), OwnerActor ? OwnerActor->GetUniqueID() : 0u, GFrameCounter, *FootSocket.ToString(), SignedDeltaCm, *GetNameSafe(Hit.GetComponent()), *GetNameSafe(Hit.GetActor()), *GetNameSafe(Thing ? Thing->GetStaticMesh() : nullptr), Big.X, Big.Y, Big.Z);
					}
				}
				TargetNormalWorld = HitNorm;
			}
		}
		InOutOffsetCm = FMath::FInterpTo(InOutOffsetCm, TargetOffsetCm, DeltaSeconds, 14.f);
		InOutGroundNormalWorld = FMath::VInterpTo(InOutGroundNormalWorld, TargetNormalWorld, DeltaSeconds, 12.f).GetSafeNormal(UE_SMALL_NUMBER, SafePlanetUp);
	};

	static const FName LeftFootBone(TEXT("foot_l"));
	static const FName RightFootBone(TEXT("foot_r"));
	TraceOneFoot(LeftFootBone, BpLeftFootOffsetCm, LeftFootGroundNormalWorld);
	TraceOneFoot(RightFootBone, BpRightFootOffsetCm, RightFootGroundNormalWorld);
}

void USpaceAnimInstance::ShowMagazine(const float DeltaSeconds)
{
	USkeletalMeshComponent* Body = GetSkelMeshComponent();
	const bool bChanging = bPlayingReload && Body && !bIsDead;
	if (!bChanging && !MagazineGun.IsValid()) { return; }
	if (!bChanging)
	{
		if (UStaticMeshComponent* Gun = MagazineGun.Get(); Gun && Gun->GetStaticMesh() == MagazineOpen && MagazineWhole) { Gun->SetStaticMesh(MagazineWhole); }
		MagazineGun.Reset();
		if (Magazine) { Magazine->SetVisibility(false); }
		return;
	}
	if (!MagazineGun.IsValid())
	{
		FSpaceHeldPropMountSpec Spec;
		for (const TCHAR* Prop : {TEXT("weapon_rifle"), TEXT("weapon_pistol")})
		{
			if (!SpaceMetaHuman::FindHeldPropMountSpec(FName(Prop), Spec) || !Spec.MeshPath) { continue; }
			const FName Whole(*FPackageName::ObjectPathToObjectName(FString(Spec.MeshPath)));
			for (USceneComponent* Child : Body->GetAttachChildren())
			{
				UStaticMeshComponent* Gun = Cast<UStaticMeshComponent>(Child);
				const FName Socket = Gun ? Gun->GetAttachSocketName() : NAME_None;
				if (!IsWeaponMesh(Gun, Whole) || !Gun->GetVisibleFlag() || (Socket != FName(TEXT("HandGrip_R")) && Socket != FName(TEXT("hand_r")))) { continue; }
				const FString Path = FPackageName::ObjectPathToPackageName(FString(Spec.MeshPath));
				const auto Load = [&](const TCHAR* Part)
				{
					return LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("%s%s.%s%s"), *Path, Part, *Whole.ToString(), Part));
				};
				MagazineOpen = Load(TEXT("_open"));
				MagazineMesh = Load(TEXT("_mag"));
				MagazineWhole = Gun->GetStaticMesh();
				bMagazinePistol = FCString::Strcmp(Prop, TEXT("weapon_pistol")) == 0;
				bMagazineDropped = false;
				if (MagazineOpen && MagazineMesh) { MagazineGun = Gun; }
				break;
			}
			if (MagazineGun.IsValid()) { break; }
		}
		if (!MagazineGun.IsValid()) { return; }
	}
	UStaticMeshComponent* Gun = MagazineGun.Get();
	const double At = ReloadNormalizedTime;
	const bool bEmpty = SpaceReload::WellEmpty(bMagazinePistol, At);
	if (Gun->GetStaticMesh() != (bEmpty ? MagazineOpen : MagazineWhole)) { Gun->SetStaticMesh(bEmpty ? MagazineOpen : MagazineWhole); }
	if (!Magazine)
	{
		Magazine = NewObject<UStaticMeshComponent>(Body->GetOwner(), NAME_None, RF_Transient);
		Magazine->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Magazine->SetCanEverAffectNavigation(false);
		// (Without glass it was imported for Nanite, and its paint was not: it was drawn in the plain grey of a missing material.)
		Magazine->SetForceDisableNanite(true);
		Magazine->SetupAttachment(Body, FName(TEXT("hand_l")));
		Magazine->RegisterComponent();
	}
	if (Magazine->GetStaticMesh() != MagazineMesh) { Magazine->SetStaticMesh(MagazineMesh); }
	const bool bHeld = SpaceReload::InHand(bMagazinePistol, At);
	if (bHeld)
	{
		if (Magazine->IsUsingAbsoluteLocation())
		{
			Magazine->SetUsingAbsoluteLocation(false);
			Magazine->SetUsingAbsoluteRotation(false);
		}
		Magazine->SetRelativeTransform(SpaceReload::MagazineInHand(bMagazinePistol));
	}
	else if (bMagazinePistol && bEmpty)
	{
		// The empty one falls out under its own weight and stops at the feet.
		const FVector Up = Body->GetUpVector();
		if (!bMagazineDropped)
		{
			bMagazineDropped = true;
			Magazine->SetUsingAbsoluteLocation(true);
			Magazine->SetUsingAbsoluteRotation(true);
			Magazine->SetWorldTransform(Gun->GetComponentTransform());
			MagazineSpeed = GetOwningActor()->GetVelocity() + Gun->GetComponentTransform().TransformVectorNoScale(SpaceReload::Drop(true))*60.;
		}
		else if (FVector::DotProduct(Magazine->GetComponentLocation()-Body->GetComponentLocation(), Up) > 5.)
		{
			MagazineSpeed -= Up*(980.*DeltaSeconds);
			Magazine->AddWorldOffset(MagazineSpeed*DeltaSeconds);
			Magazine->AddLocalRotation(FRotator(-140.*DeltaSeconds, 60.*DeltaSeconds, 0.));
		}
	}
	Magazine->SetVisibility(bHeld || (bMagazinePistol && bEmpty && At < SpaceReload::Beats(true).Swap-.02));
}

void USpaceAnimInstance::NativePostEvaluateAnimation()
{
	Super::NativePostEvaluateAnimation();
	// The load goes where this very pose has the hands, not where the last one had them.
	USceneComponent* Part = Daily.IsValid() && Daily->Carry.bHas ? Daily->LoadPart.Get() : nullptr;
	if (!Part) { return; }
	const FSpaceAnimProxy& Proxy = GetProxyOnGameThread<FSpaceAnimProxy>();
	if (!Proxy.CarryKept.bLoad || Part->GetAttachParent() != GetSkelMeshComponent()) { return; }
	Part->SetRelativeLocationAndRotation(Proxy.CarryKept.Load.GetLocation(), Proxy.CarryKept.Load.GetRotation());
	Daily->SackBent = static_cast<float>(Proxy.CarryKept.Bent);
	Daily->LoadFrame = GFrameCounter;
}

namespace
{
	/** Nobody walks with folded arms, or hands in the pockets, who has something in them, backs away or is at work. */
	bool HandsWanted(const ASpaceNpc* Who, const bool bAct, const bool bHeld, const bool bBagsMay)
	{
		const FSpaceDailyLife* Life = Who ? Who->DailyLife() : nullptr;
		return bAct || bHeld || (Life && ((Life->Laden() && !(bBagsMay && Life->Act() == SpaceDaily::EAct::BagsTwo)) || Life->Shy > 0. || Life->AtWork()));
	}
	/** The walk of somebody who is in a call; INDEX_NONE for the others. (Only with -PriorCallWalk: the hand is at the ear for two seconds now and then, and the arm finds its way there by itself.) */
	int32 CallWalk(const ASpaceNpc* Who)
	{
		const FSpaceDailyLife* Life = Who && SpaceWalks::On() ? Who->DailyLife() : nullptr;
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorCallWalk"));
		return !bPrior || !Life || Life->Act() != SpaceDaily::EAct::CallEar ? INDEX_NONE : Life->Shown().Shown.Mirrored ? SpaceWalks::CallLeft : SpaceWalks::CallRight;
	}
}

void USpaceAnimInstance::NativeUpdateAnimation(const float ToldSeconds)
{
	const FSpaceFightCost::FScope Cost(FSpaceFightCost::Anim);
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceMotion);
	const double AtSeconds = GetWorld() ? GetWorld()->GetTimeSeconds() : 0., SinceChosen = AtSeconds-ChoseAt;
	const float DeltaSeconds = ByTheClock(ToldSeconds, SinceChosen, bIsPlayerControlled);
	ChoseAt = AtSeconds;
	if (static int32 Lines = 0; SpaceBodyTape::On() && Lines < 400 && FMath::Abs(DeltaSeconds-ToldSeconds) > .004f && GetSkelMeshComponent())
	{
		++Lines;
		const USkeletalMeshComponent& Drawn = *GetSkelMeshComponent();
		UE_LOG(LogTemp, Display, TEXT("[clock] frame %llu person %u told %.3f went %.3f, tick every %.3f, by rate %d (%d, skips %d, adds %.3f)"), static_cast<uint64>(GFrameCounter), GetOwningActor() ? GetOwningActor()->GetUniqueID() : 0u, ToldSeconds, SinceChosen,
			Drawn.GetComponentTickInterval(), Drawn.bEnableUpdateRateOptimizations, Drawn.AnimUpdateRateParams ? Drawn.AnimUpdateRateParams->UpdateRate : 0, Drawn.AnimUpdateRateParams && Drawn.AnimUpdateRateParams->ShouldSkipUpdate(), Drawn.AnimUpdateRateParams ? Drawn.AnimUpdateRateParams->GetTimeAdjustment() : 0.f);
	}
	Super::NativeUpdateAnimation(DeltaSeconds);
	ShowMagazine(DeltaSeconds);
	static const bool bPriorOnTheSpot = FParse::Param(FCommandLine::Get(), TEXT("PriorOnTheSpot"));
	if (const ASpaceNpc* Resident = bPriorOnTheSpot ? nullptr : Cast<ASpaceNpc>(GetOwningActor()); Resident && GetSkelMeshComponent() && DeltaSeconds > 0.f)
	{
		// Legs do not walk on against a wall or somebody's back: who gets nowhere stands until the way is free.
		const AActor* Deck = FSpaceDailyLife::DeckOf(*Resident);
		const FVector World = GetSkelMeshComponent()->GetComponentLocation(), At = Deck ? Deck->GetActorTransform().InverseTransformPosition(World) : World;
		const double Told = GroundVelocity.Size()*100., Went = FVector::Dist(At, StoodCm)/DeltaSeconds;
		const bool bHeld = Told > 30. && Went < .25*Told;
		HeldUp = FMath::FInterpConstantTo(HeldUp, bHeld ? 1.f : 0.f, FMath::Min(DeltaSeconds, .2f), bHeld ? 2.6f : 6.f);
		GroundVelocity *= 1.-FMath::SmoothStep(.3, 1., static_cast<double>(HeldUp));
		StoodCm = At;
	}

	// --- Phase B Seam A & VS2 Combat State Synchronization (computed first so frame-0 mocap clips stay lockstep) ---
	const FVector SafePlanetUp = Bridge.PlanetUpWorld.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	bBpMetaHumanActive = Bridge.bMetaHumanPipelineActive;
	BpPlanetUpWorld = SafePlanetUp;

	// Verified Lyra Directional Death playback (non-looping, holds final fallen pose on the ground).
	if (!bIsDead)
	{
		bWasDeadLastFrame = false;
		ActiveDeathClip = nullptr;
		BpDeathClipName = NAME_None;
	}
	else
	{
		if (!bWasDeadLastFrame || ActiveDeathClip == nullptr)
		{
			bWasDeadLastFrame = true;
			const double AbsX = FMath::Abs(DeathDirLocal.X);
			const double AbsY = FMath::Abs(DeathDirLocal.Y);
			const int32 QuadrantIdx = (AbsX >= AbsY)
				? ((DeathDirLocal.X >= 0.0) ? 0 : 1)   // 0=Front, 1=Back
				: ((DeathDirLocal.Y >= 0.0) ? 3 : 2);  // 3=Right, 2=Left
			const uint32 AbsSeed = static_cast<uint32>(DeathSeed >= 0 ? DeathSeed : -DeathSeed);
			if (!DirectionalDeathClips[QuadrantIdx].IsEmpty())
			{
				ActiveDeathClip = DirectionalDeathClips[QuadrantIdx][static_cast<int32>(AbsSeed % static_cast<uint32>(DirectionalDeathClips[QuadrantIdx].Num()))];
			}
			else if (!DeathClips.IsEmpty())
			{
				ActiveDeathClip = DeathClips[static_cast<int32>(AbsSeed % static_cast<uint32>(DeathClips.Num()))];
			}
			BpDeathClipName = ActiveDeathClip ? ActiveDeathClip->GetFName() : NAME_None;
		}
		if (ActiveDeathClip != nullptr)
		{
			const float DeathLen = FMath::Max(ActiveDeathClip->GetPlayLength(), 0.05f);
			DeathClipLength = DeathLen;
			const float ClampedDeathTime = FMath::Clamp(DeathElapsedSec, 0.0f, FMath::Max(DeathLen - 0.01f, 0.0f));
			BaseSamples.Reset();
			BaseSamples.Add({ActiveDeathClip, ClampedDeathTime, 1.0f});
			AdditiveSamples.Reset();
			UpperBodySample = FSample();
			IdleBreakSample = FSample();
			UpperBodyWeaponIKSuppressAlpha = 1.0f;
			ActiveMotionMatchingDatabase = nullptr;
			bBpMotionMatchingActive = false;
			bBpEnableFootLock = false;
			bDivisionCoverSnapshotActive = false;
			bBpDivisionCoverActive = false;
			bShipErgonomicPoseActive = false;
			bBpShipErgonomicActive = false;
			LeftHandIKAlpha = 0.0f;
			BpHandIKAlpha = 0.0f;
			BpWeaponForegripIKAlpha = 0.0f;
			BpLeftHandIKWeight = 0.0f;
			BpRightHandIKWeight = 0.0f;
			BpGroundSpeedCmPerSec = 0.0f;
			BpUpperBodyOverlayClipName = NAME_None;
			BpUpperBodyOverlayWeight = 0.0f;
			return;
		}
	}

	// Division Tactical Cover bridge sync (strictly no-op when inactive / CoverState == Exposed so
	// existing combat_showcase & anim_gym behavior remains 100% untouched).
	if (bDivisionCoverSnapshotActive)
	{
		if (!DivisionCoverSnapshot.WallNormalWorld.IsNearlyZero(1.0e-4))
		{
			Bridge.CoverNormalWorld = DivisionCoverSnapshot.WallNormalWorld;
		}
		Bridge.CoverPeekWorldCm = DivisionCoverSnapshot.PeekTargetWorldCm;
		Bridge.CoverPeekMode = DivisionCoverSnapshot.LegacyBridgePeekMode;

		const ESpaceCoverState DivState = DivisionCoverSnapshot.CoverState;
		const bool bDivSettledInCover = (DivState == ESpaceCoverState::CoverIdle
			|| DivState == ESpaceCoverState::CoverMoveAlongEdge
			|| DivState == ESpaceCoverState::CoverPeekOverTop
			|| DivState == ESpaceCoverState::CoverPeekLeftCorner
			|| DivState == ESpaceCoverState::CoverPeekRightCorner
			|| DivState == ESpaceCoverState::CoverBlindFire
			|| DivState == ESpaceCoverState::CoverReloading);
		if (bDivSettledInCover)
		{
			if (DivisionCoverSnapshot.CoverHeight == ESpaceCoverHeight::Low)
			{
				Bridge.LayerSpec.Overlay = ESpaceLocomotionOverlay::CombatCoverLow;
			}
			else if (DivisionCoverSnapshot.CoverHeight == ESpaceCoverHeight::High)
			{
				Bridge.LayerSpec.Overlay = ESpaceLocomotionOverlay::CombatCoverHigh;
			}
		}
	}

	CachedCombatEval = ComputeCombatOverlayWeights(Bridge);
	BpCoverNormalTangentWorld = ProjectCoverNormalToTangentPlane(Bridge.CoverNormalWorld, SafePlanetUp);
	BpCoverPeekWorldCm = Bridge.CoverPeekWorldCm;
	BpCoverPeekMode = static_cast<int32>(Bridge.CoverPeekMode);
	bBpWeaponPistol = Bridge.bWeaponPistol;
	BpAimOffsetYawDeg = CachedCombatEval.ClampedAimYawDeg;
	BpAimOffsetPitchDeg = CachedCombatEval.ClampedAimPitchDeg;
	BpWeaponForegripIKAlpha = CachedCombatEval.LeftHandIKWeight;
	BpSpine02BlendWeight = CachedCombatEval.Spine02BlendWeight;
	BpClavicleBlendWeight = CachedCombatEval.ClavicleBlendWeight;
	BpRightHandIKWeight = CachedCombatEval.RightHandIKWeight;
	BpLeftHandIKWeight = CachedCombatEval.LeftHandIKWeight;
	BpCoverCapsuleHalfHeightCm = CachedCombatEval.CapsuleHalfHeightCm;

	// Monotonic RecoilPulseId trigger -> peak 2.4 cm / 3.2 deg kick on trigger frame, smooth 0.16 s decay.
	float EffectiveRecoilDt = DeltaSeconds;
	if (Bridge.RecoilPulseId != LastProcessedRecoilPulseId)
	{
		LastProcessedRecoilPulseId = Bridge.RecoilPulseId;
		RecoilRecoveryTimerSec = RifleRecoilRecoverySec;
		EffectiveRecoilDt = 0.0f;
		Fire();
	}
	StepRecoilRecovery(RecoilRecoveryTimerSec, EffectiveRecoilDt, BpRecoilKickbackCm, BpRecoilPitchDeg, RifleRecoilRecoverySec);
	BpRecoilPulseCount = static_cast<int32>(LastProcessedRecoilPulseId & 0x7FFFFFFFu);

	// Monotonic MeleeActionId trigger -> CQC strike pulse tracking & montage slot sync.
	float EffectiveMeleeDt = DeltaSeconds;
	if (Bridge.MeleeActionId != LastProcessedMeleeActionId)
	{
		LastProcessedMeleeActionId = Bridge.MeleeActionId;
		MeleeStrikeTimerSec = 0.48f;
		EffectiveMeleeDt = 0.0f;
	}
	StepMeleeStrikePulse(MeleeStrikeTimerSec, EffectiveMeleeDt, BpMeleeStrikeAlpha, 0.48f);
	BpMeleeActionCount = static_cast<int32>(LastProcessedMeleeActionId & 0x7FFFFFFFu);
	const bool bWantPeek = (CachedCombatEval.bIsLowCover || CachedCombatEval.bIsHighCover)
		&& (Bridge.CoverPeekMode != 0)
		&& !(CachedCombatEval.bIsHighCover && Bridge.CoverPeekMode == 1);

	if (!Bridge.ActiveCombatMontageSlot.IsNone())
	{
		BpActiveCombatMontageSlot = Bridge.ActiveCombatMontageSlot;
	}
	else if (BpMeleeStrikeAlpha > 0.0f)
	{
		BpActiveCombatMontageSlot = FName(TEXT("UpperBody.MeleeStrike"));
	}
	else if (BpRecoilKickbackCm > 0.01f)
	{
		BpActiveCombatMontageSlot = FName(TEXT("UpperBody.AdditiveRecoil"));
	}
	else if (bWantPeek)
	{
		BpActiveCombatMontageSlot = FName(TEXT("FullBody.CoverPeek"));
	}
	else
	{
		BpActiveCombatMontageSlot = NAME_None;
	}

	SmoothedCoverPeekAlpha = FMath::FInterpTo(SmoothedCoverPeekAlpha, bWantPeek ? 1.0f : 0.0f, DeltaSeconds, 12.0f);
	SmoothedCoverPeekOffsetLocalCm = FMath::VInterpTo(SmoothedCoverPeekOffsetLocalCm, CachedCombatEval.CoverPeekOffsetLocalM * 100.0, DeltaSeconds, 12.0f);
	SmoothedCoverPelvisDropCm = FMath::FInterpTo(SmoothedCoverPelvisDropCm, CachedCombatEval.CoverPelvisDropCm, DeltaSeconds, 10.0f);
	if (bDivisionCoverSnapshotActive)
	{
		const float DivPeekTarget = FMath::Clamp(
			FMath::Max(DivisionCoverSnapshot.PeekAlpha, DivisionCoverSnapshot.BlindFireAlpha),
			0.0f,
			1.0f);
		const float DivCrouchTarget = FMath::Clamp(DivisionCoverSnapshot.CrouchAlpha, 0.0f, 1.0f);
		const float DivDropTargetCm = FMath::Max(
			DivisionCoverSnapshot.PelvisDropCm,
			CachedCombatEval.CoverPelvisDropCm * DivCrouchTarget);
		SmoothedCoverPeekAlpha = FMath::FInterpTo(SmoothedCoverPeekAlpha, DivPeekTarget, DeltaSeconds, 14.0f);
		SmoothedCoverPelvisDropCm = FMath::FInterpTo(SmoothedCoverPelvisDropCm, DivDropTargetCm, DeltaSeconds, 12.0f);
		BpCoverCapsuleHalfHeightCm = DivisionCoverSnapshot.CapsuleHalfHeightCm;
	}
	BpCoverPeekBlendAlpha = SmoothedCoverPeekAlpha;
	BpCoverPeekOffsetLocalCm = SmoothedCoverPeekOffsetLocalCm;

	// Resolve effective stance from Bridge combat overlay when MetaHuman pipeline is active.
	ESpaceStance EffectiveStance = Stance;
	if (Bridge.bMetaHumanPipelineActive)
	{
		const ESpaceLocomotionOverlay ActiveOverlay = Bridge.LayerSpec.Overlay;
		if (ActiveOverlay == ESpaceLocomotionOverlay::ArmedPatrolRifleLow
			|| ActiveOverlay == ESpaceLocomotionOverlay::ArmedAimRifle
			|| ((ActiveOverlay == ESpaceLocomotionOverlay::CombatCoverLow
				|| ActiveOverlay == ESpaceLocomotionOverlay::CombatCoverHigh)
				&& (Stance != ESpaceStance::Unarmed || Bridge.bWeaponPistol)))
		{
			EffectiveStance = (Bridge.bWeaponPistol || Stance == ESpaceStance::Pistol)
				? ESpaceStance::Pistol
				: ESpaceStance::Rifle;
		}
		else if (ActiveOverlay == ESpaceLocomotionOverlay::HandToHandGuard)
		{
			EffectiveStance = ESpaceStance::Unarmed;
		}
	}
	EffectiveStanceCached = EffectiveStance;

	FSpaceAnimProxy* PilotProxy = nullptr;
	FVector2D StrideVelocity = GroundVelocity;
	if (bIsPlayerControlled && SpacePlayerStride::Enabled())
	{
		FSpaceAnimProxy& Proxy = GetProxyOnGameThread<FSpaceAnimProxy>();
		if (Proxy.ReadPilotTravel(*this,DeltaSeconds,SafePlanetUp)) { PilotProxy = &Proxy; }
		StrideVelocity=GroundVelocity;
	}
	else if (!bIsPlayerControlled && Bridge.bMetaHumanPipelineActive && SpaceResidentStride::Enabled())
	{
		FSpaceAnimProxy& Proxy = GetProxyOnGameThread<FSpaceAnimProxy>();
		// (Not somebody who hauls or throws by a filmed clip. With the weapon away they counted as anybody walking down the street, as soon as one was near
		// enough to see it: hauling looked as it was filmed from afar only, and close by they stooped to the wrists by the formula and never reached them.)
		static const bool bPriorNear = FParse::Param(FCommandLine::Get(), TEXT("PriorNearHaul"));
		const bool bByClip = !bPriorNear && Fight.bOn && (Fight.Haul > 0 || FightThrows()) && GFrameCounter <= Fight.LiveFrame+2;
		if (!bByClip && Proxy.ReadResidentTravel(*this,DeltaSeconds,StrideVelocity)) { PilotProxy=&Proxy; }
	}
	const FStanceClips& Set = Clips[static_cast<int32>(EffectiveStance)];
	const float Speed = static_cast<float>(StrideVelocity.Size());

	if (Speed > 0.3f)
	{
		Direction = FMath::Atan2(static_cast<float>(StrideVelocity.Y), static_cast<float>(StrideVelocity.X));
	}
	const bool bJustMet = bNewBody && DeltaSeconds > 0.f && !bIsPlayerControlled && HandsOver();
	if (DeltaSeconds > 0.f) { bNewBody = false; }
	if (bJustMet)
	{
		MoveBlend = FMath::Clamp(Speed / WalkFull, 0.f, 1.f);
		AirBlend = bInAir ? 1.f : 0.f;
		const AActor* Who = GetOwningActor();
		FBodyBefore Was;
		if (Who && BodiesBefore.RemoveAndCopyValue(Who->GetUniqueID(), Was) && GFrameCounter <= Was.Frame+3)
		{
			StrideStep = Was.Stride; MoveBlend = Was.Move; LowBlend = Was.Low; AirBlend = Was.Air;
			OverlayClipTime = Was.Overlay; IdleTime = Was.Idle; OwnStandBlend = Was.StandBlend; OwnStandKind = Was.StandKind;
			// (And who waited goes on waiting, from the same moment of it. -PriorWaitKept: a new body began another wait, or none.)
			static const bool bPriorKept = FParse::Param(FCommandLine::Get(), TEXT("PriorWaitKept"));
			if (!bPriorKept && Was.Wait >= 0 && Was.StandBlend > 0.f && SpaceWaits::On() && SpaceWaits::Clip(Was.Wait))
			{
				OwnWait = Was.Wait; OwnWaitAt = Was.WaitAt; OwnWaitFor = Was.WaitFor; WaitUnder = Was.Under; OwnStand = SpaceWaits::Clip(OwnWait); bWaitDrawn = true; bWaitOver = false;
			}
		}
	}
	MoveBlend = FMath::FInterpTo(MoveBlend, FMath::Clamp(Speed / WalkFull, 0.f, 1.f), DeltaSeconds, 10.f);
	AirBlend = FMath::FInterpTo(AirBlend, bInAir ? 1.f : 0.f, DeltaSeconds, 9.f);
	float JogShare = FMath::Clamp((Speed - JogStart) / (JogFull - JogStart), 0.f, 1.f);

	const bool bWantsLowPose = Bridge.bMetaHumanPipelineActive
		&& Bridge.LayerSpec.Overlay == ESpaceLocomotionOverlay::CombatCoverLow;
	LowBlend = bJustMet && LowBlend <= 0.f ? float(bWantsLowPose) : FMath::FInterpConstantTo(LowBlend, bWantsLowPose ? 1.f : 0.f, DeltaSeconds, 3.6f);
	if (bInAir || (Bridge.bInSmartObjectSlot && !bWantsLowPose)) { LowBlend = 0.f; }
	const float LowShare = FMath::SmoothStep(0.f, 1.f, LowBlend);
	float SprintShare = Set.Sprint[0] ? FMath::SmoothStep(4.1f, 5.65f, Speed)
		* (1.f - FMath::SmoothStep(.52f, .785f, FMath::Abs(Direction))) : 0.f;

	static const bool bPriorGaitBlend = FParse::Param(FCommandLine::Get(), TEXT("PriorGaitBlend"));
	if (PilotProxy && !bPriorGaitBlend)
	{
		auto& Travel = PilotProxy->PilotTravel;
		Travel.Blend.Advance(Travel.Frame.Dt,Speed*100.,JogShare,SprintShare,
			!bInAir && LowShare < .01f && !Bridge.bInSmartObjectSlot);
		JogShare = static_cast<float>(Travel.Blend.Jog.Value);
		SprintShare = static_cast<float>(Travel.Blend.Sprint.Value);
	}

	FGaitLane WalkLane(Set.Walk, Direction, WalkClipSpeed * 100.);
	double ResidentShare=0.;
	const UAnimSequence* OwnWalk=nullptr;
	if (PilotProxy && !bIsPlayerControlled && (PilotProxy->ResidentWalk.LongStep || PilotProxy->ResidentWalk.Kind>=0 || CallWalk(Cast<ASpaceNpc>(GetOwningActor()))>=0))
	{
		const auto& Travel=PilotProxy->PilotTravel;
		auto& Walk=PilotProxy->ResidentWalk;
		// (Every slope that can be measured took it from them, and almost nothing outside is level. A gentle one is walked as one walks.)
		static const bool bPriorGentle=FParse::Param(FCommandLine::Get(),TEXT("PriorGentleSlope"));
		const double Gentle=Walk.Blend>.5 ? .115 : .085;
		const bool bGrade=bPriorGentle ? Travel.Footing.Surface.Valid || FMath::Abs(Travel.Grade.Blend)>.05
			: Travel.Footing.Surface.Stairs() || (Travel.Footing.Surface.Valid && FMath::Abs(Travel.Footing.Surface.MotionGrade())>Gentle) || FMath::Abs(Travel.Grade.Blend)>Gentle/.57735;
		// (Into the manner of a call and out of it by way of the ordinary walk: both begin and end on the way.)
		const int32 InCall=CallWalk(Cast<ASpaceNpc>(GetOwningActor()));
		Walk.HandsFree=HandsWanted(Cast<ASpaceNpc>(GetOwningActor()),PilotProxy->Daily.bOn,
			!Bridge.HeldPropId.IsNone() || PilotProxy->SmartParams.CombatEval.bCombatOrCarryActive) ? 0. : FMath::Min(9.,Walk.HandsFree+DeltaSeconds);
		const bool bFull=InCall<0 && Walk.HandsFree<4.; // (for a glance at the wrist nobody changes their walk twice)
		const int32 Want=InCall>=0 ? InCall : bFull && Walk.Own>=0 ? SpaceWalks::WithHandsFull(Walk.Own) : Walk.Own;
		if (Walk.Kind!=Want && Walk.Blend<=0.) { Walk.Kind=Want; }
		const int32 Mine=Walk.Kind;
		OwnWalk=Mine>=0 ? SpaceWalks::Clip(Mine) : Library.FindRef(ResidentWalkTake()).Get();
		// (An act that was captured on foot brings its own walk, by way of the ordinary one like any other.)
		const UAnimSequence* ActWants=Daily.IsValid() ? SpaceDailyCapture::Walk(*Daily) : nullptr;
		if (ActWalk!=ActWants && Walk.Blend<=0.) { ActWalk=ActWants; }
		if (ActWalk) { OwnWalk=ActWalk; }
		// (Nobody folds their arms round what they carry.)
		const bool bBusy=ActWalk || ActWants ? ActWalk!=ActWants : Mine!=Want || (Mine>=0 && SpaceWalks::Kind(Mine).bArms && HandsWanted(Cast<ASpaceNpc>(GetOwningActor()),PilotProxy->Daily.bOn && InCall<0,
			!Bridge.HeldPropId.IsNone() || PilotProxy->SmartParams.CombatEval.bCombatOrCarryActive));
		const double Mix=PilotProxy->ResidentWalk.Advance(DeltaSeconds,bGrade || bBusy);
		if (Mix>.0001)
		{
			ResidentShare=WalkLane.VaryForward(Set.Walk[0],OwnWalk,Mix*(Mine>=0 && !ActWalk ? SpaceWalks::Kind(Mine).Most : 1.),Direction);
			if (ActWalk ? Daily.IsValid() && SpaceDailyCapture::OnBody(*Daily) : Mine>=0 && SpaceWalks::Kind(Mine).bOnBody) { PilotProxy->SmartParams.ArmsOnBody=static_cast<float>(ResidentShare)*MoveBlend; }
		}
	}
	if (!PilotProxy && !bIsPlayerControlled && SpaceWalks::On() && Bridge.bMetaHumanPipelineActive && EffectiveStance == ESpaceStance::Unarmed && !bInAir && !Bridge.bInSmartObjectSlot)
	{
		// Too far off for measured footsteps, near enough to see how somebody walks.
		if (const ASpaceNpc* Walker = Cast<ASpaceNpc>(GetOwningActor()))
		{
			FSpaceAnimProxy& Proxy = GetProxyOnGameThread<FSpaceAnimProxy>();
			const int32 Mine = SpaceWalks::Of(Walker->GaitSeed());
			const SpaceWalks::FKind& Kind = SpaceWalks::Kind(FMath::Max(0, Mine));
			OwnWalk = Kind.bLong ? Library.FindRef(ResidentWalkTake()).Get() : SpaceWalks::Clip(Mine);
			const bool bBusy = Kind.bArms && HandsWanted(Walker, Proxy.Daily.bOn, !Bridge.HeldPropId.IsNone() || Proxy.SmartParams.CombatEval.bCombatOrCarryActive);
			if (OwnWalk && !bBusy)
			{
				ResidentShare = WalkLane.VaryForward(Set.Walk[0], OwnWalk, Kind.Most, Direction);
				if (Kind.bOnBody) { Proxy.SmartParams.ArmsOnBody = static_cast<float>(ResidentShare)*MoveBlend; }
			}
		}
	}
	const FGaitLane RunLane(Set.Jog, Direction, JogClipSpeed * 100.);
	const FGaitLane SprintLane(Set.Sprint, Direction, 635.);
	const FGaitLane LowLane(Set.CrouchWalk, Direction, 155.);
	const double UprightTravel = FMath::Lerp(WalkLane.Mix.Distance,
		FMath::Lerp(RunLane.Mix.Distance, SprintLane.Mix.Distance, SprintShare), JogShare);
	double StrideTravel = FMath::Lerp(UprightTravel, LowLane.Mix.Distance, LowShare);
	const UAnimSequence* GradeWalk = nullptr;
	const UAnimSequence* GradeRun = nullptr;
	if (PilotProxy && PilotProxy->SmartParams.Ground && LowShare<.001f && AirBlend<.03f)
	{
		const auto& Travel = PilotProxy->PilotTravel;
		if (Travel.Grade.On())
		{
			const bool bUp = Travel.Grade.Blend+Travel.Grade.Steps>0.;
			GradeWalk = Library.FindRef(PilotGradeTake(bUp,false)).Get();
			GradeRun = Library.FindRef(PilotGradeTake(bUp,true)).Get();
			if (GradeWalk && GradeRun)
			{
				StrideTravel = Travel.Grade.Stride(StrideTravel,Travel.Footing.Surface);
			}
		}
	}
	// (Their own legs, not those of the clip: SpaceWalks.h.)
	const double StepShare = !bIsPlayerControlled && Bridge.bMetaHumanPipelineActive ? SpaceWalks::StepShare(GetSkelMeshComponent()) : 1.;
	StrideTravel *= StepShare;
	// (And at their pace: SpaceBodyStep.h.)
	static const bool bPriorPaceStep = FParse::Param(FCommandLine::Get(), TEXT("PriorPaceStep"));
	const bool bPaceStep = !bPriorPaceStep && !bIsPlayerControlled && Bridge.bMetaHumanPipelineActive && EffectiveStance == ESpaceStance::Unarmed && !bInAir && !Bridge.bInSmartObjectSlot;
	if (bPaceStep)
	{
		const bool bLevel = !PilotProxy || (!PilotProxy->PilotTravel.Footing.Surface.Stairs() && FMath::Abs(PilotProxy->PilotTravel.Grade.Blend)+FMath::Abs(PilotProxy->PilotTravel.Grade.Steps) < .05);
		StepPace.Advance(Speed*100., .5*StrideTravel*FMath::Max(.60f, MoveBlend), SpaceWalks::LegShare(GetSkelMeshComponent()), MoveBlend, (1.f-JogShare)*(1.f-LowShare),
			bLevel, StepTakes < .01f && !Stepping.On(), bJustMet, DeltaSeconds);
		StrideTravel *= StepPace.Size;
	}
	else { StepPace = {}; }
	const UAnimSequence* TransitionClip = nullptr;
	float TransitionShare = 0.f;
	float LoadArms = 0.f; // how far the arms alone are those of somebody with their load
	if (!bInAir && (!Bridge.bInSmartObjectSlot || bWantsLowPose))
	{
		// A short shuffle blends the stride with idle, reducing travel
		// through the same factor. Use actual tangent speed on moving decks.
		const double StepDt = PilotProxy ? PilotProxy->PilotTravel.Frame.Dt : DeltaSeconds;
		const double TravelSpeed = PilotProxy ? PilotProxy->PilotTravel.Frame.Travel/StepDt : Speed*100.;
		double StrideGoes = StrideTravel * FMath::Max(.60f, MoveBlend);
		if (PilotProxy && SpaceStairs::On() && !bIsPlayerControlled)
		{
			const auto& Travel = PilotProxy->PilotTravel;
			StrideGoes = Travel.Grade.Pair(StrideGoes, Travel.Footing.Surface);
			StrideStep = SpaceGait::Advance(StrideStep, TravelSpeed, StrideGoes, StepDt);
			StrideStep = Travel.Grade.Meet(StrideStep, Travel.Footing.Surface, TravelSpeed*StepDt, StrideGoes);
		}
		else { StrideStep = SpaceGait::Advance(StrideStep, TravelSpeed, StrideGoes, StepDt); }
		if (PilotProxy && LowShare < .001f && AirBlend < .03f)
		{
			auto& Pilot = PilotProxy->PilotTravel;
			double Phase = StrideStep;
			// A take that moves them is all there is to see, from the moment it has them at; the walk goes on from its last step.
			const bool bGiven = !bIsPlayerControlled && Stepping.On();
			PilotProxy->TakeGiven(bGiven ? Stepping.Clip : nullptr);
			if (bGiven)
			{
				Pilot.State = {};
				TransitionClip = Stepping.Clip;
				TransitionShare = 1.f;
				StrideStep = 4.+Stepping.Phase;
				PilotProxy->SmartParams.Transition = {};
				PilotProxy->SmartParams.Transition.Time = Stepping.Time;
				PilotProxy->SmartParams.Transition.Weight = 1.;
			}
			const auto Sample = bGiven ? SpacePlayerStride::FSample{} : Pilot.State.Advance(Pilot.Frame,StrideTravel,Phase);
			if (Sample.Take != SpacePlayerStride::ETake::None)
			{
				TransitionClip = Library.FindRef(PilotStrideTake(Sample.Take)).Get();
			}
			if (bGiven) {}
			else if (TransitionClip && Sample.Time <= TransitionClip->GetPlayLength())
			{
				TransitionShare = static_cast<float>(Sample.Weight);
				StrideStep = Phase + SpaceResidentStride::FWalk::LaunchBias(Sample,Pilot.State.Distance,ResidentShare,StepShare*(WalkLane.Cycle ? WalkLane.Cycle->Distance : 185.25));
				PilotProxy->SmartParams.Transition = Sample;
			}
			else if (Sample.Take == SpacePlayerStride::ETake::None)
			{
				PilotProxy->SmartParams.Transition = Sample;
			}
		}
	}
	StepTakes = TransitionShare;
	if (bPaceStep)
	{
		auto& Params = GetProxyOnGameThread<FSpaceAnimProxy>().SmartParams;
		Params.StepSize = static_cast<float>(FMath::Lerp(StepPace.Size, 1., static_cast<double>(TransitionShare)));
		Params.StepWalks = static_cast<float>(StepPace.Walks)*(1.f-TransitionShare); Params.StepWay = Direction;
	}
	if (!PilotProxy && !bIsPlayerControlled && Bridge.bMetaHumanPipelineActive)
	{
		// Somebody with a weapon who is turning to somebody: the take is what the legs, the hips and the back do; the aim goes on top of it as ever.
		FSpaceAnimProxy& Proxy = GetProxyOnGameThread<FSpaceAnimProxy>();
		const bool bTakes = Stepping.On() && Stepping.bArmed && !bInAir;
		// (Or hauling somebody who is down: that whole body was filmed.)
		const UAnimSequence* Hauls = !bTakes && !bInAir && Fight.bOn && Fight.Haul > 0 && GFrameCounter <= Fight.LiveFrame+2 ? FSpaceFightHaul::Clip(Fight.Haul == 2) : !bTakes && FightThrows() ? FSpaceFightThrow::Clip(Fight.Throws) : nullptr;
		Proxy.TakeGiven(bTakes ? Stepping.Clip : Hauls);
		Proxy.SmartParams.FightTake = bTakes ? Stepping.Clip : Hauls;
		if (Hauls)
		{
			Proxy.SmartParams.FightTakeTime = static_cast<float>(Fight.Haul > 0 ? Fight.HaulAt : Fight.ThrowAt); Proxy.SmartParams.FightTakeLeft = 1.f; Proxy.SmartParams.FightArms = nullptr;
			for (FVector& Foot : Proxy.SmartParams.FightFeet) { Foot = FVector::ZeroVector; }
		}
		if (bTakes)
		{
			Proxy.SmartParams.FightTakeTime = Stepping.Time; Proxy.SmartParams.FightTakeLeft = Stepping.Left;
			const FStanceClips& Theirs = Clips[static_cast<int32>(Stepping.bPistol ? ESpaceStance::Pistol : ESpaceStance::Rifle)];
			Proxy.SmartParams.FightArms = Stepping.bArms ? nullptr : Stepping.bStrolls ? Theirs.Walk[0] : Theirs.Jog[0];
			if (Stepping.bGoes) { StrideStep = 4.+Stepping.Phase; } // (the run goes on from its last step)
			for (int32 S = 0; S < 2; ++S) { Proxy.SmartParams.FightFeet[S] = Stepping.Feet[S]; }
		}
	}
	OverlayClipTime = FMath::Fmod(OverlayClipTime + FMath::Max(DeltaSeconds, 0.0f), 3600.f);
	if (Set.Idle)
	{
		IdleTime = FMath::Fmod(IdleTime + DeltaSeconds, FMath::Max(Set.Idle->GetPlayLength(), 0.05f));
	}
	if (Set.Fall)
	{
		FallTime = FMath::Fmod(FallTime + DeltaSeconds, FMath::Max(Set.Fall->GetPlayLength(), 0.05f));
	}

	const auto WrapClipTime = [](const UAnimSequence* ClipPtr, const float InClockSec) -> float
	{
		return ClipPtr ? FMath::Fmod(InClockSec, FMath::Max(ClipPtr->GetPlayLength(), 0.05f)) : 0.f;
	};

	BaseSamples.Reset();
	IdleBreakSample = FSample();
	const FSample PreviousUpper = UpperBodySample;
	UpperBodySample = FSample();
	UpperBodyWeaponIKSuppressAlpha = 0.0f;
	bHasSeatedMocapBase = false;
	bHasCrouchMocapBase = false;
	bHasMeleeMocapBase = false;
	bHasArmedMocapBase = false;
	bStandsAsCaptured = false;

	const bool bIsSeatedSlot = Bridge.bMetaHumanPipelineActive
		&& Bridge.bInSmartObjectSlot
		&& (Bridge.bHasSeatHipTarget || IsSeatedSlotKind(Bridge.ActiveSlotKind))
		&& Bridge.ActiveSlotKind != SpaceNpcSlotIds::SitFloorCushion();

	const bool bSocialSeatedSlot = bIsSeatedSlot
		&& Bridge.ActiveSlotKind != SpaceNpcSlotIds::SitPilotHelm()
		&& Bridge.ActiveSlotKind != SpaceNpcSlotIds::SitEngineeringChair()
		&& Bridge.ActiveSlotKind != FName(TEXT("sit_turret_gunner"));

	const bool bEffectivePlayingUnequip = bPlayingUnequip;
	const float EffectiveUnequipNormT = UnequipNormalizedTime;
	// Seamless Reload-to-Foregrip blend: keep left-hand foregrip IK fully suppressed during mag-out / pouch / mag-in
	// (t in [0.0, 0.80]), then smoothly release suppression (1.0 -> 0.0 over t in [0.80, 0.98]) so the left hand
	// glides right back onto the sculpted angled foregrip as the reload finishes.
	float ReloadSuppressAlpha = 0.0f;
	if (bPlayingReload)
	{
		const float ReloadNormT = FMath::Clamp(ReloadNormalizedTime, 0.0f, 1.0f);
		if (ReloadNormT <= 0.80f)
		{
			ReloadSuppressAlpha = 1.0f;
		}
		else
		{
			const float ReleaseT = FMath::Clamp((ReloadNormT - 0.80f) / 0.18f, 0.0f, 1.0f);
			ReloadSuppressAlpha = 1.0f - FMath::SmoothStep(0.0f, 1.0f, ReleaseT);
		}
	}
	const float EquipOrUnequipSuppressAlpha = (bPlayingEquip || bEffectivePlayingUnequip) ? 1.0f : 0.0f;
	const float EffectiveWeaponIKSuppressAlpha = FMath::Max(ReloadSuppressAlpha, EquipOrUnequipSuppressAlpha);
	const bool bFullySuppressWeaponForegripIK = (EffectiveWeaponIKSuppressAlpha >= 0.99f);
	if (EffectiveWeaponIKSuppressAlpha > 0.01f)
	{
		UpperBodyWeaponIKSuppressAlpha = EffectiveWeaponIKSuppressAlpha;
		const float ForegripRemainScale = FMath::Clamp(1.0f - EffectiveWeaponIKSuppressAlpha, 0.0f, 1.0f);
		BpWeaponForegripIKAlpha *= ForegripRemainScale;
		BpLeftHandIKWeight *= ForegripRemainScale;
	}

	// AAA Upgrade 3D: Periodic anti-sync standing idle-break & seated bench-twitch scheduler.
	// Suppressed for the live player character and active ship stations so the player NEVER runs
	// autonomous NPC look-around / fidget routines on foot or while piloting a ship!
	{
		const float SafeBreakDt = FMath::Clamp(DeltaSeconds, 0.0f, 0.05f);
		// (Talk lets the clip that is on run out; anything more pressing cuts it.)
		const bool bTalkEnds = Bridge.bIsSpeaking || bConversingGesture;
		const bool bCanIdleBreak = Bridge.bMetaHumanPipelineActive
			&& !Bridge.bSpeakingToPlayer && !Bridge.bInStreetTalk
			&& !bIsPlayerControlled
			&& !bShipErgonomicPoseActive
			&& !bAttending
			&& !bInAir
			&& MoveBlend < 0.08f
			&& (!bTalkEnds || ActiveIdleBreakClip != nullptr)
			&& !bPlayingReload
			&& !bPlayingEquip
			&& !bEffectivePlayingUnequip
			&& FireTime < 0.0f
			&& DryFireTime < 0.0f
			&& BpMeleeStrikeAlpha <= 0.01f
			&& !CachedCombatEval.bIsLowCover
			&& !CachedCombatEval.bIsHighCover
			&& !CachedCombatEval.bIsHandToHandGuard
			&& !CachedCombatEval.bIsCrateCarry
			&& (bSocialSeatedSlot || !Bridge.bInSmartObjectSlot);

		static const bool bPriorBreaks = FParse::Param(FCommandLine::Get(), TEXT("PriorDailyBreaks"));
		// (Nor does anybody look about or shift the weapon from hand to hand in the middle of a fight, or with their hands up.)
		static const bool bPriorFidget = FParse::Param(FCommandLine::Get(), TEXT("PriorFightFidget"));
		const bool bInFight = !bPriorFidget && ((Fight.bOn && GFrameCounter <= Fight.LiveFrame+4) || (Cover.LiveFrame > 0 && GFrameCounter <= Cover.LiveFrame+4));
		// (On their knees the clip turned the hips up to a hundred degrees against the legs.)
		static const bool bPriorKneelFidget = FParse::Param(FCommandLine::Get(), TEXT("PriorKneelFidget"));
		const bool bDown = !bPriorKneelFidget && (bKneelToJob || bYielding || bHuddled);
		const bool bAtSomething = bTalkEnds || bInFight || bDown || (!bPriorBreaks && Daily.IsValid() && (Daily->Shown.On() || Daily->Carry.On() || Daily->bUpOrDown));
		bool bArmsAtRest = false; // folded or in the pockets: nobody takes them out to look about
		if (SpaceWalks::On() && !bIsPlayerControlled)
		{
			if (const ASpaceNpc* Someone = Cast<ASpaceNpc>(GetOwningActor()))
			{
				const int32 Walks = PilotProxy ? PilotProxy->ResidentWalk.Kind : INDEX_NONE;
				if (Walks >= 0) { OwnStandKind = Walks; }
				else if (OwnStandKind == INDEX_NONE) { OwnStandKind = SpaceWalks::Choose(Someone->GetUniqueID(), Someone->GaitSeed(), Someone->GetActorLocation(), Someone->GetWorld()->GetTimeSeconds()); }
				// (Somebody who waited, really: another one at every stop, come into where that person stood plainly. Whoever has their arms folded or their hands in their pockets keeps to that.)
				if (MoveBlend > .999f || OwnStandBlend <= 0.f) { bWaitDrawn = bWaitOver = false; }
				const bool bCompany = Bridge.bInStreetTalk;
				if (SpaceWaits::On() && !bWaitDrawn && !SpaceWalks::Kind(FMath::Max(0, OwnStandKind)).bOnBody)
				{
					bWaitDrawn = true;
					OwnWait = SpaceWaits::Choose(Someone->GetUniqueID(), Someone->GaitSeed(), Someone->GetActorLocation(), Someone->GetWorld()->GetTimeSeconds(), OwnWait, bCompany);
					OwnWaitFor = 0.f;
					OwnWaitAt = SpaceWaits::Enter(OwnWait, Someone->GetUniqueID()+static_cast<uint32>(OwnWait));
					OwnStand = SpaceWaits::Clip(OwnWait);
				}
				else if ((SpaceWalks::Kind(FMath::Max(0, OwnStandKind)).bOnBody || !SpaceWaits::On()) && (OwnStandBlend <= 0.f || !OwnStand || (OwnWait >= 0 && MoveBlend > .999f))) { OwnWait = INDEX_NONE; OwnStand = SpaceWalks::StandClip(OwnStandKind); }
				if (OwnWait >= 0 && MoveBlend < .5f) { OwnWaitAt += SafeBreakDt*SpaceWaits::Rate(Someone->GaitSeed()); OwnWaitFor += SafeBreakDt; SpaceWaits::Here(Someone->GetUniqueID(), OwnWait, Someone->GetActorLocation(), Someone->GetWorld()->GetTimeSeconds()); }
				// (After a minute or so of the same, at a moment when they stand plainly; and when company comes or goes.)
				if (OwnWait >= 0 && ((OwnWaitFor > 110.f+static_cast<float>(Someone->GaitSeed()%90u) && SpaceWaits::Plain(OwnWait, WrapClipTime(OwnStand, OwnWaitAt))) || !SpaceWaits::Fits(OwnWait, bCompany))) { bWaitOver = true; }
				const bool bUnder = OwnWait >= 0 && Daily.IsValid() && !bInFight && !bDown && !Daily->Carry.On() && SpaceWaits::Under(*Daily, bTalkEnds);
				WaitUnder = FMath::FInterpConstantTo(WaitUnder, bUnder ? 1.f : 0.f, SafeBreakDt, 1.5f);
				// (A bag in each hand counted as a load, and whoever had two never stood like anybody who waits.)
				static const bool bPriorBags = FParse::Param(FCommandLine::Get(), TEXT("PriorBagWaits"));
				const bool bFree = OwnStand && !(OwnWait >= 0 && bWaitOver) && (OwnWait >= 0 || OwnStand == SpaceWalks::StandClip(OwnStandKind)) && Bridge.bMetaHumanPipelineActive && EffectiveStance == ESpaceStance::Unarmed && (!bAtSomething || bUnder) && !bAttending
					&& !Bridge.bSpeakingToPlayer && (OwnWait >= 0 || !Bridge.bInStreetTalk) && !Bridge.bInSmartObjectSlot && Bridge.HeldPropId.IsNone() && !(Daily.IsValid() && Daily->bBusy && !bUnder)
					&& !HandsWanted(OwnWait >= 0 || SpaceWalks::Kind(FMath::Max(0, OwnStandKind)).bArms ? Someone : nullptr, false, CachedCombatEval.bCombatOrCarryActive, OwnWait >= 0 && !bPriorBags);
				// (How long it lasted, and what put an end to it: for a while no film of these had one in it that lasted two seconds, and nobody noticed. -WaitTrace.)
				static const bool bWaitTrace = FParse::Param(FCommandLine::Get(), TEXT("WaitTrace"));
				if (bWaitTrace && OwnWait >= 0)
				{
					if (bFree) { WaitRan += SafeBreakDt; }
					else if (WaitRan > 0.f)
					{
						UE_LOG(LogTemp, Display, TEXT("[waits] %u: %s for %.1f s, ended by%s%s%s%s%s%s%s%s%s, %s"), Someone->GetUniqueID(), *GetNameSafe(OwnStand), WaitRan, MoveBlend > .05f ? TEXT(" walking") : TEXT(""), bWaitOver ? TEXT(" its time or company") : TEXT(""),
							bAtSomething && !bUnder ? TEXT(" an act") : TEXT(""), bTalkEnds ? TEXT(" speech") : TEXT(""), bAttending ? TEXT(" looking at somebody") : TEXT(""), Bridge.bInSmartObjectSlot ? TEXT(" a place") : TEXT(""), !Bridge.HeldPropId.IsNone() ? TEXT(" a thing held") : TEXT(""),
							Daily.IsValid() && Daily->bBusy && !bUnder ? TEXT(" busy hands") : TEXT(""), HandsWanted(Someone, false, false) ? TEXT(" work or a load") : TEXT(""), Daily.IsValid() ? ANSI_TO_TCHAR(SpaceDaily::ActOf(Daily->Shown.Act).Words) : TEXT("-"));
						WaitRan = 0.f;
					}
				}
				// (Whoever stands about without one of them, and why: -WaitTrace, every five seconds.)
				if (bWaitTrace && SpaceWaits::On())
				{
					const bool bLacks = MoveBlend < .05f && !(bFree && OwnWait >= 0);
					WaitLacks = bLacks ? WaitLacks+SafeBreakDt : 0.f;
					if (WaitLacks > 5.f)
					{
						WaitLacks = .001f;
						UE_LOG(LogTemp, Display, TEXT("[waits] %u stands without: wait %d, over %d, kind %d (on body %d), clip %s, stance %d, at something %d, under %d, attending %d, to you %d, in talk %d, place %d, held %s, busy %d, wants hands %d, break %s, base %s, %s"), Someone->GetUniqueID(), OwnWait, int32(bWaitOver), OwnStandKind,
							int32(SpaceWalks::Kind(FMath::Max(0, OwnStandKind)).bOnBody), *GetNameSafe(OwnStand), static_cast<int32>(EffectiveStance), int32(bAtSomething), int32(bUnder), int32(bAttending), int32(Bridge.bSpeakingToPlayer), int32(bCompany), int32(Bridge.bInSmartObjectSlot), *Bridge.HeldPropId.ToString(), int32(Daily.IsValid() && Daily->bBusy),
							int32(HandsWanted(Someone, false, CachedCombatEval.bCombatOrCarryActive)), *GetNameSafe(ActiveIdleBreakClip), Bridge.bMetaHumanPipelineActive ? TEXT("ours") : TEXT("not ours"), Daily.IsValid() ? ANSI_TO_TCHAR(SpaceDaily::ActOf(Daily->Shown.Act).Words) : TEXT("-"));
					}
				}
				// (On the way they walk so already: they stop with their hands where they are.)
				OwnStandBlend = MoveBlend > .95f ? float(bFree) : FMath::Clamp(OwnStandBlend+(bFree ? SafeBreakDt : -SafeBreakDt)/(OwnWait >= 0 ? 1.1f : .7f), 0.f, 1.f);
				if (bJustMet && bFree && OwnWait >= 0 && OwnWaitFor <= SafeBreakDt*1.5f) { OwnStandBlend = 1.f; OwnWaitAt = static_cast<float>(Someone->GetUniqueID()%977u)*.0307f; } // (in the middle of it)
				bArmsAtRest = OwnStandBlend > .05f && OwnWait < 0 && SpaceWalks::Kind(OwnStandKind).bOnBody;
				if (bArmsAtRest)
				{
					float& On = GetProxyOnGameThread<FSpaceAnimProxy>().SmartParams.ArmsOnBody;
					On = FMath::Max(On, FMath::SmoothStep(0.f, 1.f, OwnStandBlend)*(1.f-MoveBlend));
				}
			}
		}
		if (!bCanIdleBreak || (ActiveIdleBreakClip != nullptr && bIdleBreakWasSeated != bSocialSeatedSlot))
		{
			ActiveIdleBreakClip = nullptr;
			IdleBreakElapsedSec = 0.0f;
		}
		else if (ActiveIdleBreakClip != nullptr)
		{
			IdleBreakElapsedSec += SafeBreakDt;
			const float BreakLen = FMath::Max(ActiveIdleBreakClip->GetPlayLength(), 0.25f);
			if (IdleBreakElapsedSec >= BreakLen)
			{
				ActiveIdleBreakClip = nullptr;
				IdleBreakElapsedSec = 0.0f;
			}
			else
			{
				const float FadeIn = FMath::Clamp(IdleBreakElapsedSec / 0.25f, 0.0f, 1.0f);
				const float FadeOut = FMath::Clamp((BreakLen - IdleBreakElapsedSec) / 0.30f, 0.0f, 1.0f);
				// Hands that have something to do put an end to it.
				IdleBreakYield = bAtSomething ? IdleBreakYield + SafeBreakDt / 0.35f : 0.0f;
				const float BreakWeight = FMath::SmoothStep(0.0f, 1.0f, FMath::Min3(FadeIn, FadeOut, 1.0f - IdleBreakYield));
				if (IdleBreakYield < 1.0f) { IdleBreakSample = {ActiveIdleBreakClip, IdleBreakElapsedSec, BreakWeight}; }
				else { ActiveIdleBreakClip = nullptr; IdleBreakElapsedSec = IdleBreakYield = 0.0f; }
			}
		}
		else if (!bAtSomething && !bArmsAtRest && !(OwnWait >= 0 && OwnStandBlend > .05f)) // (who waits moves by themselves)
		{
			IdleBreakYield = 0.0f;
			NextIdleBreakCooldownSec -= SafeBreakDt;
			if (NextIdleBreakCooldownSec <= 0.0f)
			{
				const UAnimSequence* ChosenBreak = nullptr;
				if (bSocialSeatedSlot && !BenchSitTwitchClips.IsEmpty())
				{
					ChosenBreak = BenchSitTwitchClips[IdleBreakCursor % BenchSitTwitchClips.Num()];
				}
				else if (!bIsSeatedSlot)
				{
					if (EffectiveStance == ESpaceStance::Pistol && PistolIdleBreakClip != nullptr)
					{
						ChosenBreak = PistolIdleBreakClip;
					}
					else if (EffectiveStance == ESpaceStance::Rifle && RifleIdleBreakClip != nullptr)
					{
						ChosenBreak = RifleIdleBreakClip;
					}
					else if (EffectiveStance == ESpaceStance::Unarmed && !StandingIdleBreakClips.IsEmpty())
					{
						ChosenBreak = StandingIdleBreakClips[IdleBreakCursor % StandingIdleBreakClips.Num()];
					}
				}

				if (ChosenBreak != nullptr)
				{
					ActiveIdleBreakClip = ChosenBreak;
					IdleBreakElapsedSec = 0.0f;
					bIdleBreakWasSeated = bSocialSeatedSlot;
					++IdleBreakCursor;
				}
				NextIdleBreakCooldownSec = FMath::FRandRange(9.0f, 19.0f);
			}
		}
	}

	// 1. Real Epic GASP Seated Bench / Chair / Lounge Mocap Base
	if (bIsSeatedSlot && BenchSitIdleClip != nullptr)
	{
		const UAnimSequence* SeatedClip = BenchSitIdleClip;
		// A voiced exchange owns a single timed overlay. Switching the hips
		// and spine to a second, independently looping copy made the entire
		// sitter lurch with every change of speaking turn.
		if (Bridge.bIsSpeaking && bSocialSeatedSlot && !Bridge.bSpeakingToPlayer && !Bridge.bInStreetTalk)
		{
			if (Bridge.Gesture == ESpaceConversationGesture::PointArgumentAngry || Bridge.Gesture == ESpaceConversationGesture::ExplainHands)
			{
				SeatedClip = BenchSitConvoRClip ? BenchSitConvoRClip : BenchSitIdleClip;
			}
			else
			{
				SeatedClip = BenchSitConvoLClip ? BenchSitConvoLClip : BenchSitIdleClip;
			}
		}
		// Sitters with something in hand have their gestures from that; for the rest, one clip runs into the
		// next. Cut from one to the other, the whole trunk went over in a single frame when somebody began to speak.
		static const bool bPriorSeatSwap = FParse::Param(FCommandLine::Get(), TEXT("PriorSeatSwap"));
		if (!bPriorSeatSwap && Daily.IsValid() && Daily->Shown.On()) { SeatedClip = BenchSitIdleClip; }
		if (bPriorSeatSwap || !SeatedNow) { SeatedNow = SeatedClip; SeatedSwap = 1.f; }
		else if (SeatedNow != SeatedClip)
		{
			// (Changed back half way: from where it has got to.)
			SeatedSwap = SeatedBefore == SeatedClip ? 1.f-SeatedSwap : 0.f;
			SeatedBefore = SeatedNow; SeatedNow = SeatedClip;
		}
		SeatedSwap = FMath::Min(1.f, SeatedSwap+FMath::Clamp(DeltaSeconds, 0.f, .05f)/.55f);
		if (Bench.Active && !bShipErgonomicPoseActive && HasPilotChairClips()
			&& (Bench.Contact<1. || Bench.Weight>0.))
		{
			// Blend the standing end to ordinary idle and the seated end to
			// the ongoing bench loop. They have different root heights.
			const bool bLow = Bench.Contact>.5;
			const UAnimSequence* Rest = bLow ? SeatedClip : Set.Idle ? Set.Idle : Clips[0].Idle;
			const float Share = Rest ? static_cast<float>(Bench.Weight) : 1.f;
			if (Share<1.f) { BaseSamples.Add({Rest,WrapClipTime(Rest,OverlayClipTime),1.f-Share}); }
			if (Share>0.f)
			{
				const UAnimSequence* Into = Bench.Entry==SpaceBench::EEntry::Left && BenchLeftClip ? BenchLeftClip
					: Bench.Entry==SpaceBench::EEntry::Right && BenchRightClip ? BenchRightClip : PilotSitClip;
				BaseSamples.Add({Bench.Rising ? PilotRiseClip : Into,static_cast<float>(Bench.ClipSeconds),Share});
			}
			bHasSeatedMocapBase = true;
		}
		else if (bSocialSeatedSlot && IdleBreakSample.Clip != nullptr && IdleBreakSample.Weight > 0.01f && (!Bridge.bIsSpeaking || !bPriorSeatSwap))
		{
			const float KeepSeat = FMath::Clamp(1.0f - IdleBreakSample.Weight, 0.0f, 1.0f);
			if (KeepSeat > 0.01f)
			{
				BaseSamples.Add({SeatedClip, WrapClipTime(SeatedClip, OverlayClipTime), KeepSeat});
			}
			BaseSamples.Add({IdleBreakSample.Clip, IdleBreakSample.Time, IdleBreakSample.Weight});
		}
		else
		{
			// For active ship stations (especially player pilot), sample BenchSitIdleClip at a crisp
			// steady frame (0.0s) so the park-bench casual head-turning loop NEVER animates the pilot!
			const float SeatedSampleTime = (bShipErgonomicPoseActive && bIsPlayerControlled)
				? 0.0f
				: WrapClipTime(SeatedClip, bShipErgonomicPoseActive && PilotChair.bPassenger
					? static_cast<float>(SpaceDayTrip::ReadingTime(OverlayClipTime)) : OverlayClipTime);
			const float Boarding = bShipErgonomicPoseActive && HasPilotChairClips()
				? FMath::Clamp(PilotChair.Weight, 0.f, 1.f) : 0.f;
			if (Boarding < 1.f) { BaseSamples.Add({SeatedClip, SeatedSampleTime, 1.f-Boarding}); }
			if (Boarding > 0.f)
			{
				BaseSamples.Add({PilotChair.bRising ? PilotRiseClip : PilotSitClip, PilotChair.Seconds, Boarding});
			}
		}
		bHasSeatedMocapBase = true;
		if (SeatedSwap < 1.f && SeatedBefore)
		{
			const float Keep = 1.f-FMath::SmoothStep(0.f, 1.f, SeatedSwap);
			for (int32 I = BaseSamples.Num()-1; I >= 0; --I)
			{
				if (BaseSamples[I].Clip != SeatedClip) { continue; }
				const float Whole = BaseSamples[I].Weight;
				BaseSamples[I].Weight = Whole*(1.f-Keep);
				BaseSamples.Add({SeatedBefore, WrapClipTime(SeatedBefore, OverlayClipTime), Whole*Keep});
				break;
			}
		}
	}
	// Lower the body continuously through entry and exit. Each idle
	// crouch is a much deeper squat than its corresponding moving pose.
	else if (Bridge.bMetaHumanPipelineActive && LowShare > .0001f)
	{
		const UAnimSequence* LowIdle = Set.CrouchIdle ? Set.CrouchIdle : Clips[0].CrouchIdle;
		if (LowIdle)
		{
			const float Peek = (Bridge.CoverPeekMode == 1) ? FMath::Clamp(SmoothedCoverPeekAlpha, 0.f, 1.f) : 0.f;
			const UAnimSequence* HighIdle = Set.Idle ? Set.Idle : Clips[0].Idle;
			const float Crouched = HighIdle ? LowShare * (1.f-Peek) : 1.f;
			const float TravelWeight = LowLane.A ? MoveBlend : 0.f;
			const float Rest = Crouched * (1.f-TravelWeight);
			if (Rest > .0001f) { BaseSamples.Add({LowIdle, WrapClipTime(LowIdle, OverlayClipTime), Rest}); }
			LowLane.Add(BaseSamples, StrideStep, Crouched * TravelWeight);
			if (HighIdle && Crouched < .9999f)
			{
				const float UprightMove = Peek > .01f ? 0.f : MoveBlend;
				BaseSamples.Add({HighIdle, WrapClipTime(HighIdle, OverlayClipTime), (1.f-Crouched)*(1.f-UprightMove)});
				WalkLane.Add(BaseSamples, StrideStep, (1.f-Crouched)*UprightMove);
			}
			bHasCrouchMocapBase = Peek < .5f;
			bHasArmedMocapBase = EffectiveStance != ESpaceStance::Unarmed;
		}
	}
	// 3. Hand-to-Hand CQC Strike Mocap Base — retired per art direction in favor of gun combat.
	//    (Enum values and CqcStrike* clip members remain intact for ABI compatibility.)

	// 4. Standard GASP / Lyra 8-Way Locomotion, Armed Patrol/ADS & Standing Conversation Mocap
	if (BaseSamples.IsEmpty())
	{
		const float Grounded = 1.f - AirBlend;
		const UAnimSequence* ActiveIdle = Set.Idle;
		static const bool bPriorTalkBase = FParse::Param(FCommandLine::Get(), TEXT("PriorTalkBase"));
		static const bool bPriorPassingTalk = FParse::Param(FCommandLine::Get(), TEXT("PriorPassingTalk"));
		if (Bridge.bMetaHumanPipelineActive)
		{
			if (Bridge.LayerSpec.Overlay == ESpaceLocomotionOverlay::ArmedPatrolRifleLow && Set.IdleHipfire != nullptr)
			{
				ActiveIdle = Set.IdleHipfire;
			}
			else if (EffectiveStance == ESpaceStance::Unarmed
				&& Bridge.bIsSpeaking
				&& !Bridge.bSpeakingToPlayer && !Bridge.bInStreetTalk
				&& !Bridge.bInSmartObjectSlot
				&& (bPriorPassingTalk || bIsPlayerControlled) // (a word in passing is said over whatever way they stand: the arms alone, further down)
				&& !(Daily && (Daily->bBusy || (Daily->Shown.On() && !bPriorTalkBase))) // (the gesture turns the whole trunk: under chopping it put the shoulder into the ribs)
				&& MoveBlend < 0.15f)
			{
				if (Bridge.Gesture == ESpaceConversationGesture::NodAgree && StandingConvoAgreeClip)
				{
					ActiveIdle = StandingConvoAgreeClip;
				}
				else if ((Bridge.Gesture == ESpaceConversationGesture::CrossArmsDefensive || Bridge.Gesture == ESpaceConversationGesture::PointArgumentAngry)
					&& StandingConvoDisagreeClip)
				{
					ActiveIdle = StandingConvoDisagreeClip;
				}
				else if (StandingConvoExplainClip)
				{
					ActiveIdle = StandingConvoExplainClip;
				}
			}
		}

		if (ActiveIdle)
		{
			float IdleBaseWeight = Grounded * (1.f - MoveBlend);
			if (Daily.IsValid() && !bIsSeatedSlot && Bridge.bMetaHumanPipelineActive && EffectiveStance == ESpaceStance::Unarmed)
			{
				// Somebody who really did it; the hands are brought to what they touch afterwards (ApplyDaily).
				for (const bool bOld : {false, true})
				{
					float Share = 0.f, At = 0.f;
					const UAnimSequence* Taken = SpaceDailyCapture::Stand(*Daily, Share, At, bOld);
					if (!Taken) { continue; }
					BaseSamples.Add({Taken, WrapClipTime(Taken, At), IdleBaseWeight*Share});
					// (Of five people side by side three swept with a broom that stood still.)
					static const bool bPriorSearch = FParse::Param(FCommandLine::Get(), TEXT("PriorCaptureSearch"));
					bStandsAsCaptured |= !bPriorSearch && IdleBaseWeight > .01f;
					IdleBaseWeight *= 1.f-Share;
					if (SpaceDailyCapture::OnBody(*Daily)) { float& On = GetProxyOnGameThread<FSpaceAnimProxy>().SmartParams.ArmsOnBody; On = FMath::Max(On, Share*(1.f-MoveBlend)); }
				}
			}
			if (OwnStand && OwnStandBlend > 0.f)
			{
				const float Broken = IdleBreakSample.Clip != nullptr && !bIsSeatedSlot ? IdleBreakSample.Weight : 0.f;
				const float Mine = FMath::SmoothStep(0.f, 1.f, OwnStandBlend)*(1.f-Broken)*(OwnWait >= 0 ? 1.f : static_cast<float>(SpaceWalks::Kind(FMath::Max(0, OwnStandKind)).Most));
				if (Mine > .001f)
				{
					BaseSamples.Add({OwnStand, WrapClipTime(OwnStand, OwnWait >= 0 ? OwnWaitAt : OverlayClipTime), IdleBaseWeight*Mine});
					// (The search put its plain way to stand over these too: of 35 s that one person waited by the log, a film showed 5.)
					static const bool bPriorWaitSearch = FParse::Param(FCommandLine::Get(), TEXT("PriorWaitSearch"));
					bStandsAsCaptured |= !bPriorWaitSearch && IdleBaseWeight*Mine > .01f;
					if (OwnWait >= 0) { GetProxyOnGameThread<FSpaceAnimProxy>().SmartParams.Waits = Mine*IdleBaseWeight; }
					if (OwnWait >= 0 && WaitUnder > .001f && ActiveIdle)
					{
						// (Hips, legs and back wait on; the arms, the neck and the head begin where the act was planned from.)
						auto& Params = GetProxyOnGameThread<FSpaceAnimProxy>().SmartParams;
						Params.OwnArms = ActiveIdle; Params.OwnArmsAt = WrapClipTime(ActiveIdle, OverlayClipTime); Params.OwnArmsShare = FMath::SmoothStep(0.f, 1.f, WaitUnder)*(1.f-MoveBlend); Params.bOwnNeck = true;
					}
					IdleBreakSample.Weight = Mine < .999f ? Broken/(1.f-Mine) : 0.f;
					IdleBaseWeight *= 1.f-Mine;
				}
			}
			if (IdleBreakSample.Clip != nullptr && IdleBreakSample.Weight > 0.01f && !bIsSeatedSlot && IdleBaseWeight > 0.01f)
			{
				const float BreakShare = IdleBaseWeight * IdleBreakSample.Weight;
				const float BaseShare = IdleBaseWeight * (1.f - IdleBreakSample.Weight);
				if (BaseShare > 0.005f)
				{
					BaseSamples.Add({ActiveIdle, WrapClipTime(ActiveIdle, OverlayClipTime), BaseShare});
				}
				BaseSamples.Add({IdleBreakSample.Clip, IdleBreakSample.Time, BreakShare});
			}
			else
			{
				BaseSamples.Add({ActiveIdle, WrapClipTime(ActiveIdle, OverlayClipTime), IdleBaseWeight});
			}
		}
		WalkLane.Add(BaseSamples, StrideStep, Grounded * MoveBlend * (1.f - JogShare));
		RunLane.Add(BaseSamples, StrideStep, Grounded * MoveBlend * JogShare * (1.f - SprintShare));
		SprintLane.Add(BaseSamples, StrideStep, Grounded * MoveBlend * JogShare * SprintShare);
		if (Set.Fall)
		{
			BaseSamples.Add({Set.Fall, FallTime, AirBlend});
		}
		else if (ActiveIdle)
		{
			BaseSamples.Add({ActiveIdle, WrapClipTime(ActiveIdle, OverlayClipTime), AirBlend});
		}
		if (Bridge.bMetaHumanPipelineActive && EffectiveStance != ESpaceStance::Unarmed && !BaseSamples.IsEmpty())
		{
			bHasArmedMocapBase = true;
		}
		if (GradeWalk && GradeRun)
		{
			auto& Travel = PilotProxy->PilotTravel;
			const bool bUp = Travel.Grade.Blend>0.;
			const float Share = static_cast<float>(FMath::Abs(Travel.Grade.Blend));
			const float Steps = static_cast<float>(FMath::Abs(Travel.Grade.Steps));
			for (FSample& Part : BaseSamples) { Part.Weight *= FMath::Max(0.f,1.f-Share-Steps); }
			if (const UAnimSequence* Flight = Steps>.0001f ? SpaceStairs::Clip(Travel.Grade.Steps>0.) : nullptr)
			{
				const double Time = SpaceGait::FCycle{1,StrideTravel,Travel.Grade.Steps>0. ? .927 : .381,0.}.NormalTime(StrideStep);
				BaseSamples.Add({Flight,static_cast<float>(Time*Flight->GetPlayLength()),Steps});
			}
			const auto AddGrade = [&](const UAnimSequence* Clip, double Lead, double Weight)
			{
				if (Weight<=.0001) { return; }
				const double Time = SpaceGait::FCycle{4,StrideTravel,Lead,0.}.NormalTime(StrideStep);
				BaseSamples.Add({Clip,static_cast<float>(Time*Clip->GetPlayLength()),static_cast<float>(Weight)});
			};
			// Align each four-stride loop at maximum left toe lead.
			AddGrade(GradeWalk,bUp ? .17592 : -.01853,Share*(1.-Travel.Grade.RunShare));
			AddGrade(GradeRun,bUp ? .00479 : -.17177,Share*Travel.Grade.RunShare);
			Travel.Footing.Source = Travel.Grade;
			Travel.Footing.Source.Blend *= 1.-TransitionShare;
			Travel.Footing.Source.Steps *= 1.-TransitionShare;
		}
		float TakenShare = 0.f, TakenAt = 0.f;
		const UAnimSequence* Taken = TransitionShare > 0.f && Daily.IsValid() && !bIsPlayerControlled ? SpaceDailyCapture::Stand(*Daily, TakenShare, TakenAt) : nullptr;
		if (Taken)
		{
			// (They stop and set off with their arms as the act has them.)
			auto& Params = PilotProxy->SmartParams;
			Params.OwnArms = Taken; Params.OwnArmsAt = WrapClipTime(Taken, TakenAt); Params.OwnArmsShare = TransitionShare*TakenShare; Params.bOwnNeck = false;
			if (SpaceDailyCapture::OfLoad(*Daily, Taken)) { LoadArms = Params.OwnArmsShare; }
			if (SpaceDailyCapture::OnBody(*Daily)) { Params.ArmsOnBody = FMath::Max(Params.ArmsOnBody, Params.OwnArmsShare); }
		}
		else if (TransitionShare > 0.f && OwnStand && OwnStandBlend > 0.f && !bIsPlayerControlled && SpaceWalks::Kind(FMath::Max(0, OwnStandKind)).bOnBody)
		{
			auto& Params = PilotProxy->SmartParams;
			Params.OwnArms = OwnStand; Params.OwnArmsAt = WrapClipTime(OwnStand, OverlayClipTime);
			Params.OwnArmsShare = TransitionShare*FMath::SmoothStep(0.f, 1.f, OwnStandBlend); Params.bOwnNeck = false;
			Params.ArmsOnBody = FMath::Max(Params.ArmsOnBody, Params.OwnArmsShare);
		}
		if (TransitionShare > 0.f)
		{
			if (TransitionShare >= .9999f) { BaseSamples.Reset(); }
			else { for (FSample& Part : BaseSamples) { Part.Weight *= 1.f - TransitionShare; } }
			BaseSamples.Add({TransitionClip,static_cast<float>(PilotProxy->SmartParams.Transition.Time),TransitionShare});
		}
	}

	// Someone settled at a job. The end of the loop dissolves into its beginning, so no frame jumps.
	WorkWeight = FMath::FInterpConstantTo(WorkWeight, bWorkWanted && WorkClip && MoveBlend < .08f ? 1.f : 0.f, DeltaSeconds, 1.f/WorkBlendSec);
	if (WorkClip && WorkWeight > .001f)
	{
		WorkSeconds += DeltaSeconds;
		const double Length = WorkClip->GetPlayLength();
		const double Seam = FMath::Min(.6, Length*.25);
		const float Share = FMath::SmoothStep(0.f, 1.f, WorkWeight);
		if (Share >= .9999f) { BaseSamples.Reset(); }
		else { for (FSample& Part : BaseSamples) { Part.Weight *= 1.f-Share; } }
		if (!bWorkLoops)
		{
			BaseSamples.Add({WorkClip, static_cast<float>(FMath::Min(WorkSeconds, Length-.01)), Share});
		}
		else
		{
			const double Period = Length-Seam, Into = FMath::Fmod(WorkSeconds, Period);
			const float Tail = WorkSeconds >= Period && Into < Seam ? 1.f-static_cast<float>(FMath::SmoothStep(0., Seam, Into)) : 0.f;
			BaseSamples.Add({WorkClip, static_cast<float>(Into), Share*(1.f-Tail)});
			if (Tail > 0.f) { BaseSamples.Add({WorkClip, static_cast<float>(FMath::Min(Period+Into, Length-.001)), Share*Tail}); }
		}
	}
	else if (!bWorkWanted)
	{
		WorkClip = nullptr;
		WorkPath.Reset();
	}

	if (!bIsPlayerControlled && Daily.IsValid())
	{
		// How much of the body is somebody who really had such a load: only so far does it go by their hands.
		double Theirs = 0., All = 0.;
		for (const FSample& Part : BaseSamples) { All += Part.Weight; if (SpaceDailyCapture::OfLoad(*Daily, Part.Clip)) { Theirs += Part.Weight; } }
		GetProxyOnGameThread<FSpaceAnimProxy>().CarryKept.Captured = All > .01 ? Theirs/All : 0.;
		GetProxyOnGameThread<FSpaceAnimProxy>().CarryKept.ArmsTheirs = All > .01 ? FMath::Min(1., Theirs/All+LoadArms) : 0.;
	}

	// A manual crouch has an authored descent and rise. The two loops
	// on either side remain available for instant interruption on input.
	bool bPilotPosture=false;
	if (bIsPlayerControlled && Bridge.bMetaHumanPipelineActive && SpacePlayerCrouch::Enabled())
	{
		auto& Proxy=GetProxyOnGameThread<FSpaceAnimProxy>();
		const auto* Walker=Cast<ASpaceCharacter>(GetOwningActor());
		const bool Low=Walker && Walker->IsManualCrouching();
		const bool Eligible=Walker && bWantsLowPose==Low && !Bridge.bInSmartObjectSlot && !bInAir
			&& !bShipErgonomicPoseActive && !TraversalSnapshot.bActive && !bHasSeatedMocapBase
			&& Bridge.HeldPropId.IsNone() && !Ride.bOn && !FieldKit.Active && Bridge.ScannerGrip<.001f
			&& Panel.Touch.Weight<.001
			&& EffectiveStance==ESpaceStance::Unarmed && !CachedCombatEval.bIsCrateCarry
			&& !bHasMeleeMocapBase && !IsDeathPoseActive() && Set.CrouchIdle && Set.Idle;
		const auto Posture=Proxy.Crouch.Advance(DeltaSeconds,Low,Eligible,Speed*100.);
		if (Posture.Active())
		{
			const auto* Action=Library.FindRef(PilotCrouchTake(Posture.Lowering)).Get();
			if (Action && Action->GetPlayLength()>=Posture.Time)
			{
				const float Mix=static_cast<float>(Posture.Clip);
				for (auto& Sample : BaseSamples) { Sample.Weight*=1.f-Mix; }
				if (Mix>.0001f) { BaseSamples.Add({Action,static_cast<float>(Posture.Time),Mix}); }
				Proxy.SmartParams.Posture=Posture;
				bPilotPosture=true;
				bHasCrouchMocapBase|=Low;
			}
		}
	}

	// AAA Upgrade 3A: Upper-Body Bone-Masked Overlay selection
	// (Directional HitReact > Reload > Unequip/Holster > Equip > DryFire > Conversing Gesture).
	// Layers cleanly over spine_01 upward on both standing locomotion AND crouched cover (`bHasCrouchMocapBase`).
	{
		const FStanceClips& WeaponClipSet = (EffectiveStance != ESpaceStance::Unarmed)
			? Set
			: (Bridge.bWeaponPistol ? Clips[1] : Clips[2]);

		const FVector EffectiveHitDirLocal = HitReactDirLocal;
		const int32 EffectiveHitSeverity = FMath::Clamp(HitReactSeverity, 0, 2);
		const float EffectiveHitWeightScale = FMath::Clamp(HitReactWeightScale, 0.0f, 1.0f);

		if (HitReactPulseId != LastProcessedHitReactPulseId)
		{
			LastProcessedHitReactPulseId = HitReactPulseId;
			const uint32 AbsPulse = static_cast<uint32>(HitReactPulseId >= 0 ? HitReactPulseId : -HitReactPulseId);
			const double AbsX = FMath::Abs(EffectiveHitDirLocal.X);
			const double AbsY = FMath::Abs(EffectiveHitDirLocal.Y);
			const int32 QuadrantIdx = (AbsX >= AbsY)
				? ((EffectiveHitDirLocal.X >= 0.0) ? 0 : 1)   // 0=Front, 1=Back
				: ((EffectiveHitDirLocal.Y >= 0.0) ? 3 : 2);  // 3=Right, 2=Left

			const UAnimSequence* ChosenHitClip = nullptr;
			// Prefer exact Quadrant + Severity; step down severity within the same quadrant to preserve directionality.
			for (int32 TrySev = EffectiveHitSeverity; TrySev >= 0 && ChosenHitClip == nullptr; --TrySev)
			{
				const TArray<const UAnimSequence*>& Bucket = DirectionalHitReacts[QuadrantIdx][TrySev];
				if (!Bucket.IsEmpty())
				{
					ChosenHitClip = Bucket[static_cast<int32>(AbsPulse % static_cast<uint32>(Bucket.Num()))];
				}
			}
			// If a quadrant has only higher severity clips, step up within the same quadrant.
			for (int32 TrySev = EffectiveHitSeverity + 1; TrySev < 3 && ChosenHitClip == nullptr; ++TrySev)
			{
				const TArray<const UAnimSequence*>& Bucket = DirectionalHitReacts[QuadrantIdx][TrySev];
				if (!Bucket.IsEmpty())
				{
					ChosenHitClip = Bucket[static_cast<int32>(AbsPulse % static_cast<uint32>(Bucket.Num()))];
				}
			}
			if (ChosenHitClip == nullptr && !HitReactClips.IsEmpty())
			{
				ChosenHitClip = HitReactClips[static_cast<int32>(AbsPulse % static_cast<uint32>(HitReactClips.Num()))];
			}
			if (ChosenHitClip != nullptr)
			{
				ActiveHitReactClip = ChosenHitClip;
				HitReactElapsedSec = 0.0f;
			}
		}

		bool bUpperResolved = false;
		if (ActiveHitReactClip != nullptr)
		{
			HitReactElapsedSec += FMath::Max(DeltaSeconds, 0.0f);
			const float HitLen = FMath::Max(ActiveHitReactClip->GetPlayLength(), 0.20f);
			if (HitReactElapsedSec < HitLen)
			{
				const float FadeIn = FMath::Clamp(HitReactElapsedSec / 0.06f, 0.0f, 1.0f);
				const float FadeOut = FMath::Clamp((HitLen - HitReactElapsedSec) / 0.14f, 0.0f, 1.0f);
				const float HitW = FMath::SmoothStep(0.0f, 1.0f, FMath::Min(FadeIn, FadeOut)) * EffectiveHitWeightScale;
				UpperBodySample = {ActiveHitReactClip, HitReactElapsedSec, HitW};
				UpperBodySample.bKeepHold = EffectiveStance == ESpaceStance::Rifle || EffectiveStance == ESpaceStance::Pistol;
				bUpperResolved = true;
			}
			else
			{
				ActiveHitReactClip = nullptr;
				HitReactElapsedSec = 0.0f;
			}
		}

		if (!bUpperResolved && bPlayingReload && WeaponClipSet.Reload != nullptr)
		{
			const float NormT = FMath::Clamp(ReloadNormalizedTime, 0.0f, 1.0f);
			const float FadeIn = FMath::Clamp(NormT / 0.08f, 0.0f, 1.0f);
			const float FadeOut = FMath::Clamp((1.0f - NormT) / 0.12f, 0.0f, 1.0f);
			const float ReloadW = FMath::SmoothStep(0.0f, 1.0f, FMath::Min(FadeIn, FadeOut));
			// Behind something there is no room for the clip's wide swing of the barrel: the hands do it alone (CoverAim, ChangeMagazine).
			UpperBodySample = {WeaponClipSet.Reload, NormT * FMath::Max(WeaponClipSet.Reload->GetPlayLength(), 0.05f), ReloadW*(1.f-Cover.Weight)};
			UpperBodyWeaponIKSuppressAlpha = ReloadSuppressAlpha;
			bUpperResolved = true;
		}
		else if (!bUpperResolved && bEffectivePlayingUnequip)
		{
			// Prefer dedicated MH_MM_<Weapon>_Unequip; if absent on disk yet, gracefully reverse-evaluate Equip at (1.0 - NormT).
			const bool bHasDedicatedUnequip = (WeaponClipSet.Unequip != nullptr);
			const UAnimSequence* UnequipClip = bHasDedicatedUnequip ? WeaponClipSet.Unequip : WeaponClipSet.Equip;
			if (UnequipClip != nullptr)
			{
				const float NormT = FMath::Clamp(EffectiveUnequipNormT, 0.0f, 1.0f);
				const float FadeIn = FMath::Clamp(NormT / 0.08f, 0.0f, 1.0f);
				const float FadeOut = FMath::Clamp((1.0f - NormT) / 0.12f, 0.0f, 1.0f);
				const float UnequipW = FMath::SmoothStep(0.0f, 1.0f, FMath::Min(FadeIn, FadeOut));
				const float SampleNormT = bHasDedicatedUnequip ? NormT : (1.0f - NormT);
				UpperBodySample = {UnequipClip, SampleNormT * FMath::Max(UnequipClip->GetPlayLength(), 0.05f), UnequipW};
				UpperBodyWeaponIKSuppressAlpha = 1.0f;
				bUpperResolved = true;
			}
		}
		else if (!bUpperResolved && bPlayingEquip && WeaponClipSet.Equip != nullptr)
		{
			const float NormT = FMath::Clamp(EquipNormalizedTime, 0.0f, 1.0f);
			const float FadeIn = FMath::Clamp(NormT / 0.08f, 0.0f, 1.0f);
			const float FadeOut = FMath::Clamp((1.0f - NormT) / 0.12f, 0.0f, 1.0f);
			const float EquipW = FMath::SmoothStep(0.0f, 1.0f, FMath::Min(FadeIn, FadeOut));
			UpperBodySample = {WeaponClipSet.Equip, NormT * FMath::Max(WeaponClipSet.Equip->GetPlayLength(), 0.05f), EquipW};
			UpperBodyWeaponIKSuppressAlpha = 1.0f;
			bUpperResolved = true;
		}
		else if (!bUpperResolved && DryFireTime >= 0.f && Set.DryFire != nullptr && !Set.DryFire->IsValidAdditive())
		{
			const float DryLen = FMath::Max(Set.DryFire->GetPlayLength(), 0.12f);
			if (DryFireTime < DryLen)
			{
				const float FadeIn = FMath::Clamp(DryFireTime / 0.04f, 0.0f, 1.0f);
				const float FadeOut = FMath::Clamp((DryLen - DryFireTime) / 0.08f, 0.0f, 1.0f);
				const float DryW = FMath::SmoothStep(0.0f, 1.0f, FMath::Min(FadeIn, FadeOut));
				UpperBodySample = {Set.DryFire, DryFireTime, DryW};
				bUpperResolved = true;
			}
		}

		// (Nor in the breath between one job and the next: an arm thrown out there was called back two frames later.)
		DailyQuiet = Daily.IsValid() && (Daily->Shown.On() || Daily->Carry.On() || Daily->bUpOrDown) ? 0.f : FMath::Min(DailyQuiet+FMath::Max(DeltaSeconds, 0.f), 60.f);
		static const bool bPriorWalkGesture = FParse::Param(FCommandLine::Get(), TEXT("PriorWalkGesture"));
		const bool bWantConvoGestureLayer = !bUpperResolved
			&& Bridge.bMetaHumanPipelineActive
			&& EffectiveStance == ESpaceStance::Unarmed
			&& !CachedCombatEval.bIsCrateCarry
			&& (bConversingGesture || (Bridge.bIsSpeaking && !Bridge.bInSmartObjectSlot && MoveBlend >= 0.15f))
			// (Those takes were made standing: over a walk they fling the arm out behind. And hands that are busy stay so.)
			&& (bPriorWalkGesture || (MoveBlend < .15f && DailyQuiet > 1.6f));

		const auto& DeliveryCue = Bridge.SpeechCue;
		const bool bCanGesture = !bUpperResolved && DeliveryCue.bHandsFree && !bIsPlayerControlled
			&& !bInAir && !bShipErgonomicPoseActive && Bridge.bMetaHumanPipelineActive
			&& EffectiveStance == ESpaceStance::Unarmed && !CachedCombatEval.bIsCrateCarry;
		UpperBodyGestureBlend = DeliveryCue.bConversation ? 0.f :
			FMath::FInterpTo(UpperBodyGestureBlend, bWantConvoGestureLayer ? 1.0f : 0.0f, FMath::Max(DeltaSeconds, 0.0f), 7.0f);
		// Two who have a word in passing (SpaceBodyTalk.h). -PriorPassingTalk: they wave each other in, on and on, from wherever the clip happens to be.
		static const bool bPriorPassing = FParse::Param(FCommandLine::Get(), TEXT("PriorPassingTalk"));
		const bool bPassing = !bPriorPassing && !bIsPlayerControlled && !bIsSeatedSlot && !DeliveryCue.bConversation && !Bridge.bSpeakingToPlayer && !Bridge.bInStreetTalk && StandingConvoAgreeClip && StandingConvoDisagreeClip;
		PassingHands.Step(bPassing && bWantConvoGestureLayer, Bridge.Gesture == ESpaceConversationGesture::CrossArmsDefensive || Bridge.Gesture == ESpaceConversationGesture::PointArgumentAngry,
			StandingConvoAgreeClip ? StandingConvoAgreeClip->GetPlayLength() : 3.f, StandingConvoDisagreeClip ? StandingConvoDisagreeClip->GetPlayLength() : 3.f, GetOwningActor() ? GetOwningActor()->GetUniqueID() : 1u, FMath::Clamp(DeltaSeconds, 0.f, .1f));
		if (!bPriorPassing && !bUpperResolved && !bIsSeatedSlot && PassingHands.Weight > .001f && PassingHands.Which > 0 && StandingConvoAgreeClip && StandingConvoDisagreeClip)
		{
			UpperBodySample = {PassingHands.Which == 2 ? StandingConvoDisagreeClip : StandingConvoAgreeClip, PassingHands.Time, PassingHands.Weight, true};
		}
		else if (bPassing) {}
		else if (DeliveryCue.bConversation && bCanGesture)
		{
			// Sample the actual accent of the take on a stressed vowel.
			// The speech clock owns both attack and release, including cutoffs.
			const bool bOppose = Bridge.Mood == ESpaceConversationMood::Defensive || Bridge.Mood == ESpaceConversationMood::Angry;
			const bool bExplain = Bridge.Gesture == ESpaceConversationGesture::ExplainHands || (bOppose && DeliveryCue.bAnswer);
			static const bool bVariedReply = !FParse::Param(FCommandLine::Get(), TEXT("LegacyReplyArms"));
			const auto Stroke = SpaceSpeech::Stroke(DeliveryCue, bIsSeatedSlot, bExplain,
				bOppose && !DeliveryCue.bAnswer, bVariedReply);
			if (Stroke.Weight > .001f)
			{
				const UAnimSequence* Take = nullptr;
				switch (Stroke.Take)
				{
					case SpaceSpeech::ETake::Agree: Take = StandingConvoAgreeClip; break;
					case SpaceSpeech::ETake::Disagree: Take = StandingConvoDisagreeClip; break;
					case SpaceSpeech::ETake::BenchL: Take = BenchSitConvoLClip; break;
					case SpaceSpeech::ETake::BenchR: Take = BenchSitConvoRClip; break;
				}
				// Some trimmed packages map a missing social take to the resting loop.
				if (Take && Take != BenchSitIdleClip && Stroke.Time < Take->GetPlayLength())
				{
					UpperBodySample = {Take, Stroke.Time, Stroke.Weight, true, Stroke.Hands, Stroke.Lift, Stroke.Sweep};
				}
			}
		}
		else if (!bUpperResolved && UpperBodyGestureBlend > 0.01f)
		{
			const UAnimSequence* GestureClip = nullptr;
			if (bIsSeatedSlot)
			{
				GestureClip = (Bridge.Gesture == ESpaceConversationGesture::PointArgumentAngry || Bridge.Gesture == ESpaceConversationGesture::ExplainHands)
					? (BenchSitConvoRClip ? BenchSitConvoRClip : BenchSitConvoLClip)
					: (BenchSitConvoLClip ? BenchSitConvoLClip : BenchSitConvoRClip);
			}
			else if (Bridge.Gesture == ESpaceConversationGesture::NodAgree && StandingConvoAgreeClip != nullptr)
			{
				GestureClip = StandingConvoAgreeClip;
			}
			else if ((Bridge.Gesture == ESpaceConversationGesture::CrossArmsDefensive || Bridge.Gesture == ESpaceConversationGesture::PointArgumentAngry)
				&& StandingConvoDisagreeClip != nullptr)
			{
				GestureClip = StandingConvoDisagreeClip;
			}
			else
			{
				GestureClip = StandingConvoExplainClip ? StandingConvoExplainClip : StandingConvoAgreeClip;
			}

			if (GestureClip != nullptr)
			{
				if (Bridge.bSpeakingToPlayer || Bridge.bInStreetTalk)
				{
					// Use the upper body only, one onset per response. The clip eases
					// out before the last frame, without restarting on consonants.
					const auto& Cue = Bridge.SpeechCue;
					const float End = FMath::Max(.01f, GestureClip->GetPlayLength() - .01f);
					const float Time = FMath::Min(End, Cue.HandTime * FMath::Clamp(End / FMath::Max(.01f, Cue.HandDuration), .74f, 1.f));
					const float Range = bIsSeatedSlot ? .54f : .86f;
					UpperBodySample = {GestureClip, Time, Range * UpperBodyGestureBlend * Cue.HandStrength, true};
				}
				else
				{
					UpperBodySample = {GestureClip, WrapClipTime(GestureClip, OverlayClipTime), UpperBodyGestureBlend};
				}
			}
		}

		if (bCanGesture && (!UpperBodySample.Clip || UpperBodySample.Hands != SpaceSpeech::EHands::Legacy)
			&& (DeliveryCue.bConversation || PreviousUpper.Hands != SpaceSpeech::EHands::Legacy)
			&& SpaceSpeech::FitsPosture(PreviousUpper.Hands, bIsSeatedSlot))
		{
			SpaceSpeech::Transition(UpperBodySample, PreviousUpper, DeltaSeconds);
		}
		BpUpperBodyOverlayClipName = UpperBodySample.Clip ? UpperBodySample.Clip->GetFName() : NAME_None;
		BpUpperBodyOverlayWeight = UpperBodySample.Weight;
	}

	// AAA Upgrade 3B: Context-Aware 9-Point 2D Yaw x Pitch Bilinear AimOffset
	// (CrouchAimGrid when crouched, HipfireAimGrid during lowered-gun patrol, AimGrid for ADS; graceful 3-point fallback).
	AdditiveSamples.Reset();
	const bool bHasCrouchAimGrid = (Set.CrouchAimGrid[0][1] != nullptr && Set.CrouchAimGrid[1][1] != nullptr && Set.CrouchAimGrid[2][1] != nullptr);
	const bool bHasHipfireAimGrid = (Set.HipfireAimGrid[0][1] != nullptr && Set.HipfireAimGrid[1][1] != nullptr && Set.HipfireAimGrid[2][1] != nullptr);
	const bool bHasAdsAimGrid = (Set.AimGrid[0][1] != nullptr && Set.AimGrid[1][1] != nullptr && Set.AimGrid[2][1] != nullptr);

	const bool bUseCrouchAimGrid = (bHasCrouchMocapBase || Bridge.LayerSpec.Overlay == ESpaceLocomotionOverlay::CombatCoverLow) && bHasCrouchAimGrid;
	const bool bUseHipfireAimGrid = !bUseCrouchAimGrid
		&& (Bridge.LayerSpec.Overlay == ESpaceLocomotionOverlay::ArmedPatrolRifleLow)
		&& bHasHipfireAimGrid;
	const bool bHas9WayAimGrid = bUseCrouchAimGrid || bUseHipfireAimGrid || bHasAdsAimGrid;

	const float EffectiveAimPitchDeg = (FMath::Abs(CachedCombatEval.ClampedAimPitchDeg) > 0.01f)
		? CachedCombatEval.ClampedAimPitchDeg
		: FMath::RadiansToDegrees(AimPitchRad);
	const float EffectiveAimYawDeg = CachedCombatEval.ClampedAimYawDeg;

	if (bHas9WayAimGrid)
	{
		const float NormYaw = FMath::Clamp(EffectiveAimYawDeg / AimOffsetYawLimitDeg, -1.0f, 1.0f);
		const float NormPitch = FMath::Clamp(EffectiveAimPitchDeg / 60.0f, -1.0f, 1.0f);

		const int32 Y0 = (NormYaw < 0.0f) ? 0 : 1;
		const int32 Y1 = Y0 + 1;
		const float AlphaY = (NormYaw < 0.0f) ? (NormYaw + 1.0f) : NormYaw;

		const int32 P0 = (NormPitch < 0.0f) ? 0 : 1;
		const int32 P1 = P0 + 1;
		const float AlphaP = (NormPitch < 0.0f) ? (NormPitch + 1.0f) : NormPitch;

		const auto FetchAimCell = [&Set, bUseCrouchAimGrid, bUseHipfireAimGrid](const int32 YawIdx, const int32 PitchIdx) -> const UAnimSequence*
		{
			const UAnimSequence* const (*ActiveGrid)[3] = bUseCrouchAimGrid
				? Set.CrouchAimGrid
				: (bUseHipfireAimGrid ? Set.HipfireAimGrid : Set.AimGrid);
			if (ActiveGrid[YawIdx][PitchIdx] != nullptr) { return ActiveGrid[YawIdx][PitchIdx]; }
			if (ActiveGrid[1][PitchIdx] != nullptr) { return ActiveGrid[1][PitchIdx]; }
			return ActiveGrid[1][1];
		};

		const UAnimSequence* CornerClips[4] = {
			FetchAimCell(Y0, P0),
			FetchAimCell(Y1, P0),
			FetchAimCell(Y0, P1),
			FetchAimCell(Y1, P1),
		};
		const float CornerWeights[4] = {
			(1.0f - AlphaY) * (1.0f - AlphaP),
			AlphaY * (1.0f - AlphaP),
			(1.0f - AlphaY) * AlphaP,
			AlphaY * AlphaP,
		};

		for (int32 CornerIdx = 0; CornerIdx < 4; ++CornerIdx)
		{
			if (CornerClips[CornerIdx] == nullptr || CornerWeights[CornerIdx] <= 1.0e-3f)
			{
				continue;
			}
			bool bMerged = false;
			for (FSample& Existing : AdditiveSamples)
			{
				if (Existing.Clip == CornerClips[CornerIdx])
				{
					Existing.Weight += CornerWeights[CornerIdx];
					bMerged = true;
					break;
				}
			}
			if (!bMerged)
			{
				AdditiveSamples.Add({CornerClips[CornerIdx], 0.f, CornerWeights[CornerIdx]});
			}
		}
	}
	else
	{
		const float Up = FMath::Clamp(AimPitchRad / AimRangeRad, -1.f, 1.f);
		if (Up > 0.f && Set.AimUp)
		{
			AdditiveSamples.Add({Set.AimUp, 0.f, Up});
		}
		else if (Up < 0.f && Set.AimDown)
		{
			AdditiveSamples.Add({Set.AimDown, 0.f, -Up});
		}
		if (Set.AimLevel)
		{
			AdditiveSamples.Add({Set.AimLevel, 0.f, 1.f - FMath::Abs(Up)});
		}
	}
	if (FireTime >= 0.f && Set.Fire)
	{
		FireTime += DeltaSeconds;
		if (FireTime < Set.Fire->GetPlayLength())
		{
			AdditiveSamples.Add({Set.Fire, FireTime, 1.f});
		}
		else
		{
			FireTime = -1.f;
		}
	}
	if (DryFireTime >= 0.f)
	{
		if (Set.DryFire != nullptr)
		{
			DryFireTime += DeltaSeconds;
			const float DryLen = FMath::Max(Set.DryFire->GetPlayLength(), 0.12f);
			if (DryFireTime < DryLen)
			{
				if (Set.DryFire->IsValidAdditive())
				{
					AdditiveSamples.Add({Set.DryFire, DryFireTime, 1.f});
				}
			}
			else
			{
				DryFireTime = -1.f;
			}
		}
		else
		{
			DryFireTime = -1.f;
		}
	}

	const FVector2D CurrentVelLocalCm = StrideVelocity * 100.0;
	BpGroundSpeedCmPerSec = static_cast<float>(CurrentVelLocalCm.Size());
	BpGroundDirectionDeg = FMath::RadiansToDegrees(Direction);
	BpOverlayName = OverlayToName(Bridge.LayerSpec.Overlay);
	bBpInSmartObjectSlot = Bridge.bInSmartObjectSlot;
	BpActiveSlotKind = Bridge.ActiveSlotKind;
	BpSeatHipTargetWorldCm = Bridge.SeatHipTargetWorldCm;
	bBpHasSeatHipTarget = Bridge.bHasSeatHipTarget;
	BpLeftHandIKWorldCm = Bridge.LeftHandIKWorldCm;
	BpRightHandIKWorldCm = Bridge.RightHandIKWorldCm;
	BpHandIKAlpha = FMath::Clamp(Bridge.HandIKAlpha, 0.0f, 1.0f);

	// AAA Upgrade 2A: Calibrated Two-Hand Left-Hand IK Pipeline (explicit showcase vs live Bridge tracking).
	// Preserves calibrated targets+rotations written directly by showcases/gameplay while keeping live
	// ASpaceCharacter / ASpaceNpc targets & alphas updating EVERY frame (never stuck at 0 or frozen on Frame 1!).
	const bool bExternalTargetModified = !LeftHandIKTargetWorld.Equals(LastBridgeSyncedLeftHandTargetWorld, 0.05);
	const bool bExternalAlphaModified = !FMath::IsNearlyEqual(LeftHandIKAlpha, LastBridgeSyncedLeftHandAlpha, 1.0e-4f);
	const bool bExternalCallerOwnsLeftHandIK = bExplicitLeftHandIKSetThisFrame
		|| (!bLastFrameUsedBridgeLeftHandIK && !LeftHandIKTargetWorld.IsNearlyZero(1.0))
		|| (bLastFrameUsedBridgeLeftHandIK && (bExternalTargetModified || bExternalAlphaModified));

	if (bFullySuppressWeaponForegripIK)
	{
		// Upper-Body Suppression Guard: reload (t <= 0.80) / equip / unequip strictly suppress LeftHandIKAlpha to 0.0f
		// so off-hand mag-swaps and holster reaches are never pulled back onto the weapon foregrip.
		// Over reload t in [0.80, 0.98], target tracking resumes and ForegripAllow smoothly blends 0.0 -> 1.0!
		LeftHandIKAlpha = 0.0f;
		BpWeaponForegripIKAlpha = 0.0f;
		BpLeftHandIKWeight = 0.0f;
		bLastFrameUsedBridgeLeftHandIK = false;
	}
	else if (bExternalCallerOwnsLeftHandIK)
	{
		bLastFrameUsedBridgeLeftHandIK = false;
		LeftHandIKAlpha = FMath::Clamp(LeftHandIKAlpha, 0.0f, 1.0f);
	}
	else
	{
		bLastFrameUsedBridgeLeftHandIK = true;
		const bool bHasBridgeTarget = !Bridge.LeftHandIKWorldCm.IsNearlyZero(1.0);
		const float BridgeHandAlpha = FMath::Clamp(Bridge.HandIKAlpha, 0.0f, 1.0f);
		const float BridgeForegripAlpha = FMath::Clamp(Bridge.WeaponForegripIKAlpha, 0.0f, 1.0f);
		if (bHasBridgeTarget)
		{
			LeftHandIKTargetWorld = Bridge.LeftHandIKWorldCm;
			LeftHandIKRotationWorld = FRotator::ZeroRotator;
			const float DerivedAlpha = FMath::Max3(
				BridgeHandAlpha,
				BridgeForegripAlpha,
				CachedCombatEval.bUseTwoHandGrip ? CachedCombatEval.LeftHandIKWeight : 0.0f);
			LeftHandIKAlpha = FMath::Clamp(DerivedAlpha, 0.0f, 1.0f);
		}
		else
		{
			LeftHandIKTargetWorld = FVector::ZeroVector;
			LeftHandIKRotationWorld = FRotator::ZeroRotator;
			LeftHandIKAlpha = (BridgeForegripAlpha > 0.05f) ? BridgeForegripAlpha : 0.0f;
		}
		LastBridgeSyncedLeftHandTargetWorld = LeftHandIKTargetWorld;
		LastBridgeSyncedLeftHandAlpha = LeftHandIKAlpha;
	}
	bExplicitLeftHandIKSetThisFrame = false;

	// Compute / maintain exact seated pelvis Z target (cm) for ALL seated Smart-Object props (including floor cushions,
	// dining/cafe chairs, diner booths, benches, and high barstools) so pelvis rests flush on seat_z + 8.5 cm!
	const bool bAnySeatedSmartSlot = Bridge.bInSmartObjectSlot
		&& (Bridge.bHasSeatHipTarget || IsSeatedSlotKind(Bridge.ActiveSlotKind));
	if (!bIsSeatedSlot && !bAnySeatedSmartSlot)
	{
		SeatPelvisOffsetZ = 0.0f;
		bHasTargetSeatedPelvisZ = false;
		TargetSeatedPelvisZCm = 0.0f;
		TargetSeatSurfaceZCm = 0.0f;
	}
	else if (!bShipErgonomicPoseActive && bAnySeatedSmartSlot && Bridge.bHasSeatHipTarget)
	{
		bHasTargetSeatedPelvisZ = false;
		if (const USkeletalMeshComponent* SeatSkelComp = Cast<USkeletalMeshComponent>(GetOuter()))
		{
			const FVector LocalSeatCm = SeatSkelComp->GetComponentTransform().InverseTransformPosition(Bridge.SeatHipTargetWorldCm);
			const bool bIsFloorCushionSlot = (Bridge.ActiveSlotKind == SpaceNpcSlotIds::SitFloorCushion());
			if (bIsFloorCushionSlot)
			{
				// Cross-legged desert cushion: pelvis sits ~10.0 cm above cushion surface.
				if (FMath::IsFinite(LocalSeatCm.Z) && LocalSeatCm.Z >= 4.0 && LocalSeatCm.Z <= 48.0)
				{
					TargetSeatSurfaceZCm = static_cast<float>(LocalSeatCm.Z);
					TargetSeatedPelvisZCm = FMath::Clamp(static_cast<float>(LocalSeatCm.Z + 10.0), 16.0f, 56.0f);
					bHasTargetSeatedPelvisZ = true;
					SeatPelvisOffsetZ = FMath::Clamp(TargetSeatedPelvisZCm - 26.0f, -14.0f, 18.0f);
				}
			}
			else if (FMath::IsFinite(LocalSeatCm.Z) && LocalSeatCm.Z >= 18.0 && LocalSeatCm.Z <= 95.0)
			{
				// Canonical m_med_nrw sit-bone thickness = 8.5 cm above seat cushion top.
				// Exact target pelvis Z handles low lounges (~41 cm), chairs/booths/benches (~46..52 cm),
				// and high cantina/noodle barstools (~68..78 cm) with +/- 1 cm precision!
				TargetSeatSurfaceZCm = static_cast<float>(LocalSeatCm.Z);
				TargetSeatedPelvisZCm = FMath::Clamp(static_cast<float>(LocalSeatCm.Z + 8.5), 32.0f, 94.0f);
				bHasTargetSeatedPelvisZ = true;
				SeatPelvisOffsetZ = FMath::Clamp(TargetSeatedPelvisZCm - 52.0f, -18.0f, 34.0f);
			}
		}
	}
	else
	{
		bHasTargetSeatedPelvisZ = false;
		SeatPelvisOffsetZ = FMath::Clamp(SeatPelvisOffsetZ, -30.0f, 35.0f);
	}
	BpLookAtWorldCm = Bridge.LookAtWorldCm;
	bBpHasLookAtTarget = Bridge.bHasLookAtTarget;
	if (bShipErgonomicPoseActive)
	{
		if (ShipErgonomicPose.bIsWorldSpace)
		{
			if (ShipErgonomicPose.LeftHandTarget.Weight > 0.01f)
			{
				BpLeftHandIKWorldCm = ShipErgonomicPose.LeftHandTarget.LocationCm;
				LeftHandIKTargetWorld = ShipErgonomicPose.LeftHandTarget.LocationCm;
				LeftHandIKRotationWorld = ShipErgonomicPose.LeftHandTarget.Rotation;
				LeftHandIKAlpha = FMath::Clamp(ShipErgonomicPose.LeftHandTarget.Weight, 0.0f, 1.0f);
			}
			if (ShipErgonomicPose.RightHandTarget.Weight > 0.01f)
			{
				BpRightHandIKWorldCm = ShipErgonomicPose.RightHandTarget.LocationCm;
			}
			BpHandIKAlpha = FMath::Clamp(
				FMath::Max(ShipErgonomicPose.LeftHandTarget.Weight, ShipErgonomicPose.RightHandTarget.Weight),
				0.0f,
				1.0f);
			if (!bIsPlayerControlled)
			{
				Bridge.LookAtWorldCm = ShipErgonomicPose.HeadLookTarget;
				Bridge.bHasLookAtTarget = true;
				BpLookAtWorldCm = ShipErgonomicPose.HeadLookTarget;
				bBpHasLookAtTarget = true;
			}
			else
			{
				// Player pilot head gaze tracks explicit cockpit freelook ONLY (zero autonomous look-around!).
				Bridge.bHasLookAtTarget = false;
				bBpHasLookAtTarget = false;
			}
		}
		else if (!bIsPlayerControlled)
		{
			BpLookAtWorldCm = ShipErgonomicPose.HeadLookTarget;
			bBpHasLookAtTarget = true;
		}
		else
		{
			Bridge.bHasLookAtTarget = false;
			bBpHasLookAtTarget = false;
		}
	}
	BpMoodName = FSpaceConversationDirector::MoodToName(Bridge.Mood);
	BpGestureName = GestureToName(Bridge.Gesture);
	bBpIsSpeaking = Bridge.bIsSpeaking;
	bBpEnableFootLock = Bridge.bMetaHumanPipelineActive
		&& Bridge.LayerSpec.bAllowFootLockIK
		&& !bInAir
		&& !TraversalSnapshot.bActive
		&& !bShipErgonomicPoseActive;

	// Resolve character-local Planet-Up tangent velocity cleanly whether driven by GroundVelocity
	// (ASpaceCharacter / ASpaceNpc), Bridge.DesiredGroundVelLocalCm (showcase-staged NPCs),
	// or live actor world velocity projected onto SafePlanetUp.
	FVector2D EffectiveVelLocalCm = CurrentVelLocalCm;
	if (EffectiveVelLocalCm.IsNearlyZero(1.0) && !Bridge.DesiredGroundVelLocalCm.IsNearlyZero(1.0))
	{
		EffectiveVelLocalCm = Bridge.DesiredGroundVelLocalCm;
	}
	else if (EffectiveVelLocalCm.IsNearlyZero(1.0) && !Bridge.bInSmartObjectSlot)
	{
		if (const USkeletalMeshComponent* VelSkelComp = Cast<USkeletalMeshComponent>(GetOuter()))
		{
			if (const AActor* VelOwnerActor = VelSkelComp->GetOwner())
			{
				const FVector WorldVelCm = VelOwnerActor->GetVelocity();
				if (!WorldVelCm.IsNearlyZero(1.0))
				{
					EffectiveVelLocalCm = ProjectVelocityToPlanetTangent(
						WorldVelCm, VelOwnerActor->GetActorForwardVector(), SafePlanetUp);
				}
			}
		}
	}

	const FVector2D EffectiveDesiredVelLocalCm = !Bridge.DesiredGroundVelLocalCm.IsNearlyZero(1.0)
		? Bridge.DesiredGroundVelLocalCm
		: EffectiveVelLocalCm;
	const float EffectiveCurrentSpeedCm = static_cast<float>(EffectiveVelLocalCm.Size());
	const float MotionMatchRoutingSpeedCm = FMath::Max(
		EffectiveCurrentSpeedCm,
		static_cast<float>(EffectiveDesiredVelLocalCm.Size()));

	BuildLocalTangentTrajectory(
		EffectiveVelLocalCm,
		EffectiveDesiredVelLocalCm,
		Bridge.FacingYawDeltaRad,
		BpTrajectoryPositionsCm,
		BpTrajectoryYawRad);

	// Update native UE 5.8 PoseSearch Motion Matching trajectory & routed database cache (zero per-frame disk I/O).
	CachedDesiredVelLocalCm = EffectiveDesiredVelLocalCm;
	CachedMotionMatchingTrajectory = BuildTangentTrajectory(
		CachedDesiredVelLocalCm,
		Bridge.FacingYawDeltaRad,
		EffectiveCurrentSpeedCm);

	ActiveMotionMatchingDatabase = nullptr;
	if (Bridge.bMetaHumanPipelineActive && !TraversalSnapshot.bActive && !bShipErgonomicPoseActive)
	{
		EnsureMotionMatchingDatabasesLoaded();
		const FString TargetDbPath = SelectMotionMatchingDatabasePath(Bridge, EffectiveStance, MotionMatchRoutingSpeedCm);
		if (!TargetDbPath.IsEmpty())
		{
			if (const TObjectPtr<UPoseSearchDatabase>* FoundDb = PoseSearchDatabases.Find(FName(*TargetDbPath)))
			{
				UPoseSearchDatabase* CandidateDb = FoundDb->Get();
				if (IsValid(CandidateDb) && IsValid(CandidateDb->Schema.Get()) && CandidateDb->GetNumAnimationAssets() > 0)
				{
					bool bIndexReady = true;
#if WITH_EDITOR
					bIndexReady = (UE::PoseSearch::FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(
						CandidateDb,
						UE::PoseSearch::ERequestAsyncBuildFlag::ContinueRequest)
						== UE::PoseSearch::EAsyncBuildIndexResult::Success);
#endif
					if (bIndexReady)
					{
						ActiveMotionMatchingDatabase = CandidateDb;
					}
				}
			}
		}
	}
	else
	{
		bBpMotionMatchingActive = false;
	}

	const float SafeLookDt = FMath::Clamp(DeltaSeconds, 0.0f, 0.05f);
	if (PilotProxy && !bIsPlayerControlled &&
		PilotProxy->ResidentSurvey.Support!=SpaceResidentStride::ESupport::Sweep)
	{
		// Valid current-pose geometry replaces both previous-frame sweeps.
		BpLeftFootOffsetCm=BpRightFootOffsetCm=0.f;
		LeftFootGroundNormalWorld=RightFootGroundNormalWorld=SafePlanetUp;
	}
	else { UpdatePlanetUpFootLockTraces(SafeLookDt, SafePlanetUp); }

	if (Bridge.bMetaHumanPipelineActive && bShipErgonomicPoseActive && !bIsPlayerControlled && !ShipErgonomicPose.bIsWorldSpace)
	{
		const FVector LocalGazeDelta = ShipErgonomicPose.HeadLookTarget - ShipErgonomicPose.HeadAnchorCm;
		if (!LocalGazeDelta.IsNearlyZero(1.0e-3))
		{
			const double HorizLocalCm = FMath::Sqrt(LocalGazeDelta.X * LocalGazeDelta.X + LocalGazeDelta.Y * LocalGazeDelta.Y);
			const float ShipYawRad = FMath::Clamp(
				static_cast<float>(FMath::Atan2(LocalGazeDelta.Y, LocalGazeDelta.X)),
				-MaxLookAtRad,
				MaxLookAtRad);
			const float ShipPitchRad = FMath::Clamp(
				static_cast<float>(FMath::Atan2(LocalGazeDelta.Z, FMath::Max(HorizLocalCm, 1.0))),
				-MaxLookAtRad,
				MaxLookAtRad);
			DampedLookYawRad = FMath::FInterpTo(DampedLookYawRad, ShipYawRad, SafeLookDt, 6.0f);
			DampedLookPitchRad = FMath::FInterpTo(DampedLookPitchRad, ShipPitchRad, SafeLookDt, 6.0f);
		}
	}
	else if (Bridge.bMetaHumanPipelineActive && Bridge.bHasLookAtTarget)
	{
		const USkeletalMeshComponent* OwnerSkelComp = Cast<USkeletalMeshComponent>(GetOuter());
		if (const AActor* OwnerActor = OwnerSkelComp ? OwnerSkelComp->GetOwner() : nullptr)
		{
			float TargetYawRad = 0.0f;
			float TargetPitchRad = 0.0f;
			FVector Origin = OwnerActor->GetActorLocation();
			FVector Front = OwnerActor->GetActorForwardVector();
			if (Bridge.Attention > 0.f && OwnerSkelComp->GetBoneIndex(TEXT("head")) != INDEX_NONE)
			{
				const FVector Skull = OwnerSkelComp->GetSocketLocation(TEXT("head"));
				const double Height = (Skull-Origin).Dot(SafePlanetUp);
				if (!Skull.ContainsNaN() && Height > -44. && Height < 128. &&
					FVector::DistSquared(Skull,Origin) < 146.*146.)
				{
					// ComputeClampedLookAtAngles adds 68 cm for a standing
					// capsule. Cancel that offset for a sampled seated skull.
					Front = OwnerSkelComp->GetRightVector();
					Origin = Skull - SafePlanetUp * 64.;
				}
			}
			ComputeClampedLookAtAngles(
				Origin,
				Front,
				SafePlanetUp,
				Bridge.LookAtWorldCm,
				TargetYawRad,
				TargetPitchRad);
			DampedLookYawRad = FMath::FInterpTo(DampedLookYawRad, TargetYawRad, SafeLookDt, 6.0f);
			DampedLookPitchRad = FMath::FInterpTo(DampedLookPitchRad, TargetPitchRad, SafeLookDt, 6.0f);
		}
	}
	else
	{
		const float FallbackYaw = FMath::Clamp(HeadYawRad, -MaxLookAtRad, MaxLookAtRad);
		const float FallbackPitch = FMath::Clamp(HeadPitchRad, -MaxLookAtRad, MaxLookAtRad);
		DampedLookYawRad = FMath::FInterpTo(DampedLookYawRad, FallbackYaw, SafeLookDt, 6.0f);
		DampedLookPitchRad = FMath::FInterpTo(DampedLookPitchRad, FallbackPitch, SafeLookDt, 6.0f);
	}
	if (bPilotPosture)
	{
		auto& Proxy=GetProxyOnGameThread<FSpaceAnimProxy>();
		Proxy.PublishPilotPose(*this);
		Proxy.SmartParams.bBlendingGaits=true;
	}
	else if (PilotProxy) { PilotProxy->PublishPilotPose(*this); }
	else if ((bShipErgonomicPoseActive && PilotChair.bPassenger) || (Bench.Active && Bridge.bInSmartObjectSlot))
	{
		// Match the current chair clock and look target even when the
		// previous frame was still walking down the aisle.
		GetProxyOnGameThread<FSpaceAnimProxy>().PublishPilotPose(*this);
	}
}
