// The minds of the people of the game, on their own feet in the world: who they would fight and
// who they would run from, what they see and hear, how they fight (from cover, in bursts, with
// what they carry and while it lasts, falling back when hurt), how they look for someone they
// have lost and run from what they cannot fight, and how the player's own people follow them.
//
// What they do with a quiet day is in SpaceNpcLife.cpp; what the crew do aboard is in SpaceSite.cpp.

#include "SpaceBodyStairs.h"
#include "SpaceTread.h"
#include "SpaceBodySteps.h"
#include "SpaceSite.h"
#include "SpaceWalks.h"
#include "SpaceFallComponent.h"
#include "SpaceBenchWorld.h"
#include "SpaceDailyLife.h"
#include "SpaceDailyStreet.h"
#include "SpaceDayTrip.h"
#include "SpaceTernHouse.h"
#include "SpaceRainHouse.h"
#include "SpaceSaffronStairs.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PlanetActor.h"
#include "PlanetUnreal.h"
#include "SpaceAnimInstance.h"
#include "SpaceBattle.h"
#include "SpaceCharacter.h"
#include "SpaceCoverMind.h"
#include "SpaceCoverSystem.h"
#include "SpaceDownedPose.h"
#include "SpaceFightActs.h"
#include "SpaceFightCharge.h"
#include "SpaceFightCost.h"
#include "SpaceFightDown.h"
#include "SpaceFightSling.h"
#include "SpaceFightWhy.h"
#include "SpaceTraversalSystem.h"
#include "SpaceGameMode.h"
#include "SpaceMetaHuman.h"
#include "SpaceSpokenFaces.h"
#include "SpaceNpcLivingDirector.h"
#include "SpaceShip.h"

namespace SpaceNpcSystemsBridge
{
	void ReleaseDivisionCoverForNpc(const ASpaceNpc* Npc, bool bRemoveState);
	void NotifyGunfireThreat(const UWorld* World, const FVector& ThreatWorldCm, float AlertRadiusM, float Severity01);
	void UnregisterLivingNpc(const UWorld* World, int32 NpcId);
	bool ApplyLivingDirectorToAnimBridge(const UWorld* World, int32 NpcId, FSpaceNpcAnimBridgeState& InOutBridge);
	bool QueryAndTickLivingAlert(const UWorld* World, double LocalSolarHour, int32 NpcId, FSpaceCivilianAlertRecord& OutAlert);
}

namespace SpaceSquadTacticsDetail
{
#ifndef SPACE_SQUAD_TACTICS_DETAIL_TYPES_DEFINED
#define SPACE_SQUAD_TACTICS_DETAIL_TYPES_DEFINED
	constexpr double FlankMinAngleDeg = 35.0;
	constexpr double FlankMaxAngleDeg = 85.0;
	constexpr double FlankedCoverCompromiseDot = 0.15;
	constexpr double CoverReclaimHysteresisSec = 1.8;
	constexpr double CqcCloseTransitionRangeCm = 240.0;
	constexpr double CqcExitHysteresisRangeCm = 280.0;
	constexpr double HeavyIncomingFireHoldSec = 1.6;
	constexpr double BoundingSprintSpeedCm = 320.0;

	enum class ESquadCombatRole : uint8
	{
		Pointman = 0,
		Suppressor = 1,
		Flanker = 2,
	};

	enum class ECombatCadencePhase : uint8
	{
		HoldingCover = 0,
		BoundingToCover = 1,
		PeekingBurst = 2,
		ReloadingInCover = 3,
		CloseQuartersCqc = 4,
	};

	struct FSquadFighterDesc
	{
		int32 FighterId = INDEX_NONE;
		FVector PositionCm = FVector::ZeroVector;
		double DistToThreatCm = 0.0;
		double HealthShare = 1.0;
		bool bHasLongGun = true;
	};

	struct FSquadRoleAssignment
	{
		int32 FighterId = INDEX_NONE;
		ESquadCombatRole Role = ESquadCombatRole::Pointman;
		int32 FlankSideSign = 1;
	};

	struct FCombatCadenceInput
	{
		ESquadCombatRole Role = ESquadCombatRole::Pointman;
		double DistToThreatCm = 1200.0;
		bool bHasCover = false;
		bool bCoverLow = false;
		bool bAtCoverSpot = false;
		bool bPeekWindowOpen = false;
		bool bReloading = false;
		bool bHealing = false;
		bool bUnderHeavyIncomingFire = false;
		bool bWasInCqc = false;
		double MoveSpeedCmPerSec = 0.0;
	};

	struct FCombatCadenceResult
	{
		ECombatCadencePhase Phase = ECombatCadencePhase::HoldingCover;
		ESpaceNpcArmedState DesiredArmedState = ESpaceNpcArmedState::RifleAiming;
		ESpaceNpcCoverState DesiredCoverState = ESpaceNpcCoverState::None;
		bool bEnterCqc = false;
		bool bShouldPeek = false;
		bool bShouldDuckInCover = false;
		bool bUseJogSprintDb = false;
		double DesiredMoveSpeedCm = 0.0;
		FName DesiredMontageSlot = NAME_None;
	};
#endif

	const TCHAR* SquadRoleName(ESquadCombatRole InRole);
	double ComputeFlankAngleOffThreatForwardDeg(
		const FVector& CandidatePosWorldCm,
		const FVector& ThreatWorldCm,
		const FVector& ThreatForwardWorld,
		const FVector& PlanetUpWorld);
	FVector ComputeFlankAnchorWorldCm(
		const FVector& ThreatWorldCm,
		const FVector& ThreatForwardWorld,
		const FVector& FighterWorldCm,
		const FVector& PlanetUpWorld,
		int32 FlankSideSign,
		double TargetAngleDeg,
		double DesiredRadiusCm);
	void AssignSquadRoles(
		const TArray<FSquadFighterDesc>& Allies,
		const FVector& ThreatPosCm,
		const FVector& ThreatForwardWorld,
		const FVector& PlanetUpWorld,
		TArray<FSquadRoleAssignment>& OutAssignments);
	bool IsCoverCompromisedByThreat(
		const FVector& CoverStandWorldCm,
		const FVector& CoverProtectionDirWorld,
		const FVector& ThreatWorldCm,
		const FVector& PlanetUpWorld,
		double& OutProtectionDot);
	bool ShouldReleaseAndReclaimCover(
		const FVector& CoverStandWorldCm,
		const FVector& CoverProtectionDirWorld,
		const FVector& ThreatWorldCm,
		const FVector& PlanetUpWorld,
		double SecondsSinceLastCoverClaim,
		double& OutProtectionDot);
	bool ClaimRoleAwareTacticalCover(
		FSpaceSmartObjectRegistry& Registry,
		ESquadCombatRole Role,
		int32 FlankSideSign,
		const FVector& FighterWorldCm,
		const FVector& ThreatWorldCm,
		const FVector& ThreatForwardWorld,
		const FVector& PlanetUpWorld,
		float MaxRadiusM,
		int32 ClaimantId,
		FSpaceSmartObjectClaim& OutClaim,
		FVector& OutPeekWorldCm,
		uint8& OutPeekMode);
	FCombatCadenceResult EvaluateCombatCadence(const FCombatCadenceInput& In);
}

namespace
{
	constexpr double WalkCm = 135.0;
	constexpr double TrotCm = 250.0;
	constexpr double RunCm = 410.0;
	constexpr double EyeCm = 68.0;       // above the middle of them
	constexpr double ChestCm = 30.0;
	constexpr double CrouchDropCm = 42.0;
	constexpr double BenchDropCm = 42.0;

	// Phase B VS2/VS3 Tactical Cover, Squad Roles & Close-Quarters Gun-Combat constants
	constexpr double TacticalCoverSearchRadiusM = 18.0;
	constexpr double CqcEngageRangeCm = SpaceSquadTacticsDetail::CqcCloseTransitionRangeCm; // < 2.4 m close-quarters sidearm / backpedal threshold
	constexpr double CloseQuartersRepositionSpeedCm = 165.0; // Tactical backpedal / sidestep speed when enemy rushes inside 2.4 m

	struct FNpcCombatRuntimeState
	{
		uint8 PreferredCoverPeekMode = 0u;      // 0=Hidden, 1=PopUp, 2=LeanLeft, 3=LeanRight
		FVector CoverNormalWorld = FVector::ZeroVector;
		FVector CoverPeekWorldCm = FVector::ZeroVector;
		uint32 RecoilPulseId = 0u;
		uint32 MeleeActionId = 0u;
		int32 MeleeComboIndex = 0;              // 0=Jab_L, 1=Cross_R, 2=Hook_R, 3=BlockGuard, 4=SlipDodge
		double MeleeCooldownSec = 0.0;
		double MeleeActiveSec = 0.0;
		FName ActiveCombatMontageSlot = NAME_None;
		bool bInHandToHandCqc = false;
		FVector StoodAt = FVector::ZeroVector;  // where the floor was under them the frame before
		double StepOffCm = 0.;                  // how much of a kerb the body has still to go up or down
		FVector WentBy = FVector::ZeroVector, WentTo = FVector::ZeroVector; // the last step along a route, and the point it was for
		FVector JamFrom = FVector::ZeroVector;  // where they were when their steps were last counted up
		double JamPath = 0., JamFor = 0., JamRest = 0., JamLast = 0.; // steps since then, for how long; and how long they leave it be
		uint64 JamFrame = 0;

		// Phase B VS3 coordinated squad role, flanked-cover hysteresis & cadence tracking
		SpaceSquadTacticsDetail::ESquadCombatRole AssignedRole = SpaceSquadTacticsDetail::ESquadCombatRole::Pointman;
		int32 AssignedFlankSide = 1;
		SpaceSquadTacticsDetail::ECombatCadencePhase CadencePhase = SpaceSquadTacticsDetail::ECombatCadencePhase::HoldingCover;
		double TimeSinceLastCoverClaimSec = 10.0;
		double FlankReboundCooldownSec = 0.0;
		double LastObservedHealth = -1.0;
		double RecentDamageAccum = 0.0;
		double HeavyIncomingFireSec = 0.0;
		bool bBoundingToCover = false;
		bool bUseJogSprintDb = false;

		// Gun Combat Expansion: holster/unholster transitions, close-quarters sidearm & directional hit-reacts
		bool bWasWeaponDrawn = false;
		bool bMet = false;
		bool bWasPistolDrawn = false;
		bool bCloseQuartersSidearm = false;
		bool bTooClose = false; // somebody is right in front of them, and what is in their hands stays there
		bool bPendingEquipAfterHolster = false;
		double HolsterTimerSec = 0.0;
		double HolsterDurationSec = 0.45;
		double EquipTimerSec = 0.0;
		double EquipDurationSec = 0.65;
		int32 HitReactPulseId = 0;
		FVector HitReactDirLocal = FVector(1.0, 0.0, 0.0);
		int32 HitReactSeverity = 0;

		// Tom Clancy's The Division tactical cover controller & live USpaceCoverSubsystem sync
		FSpaceDivisionCoverController DivisionCover;
		FSpaceCoverAnimSnapshot LastDivisionSnapshot;
		int32 DivisionOccupantId = INDEX_NONE;
		TWeakObjectPtr<USpaceCoverSubsystem> DivisionCoverSubsystem;
		double NextWorldCoverProbeSec = 0.0;
		bool bDivisionCoverActive = false;

		FSpaceCoverMind Cover; // the fight from behind things (SpaceCoverFight.inl)
		FSpaceFightActs Acts;  // and the rest of it (SpaceFightActs.inl)
	};

	bool OwnCoverFight()
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorCoverFight"));
		return !bPrior;
	}

	bool FightActsOn()
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorFightActs"));
		return !bPrior && OwnCoverFight();
	}

	bool IsCombatShowcaseMode()
	{
		return FParse::Param(FCommandLine::Get(), TEXT("PlanetCombatShowcase"));
	}

	void ReleaseDivisionCoverState(FNpcCombatRuntimeState& StateRef, UWorld* FallbackWorld = nullptr)
	{
		USpaceCoverSubsystem* CoverSub = StateRef.DivisionCoverSubsystem.Get();
		if (CoverSub == nullptr && FallbackWorld != nullptr)
		{
			CoverSub = FallbackWorld->GetSubsystem<USpaceCoverSubsystem>();
		}
		if (CoverSub != nullptr)
		{
			FSpaceCoverQuery& CoverQuery = CoverSub->GetCoverQuery();
			StateRef.DivisionCover.Reset(&CoverQuery, StateRef.DivisionOccupantId);
			if (StateRef.DivisionOccupantId != INDEX_NONE)
			{
				CoverQuery.ReleaseAllSlotsForOccupant(StateRef.DivisionOccupantId);
			}
		}
		else
		{
			StateRef.DivisionCover.Reset(nullptr, StateRef.DivisionOccupantId);
		}
		StateRef.LastDivisionSnapshot = FSpaceCoverAnimSnapshot();
		StateRef.bDivisionCoverActive = false;
		StateRef.DivisionCoverSubsystem.Reset();
	}

	void MirrorSmartCoverClaimIntoSubsystem(
		FSpaceCoverQuery& CoverQuery,
		const FSpaceSmartObjectClaim& SmartClaim,
		const FVector& PlanetUpVec)
	{
		if (!SmartClaim.IsValid() || (SmartClaim.SlotKindMask & ESpaceSmartSlotKind::CoverAny) == 0u)
		{
			return;
		}
		const FVector SafeUpDir = PlanetUpVec.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		const FVector WallNormalFlat = FSpaceCoverQuery::ProjectOntoTangentPlane(SmartClaim.FacingWorld, SafeUpDir)
			.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
		if (WallNormalFlat.IsNearlyZero())
		{
			return;
		}
		const FVector SurfaceMidCm = SmartClaim.EntryStandWorldCm
			+ WallNormalFlat * static_cast<double>(SpaceCoverConstants::CoverBackOffsetCm);
		if (CoverQuery.HasNearbyEquivalentEdge(SurfaceMidCm, WallNormalFlat, 75.0f, 0.82f))
		{
			return;
		}
		const bool bClaimIsLow = (SmartClaim.SlotKindMask & ESpaceSmartSlotKind::CombatCoverLow) != 0u;
		const float HeightCm = (SmartClaim.EffectiveCoverHeightM > 0.5f)
			? (SmartClaim.EffectiveCoverHeightM * 100.0f)
			: (bClaimIsLow ? 108.0f : 195.0f);
		const double HalfWidthCm = static_cast<double>(
			FMath::Clamp((SmartClaim.CoverWidthM > 0.4f ? SmartClaim.CoverWidthM * 50.0f : 80.0f), 30.0f, 220.0f));
		const FVector EdgeRightVec = FVector::CrossProduct(SafeUpDir, WallNormalFlat)
			.GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);
		const FVector EdgeStartCm = SurfaceMidCm - EdgeRightVec * HalfWidthCm;
		const FVector EdgeEndCm = SurfaceMidCm + EdgeRightVec * HalfWidthCm;
		const bool bLeftOpen = SmartClaim.bAllowLeftPeek || bClaimIsLow;
		const bool bRightOpen = SmartClaim.bAllowRightPeek || bClaimIsLow;
		const bool bVaultable = bClaimIsLow && SmartClaim.bAllowPopupFire;

		CoverQuery.RegisterCoverEdge(
			EdgeStartCm,
			EdgeEndCm,
			WallNormalFlat,
			HeightCm,
			bLeftOpen,
			bRightOpen,
			bVaultable,
			FName(*SmartClaim.PartId),
			SmartClaim.SiteKey,
			SmartClaim.BuildingId,
			SafeUpDir,
			/*bDynamicProbe=*/false);
	}

	// (Each on its own: one person is often looking at another's while theirs is held, and a map that grows moves what is in it.)
	using FNpcCombatStates = TMap<TWeakObjectPtr<const ASpaceNpc>, TUniquePtr<FNpcCombatRuntimeState>>;
	FNpcCombatStates& NpcCombatStates()
	{
		static FNpcCombatStates States;
		return States;
	}

	FNpcCombatRuntimeState& GetNpcCombatState(const ASpaceNpc* Npc)
	{
		FNpcCombatStates& States = NpcCombatStates();
		if (States.Num() > 128)
		{
			for (auto It = States.CreateIterator(); It; ++It)
			{
				if (!It.Key().IsValid())
				{
					ReleaseDivisionCoverState(*It.Value());
					It.RemoveCurrent();
				}
			}
		}
		TUniquePtr<FNpcCombatRuntimeState>& Each = States.FindOrAdd(TWeakObjectPtr<const ASpaceNpc>(Npc));
		if (!Each) { Each = MakeUnique<FNpcCombatRuntimeState>(); }
		return *Each;
	}

	FNpcCombatRuntimeState* HeldNpcCombatState(const ASpaceNpc* Npc)
	{
		const TUniquePtr<FNpcCombatRuntimeState>* Each = NpcCombatStates().Find(TWeakObjectPtr<const ASpaceNpc>(Npc));
		return Each ? Each->Get() : nullptr;
	}

	const FNpcCombatRuntimeState* FindNpcCombatState(const ASpaceNpc* Npc) { return HeldNpcCombatState(Npc); }

	void ResetNpcCombatCoverAndCqc(const ASpaceNpc* Npc)
	{
		if (FNpcCombatRuntimeState* StatePtr = HeldNpcCombatState(Npc))
		{
			ReleaseDivisionCoverState(*StatePtr, Npc ? Npc->GetWorld() : nullptr);
			StatePtr->PreferredCoverPeekMode = 0u;
			StatePtr->CoverNormalWorld = FVector::ZeroVector;
			StatePtr->CoverPeekWorldCm = FVector::ZeroVector;
			StatePtr->bInHandToHandCqc = false;
			StatePtr->MeleeActiveSec = 0.0;
			StatePtr->ActiveCombatMontageSlot = NAME_None;
			StatePtr->AssignedRole = SpaceSquadTacticsDetail::ESquadCombatRole::Pointman;
			StatePtr->CadencePhase = SpaceSquadTacticsDetail::ECombatCadencePhase::HoldingCover;
			StatePtr->TimeSinceLastCoverClaimSec = 10.0;
			StatePtr->FlankReboundCooldownSec = 0.0;
			StatePtr->RecentDamageAccum = 0.0;
			StatePtr->HeavyIncomingFireSec = 0.0;
			StatePtr->bBoundingToCover = false;
			StatePtr->bUseJogSprintDb = false;
			StatePtr->bCloseQuartersSidearm = false;
			StatePtr->bTooClose = false;
		}
	}

	void RecordNpcHitReact(
		FNpcCombatRuntimeState& InState,
		const double InDamageTaken,
		const FVector& InNpcLocCm,
		const FVector& InNpcFacing,
		const FVector& InNpcUp,
		const FVector& InThreatWorldCm,
		const bool bHasThreatLoc)
	{
		const FVector SafeUpVec = InNpcUp.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		const FVector SafeFwdVec = (InNpcFacing - SafeUpVec * FVector::DotProduct(InNpcFacing, SafeUpVec))
			.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
		const FVector SafeRightVec = FVector::CrossProduct(SafeUpVec, SafeFwdVec).GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);

		FVector LocalHitDir(1.0, 0.0, 0.0);
		if (bHasThreatLoc)
		{
			const FVector ToSource = (InThreatWorldCm - InNpcLocCm).GetSafeNormal();
			if (!ToSource.IsNearlyZero())
			{
				LocalHitDir = FVector(
					FVector::DotProduct(ToSource, SafeFwdVec),
					FVector::DotProduct(ToSource, SafeRightVec),
					FVector::DotProduct(ToSource, SafeUpVec));
				if (LocalHitDir.IsNearlyZero(1.0e-4))
				{
					LocalHitDir = FVector(1.0, 0.0, 0.0);
				}
				else
				{
					LocalHitDir.Normalize();
				}
			}
		}

		++InState.HitReactPulseId;
		InState.HitReactDirLocal = LocalHitDir;
		InState.HitReactSeverity = (InDamageTaken >= 24.0) ? 2 : ((InDamageTaken >= 12.0) ? 1 : 0);
	}

	void ClearNpcCombatState(const ASpaceNpc* Npc)
	{
		if (FNpcCombatRuntimeState* StatePtr = HeldNpcCombatState(Npc))
		{
			ReleaseDivisionCoverState(*StatePtr, Npc ? Npc->GetWorld() : nullptr);
		}
		NpcCombatStates().Remove(TWeakObjectPtr<const ASpaceNpc>(Npc));
	}

	int32 AllocateCombatSmartClaimantId()
	{
		static int32 GNextCombatClaimantId = 500000;
		const int32 AssignedId = GNextCombatClaimantId++;
		if (GNextCombatClaimantId <= 0)
		{
			GNextCombatClaimantId = 500000;
		}
		return AssignedId;
	}

	/** The player's own character (who is not the pawn being steered while they fly a ship). */
	ASpaceCharacter* PlayerOf(const UWorld* World)
	{
		const ASpaceGameMode* Game = World ? World->GetAuthGameMode<ASpaceGameMode>() : nullptr;
		return Game ? Game->PlayerCharacter() : nullptr;
	}

	/** Everyone there is, found once a frame: what a line of sight looks past. */
	const TArray<AActor*>& Everyone(UWorld* World)
	{
		static TArray<AActor*> All;
		static uint64 Frame = 0;
		static TWeakObjectPtr<UWorld> For;
		if (Frame != GFrameCounter || For.Get() != World)
		{
			Frame = GFrameCounter;
			For = World;
			All.Reset();
			for (TActorIterator<ASpaceNpc> It(World); It; ++It)
			{
				All.Add(*It);
			}
			if (ASpaceCharacter* Player = PlayerOf(World))
			{
				All.Add(Player);
			}
		}
		return All;
	}

	// Floor and capsule probes ask about scenery. Both the visitor and
	// residents have Pawn capsules. Filtering that channel at the query
	// avoids passing a list of every person on every planet to each probe.
	// Jostle still resolves people, including cross-traffic at doors.
	/** Nobody stands on somebody else, on what somebody carries, or on a thing smaller than a crate that can be moved. (-PriorFloor) */
	bool NoFloor(const FHitResult& Hit)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorFloor"));
		const UPrimitiveComponent* Part = Hit.GetComponent();
		if (bPrior || !Part) { return false; }
		if (Cast<APawn>(Part->GetOwner()) && !Cast<ASpaceShip>(Part->GetOwner())) { return true; }
		if (Cast<ASpaceNpc>(Part->GetOwner()) || Part->IsSimulatingPhysics()) { return true; }
		const FVector Half = Part->Bounds.BoxExtent;
		return Part->Mobility == EComponentMobility::Movable && !Cast<ASpaceShip>(Part->GetOwner()) && Half.GetMax() < 62.;
	}

	/** Something laid out to be walked on (paving, a boardwalk, a pad), and no chair or crate: wide, long, and no higher than a step up. */
	bool Slab(const FHitResult& Hit)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorEdgeFloor"));
		const UStaticMeshComponent* Part = Cast<UStaticMeshComponent>(Hit.GetComponent());
		if (bPrior || !Part || !Part->GetStaticMesh()) { return false; }
		FTransform Own = Part->GetComponentTransform();
		// (Laid by the dozen, each piece has a size of its own.)
		const UInstancedStaticMeshComponent* Many = Cast<UInstancedStaticMeshComponent>(Part);
		if (FTransform One; Many && Many->GetInstanceTransform(Hit.Item, One, true)) { Own = One; }
		const FBoxSphereBounds Bounds = Part->GetStaticMesh()->GetBounds();
		const FVector Size = Own.GetScale3D().GetAbs(), Big = Bounds.BoxExtent*2.*Size;
		// How deep it goes says nothing: a road on a retaining wall three metres high was no paving, and at its edge they stood in it to the shins.
		// What stands up from where they tread does.
		static const bool bPriorDeep = FParse::Param(FCommandLine::Get(), TEXT("PriorDeepPaving"));
		const double Over = bPriorDeep ? Big.Z : FMath::Min(Big.Z, (Bounds.Origin.Z+Bounds.BoxExtent.Z-Own.InverseTransformPosition(Hit.ImpactPoint).Z)*Size.Z);
		return FMath::Min(Big.X, Big.Y) > 150. && FMath::Max(Big.X, Big.Y) > 600. && Over < 130.;
	}

	const FCollisionResponseParams& WalkableSurfaces(UWorld* World, FCollisionQueryParams& Query)
	{
		static const bool bEnumerate = FParse::Param(FCommandLine::Get(), TEXT("EnumerateWalkers"));
		if (bEnumerate)
		{
			Query.AddIgnoredActors(Everyone(World));
			return FCollisionResponseParams::DefaultResponseParam;
		}
		static const FCollisionResponseParams Surfaces = []()
		{
			FCollisionResponseParams Response;
			Response.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore);
			return Response;
		}();
		return Surfaces;
	}

	/** Steps nobody has listed: found under the feet wherever they are built. Until then only three houses had any, and in all others people waded through the flight on the ground beneath it. (-PriorTreads) */
	bool FeelsTreads()
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorTreads"));
		return !bPrior;
	}

	/** How high the floor is at a point, over its own height; false where there is none within a short step either way. */
	bool TreadAt(const UWorld& World, const FVector& AtCm, const FVector& Up, const FCollisionQueryParams& Query, const FCollisionResponseParams& Surfaces, double& OutZ)
	{
		FHitResult Hit;
		if (!World.LineTraceSingleByChannel(Hit, AtCm+Up*72., AtCm-Up*72., ECC_Visibility, Query, Surfaces) || Hit.bStartPenetrating || (Hit.ImpactNormal | Up) < .65) { return false; }
		OutZ = (Hit.ImpactPoint-AtCm) | Up;
		return true;
	}

	bool WalkingFlight(const ASpaceSite* Site, const FVector& FootCm, bool bTreadsOnly=false)
	{
		if (!Site) { return false; }
		const auto* Halls=Site->TernHouse();
		const auto* Guild=Site->RainHouse();
		if ((Halls && Halls->Passage(*Site,FootCm,bTreadsOnly))
			|| (Guild && Guild->Passage(*Site,FootCm,bTreadsOnly))) { return true; }
		if (!Site->SaffronRun()) { return false; }
		const auto P=Site->GetActorTransform().InverseTransformPositionNoScale(FootCm)*.01;
		return SpaceSaffron::OnFlight({P.X,-P.Y,P.Z});
	}

	/** Down on their haunches: the legs folded under, the rest of them as it was. */
	FSpaceRidePose CrouchPose(const double Down)
	{
		FSpaceRidePose Pose;
		Pose.bLegsOnly = true;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const double Left = Side == 0 ? 1.0 : -1.0;
			Pose.Knee[Side] = FVector(Left * 17.0, 37.0, Down + 46.0);
			Pose.Ankle[Side] = FVector(Left * 14.0, 4.0, Down + 9.0);
		}
		return Pose;
	}

	/** Sat on a bench or a stool, hands on the knees. */
	FSpaceRidePose BenchPose(const double Down)
	{
		FSpaceRidePose Pose;
		Pose.LeanDeg = 4.f;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const double Left = Side == 0 ? 1.0 : -1.0;
			Pose.Knee[Side] = FVector(Left * 12.0, 42.0, Down + 51.0);
			Pose.Ankle[Side] = FVector(Left * 12.0, 47.0, Down + 9.0);
			Pose.Elbow[Side] = FVector(Left * 24.0, 6.0, Down + 78.0);
			Pose.Wrist[Side] = FVector(Left * 14.0, 30.0, Down + 62.0);
		}
		return Pose;
	}
}

namespace SpaceNpcSystemsBridge
{
	void ReleaseDivisionCoverForNpc(const ASpaceNpc* Npc, const bool bRemoveState)
	{
		if (Npc == nullptr)
		{
			return;
		}
		if (FNpcCombatRuntimeState* StatePtr = HeldNpcCombatState(Npc))
		{
			ReleaseDivisionCoverState(*StatePtr, Npc->GetWorld());
		}
		if (bRemoveState)
		{
			NpcCombatStates().Remove(TWeakObjectPtr<const ASpaceNpc>(Npc));
		}
	}
}

double ASpaceNpc::Chance()
{
	Dice ^= Dice << 13;
	Dice ^= Dice >> 17;
	Dice ^= Dice << 5;
	return (Dice % 100000) / 100000.0;
}

int32 ASpaceNpc::Side() const
{
	return SideCache;
}

bool ASpaceNpc::IsFoeOf(const AActor* Other) const
{
	const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	if (!Game || !Other || Other == this || IsDead())
	{
		return false;
	}
	const FSpaceFactions& Politics = Game->Politics();
	const int32 Mine = Side();
	if (const ASpaceNpc* Npc = Cast<ASpaceNpc>(Other))
	{
		const int32 Theirs = Npc->Side();
		// (Nobody fights someone down or who has given up; nor do they fight on.)
		if (Npc->IsDead() || Npc->bAway || Npc->IsOutOfIt() || IsOutOfIt() || Mine < 0 || Theirs < 0 || Mine == Theirs)
		{
			return false;
		}
		// The player's own people fight whoever would fight the player, and the other way about.
		const ASpaceCharacter* Player = PlayerOf(GetWorld());
		if (Mine == PlayerSide)
		{
			return Npc->bBoarder || (Npc->bFighter && Npc->IsFoeOf(Player));
		}
		if (Theirs == PlayerSide)
		{
			return bBoarder || (bFighter && IsFoeOf(Player));
		}
		// Those of factions at odds: the ones who carry arms for them.
		return bFighter && Npc->bFighter && Politics.AtOdds(static_cast<ESpaceFaction>(Mine), static_cast<ESpaceFaction>(Theirs));
	}
	if (const ASpaceCharacter* Player = Cast<ASpaceCharacter>(Other))
	{
		if (Player->IsDown() || Mine == PlayerSide || Mine < 0)
		{
			return false;
		}
		if (bBoarder)
		{
			return true;
		}
		if (!bFighter)
		{
			return false;
		}
		// Their faction wants the player dead, or the player has just shot someone here, or them.
		return Politics.AttacksOnSight(static_cast<ESpaceFaction>(Mine)) || (Home >= 0 && Game->IsAlarmed(Home)) || Grudge > 0.0;
	}
	return false;
}

void ASpaceNpc::ReadWeapon()
{
	// (With the sidearm out, what they carry besides is on their back, and comes back with all it had.)
	if (const FNpcCombatRuntimeState* Fights = FindNpcCombatState(this); Fights && Fights->Acts.bSideOut) { return; }
	// (What they threw down lies there. Looking in their pack put it back in the hand they had behind their head.)
	if (static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorYieldGun")); !bPrior && bSurrendered && FightActsOn() && Acts().bArmsDown) { GunBite = 0.; return; }
	const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	const FSpacePerson* Who = Game ? Game->Politics().Person(PersonId) : nullptr;
	GunBite = 0.0;
	if (Who)
	{
		const int32 Held = Who->Pack.Best(ESpaceItemKind::Weapon);
		if (Held >= 0)
		{
			const FSpaceItemType& Type = SpaceItems::Type(Who->Pack.Stacks()[Held].Type);
			const bool bLong = Type.Id.Contains(TEXT("rifle"));
			GunBite = 11.0 * Type.Power / 16.0 * (0.7 + 0.3 * Who->Pack.Stacks()[Held].Condition);
			GunEvery = bLong ? 0.14 : 0.36;
			GunBurst = bLong ? 3 : 1;
			GunMag = bLong ? 30 : 12;
			GunReach = bLong ? 13000.0 : 5500.0;
		}
		Skill = FMath::Max(Skill, Who->Rank);
	}
	else if (bFighter)
	{
		// Nobody in particular (a raider met in the field): a rifle and what they stand up in.
		GunBite = 11.0;
		GunEvery = 0.14;
		GunBurst = 3;
		GunMag = 30;
		GunReach = 13000.0;
	}
	if (Mag <= 0 && ReloadFor <= 0.0)
	{
		Mag = GunMag;
	}
}

bool ASpaceNpc::PrepareRoutineProp(const FName PropId)
{
	// A shift can change while the resident is walking to a slot, or the
	// same actor can trade its street mesh for a fitted rig. Poll the current
	// request on the pose tick, so late completions cannot attach old props.
	if (RoutinePropId != PropId)
	{
		RoutinePropRequest.Reset();
		RoutinePropId = PropId;
		static const bool bSync = FParse::Param(FCommandLine::Get(), TEXT("SyncResidentProps"));
		bStreamRoutineProp = !bSync && !PropId.IsNone() && PropId.ToString().StartsWith(TEXT("prop_"));
		if (bStreamRoutineProp)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceRequestRoutineProp);
			FSpaceHeldPropMountSpec Spec;
			if (SpaceMetaHuman::FindHeldPropMountSpec(PropId, Spec) && Spec.MeshPath)
			{
				RoutinePropRequest = UAssetManager::GetStreamableManager().RequestAsyncLoad(FSoftObjectPath(Spec.MeshPath));
				static const bool bProfile = FParse::Param(FCommandLine::Get(), TEXT("ResidentSpawnStats"));
				if (bProfile)
				{
					UE_LOG(LogTemp, Display, TEXT("[resident-spawn] prop %s %s ready=%d"),
						*RawRole, Spec.MeshPath, RoutinePropRequest && RoutinePropRequest->HasLoadCompleted());
				}
			}
		}
	}
	return !bStreamRoutineProp || (RoutinePropRequest && RoutinePropRequest->IsActive()
		&& RoutinePropRequest->HasLoadCompleted() && !RoutinePropRequest->HasError());
}

void ASpaceNpc::SyncHeldPropVisual(const FName InHeldPropId)
{
	if (InHeldPropId == NAME_None || !HasAppearance())
	{
		ActiveHeldPropId = NAME_None;
		ActiveHeldPropAttachSocket = NAME_None;
		if (HeldPropMeshComp)
		{
			HeldPropMeshComp->SetVisibility(false);
			HeldPropMeshComp->SetStaticMesh(nullptr);
			HeldPropMeshComp->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
		}
		if (Gun && Gun != HeldPropMeshComp)
		{
			Gun->SetVisibility(false);
		}
		return;
	}

	FSpaceHeldPropMountSpec Spec;
	if (!SpaceMetaHuman::FindHeldPropMountSpec(InHeldPropId, Spec) || Spec.MeshPath == nullptr || !Body)
	{
		ActiveHeldPropId = NAME_None;
		ActiveHeldPropAttachSocket = NAME_None;
		if (HeldPropMeshComp)
		{
			HeldPropMeshComp->SetVisibility(false);
			HeldPropMeshComp->SetStaticMesh(nullptr);
			HeldPropMeshComp->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
		}
		return;
	}

	FName AttachSocket = NAME_None;
	FTransform RelTransform = SpaceMetaHuman::ResolveHeldPropAttachment(Body, Spec, AttachSocket);
	// (Asked for again later in the same frame, the weapon was in the hand and on its way there from the back at once: two rifles, for a quarter of a second.)
	const FNpcCombatRuntimeState* Fights = FindNpcCombatState(this);
	const bool bInHand = !(Fights && Fights->Acts.InSwap() && Fights->Acts.bHandEmpty && (InHeldPropId == TEXT("weapon_rifle") || InHeldPropId == TEXT("weapon_pistol")));
	if (SpaceFightSling::Close() && bIsMetaHumanBody && Spec.PropId == TEXT("weapon_rifle_holstered"))
	{
		if (const SpaceFightSling::FRig& Rig = SpaceFightSling::Of(Body); Rig.bHas) { AttachSocket = SpaceFightSling::Bone(); RelTransform = Rig.Long; }
	}

	if (HeldPropMeshComp
		&& ActiveHeldPropId == Spec.PropId
		&& ActiveHeldPropAttachSocket == AttachSocket
		&& HeldPropMeshComp->GetAttachParent() == Body
		&& HeldPropMeshComp->GetAttachSocketName() == AttachSocket
		&& HeldPropMeshComp->GetStaticMesh() != nullptr)
	{
		HeldPropMeshComp->SetRelativeTransform(RelTransform);
		if (HeldPropMeshComp->IsVisible() != bInHand)
		{
			HeldPropMeshComp->SetVisibility(bInHand);
		}
		if (Gun && Gun != HeldPropMeshComp)
		{
			Gun->SetVisibility(false);
		}
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceMountHeldProp);
	UStaticMesh* PropMesh = RoutinePropId == InHeldPropId && RoutinePropRequest && RoutinePropRequest->HasLoadCompleted()
		? RoutinePropRequest->GetLoadedAsset<UStaticMesh>() : LoadObject<UStaticMesh>(nullptr, Spec.MeshPath);
	if (!PropMesh)
	{
		ActiveHeldPropId = NAME_None;
		ActiveHeldPropAttachSocket = NAME_None;
		if (HeldPropMeshComp)
		{
			HeldPropMeshComp->SetVisibility(false);
			HeldPropMeshComp->SetStaticMesh(nullptr);
		}
		return;
	}

	if (!HeldPropMeshComp)
	{
		HeldPropMeshComp = NewObject<UStaticMeshComponent>(this, TEXT("NpcHeldPropMesh"));
		HeldPropMeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		HeldPropMeshComp->SetCanEverAffectNavigation(false);
		HeldPropMeshComp->SetGenerateOverlapEvents(false);
		HeldPropMeshComp->SetCastShadow(true);
		HeldPropMeshComp->SetupAttachment(Body, AttachSocket);
		HeldPropMeshComp->RegisterComponent();
	}

	HeldPropMeshComp->SetStaticMesh(PropMesh);
	if (HeldPropMeshComp->GetAttachParent() != Body || HeldPropMeshComp->GetAttachSocketName() != AttachSocket)
	{
		HeldPropMeshComp->AttachToComponent(Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, AttachSocket);
	}
	HeldPropMeshComp->SetRelativeTransform(RelTransform);
	HeldPropMeshComp->SetVisibility(bInHand);
	ActiveHeldPropId = Spec.PropId;
	ActiveHeldPropAttachSocket = AttachSocket;

	if (Gun && Gun != HeldPropMeshComp)
	{
		Gun->SetVisibility(false);
	}
}

bool ASpaceNpc::GetHeldPropLeftHandTargetWorld(FVector& OutWorldCm, FRotator& OutWorldRot) const
{
	OutWorldCm = FVector::ZeroVector;
	OutWorldRot = FRotator::ZeroRotator;
	if (!HeldPropMeshComp || !HeldPropMeshComp->IsVisible() || ActiveHeldPropId == NAME_None)
	{
		return false;
	}

	FSpaceHeldPropMountSpec Spec;
	if (!SpaceMetaHuman::FindHeldPropMountSpec(ActiveHeldPropId, Spec) || !Spec.bTwoHanded)
	{
		return false;
	}

	const FTransform PropToWorld = HeldPropMeshComp->GetComponentTransform();
	const FQuat HandLRotWorld = (PropToWorld.GetRotation() * Spec.LeftHandForegripLocalRotDeg.Quaternion()).GetNormalized();
	const FVector PalmWorldCm = PropToWorld.TransformPosition(Spec.LeftHandForegripLocalCm);
	if (!Spec.LeftHandForegripLocalRotDeg.IsNearlyZero(1.0e-3f))
	{
		// LeftHandForegripLocalCm is the physical left-palm contact center on the forward handguard/grip;
		// subtract CanonicalHandGripInHandL palm-from-wrist offset so the PALM (not hand_l wrist!) lands on target.
		const FVector PalmFromWristLocalCm = SpaceMetaHuman::CanonicalHandGripInHandL().GetLocation();
		OutWorldCm = PalmWorldCm - HandLRotWorld.RotateVector(PalmFromWristLocalCm);
	}
	else
	{
		OutWorldCm = PalmWorldCm;
	}
	OutWorldRot = HandLRotWorld.Rotator();
	return true;
}

void ASpaceNpc::ShowGun(const bool bShown)
{
	static const FName WeaponRifle(TEXT("weapon_rifle"));
	static const FName WeaponPistol(TEXT("weapon_pistol"));
	static const FName WeaponRifleHolstered(TEXT("weapon_rifle_holstered"));
	static const FName WeaponPistolHolstered(TEXT("weapon_pistol_holstered"));

	const FNpcCombatRuntimeState* ShowStatePtr = FindNpcCombatState(this);
	const bool bCloseSidearmActive = (ShowStatePtr != nullptr && ShowStatePtr->bCloseQuartersSidearm);
	const bool bUsePistol = (GunBite > 0.0 && GunReach < 9000.0) || bCloseSidearmActive;
	const bool bHolsterMidpointReached = (ShowStatePtr != nullptr
		&& ShowStatePtr->HolsterTimerSec > 0.0
		&& ShowStatePtr->HolsterTimerSec <= ShowStatePtr->HolsterDurationSec * 0.5);

	// On the back is where it stays as long as the fight and what comes after it last. (It was gone once the movement was over.)
	static const bool bPriorSlung = FParse::Param(FCommandLine::Get(), TEXT("PriorStaysSlung"));
	const bool bStaysSlung = !bPriorSlung && !bLaidDown && ShowStatePtr != nullptr && (ActiveHeldPropId == WeaponRifleHolstered || ActiveHeldPropId == WeaponPistolHolstered)
		&& (Mood != EMood::Calm || ShowStatePtr->Acts.After != FSpaceFightActs::EAfter::None || ShowStatePtr->Acts.Help != FSpaceFightActs::EHelp::None);

	bGunShown = bShown;
	if (bShown)
	{
		SyncHeldPropVisual(bUsePistol ? WeaponPistol : WeaponRifle);
		Gun = HeldPropMeshComp;
		if (Gun && ShowStatePtr && ShowStatePtr->Acts.InSwap() && ShowStatePtr->Acts.bHandEmpty) { Gun->SetVisibility(false); }
	}
	else if ((bHolsterMidpointReached || bStaysSlung) && GunBite > 0.0)
	{
		// At midpoint of holster transition, attach weapon cleanly to its spine_03 back sling or thigh_r hip holster.
		SyncHeldPropVisual(bUsePistol ? WeaponPistolHolstered : WeaponRifleHolstered);
		Gun = HeldPropMeshComp;
	}
	else
	{
		if (ActiveHeldPropId == WeaponRifle || ActiveHeldPropId == WeaponPistol
			|| ActiveHeldPropId == WeaponRifleHolstered || ActiveHeldPropId == WeaponPistolHolstered)
		{
			SyncHeldPropVisual(NAME_None);
		}
		if (Gun && Gun != HeldPropMeshComp)
		{
			Gun->SetVisibility(false);
		}
	}
}

bool SpaceSpokenFaces::Enabled()
{
	static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("SpokenFaces"));
	return bEnabled;
}

void ASpaceNpc::Say(const FString& Words, const double RangeCm)
{
	// Heard by the player if they are near enough, and nobody else is talking to them.
	ASpaceCharacter* Player = PlayerOf(GetWorld());
	const bool bHeard = Player && !Words.IsEmpty() && NearCm < RangeCm && Player->HeardFresh() <= 0.0 && !ASpaceGameMode::IsMenuOpen(this);
	// (Something shouted in a fight is gone as soon as it is read.)
	if (bHeard) { Player->Hear(Called, Words, Mood == EMood::Fight ? 1.0 : 2.5); }
	// Paired chatter still animates if the visitor is outside subtitle range.
	if (SpaceSpokenFaces::Enabled() && !Words.IsEmpty() && (bHeard || ChatWith.IsValid()))
	{
		if (const UWorld* World = GetWorld())
		{
			IncidentalLineUntil = SpaceSpokenFaces::LineEnd(World->GetTimeSeconds(), Words.Len());
		}
	}
}

void ASpaceNpc::CallOut(const FString& Words)
{
	if (const UWorld* World = SpaceSpokenFaces::Enabled() ? GetWorld() : nullptr) { IncidentalLineUntil = SpaceSpokenFaces::LineEnd(World->GetTimeSeconds(), Words.Len()); }
}

// --- the senses ---------------------------------------------------------------------------------

bool ASpaceNpc::Sees(const AActor* Target, const double RangeCm, const bool bAllRound) const
{
	const FSpaceFightCost::FScope Cost(FSpaceFightCost::Sees);
	if (!Target)
	{
		return false;
	}
	FVector Eye = GetActorLocation() + Up * (EyeCm - CrouchDropCm * Crouch);
	const FSpaceCoverMind* Mind = CoverMind();
	if (Mind && Mind->Weight > .5 && Body && Body->DoesSocketExist(TEXT("head"))) { Eye = Body->GetSocketLocation(TEXT("head")) + Up * 6.; } // (wherever they have put their head)
	const ASpaceNpc* Other = Cast<ASpaceNpc>(Target);
	const FVector At = Other ? Other->ChestPoint() + Up * 12. : Target->GetActorLocation() + Up * ChestCm;
	const FVector Gap = At - Eye;
	const double Far = Gap.Size();
	if (Far > RangeCm)
	{
		return false;
	}
	// Ahead of them, unless it is close enough to hear or they are already looking for it.
	if (!bAllRound && Far > 500.0 && FVector::DotProduct(Gap / FMath::Max(Far, 1.0), Facing) < 0.2)
	{
		return false;
	}
	FCollisionQueryParams Sight(FName(TEXT("NpcSight")), false, this);
	Sight.AddIgnoredActors(Everyone(GetWorld()));
	FHitResult Block;
	return !GetWorld()->LineTraceSingleByChannel(Block, Eye, At, ECC_Visibility, Sight);
}

void ASpaceNpc::Sense(const double Dt)
{
	ASpaceCharacter* Player = PlayerOf(GetWorld());
	bHostile = (bFighter || bBoarder) && IsFoeOf(Player);
	if (!bFighter)
	{
		return; // those who do not fight only run, when they are told to (Warn)
	}
	const bool bUnarmedFighter = GunBite <= 0.0;
	const bool bCalm = Mood == EMood::Calm;
	const double Range = bUnarmedFighter ? CqcEngageRangeCm : (bCalm ? 9000.0 : 15000.0);
	AActor* Best = nullptr;
	double BestScore = 1.0e30;
	bool bBestSeen = false;
	static const bool bPriorUpon = FParse::Param(FCommandLine::Get(), TEXT("PriorUponThem"));
	for (AActor* Each : Everyone(GetWorld()))
	{
		if (Each == this || !IsFoeOf(Each))
		{
			continue;
		}
		const double Far = FVector::Dist(Each->GetActorLocation(), GetActorLocation());
		if (Far > Range)
		{
			continue;
		}
		const bool bKnown = Each == Foe.Get();
		const bool bSeen = Sees(Each, Range, !bCalm);
		// (Lost and being looked for, somebody is found again when they are seen, not because they are known: every look round put the searcher back into the
		// fight, the next frame sent them searching anew, one step short, and it called all their friends to a contact nobody had.)
		static const bool bPriorContact = FParse::Param(FCommandLine::Get(), TEXT("PriorTrueContact"));
		if (!bSeen && (!bKnown || (!bPriorContact && !bUnarmedFighter && Mood != EMood::Fight && Mood != EMood::Flee)))
		{
			continue;
		}
		// The nearest, with a leaning toward whoever they are already fighting and whoever they can see. Whoever they have only just taken aim at stays the
		// one for a second and a half, unless somebody is upon them. (With two at much the same distance the rifle went right, left, right within three seconds.)
		static const bool bPriorHoldsAim = FParse::Param(FCommandLine::Get(), TEXT("PriorHoldsAim"));
		const FSpaceCoverMind* Settled = bKnown && bSeen && !bPriorHoldsAim ? CoverMind() : nullptr;
		// (And somebody two steps off is upon them. Weighed against a man at eight metres they had just taken aim at he did not count, and two stood with
		// their barrels crossed for three seconds while one of them was shot by somebody else.)
		const double Score = !bPriorUpon && bSeen && Far < 320. ? Far*.05 : Far * (bSeen ? 1.0 : 2.5) * (Settled && GetWorld()->GetTimeSeconds()-Settled->AimSince < 1.5 ? 0.15 : bKnown ? 0.7 : 1.0);
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = Each;
			bBestSeen = bSeen;
		}
	}
	if (Best)
	{
		if (Best != Foe.Get())
		{
			// A moment to take it in before the first shot: less for the practised.
			React = FMath::Max(0.25, 0.85 - 0.1 * Skill) + Chance() * 0.35;
			// (Already in a fight and with somebody that near nobody takes stock first.)
			if (!bPriorUpon && !bCalm && FVector::Dist(Best->GetActorLocation(), GetActorLocation()) < 320.) { React = .12+.16*Chance(); }
			Foe = Best;
			if (OwnCoverFight()) { GetNpcCombatState(this).Cover.AimSince = GetWorld()->GetTimeSeconds(); }
		}
		if (Mood != EMood::Fight && Mood != EMood::Flee)
		{
			ReleaseActiveSmartClaim();
			Mood = EMood::Fight;
			MoodFor = 0.0;
			PlanClock = 0.0;
			Way.Reset();
			if (UsedSpot >= 0 && Site)
			{
				Site->LeaveSpot(UsedSpot, this);
				UsedSpot = -1;
			}
			Errand = EErrand::None;
			static const TCHAR* Shouts[] = {TEXT("Contact!"), TEXT("There! Take them!"), TEXT("Guns up!"), TEXT("Hostile, front!")};
			Say(Shouts[static_cast<int32>(Chance() * 3.99)], 4000.0);
			if (Chance() < .6) { Acts().Show(SpaceFightBody::EHand::Signal, (Best->GetActorLocation()-GetActorLocation()).GetSafeNormal(), 1.1); }
			// Their own people near by hear of it.
			for (AActor* Each : Everyone(GetWorld()))
			{
				ASpaceNpc* Friend = Cast<ASpaceNpc>(Each);
				if (Friend && Friend != this && Friend->Side() == Side() && FVector::Dist(Friend->GetActorLocation(), GetActorLocation()) < 5000.0)
				{
					Friend->Warn(Best->GetActorLocation(), Best);
				}
			}
		}
	}
	bSeesFoe = Foe.IsValid() && (Best == Foe.Get() ? bBestSeen : Sees(Foe.Get(), 16000.0, true));
	if (bSeesFoe)
	{
		LastSeenCm = Foe->GetActorLocation() - Up * 91.0;
		LostFor = 0.0;
	}
}

void ASpaceNpc::Warn(const FVector& AtCm, AActor* Who)
{
	if (IsDead() || bAway || Berth || Who == this)
	{
		return;
	}
	const bool bCloseCqcWarn = bFighter && GunBite <= 0.0 && Who && IsFoeOf(Who)
		&& FVector::Dist(Who->GetActorLocation(), GetActorLocation()) < CqcEngageRangeCm;
	if (bFighter && (GunBite > 0.0 || bCloseCqcWarn))
	{
		if (Who && IsFoeOf(Who))
		{
			// Shots heard, or a friend's call, in the first seconds of a search: they go on, and towards that. (Every burst fetched them back behind
			// the wall they had just left.) Struck or narrowly missed they look for cover at once, and so does whoever has been on the way for a while.
			static const bool bPriorHears = FParse::Param(FCommandLine::Get(), TEXT("PriorHears"));
			FSpaceFightActs& Mine = Acts();
			const double Now = GetWorld()->GetTimeSeconds();
			if (!bPriorHears && Mood == EMood::Search && MoodFor < 5. && GunBite > 0. && FightActsOn() && bIsMetaHumanBody && Mine.After == FSpaceFightActs::EAfter::None && Now-Mine.UnderFireAt > .5)
			{
				const bool bElsewhere = FVector::Dist(LastSeenCm, AtCm) > 900.;
				Foe = Who;
				LastSeenCm = AtCm;
				if ((bElsewhere || bThere) && Now-Mine.HeardAt > 3.)
				{
					Mine.HeardAt = Now;
					Mine.SearchMood = 1.e9; // (cut into stretches anew)
					bThere = false;
					GoTo(Abreast(AtCm));
				}
				return;
			}
			if (!Foe.IsValid() || (!bPriorHears && Mood == EMood::Search))
			{
				Foe = Who;
				React = FMath::Max(0.3, 0.9 - 0.1 * Skill) + Chance() * 0.4;
			}
			LastSeenCm = AtCm;
			if (Mood == EMood::Calm || Mood == EMood::Search)
			{
				ReleaseActiveSmartClaim();
				Mood = EMood::Fight;
				MoodFor = 0.0;
				PlanClock = 0.0;
				LostFor = 0.0;
				Way.Reset();
				Errand = EErrand::None;
			}
		}
		else if (Mood == EMood::Calm && Who && !(Cast<ASpaceNpc>(Who) && Cast<ASpaceNpc>(Who)->Side() == Side()) && !bCrew)
		{
			// Shooting, by nobody they know for an enemy: go and see.
			ReleaseActiveSmartClaim();
			if (Who->IsA<ASpaceCharacter>())
			{
				Say(TEXT("Who is shooting? Put that away!"), 3000.0);
			}
			Mood = EMood::Search;
			MoodFor = 0.0;
			LastSeenCm = AtCm;
			Errand = EErrand::None;
			bThere = false;
			if (UsedSpot >= 0 && Site)
			{
				Site->LeaveSpot(UsedSpot, this);
				UsedSpot = -1;
			}
			GoTo(Abreast(AtCm));
		}
		return;
	}
	// Everyone else reacts via Living World Director (Startled -> DuckAndCower -> FleeToSafeZone) or flees.
	if (!bCrew)
	{
		SpaceNpcSystemsBridge::NotifyGunfireThreat(
			GetWorld(),
			AtCm,
			FSpaceNpcLivingDirector::DefaultGunfireAlertRadiusM,
			1.0f);
	}
	if (Mood != EMood::Flee && !bCrew)
	{
		ReleaseActiveSmartClaim();
		Mood = EMood::Flee;
		MoodFor = 0.0;
		ThreatCm = AtCm;
		bThere = false;
		Way.Reset();
		if (UsedSpot >= 0 && Site)
		{
			Site->LeaveSpot(UsedSpot, this);
			UsedSpot = -1;
		}
		Errand = EErrand::None;
		if (Chance() < 0.35)
		{
			static const TCHAR* Cries[] = {TEXT("Shots! Get down!"), TEXT("Run!"), TEXT("Not again. Move, move!")};
			Say(Cries[static_cast<int32>(Chance() * 2.99)], 2500.0);
		}
	}
}

// --- getting about ------------------------------------------------------------------------------

bool ASpaceNpc::FloorUnder(const FVector& AtCm, FVector& OutFloor, const bool bRequireLanding) const
{
	const FSpaceFightCost::FScope Cost(FSpaceFightCost::Floor);
	TRACE_CPUPROFILER_EVENT_SCOPE(SpacePedestrianFloor);
	const FVector SafeUp = Up.IsNearlyZero() ? FVector::UpVector : Up.GetSafeNormal();
	// A floor that is built (a place's paving, a deck, the ground the player is on), or else the lie of the land.
	if (FSpaceDailyLife::SeenCm(*this) < 40000.0 && GetWorld())
	{
		FCollisionQueryParams Query(FName(TEXT("NpcFloor")), false, this);
		const auto& Surfaces = WalkableSurfaces(GetWorld(), Query);

		TArray<FHitResult> Hits;
		const FVector TraceStart = AtCm + SafeUp * 115.0;
		const FVector TraceEnd = AtCm - SafeUp * 190.0;
		bool bAny = GetWorld()->LineTraceMultiByChannel(Hits, TraceStart, TraceEnd, ECC_Visibility, Query, Surfaces);
		// (The trace ends at the first solid thing: what is no floor is taken out of the way, and what lies beneath it felt for.)
		for (int32 Again = 0; bAny && Again < 4 && NoFloor(Hits.Last()); ++Again)
		{
			Query.AddIgnoredComponent(Hits.Last().GetComponent());
			Hits.Reset();
			bAny = GetWorld()->LineTraceMultiByChannel(Hits, TraceStart, TraceEnd, ECC_Visibility, Query, Surfaces);
		}
		if (bAny)
		{
			FVector TanA = FVector::CrossProduct(SafeUp, FVector::ForwardVector);
			if (TanA.SizeSquared() < 0.01)
			{
				TanA = FVector::CrossProduct(SafeUp, FVector::RightVector);
			}
			TanA.Normalize();
			const FVector TanB = FVector::CrossProduct(SafeUp, TanA).GetSafeNormal();
			const FQuat StandQuat = FRotationMatrix::MakeFromZ(SafeUp).ToQuat();
			const FCollisionShape StandCapsule = FCollisionShape::MakeCapsule(22.f, 64.f);

			// Adjacent steps in a Tern stair are 17 cm apart vertically.
			// Require the same three contacts, including toes crossing a riser.
			const double FootRise=bRequireLanding ? SpacePavement::MaxCurbCm :
				(WalkingFlight(Site,AtCm,true) ? 18.5 : 16.);
			int32 Held = 0; // how many of the four found it
			bool bSlab = false;
			const auto HasWalkableFootprint = [&](const FVector& CandFloor) -> bool
			{
				static const double FootOffsets[4][2] = {{16.0, 0.0}, {-16.0, 0.0}, {0.0, 16.0}, {0.0, -16.0}};
				int32 Supported = 0;
				Held = 0;
				const bool bTreads = !bRequireLanding && FeelsTreads();
				SpaceTread::FFoot Foot;
				for (int32 i = 0; i < 4; ++i)
				{
					const FVector ProbeBase = CandFloor + TanA * FootOffsets[i][0] + TanB * FootOffsets[i][1];
					FHitResult FootHit;
					if (GetWorld()->LineTraceSingleByChannel(
						FootHit,
						ProbeBase + SafeUp * 26.0,
						ProbeBase - SafeUp * 28.0,
						ECC_Visibility,
						Query, Surfaces))
					{
						const double FootZ = FVector::DotProduct(FootHit.ImpactPoint - CandFloor, SafeUp), FootDeltaZ = FMath::Abs(FootZ);
						static const bool bPriorSole = FParse::Param(FCommandLine::Get(), TEXT("PriorSole"));
						const double Upward = FVector::DotProduct(FootHit.ImpactNormal, SafeUp);
						if (!bPriorSole) { Foot.Put(i, FootZ, Upward); }
						else if (Foot.Flank = 9; Upward >= SpaceTread::Flat && FootDeltaZ <= SpaceTread::MaxRise) { ++(FootDeltaZ <= SpaceTread::Level ? Foot.Same : FootZ > 0. ? Foot.Up : Foot.Down); } // (nine flanks: none of the new answers)
						if (FootDeltaZ <= FootRise && FVector::DotProduct(FootHit.ImpactNormal, SafeUp) >= 0.65)
						{
							Held = Supported+1;
							if (++Supported >= 3) { return true; }
						}
					}
					// Two failed probes preclude a stable three-point footprint.
					if (!bSlab && !bTreads && i + 1 - Supported >= 2) { return false; }
				}
				// (On a flight taken at a slant two of the four are a whole riser off.)
				return bTreads && Foot.Holds();
			};

			double EdgeOff = 1.0e30;
			FVector Edge = AtCm;
			bool bFoundClear = false;
			double BestClearScore = 1.0e30;
			FVector BestClearFloor = AtCm;

			bool bFoundSupported = false, bClearIsLand = false, bSupportedIsLand = false;
			double BestSupportedScore = 1.0e30;
			FVector BestSupportedFloor = AtCm;

			for (const FHitResult& Hit : Hits)
			{
				if (!Hit.bBlockingHit)
				{
					continue;
				}
				// Reject vertical walls, steep bevels, and underside surfaces.
				if (FVector::DotProduct(Hit.ImpactNormal, SafeUp) < 0.72)
				{
					continue;
				}
				const double DeltaZ = FVector::DotProduct(Hit.ImpactPoint - AtCm, SafeUp);
				// Never snap upward onto overhead canopies, roofs, or high railings (+65 cm max step-up).
				if (DeltaZ > 65.0 || DeltaZ < -185.0)
				{
					continue;
				}
				// Reject thin railings, bollards, and narrow planter walls that cannot support a human footprint.
				bSlab = Slab(Hit);
				if (!HasWalkableFootprint(Hit.ImpactPoint))
				{
					// (At a slanting edge or a corner of the paving only half the foot is on it. The land under it is no answer: they stood in it to the knees.)
					if (bSlab && Held >= 1 && FMath::Abs(DeltaZ) < EdgeOff) { EdgeOff = FMath::Abs(DeltaZ); Edge = Hit.ImpactPoint; }
					continue;
				}
				// Prefer surfaces near current height; heavily penalize upward jumps > 35 cm.
				const double Score = FMath::Abs(DeltaZ) + (DeltaZ > 35.0 ? (DeltaZ - 35.0) * 3.0 : 0.0);
				if (Score < BestSupportedScore)
				{
					BestSupportedScore = Score;
					BestSupportedFloor = Hit.ImpactPoint;
					bFoundSupported = true;
					bSupportedIsLand = Hit.GetActor() && Hit.GetActor()->IsA<APlanetActor>();
				}
				// Require standing headroom/capsule clearance (rejects counter tops under awnings or inside props).
				const FVector CapsuleCenter = Hit.ImpactPoint + SafeUp * 94.0;
				const bool bOverlapsSolid = GetWorld()->OverlapBlockingTestByChannel(
					CapsuleCenter, StandQuat, ECC_Visibility, StandCapsule, Query, Surfaces);
				if (!bOverlapsSolid && Score < BestClearScore)
				{
					BestClearScore = Score;
					BestClearFloor = Hit.ImpactPoint;
					bFoundClear = true;
					bClearIsLand = Hit.GetActor() && Hit.GetActor()->IsA<APlanetActor>();
				}
			}

			// Bare land away from the player may be drawn in finer pieces than the ones there are to walk on: those lay up to 84 cm lower, and people ran and stood
			// in a meadow to the waist. Where the two differ by more than a hand's breadth it is the land itself that counts, coming in by degrees.
			const auto OnLand = [&](const FVector& Met) -> FVector
			{
				static const bool bPriorTile = FParse::Param(FCommandLine::Get(), TEXT("PriorCoarseLand"));
				const ASpaceGameMode* Realm = bPriorTile ? nullptr : GetWorld()->GetAuthGameMode<ASpaceGameMode>();
				const APlanetActor* World = Realm ? Realm->BodyAt(Met) : nullptr;
				if (!World) { return Met; }
				const double High = (World->GroundUnder(Met)-Met) | SafeUp, Off = FMath::Abs(High);
				return Off > 260. ? Met : Met+SafeUp*(High*FMath::SmoothStep(10., 30., Off));
			};
			if (bFoundClear)
			{
				OutFloor = bClearIsLand ? OnLand(BestClearFloor) : BestClearFloor;
				return true;
			}
			if (bFoundSupported && !bRequireLanding)
			{
				OutFloor = bSupportedIsLand ? OnLand(BestSupportedFloor) : BestSupportedFloor;
				return true;
			}
			if (EdgeOff < 1.0e29 && !bRequireLanding) { OutFloor = Edge; return true; }
			// -TellFloor: something was there and none of it would do: what it was, and how the four sides of a foot found it.
			static const bool bTell = FParse::Param(FCommandLine::Get(), TEXT("TellFloor"));
			static int32 Told = 0;
			if (bTell && !bRequireLanding && Told < 60)
			{
				++Told;
				for (const FHitResult& Hit : Hits)
				{
					FString Sides;
					for (int32 I = 0; I < 4; ++I)
					{
						const FVector Base = Hit.ImpactPoint+(I < 2 ? TanA : TanB)*(I%2 ? -16. : 16.);
						FHitResult Foot;
						if (GetWorld()->LineTraceSingleByChannel(Foot, Base+SafeUp*26., Base-SafeUp*28., ECC_Visibility, Query, Surfaces)) { Sides += FString::Printf(TEXT(" %.1f/%.2f%s"), (Foot.ImpactPoint-Hit.ImpactPoint) | SafeUp, Foot.ImpactNormal | SafeUp, Foot.bStartPenetrating ? TEXT("in") : TEXT("")); }
						else { Sides += TEXT(" none"); }
					}
					UE_LOG(LogTemp, Display, TEXT("[no floor] at %s: %s of %s, blocks %d, begins inside %d, %.2f cm over the place, normal %.3f, face %d; the four sides (cm/normal):%s"), *AtCm.ToCompactString(), *GetNameSafe(Hit.GetComponent()), *GetNameSafe(Hit.GetActor()), Hit.bBlockingHit, Hit.bStartPenetrating, (Hit.ImpactPoint-AtCm) | SafeUp, Hit.ImpactNormal | SafeUp, Hit.FaceIndex, *Sides);
				}
			}
		}
	}
	// Close traffic may step away from the centreline. Require a real
	// supported, unoccupied footprint, including on elevated promenades.
	if (bRequireLanding) { return false; }
	// (Whichever world that is: the one they were born on, or the moon.)
	const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	const APlanetActor* Planet = Game ? Game->BodyAt(AtCm) : nullptr;
	if (Planet && (Site || !Game || Game->StationUpAt(AtCm).IsZero()))
	{
		const FVector Land = Planet->GroundUnder(AtCm);
		// (A place on the ground has ground between its pavings; one in orbit has not.)
		if (!Site || FVector::Dist(Land, AtCm) < 2500.0)
		{
			OutFloor = Land;
			return true;
		}
	}
	// In a built place with nothing under the point: its own level, as far as anyone can tell from afar.
	OutFloor = AtCm - SafeUp * FVector::DotProduct(AtCm - FloorAt, SafeUp);
	return Site != nullptr && FSpaceDailyLife::SeenCm(*this) >= 40000.0;
}

double ASpaceNpc::Urge() const
{
	// (Whoever has a place to be at walks to it; whoever looks at goods or takes the air does not.)
	return Errand == EErrand::Post || Errand == EErrand::Leave ? 1.07 : Errand == EErrand::Browse ? .89 : Errand == EErrand::Stroll || Errand == EErrand::Break ? .94 : 1.;
}

double ASpaceNpc::GatherSpeed(const double Told, const double Dt)
{
	const double Speed = Told*SpaceWalks::Pace(AppearanceSeed, Told, GetActorScale3D().Z*SpaceWalks::LegShare(BodyMesh()), Daily && Daily->Laden(), Mood == EMood::Calm && !(Daily && Daily->Company()), Urge());
	// (A walk begins with a step of its own; whoever is to run takes half a second to get there. Nobody sees it from far off.)
	static const bool bPriorGather = FParse::Param(FCommandLine::Get(), TEXT("PriorGather"));
	if (bPriorGather || Speed <= 200. || !bIsMetaHumanBody || FSpaceDailyLife::SeenCm(*this) > 6500.) { return Speed; }
	Gathered = SpaceBody::Gather(GatherFrame+3 >= GFrameCounter ? Gathered : Coast.Goes().Size(), Speed, Dt);
	GatherFrame = GFrameCounter;
	return Gathered;
}

static FVector PastLain(UWorld* World, const ASpaceNpc* Who, FSpaceFightActs& Mine, const FVector& At, const FVector& Way, const FVector& Up); // (SpaceFightActs.inl)
bool ASpaceNpc::Advance(const FVector& InWay, const double Asked, const double Dt, const bool bFollowFootsteps)
{
	// Up first, then off. Running for it out of lying down they were at three metres a second with the hips at the height of a knee, and slid along the ground.
	static const bool bPriorUpFirst = FParse::Param(FCommandLine::Get(), TEXT("PriorUpFirst"));
	const FNpcCombatRuntimeState* Lay = bPriorUpFirst || Asked < 60. ? nullptr : FindNpcCombatState(this);
	const double Speed = Lay && Lay->Acts.Prone > .08 && !Lay->Acts.bFloored ? Asked*(1.-FMath::SmoothStep(.08, .5, Lay->Acts.Prone)) : Asked;
	const FSpaceFightCost::FScope Cost(FSpaceFightCost::Step);
	TRACE_CPUPROFILER_EVENT_SCOPE(SpacePedestrianStep);
	const FVector SafeUp = Up.IsNearlyZero() ? FVector::UpVector : Up.GetSafeNormal();
	FVector Try = (InWay - SafeUp * FVector::DotProduct(InWay, SafeUp)).GetSafeNormal();
	if (Try.IsNearlyZero() || Speed <= 0.0)
	{
		return true;
	}
	if (bFighter && Speed > 30. && bIsMetaHumanBody && !Berth) { if (FNpcCombatRuntimeState* Fights = const_cast<FNpcCombatRuntimeState*>(FindNpcCombatState(this))) { Try = PastLain(GetWorld(), this, Fights->Acts, FloorAt, Try, SafeUp); } }
	const double Step = Speed * Dt;
	// In a corner every step succeeds, along one wall and along the other, and they come to nothing: people in flight ran on one spot for as long
	// as it lasted, round and back twenty times a second. Half a second that leads nowhere is no way, and is not tried again at once.
	static const bool bPriorJammed = FParse::Param(FCommandLine::Get(), TEXT("PriorJammed"));
	if (!bPriorJammed && Speed > 60.)
	{
		FNpcCombatRuntimeState& Mine = GetNpcCombatState(this);
		if (GFrameCounter-Mine.JamFrame > 8) { Mine.JamPath = Mine.JamFor = Mine.JamRest = 0.; Mine.JamFrom = FloorAt; if (GFrameCounter-Mine.JamFrame > 600) { Mine.JamLast = 0.; } }
		Mine.JamFrame = GFrameCounter;
		if (Mine.JamRest > 0.) { Mine.JamRest -= Dt; return false; }
		if (Mine.JamFor >= .6)
		{
			const double Net = FVector::VectorPlaneProject(FloorAt-Mine.JamFrom, SafeUp).Size();
			const bool bJam = Mine.JamPath > 35. && Net < .15*Mine.JamPath;
			Mine.JamPath = Mine.JamFor = 0.; Mine.JamFrom = FloorAt;
			if (bJam) { Mine.JamRest = Mine.JamLast = FMath::Clamp(Mine.JamLast*2., 2., 16.); return false; }
			Mine.JamLast = 0.;
		}
		Mine.JamFor += Dt;
	}
	const FQuat StandQuat = FRotationMatrix::MakeFromZ(SafeUp).ToQuat();
	const bool bUpClose = FSpaceDailyLife::GoesUpClose(*this);
	const FCollisionShape StandCapsule = FCollisionShape::MakeCapsule(bUpClose ? 17.f : 24.f, 60.f);
	for (int32 Attempt = 0; Attempt < 2; ++Attempt)
	{
		FHitResult Hit;
		bool bBlocked = false;
		if (FSpaceDailyLife::SeenCm(*this) < 40000.0 && GetWorld())
		{
			FCollisionQueryParams Query(FName(TEXT("NpcStep")), false, this);
			const auto& Surfaces = WalkableSurfaces(GetWorld(), Query);
			const bool bStair=WalkingFlight(Site,FloorAt);
			// With 30-34 cm treads the flat-pavement feeler reaches two
			// risers ahead. Sweep the actual step and an extra centimetre
			// here. Preserve the whole body shape and all support probes.
			const FVector From = FloorAt + SafeUp * (bStair ? 98. : 92.);
			bool bMet = GetWorld()->SweepSingleByChannel(Hit, From, From + Try * (Step + (bStair || bFollowFootsteps || bUpClose ? 1. : 26.)), StandQuat, ECC_Visibility, StandCapsule, Query, Surfaces);
			// Felt for so far ahead, the second or third riser of any flight is a wall. Where steps lead up to it, only the step itself is asked about, as on the flights that are known.
			if (bMet && !bStair && !Hit.bStartPenetrating && FeelsTreads())
			{
				static const bool bHigherStride = FParse::Param(FCommandLine::Get(), TEXT("HigherStride")); // (a first step of 26 cm: off until a film has shown it)
				const FVector Met = Hit.ImpactPoint-FloorAt;
				const FVector Flat = FVector::VectorPlaneProject(Met, SafeUp), Toward = Flat.GetSafeNormal(UE_SMALL_NUMBER, Try); // (at a slant a shoulder meets the riser first)
				if (SpaceTread::LeadsUp(Met | SafeUp, Flat.Size(), [&](const double Ahead, double& Z) { return TreadAt(*GetWorld(), FloorAt+Toward*Ahead, SafeUp, Query, Surfaces, Z); }, bHigherStride ? SpaceTread::HighRise : SpaceTread::MaxRise))
				{
					double Next = 0.; // (at a run the step ends a tread higher: from the old height the riser after it is met)
					TreadAt(*GetWorld(), FloorAt+Try*Step, SafeUp, Query, Surfaces, Next);
					const FVector Over = FloorAt+SafeUp*(98.+FMath::Clamp(Next, 0., 2.*SpaceTread::MaxRise));
					bMet = GetWorld()->SweepSingleByChannel(Hit, Over, Over+Try*(Step+1.), StandQuat, ECC_Visibility, StandCapsule, Query, Surfaces);
				}
			}
			if (bMet)
			{
				if (Hit.bStartPenetrating)
				{
					// Already clipping a wall/prop: push horizontally out along the surface normal instead of walking deeper inside!
					const FVector PushOutDir = (Hit.Normal - SafeUp * FVector::DotProduct(Hit.Normal, SafeUp)).GetSafeNormal();
					if (!PushOutDir.IsNearlyZero())
					{
						const double PushDist = FMath::Clamp(static_cast<double>(Hit.PenetrationDepth) + 3.0, 3.0, 28.0);
						FVector EscapedFloor;
						if (FloorUnder(FloorAt + PushOutDir * PushDist, EscapedFloor)
							&& FMath::Abs(FVector::DotProduct(EscapedFloor - FloorAt, SafeUp)) <= 45.0)
						{
							FloorAt = EscapedFloor;
						}
					}
					bBlocked = true;
				}
				else
				{
					bBlocked = true;
				}
			}
		}
		if (!bBlocked)
		{
			FVector Floor;
			if (FloorUnder(FloorAt + Try * Step, Floor) && FMath::Abs(FVector::DotProduct(Floor - FloorAt, SafeUp)) < 48.0 + Step)
			{
				FloorAt = Floor;
				MoveDir = Try;
				if (Speed > 60.) { GetNpcCombatState(this).JamPath += Step; } // (only steps that were taken: whoever is held up waits as ever)
				return true;
			}
			// (A drop, railing, or nothing walkable to stand on: as good as a wall.)
			Hit.ImpactNormal = -Try;
		}
		// Along whatever is in the way, if that still goes somewhere.
		const FVector Normal = (Hit.ImpactNormal - SafeUp * FVector::DotProduct(Hit.ImpactNormal, SafeUp)).GetSafeNormal(UE_SMALL_NUMBER, -Try);
		FVector Slide = Try - Normal * FVector::DotProduct(Try, Normal);
		if (Slide.SizeSquared() < 0.05)
		{
			Slide = FVector::CrossProduct(SafeUp, Try) * (PersonId % 2 == 0 ? 1.0 : -1.0);
		}
		Try = Slide.GetSafeNormal();
	}
	return false;
}

void ASpaceNpc::Jostle(const double Dt, const double Speed, const FVector& Move)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpacePassBy);
	if ((NearCm > 6000.0 && FSpaceDailyLife::SeenCm(*this) > 6000.0) || !IsUpright() || Dt <= 0.0)
	{
		return; // (out of sight: nobody sees them stand in one another)
	}
	constexpr double Reach = 30.0;    // a person's room, each way
	constexpr double PlayerRoom = 42.0;
	FVector Push = FVector::ZeroVector;
	FVector Aside = FVector::ZeroVector;
	const FVector Side = FVector::CrossProduct(Up, Move);
	// (Each used to give half: somebody walking into a customer moved them a metre along the counter, standing on both feet.)
	const bool bStays = Speed <= 0.0 && FSpaceDailyLife::StaysPut(*this), bCommits = FSpaceBodySteps::Commits(*this);
	// (At a run they look a second ahead, and for a gap free of everybody: SpaceBodyLane.h.)
	static const bool bPriorLane = FParse::Param(FCommandLine::Get(), TEXT("PriorRunRound"));
	const bool bLooksAhead = !bPriorLane && Speed > 220.0 && !Move.IsNearlyZero() && !FSpaceDailyLife::GoesRound(*this);
	TArray<SpaceBody::FInTheWay, TInlineAllocator<16>> InTheWay;
	for (AActor* Other : Everyone(GetWorld()))
	{
		if (Other == this)
		{
			continue;
		}
		const ASpaceNpc* Npc = Cast<ASpaceNpc>(Other);
		if (Npc && !Npc->IsUpright())
		{
			continue;
		}
		// (The player's location is the middle of their body, a little under a metre over their feet.)
		FVector Gap = (Npc ? Npc->Feet() : Other->GetActorLocation() - Up * 90.0) - FloorAt;
		if (bLooksAhead)
		{
			const double Ahead = FVector::DotProduct(Gap, Move);
			if (Ahead > -20.0 && Ahead < 1.15 * Speed + 60.0 && FMath::Abs(FVector::DotProduct(Gap, Up)) < 150.0)
			{
				const FVector Goes = Npc ? Npc->StreetVelocity : Other->GetVelocity();
				if (const double Beside = FVector::DotProduct(Gap, Side); FMath::Abs(Beside) < 330.0) { InTheWay.Add({Ahead, Beside, FVector::DotProduct(Goes, Move), FVector::DotProduct(Goes, Side), Npc ? 58.0 : 70.0}); }
			}
		}
		if (Gap.SizeSquared() > 170. * 170. + 150. * 150.) { continue; }
		const double Rise = FVector::DotProduct(Gap, Up);
		if (FMath::Abs(Rise) > 150.0)
		{
			continue; // (another floor)
		}
		Gap -= Up * Rise;
		double Far = Gap.Size();
		if (Far > 170.0)
		{
			continue;
		}
		// (Two sent to the very same spot: apart, each their own way, by who they are.)
		FVector Dir = Far >= 1.0 ? Gap / Far : FQuat(Up, (PersonId % 8) * UE_PI / 4.0).RotateVector(FVector::CrossProduct(Up, Facing).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector));
		Far = FMath::Max(Far, 1.0);
		// Standing in them: apart (each takes half; the player does not give way, so from them, all of it).
		const double Room = Npc ? Reach * 2.0 : Reach + PlayerRoom;
		if (Far < Room)
		{
			const bool bTheyStay = Npc && FSpaceDailyLife::StaysPut(*Npc);
			// (Two who both have their place there stay in it, as long as they are not in one another.)
			const double In = bStays && bTheyStay ? FMath::Max(44.0 - Far, 0.0) : bTheyStay && FSpaceDailyLife::Squeezes(*this) ? FMath::Max(42.0 - Far, 0.0) : Room - Far;
			Push -= Dir * In * (!Npc || (bTheyStay && !bStays) ? 1.0 : bStays && !bTheyStay ? 0.0 : 0.5);
		}
		// In the way, ahead and close: step round them, on the side they are not. (Who has seen them in time is on the way round already.)
		if (Speed > 0.0 && !bLooksAhead && !(Npc && FSpaceDailyLife::GoesRound(*this)) && !Move.IsNearlyZero() && FVector::DotProduct(Dir, Move) > 0.7 && Far < (Speed > 250.0 ? 170.0 : bCommits ? 75.0 : 120.0) && !(Npc && FSpaceDailyStreet::Together(*this, *Npc)))
		{
			Aside += Side * (FVector::DotProduct(Dir, Side) > 0.0 ? -1.0 : 1.0);
		}
	}
	// (Begun and ended as a step is, and at a run a slant and not a leap.)
	static const bool bPriorAside = FParse::Param(FCommandLine::Get(), TEXT("PriorAside"));
	const FVector Slant = bLooksAhead ? Side * RunLane.Choose(InTheWay.GetData(), InTheWay.Num(), Speed, Dt) : Aside.GetSafeNormal() * Speed * (bPriorAside || Speed < 250.0 ? 0.9 : 0.45);
	SteppingAside = bPriorAside ? Slant : FMath::VInterpConstantTo(SteppingAside, Slant, Dt, 900.f);
	Push += SteppingAside * Dt;
	if (Push.IsNearlyZero())
	{
		return;
	}
	Push = Push.GetClampedToMaxSize(FMath::Max(420.0 * Dt, 2.0));
	// Never through a wall, bollard, or off a ledge to make room.
	const FVector SafeUp = Up.IsNearlyZero() ? FVector::UpVector : Up.GetSafeNormal();
	const FQuat StandQuat = FRotationMatrix::MakeFromZ(SafeUp).ToQuat();
	const FCollisionShape JostleCapsule = FCollisionShape::MakeCapsule(22.f, 60.f);
	FCollisionQueryParams Query(FName(TEXT("NpcJostle")), false, this);
	const auto& Surfaces = WalkableSurfaces(GetWorld(), Query);
	FHitResult Hit;
	const FVector From = FloorAt + SafeUp * 92.0;
	const auto Blocked = [&](const FVector& Step)
	{
		return GetWorld()->SweepSingleByChannel(Hit, From, From + Step + Step.GetSafeNormal() * 20.0, StandQuat, ECC_Visibility, JostleCapsule, Query, Surfaces);
	};
	if (Blocked(Push))
	{
		// Backed against a wall: along it instead (two pressed into a corner part sideways), or not at all.
		FVector Facade = Hit.ImpactNormal - SafeUp * FVector::DotProduct(Hit.ImpactNormal, SafeUp);
		Facade = Facade.GetSafeNormal();
		const FVector Slide = Push - Facade * FMath::Min(FVector::DotProduct(Push, Facade), 0.0);
		if (Facade.IsNearlyZero() || Slide.Size() < 0.5 || Blocked(Slide))
		{
			if (bLooksAhead) { RunLane.Blocked(FVector::DotProduct(Push, Side)); SteppingAside = FVector::ZeroVector; }
			return;
		}
		Push = Slide;
	}
	FVector JostleFloor;
	if (FloorUnder(FloorAt + Push, JostleFloor) && FMath::Abs(FVector::DotProduct(JostleFloor - FloorAt, SafeUp)) <= 35.0)
	{
		FloorAt = JostleFloor;
	}
}

void ASpaceNpc::GoTo(const FVector& ToCm)
{
	bPavementRoute = false;
	Way.Reset();
	if (Site)
	{
		Way = Site->Route(FloorAt, ToCm);
	}
	if (Way.IsEmpty())
	{
		Way.Add(ToCm);
	}
	StuckFor = 0.0;
}

bool ASpaceNpc::WalkPavement(const double Dt, double& Speed, FVector& Look)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpacePavementWalk);
	static const bool bReport = FParse::Param(FCommandLine::Get(), TEXT("TracePassers"));
	using SpacePavement::FPair;
	const double Desired = Speed*SpaceWalks::Pace(AppearanceSeed, Speed, GetActorScale3D().Z*SpaceWalks::LegShare(BodyMesh()), Daily && Daily->Laden(), Mood == EMood::Calm && !(Daily && Daily->Company()), Urge());
	Speed = 0.;
	MoveDir = FVector::ZeroVector;
	if (Dt <= 0. || !GetWorld() || Way.IsEmpty()) { return !Way.IsEmpty(); }
	const bool bFresh = PavementFrame == MAX_uint64 || !PavementNode.Equals(Way[0], .01);
	if (bFresh) { PavementFrom = FloorAt; PavementNode = Way[0]; }
	if (bFresh || PavementFrame + 1 != GFrameCounter)
	{
		Pavement = {};
		// (They may be under way already: FSpaceBodySteps::SetsOff.)
		static const bool bPriorStart = !FParse::Param(FCommandLine::Get(), TEXT("StreetStart")) || FParse::Param(FCommandLine::Get(), TEXT("PriorStreetStart"));
		StreetVelocity = bPriorStart || !bIsMetaHumanBody ? FVector::ZeroVector : FVector::VectorPlaneProject(Coast.Goes(), Up).GetClampedToMaxSize(Desired);
		Pavement.Pace = StreetVelocity.Size();
	}
	PavementFrame = GFrameCounter;
	const auto Finish = [&](bool bArrived)
	{
		if (bReport)
		{
			UE_LOG(LogTemp, Display, TEXT("PAVEMENT id=%d arrived=%d peak=%.2f nearest=%.2f remaining=%.1f"),
				SmartClaimantId, int32(bArrived), WalkPeak, WalkClosest < 327.f ? WalkClosest : -1.f, FVector::Dist(FloorAt,ErrandAt));
		}
		bPavementRoute = false;
		StuckFor = 0.;
		Way.Reset();
		if (!bArrived) { ErrandFor = .65; }
		return false;
	};
	const FVector Vertical = Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	FVector Axis, Right;
	const auto Local = [&](const FVector& V) { return FPair{V.Dot(Axis), V.Dot(Right)}; };
	const auto World = [&](FPair V) { return Axis*V.X + Right*V.Y; };
	SpacePavement::FLeg Course{};
	for (;;)
	{
		Axis = FVector::VectorPlaneProject(PavementNode - PavementFrom, Vertical).GetSafeNormal(UE_SMALL_NUMBER, Facing);
		Right = Vertical.Cross(Axis);
		Course = {Local(PavementNode-FloorAt), Way.Num()>1 ? Local(Way[1]-PavementNode) : FPair{},
			Way.Num()==1, 34. + GetTypeHash(Called)%9};
		if (!Course.Passed()) { break; }
		if (FMath::Abs(Vertical.Dot(PavementNode-FloorAt)) > 48.) { return Finish(false); }
		Way.RemoveAt(0);
		if (Way.IsEmpty()) { return Finish(true); }
		PavementFrom = PavementNode;
		PavementNode = Way[0];
		StuckFor = 0.;
	}
	SpacePavement::FCrossing Street;
	USpaceAnimInstance* Observer=Body && bIsMetaHumanBody && SpaceAttention::WalkingTurns()
		? Cast<USpaceAnimInstance>(Body->GetAnimInstance()) : nullptr;
	if (Observer && (!Observer->bLocalAttention || Observer->Bridge.Encounter.Remaining>0.f)) { Observer=nullptr; }
	const ASpaceNpc* Passing=nullptr;
	double BestApproach=0.;
	for (AActor* Other : Everyone(GetWorld()))
	{
		if (Other == this || !IsValid(Other) || Other->IsHidden()) { continue; }
		const auto* Npc = Cast<ASpaceNpc>(Other);
		if (Npc && (!Npc->IsUpright() || Npc->bAway || FSpaceDailyStreet::Together(*this, *Npc))) { continue; }
		const FVector Gap = (Npc ? Npc->Feet() : Other->GetActorLocation()-Vertical*90.) - FloorAt;
		if (Gap.SizeSquared() > 326.*326.+120.*120. || FMath::Abs(Vertical.Dot(Gap)) > 120.) { continue; }
		const FVector Velocity = Npc ? Npc->StreetVelocity : Other->GetVelocity();
		Street.Notice({Local(Gap), Local(Velocity), Npc ? 60. : 72., !Npc || Npc->GetUniqueID() < GetUniqueID()});
		if (Observer && Npc && Npc->HasAppearance()
			&& FMath::Abs(Vertical.Dot(Gap))<39.)
		{
			const double Range=Gap.Size();
			const double Closing=Gap.Dot(StreetVelocity-Velocity)/FMath::Max(1.,Range);
			const double Score=Observer->Passer.Score(Npc->GetUniqueID(),Range,Gap.Dot(Facing),Closing,AppearanceSeed);
			if (Score>BestApproach)
			{
				BestApproach=Score;
				Passing=Npc;
			}
		}
	}

	FCollisionQueryParams Query(FName(TEXT("NpcPavement")), false, this);
	const auto& Surfaces = WalkableSurfaces(GetWorld(), Query);
	const auto Shape = FCollisionShape::MakeCapsule(26.f, static_cast<float>(SpacePavement::SweepHalf));
	const FQuat Stand = FRotationMatrix::MakeFromZ(Vertical).ToQuat();
	const FVector From = FloorAt + Vertical*SpacePavement::SweepCenter;
	FVector Landing = FloorAt;
	const auto Probe = [&](FPair Delta, double Extra, FPair& Wall, double& Open)
	{
		const FVector Step = World(Delta);
		FHitResult Hit;
		if (GetWorld()->SweepSingleByChannel(Hit, From, From+Step+Step.GetSafeNormal()*Extra, Stand,
			ECC_Visibility, Shape, Query, Surfaces))
		{
			Wall = Local(Hit.ImpactNormal).Unit();
			Open = Extra > 0. ? FMath::Clamp((Hit.Distance-Step.Size())/Extra, 0., 1.) : 0.;
			return false;
		}
		FVector Floor;
		if (!FloorUnder(FloorAt+Step, Floor, true)) { return false; }
		const double Rise = Vertical.Dot(Floor-FloorAt);
		if (FMath::Abs(Rise) > SpacePavement::MaxCurbCm) { return false; }
		// Check the full swept height at the raised landing as well.
		if (Rise>5. && GetWorld()->OverlapBlockingTestByChannel(From+Step+Vertical*Rise,
			Stand,ECC_Visibility,Shape,Query,Surfaces)) { return false; }
		Landing = FloorAt + Step + Vertical*Rise;
		return true;
	};
	const FPair Step = Pavement.Step(Dt, Desired, Course, Local(StreetVelocity), Street, Probe);
	const FPair Aim = Course.Aim();
	if (bReport)
	{
		WalkPeak = FMath::Max(WalkPeak, float(Step.Size()));
		for (int32 I=0; I<Street.Count; ++I)
		{
			WalkClosest = FMath::Min(WalkClosest, float((Street.Nearby[I].Offset-Step).Size()));
		}
	}
	// Measure animation from the single accepted displacement. The
	// shoulders can keep facing the path through a small side/back step.
	FloorAt = Landing;
	MoveDir = World(Step).GetSafeNormal();
	Speed = Step.Size()/Dt;
	Look = World(Aim) + MoveDir*FMath::Min(1., Speed/80.)*.68;
	if (Observer)
	{
		Observer->Corner.Preview=Course.CanRound()
			? SpaceAttention::FRounding::Ahead(Course.Goal.Size(),FMath::Atan2(Course.Next.Y,Course.Next.X),Speed)
			: 0.;
		if (Observer->Passer.Advance(Dt,AppearanceSeed,Passing && Speed>18.,Passing ? Passing->GetUniqueID() : 0u,
			[&]()
			{
				FCollisionQueryParams Sight(TEXT("CrossingEyes"),false,this);
				Sight.AddIgnoredActor(Passing);
				const auto& SightSurfaces=WalkableSurfaces(GetWorld(),Sight);
				return !GetWorld()->LineTraceTestByChannel(GetActorLocation()+Vertical*64.,
					Passing->GetActorLocation()+Vertical*64.,ECC_Visibility,Sight,SightSurfaces);
			}))
		{
			Observer->PasserTarget=Passing->TalkPoint()+Vertical*6.;
		}
	}
	StuckFor = Step.Dot(Aim) < 3.*Dt ? StuckFor + Dt : FMath::Max(0., StuckFor-2.*Dt);
	if (StuckFor > 4.2) { return Finish(false); }
	return true;
}

bool ASpaceNpc::FollowRoute(const double Speed, const double Dt)
{
	// (A step after a take undoes none of the route's own.)
	if (FSpaceBodySteps::Goes(*this, Dt)) { GetNpcCombatState(this).WentBy = FVector::ZeroVector; return true; }
	MoveDir = FVector::ZeroVector;
	const bool bStair=FSpaceDailyLife::SeenCm(*this)<6500. && WalkingFlight(Site,FloorAt);
	while (Way.Num() > 0)
	{
		const FVector Gap = Way[0] - FloorAt;
		const FVector Flat = Gap - Up * FVector::DotProduct(Gap, Up);
		// In sight they round a corner in their own stride and walk the last step out: put on each point from a foot
		// away, everybody in the street jumped forward at every turn. (Unless something keeps them from the very spot.)
		static const bool bPriorSnap = FParse::Param(FCommandLine::Get(), TEXT("PriorRouteSnap"));
		const bool bSnaps = bPriorSnap || FSpaceDailyLife::SeenCm(*this) > 6500.;
		const double Near = bStair ? 6. : bSoftSteps && !bSnaps && Way.Num() == 1 && StuckFor < .3 ? 4. : FMath::Max(30., FSpaceBodySteps::Early(*this, Speed));
		if (Flat.Size() > FMath::Max(Near, Speed * Dt))
		{
			break;
		}
		if (bSoftSteps && !bStair && (bSnaps || Flat.Size() < FMath::Max(4.5, Speed * Dt + .5)))
		{
			FloorAt = Way[0];
			PutBy = TEXT("a point of their way");
		}
		Way.RemoveAt(0);
	}
	if (Way.IsEmpty())
	{
		return false;
	}
	// (Far off they go in straight lines from point to point, and stand on the last one. At the edge of the field one lay 84 cm in the land, and so did who had
	// fled to it. In a fight or away from one each is brought onto the land as they set off for it; the calm keep to their own walks.)
	static const bool bPriorLanded = FParse::Param(FCommandLine::Get(), TEXT("PriorSunk"));
	if (!bPriorLanded && Mood != EMood::Calm && !Way[0].Equals(LandedCm, .1) && !OnFlightDeck() && !ShipAboard() && FSpaceDailyLife::SeenCm(*this) < 40000.)
	{
		Way[0] += Up*LandOver(Way[0]);
		LandedCm = Way[0];
	}
	if (!bStair && (Mood == EMood::Search || Mood == EMood::Flee) && !RouteRound()) { StuckFor = 0.; Way.Reset(); return false; }
	const FVector Gap = Way[0] - FloorAt;
	const FVector Flat = (Gap - Up * FVector::DotProduct(Gap, Up));
	FVector Dir = Flat.GetSafeNormal();
	if (bSoftSteps && NearCm > 6500.0 && FSpaceDailyLife::SeenCm(*this) > 6500.0)
	{
		// Far from the viewer (> 65 m): follow pre-validated walk graph at reduced trace cost.
		// Within 65 m of the viewer, always run full capsule-swept Advance() so no visible NPC ever clips a wall or prop!
		const double Step = FMath::Min(Speed * Dt, Flat.Size());
		const FVector Onward = FloorAt + Gap * (Step / FMath::Max(Flat.Size(), 1.0));
		FVector Floor;
		FloorAt = FSpaceDailyLife::SeenCm(*this) < 12000.0 && FloorUnder(Onward, Floor) && FMath::Abs(FVector::DotProduct(Floor - Onward, Up)) < 45.0 ? Floor : Onward;
		PutBy = FloorAt.Equals(Onward, .01) ? TEXT("the straight line to a point of their way") : TEXT("their own steps");
		MoveDir = Dir;
		return true;
	}
	if (!bStair && FSpaceBodySteps::Begins(*this, Speed, Dir, Flat.Size(), Dt)) { return true; }
	if (!bStair && Mood == EMood::Search && bGunShown)
	{
		// (Looking for somebody with the weapon in hand, they set off as in a fight.)
		double Left = Flat.Size(), Pace = Coast.Goes().Size();
		for (int32 I = 1; I < Way.Num(); ++I) { Left += FVector::Dist(Way[I], Way[I-1]); }
		// (Barred, that step was none: counted as one, somebody set off into a chest-high wall every half second for eight seconds.)
		const EStrode Strode = Strides(Dir, Flat, Left, Speed, Dir, FVector::ZeroVector, Pace, Dt);
		if (Strode == EStrode::Yes || (Strode == EStrode::Blocked && !RoundsWalls())) { StuckFor = 0.; return true; }
	}
	double Goes = Speed;
	if (!bStair) { FSpaceBodySteps::Rounds(*this, Dir, Flat.Size(), Goes, Dt); }
	if (!bStair && !OnFlightDeck()) { FSpaceDailyLife::PassBy(*this, Dir, Goes, Dt); if (Way.IsEmpty()) { return false; } }
	// About to go the other way they come round first, and go then: walking off at once, with the body still turning, was a squat with crossed legs.
	static const bool bPriorRound = FParse::Param(FCommandLine::Get(), TEXT("PriorRoundFirst"));
	double May = 1.;
	if (!bPriorRound && bIsMetaHumanBody && Mood == EMood::Calm && !bStair && !OnFlightDeck() && Flat.Size() > 30.)
	{
		May = SpaceBody::MayGo(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Facing.Dot(Dir), -1., 1.))), Coast.Goes().Size());
		RoundFor = May < .5 ? RoundFor+Dt : 0.;
		if (RoundFor > 1.8) { May = 1.; } // (something else keeps them from turning)
	}
	double Runs = bStair || OnFlightDeck() || ShipAboard() ? Goes : GatherSpeed(Goes, Dt);
	// (On an errand the body is exactly where they are, with no spring between: they set off over a step, not from one frame to the next. Told follows half as fast as this asks.)
	static const bool bPriorErrandStart = FParse::Param(FCommandLine::Get(), TEXT("PriorErrandStart"));
	if (!bPriorErrandStart && Daily && Daily->Errand && bIsMetaHumanBody && Mood == EMood::Calm && !bStair && !OnFlightDeck() && !ShipAboard() && Dt > 0. && Dt < .1) { Runs = FMath::Min(Runs, Coast.Told.Size()+12.+400.*Dt); }
	// (Nobody takes three steps up at the pace of the street, two at a time with bent knees: SpaceBodyStairs.h.)
	if (SpaceStairs::On() && Mood == EMood::Calm && bIsMetaHumanBody && Runs < 200.)
	{
		const USkeletalMeshComponent* Legs = BodyMesh();
		const USpaceAnimInstance* Seen = Legs ? Cast<USpaceAnimInstance>(Legs->GetAnimInstance()) : nullptr;
		if (Seen && Seen->FlightFrame+2 >= GFrameCounter) { Runs = FMath::Min(Runs, Seen->FlightPaceCm); }
	}
	const FVector Stood = FloorAt;
	PutBy = TEXT("their own steps");
	if (May < .02) { MoveDir = Dir; StuckFor = 0.; }
	else if (Advance(Dir, Runs*May, Dt))
	{
		// A point behind a wall: one step goes towards it, the next slides along the wall straight back, and each of them succeeds. Somebody running
		// from a fight shook to and fro on one spot like that for good. A step that undoes the last one is not taken, and they are stuck.
		static const bool bPriorShuttle = FParse::Param(FCommandLine::Get(), TEXT("PriorShuttle"));
		FNpcCombatRuntimeState& Path = GetNpcCombatState(this);
		const FVector Step = FVector::VectorPlaneProject(FloorAt-Stood, Up);
		const bool bSame = FVector::DistSquared(Path.WentTo, Way[0]) < 1.;
		if (!bPriorShuttle && bSame && !bStair && Step.Size() > 1. && (Step.GetSafeNormal() | Path.WentBy) < -.7)
		{
			FloorAt = Stood;
			MoveDir = Dir;
			StuckFor += Dt;
			// (In fear of their life they do not stand at a wall and think it over: down, where they are.)
			if (Mood == EMood::Flee || StuckFor > 1.6) { StuckFor = 0.; Path.WentBy = FVector::ZeroVector; Way.Reset(); return false; }
			return true;
		}
		if (Step.Size() > .5) { Path.WentBy = Step.GetSafeNormal(); }
		Path.WentTo = Way[0];
		StuckFor = 0.0;
	}
	else
	{
		if (GetNpcCombatState(this).JamRest > 0. && !bStair) { StuckFor = 0.; Way.Reset(); return false; } // (the way there leads nowhere: Advance)
		StuckFor += Dt;
		MoveDir = Dir;
		if (StuckFor > 1.6)
		{
			if (bStair)
			{
				// The normal schedule can route out of the passage on foot.
				// Never resolve a stair stand-off by skipping to a waypoint.
				Way.Reset();
				StuckFor=0.;
				return false;
			}
			// Never teleport through a solid wall when wedged! Verify waypoint clearance or abort the blocked route.
			const FVector SafeUp = Up.IsNearlyZero() ? FVector::UpVector : Up.GetSafeNormal();
			FVector SafeWayFloor;
			bool bWayClear = false;
			if (GetWorld() && FloorUnder(Way[0], SafeWayFloor)
				&& FMath::Abs(FVector::DotProduct(SafeWayFloor - FloorAt, SafeUp)) <= 48.0)
			{
				FCollisionQueryParams Query(FName(TEXT("NpcUnwedge")), false, this);
				const auto& Surfaces = WalkableSurfaces(GetWorld(), Query);
				FHitResult SweepHit;
				const FQuat StandQuat = FRotationMatrix::MakeFromZ(SafeUp).ToQuat();
				bWayClear = !GetWorld()->SweepSingleByChannel(
					SweepHit,
					FloorAt + SafeUp * 92.0,
					SafeWayFloor + SafeUp * 92.0,
					StandQuat,
					ECC_Visibility,
					FCollisionShape::MakeCapsule(22.f, 58.f),
					Query, Surfaces);
			}
			StuckFor = 0.0;
			if (bWayClear)
			{
				FloorAt = SafeWayFloor;
				Way.RemoveAt(0);
			}
			else
			{
				Way.Reset();
				return false;
			}
		}
	}
	return true;
}

double ASpaceNpc::LandOver(const FVector& AtCm) const
{
	const ASpaceGameMode* Game = GetWorld() ? GetWorld()->GetAuthGameMode<ASpaceGameMode>() : nullptr;
	const APlanetActor* Planet = Game ? Game->BodyAt(AtCm) : nullptr;
	if (!Planet) { return 0.; }
	const double High = (Planet->GroundUnder(AtCm)-AtCm) | Up;
	if (FMath::Abs(High) < 20. || FMath::Abs(High) > 260.) { return 0.; }
	// (On something built they stand rightly, however the land lies about it: a deck over it, a cellar under it.)
	FCollisionQueryParams Query(FName(TEXT("NpcLand")), false, this);
	const auto& Surfaces = WalkableSurfaces(GetWorld(), Query);
	Query.AddIgnoredActor(Planet);
	FHitResult Hit;
	return GetWorld()->LineTraceSingleByChannel(Hit, AtCm+Up*60., AtCm-Up*45., ECC_Visibility, Query, Surfaces) || GetWorld()->LineTraceSingleByChannel(Hit, AtCm+Up*100., AtCm+Up*(FMath::Max(High, 0.)+230.), ECC_Visibility, Query, Surfaces) ? 0. : High;
}

/**
 * The net under all that sets where somebody stands: whoever has come to a stand asks no more for the floor, and FloorUnder never looks for one more than 65 cm
 * up. Somebody who had fled stood in a meadow to the waist for twenty seconds. It says who, how deep and what had put them there, so that it hides nothing.
 */
void ASpaceNpc::OntoDrawnLand(const double Dt, const double Speed)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorSunk")), bTrace = FParse::Param(FCommandLine::Get(), TEXT("CoverTrace"));
	const bool bStops = Speed <= 0. && LandPace > 0.;
	LandPace = Speed;
	if (!GetWorld() || Berth || Sitting > 0. || OnFlightDeck() || ShipAboard() || IsOutOfIt()) { LandBy = 0.; return; }
	LandIn -= Dt;
	if (LandIn <= 0. || bStops)
	{
		LandIn = .8+.05*(GetUniqueID()%9);
		LandBy = 0.;
		if (FSpaceDailyLife::SeenCm(*this) > 12000.) { return; }
		const double High = LandOver(FloorAt);
		if (High == 0.) { return; }
		if (bTrace)
		{
			const FNpcCombatRuntimeState* Fought = FindNpcCombatState(this);
			// (And what the floor they asked for is made of, and where the land is drawn there: a coarse piece of it is a floor that lies too deep.)
			const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
			const APlanetActor* Planet = Game ? Game->BodyAt(FloorAt) : nullptr;
			FCollisionQueryParams Query(FName(TEXT("NpcSunk")), false, this);
			const auto& Surfaces = WalkableSurfaces(GetWorld(), Query);
			FHitResult Hit;
			const bool bMet = GetWorld()->LineTraceSingleByChannel(Hit, FloorAt+Up*400., FloorAt-Up*190., ECC_Visibility, Query, Surfaces);
			double Drawn = 0.; int32 Level = -1;
			const bool bDrawnLand = Planet && Planet->VisibleGround(FloorAt+Up*600., Drawn, Level);
			UE_LOG(LogTemp, Display, TEXT("[sunk floor] %u: from above the first thing met is %s %s, %.0f cm over their feet; the land is drawn %.0f cm over them (%d, detail %d); feet at %s"), GetUniqueID(),
				bMet ? *GetNameSafe(Hit.GetActor()) : TEXT("nothing"), bMet ? *GetNameSafe(Hit.GetComponent()) : TEXT(""), bMet ? (Hit.ImpactPoint-FloorAt) | Up : 0.,
				bDrawnLand ? Drawn+600. : 0., bDrawnLand ? 1 : 0, Level, *FloorAt.ToCompactString());
			UE_LOG(LogTemp, Display, TEXT("[sunk] %u %s %.0f cm %s the land, %s; put there by %s; mood %d, crouched %.1f, help %d, after %d; seen from %.0f m"), GetUniqueID(), bStops ? TEXT("comes to a stop") : Speed > 0. ? TEXT("walks") : TEXT("stands"), FMath::Abs(High),
				High > 0. ? TEXT("in") : TEXT("over"), Body && Body->WasRecentlyRendered(.25f) ? TEXT("in view") : TEXT("not in view"), PutBy, static_cast<int32>(Mood), Crouch, Fought ? static_cast<int32>(Fought->Acts.Help) : -1, Fought ? static_cast<int32>(Fought->Acts.After) : -1, FSpaceDailyLife::SeenCm(*this)*.01);
		}
		if (Speed <= 0. && !bPrior) { LandBy = High; LandFor = 0.; }
	}
	if (FMath::Abs(LandBy) > .5 && Speed <= 0.)
	{
		// (At once only while nobody has them in the picture. In view they come up as one steps up, slow, quick and slow again, and never all at once.)
		constexpr double Long = .62;
		const bool bDrawn = Body && Body->WasRecentlyRendered(.25f);
		const double Was = FMath::SmoothStep(0., 1., LandFor/Long);
		LandFor = bDrawn ? LandFor+FMath::Min(Dt, .05) : Long;
		const double Now = FMath::SmoothStep(0., 1., LandFor/Long), By = Now >= 1. || Was >= 1. ? LandBy : LandBy*(Now-Was)/(1.-Was);
		FloorAt += Up*By;
		LandBy -= By;
	}
}

void ASpaceNpc::Present(const double Dt, const double Speed, const FVector& InMove, const FVector& Look, const bool bArmed)
{
	OntoDrawnLand(Dt, Speed);
	const FSpaceFightCost::FScope Cost(FSpaceFightCost::Present);
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceResidentPose);
	TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(SpaceResidentPoseFull, !bDistantBody);
	const FVector Move = (InMove - Up * FVector::DotProduct(InMove, Up)).GetSafeNormal();
	FVector Want = (Look - Up * FVector::DotProduct(Look, Up)).GetSafeNormal();
	// (Whoever takes up a weapon or goes to look has got up for it: TickFlee.)
	static const bool bPriorFleeSeat = FParse::Param(FCommandLine::Get(), TEXT("PriorFleeSeat"));
	if (!bPriorFleeSeat && Sitting > 0. && !Berth && !bHasSmartClaim && Mood != EMood::Calm && Mood != EMood::Flee) { Sitting = FMath::FInterpConstantTo(Sitting, 0., Dt, 3.5); }
	if (Want.IsNearlyZero())
	{
		Want = Speed > 0.0 && !Move.IsNearlyZero() ? Move : Facing;
	}
	FSpaceDailyLife::Own(*this, Want, Speed, Dt, bArmed);
	Facing = (Facing - Up * FVector::DotProduct(Facing, Up)).GetSafeNormal(UE_SMALL_NUMBER, Want);
	USpaceAnimInstance* Pose = Cast<USpaceAnimInstance>(Body->GetAnimInstance());
	static const bool bLocalResponses = !FParse::Param(FCommandLine::Get(),TEXT("LegacyResidentAttention"));
	static const bool bPriorStepOut = FParse::Param(FCommandLine::Get(), TEXT("PriorStepOut"));
	bool bTurningToTalk = false;
	const bool bLands = !bArmed && FSpaceBodySteps::Lands(*this, Speed, Want, Dt);
	if (Pose)
	{
		Pose->bLocalAttention = bLocalResponses && bIsMetaHumanBody && !bRemotePosePaused && !bArmed
			&& Mood==EMood::Calm && !bFighter && !bCrew && !bStreetcarDriver && !OnDayTrip() && !Leading()
			&& (NearCm<910. || (Pose->Bridge.ViewerDistanceCm>0.f && Pose->Bridge.ViewerDistanceCm<910.f));
		if (!Pose->bLocalAttention || PavementFrame!=GFrameCounter || Pose->Bridge.Encounter.Remaining>0.f)
		{
			Pose->Corner.Preview=0.;
			Pose->Passer={};
		}
		if (Pose->bLocalAttention && Sitting<.1 && Crouch<.1 && !IsArrivedAtSmartSlot() && !CounterMotion.Active)
		{
			const bool bAddressed=bInDialogue || StreetPeer.IsValid() || Greeting.Held>=.18;
			const double Angle=FMath::Atan2((Facing^Want).Dot(Up),Facing.Dot(Want));
			double Delta=0.;
			bTurningToTalk=Pose->Address.Advance(Dt,bLands && !Pose->Address.Turning ? 0. : Angle,bPriorStepOut ? Speed : FMath::Max(Speed,Coast.Goes().Size()),bAddressed,AppearanceSeed,Delta);
			if (bTurningToTalk) { Facing=FQuat(Up,Delta).RotateVector(Facing); }
		}
		else { Pose->Address={}; }
	}
	if (Pose) { Pose->RoundFrame = GFrameCounter; Pose->RoundLeft = Speed <= 0. && !bArmed && Mood == EMood::Calm ? FMath::Acos(FMath::Clamp(Facing.Dot(Want), -1., 1.)) : -1.; }
	const bool bByTake = FSpaceBodySteps::Owns(*this) || (Speed <= 0. && !bArmed && FSpaceBodySteps::Turns(*this, Want, Dt));
	bool bByFight = GetNpcCombatState(this).Cover.Steps.Owns(); // (the first strides of a run: SpaceCoverFight.inl)
	bool bWalksOn = false;
	if (!bByFight && bArmed && Pose && !bByTake && !bTurningToTalk && FSpaceFightSteps::On() && FightActsOn())
	{
		// On their feet out in the open they step round to whoever it is. (Behind something, on a knee, on the ground or hurt in the leg the feet are somebody else's business.)
		FSpaceCoverMind& Turner = GetNpcCombatState(this).Cover;
		const FSpaceFightActs& Does = GetNpcCombatState(this).Acts;
		const bool bUpright = bIsMetaHumanBody && !bRemotePosePaused && !Berth && !OnFlightDeck() && !ShipAboard() && !bHasSmartClaim && Sitting <= 0. && Crouch < .1
			&& !Turner.On() && Turner.Weight <= 0. && !Does.bFloored && !Does.Vaulting() && Does.ReelFor <= 0. && Does.ThrowFor < 0. && Does.SwapFor < 0. && Does.Help == FSpaceFightActs::EHelp::None && Does.After != FSpaceFightActs::EAfter::Kneel
			&& Does.Body.Prone < .01 && Does.Body.ProneUp < .01 && Does.Body.Slide < .01 && Does.Body.OverLegs < .01 && FMath::Max(Does.Body.Limp[0], Does.Body.Limp[1]) < .35;
		// (Standing over somebody who gave up, or watching whether it is over, they were statues.)
		const bool bStands = bUpright && Speed <= 0. && Coast.Goes().Size() < 14., bAtEase = bStands && (Does.After == FSpaceFightActs::EAfter::Guard || Does.After == FSpaceFightActs::EAfter::Watch) && Does.AfterFor > 2.5 && FVector::DotProduct(Facing, Want) > .86;
		if (bAtEase) { bByFight = Turner.Steps.Rests(Facing, StepsAs(), Dt, static_cast<uint32>(PersonId)); }
		if (bStands && !bAtEase) { bByFight = Turner.Steps.Turns(Facing, Want, StepsAs(), Dt); }
		else if (bAtEase) {}
		else { Turner.Steps.Drop(); }
		if (bByFight) { Turner.FaceTurn = 0.; }
		bWalksOn = bUpright && !bByFight;
	}
	if (!bByFight && Pose && Pose->Stepping.bArmed) { Pose->Stepping.Clip = nullptr; } // (over: from this frame on it is the gait again)
	if (!bTurningToTalk && !bByTake && !bByFight && !bLands)
	{
		double Turn = FMath::Min(1.0, (bArmed ? 7.0 : 4.5) * Dt);
		const FSpaceCoverMind* Mind = CoverMind();
		if (Mind && (Mind->Frame == GFrameCounter || (bArmed && FightActsOn() && !Berth)))
		{
			// Setting off the other way takes a stride or two: nobody spins on the spot. (Behind something they have turned already.)
			const double Left = FMath::Acos(FMath::Clamp(FVector::DotProduct(Facing, Want), -1.0, 1.0));
			const double Sign = FVector::DotProduct(FVector::CrossProduct(Facing, Want), Up) < 0. ? -1. : 1.;
			if (Mind->bTurnsLow && FSpaceFightSteps::Low()) { Turn = 0.; } // (the next moment the clip has them)
			else if (GetNpcCombatState(this).Cover.Back(Body, Dt); !Mind->On() || Mind->Frame != GFrameCounter) { Turn = Left > .001 ? FMath::Clamp(GetNpcCombatState(this).Cover.TurnBy(Left*Sign, Dt, Speed)*Sign/Left, -1., 1.) : 1.; }
		}
		// (Whatever the mood: a guard who had just lowered the rifle was neither calm nor armed, and swung round in three frames.)
		else { Turn = FSpaceDailyLife::EaseTurn(*this, FMath::Acos(FMath::Clamp(FVector::DotProduct(Facing, Want), -1.0, 1.0)), Turn, Dt, bArmed || Mood != EMood::Calm); }
		// (Who has just stopped walks the last step out and turns then: turned side-on at a full pace, their calves went through each other.)
		if (!bPriorStepOut && bIsMetaHumanBody && !bArmed && Mood == EMood::Calm && Speed <= 0.)
		{
			const FVector Going = FVector::VectorPlaneProject(Coast.Goes(), Up);
			if (Going.Dot(Want) < Going.Dot(Facing)) { Turn *= 1.-FMath::SmoothStep(30., 85., Going.Size()); }
		}
		Facing = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Facing, Want), Turn).RotateVector(Facing).GetSafeNormal();
	}
	Facing = (Facing - Up * FVector::DotProduct(Facing, Up)).GetSafeNormal(UE_SMALL_NUMBER, Want);
	StreetVelocity = Move*(GatherFrame == GFrameCounter ? FMath::Min(Speed, Gathered) : Speed);
	const FSpaceCoverMind* Holding = CoverMind();
	const bool bAgainstCover = Holding && Holding->On() && Holding->Frame == GFrameCounter;
	const FVector Unpushed = FloorAt;
	if (!OnFlightDeck() && PavementFrame != GFrameCounter && !bAgainstCover) { Jostle(Dt, Speed, Move); }
	FSpaceBodySteps::Held(*this, Speed, FloorAt-Unpushed, Dt);
	// Their place moves by steps in the plan; the body gets under way, and runs out over its last step (SpaceBodyCoast.h). Not on stairs, behind cover, with a load or at a seat.
	static const bool bPriorCoast = FParse::Param(FCommandLine::Get(), TEXT("PriorBodyCoast"));
	const bool bExact = bPriorCoast || ((bByTake || bByFight) && Coast.Off.IsZero()) || !bIsMetaHumanBody || FSpaceDailyLife::SeenCm(*this) > 6500. || bAgainstCover || GoingOver() || bHasSmartClaim || CounterMotion.Active || Sitting > 0. || bAway || (Daily && Daily->Errand) || WalkingFlight(Site, FloorAt);
	FVector Went = StreetVelocity;
	if (!bExact && !OnFlightDeck() && !ShipAboard() && Dt > 0.)
	{
		// (By where they get to, and not by what they were told: against a wall, or pushed aside by somebody. A leap to a far place is neither.)
		const FVector Real = FVector::VectorPlaneProject(FloorAt-WalkedFrom, Up)/Dt;
		if (Real.Size() < 450.+1.5*Speed) { Went = Real; }
	}
	// (On an errand their place is exact, and they may be slower than they were told, with a load or behind somebody: the legs go by the way they made as well. Close by the gait measures that itself.)
	static const bool bPriorErrandPace = FParse::Param(FCommandLine::Get(), TEXT("PriorErrandPace"));
	if (!bPriorErrandPace && bExact && !bByTake && !bByFight && bIsMetaHumanBody && Daily && Daily->Errand && Mood == EMood::Calm && Speed > 0. && Sitting <= 0. && !bAgainstCover && !GoingOver() && !bHasSmartClaim && !OnFlightDeck() && !ShipAboard() && Dt > 0. && Dt < .5)
	{
		const double Real = FVector::VectorPlaneProject(FloorAt-WalkedFrom, Up).Size()/Dt;
		if (Real < 1.6*Speed) { Went = StreetVelocity.GetSafeNormal()*FMath::FInterpTo(Coast.Told.Size(), Real, Dt, 14.); }
	}
	// (Pushed out of a wall or off a kerb's edge their place leaps by a hand's breadth, and the next step may take it straight back: the body follows and does not leap.)
	static const bool bPriorLeap = FParse::Param(FCommandLine::Get(), TEXT("PriorLeapEase"));
	const FVector Leap = FVector::VectorPlaneProject(FloorAt-WalkedFrom, Up)-StreetVelocity*Dt;
	const bool bLeaps = !bPriorLeap && !bPriorCoast && !bByTake && bIsMetaHumanBody && FSpaceDailyLife::SeenCm(*this) < 6500. && Dt > 0. && Dt < .1 && !OnFlightDeck() && !ShipAboard() && !bAgainstCover && !GoingOver() && Sitting <= 0.
		&& !WalkingFlight(Site, FloorAt) && Leap.Size() > 5.+.5*Speed*Dt && Leap.Size() < 40.;
	if (bLeaps) { Went = StreetVelocity; }
	// (In a captured step they go as fast as that goes. Told the pace of their walk through all of a stop, they stood there and counted as walking: the next
	// way they were given began with a second stop, a hop of a hand's breadth and back.)
	static const bool bPriorTakeSpeed = FParse::Param(FCommandLine::Get(), TEXT("PriorTakeSpeed"));
	// (Waiting to have stood before a turn counts as a step as well, and whoever has never taken one has none to ask: the game went down over it.)
	if (!bPriorTakeSpeed && bByTake && bExact && Steps.IsValid()) { Went = Steps->Going(); }
	WalkedFrom = FloorAt;
	Coast.Go(Went, bExact ? 0. : 1., Dt);
	if (bLeaps) { Coast.Off = (Coast.Off-Leap).GetClampedToMaxSize(40.); }
	if (bWalksOn) { GetNpcCombatState(this).Cover.Steps.Walks(Facing, FVector::VectorPlaneProject(Coast.Goes(), Up), StepsAs(), Dt); }
	const double ScaleZ = FMath::Max(GetActorScale3D().Z, 0.5);
	const double HalfHeightScaled = 90.0 * ScaleZ;
	const double Sat = FMath::SmoothStep(0.0, 1.0, Sitting);
	const double Down = SeatDrop * Sat + CrouchDropCm * FMath::SmoothStep(0.0, 1.0, Crouch) * (1.0 - Sat);
	const auto BenchPhase = BenchVisit && IsArrivedAtSmartSlot() ? SpaceBench::AnimatedPose(*BenchVisit) : SpaceBench::FSample{};
	if (BenchPhase.Active)
	{
		Facing = SpaceBench::Facing(ActiveSmartClaim,Up,BenchPhase.Root);
		SetActorLocationAndRotation(SpaceBench::FloorAt(ActiveSmartClaim,Up,BenchPhase.Root)+Up*HalfHeightScaled,
			FRotationMatrix::MakeFromZX(Up,Facing).ToQuat());
	}
	else if (bHasSmartClaim && bArrivedAtSmartSlot && ActiveSmartClaim.IsValid() && ActiveSmartClaim.bHasSeatHip)
	{
		const FVector StandLoc = FloorAt + Up * HalfHeightScaled;
		if (bIsMetaHumanBody)
		{
			// MetaHuman seated clips (GASP bench/chair & procedural cushion) keep SkeletalMesh root
			// ON THE FLOOR (Z=0) while SeatPelvisOffsetZ calibrates pelvis height to SeatHipWorldCm!
			// Project SeatHipWorldCm horizontally onto the seat's floor plane so feet never sink 41 cm underground!
			const double HipAboveFloor = FMath::Clamp(
				FVector::DotProduct(ActiveSmartClaim.SeatHipWorldCm - FloorAt, Up), 10.0, 95.0);
			const FVector SeatFloorProjected = ActiveSmartClaim.SeatHipWorldCm - Up * HipAboveFloor;
			const FVector SeatedActorLoc = SeatFloorProjected + Up * HalfHeightScaled;
			SetActorLocationAndRotation(
				FMath::Lerp(StandLoc, SeatedActorLoc, Sat),
				FRotationMatrix::MakeFromZX(Up, Facing).ToQuat());
		}
		else
		{
			SetActorLocationAndRotation(
				FMath::Lerp(StandLoc, ActiveSmartClaim.SeatHipWorldCm, Sat),
				FRotationMatrix::MakeFromZX(Up, Facing).ToQuat());
		}
	}
	else
	{
		// Keep MetaHuman feet grounded on FloorAt (seated/crouch poses lower pelvis in AnimInstance, not capsule Z).
		const double EffectiveDown = bIsMetaHumanBody ? 0.0 : Down;
		// A kerb taken at a run is 13 cm of height between one frame and the next: the body goes up it over a tenth of a second or so.
		static const bool bPriorKerb = FParse::Param(FCommandLine::Get(), TEXT("PriorKerb"));
		FNpcCombatRuntimeState& Kerb = GetNpcCombatState(this);
		// (Whoever runs from a fight as well: three of them popped up 20 cm at the same edge. Not on stairs, where every tread is a step like that.)
		if (!bPriorKerb && bIsMetaHumanBody && (Holding || Mood != EMood::Calm) && !OnFlightDeck() && !ShipAboard() && !WalkingFlight(Site, FloorAt))
		{
			const FVector Gone = FloorAt-Kerb.StoodAt;
			const double Rise = Gone | Up;
			const FVector Along = FVector::VectorPlaneProject(Gone, Up).GetSafeNormal(UE_SMALL_NUMBER, Facing);
			const auto OnFlight = [&]()
			{
				FCollisionQueryParams Query(FName(TEXT("NpcTreads")), false, this);
				const auto& Surfaces = WalkableSurfaces(GetWorld(), Query);
				return FeelsTreads() && SpaceTread::Flight([&](const double Ahead, double& Z) { return TreadAt(*GetWorld(), FloorAt+Along*Ahead, Up, Query, Surfaces, Z); });
			};
			if (FMath::Abs(Rise) > 4. && FMath::Abs(Rise) < 32. && FVector::VectorPlaneProject(Gone, Up).Size() < 70. && !OnFlight()) { Kerb.StepOffCm = FMath::Clamp(Kerb.StepOffCm-Rise, -32., 32.); }
			Kerb.StepOffCm *= FMath::Exp(-13.*FMath::Max(Dt, 0.));
		}
		else { Kerb.StepOffCm = 0.; }
		Kerb.StoodAt = FloorAt;
		SetActorLocationAndRotation(FloorAt + Coast.Off + Up * (HalfHeightScaled - EffectiveDown + Kerb.StepOffCm), FRotationMatrix::MakeFromZX(Up, Facing).ToQuat());
	}
	FNpcCombatRuntimeState& PresentState = GetNpcCombatState(this);
	const bool bCqcUnarmedNow = PresentState.bInHandToHandCqc;

	// Catch incoming damage for calm/searching/fleeing NPCs (TickFight already updates LastObservedHealth when fighting).
	if (PresentState.LastObservedHealth < 0.0)
	{
		PresentState.LastObservedHealth = Health;
	}
	else if (Health < PresentState.LastObservedHealth)
	{
		const double PresentDmg = PresentState.LastObservedHealth - Health;
		const bool bHasSource = Foe.IsValid() || !ThreatCm.IsNearlyZero();
		const FVector SourceWorldCm = Foe.IsValid() ? Foe->GetActorLocation() : ThreatCm;
		RecordNpcHitReact(PresentState, PresentDmg, GetActorLocation(), Facing, Up, SourceWorldCm, bHasSource);
		PresentState.LastObservedHealth = Health;
	}

	// Step holster / equip transition timers cleanly between unarmed/holstered and armed patrol/combat.
	if (PresentState.HolsterTimerSec > 0.0)
	{
		PresentState.HolsterTimerSec = FMath::Max(0.0, PresentState.HolsterTimerSec - Dt);
		if (PresentState.HolsterTimerSec <= 0.0 && PresentState.bPendingEquipAfterHolster)
		{
			PresentState.bPendingEquipAfterHolster = false;
			PresentState.EquipTimerSec = PresentState.EquipDurationSec;
		}
	}
	else if (PresentState.EquipTimerSec > 0.0)
	{
		PresentState.EquipTimerSec = FMath::Max(0.0, PresentState.EquipTimerSec - Dt);
	}

	WearHarness();
	const bool bStowed = (bBentToWork || PresentState.Acts.HaulsSlung()) && FightActsOn() && Mood != EMood::Calm; // (both hands are wanted for somebody on the ground)
	const bool bDesiredGunDrawn = !bCqcUnarmedNow && bFighter && GunBite > 0.0
		&& (bArmed || (!bStowed && (RawRole == TEXT("guard") || bHostile)) || PresentState.bCloseQuartersSidearm);
	const bool bDesiredPistol = (GunBite > 0.0 && GunReach < 9000.0) || PresentState.bCloseQuartersSidearm;

	// (Met with a weapon in hand, they have had it there all along: people used to appear and draw what they already held.)
	static const bool bPriorSpawnDraw = FParse::Param(FCommandLine::Get(), TEXT("PriorSpawnDraw"));
	if (!PresentState.bMet && !bPriorSpawnDraw) { PresentState.bWasWeaponDrawn = bDesiredGunDrawn; PresentState.bWasPistolDrawn = bDesiredPistol; }
	PresentState.bMet = true;
	// (Put away and drawn in a quarter of a second each, a whole movement ran at four times its speed and the free arm was left out in the air.)
	static const bool bPriorDrawPace = FParse::Param(FCommandLine::Get(), TEXT("PriorDrawPace"));
	if (bPriorDrawPace) { PresentState.HolsterDurationSec = .22; PresentState.EquipDurationSec = .28; }
	// (Going from one to the other in a fight has a movement of its own, with the weapon down by the leg. It was put away once more after that.)
	else if (PresentState.Acts.SwapFor >= 0.) { PresentState.bWasPistolDrawn = bDesiredPistol; }

	if (bDesiredGunDrawn && !PresentState.bWasWeaponDrawn)
	{
		PresentState.HolsterTimerSec = 0.0;
		PresentState.bPendingEquipAfterHolster = false;
		PresentState.EquipTimerSec = PresentState.EquipDurationSec;
	}
	else if (!bDesiredGunDrawn && PresentState.bWasWeaponDrawn && GunBite > 0.0)
	{
		PresentState.EquipTimerSec = 0.0;
		PresentState.bPendingEquipAfterHolster = false;
		PresentState.HolsterTimerSec = PresentState.HolsterDurationSec;
	}
	else if (bDesiredGunDrawn && PresentState.bWasWeaponDrawn && bDesiredPistol != PresentState.bWasPistolDrawn)
	{
		// Rifle <-> sidearm swap: holster first half -> swap at midpoint -> draw new weapon.
		PresentState.HolsterTimerSec = PresentState.HolsterDurationSec;
		PresentState.EquipTimerSec = 0.0;
		PresentState.bPendingEquipAfterHolster = true;
	}
	PresentState.bWasWeaponDrawn = bDesiredGunDrawn;
	PresentState.bWasPistolDrawn = bDesiredPistol;

	const bool bKeepGunVisualBeforeMidpoint = (PresentState.HolsterTimerSec > PresentState.HolsterDurationSec * 0.5);
	ShowGun(!bCqcUnarmedNow && bFighter && GunBite > 0.0 && (bArmed || (!bStowed && (RawRole == TEXT("guard") || bHostile)) || PresentState.bCloseQuartersSidearm || bKeepGunVisualBeforeMidpoint));
	if (Pose)
	{
		Pose->Bench = BenchPhase;
		const bool bSprintBoundPose = PresentState.bBoundingToCover
			&& PresentState.bUseJogSprintDb
			&& Speed >= 260.0;
		const FVector Side = FVector::CrossProduct(Up, Facing);
		// (The legs go as fast as the body does. What it rocks back by after a stop is not a step.)
		const FVector Goes = Coast.Goes();
		Pose->GroundVelocity = Speed > 0.0 || Goes.SizeSquared() > 144. ? FVector2D(FVector::DotProduct(Goes, Facing), FVector::DotProduct(Goes, Side)) * 0.01 : FVector2D::ZeroVector;
		Pose->bInAir = false;
		Pose->Stance = (bArmed && bGunShown && !bSprintBoundPose)
			? (bDesiredPistol ? ESpaceStance::Pistol : ESpaceStance::Rifle)
			: ESpaceStance::Unarmed;
		Pose->AimPitchRad = bArmed ? static_cast<float>(FMath::Asin(FMath::Clamp(FVector::DotProduct(Look.GetSafeNormal(), Up), -0.7, 0.7))) : 0.f;
		Pose->AimDirectionWorld = bArmed ? Look.GetSafeNormal() : FVector::ZeroVector;
		// Retire legacy SitAstride / BenchPose / CrouchPose whenever a Smart-Object slot or MetaHuman pipeline owns the NPC.
		// MetaHuman non-Smart-Object sit/crouch spots route cleanly through Bridge.bInSmartObjectSlot / SitBench / CombatCoverLow.
		if (bHasSmartClaim || bIsMetaHumanBody)
		{
			Pose->Ride.bOn = false;
		}
		else if (Sitting > 0.5)
		{
			Pose->Ride = BenchPose(SeatDrop);
			Pose->Ride.bOn = true;
		}
		else if (Crouch > 0.3)
		{
			Pose->Ride = CrouchPose(CrouchDropCm * Crouch);
			Pose->Ride.bOn = true;
		}
		else
		{
			Pose->Ride.bOn = false;
		}
		FVector2D Turn = FVector2D::ZeroVector;
		const ASpaceCharacter* Player = PlayerOf(GetWorld());
		if (Pose->bLocalAttention)
		{
			// Encounters below own visitor eye contact and test visibility.
			// Between glances a walker looks into the bend or down the
			// steps ahead. At rest, let the authored idle show through.
			if (Speed>18. && !IsArrivedAtSmartSlot())
			{
				const double Bend=FMath::Atan2(Want.Dot(Side),Want.Dot(Facing));
				Turn.X=FMath::Clamp(.62*FMath::Clamp(Bend,-.49,.49)+Pose->Corner.Preview,-.56,.56);
				if (Pose->FootingFrame+1>=GFrameCounter)
				{
					const double Incline=Pose->FootingRiseCmPerSec/Speed;
					Turn.Y=FMath::Clamp(Incline,-.58,.35)*(Incline<0. ? .42 : .16);
				}
			}
		}
		else if (!bArmed && Player && NearCm < 600.0)
		{
			const FVector Gap = Player->GetActorLocation() - GetActorLocation();
			const FVector Toward = (Gap - Up * FVector::DotProduct(Gap, Up)).GetSafeNormal();
			const double Yaw = FMath::Atan2(FVector::DotProduct(Toward, Side), FVector::DotProduct(Toward, Facing));
			if (FMath::Abs(Yaw) < 1.9)
			{
				Turn = FVector2D(FMath::Clamp(Yaw, -1.1, 1.1), 0.0);
			}
		}
		static const bool bPriorHeadFirst = FParse::Param(FCommandLine::Get(), TEXT("PriorHeadFirst"));
		Pose->TurnAheadRad = bPriorHeadFirst || bArmed || Coast.Goes().Size() > 40. || Sitting > .1 ? 0.f : static_cast<float>(FMath::Atan2(Want.Dot(Side), Want.Dot(Facing)));
		HeadTurn += (Turn - HeadTurn) * FMath::Min(1.0, (Pose->bLocalAttention ? 12. : 3.5) * Dt);
		Pose->HeadYawRad = static_cast<float>(HeadTurn.X);
		Pose->HeadPitchRad = static_cast<float>(HeadTurn.Y);

		if (!bRemotePosePaused) { SyncAnimBridgeAndFaceLod(Pose, Dt, Speed, Move, Look, bArmed); }
		if (FSpaceCoverMind& Mind = PresentState.Cover; Mind.Weight > 0. && Mind.Frame != GFrameCounter)
		{
			// The fight is over, or has gone hand to hand: up and away from it.
			// (Up off a knee takes longer than away from a wall, and with nobody left to shoot at there is no hurry about it.)
			const bool bHurry = Speed > 60. || Mood == EMood::Flee;
			Mind.Weight = FMath::Max(0., Mind.Weight - Dt * (bHurry ? 3. : Mind.Spot.bLow ? 1.5 : 2.));
			ShapeBehindCover(false);
			Pose->Cover.Weight = static_cast<float>(FMath::SmoothStep(0., 1., Mind.Weight));
		}
		else if (static const bool bPriorHeldOn = FParse::Param(FCommandLine::Get(), TEXT("PriorHeldOn")); !bPriorHeldOn && Mind.Weight <= 0. && Mind.Frame != GFrameCounter && Pose->Cover.Weight > 0.f)
		{
			// (Let go of all at once, by a fall, a blow or being put elsewhere, the pose was never told: somebody sat on the ground for two seconds at another's feet.)
			Pose->Cover.Weight = FMath::Max(0.f, Pose->Cover.Weight-static_cast<float>(3.4*Dt));
		}
		DressFight(*Pose, Dt, Speed);
	}
}

bool ASpaceNpc::IsWorkingTill() const
{
	static const FName Harbour(TEXT("meridian_next_v2"));
	static const FName Medina(TEXT("mos_karran_v2"));
	return IsArrivedAtSmartSlot() && ActiveSmartClaim.bHasHandIK
		&& (ActiveSmartClaim.SiteKey == Medina || ActiveSmartClaim.SiteKey == Harbour)
		&& ActiveSmartClaim.PartId == TEXT("arch_checkout_pos_counter")
		&& ActiveSmartClaim.SlotKindMask == ESpaceSmartSlotKind::StandVendorCounter;
}

void ASpaceNpc::SyncAnimBridgeAndFaceLod(
	USpaceAnimInstance* Pose,
	const double Dt,
	const double Speed,
	const FVector& Move,
	const FVector& Look,
	const bool bArmed)
{
	if (Pose && !Berth) { Pose->Sea = {}; }
	TRACE_CPUPROFILER_EVENT_SCOPE(SpacePrepareGesture);
	if (!Pose)
	{
		return;
	}

	const FVector SafeUp = Up.IsNearlyZero() ? FVector::UpVector : Up.GetSafeNormal();
	const FVector SideVec = FVector::CrossProduct(SafeUp, Facing).GetSafeNormal();
	const FVector LookFlat = (Look - SafeUp * FVector::DotProduct(Look, SafeUp)).GetSafeNormal(UE_SMALL_NUMBER, Facing);
	const bool bInSlot = bHasSmartClaim && bArrivedAtSmartSlot && ActiveSmartClaim.IsValid();
	const bool bLegacyMetaHumanSit = !bInSlot && bIsMetaHumanBody && Sitting > 0.5;
	const bool bEffectiveInSlot = bInSlot || bLegacyMetaHumanSit;
	const FName SlotKindFName = bInSlot
		? ASpaceSite::SlotKindMaskToFName(ActiveSmartClaim.SlotKindMask)
		: (bLegacyMetaHumanSit ? ASpaceSite::SlotKindMaskToFName(ESpaceSmartSlotKind::SitPlazaBench) : NAME_None);

	const bool bAtCheckout = bInSlot && !bArmed && Speed < 18. && IsWorkingTill();
	const bool bServing = bInSlot && !bArmed && Speed < 18. && CanTendCounter();
	FName ResolvedHeldProp = bAtCheckout || bServing || OnDayTrip() ? NAME_None : ActiveScheduleDecision.SuggestedHeldProp;
	if (bInSlot && !bAtCheckout && !bServing && ResolvedHeldProp == NAME_None && !ActiveSmartClaim.HeldPropPool.IsEmpty())
	{
		ResolvedHeldProp = FName(*ActiveSmartClaim.HeldPropPool[0]);
	}

	// A late prop stream or a new shift must not put a pad in an empty
	// palm mid-sentence. A cup already in hand stays there through the
	// exchange. Resume the schedule when we resume activity.
	static const bool bPriorChatProps=FParse::Param(FCommandLine::Get(),TEXT("PriorChatProps"));
	if (!bPriorChatProps && bInDialogue && !bArmed && !bInSlot && !OnDayTrip())
	{
		ResolvedHeldProp=ActiveHeldPropId;
	}

	// Bent to a job on the ground: one knee down and both hands at it. (This borrowed a gunman's crouch behind
	// a wall, which held them clear of the floor, and then a clip that threw them on their back.)
	static const bool bPriorKneel = FParse::Param(FCommandLine::Get(), TEXT("PriorKneel"));
	const bool bKneeling = !bPriorKneel && bIsMetaHumanBody && bBentToWork && Crouch > .05 && !bEffectiveInSlot && !bArmed && Speed < 6. && !IsFleeing();
	Pose->bKneelToJob = bKneltToWork = bKneeling;
	// Nothing to fight with, and down: arms over the head, and whatever was in the hand is dropped.
	Pose->bHuddled = bIsMetaHumanBody && Crouch > .3 && !HasGivenUp() && !bBentToWork && !bEffectiveInSlot && !bArmed && !bGunShown && !bInCover && Speed < 25.;
	const bool bAtJob = bKneeling || (bIsMetaHumanBody && Pose->IsAtWork());
	if (bAtJob) { ResolvedHeldProp = bKneeling && Mood == EMood::Calm ? FName(TEXT("prop_wrench_tool")) : NAME_None; }
	else if (Pose->bHuddled) { ResolvedHeldProp = NAME_None; }
	// At a repair bench there is a tool in the hand that does the work.
	else if (bEffectiveInSlot && bIsMetaHumanBody && ActiveSmartClaim.SlotKindMask == ESpaceSmartSlotKind::StandWorkbenchRepair) { ResolvedHeldProp = TEXT("prop_wrench_tool"); }

	const bool bGunAtEase = FSpaceDailyLife::Tick(*this, *Pose, Dt, Speed, bArmed, ResolvedHeldProp);
	// (A guard's day has a rifle in it. The one who has just thrown theirs down does not get it back from there.)
	const bool bDisarmed = (bSurrendered || Pose->bYielding) && FightActsOn();
	if (bDisarmed) { ResolvedHeldProp = NAME_None; }
	RestCargo(ResolvedHeldProp, bInSlot && Speed < 18., Dt);

	static const FName PropCargoCrate(TEXT("prop_cargo_crate_small"));
	static const FName PropCargoCrateLarge(TEXT("prop_cargo_crate"));
	// A crate still in both hands at a counter or a panel (no room to set it down, or not down yet): they go on holding it, and touch nothing.
	// Both at once put the crate out to one side and an arm through the chest.
	static const bool bPriorFullHands = FParse::Param(FCommandLine::Get(), TEXT("PriorFullHands"));
	const bool bStillCarries = !bPriorFullHands && bIsMetaHumanBody && bInSlot && !ActiveSmartClaim.bHasSeatHip && Sitting < .1 && (ResolvedHeldProp == PropCargoCrate || ResolvedHeldProp == PropCargoCrateLarge)
		&& ActiveSmartClaim.SlotKindMask != ESpaceSmartSlotKind::StandCratePickupDrop;
	// Nothing in reach that a hand could be laid on: they stand there like anybody who stands about. (The place went on asking for hands at work, and found
	// no target for them: half a market held both of them out before the belly, over nothing.)
	static const bool bStallHands = !FParse::Param(FCommandLine::Get(), TEXT("PriorStallHands")); // (SpaceDailyLife.cpp has the other half)
	const bool bStandsFree = bStallHands && bIsMetaHumanBody && bInSlot && !ActiveSmartClaim.bHasSeatHip && Sitting < .1 && !bArmed && !bAtCheckout && !bServing && !bAtJob && Daily && Daily->NoBoard()
		&& (ActiveSmartClaim.SlotKindMask & (ESpaceSmartSlotKind::StandKioskBrowse | ESpaceSmartSlotKind::StandVendorCounter)) != 0u;
	static const FName PropCocktailGlass(TEXT("prop_cocktail_glass"));
	static const FName PropCoffeeCup(TEXT("prop_coffee_cup"));
	static const FName PropSpiceTeaCup(TEXT("prop_spice_tea_cup"));
	static const FName PropTeaCup(TEXT("prop_tea_cup"));
	static const FName PropTinMug(TEXT("prop_tin_mug"));
	static const FName WeaponRifle(TEXT("weapon_rifle"));
	static const FName WeaponPistol(TEXT("weapon_pistol"));

	const FNpcCombatRuntimeState* CombatStatePtr = FindNpcCombatState(this);
	const bool bDivisionCoverLive = (CombatStatePtr != nullptr && CombatStatePtr->bDivisionCoverActive);
	const FSpaceCoverAnimSnapshot DivSnap = bDivisionCoverLive ? CombatStatePtr->LastDivisionSnapshot : FSpaceCoverAnimSnapshot();
	// Sync live Division Tactical Cover snapshot directly onto USpaceAnimInstance (zero perturbation when Exposed).
	Pose->SetDivisionCoverSnapshot(bDivisionCoverLive ? DivSnap : FSpaceCoverAnimSnapshot());
	const bool bDivReloading = bDivisionCoverLive && (DivSnap.CoverState == ESpaceCoverState::CoverReloading);
	const bool bDivPeeking = bDivisionCoverLive && (DivSnap.CoverState == ESpaceCoverState::CoverPeekOverTop
		|| DivSnap.CoverState == ESpaceCoverState::CoverPeekLeftCorner
		|| DivSnap.CoverState == ESpaceCoverState::CoverPeekRightCorner
		|| DivSnap.CoverState == ESpaceCoverState::CoverBlindFire);
	const bool bDivDashingOrApproaching = bDivisionCoverLive && (DivSnap.CoverState == ESpaceCoverState::ApproachingCover
		|| DivSnap.CoverState == ESpaceCoverState::CoverToCoverDash
		|| DivSnap.CoverState == ESpaceCoverState::VaultingOverLowCover);
	const bool bInCqcGuard = CombatStatePtr != nullptr && CombatStatePtr->bInHandToHandCqc;
	const bool bBoundingNow = (CombatStatePtr != nullptr && CombatStatePtr->bBoundingToCover) || bDivDashingOrApproaching;
	const bool bSprintBoundDb = bBoundingNow && CombatStatePtr != nullptr && CombatStatePtr->bUseJogSprintDb && Speed >= 260.0;
	const bool bSettledInCover = !OwnCoverFight() && (bInCover || (bDivisionCoverLive && DivSnap.CoverHeight != ESpaceCoverHeight::None)) && !bBoundingNow;
	const bool bReloadingNow = (ReloadFor > 0.0) || bDivReloading;
	// Nobody can aim behind them at a run. The arms gave up half way there and the rifle hung from one hand.
	// (With the other hand on a wound it hangs before them too: it was held level at the shoulder by one hand all the way across.)
	static const bool bPriorWoundCarry = FParse::Param(FCommandLine::Get(), TEXT("PriorWoundCarry"));
	const FSpaceCoverMind* Behind = CoverMind();
	const bool bNurses = !bPriorWoundCarry && FightActsOn() && bIsMetaHumanBody && Acts().Body.Hand == SpaceFightBody::EHand::Wound && Acts().Body.HandWeight > (bGunAcross ? .12 : .35) && !(Behind && Behind->On());
	bGunAcross = bArmed && (bNurses || (Mood == EMood::Search && Acts().bLowGun) || (Speed >= 200.0 && FVector::DotProduct(Facing, LookFlat) < (bGunAcross ? .56 : .28)));
	const bool bHolsteringNow = (CombatStatePtr != nullptr && CombatStatePtr->HolsterTimerSec > 0.0);
	const bool bEquippingNow = !bHolsteringNow && (CombatStatePtr != nullptr && CombatStatePtr->EquipTimerSec > 0.0);
	const bool bCloseSidearmNow = (CombatStatePtr != nullptr && CombatStatePtr->bCloseQuartersSidearm);
	const bool bCarryingPistol = bGunShown && ((GunBite > 0.0 && GunReach < 9000.0) || bCloseSidearmNow);

	if (bGunShown && !bInCqcGuard)
	{
		ResolvedHeldProp = bCarryingPistol ? WeaponPistol : WeaponRifle;
	}
	else if (bHolsteringNow && CombatStatePtr->HolsterTimerSec <= CombatStatePtr->HolsterDurationSec * 0.5 && GunBite > 0.0)
	{
		static const FName WeaponRifleHolsteredId(TEXT("weapon_rifle_holstered"));
		static const FName WeaponPistolHolsteredId(TEXT("weapon_pistol_holstered"));
		const bool bHolsterPistol = (GunReach < 9000.0) || bCloseSidearmNow;
		ResolvedHeldProp = bHolsterPistol ? WeaponPistolHolsteredId : WeaponRifleHolsteredId;
	}
	// (ShowGun has just left it on their back, and this took it off them again as soon as the movement was over: whoever tended somebody had no rifle any more.)
	else if (static const bool bPriorKept = FParse::Param(FCommandLine::Get(), TEXT("PriorSlungKept")); !bPriorKept && !bDisarmed && GunBite > 0.0
		&& (ActiveHeldPropId == TEXT("weapon_rifle_holstered") || ActiveHeldPropId == TEXT("weapon_pistol_holstered")))
	{
		ResolvedHeldProp = ActiveHeldPropId;
	}

	FSpaceLocomotionContext LocoCtx;
	LocoCtx.Activity = ActiveScheduleDecision.Activity;
	LocoCtx.ActiveSlotKind = SlotKindFName;
	LocoCtx.bInActiveSlot = bEffectiveInSlot && !bStillCarries && !bStandsFree;
	LocoCtx.bCarryingCargoCrate = (ResolvedHeldProp == PropCargoCrate || ResolvedHeldProp == PropCargoCrateLarge);
	LocoCtx.bHoldingDrink = (ResolvedHeldProp == PropCocktailGlass
		|| ResolvedHeldProp == PropCoffeeCup
		|| ResolvedHeldProp == PropSpiceTeaCup
		|| ResolvedHeldProp == PropTeaCup
		|| ResolvedHeldProp == PropTinMug);
	LocoCtx.bSprintingOrJogging = (Speed >= 220.0) || bSprintBoundDb;
	LocoCtx.bHurrying = (Speed >= 150.0);
	LocoCtx.Urgency01 = (Mood != EMood::Calm) ? 0.9f : (Speed >= 150.0 ? 0.45f : 0.15f);
	if (bInCqcGuard)
	{
		LocoCtx.ArmedState = ESpaceNpcArmedState::HandToHand;
	}
	else if (bSprintBoundDb)
	{
		// A sprint to cover keeps the weapon across the chest. The unarmed set swings the
		// arms, and with a rifle in the hand that threw it overhead.
		LocoCtx.ArmedState = bGunShown ? ESpaceNpcArmedState::RifleLowReady : ESpaceNpcArmedState::Unarmed;
	}
	else if (bGunShown && (bReloadingNow || bGunAcross))
	{
		LocoCtx.ArmedState = ESpaceNpcArmedState::RifleLowReady;
	}
	else if (bArmed && bGunShown)
	{
		LocoCtx.ArmedState = ESpaceNpcArmedState::RifleAiming;
	}
	else if (bFighter && bGunShown && !bGunAtEase)
	{
		LocoCtx.ArmedState = ESpaceNpcArmedState::RifleLowReady;
	}
	else
	{
		LocoCtx.ArmedState = ESpaceNpcArmedState::Unarmed;
	}
	const bool bLegacyMetaHumanCrouch = !bAtJob && !Pose->bHuddled && !bEffectiveInSlot && !bSettledInCover && bIsMetaHumanBody && Crouch > 0.3;
	const bool bEffectiveCoverLow = bDivisionCoverLive
		? (DivSnap.CoverHeight == ESpaceCoverHeight::Low)
		: bCoverLow;
	LocoCtx.CoverState = bSettledInCover
		? (bEffectiveCoverLow ? ESpaceNpcCoverState::LowCover : ESpaceNpcCoverState::HighCover)
		: (bLegacyMetaHumanCrouch ? ESpaceNpcCoverState::LowCover : ESpaceNpcCoverState::None);

	FSpaceNpcAnimBridgeState& OutBridge = Pose->Bridge;
	// The bridge persists across turns. Release the visitor's face and gesture state
	// when this resident returns to a job, ambient conversation or patrol.
	static const bool bPriorEffort = FParse::Param(FCommandLine::Get(), TEXT("PriorEffort"));
	OutBridge.Respiration.Seen = !bPriorEffort;
	OutBridge.Respiration.Advance(Dt,Speed,AppearanceSeed,!bEffectiveInSlot && Sitting<.1);
	OutBridge.bSpeakingToPlayer = false;
	OutBridge.GreetingSecondsLeft = RampGreeting();
	OutBridge.RoundHand={};
	if (bInDialogue)
	{
		if (const ASpaceGameMode* Session=GetWorld()->GetAuthGameMode<ASpaceGameMode>())
		{
			OutBridge.RoundHand=Session->HandThrow(this,OutBridge.ToPartnerWorldCm);
		}
	}
	OutBridge.bInStreetTalk = false;
	OutBridge.Attention = 0.f;
	// Let a resting shoulder settle without forcing a visitor's gaze.
	// Work poses and seated gestures have their own spine and hand targets.
	OutBridge.bStandingAtRest = !bArmed && !bSettledInCover && Speed < 13. && NearCm < 850. &&
		Sitting < .1 && Crouch < .1 && (!bInSlot || bAtCheckout || bServing || bStandsFree) && !IsFleeing();
	OutBridge.ReplyTime = 0.f;
	OutBridge.Articulation = FVector3f::ZeroVector;
	OutBridge.SpeechCue = {};
	OutBridge.Form = {};
	OutBridge.bMetaHumanPipelineActive = bIsMetaHumanBody;
	OutBridge.PlanetUpWorld = SafeUp;
	OutBridge.DesiredGroundVelLocalCm = Speed > 0.0
		? FVector2D(FVector::DotProduct(Move, Facing), FVector::DotProduct(Move, SideVec)) * Speed
		: FVector2D::ZeroVector;
	OutBridge.FacingYawDeltaRad = static_cast<float>(FMath::Atan2(
		FVector::DotProduct(LookFlat, SideVec),
		FVector::DotProduct(LookFlat, Facing)));
	OutBridge.LayerSpec = FSpaceNpcDailySchedule::ResolveLocomotionLayer(LocoCtx);

	// --- Phase B VS2/VS3 & Division Tactical Cover Bridge Sync (Zero VS1 Breakage) ---
	if (bSettledInCover)
	{
		const FVector RawCoverNormal = (bDivisionCoverLive && !DivSnap.WallNormalWorld.IsNearlyZero())
			? DivSnap.WallNormalWorld
			: ((CombatStatePtr != nullptr && !CombatStatePtr->CoverNormalWorld.IsNearlyZero())
				? CombatStatePtr->CoverNormalWorld
				: Facing);
		const FVector TangentCoverNormal = (RawCoverNormal - SafeUp * FVector::DotProduct(RawCoverNormal, SafeUp)).GetSafeNormal(UE_SMALL_NUMBER, Facing);
		OutBridge.CoverNormalWorld = TangentCoverNormal;
		OutBridge.CoverPeekWorldCm = (bDivisionCoverLive && !DivSnap.PeekTargetWorldCm.IsNearlyZero())
			? DivSnap.PeekTargetWorldCm
			: ((CombatStatePtr != nullptr && !CombatStatePtr->CoverPeekWorldCm.IsNearlyZero())
				? CombatStatePtr->CoverPeekWorldCm
				: PeekCm);
		if (bDivisionCoverLive)
		{
			OutBridge.CoverPeekMode = (bDivPeeking && !bReloadingNow) ? DivSnap.LegacyBridgePeekMode : 0u;
		}
		else if (bPeeking && !bReloadingNow)
		{
			if (CombatStatePtr != nullptr && CombatStatePtr->PreferredCoverPeekMode != 0u)
			{
				OutBridge.CoverPeekMode = CombatStatePtr->PreferredCoverPeekMode;
			}
			else if (bCoverLow)
			{
				OutBridge.CoverPeekMode = 1u; // PopUp
			}
			else
			{
				OutBridge.CoverPeekMode = (FVector::DotProduct(PeekCm - SpotCm, SideVec) >= 0.0) ? 3u : 2u; // LeanRight / LeanLeft
			}
		}
		else
		{
			OutBridge.CoverPeekMode = 0u; // Hidden behind cover during reload / recovery / heavy incoming fire
		}
	}
	else
	{
		OutBridge.CoverNormalWorld = FVector::ZeroVector;
		OutBridge.CoverPeekWorldCm = FVector::ZeroVector;
		OutBridge.CoverPeekMode = 0u;
	}

	OutBridge.bWeaponPistol = bCarryingPistol || (bHolsteringNow && ((GunReach < 9000.0) || bCloseSidearmNow));
	if ((bArmed && bGunShown && !bSprintBoundDb) || bInCqcGuard)
	{
		OutBridge.AimOffsetYawDeg = FMath::Clamp(FMath::RadiansToDegrees(OutBridge.FacingYawDeltaRad), -90.0f, 90.0f);
		const FVector LookUnit = Look.GetSafeNormal();
		const double PitchSin = LookUnit.IsNearlyZero() ? 0.0 : FMath::Clamp(FVector::DotProduct(LookUnit, SafeUp), -0.95, 0.95);
		OutBridge.AimOffsetPitchDeg = FMath::Clamp(static_cast<float>(FMath::RadiansToDegrees(FMath::Asin(PitchSin))), -65.0f, 70.0f);
	}
	else
	{
		OutBridge.AimOffsetYawDeg = 0.0f;
		OutBridge.AimOffsetPitchDeg = 0.0f;
	}

	// Drive upper-body reload, equip, holster/unequip, and directional hit-react state onto USpaceAnimInstance.
	Pose->bPlayingReload = bReloadingNow;
	Pose->ReloadNormalizedTime = bReloadingNow
		? FMath::Clamp(static_cast<float>(1.0 - ReloadFor / 2.1), 0.0f, 1.0f)
		: 0.0f;
	Pose->bPlayingUnequip = bHolsteringNow;
	Pose->UnequipNormalizedTime = bHolsteringNow
		? FMath::Clamp(static_cast<float>(1.0 - CombatStatePtr->HolsterTimerSec / FMath::Max(CombatStatePtr->HolsterDurationSec, 0.05)), 0.0f, 1.0f)
		: 0.0f;
	Pose->bPlayingEquip = bEquippingNow;
	Pose->SwapFor = CombatStatePtr != nullptr && CombatStatePtr->Acts.InSwap() && SpaceFightSling::Shows() ? static_cast<float>(CombatStatePtr->Acts.SwapFor) : -1.f;
	Pose->bSwapToSide = CombatStatePtr != nullptr && CombatStatePtr->Acts.bSwapToSide;
	Pose->EquipNormalizedTime = bEquippingNow
		? FMath::Clamp(static_cast<float>(1.0 - CombatStatePtr->EquipTimerSec / FMath::Max(CombatStatePtr->EquipDurationSec, 0.05)), 0.0f, 1.0f)
		: 0.0f;

	if (CombatStatePtr != nullptr)
	{
		Pose->HitReactPulseId = CombatStatePtr->HitReactPulseId;
		Pose->HitReactDirLocal = CombatStatePtr->HitReactDirLocal;
		Pose->HitReactSeverity = CombatStatePtr->HitReactSeverity;
		Pose->HitReactWeightScale = 1.0f;
	}

	// Suppress weapon foregrip IK cleanly during reload, equip, and holster/unequip transitions.
	const bool bSuppressForegrip = bReloadingNow || bEquippingNow || bHolsteringNow || bGunAtEase;
	if (bGunShown && !bSuppressForegrip)
	{
		OutBridge.WeaponForegripIKAlpha = bCarryingPistol ? (bArmed ? 0.95f : 0.0f) : 1.0f;
	}
	else
	{
		OutBridge.WeaponForegripIKAlpha = 0.0f;
	}

	OutBridge.RecoilPulseId = CombatStatePtr != nullptr ? CombatStatePtr->RecoilPulseId : 0u;
	OutBridge.MeleeActionId = CombatStatePtr != nullptr ? CombatStatePtr->MeleeActionId : 0u;
	if (bReloadingNow)
	{
		OutBridge.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponReload"));
	}
	else if (bHolsteringNow || bEquippingNow)
	{
		OutBridge.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponEquip"));
	}
	else if (bSettledInCover && (bPeeking || bDivPeeking))
	{
		OutBridge.ActiveCombatMontageSlot = FName(TEXT("FullBody.CoverPeek"));
	}
	else if (CombatStatePtr != nullptr)
	{
		OutBridge.ActiveCombatMontageSlot = CombatStatePtr->ActiveCombatMontageSlot;
	}
	else
	{
		OutBridge.ActiveCombatMontageSlot = NAME_None;
	}

	OutBridge.bInSmartObjectSlot = bEffectiveInSlot && !bStillCarries && !bStandsFree;
	OutBridge.ActiveSlotKind = SlotKindFName;
	OutBridge.ContextualAnimAssetPath = bInSlot ? ActiveSmartClaim.ContextualAnimPath : FString();
	if (bInSlot && ActiveSmartClaim.bHasSeatHip)
	{
		OutBridge.bHasSeatHipTarget = true;
		OutBridge.SeatHipTargetWorldCm = ActiveSmartClaim.SeatHipWorldCm;
	}
	else if (bLegacyMetaHumanSit)
	{
		OutBridge.bHasSeatHipTarget = true;
		OutBridge.SeatHipTargetWorldCm = FloorAt + SafeUp * FMath::Max(38.0, 91.0 - SeatDrop);
	}
	else
	{
		OutBridge.bHasSeatHipTarget = false;
		OutBridge.SeatHipTargetWorldCm = FVector::ZeroVector;
	}
	OutBridge.HeldPropId = ResolvedHeldProp;
	if (PrepareRoutineProp(OutBridge.HeldPropId))
	{
		SyncHeldPropVisual(OutBridge.HeldPropId);
		MoveCargo();
	}
	else if (!ActiveHeldPropId.IsNone())
	{
		SyncHeldPropVisual(NAME_None);
	}

	// Push calibrated two-handed weapon foregrip / cargo crate left-hand IK directly onto USpaceAnimInstance
	// (strictly suppressed to 0.0f during reload/equip/holster so off-hand mag-swaps never snap back to the foregrip).
	FVector LeftPos = FVector::ZeroVector;
	FRotator LeftRot = FRotator::ZeroRotator;
	const float DesiredLeftPropAlpha = LocoCtx.bCarryingCargoCrate ? 1.0f : OutBridge.WeaponForegripIKAlpha;
	if (!bSuppressForegrip && DesiredLeftPropAlpha > 0.01f && GetHeldPropLeftHandTargetWorld(LeftPos, LeftRot))
	{
		Pose->LeftHandIKTargetWorld = LeftPos;
		Pose->LeftHandIKRotationWorld = LeftRot;
		Pose->LeftHandIKAlpha = DesiredLeftPropAlpha;
	}
	else
	{
		Pose->LeftHandIKTargetWorld = FVector::ZeroVector;
		Pose->LeftHandIKRotationWorld = FRotator::ZeroRotator;
		Pose->LeftHandIKAlpha = 0.0f;
	}

	if (bInSlot && ActiveSmartClaim.bHasHandIK && !bStillCarries && !bStandsFree)
	{
		constexpr uint32 TwoHandMask =
			ESpaceSmartSlotKind::StandWorkbenchRepair
			| ESpaceSmartSlotKind::StandConsoleOperate
			| ESpaceSmartSlotKind::StandVendorCounter
			| ESpaceSmartSlotKind::StandCratePickupDrop
			| ESpaceSmartSlotKind::SitDinerBooth
			| ESpaceSmartSlotKind::SitBarStoolHigh
			| ESpaceSmartSlotKind::SitOfficeChair
			| ESpaceSmartSlotKind::SitPilotHelm
			| ESpaceSmartSlotKind::SitEngineeringChair;
		if ((ActiveSmartClaim.SlotKindMask & TwoHandMask) != 0u)
		{
			const double SpreadCm = (ActiveSmartClaim.SlotKindMask & ESpaceSmartSlotKind::StandVendorCounter) != 0u ? 16.0 : 15.0;
			OutBridge.LeftHandIKWorldCm = ActiveSmartClaim.HandIKTargetWorldCm - SideVec * SpreadCm;
			OutBridge.RightHandIKWorldCm = ActiveSmartClaim.HandIKTargetWorldCm + SideVec * SpreadCm;
		}
		else
		{
			OutBridge.LeftHandIKWorldCm = FVector::ZeroVector;
			OutBridge.RightHandIKWorldCm = ActiveSmartClaim.HandIKTargetWorldCm;
		}
		OutBridge.HandIKAlpha = Daily && Daily->NoBoard() ? 0.f : SmartHandIKBlend*static_cast<float>(1.-(Daily ? Daily->HandsOwn() : 0.));
	}
	else
	{
		FVector LeftPropTargetCm = FVector::ZeroVector;
		FRotator LeftPropTargetRot = FRotator::ZeroRotator;
		if ((LocoCtx.bCarryingCargoCrate || OutBridge.WeaponForegripIKAlpha > 0.25f)
			&& GetHeldPropLeftHandTargetWorld(LeftPropTargetCm, LeftPropTargetRot))
		{
			OutBridge.LeftHandIKWorldCm = LeftPropTargetCm;
			OutBridge.RightHandIKWorldCm = FVector::ZeroVector;
			OutBridge.HandIKAlpha = LocoCtx.bCarryingCargoCrate ? 1.0f : OutBridge.WeaponForegripIKAlpha;
		}
		else
		{
			OutBridge.LeftHandIKWorldCm = FVector::ZeroVector;
			OutBridge.RightHandIKWorldCm = FVector::ZeroVector;
			OutBridge.HandIKAlpha = 0.0f;
		}
	}

	const FSpaceConversationGroup* ConvGroup = nullptr;
	FSpaceConversationMemberState ConvMember;
	bool bInConversation = false;
	if (Site && SmartClaimantId > 0)
	{
		ConvGroup = Site->Conversations().FindGroupForNpc(SmartClaimantId);
		if (ConvGroup != nullptr)
		{
			bInConversation = Site->Conversations().GetMemberState(SmartClaimantId, ConvMember);
		}
	}

	OutBridge.Mood = ConvGroup ? ConvGroup->Mood : RoutineProfile.Personality.BaselineMood;
	// Nobody carries their everyday cheer into a fight, or onto a post with a weapon up.
	if (Mood == EMood::Fight) { OutBridge.Mood = bSeesFoe ? ESpaceConversationMood::Angry : ESpaceConversationMood::Defensive; }
	else if (Mood != EMood::Calm || (Daily && Daily->Tense())) { OutBridge.Mood = ESpaceConversationMood::Defensive; }
	else if (bDisarmed) { OutBridge.Mood = ESpaceConversationMood::Defensive; }
	else if (bArmed && bGunShown && !bInConversation) { OutBridge.Mood = ESpaceConversationMood::Neutral; }
	if (bInConversation)
	{
		OutBridge.Gesture = ConvMember.Gesture;
		OutBridge.FacialWeights = ConvMember.FacialWeights;
		OutBridge.bIsSpeaking = ConvMember.bIsSpeaking;
		OutBridge.bYieldingToPlayer = ConvMember.bYieldingToPlayer;
	}
	else
	{
		OutBridge.Gesture = ESpaceConversationGesture::IdleListen;
		OutBridge.bYieldingToPlayer = false;
		const float PhaseSec = GetWorld() ? static_cast<float>(GetWorld()->GetTimeSeconds()) : 0.0f;
		if (SpaceSpokenFaces::Enabled())
		{
			// SayClock is a cooldown. Neither it nor proximity to a counter
			// implies speech. Authored turns and social pairs override below.
			OutBridge.bIsSpeaking = GetWorld() && GetWorld()->GetTimeSeconds() < IncidentalLineUntil;
		}
		else
		{
			const bool bLegacyChatTurn = (ChatWith.IsValid() || Errand == EErrand::Chat)
				&& FMath::Sin(PhaseSec * 0.75f + static_cast<float>(SmartClaimantId) * 2.13f) > 0.0f;
			const bool bVendorOrPatronGreeting = !bArmed && NearCm < 450.0
				&& (RawRole == TEXT("trader") || RawRole == TEXT("merchant") || RawRole == TEXT("bartender")
					|| RawRole == TEXT("barkeep") || RawRole == TEXT("dock_master") || Errand == EErrand::Break)
				&& FMath::Sin(PhaseSec * 0.90f + static_cast<float>(SmartClaimantId) * 1.71f) > 0.15f;
			OutBridge.bIsSpeaking = (SayClock > 0.0) || bLegacyChatTurn || bVendorOrPatronGreeting;
		}
		OutBridge.FacialWeights = FSpaceConversationDirector::EvaluateFacialWeights(
			OutBridge.Mood,
			OutBridge.bIsSpeaking,
			OutBridge.bIsSpeaking ? ESpaceConversationGesture::ExplainHands : ESpaceConversationGesture::IdleListen,
			PhaseSec,
			false,
			1.0f);
	}
	bYieldingConversationForPlayer = OutBridge.bYieldingToPlayer;

	const ASpaceCharacter* PlayerChar = PlayerOf(GetWorld());
	if (OutBridge.bYieldingToPlayer && ConvGroup != nullptr)
	{
		OutBridge.LookAtWorldCm = ConvGroup->PlayerFocusWorldCm + SafeUp * 65.0;
		OutBridge.bHasLookAtTarget = true;
	}
	else if (ConvGroup != nullptr)
	{
		OutBridge.LookAtWorldCm = ConvGroup->AnchorWorldCm + SafeUp * 65.0;
		OutBridge.bHasLookAtTarget = true;
	}
	else if (bInSlot && ActiveSmartClaim.bHasHandIK)
	{
		OutBridge.LookAtWorldCm = ActiveSmartClaim.HandIKTargetWorldCm;
		OutBridge.bHasLookAtTarget = true;
	}
	else if (bArmed && Foe.IsValid())
	{
		OutBridge.LookAtWorldCm = Foe->GetActorLocation() + SafeUp * ChestCm;
		OutBridge.bHasLookAtTarget = true;
	}
	else if (bDivisionCoverLive && bDivPeeking && !DivSnap.PeekTargetWorldCm.IsNearlyZero())
	{
		OutBridge.LookAtWorldCm = DivSnap.PeekTargetWorldCm;
		OutBridge.bHasLookAtTarget = true;
	}
	else
	{
		OutBridge.LookAtWorldCm = FVector::ZeroVector;
		OutBridge.bHasLookAtTarget = false;
	}

	// Overlay Living World Director social-pair turns, vendor loops & gunfire-alert RigLogic cues for non-combatants.
	if (!bArmed && !bSettledInCover && !bInConversation && SmartClaimantId > 0)
	{
		SpaceNpcSystemsBridge::ApplyLivingDirectorToAnimBridge(GetWorld(), SmartClaimantId, OutBridge);
	}
	// Goods they go by, slower for a few steps.
	if (Pose->bLocalAttention && Daily && !OutBridge.bHasLookAtTarget && !bInConversation && !bInDialogue && !StreetPeer.IsValid() && Daily->Glances(GetWorld()->GetTimeSeconds()))
	{
		OutBridge.LookAtWorldCm=Daily->GlanceAt;
		OutBridge.bHasLookAtTarget=true;
		OutBridge.Attention=.75f;
	}
	if (Pose->bLocalAttention && Pose->Passer.Remaining>0. && !OutBridge.bHasLookAtTarget
		&& !bInConversation && !bInDialogue && !StreetPeer.IsValid())
	{
		OutBridge.LookAtWorldCm=Pose->PasserTarget;
		OutBridge.bHasLookAtTarget=true;
		OutBridge.Attention=.69f;
	}
	// A visitor can attract a service worker's attention, or catch a
	// passerby's eye. Don't interrupt a paired conversation or stare at a
	// passerby through a window. The real eye line matters on benches.
	if (!bArmed && PlayerChar && !bInDialogue && !bSettledInCover &&
		(!bInConversation || OutBridge.bYieldingToPlayer))
	{
		const FVector Visitor = PlayerChar->InteractionHeadCm();
		const FVector Approach = FVector::VectorPlaneProject(Visitor - GetActorLocation(),SafeUp).GetSafeNormal();
		const bool bService = RawRole == TEXT("dock_master") || RawRole == TEXT("trader") ||
			RawRole == TEXT("bartender") || RawRole == TEXT("merchant") || RawRole == TEXT("barkeep") ||
			RawRole == TEXT("barista") || RawRole == TEXT("scientist") || RawRole == TEXT("medbay_medic") ||
			RawRole == TEXT("mechanic") || RawRole == TEXT("engineer") || bAtCheckout || bServing;
		const bool bReturningLook = -Approach.Dot(PlayerChar->InteractionAim()) > .83;
		if (OutBridge.Encounter.Update(Dt,NearCm,Approach.Dot(Facing),bService,bReturningLook,AppearanceSeed,
			[&]() { return ClearToSpeak(*PlayerChar,Visitor); }) && (!Daily || Daily->MeetsEye(*this, GetWorld()->GetTimeSeconds())))
		{
			OutBridge.LookAtWorldCm = Visitor;
			OutBridge.bHasLookAtTarget = true;
			OutBridge.Attention = bService ? .93f : .81f;
		}
	}
	if (bInDialogue && PlayerChar)
	{
		OutBridge.Attention = 1.f;
		// Local conversation has priority over ambient routines, including a
		// nearby NPC who was speaking to this person a moment earlier.
		OutBridge.bYieldingToPlayer = true;
		OutBridge.bHasLookAtTarget = true;
		OutBridge.LookAtWorldCm = PlayerChar->InteractionHeadCm();
		DeliverSpeech(OutBridge);
	}
	else if (OnDayTrip())
	{
		OutBridge.bInStreetTalk = ReplyElapsed < ReplyLength;
		OutBridge.bYieldingToPlayer = false;
		OutBridge.Attention = Speed > 25. ? .42f : .9f;
		OutBridge.bHasLookAtTarget = true;
		OutBridge.LookAtWorldCm = Speed < 21. && PlayerChar && NearCm < 1160.
			? PlayerChar->InteractionHeadCm() : TalkPoint() + Facing*340.;
		DeliverSpeech(OutBridge);
	}
	else if (Leading() && PlayerChar)
	{
		OutBridge.bInStreetTalk = true;
		OutBridge.bYieldingToPlayer = false;
		OutBridge.Attention = Speed > 35. ? .58f : .96f;
		OutBridge.bHasLookAtTarget = true;
		OutBridge.LookAtWorldCm = GuideAttention(*PlayerChar);
		DeliverSpeech(OutBridge);
	}
	else if (const ASpaceNpc* Other = StreetPeer.Get())
	{
		OutBridge.bInStreetTalk = true;
		OutBridge.bYieldingToPlayer = false;
		OutBridge.Attention = .96f;
		OutBridge.bHasLookAtTarget = true;
		OutBridge.LookAtWorldCm = Other->TalkPoint() + SafeUp*6.;
		DeliverSpeech(OutBridge);
		OutBridge.SpeechCue.Pitch -= ListenerResponse*.11f;
		OutBridge.SpeechCue.Brow += ListenerResponse*.24f;
		if (bInSlot && ActiveSmartClaim.bHasHandIK)
		{
			// A seated patron keeps hold of the cup or menu.
			OutBridge.SpeechCue.HandStrength = 0.f;
		}
	}
	if (bAtCheckout)
	{
		const FVector Front = FVector::VectorPlaneProject(ActiveSmartClaim.FacingWorld, SafeUp).GetSafeNormal(UE_SMALL_NUMBER, Facing);
		const FVector Across = SafeUp.Cross(Front);
		const FVector Panel = ActiveSmartClaim.HandIKTargetWorldCm + SafeUp * SpaceCheckout::Height + Front * SpaceCheckout::Depth;
		OutBridge.LeftHandIKWorldCm = Panel - Across * SpaceCheckout::Lateral;
		OutBridge.RightHandIKWorldCm = Panel + Across * SpaceCheckout::Lateral;
		static const bool Natural=!FParse::Param(FCommandLine::Get(),TEXT("PriorTillHands"));
		static const bool Trace=FParse::Param(FCommandLine::Get(),TEXT("TraceTill"));
		if (Trace && Body && NearCm<810. && OutBridge.Checkout.Active)
		{
			// Sample the previous published pose only. A fulfilled claim and
			// target alone don't tell us whether the mesh reached the keys.
			auto& Shift=OutBridge.Checkout;
			Shift.Watch+=FMath::Min(.3,double(Dt));
			if (Shift.Watch-Shift.LastSample>.145)
			{
				Shift.LastSample=Shift.Watch;
				for (int32 Hand=0;Hand<2;++Hand)
				{
					const FName Bend(Hand ? TEXT("index_02_r") : TEXT("index_02_l"));
					const FName End(Hand ? TEXT("index_03_r") : TEXT("index_03_l"));
					if (Body->GetBoneIndex(End)==INDEX_NONE || Body->GetBoneIndex(Bend)==INDEX_NONE) { continue; }
					const auto& Key=Hand ? Shift.Right : Shift.Left;
					const auto Mark=SpaceCheckout::Target(Key);
					const FVector Last=Body->GetSocketLocation(End);
					const double Radius=2.15*Body->GetComponentScale().Z;
					const FVector Tip=Last+(Last-Body->GetSocketLocation(Bend)).GetSafeNormal()*Radius;
					const FVector Point=Panel+Across*((Hand ? 1. : -1.)*(SpaceCheckout::Lateral+Mark.Side))+
						Front*Mark.Depth+SafeUp*Mark.AboveKey;
					const FVector Error=Tip-Point;
					UE_LOG(LogTemp,Display,TEXT("[till] %s side=%d alpha=%.2f desk=%.2f key=%.2f gesture=%.2f round=%d error=%.2f xyz=%.2f/%.2f/%.2f cm"),
						*GetName(),Hand,OutBridge.HandIKAlpha,Key.Settle,Key.Press,Key.Gesture,OutBridge.RoundHand.Active,
						Error.Size(),Error.Dot(Across),Error.Dot(Front),Error.Dot(SafeUp));
				}
			}
		}
		const double Inflection=OutBridge.bIsSpeaking ? .67+.33*OutBridge.SpeechCue.HandStrength : 0.;
		SpaceCheckout::Advance(OutBridge.Checkout,Dt,AppearanceSeed,
			bInDialogue || bInConversation || InStreetTalk() || OutBridge.bYieldingToPlayer ||
			(Natural && PlayerChar && NearCm<330. && Facing.Dot(LookFlat)>.60),
			Natural,Inflection);
		if (!bInDialogue && !InStreetTalk() && OutBridge.Checkout.Read > .001)
		{
			const FVector Where = Panel + Across * (SpaceCheckout::Lateral * OutBridge.Checkout.LookRight);
			const FVector Lobby = OutBridge.bHasLookAtTarget ? OutBridge.LookAtWorldCm : Panel + Front * 150. + SafeUp * 40.;
			OutBridge.LookAtWorldCm = FMath::Lerp(Lobby, Where, OutBridge.Checkout.Read);
			OutBridge.bHasLookAtTarget = true;
		}
	}
	else
	{
		OutBridge.Checkout = {};
	}
	if (bServing)
	{
		TendCounter(OutBridge, Dt);
	}
	else
	{
		if (CounterMotion.Active) { ClearCounter(); }
		OutBridge.Table = {};
	}
	if (!bArmed && OutBridge.bHasLookAtTarget && NearCm < 850. && !bSettledInCover)
	{
		const float Focus = bServing || bAtCheckout ? .90f : (bInConversation ? .83f : .64f);
		OutBridge.Attention = FMath::Max(OutBridge.Attention,Focus);
	}
	OutBridge.CupMotion = {};
	if (LocoCtx.bHoldingDrink && !bArmed && !OutBridge.bIsSpeaking && !OutBridge.bSpeakingToPlayer
		&& Speed < 18.0 && GetWorld())
	{
		// Different people pause between sips for different lengths of time.
		const double Period = 11.5 + .83 * (AppearanceSeed % 9u);
		const double PhaseTime = FMath::Fmod(GetWorld()->GetTimeSeconds() + .227 * (AppearanceSeed % 197u), Period);
		OutBridge.CupMotion = SpaceRefreshment::PoseAt(static_cast<float>(PhaseTime));
	}
	// Let a final stroke settle when the conversation closes. A worker
	// already reaching for a tool, a cup or a counter only responds with
	// the face and neck. Do not carry a released hand across a seat change.
	const bool bOpenBench = Sitting > .96 && (bLegacyMetaHumanSit ||
		(bInSlot && ActiveSmartClaim.SlotKindMask == ESpaceSmartSlotKind::SitPlazaBench &&
			!ActiveSmartClaim.bHasHandIK));
	OutBridge.SpeechCue.bHandsFree = ((!bEffectiveInSlot && OutBridge.bStandingAtRest) || bOpenBench)
		&& !bArmed && !bSettledInCover && Speed < 13. && !bAtCheckout && !bServing
		&& OutBridge.HeldPropId.IsNone() && ActiveHeldPropId.IsNone()
		&& OutBridge.HandIKAlpha <= .001f && Pose->LeftHandIKAlpha <= .001f
		&& OutBridge.GreetingSecondsLeft <= 0.f && !OutBridge.RoundHand.Active && !OnDayTrip() && !Leading();
	static const bool bTraceReplyHands=FParse::Param(FCommandLine::Get(),TEXT("TraceReplyHands"));
	if (bTraceReplyHands && bInDialogue && GFrameCounter%30==0)
	{
		UE_LOG(LogTemp,Display,TEXT("[reply-hands] %s available=%d prop=%s requested=%s suggested=%s IK=%.2f/%.2f slot=%s still=%d sitting=%.2f low=%.2f near=%.1f speed=%.2f counter=%d service=%d seated=%d game=%d"),
			*GetName(),OutBridge.SpeechCue.bHandsFree,*ActiveHeldPropId.ToString(),*OutBridge.HeldPropId.ToString(),
			*ActiveScheduleDecision.SuggestedHeldProp.ToString(),OutBridge.HandIKAlpha,Pose->LeftHandIKAlpha,
			*SlotKindFName.ToString(),OutBridge.bStandingAtRest,Sitting,Crouch,NearCm,Speed,bAtCheckout,bServing,bOpenBench,
			OutBridge.RoundHand.Active);
	}
	// (Nobody goes on explaining while they sit down or get up.)
	Pose->bConversingGesture = !bArmed && !(BenchVisit && !BenchVisit->Seated())
		&& (OutBridge.bIsSpeaking
			|| OutBridge.Gesture == ESpaceConversationGesture::ExplainHands
			|| OutBridge.Gesture == ESpaceConversationGesture::NodAgree
			|| OutBridge.Gesture == ESpaceConversationGesture::LaughCheerful
			|| OutBridge.Gesture == ESpaceConversationGesture::PointArgumentAngry);

	double ViewerDistCm = FSpaceDailyLife::SeenCm(*this);
	if (const UWorld* WorldPtr = GetWorld())
	{
		if (const APlayerController* FirstPC = WorldPtr->GetFirstPlayerController())
		{
			if (FirstPC->PlayerCameraManager)
			{
				ViewerDistCm = FMath::Min(
					ViewerDistCm,
					FVector::Dist(FirstPC->PlayerCameraManager->GetCameraLocation(), GetActorLocation()));
			}
		}
	}
	OutBridge.ViewerDistanceCm = static_cast<float>(FMath::Clamp(ViewerDistCm, 0.0, 1.0e7));

	OutBridge.FixationOffsetCm=FVector::ZeroVector;
	if (Pose->bLocalAttention)
	{
		const auto* Peer=StreetPeer.Get();
		const bool bWithPartner=(bInDialogue || Peer) && OutBridge.bHasLookAtTarget && !bAtCheckout && !bServing;
		const bool bSpeaking=bWithPartner && OutBridge.bIsSpeaking;
		Pose->Fixation.Advance(Dt,AppearanceSeed,bWithPartner,bSpeaking,
			!bInDialogue && Peer && Peer->ReplyElapsed<Peer->ReplyLength);
		const FVector ToPartner=OutBridge.LookAtWorldCm-GetActorLocation();
		if (bWithPartner)
		{
			const FVector Across=(SafeUp^ToPartner).GetSafeNormal();
			OutBridge.FixationOffsetCm=Across*Pose->Fixation.Lateral+SafeUp*Pose->Fixation.Height;
		}
		const double Bearing=bWithPartner ? FMath::Atan2(ToPartner.Dot(SideVec),ToPartner.Dot(Facing)) : 0.;
		const auto& Cue=OutBridge.SpeechCue;
		Pose->WeightShift.Advance(Dt,AppearanceSeed,Cue.bHandsFree && !bEffectiveInSlot,
			bWithPartner,bSpeaking,Cue.bAddressed,Cue.bLeadRight,Bearing,Pose->Address.Rate,Cue.Lean);
	}
	else
	{
		Pose->Fixation={};
		Pose->WeightShift={};
	}

	if (OutBridge.RoundHand.Active)
	{
		Pose->WeightShift={};
		// Check the visitor's hand on the reveal, then make eye contact
		// again for the reply. Do not move the actual head target for
		// the underlying walk or bench alignment.
		const auto& Round=OutBridge.RoundHand;
		const double Drop=SpaceHandGame::Ease(Round.Seconds,.79,1.39)*
			(1.-SpaceHandGame::Ease(Round.Seconds,1.85,2.39));
		OutBridge.FixationOffsetCm+=(-SafeUp*27.-SideVec*11.)*Drop;
	}

	// The passenger publishes after the chair has chosen the reader,
	// the view outside, or the pilot as the actual gaze target.
	if (!OnFlightDeck() || !SpaceDayTrip::UsePassengerPose()) { PublishFacePose(Pose); }
}

void ASpaceNpc::PublishFacePose(USpaceAnimInstance* Pose)
{
	const auto& OutBridge = Pose->Bridge;
	const FVector SafeUp = Up.IsNearlyZero() ? FVector::UpVector : Up.GetSafeNormal();
	float FaceLookYawRad = FMath::Clamp(Pose->HeadYawRad * 0.45f + FMath::Clamp(Pose->TurnAheadRad * .6f, -.42f, .42f), -.6f, .6f);
	float FaceLookPitchRad = Pose->HeadPitchRad * 0.45f;
	if (OutBridge.bHasLookAtTarget)
	{
		float TargetYawRad = 0.0f;
		float TargetPitchRad = 0.0f;
		USpaceAnimInstance::ComputeClampedLookAtAngles(
			GetActorLocation(),
			Facing,
			SafeUp,
			OutBridge.LookAtWorldCm,
			TargetYawRad,
			TargetPitchRad);
		FaceLookYawRad = TargetYawRad * 0.40f;
		FaceLookPitchRad = TargetPitchRad * 0.45f;
	}

	const int32 NearFaceRankArg = (ActiveNearFaceSlotIndex != INDEX_NONE)
		? ActiveNearFaceSlotIndex
		: (Site ? Site->ActiveNearFaceLodCount() : 0);
	if (bIsMetaHumanBody)
	{
		SpaceMetaHuman::UpdateFaceLodAndRigLogic(this, OutBridge, NearFaceRankArg, FaceLookYawRad, FaceLookPitchRad, 1.0f);
	}
}

// --- the day's round of the mind ------------------------------------------------------------

void ASpaceNpc::TickWorld(const double Dt)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceResident);
	TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(SpaceResidentFull, !bDistantBody);
	const ASpaceCharacter* Player = PlayerOf(GetWorld());
	NearCm = Player ? FVector::Dist(Player->GetActorLocation(), GetActorLocation()) : 1.0e9;
	if (!Site)
	{
		// On the open ground of whichever world it is; in a place, up is the place's own.
		const ASpaceGameMode* Realm = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
		const APlanetActor* Under = Realm ? Realm->BodyAt(GetActorLocation()) : nullptr;
		Up = Under ? Under->UpAt(GetActorLocation()) : GetActorLocation().GetSafeNormal();
	}
	// Far from anyone and with nothing afoot, they think less often (and are not drawn at all).
	const bool bQuiet = Mood == EMood::Calm && !bCrew;
	// (Who walks in plain sight goes on in every frame: at 25 steps a second against 30 frames they stand still in every sixth.)
	static const bool bPriorWalkTick = FParse::Param(FCommandLine::Get(), TEXT("PriorWalkTick"));
	const float Nearby = !bPriorWalkTick && Coast.Goes().SizeSquared() > 100. ? 0.f : 0.04f;
	const double SeenCm = FSpaceDailyLife::SeenCm(*this);
	SetActorTickInterval(!bQuiet || InFocus() ? 0.f : SeenCm > 30000.0 ? 0.5f
		: SeenCm > 12500.0 ? 0.20f : SeenCm > 5000.0 ? 0.08f : SeenCm > 2350.0 ? Nearby : 0.f);
	Grudge = FMath::Max(Grudge - Dt, 0.0);
	SayClock = FMath::Max(SayClock - Dt, 0.0);
	MoodFor += Dt;
	// (Only a fight ran this down. Won or lost with a magazine half in, they stood with both arms before the chest in the middle of it, one of them for 24 seconds.)
	static const bool bPriorRuns = FParse::Param(FCommandLine::Get(), TEXT("PriorReloadRuns"));
	if (!bPriorRuns && Mood != EMood::Fight) { ReloadFor = FMath::Max(ReloadFor-Dt, 0.); HealFor = FMath::Max(HealFor-Dt, 0.); }
	if (!bAway)
	{
		SenseClock -= Dt;
		if (SenseClock <= 0.0)
		{
			SenseClock = (Mood == EMood::Calm ? 0.4 : 0.2) + Chance() * 0.12;
			if (GunBite <= 0.0 || Chance() < 0.02)
			{
				ReadWeapon();
			}
			Sense(Dt);
		}
	}
	if (bCrew && Told == EOrder::Post && Mood != EMood::Calm && (!Foe.IsValid() || FVector::Dist(Foe->GetActorLocation(), GetActorLocation()) > 1500.0 || MoodFor > 20.0))
	{
		Mood = EMood::Calm; // called home: they come, unless the fight is on top of them
		Foe = nullptr;
		Crouch = 0.0;
	}
	// A walk suspends a regular errand without changing its destination,
	// the workplace reservation or the remaining time on the shift.
	if (OnNeighbourWalk() && !bInDialogue && TickNeighbourWalk(Dt)) { return; }
	// Keep listening and sensing danger, suspend the errand until this turn
	// ends. A seated speaker keeps their chair and looks up from it.
	// Low speed can mean the visitor is still pressing forward into a
	// queue. Do not pin a moving pedestrian in a greeting in that case.
	const bool bPassing = bQuiet && !bInDialogue && NearCm<210. && !PassingVisitor(Player,Dt).IsNearlyZero();
	const bool bPauseForVisitor = Greeting.Step(Dt, !bPassing && Player && NearCm < 265.0 && Player->IsFocusingOn(this)
		&& Player->GetVelocity().SizeSquared() < 165.0 * 165.0 && !Player->IsAiming()
		&& bQuiet && !bInDialogue && !bAway && !bHasSmartClaim && Sitting < .1 && CanConverse()) && !bPassing;
	if (ASpaceNpc* Other = StreetPeer.Get(); Other && !bInDialogue && bQuiet && CanConverse())
	{
		const FVector Toward = Other->GetActorLocation() - GetActorLocation();
		const bool bPinned = Sitting > .1 || IsArrivedAtSmartSlot();
		Present(Dt, 0., FVector::ZeroVector, bPinned ? Facing : Toward, false);
		return;
	}
	if ((bInDialogue || bPauseForVisitor) && Player && CanConverse())
	{
		const FVector Toward = Player->GetActorLocation() - GetActorLocation();
		if (bInDialogue) { Pause = 1.0; }
		// A server stays square to the worktop. The eyes and upper
		// spine can follow a visitor without dragging the planted feet.
		const FVector Attend = CounterMotion.Active ? ActiveSmartClaim.FacingWorld : Toward;
		Present(Dt, 0.0, FVector::ZeroVector, Sitting > 0.1 ? Facing : Attend, false);
		return;
	}
	bSoftSteps = false;
	if (FightActsOn())
	{
		if (bSurrendered || Mood != EMood::Calm || FSpaceDailyLife::ToSettle(*this, Dt)) { StandOnBuilt(Dt); }
		if (bSurrendered) { TickGivenUp(Dt); return; }
		// (In a fight these come in their order, after whoever they are up against: see TickFight.)
		if (Mood != EMood::Fight && (TickFloored(Dt) || TickVault(Dt) || (Sitting < .1 && !IsArrivedAtSmartSlot() && !bAway && TickDodge(Dt)))) { return; }
	}
	if (Mood == EMood::Calm && Acts().WonAt > 0. && Sitting < .1) { MindsPrisoner(Dt); }
	const FVector StoodCm = FloorAt;
	const USpaceAnimInstance* Pose = Body ? Cast<USpaceAnimInstance>(Body->GetAnimInstance()) : nullptr;
	const uint64 ShownBefore = Pose ? Pose->RoundFrame : 0;
	switch (Mood)
	{
	case EMood::Fight: TickFight(Dt); break;
	case EMood::Search: TickSearch(Dt); break;
	case EMood::Flee: TickFlee(Dt); break;
	default:
		if (bCrew)
		{
			Crouch = FMath::FInterpConstantTo(Crouch, 0.0, Dt, 3.0);
			TickFollow(Dt);
		}
		else if (Site)
		{
			TickLife(Dt); // (which has people bend to their work)
		}
		else
		{
			Crouch = FMath::FInterpConstantTo(Crouch, 0.0, Dt, 3.0);
			TickCamp(Dt);
		}
		break;
	}
	// (A change of mind that returned early moved nobody in that frame: at a full run they stood still for one picture and went on in the next.)
	static const bool bPriorHitch = FParse::Param(FCommandLine::Get(), TEXT("PriorHitch"));
	if (!bPriorHitch && (Mood == EMood::Fight || Mood == EMood::Search) && Pose && Body && Body->GetAnimInstance() == Pose && Pose->RoundFrame != GFrameCounter && ShownBefore+1 == GFrameCounter && Acts().CarriedFrame+1 != GFrameCounter && StreetVelocity.Size() > 60. && FloorAt.Equals(StoodCm, .01)
		&& bIsMetaHumanBody && FightActsOn() && !IsDead() && !bSurrendered && Sitting < .1 && !Berth && !OnFlightDeck() && !ShipAboard() && !bHasSmartClaim && !Acts().bFloored && !Acts().Vaulting() && Acts().ReelFor <= 0. && Acts().Body.Slide < .01 && Acts().Body.Prone < .01 && Acts().Body.ProneUp < .01)
	{
		Acts().CarriedFrame = GFrameCounter; // (one step, and not again in the next: whoever really holds them still is to have them)
		const FVector Goes = StreetVelocity;
		const bool bFree = Advance(Goes, Goes.Size(), Dt);
		Present(Dt, bFree ? Goes.Size() : 0., Goes.GetSafeNormal(), Facing, true);
	}
}

// --- fighting -----------------------------------------------------------------------------------

void ASpaceNpc::PlanFight()
{
	PlanClock = 2.0 + Chance() * 1.8;
	AActor* Target = Foe.Get();
	if (!Target)
	{
		return;
	}
	const FVector Them = Target->GetActorLocation() - Up * 91.0;
	const FVector ThemChest = Target->GetActorLocation() + Up * ChestCm;
	const FVector Gap = Them - FloorAt;
	const FVector Toward = (Gap - Up * FVector::DotProduct(Gap, Up)).GetSafeNormal(UE_SMALL_NUMBER, Facing);
	const FVector Across = FVector::CrossProduct(Up, Toward);
	const double Far = Gap.Size();
	// How far off they like to fight: nearer with a pistol, nearer still if the other cannot be seen from here.
	// (A fight that is getting nowhere is pressed: the longer it has gone on, the nearer they come.)
	const double Liked = FMath::Clamp(GunReach * 0.3, 600.0, 3200.0) * (bSeesFoe ? 1.0 : 0.6) * FMath::Clamp(1.15 - MoodFor / 45.0, 0.35, 1.0);
	const bool bHurt = Health < MaxHealth * 0.45;
	const ASpaceCharacter* Player = PlayerOf(GetWorld());

	// Phase B VS3 Coordinated Squad Roles: gather allied fighters on foot & assign Suppressor / Flanker / Pointman.
	const FVector RawThreatFwd = Target->GetActorForwardVector();
	const FVector ThreatFwdWorld = (RawThreatFwd - Up * FVector::DotProduct(RawThreatFwd, Up)).GetSafeNormal(UE_SMALL_NUMBER, -Toward);

	auto ResolveFighterId = [](const ASpaceNpc* FighterPtr) -> int32
	{
		if (FighterPtr->PersonId >= 0)
		{
			return FighterPtr->PersonId;
		}
		if (FighterPtr->SmartClaimantId > 0)
		{
			return FighterPtr->SmartClaimantId;
		}
		return static_cast<int32>(FighterPtr->GetUniqueID());
	};

	const int32 MyFighterId = ResolveFighterId(this);
	TArray<SpaceSquadTacticsDetail::FSquadFighterDesc> SquadAllies;
	for (AActor* EachActor : Everyone(GetWorld()))
	{
		const ASpaceNpc* AllyNpc = Cast<ASpaceNpc>(EachActor);
		if (!AllyNpc || AllyNpc->Side() != Side() || AllyNpc->IsDead() || AllyNpc->IsOutOfIt() || AllyNpc->bAway)
		{
			continue;
		}
		const bool bAllyEngaged = (AllyNpc == this)
			|| (AllyNpc->IsFighting() && FVector::Dist(AllyNpc->FloorAt, FloorAt) <= 3200.0)
			|| (AllyNpc->bFighter && FVector::Dist(AllyNpc->FloorAt, Them) <= 2800.0);
		if (!bAllyEngaged)
		{
			continue;
		}
		SpaceSquadTacticsDetail::FSquadFighterDesc Desc;
		Desc.FighterId = ResolveFighterId(AllyNpc);
		Desc.PositionCm = AllyNpc->FloorAt;
		Desc.DistToThreatCm = FVector::Dist(AllyNpc->FloorAt, Them);
		Desc.HealthShare = AllyNpc->HealthShare();
		Desc.bHasLongGun = (AllyNpc->GunReach >= 9000.0);
		SquadAllies.Add(Desc);
	}
	if (SquadAllies.IsEmpty())
	{
		SpaceSquadTacticsDetail::FSquadFighterDesc SelfDesc;
		SelfDesc.FighterId = MyFighterId;
		SelfDesc.PositionCm = FloorAt;
		SelfDesc.DistToThreatCm = Far;
		SelfDesc.HealthShare = HealthShare();
		SelfDesc.bHasLongGun = (GunReach >= 9000.0);
		SquadAllies.Add(SelfDesc);
	}

	TArray<SpaceSquadTacticsDetail::FSquadRoleAssignment> SquadAssignments;
	SpaceSquadTacticsDetail::AssignSquadRoles(SquadAllies, Them, ThreatFwdWorld, Up, SquadAssignments);
	SpaceSquadTacticsDetail::ESquadCombatRole MyRole = SpaceSquadTacticsDetail::ESquadCombatRole::Pointman;
	int32 MyFlankSide = 1;
	for (const SpaceSquadTacticsDetail::FSquadRoleAssignment& RoleRec : SquadAssignments)
	{
		if (RoleRec.FighterId == MyFighterId)
		{
			MyRole = RoleRec.Role;
			MyFlankSide = RoleRec.FlankSideSign;
			break;
		}
	}

	FNpcCombatRuntimeState& SquadState = GetNpcCombatState(this);
	SquadState.AssignedRole = MyRole;
	SquadState.AssignedFlankSide = MyFlankSide;

	// Phase B VS2/VS3 Tactical Cover Priority: query registered 25-prop Smart-Object cover slots first (<= 18 m).
	// Falls back cleanly to legacy ad-hoc ray cover only when no registered tactical cover slot applies.
	const bool bHoldingRegisteredCover = bHasSmartClaim
		&& ActiveSmartClaim.IsValid()
		&& ((ActiveSmartClaim.SlotKindMask & ESpaceSmartSlotKind::CoverAny) != 0u);

	if (Site != nullptr && Site->SmartObjects().CoverPropDefinitionCount() > 0 && Site->SmartObjects().LiveSlotCount() > 0)
	{
		if (bHoldingRegisteredCover)
		{
			const FVector HoldFacingFlat = (ActiveSmartClaim.FacingWorld - Up * FVector::DotProduct(ActiveSmartClaim.FacingWorld, Up)).GetSafeNormal();
			double HoldThreatDot = 1.0;
			const bool bHoldCompromised = SpaceSquadTacticsDetail::ShouldReleaseAndReclaimCover(
				ActiveSmartClaim.EntryStandWorldCm,
				ActiveSmartClaim.FacingWorld,
				Them,
				Up,
				SquadState.TimeSinceLastCoverClaimSec,
				HoldThreatDot);
			const double HoldRangeCm = FVector::Dist(ActiveSmartClaim.EntryStandWorldCm, Them);
			const bool bWithinCrewTether = !bCrew || !Player || FVector::Dist(Player->GetActorLocation(), ActiveSmartClaim.EntryStandWorldCm) <= 3000.0;
			const double HoldFlankAngleDeg = SpaceSquadTacticsDetail::ComputeFlankAngleOffThreatForwardDeg(
				ActiveSmartClaim.EntryStandWorldCm, Them, ThreatFwdWorld, Up);
			const bool bFlankerNeedsFlankBound = (MyRole == SpaceSquadTacticsDetail::ESquadCombatRole::Flanker)
				&& (SquadAllies.Num() >= 2)
				&& (HoldFlankAngleDeg < SpaceSquadTacticsDetail::FlankMinAngleDeg - 5.0)
				&& (SquadState.FlankReboundCooldownSec <= 0.0)
				&& (SquadState.TimeSinceLastCoverClaimSec >= SpaceSquadTacticsDetail::CoverReclaimHysteresisSec);

			if (!bHoldCompromised
				&& !bFlankerNeedsFlankBound
				&& HoldRangeCm > SpaceSquadTacticsDetail::CqcCloseTransitionRangeCm
				&& HoldRangeCm <= FMath::Max(GunReach * 1.1, 3500.0)
				&& bWithinCrewTether)
			{
				bInCover = true;
				bCoverLow = (ActiveSmartClaim.SlotKindMask & ESpaceSmartSlotKind::CombatCoverLow) != 0u;
				SquadState.CoverNormalWorld = HoldFacingFlat.IsNearlyZero() ? Toward : HoldFacingFlat;
				(void)Far;
				return;
			}
			// Flanked (dot < 0.15 past hysteresis), rushed (< 2.4 m), flanker bounding, or out of tether: release cleanly.
			ReleaseActiveSmartClaim();
		}

		if (SmartClaimantId <= 0)
		{
			SmartClaimantId = AllocateCombatSmartClaimantId();
		}

		FSpaceSmartObjectClaim TacticalCoverClaim;
		FVector TacticalPeekWorldCm = FVector::ZeroVector;
		uint8 TacticalPeekMode = 0u;
		if (SpaceSquadTacticsDetail::ClaimRoleAwareTacticalCover(
			Site->SmartObjects(),
			MyRole,
			MyFlankSide,
			FloorAt,
			Them,
			ThreatFwdWorld,
			Up,
			static_cast<float>(TacticalCoverSearchRadiusM),
			SmartClaimantId,
			TacticalCoverClaim,
			TacticalPeekWorldCm,
			TacticalPeekMode))
		{
			FVector CoverFloor = TacticalCoverClaim.EntryStandWorldCm;
			FloorUnder(TacticalCoverClaim.EntryStandWorldCm, CoverFloor);
			const double CoverDeltaZCm = FMath::Abs(FVector::DotProduct(CoverFloor - FloorAt, Up));
			const bool bCoverWithinTether = !bCrew || !Player || FVector::Dist(Player->GetActorLocation(), CoverFloor) <= 3000.0;

			if (CoverDeltaZCm <= 250.0 && bCoverWithinTether)
			{
				const bool bClaimMoved = FVector::Dist(CoverFloor, SpotCm) > 60.0;
				const bool bClaimLow = (TacticalCoverClaim.SlotKindMask & ESpaceSmartSlotKind::CombatCoverLow) != 0u;
				FVector ClaimPeekSpot = CoverFloor;
				if (!bClaimLow && !TacticalPeekWorldCm.IsNearlyZero())
				{
					ClaimPeekSpot = TacticalPeekWorldCm;
					FloorUnder(TacticalPeekWorldCm, ClaimPeekSpot);
				}

				ActiveSmartClaim = TacticalCoverClaim;
				bHasSmartClaim = true;
				bArrivedAtSmartSlot = FVector::Dist(FloorAt, CoverFloor) <= 60.0;
				SpotCm = CoverFloor;
				PeekCm = ClaimPeekSpot;
				bInCover = true;
				bCoverLow = bClaimLow;

				SquadState.PreferredCoverPeekMode = TacticalPeekMode;
				SquadState.CoverNormalWorld = (TacticalCoverClaim.FacingWorld - Up * FVector::DotProduct(TacticalCoverClaim.FacingWorld, Up))
					.GetSafeNormal(UE_SMALL_NUMBER, Toward);
				SquadState.CoverPeekWorldCm = TacticalPeekWorldCm;
				SquadState.bInHandToHandCqc = false;
				SquadState.TimeSinceLastCoverClaimSec = 0.0;
				SquadState.FlankReboundCooldownSec = (MyRole == SpaceSquadTacticsDetail::ESquadCombatRole::Flanker) ? 4.5 : 2.5;
				SquadState.bBoundingToCover = !bArrivedAtSmartSlot;
				SquadState.bUseJogSprintDb = !bArrivedAtSmartSlot
					&& ((MyRole == SpaceSquadTacticsDetail::ESquadCombatRole::Flanker) || FVector::Dist(FloorAt, CoverFloor) > 260.0);
				SquadState.CadencePhase = SquadState.bBoundingToCover
					? SpaceSquadTacticsDetail::ECombatCadencePhase::BoundingToCover
					: SpaceSquadTacticsDetail::ECombatCadencePhase::HoldingCover;

				if (bClaimMoved)
				{
					bPeeking = false;
					PeekClock = (MyRole == SpaceSquadTacticsDetail::ESquadCombatRole::Suppressor)
						? (0.25 + Chance() * 0.45)
						: (0.4 + Chance() * 0.7);
					if (Chance() < 0.38)
					{
						if (MyRole == SpaceSquadTacticsDetail::ESquadCombatRole::Flanker)
						{
							Say(MyFlankSide >= 0 ? TEXT("Flanking right! Cover me!") : TEXT("Flanking left! Keep them pinned!"), 3500.0);
						}
						else if (MyRole == SpaceSquadTacticsDetail::ESquadCombatRole::Suppressor)
						{
							Say(TEXT("Suppressing! Move up!"), 3500.0);
						}
						else
						{
							static const TCHAR* CoverCalls[] = {TEXT("Moving!"), TEXT("Cover me!"), TEXT("Taking cover!"), TEXT("Advancing!")};
							Say(CoverCalls[static_cast<int32>(Chance() * 3.99)], 3500.0);
						}
					}
				}
				(void)Far;
				return;
			}
			// Reject unreachable / off-tether slot cleanly with zero leaked claims.
			Site->SmartObjects().ReleaseClaim(TacticalCoverClaim.ClaimHandle, SmartClaimantId);
		}
	}
	else if (bHoldingRegisteredCover)
	{
		ReleaseActiveSmartClaim();
	}

	FCollisionQueryParams Sight(FName(TEXT("NpcCover")), false, this);
	Sight.AddIgnoredActors(Everyone(GetWorld()));
	const auto Hidden = [&](const FVector& From)
	{
		FHitResult Block;
		return NearCm < 40000.0 && GetWorld()->LineTraceSingleByChannel(Block, From, ThemChest, ECC_Visibility, Sight);
	};
	double BestScore = -1.0e9;
	FVector BestAt = FloorAt;
	FVector BestPeek = FloorAt;
	bool bBestCover = false;
	bool bBestLow = false;
	for (int32 Index = 0; Index < 14; ++Index)
	{
		// Where they are; a ring of places round about; and a few on the arc at their liked range, out to the flanks.
		FVector At = FloorAt;
		if (Index >= 1 && Index < 9)
		{
			const double Angle = UE_TWO_PI * (Index - 1) / 8.0 + Chance() * 0.5;
			At = FloorAt + (Toward * FMath::Cos(Angle) + Across * FMath::Sin(Angle)) * (300.0 + Chance() * 700.0);
		}
		else if (Index >= 9)
		{
			const double Angle = (Index - 11) * 0.5 + (Chance() - 0.5) * 0.3;
			At = Them - (Toward * FMath::Cos(Angle) + Across * FMath::Sin(Angle)) * Liked;
			// (No further than they can get to in one go.)
			if (FVector::Dist(At, FloorAt) > 1500.0)
			{
				At = FloorAt + (At - FloorAt).GetSafeNormal() * 1500.0;
			}
		}
		FVector Floor;
		if (Index > 0 && (!FloorUnder(At, Floor) || FMath::Abs(FVector::DotProduct(Floor - FloorAt, Up)) > 250.0))
		{
			continue;
		}
		At = Index > 0 ? Floor : At;
		if (Index > 0 && NearCm < 40000.0)
		{
			// Somewhere they can walk straight to.
			FHitResult Wall;
			if (GetWorld()->SweepSingleByChannel(Wall, FloorAt + Up * 105.0, At + Up * 105.0, FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(22.f), Sight))
			{
				continue;
			}
		}
		const bool bLowHidden = Hidden(At + Up * 62.0);
		const bool bHighHidden = Hidden(At + Up * 158.0);
		bool bCover = false;
		bool bLow = false;
		FVector Peek = At;
		if (bLowHidden && !bHighHidden)
		{
			bCover = true; // something to duck behind and shoot over
			bLow = true;
		}
		else if (bHighHidden)
		{
			// Something to stand behind: good if a step to one side gives a shot.
			for (const double Side : {115.0, -115.0})
			{
				FVector Out;
				if (FloorUnder(At + Across * Side, Out) && !Hidden(Out + Up * 158.0))
				{
					bCover = true;
					Peek = Out;
					break;
				}
			}
		}
		const double Range = FVector::Dist(At, Them);
		double Score = (bCover ? (bHurt ? 7.0 : 4.0) : 0.0) + (!bCover && !bHighHidden ? 1.0 : 0.0) - (bHighHidden && !bCover ? 5.0 : 0.0);
		Score -= FMath::Abs(Range - Liked) / 500.0;
		Score -= FVector::Dist(At, FloorAt) / 600.0;
		Score -= Range < 350.0 ? 4.0 : 0.0;
		Score += Index == 0 && bInCover ? 1.5 : 0.0; // a good place is not left lightly
		// Not on top of their own people; and the player's own stay within call of the player.
		for (AActor* Each : Everyone(GetWorld()))
		{
			const ASpaceNpc* Friend = Cast<ASpaceNpc>(Each);
			if (!Friend || Friend == this || Friend->Side() != Side() || Friend->IsDead()) { continue; }
			// (Where they are going counts as much as where they are: two who plan at once both like the same corner.)
			const bool bTaken = Friend->IsFighting() && !Friend->SpotCm.IsNearlyZero() && FVector::Dist(Friend->SpotCm, At) < 260.0;
			if (bTaken || FVector::Dist(Friend->GetActorLocation() - Up * 91.0, At) < 260.0) { Score -= 3.0; }
			// Nor in front of a friend's muzzle, nor with a friend in front of their own.
			const FVector Shot = Them - At, Way = Shot.GetSafeNormal();
			const double Along = FVector::DotProduct(Friend->FloorAt - At, Way);
			if (Along > 60. && Along < Shot.Size() - 60. && (Friend->FloorAt - At - Way * Along).Size() < 75.) { Score -= 2.5; }
		}
		if (bCrew && Player && FVector::Dist(Player->GetActorLocation(), At) > 3000.0)
		{
			Score -= 6.0;
		}
		// Role-biased tactical positioning on open/unregistered cover (Flankers seek 35..85 deg flank angles).
		const double CandFlankDeg = SpaceSquadTacticsDetail::ComputeFlankAngleOffThreatForwardDeg(At, Them, ThreatFwdWorld, Up);
		if (MyRole == SpaceSquadTacticsDetail::ESquadCombatRole::Flanker
			&& CandFlankDeg >= SpaceSquadTacticsDetail::FlankMinAngleDeg
			&& CandFlankDeg <= SpaceSquadTacticsDetail::FlankMaxAngleDeg)
		{
			Score += 2.5;
		}
		else if (MyRole == SpaceSquadTacticsDetail::ESquadCombatRole::Suppressor && bCover)
		{
			Score += 1.2;
		}
		Score += Index >= 9 && Index != 11 && Skill >= 3 ? 1.0 : 0.0;
		if (Score > BestScore)
		{
			BestScore = Score;
			BestAt = At;
			BestPeek = Peek;
			bBestCover = bCover;
			bBestLow = bLow;
		}
	}
	const bool bMoved = FVector::Dist(BestAt, SpotCm) > 60.0;
	SpotCm = BestAt;
	PeekCm = BestPeek;
	bInCover = bBestCover;
	bCoverLow = bBestLow;
	{
		SquadState.bInHandToHandCqc = false;
		SquadState.TimeSinceLastCoverClaimSec = 0.0;
		SquadState.bBoundingToCover = bMoved && bInCover;
		SquadState.bUseJogSprintDb = SquadState.bBoundingToCover
			&& ((MyRole == SpaceSquadTacticsDetail::ESquadCombatRole::Flanker) || FVector::Dist(FloorAt, SpotCm) > 260.0);
		if (bInCover)
		{
			SquadState.CoverNormalWorld = Toward;
			SquadState.CoverPeekWorldCm = bCoverLow ? (SpotCm + Up * 145.0) : PeekCm;
			SquadState.PreferredCoverPeekMode = bCoverLow
				? 1u
				: (FVector::DotProduct(PeekCm - SpotCm, Across) >= 0.0 ? 3u : 2u);
		}
		else
		{
			SquadState.CoverNormalWorld = FVector::ZeroVector;
			SquadState.CoverPeekWorldCm = FVector::ZeroVector;
			SquadState.PreferredCoverPeekMode = 0u;
		}
	}
	if (bMoved)
	{
		bPeeking = false;
		PeekClock = 0.4 + Chance() * 0.8;
		if (bInCover && Chance() < 0.3)
		{
			static const TCHAR* Calls[] = {TEXT("Moving!"), TEXT("Cover me!"), TEXT("Going left!"), TEXT("Keep their heads down!")};
			Say(Calls[static_cast<int32>(Chance() * 3.99)], 3500.0);
		}
	}
	(void)Far;
}

void ASpaceNpc::FireAt(AActor* Target, const double Dt)
{
	ShotClock -= Dt;
	if (!bSeesFoe || !Target)
	{
		return;
	}
	React -= Dt;
	const FNpcCombatRuntimeState* DivFireState = FindNpcCombatState(this);
	const bool bDivCoverGate = (DivFireState != nullptr && DivFireState->bDivisionCoverActive);
	const bool bDivAllowedToFire = bDivCoverGate && DivFireState->LastDivisionSnapshot.bCanFireWeapon;
	const bool bCoverBlocksShot = bDivCoverGate
		? !bDivAllowedToFire
		: ((bInCover && !bPeeking && !bCoverLow) || Crouch > 0.5);
	if (React > 0.0 || ReloadFor > 0.0 || HealFor > 0.0 || bCoverBlocksShot)
	{
		return;
	}
	ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	ASpaceBattle* Guns = Battle ? Battle.Get() : Game ? Game->Fight() : nullptr;
	const FVector Eye = GetActorLocation() + Up * EyeCm;
	const FVector Aim = Target->GetActorLocation() + Up * (ChestCm - 8.0) - Eye;
	const double Far = Aim.Size();
	const FVector Level = (Aim - Up * FVector::DotProduct(Aim, Up)).GetSafeNormal();
	if (!Guns || Far > GunReach * 1.15 || FVector::DotProduct(Facing, Level) < 0.95 || (DivFireState && DivFireState->Cover.Steps.ComesRound()))
	{
		return;
	}
	if (Mag <= 0)
	{
		// Another charge pack from what they carry, if there is one.
		FSpacePerson* Who = Game ? Game->Politics().Person(PersonId) : nullptr;
		if (!Who || Who->Pack.Remove(TEXT("charge_pack"), 1) > 0)
		{
			ReloadFor = 2.1;
			Mag = GunMag;
			// Immediately dip back behind cover while reloading the magazine.
			bPeeking = false;
			PeekClock = FMath::Max(PeekClock, ReloadFor);
			FNpcCombatRuntimeState& ReloadState = GetNpcCombatState(this);
			ReloadState.CadencePhase = SpaceSquadTacticsDetail::ECombatCadencePhase::ReloadingInCover;
			ReloadState.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponReload"));
			if (Chance() < 0.5)
			{
				Say(TEXT("Reloading!"), 3000.0);
			}
		}
		else
		{
			// Empty magazine & no spare charge packs: dry-fire click, holster, and fall back to cover/flee (zero fistfighting).
			if (USpaceAnimInstance* DryAnim = Body ? Cast<USpaceAnimInstance>(Body->GetAnimInstance()) : nullptr)
			{
				DryAnim->DryFire();
			}
			ReleaseActiveSmartClaim();
			bInCover = false;
			bCoverLow = false;
			bPeeking = false;
			ResetNpcCombatCoverAndCqc(this);
			GunBite = 0.0;
			ShowGun(false);
			Say(TEXT("I'm out! Falling back!"), 3000.0);
			Mood = EMood::Flee;
			MoodFor = 0.0;
			ThreatCm = Target->GetActorLocation();
			bThere = false;
			Way.Reset();
		}
		return;
	}
	if (ShotClock > 0.0)
	{
		return;
	}
	const FNpcCombatRuntimeState* FireRoleState = FindNpcCombatState(this);
	const bool bSuppressingRole = FireRoleState != nullptr
		&& FireRoleState->AssignedRole == SpaceSquadTacticsDetail::ESquadCombatRole::Suppressor;
	if (BurstLeft <= 0)
	{
		BurstLeft = GunBurst + (bSuppressingRole ? 2 : (GunBurst > 1 && Chance() < 0.4 ? 1 : 0));
		if (Game)
		{
			Game->Noise(GetActorLocation(), this, 7000.0);
		}
		SpaceNpcSystemsBridge::NotifyGunfireThreat(
			GetWorld(),
			GetActorLocation(),
			FSpaceNpcLivingDirector::DefaultGunfireAlertRadiusM,
			1.0f);
	}
	// How wide of the mark: steadier with practice, worse at range, on the move, and at someone who is moving.
	const double Swerve = FMath::Min(Target->GetVelocity().Size() / 45000.0, 0.02);
	const double Wide = 0.008 + 0.024 / (1.0 + Skill) + Far / 420000.0 + (MoveDir.IsNearlyZero() ? 0.0 : 0.016) + Swerve;
	const FVector Off = FVector(Chance() - 0.5, Chance() - 0.5, Chance() - 0.5) * 2.0 * Wide;
	const FVector Muzzle = Eye + Facing * 55.0 - Up * 12.0;
	Guns->Fire(this, Muzzle, ((Target->GetActorLocation() + Up * (ChestCm - 8.0) - Muzzle).GetSafeNormal() + Off).GetSafeNormal() * 52000.0, GunBite, 0.09);
	{
		FNpcCombatRuntimeState& RecoilState = GetNpcCombatState(this);
		++RecoilState.RecoilPulseId;
		RecoilState.ActiveCombatMontageSlot = FName(TEXT("UpperBody.AdditiveRecoil"));
	}
	--Mag;
	--BurstLeft;
	const double PauseBase = 0.55 + Chance() * 0.9 - 0.05 * Skill;
	ShotClock = BurstLeft > 0 ? GunEvery : (bSuppressingRole ? PauseBase * 0.72 : PauseBase);
}

#include "SpaceFightMoves.inl"
#include "SpaceFightArms.inl"
#include "SpaceCoverFight.inl"
#include "SpaceFightActs.inl"

void ASpaceNpc::TickFight(const double Dt)
{
	const FSpaceFightCost::FScope Cost(FSpaceFightCost::Fight);
	AActor* Target = Foe.Get();
	ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	double TargetDistCm = Target ? FVector::Dist(Target->GetActorLocation(), GetActorLocation()) : 1.0e9;

	FNpcCombatRuntimeState& FightState = GetNpcCombatState(this);
	FightState.TimeSinceLastCoverClaimSec += Dt;
	FightState.FlankReboundCooldownSec = FMath::Max(0.0, FightState.FlankReboundCooldownSec - Dt);
	FightState.HeavyIncomingFireSec = FMath::Max(0.0, FightState.HeavyIncomingFireSec - Dt);
	FightState.RecentDamageAccum = FMath::Max(0.0, FightState.RecentDamageAccum - 6.0 * Dt);
	if (FightState.LastObservedHealth < 0.0)
	{
		FightState.LastObservedHealth = Health;
	}
	else if (Health < FightState.LastObservedHealth)
	{
		const double DamageTaken = FightState.LastObservedHealth - Health;
		FightState.RecentDamageAccum += DamageTaken;
		RecordNpcHitReact(
			FightState,
			DamageTaken,
			GetActorLocation(),
			Facing,
			Up,
			Target ? Target->GetActorLocation() : ThreatCm,
			Target != nullptr || !ThreatCm.IsNearlyZero());
		if (DamageTaken >= 8.0 || FightState.RecentDamageAccum >= 10.0)
		{
			FightState.HeavyIncomingFireSec = SpaceSquadTacticsDetail::HeavyIncomingFireHoldSec;
			bPeeking = false;
			PeekClock = FMath::Max(PeekClock, 1.0);
		}
	}
	FightState.LastObservedHealth = Health;

	if (OwnCoverFight() && GunBite > 0.0 && (!Target || !IsFoeOf(Target)))
	{
		// That one is done with. Whoever else is shooting is next, and nobody stands up out of cover in between.
		AActor* Next = nullptr;
		double Near = 7500.;
		for (AActor* Each : Everyone(GetWorld()))
		{
			const ASpaceNpc* Npc = Cast<ASpaceNpc>(Each);
			const double Far = Npc ? FVector::Dist(Npc->FloorAt, FloorAt) : 1.e9;
			if (Far < Near && Npc->IsFighting() && IsFoeOf(Npc)) { Near = Far; Next = Each; }
		}
		if (Next)
		{
			Foe = Next;
			LastSeenCm = Cast<ASpaceNpc>(Next)->FloorAt;
			LostFor = 0.;
			React = .25+.35*Chance();
			if (Target && Chance() < .4) { Say(Chance() < .5 ? TEXT("Got one!") : TEXT("One down!"), 3000.); }
			Target = Next;
			TargetDistCm = Near;
		}
	}

	if (TickFightActs(Dt, Target && IsFoeOf(Target) ? Target : nullptr)) { return; }

	// Close-quarters sidearm / hipfire / tactical reposition whenever an enemy rushes inside 2.4 m (2.8 m exit hysteresis).
	// Hand-to-hand fistfighting is retired in live gun combat: armed fighters draw sidearm/hipfire & backpedal to open spacing.
	// (With a rifle in both hands nobody puts it away because somebody has come near: 96 changes of weapon in five minutes, a third of them back
	// again within four seconds. They give ground and shoot with what they hold. And only for somebody they see, not for one behind the same wall.)
	static const bool bPriorCloseArms = FParse::Param(FCommandLine::Get(), TEXT("PriorCloseArms"));
	const bool bKeepsArms = !bPriorCloseArms && FightActsOn() && bIsMetaHumanBody && !Berth && !IsCombatShowcaseMode();
	const double CqcThresholdCm = FightState.bCloseQuartersSidearm || FightState.bTooClose
		? SpaceSquadTacticsDetail::CqcExitHysteresisRangeCm
		: SpaceSquadTacticsDetail::CqcCloseTransitionRangeCm;
	const bool bCloseQuartersThreat = Target != nullptr && IsFoeOf(Target) && (TargetDistCm < CqcThresholdCm) && (!bKeepsArms || bSeesFoe || LostFor < .6);

	if (!Target || !IsFoeOf(Target) || GunBite <= 0.0)
	{
		// Dead, gone, out of ammo, or at peace again: release any cover claim cleanly (zero leaks!), then move on.
		const bool bWon = Target && Cast<ASpaceNpc>(Target) && Cast<ASpaceNpc>(Target)->IsDead();
		ReleaseActiveSmartClaim();
		ResetNpcCombatCoverAndCqc(this);
		Foe = nullptr;
		bSeesFoe = false;
		if (GunBite <= 0.0 && Target && IsFoeOf(Target))
		{
			Mood = EMood::Flee;
			ThreatCm = Target->GetActorLocation();
			bThere = false;
		}
		else
		{
			Mood = GunBite > 0.0 && (!bCrew || (FightActsOn() && Target)) ? EMood::Search : EMood::Calm;
			bThere = true;
			if (Mood == EMood::Search) { BeginAfter(); }
		}
		MoodFor = 0.0;
		ErrandFor = 3.0 + Chance() * 3.0;
		Way.Reset();
		bInCover = false;
		bCoverLow = false;
		bPeeking = false;
		if (bWon && Chance() < 0.5)
		{
			static const TCHAR* Done[] = {TEXT("Target down."), TEXT("That's one."), TEXT("Clear.")};
			Say(Done[static_cast<int32>(Chance() * 2.99)], 3000.0);
		}
		Present(Dt, 0.0, FVector::ZeroVector, Facing, GunBite > 0.0);
		return;
	}

	// Close-Quarters Gun Combat (< 2.4 m): draw sidearm / hipfire & tactically backpedal to reopen firing space.
	if (bCloseQuartersThreat)
	{
		if (OwnCoverFight()) { LeaveCover(); }
		if (bHasSmartClaim || FightState.bDivisionCoverActive)
		{
			ReleaseActiveSmartClaim();
			ReleaseDivisionCoverState(FightState, GetWorld());
		}
		bInCover = false;
		bCoverLow = false;
		bPeeking = false;
		Crouch = FMath::FInterpConstantTo(Crouch, 0.0, Dt, 4.0);
		ReloadFor = FMath::Max(ReloadFor - Dt, 0.0);

		FightState.bInHandToHandCqc = false;
		FightState.bCloseQuartersSidearm = !bKeepsArms;
		FightState.bTooClose = bKeepsArms;
		if (bKeepsArms && Mag <= 0 && ReloadFor <= 0.) { SwapArms(Target, true); }
		FightState.bBoundingToCover = false;
		FightState.bUseJogSprintDb = false;
		FightState.CoverNormalWorld = FVector::ZeroVector;
		FightState.CoverPeekWorldCm = FVector::ZeroVector;
		FightState.PreferredCoverPeekMode = 0u;
		FightState.MeleeActiveSec = 0.0;

		const FVector ToFoe = Target->GetActorLocation() - GetActorLocation();
		const FVector FlatToFoe = (ToFoe - Up * FVector::DotProduct(ToFoe, Up)).GetSafeNormal(UE_SMALL_NUMBER, Facing);
		const FVector LateralVec = FVector::CrossProduct(Up, FlatToFoe).GetSafeNormal();
		const double SidestepSign = (FightState.AssignedFlankSide >= 0) ? 1.0 : -1.0;
		FVector EvadeDir = (-FlatToFoe * 0.82 + LateralVec * (0.45 * SidestepSign)).GetSafeNormal();
		// (Round whoever lies there, and not backwards through them.)
		for (AActor* Each : Everyone(GetWorld()))
		{
			const ASpaceNpc* Lies = bKeepsArms ? Cast<ASpaceNpc>(Each) : nullptr;
			if (!Lies || Lies == this || !(Lies->IsDead() || Lies->IsOutOfIt())) { continue; }
			const FVector Gap = FVector::VectorPlaneProject(Lies->FloorAt-FloorAt, Up);
			if (Gap.Size() > 150. || (Gap | EvadeDir) < 0.) { continue; }
			const double Off = Gap | LateralVec;
			EvadeDir = (EvadeDir-LateralVec*((Off >= 0. ? 1.2 : -1.2)*(1.-Gap.Size()/190.))).GetSafeNormal(UE_SMALL_NUMBER, EvadeDir);
		}

		double RepositionSpeed = CloseQuartersRepositionSpeedCm;
		// (Not in the very frame they see them, nor at full pace at once: face to face both went backwards together like two on rails, and nobody was ever
		// near enough to strike out. The braver of the two hardly gives way.)
		static const bool bPriorGives = FParse::Param(FCommandLine::Get(), TEXT("PriorGivesWay"));
		if (bKeepsArms && !bPriorGives)
		{
			FSpaceFightActs& Mine = Acts();
			const ASpaceNpc* Them = Cast<ASpaceNpc>(Target);
			const FSpaceCoverMind* Theirs = Them ? Them->CoverMind() : nullptr;
			const bool bHolds = Theirs && Them->IsFighting() && (FightState.Cover.Nerve > Theirs->Nerve || (FightState.Cover.Nerve == Theirs->Nerve && PersonId > Them->PersonId));
			Mine.CloseFor += Dt;
			Mine.ClosePace = Mine.CloseFor < .25+.05*(PersonId % 6) ? 0. : FMath::FInterpConstantTo(Mine.ClosePace, bHolds && Mine.CloseFor < 2. ? 60. : CloseQuartersRepositionSpeedCm, Dt, 420.); // (nobody stands their ground like a post)
			RepositionSpeed = Mine.ClosePace;
		}
		MoveDir = FVector::ZeroVector;
		bool bHoldsFire = false;
		if (bKeepsArms) { AtArms(Dt, Target, EvadeDir, RepositionSpeed, bHoldsFire); }
		if (RepositionSpeed > 1. && !Advance(EvadeDir * 100.0, RepositionSpeed, Dt))
		{
			if (!Advance(LateralVec * (SidestepSign * 100.0), 135.0, Dt))
			{
				RepositionSpeed = 0.0;
			}
			else
			{
				RepositionSpeed = 135.0;
			}
		}

		if (bHoldsFire) { BurstLeft = 0; }
		else if (FightState.HolsterTimerSec <= 0.0 && FightState.EquipTimerSec <= 0.0)
		{
			FireAt(Target, Dt);
		}

		const FVector CloseLook = Target->GetActorLocation() + Up * ChestCm - (GetActorLocation() + Up * EyeCm);
		Present(Dt, RepositionSpeed, MoveDir, CloseLook, true);
		return;
	}

	Acts().CloseFor = Acts().ClosePace = 0.;
	Acts().Arms = FSpaceFightActs::EArms::None;
	if (FightState.bCloseQuartersSidearm || FightState.bTooClose || FightState.bInHandToHandCqc)
	{
		// Enemy disengaged beyond 2.8 m: seamlessly return to primary weapon & tactical cover cadence.
		FightState.bCloseQuartersSidearm = false;
		FightState.bTooClose = false;
		FightState.bInHandToHandCqc = false;
		FightState.ActiveCombatMontageSlot = NAME_None;
		PlanClock = 0.0;
	}

	LostFor += Dt;
	ReloadFor = FMath::Max(ReloadFor - Dt, 0.0);
	// (Behind something they cannot see, and are not to be sent looking until they have been out and seen nobody.)
	const bool bOwnCover = OwnCoverFight() && bIsMetaHumanBody && !IsCombatShowcaseMode();
	// (Whoever is on the way to a place gets there, and looks round from it, before they go looking: sixteen runs in one round were broken off in the open by this clock, some with the first step.)
	static const bool bPriorGoesThere = FParse::Param(FCommandLine::Get(), TEXT("PriorGoesThere"));
	const bool bUnderWay = !bPriorGoesThere && bOwnCover && FightState.Cover.bSpot && LostFor < 26. && (FightState.Cover.Phase == FSpaceCoverMind::EPhase::Dash || (FightState.Cover.Phase == FSpaceCoverMind::EPhase::Hold && FightState.Cover.PhaseFor < 1.5));
	if (!bUnderWay && LostFor > (bOwnCover && (FightState.Cover.On() || FightState.Cover.bSpot) && FightState.Cover.BlindLooks < 3 ? 16.0 : 6.0))
	{
		if (bOwnCover) { LeaveCover(); }
		// Out of sight too long: release cover claim cleanly and go look where they were last seen.
		ReleaseActiveSmartClaim();
		ResetNpcCombatCoverAndCqc(this);
		Mood = EMood::Search;
		MoodFor = 0.0;
		bThere = false;
		bInCover = false;
		bCoverLow = false;
		bPeeking = false;
		GoTo(Abreast(LastSeenCm));
		return;
	}
	// Hurt: something for it from what they carry, taken behind cover if there is any; or, with nothing, out of it.
	if (HealFor > 0.0)
	{
		HealFor -= Dt;
	}
	else if (Health < MaxHealth * 0.45)
	{
		FSpacePerson* Who = Game ? Game->Politics().Person(PersonId) : nullptr;
		const TCHAR* Remedy = Who && Who->Pack.Count(TEXT("medkit")) > 0 ? TEXT("medkit") : Who && Who->Pack.Count(TEXT("stim")) > 0 ? TEXT("stim") : nullptr;
		if (Remedy && (bInCover || !bSeesFoe || Health < MaxHealth * 0.25) && Who->Pack.Remove(Remedy, 1) > 0)
		{
			HealFor = 2.4;
			Health = FMath::Min(Health + SpaceItems::Type(SpaceItems::Find(Remedy)).Power * 0.8, MaxHealth);
			bPeeking = false;
			PeekClock = 2.4;
			Say(TEXT("I'm hit! Patching up!"), 3000.0);
		}
		else if (!Remedy && Health < MaxHealth * 0.25 && !bCrew && !bBoarder && MoodFor > 4.0 && Skill < 4 && Chance() < Dt * 0.25)
		{
			// Their nerve goes.
			ReleaseActiveSmartClaim();
			ResetNpcCombatCoverAndCqc(this);
			bInCover = false;
			bCoverLow = false;
			bPeeking = false;
			Say(TEXT("Enough! I'm done!"), 3000.0);
			Mood = EMood::Flee;
			MoodFor = 0.0;
			ThreatCm = Target->GetActorLocation();
			bThere = false;
			Way.Reset();
			return;
		}
	}

	if (bOwnCover)
	{
		TickCover(Dt, Target);
		return;
	}

	// Phase B VS3 Live Flanked-Cover Compromise Detection (continuous check w/ >= 1.8 s hysteresis).
	if (bInCover && !FightState.bDivisionCoverActive && ReloadFor <= 0.0)
	{
		const FVector LiveThemCm = Target->GetActorLocation() - Up * 91.0;
		const bool bHasRegCover = bHasSmartClaim && ActiveSmartClaim.IsValid()
			&& ((ActiveSmartClaim.SlotKindMask & ESpaceSmartSlotKind::CoverAny) != 0u);
		const FVector LiveCoverStandCm = bHasRegCover ? ActiveSmartClaim.EntryStandWorldCm : SpotCm;
		const FVector LiveCoverDir = bHasRegCover ? ActiveSmartClaim.FacingWorld : FightState.CoverNormalWorld;
		double LiveProtectionDot = 1.0;
		if (SpaceSquadTacticsDetail::ShouldReleaseAndReclaimCover(
			LiveCoverStandCm,
			LiveCoverDir,
			LiveThemCm,
			Up,
			FightState.TimeSinceLastCoverClaimSec,
			LiveProtectionDot))
		{
			ReleaseActiveSmartClaim();
			bInCover = false;
			bCoverLow = false;
			bPeeking = false;
			FightState.bBoundingToCover = false;
			PlanClock = 0.0;
			if (Chance() < 0.45)
			{
				Say(TEXT("Flanked! Repositioning!"), 3500.0);
			}
		}
	}

	PlanClock -= Dt;
	if (PlanClock <= 0.0 && !FightState.bDivisionCoverActive)
	{
		PlanFight();
	}

	// Automatically trigger reload behind cover as soon as the magazine empties so DivisionCover ducks cleanly.
	if (Mag <= 0 && ReloadFor <= 0.0 && HealFor <= 0.0)
	{
		FSpacePerson* ReloadPerson = Game ? Game->Politics().Person(PersonId) : nullptr;
		if (!ReloadPerson || ReloadPerson->Pack.Remove(TEXT("charge_pack"), 1) > 0)
		{
			ReloadFor = 2.1;
			Mag = GunMag;
			bPeeking = false;
			PeekClock = FMath::Max(PeekClock, ReloadFor);
			FightState.CadencePhase = SpaceSquadTacticsDetail::ECombatCadencePhase::ReloadingInCover;
			FightState.ActiveCombatMontageSlot = FName(TEXT("UpperBody.WeaponReload"));
			if (Chance() < 0.5)
			{
				Say(TEXT("Reloading!"), 3000.0);
			}
		}
	}

	// --- Division-Style Tactical Cover State Machine (USpaceCoverSubsystem + FSpaceDivisionCoverController) ---
	bool bDivisionStepActive = false;
	FSpaceCoverAnimSnapshot ActiveDivSnap;
	if (!IsCombatShowcaseMode() && FSpaceDailyLife::SeenCm(*this) < 40000.0)
	{
		if (USpaceCoverSubsystem* CoverSub = GetWorld() ? GetWorld()->GetSubsystem<USpaceCoverSubsystem>() : nullptr)
		{
			if (FightState.DivisionOccupantId == INDEX_NONE)
			{
				FightState.DivisionOccupantId = (SmartClaimantId > 0)
					? SmartClaimantId
					: AllocateCombatSmartClaimantId();
			}
			FightState.DivisionCoverSubsystem = CoverSub;
			FSpaceCoverQuery& CoverQueryRef = CoverSub->GetCoverQuery();
			const FVector SafeFightUp = Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);

			// Mirror any active Smart-Object tactical cover prop (barricade, booth, console, bulkhead) into the subsystem.
			if (bHasSmartClaim && ActiveSmartClaim.IsValid()
				&& ((ActiveSmartClaim.SlotKindMask & ESpaceSmartSlotKind::CoverAny) != 0u))
			{
				MirrorSmartCoverClaimIntoSubsystem(CoverQueryRef, ActiveSmartClaim, SafeFightUp);
			}

			// Dynamically probe nearby walls, bulkheads & props whenever no cover is held (rate-limited).
			const double NowWorldSec = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
			if ((CoverQueryRef.SlotCount() == 0 || FightState.DivisionCover.GetState() == ESpaceCoverState::Exposed)
				&& NowWorldSec >= FightState.NextWorldCoverProbeSec)
			{
				CoverSub->ProbeWorldCoverAround(FloorAt, 1400.0f, 16, SafeFightUp, this);
				FightState.NextWorldCoverProbeSec = NowWorldSec + 3.0;
			}

			if (CoverQueryRef.SlotCount() > 0)
			{
				const FVector DivThreatFloorCm = Target->GetActorLocation() - SafeFightUp * 91.0;
				const FVector DivRawThreatFwd = Target->GetActorForwardVector();
				const FVector DivThreatFwd = FSpaceCoverQuery::ProjectOntoTangentPlane(DivRawThreatFwd, SafeFightUp)
					.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);

				FSpaceDivisionCoverInput DivInput;
				DivInput.ActorLocationCm = FloorAt;
				DivInput.ThreatLocationCm = DivThreatFloorCm;
				DivInput.ThreatForwardDir = DivThreatFwd;
				DivInput.UpVector = SafeFightUp;
				DivInput.OccupantId = FightState.DivisionOccupantId;
				DivInput.WeaponStance = ((GunReach < 9000.0) || FightState.bCloseQuartersSidearm)
					? ESpaceStance::Pistol
					: ESpaceStance::Rifle;
				DivInput.bHasThreat = true;
				DivInput.bWantsToFire = (ReloadFor <= 0.0) && (HealFor <= 0.0) && (FightState.HeavyIncomingFireSec <= 0.0) && (Mag > 0);
				DivInput.bWantsReload = (ReloadFor > 0.0) || (Mag <= 0);
				DivInput.bIsReloading = (ReloadFor > 0.0);
				DivInput.bWantsVault = false;
				DivInput.bUnderSuppression = (FightState.HeavyIncomingFireSec > 0.0) || (FightState.RecentDamageAccum >= 6.0);
				DivInput.SuppressionLevel01 = FMath::Clamp(
					static_cast<float>(FightState.RecentDamageAccum / 24.0) + (FightState.HeavyIncomingFireSec > 0.0 ? 0.55f : 0.0f),
					0.0f,
					1.0f);
				DivInput.bAutoSeekCover = true;
				DivInput.bAllowCoverToCoverDash = true;
				DivInput.bPreferHighCover = (Health < MaxHealth * 0.45);
				DivInput.bPreferFlanking = (FightState.AssignedRole == SpaceSquadTacticsDetail::ESquadCombatRole::Flanker);
				DivInput.MaxSearchRadiusCm = 1800.0f;
				DivInput.MaxDashDistanceCm = 1400.0f;
				DivInput.BurstDurationSec = (FightState.AssignedRole == SpaceSquadTacticsDetail::ESquadCombatRole::Suppressor) ? 2.4f : 1.6f;
				DivInput.CoverCooldownSec = (FightState.AssignedRole == SpaceSquadTacticsDetail::ESquadCombatRole::Suppressor) ? 0.65f : 1.0f;
				DivInput.ReloadDurationSec = 2.1f;

				for (AActor* AllyActor : Everyone(GetWorld()))
				{
					const ASpaceNpc* AllyFighter = Cast<ASpaceNpc>(AllyActor);
					if (AllyFighter && AllyFighter != this && AllyFighter->Side() == Side() && !AllyFighter->IsDead())
					{
						DivInput.SquadmatePositionsCm.Add(AllyFighter->FloorAt);
					}
				}
				DivInput.DashPathClearPredicate = [CoverSub, SafeFightUp, this](const FVector& FromCm, const FVector& ToCm) -> bool
				{
					return CoverSub->IsDashPathClearInWorld(FromCm, ToCm, SafeFightUp, this);
				};

				const ESpaceCoverState PrevDivState = FightState.DivisionCover.GetState();
				ActiveDivSnap = FightState.DivisionCover.Tick(static_cast<float>(Dt), DivInput, CoverQueryRef);
				FightState.LastDivisionSnapshot = ActiveDivSnap;

				if (ActiveDivSnap.CoverState != ESpaceCoverState::Exposed)
				{
					bDivisionStepActive = true;
					FightState.bDivisionCoverActive = true;

					FVector DivDesiredFloor = ActiveDivSnap.DesiredActorLocationCm;
					FVector GroundedDivFloor;
					if (FloorUnder(DivDesiredFloor, GroundedDivFloor)
						&& FMath::Abs(FVector::DotProduct(GroundedDivFloor - FloorAt, SafeFightUp)) <= 250.0)
					{
						DivDesiredFloor = GroundedDivFloor;
					}

					SpotCm = DivDesiredFloor;
					PeekCm = ActiveDivSnap.PeekTargetWorldCm;
					bInCover = (ActiveDivSnap.CoverState != ESpaceCoverState::VaultingOverLowCover);
					bCoverLow = (ActiveDivSnap.CoverHeight == ESpaceCoverHeight::Low);
					FightState.CoverNormalWorld = ActiveDivSnap.WallNormalWorld;
					FightState.CoverPeekWorldCm = ActiveDivSnap.PeekTargetWorldCm;
					FightState.PreferredCoverPeekMode = ActiveDivSnap.LegacyBridgePeekMode;

					const bool bSnapPeeking = (ActiveDivSnap.CoverState == ESpaceCoverState::CoverPeekOverTop
						|| ActiveDivSnap.CoverState == ESpaceCoverState::CoverPeekLeftCorner
						|| ActiveDivSnap.CoverState == ESpaceCoverState::CoverPeekRightCorner
						|| ActiveDivSnap.CoverState == ESpaceCoverState::CoverBlindFire);
					bPeeking = bSnapPeeking && (ActiveDivSnap.bCanFireWeapon || ActiveDivSnap.PeekAlpha >= 0.45f || ActiveDivSnap.BlindFireAlpha >= 0.45f);

					if (PrevDivState != ESpaceCoverState::CoverToCoverDash
						&& ActiveDivSnap.CoverState == ESpaceCoverState::CoverToCoverDash
						&& Chance() < 0.45)
					{
						Say(TEXT("Flanked! Repositioning!"), 3500.0);
					}
				}
				else if (FightState.bDivisionCoverActive)
				{
					FightState.bDivisionCoverActive = false;
					bInCover = false;
					bCoverLow = false;
					bPeeking = false;
					PlanClock = 0.0;
				}
			}
		}
	}

	// Force duck behind cover immediately when reloading, healing, or pinned by heavy incoming fire.
	const bool bForceCoverDip = (ReloadFor > 0.0) || (HealFor > 0.0) || (FightState.HeavyIncomingFireSec > 0.0);
	if (bForceCoverDip)
	{
		bPeeking = false;
	}

	// Elbow room. Whoever came to it later gives way, unless a claimed place holds them there.
	if (!bDivisionStepActive && !bHasSmartClaim)
	{
		for (AActor* Each : Everyone(GetWorld()))
		{
			const ASpaceNpc* Friend = Cast<ASpaceNpc>(Each);
			if (!Friend || Friend == this || Friend->IsDead() || Friend->bAway || !Friend->IsFighting() || Friend->Side() != Side()) { continue; }
			const FVector Between = FloorAt - Friend->FloorAt;
			const FVector Flat = Between - Up * FVector::DotProduct(Between, Up);
			if (Flat.Size() > 130. || (!Friend->bHasSmartClaim && Friend->GetUniqueID() > GetUniqueID())) { continue; }
			FVector Aside = FVector::CrossProduct(Up, (ThreatCm - FloorAt).GetSafeNormal()).GetSafeNormal(UE_SMALL_NUMBER, Facing);
			if (FVector::DotProduct(Aside, Flat) < 0.) { Aside = -Aside; }
			FVector Room;
			// Still going to where they were unless that is taken too.
			if (FVector::Dist(SpotCm, Friend->FloorAt) < 190. && FloorUnder(Friend->FloorAt + Aside * 210., Room)
				&& FMath::Abs(FVector::DotProduct(Room - FloorAt, Up)) < 60.)
			{
				SpotCm = PeekCm = Room;
				bInCover = bPeeking = false;
			}
			break;
		}
	}

	// To the place the fight is being made from; out of its cover to shoot, and back.
	const FVector Goal = bDivisionStepActive
		? SpotCm
		: ((bInCover && bPeeking && !bCoverLow && !bForceCoverDip) ? PeekCm : SpotCm);
	const FVector ToGoal = Goal - FloorAt;
	const double Left = (ToGoal - Up * FVector::DotProduct(ToGoal, Up)).Size();
	double Speed = 0.0;
	MoveDir = FVector::ZeroVector;
	if (Left > 35.0 && HealFor <= 0.0)
	{
		const bool bFlankerBound = (FightState.AssignedRole == SpaceSquadTacticsDetail::ESquadCombatRole::Flanker) && !bPeeking;
		if (bDivisionStepActive && ActiveDivSnap.DashSpeedCmPerSec > 10.0f)
		{
			Speed = static_cast<double>(ActiveDivSnap.DashSpeedCmPerSec);
		}
		else
		{
			Speed = (Left > 260.0)
				? RunCm
				: (bFlankerBound ? SpaceSquadTacticsDetail::BoundingSprintSpeedCm : TrotCm);
		}
		static const bool bPriorBack = FParse::Param(FCommandLine::Get(), TEXT("PriorBackRun"));
		if (!bPriorBack) { Speed = FMath::Min(Speed, SpaceFootMost(Facing, ToGoal - Up * FVector::DotProduct(ToGoal, Up), Speed)); }
		if (Advance(ToGoal, FMath::Min(Speed, Left / FMath::Max(Dt, 0.001)), Dt))
		{
			StuckFor = 0.0;
		}
		else
		{
			StuckFor += Dt;
			Speed = 0.0;
			if (StuckFor > 0.7)
			{
				if (bDivisionStepActive)
				{
					ReleaseDivisionCoverState(FightState, GetWorld());
					bDivisionStepActive = false;
				}
				PlanClock = 0.0;
				StuckFor = 0.0;
			}
		}
	}
	const bool bAtSpot = Left <= 60.0;
	if (bHasSmartClaim && ((ActiveSmartClaim.SlotKindMask & ESpaceSmartSlotKind::CoverAny) != 0u))
	{
		bArrivedAtSmartSlot = bAtSpot;
	}
	if (!bDivisionStepActive && bInCover && bAtSpot)
	{
		PeekClock -= Dt;
		if (PeekClock <= 0.0)
		{
			bPeeking = !bPeeking && !bForceCoverDip;
			if (FightState.AssignedRole == SpaceSquadTacticsDetail::ESquadCombatRole::Suppressor)
			{
				PeekClock = bPeeking ? (2.0 + Chance() * 1.4) : (0.55 + Chance() * 0.65);
			}
			else if (FightState.AssignedRole == SpaceSquadTacticsDetail::ESquadCombatRole::Flanker)
			{
				PeekClock = bPeeking ? (1.4 + Chance() * 1.2) : (0.70 + Chance() * 0.90);
			}
			else
			{
				PeekClock = bPeeking ? (1.5 + Chance() * 1.6) : (0.8 + Chance() * 1.4 + (Health < MaxHealth * 0.5 ? 0.7 : 0.0));
			}
		}
	}

	SpaceSquadTacticsDetail::FCombatCadenceInput CadenceIn;
	CadenceIn.Role = FightState.AssignedRole;
	CadenceIn.DistToThreatCm = TargetDistCm;
	CadenceIn.bHasCover = bInCover;
	CadenceIn.bCoverLow = bCoverLow;
	// (Stepping out from behind something tall to shoot is still being at it. Taken for a run to new cover,
	// it was called off the moment it began, and nobody behind a wall ever looked round it.)
	const FVector FromCover = FloorAt - SpotCm;
	CadenceIn.bAtCoverSpot = bAtSpot || (bPeeking && !bCoverLow && !bDivisionStepActive
		&& (FromCover - Up * FVector::DotProduct(FromCover, Up)).Size() < 175.0);
	CadenceIn.bPeekWindowOpen = bPeeking;
	CadenceIn.bReloading = (ReloadFor > 0.0);
	CadenceIn.bHealing = (HealFor > 0.0);
	CadenceIn.bUnderHeavyIncomingFire = (FightState.HeavyIncomingFireSec > 0.0);
	CadenceIn.bWasInCqc = FightState.bInHandToHandCqc;
	CadenceIn.MoveSpeedCmPerSec = Speed;

	const SpaceSquadTacticsDetail::FCombatCadenceResult CadenceOut =
		SpaceSquadTacticsDetail::EvaluateCombatCadence(CadenceIn);
	FightState.CadencePhase = CadenceOut.Phase;
	if (bDivisionStepActive)
	{
		const bool bDivMoving = (ActiveDivSnap.CoverState == ESpaceCoverState::ApproachingCover
			|| ActiveDivSnap.CoverState == ESpaceCoverState::CoverToCoverDash);
		FightState.bBoundingToCover = bDivMoving;
		FightState.bUseJogSprintDb = (ActiveDivSnap.CoverState == ESpaceCoverState::CoverToCoverDash)
			|| (bDivMoving && Left > 260.0);
		Crouch = FMath::FInterpConstantTo(Crouch, static_cast<double>(ActiveDivSnap.CrouchAlpha), Dt, 6.0);
	}
	else
	{
		FightState.bBoundingToCover = (CadenceOut.Phase == SpaceSquadTacticsDetail::ECombatCadencePhase::BoundingToCover);
		FightState.bUseJogSprintDb = CadenceOut.bUseJogSprintDb;
		if (!CadenceOut.bShouldPeek && bInCover)
		{
			bPeeking = false;
		}
		// Down behind low cover while not peeking, or dipped in cover during reload / healing / heavy incoming fire.
		const bool bDuck = (bInCover && bCoverLow && bAtSpot && CadenceOut.bShouldDuckInCover)
			|| ((ReloadFor > 0.0 || HealFor > 0.0 || FightState.HeavyIncomingFireSec > 0.0) && Speed <= 0.0);
		Crouch = FMath::FInterpConstantTo(Crouch, bDuck ? 1.0 : 0.0, Dt, 3.5);
	}
	FireAt(Target, Dt);
	FVector Look = bSeesFoe || LostFor < 2.0 ? Target->GetActorLocation() + Up * ChestCm - (GetActorLocation() + Up * EyeCm) : LastSeenCm + Up * 120.0 - GetActorLocation();
	// Nobody runs backwards: any way off, they turn and go, and face about again when they are nearly there.
	if (Left > 230. && Speed > 0. && FVector::DotProduct(MoveDir, Look.GetSafeNormal()) < .35 && !FParse::Param(FCommandLine::Get(), TEXT("PriorBackRun"))) { Look = MoveDir; }
	Present(Dt, Speed, MoveDir, Look, !FightState.bBoundingToCover || !FightState.bUseJogSprintDb);
}

/** Three sent to look at one thing walked to the very same spot and stood in one another there. In a line instead, two metres apart, by who they are. */
FVector ASpaceNpc::Abreast(const FVector& ToCm) const
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorAbreast"));
	const FVector Gap = FVector::VectorPlaneProject(ToCm-FloorAt, Up);
	if (bPrior || Gap.Size() < 300. || !GetWorld()) { return ToCm; }
	int32 Before = 0;
	for (AActor* Each : Everyone(GetWorld()))
	{
		const ASpaceNpc* Friend = Cast<ASpaceNpc>(Each);
		Before += Friend && Friend != this && Friend->Side() == Side() && !Friend->IsOutOfIt() && Friend->bFighter && Friend->PersonId < PersonId && FVector::Dist(Friend->FloorAt, FloorAt) < 3000.;
	}
	const int32 Place = Before%5;
	if (Place == 0) { return ToCm; }
	const FVector Side1 = (Up^Gap.GetSafeNormal())*(((Place+1)/2)*(Place & 1 ? 200. : -200.));
	// (Only where there is room to stand and nothing between: else to the thing itself, and they stop short of one another.)
	FCollisionQueryParams Query(FName(TEXT("Abreast")), false, this);
	Query.AddIgnoredActors(Everyone(GetWorld()));
	FHitResult Hit;
	return GetWorld()->SweepSingleByChannel(Hit, ToCm+Up*95., ToCm+Side1+Up*95., FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(30.f), Query) ? ToCm : ToCm+Side1;
}

bool ASpaceNpc::IsCrowding() const
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorAbreast"));
	static const bool bPriorRoom = FParse::Param(FCommandLine::Get(), TEXT("PriorGiveRoom"));
	if (bPrior || bThere || Way.IsEmpty() || !GetWorld()) { return false; }
	const FVector Ahead = FVector::VectorPlaneProject(Way[0]-FloorAt, Up).GetSafeNormal();
	for (AActor* Each : Everyone(GetWorld()))
	{
		const ASpaceNpc* Friend = Cast<ASpaceNpc>(Each);
		// (Anybody who is not in the fight, whosever side they are on: two strangers in flight knelt down inside each other.)
		if (!Friend || Friend == this || (Friend->Side() != Side() && (bPriorRoom || Friend->IsFighting() || IsFighting())) || Friend->IsOutOfIt()) { continue; }
		const FVector Gap = FVector::VectorPlaneProject(Friend->FloorAt-FloorAt, Up);
		// (Of two walking up to each other one goes on.)
		if (Gap.Size() < 135. && (Gap.GetSafeNormal() | Ahead) > .35 && (Friend->Way.IsEmpty() || Friend->bThere || Friend->PersonId < PersonId)) { return true; }
	}
	return false;
}

/** Which way to go to be clear of whoever is within arm's reach, or nowhere. */
FVector ASpaceNpc::GiveRoom(const double Within) const
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorGiveRoom"));
	FVector Out = FVector::ZeroVector;
	if (bPrior || !GetWorld()) { return Out; }
	for (AActor* Each : Everyone(GetWorld()))
	{
		const ASpaceNpc* Other = Cast<ASpaceNpc>(Each);
		if (!Other || Other == this) { continue; }
		const FVector Gap = FloorAt-Other->FloorAt, Flat = FVector::VectorPlaneProject(Gap, Up);
		if (Flat.Size() >= Within || FMath::Abs(Gap | Up) > 120.) { continue; }
		// (Right on top of each other, each has a way of their own to go.)
		Out += (Flat.Size() > 4. ? Flat.GetSafeNormal() : FQuat(Up, PersonId*2.39996).RotateVector(Facing))*(1.-Flat.Size()/Within);
	}
	return Out.Size() < .06 ? FVector::ZeroVector : Out.GetSafeNormal();
}

void ASpaceNpc::TickSearch(const double Dt)
{
	if (TickAfter(Dt) || SearchInBounds(Dt)) { return; }
	Crouch = FMath::FInterpConstantTo(Crouch, 0.0, Dt, 3.0);
	const bool bWalking = !IsCrowding() && FollowRoute(TrotCm, Dt);
	if (!bWalking && !bThere)
	{
		bThere = true;
		MoodFor = FMath::Max(MoodFor, 0.0);
		ErrandFor = 5.0 + Chance() * 4.0;
		SearchFacing = Facing;
		SearchedFor = 0.0;
	}
	FVector Look = MoveDir;
	if (!bWalking)
	{
		ErrandFor -= Dt;
		SearchedFor += Dt;
		if (SearchFacing.IsNearlyZero()) { SearchFacing = Facing; }
		// A look one way, a wait, the other way, then behind them, and round again. Turning at one even speed they
		// looked like something on a turntable. Each stops a little short or goes a little past, so no two match.
		struct FGlance { double At, Turn, Degrees; };
		static constexpr FGlance Glances[] = {{.35, .5, 52.}, {1.75, .75, -48.}, {3.4, .95, -158.}, {5.3, .6, -205.}, {6.8, .9, -360.}};
		double Degrees = 0.0;
		for (const FGlance& Each : Glances)
		{
			const double Done = FMath::SmoothStep(0.0, 1.0, (SearchedFor - Each.At) / Each.Turn);
			const double Own = Each.Degrees <= -360. ? Each.Degrees : Each.Degrees * (.88 + .24 * ((PersonId * 7 + static_cast<uint32>(Each.At * 20.)) % 16) / 15.);
			Degrees = FMath::Lerp(Degrees, Own, Done);
		}
		Look = FQuat(Up, FMath::DegreesToRadians((PersonId & 1u) ? Degrees : -Degrees)).RotateVector(SearchFacing);
	}
	if (MoodFor > 30.0 || (bThere && ErrandFor <= 0.0))
	{
		Mood = EMood::Calm;
		MoodFor = 0.0;
		Errand = EErrand::None;
		Way.Reset();
		if (Chance() < 0.6)
		{
			static const TCHAR* Shrugs[] = {TEXT("Lost them."), TEXT("Nothing. Stay sharp."), TEXT("All quiet again.")};
			Say(Shrugs[static_cast<int32>(Chance() * 2.99)], 2500.0);
		}
	}
	const double Back = bWalking ? 0. : PaceBack(Dt);
	Present(Dt, bWalking ? TrotCm : Back, MoveDir, Look, true);
}

void ASpaceNpc::TickFlee(const double Dt)
{
	// Up from the seat first. (Only the calm routine ever let go of it: they ran, and crouched for a minute, with their hips held at the height of the bench.)
	static const bool bPriorFleeSeat = FParse::Param(FCommandLine::Get(), TEXT("PriorFleeSeat"));
	if (!bPriorFleeSeat) { bBentToWork = false; } // (nor is anybody at a job any more: they cowered with the spanner in the hand)
	if (!bPriorFleeSeat && Sitting > 0. && !Berth)
	{
		Sitting = FMath::FInterpConstantTo(Sitting, 0., Dt, 2.6);
		MoveDir = FVector::ZeroVector; Way.Reset(); bThere = false;
		Present(Dt, 0., FVector::ZeroVector, Sitting > .3 ? Facing : ThreatCm-FloorAt, false);
		return;
	}
	if (TickPanic(Dt)) { return; }
	// Non-combatants registered in FSpaceNpcLivingDirector execute Startled -> DuckAndCower -> FleeToSafeZone.
	if (!bFighter && !bCrew && !bLeavesWhenBroken && SmartClaimantId > 0)
	{
		const double AlertSolarHour = Site ? Site->GetSiteTimeOfDayHours() : 12.0;
		FSpaceCivilianAlertRecord LivingAlert;
		if (SpaceNpcSystemsBridge::QueryAndTickLivingAlert(GetWorld(), AlertSolarHour, SmartClaimantId, LivingAlert)
			&& LivingAlert.State != ESpaceCivilianAlertState::Calm)
		{
			if (LivingAlert.State == ESpaceCivilianAlertState::Startled)
			{
				Crouch = FMath::FInterpConstantTo(Crouch, 0.0, Dt, 4.0);
				MoveDir = FVector::ZeroVector;
				Present(Dt, 0.0, FVector::ZeroVector, LivingAlert.LastThreatWorldCm - FloorAt, false);
				return;
			}
			if (LivingAlert.State == ESpaceCivilianAlertState::DuckAndCower)
			{
				const FVector ToCoverCm = LivingAlert.AssignedCoverWorldCm - FloorAt;
				const double CoverDistCm = (ToCoverCm - Up * FVector::DotProduct(ToCoverCm, Up)).Size();
				double DuckMoveSpeed = 0.0;
				MoveDir = FVector::ZeroVector;
				// (Aside from whoever is there already, and only then down.)
				const FVector Room = Crouch < .8 ? GiveRoom(92.) : FVector::ZeroVector;
				const bool bAside = !Room.IsZero() && (CoverDistCm <= 85. || (Room | ToCoverCm) < 0.);
				if (bAside)
				{
					DuckMoveSpeed = 110.;
					if (!Advance(Room, DuckMoveSpeed, Dt)) { DuckMoveSpeed = 0.; }
				}
				else if (CoverDistCm > 85.0)
				{
					DuckMoveSpeed = static_cast<double>(FMath::Max(LivingAlert.AlertTargetSpeedCmPerSec, 150.0f));
					if (!Advance(ToCoverCm, FMath::Min(DuckMoveSpeed, CoverDistCm / FMath::Max(Dt, 0.001)), Dt))
					{
						DuckMoveSpeed = 0.0;
					}
				}
				Crouch = FMath::FInterpConstantTo(Crouch, (CoverDistCm <= 120.0) ? 1.0 : 0.45, Dt, bAside ? .35 : 3.8);
				Present(Dt, DuckMoveSpeed, MoveDir, (DuckMoveSpeed > 1.0) ? MoveDir : (LivingAlert.LastThreatWorldCm - FloorAt), false);
				return;
			}
		}
	}
	if (MoodFor < Dt * 1.5 || (Way.IsEmpty() && !bThere))
	{
		// Somewhere far from it: across the place by its own ways, or straight off over open ground.
		const FVector Away = (FloorAt - ThreatCm - Up * FVector::DotProduct(FloorAt - ThreatCm, Up)).GetSafeNormal(UE_SMALL_NUMBER, -Facing);
		if (Site)
		{
			// (Each to a spot of their own about it: a refuge is a corner of the walks, and a crowd would stand in one another.)
			const FVector Refuge = Site->Refuge(ThreatCm, PersonId * 31 + static_cast<uint32>(MoodFor * 10.0) + Dice);
			const FVector Across = FVector::CrossProduct(Up, FMath::Abs(Up.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector).GetSafeNormal();
			const double Angle = (PersonId % 360) * 2.39996; // (the golden angle: no two near one another)
			const FVector Spot = FQuat(Up, Angle).RotateVector(Across) * (80.0 + 45.0 * ((PersonId / 7) % 3));
			GoTo(Refuge + Spot);
		}
		else
		{
			Way.Reset();
			Way.Add(FloorAt + Away * 7000.0);
		}
		bThere = false;
	}
	bSoftSteps = Site != nullptr;
	// (The last few metres: whoever is there already has the place, and the next one stops beside them. Four crouched in one another in one corner.)
	const bool bFull = Way.Num() == 1 && FVector::Dist(Way[0], FloorAt) < 700. && IsCrowding();
	// (Frightened again in the corner they had run to, they dashed the last metre of it at full pace: a hop. No nearer than a pace, it is where they are; a few
	// metres are gone at what those few metres allow.)
	static const bool bPriorNear = FParse::Param(FCommandLine::Get(), TEXT("PriorFleeNear"));
	double Pace = RunCm;
	if (!bPriorNear && !bThere && Way.Num())
	{
		double Left = 0.;
		FVector From = FloorAt;
		for (const FVector& At : Way) { Left += FVector::Dist(At, From); From = At; }
		if (Left < 110. && Coast.Told.Size() < 60.) { Way.Reset(); bThere = true; }
		else if (Left < 420.) { Pace = FMath::Clamp(Left*.8, 105., RunCm); }
	}
	const bool bRunning = !bThere && !bFull && FollowRoute(Pace, Dt);
	if (!bRunning)
	{
		bThere = true;
	}
	if (bLeavesWhenBroken && MoodFor > 9.0 && (NearCm > 4500.0 || MoodFor > 22.0))
	{
		// One of a raiding party, and beaten: off the way they came, and not seen again.
		Destroy();
		return;
	}
	// Down and small once there, until it has been quiet a while.
	// (But first aside from whoever is there already: some knelt inside each other for as long as the fight went on.)
	const FVector Room = !bRunning && Crouch < .8 ? GiveRoom(92.) : FVector::ZeroVector;
	const bool bAside = !Room.IsZero() && Advance(Room, 110., Dt);
	Crouch = FMath::FInterpConstantTo(Crouch, bThere ? 1.0 : 0.0, Dt, bAside ? .35 : 2.5);
	const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	const bool bStillOn = Game && Home >= 0 && Game->IsAlarmed(Home);
	// (Nobody without a part in it strolls back through a fight that still goes on: down there they stay, and listen again every few seconds.)
	static const bool bPriorHidden = FParse::Param(FCommandLine::Get(), TEXT("PriorStaysHidden"));
	// (Nor somebody who has just run from it, rifle or no rifle: two of them came strolling back between those who still shot.)
	static const bool bPriorGone = FParse::Param(FCommandLine::Get(), TEXT("PriorStaysGone"));
	if (!bPriorHidden && MoodFor > 28. && bThere && !bStillOn && (!bPriorGone || !bFighter) && !bCrew && FightActsOn())
	{
		for (AActor* Each : Everyone(GetWorld()))
		{
			const ASpaceNpc* Npc = Cast<ASpaceNpc>(Each);
			if (!Npc || Npc == this || !Npc->IsFighting() || !Npc->IsArmed() || Npc->IsOutOfIt() || FVector::Dist(Npc->FloorAt, FloorAt) > 8000.) { continue; }
			MoodFor = 28.-4.-3.*Chance();
			break;
		}
	}
	if (MoodFor > 28.0 && bThere && !bStillOn)
	{
		Mood = EMood::Calm;
		MoodFor = 0.0;
		Errand = EErrand::None;
		Way.Reset();
		if (GunBite <= 0.0)
		{
			ReadWeapon(); // (someone may have handed them a charge pack since)
		}
	}
	// (Somebody with a rifle keeps it in their hands down there. Put away for flight, it hung beside the knee, and the arm that reached across for
	// it went through the breastplate for as long as they stayed: nineteen seconds of it.)
	static const bool bPriorFlee = FParse::Param(FCommandLine::Get(), TEXT("PriorFleeGun"));
	Present(Dt, bRunning ? Pace : bAside ? 110. : 0.0, MoveDir, bRunning ? MoveDir : ThreatCm - FloorAt, !bPriorFlee && !bRunning && bFighter && bIsMetaHumanBody && IsArmed());
}

// --- the open ground: raiders about their camp ------------------------------------------------

void ASpaceNpc::TickCamp(const double Dt)
{
	if (bMarching)
	{
		// Sent somewhere: there at a trot, spread out as they were, and then it is theirs to hold.
		Way.Reset();
		Way.Add(MarchCm);
		const FVector Gap = MarchCm - FloorAt;
		if ((Gap - Up * FVector::DotProduct(Gap, Up)).Size() < 1200.0 || !FollowRoute(TrotCm, Dt))
		{
			bMarching = false;
			PostCm = FloorAt;
			HomeFacing = Facing;
			Way.Reset();
		}
		Present(Dt, TrotCm, MoveDir, MoveDir, true);
		return;
	}
	// Nothing to do but wait: a few paces this way and that about where they were put, a word with whoever is near.
	ErrandFor -= Dt;
	if (ErrandFor <= 0.0)
	{
		ErrandFor = 7.0 + Chance() * 14.0;
		Way.Reset();
		if (Chance() < 0.6 && NearCm < 60000.0)
		{
			const double Angle = Chance() * UE_TWO_PI;
			const FVector East = FVector::CrossProduct(Up, HomeFacing).GetSafeNormal();
			FVector Floor;
			if (FloorUnder(PostCm + (HomeFacing * FMath::Cos(Angle) + East * FMath::Sin(Angle)) * (200.0 + Chance() * 700.0), Floor))
			{
				Way.Add(Floor);
			}
		}
		else
		{
			ErrandFace = FQuat(Up, (Chance() - 0.5) * 2.4).RotateVector(Facing);
		}
	}
	const bool bWalking = FollowRoute(WalkCm * 0.85, Dt);
	Present(Dt, bWalking ? WalkCm * 0.85 : 0.0, MoveDir, bWalking ? MoveDir : ErrandFace, false);
}

// --- the player's own people, on foot ---------------------------------------------------------

void ASpaceNpc::SetOrder(const EOrder InOrder)
{
	Told = InOrder;
	PostCm = FloorAt;
	static const TCHAR* Answers[] = {TEXT("Back to my post."), TEXT("With you."), TEXT("Holding here.")};
	Say(Answers[static_cast<int32>(InOrder)], 1500.0);
}

void ASpaceNpc::LeaveShip()
{
	if (!Berth)
	{
		return;
	}
	LetGoPortSeat();
	Mother = Berth;
	SetBerth(nullptr);
	Site = nullptr;
	Sitting = 0.0;
	Route.Reset();
	bHasJob = false;
	FloorAt = Mother->FromShipM(Mother->RampFootM());
	const ASpaceGameMode* Realm = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	const APlanetActor* Under = Realm ? Realm->BodyAt(FloorAt) : nullptr;
	const FVector StationUp = Realm ? Realm->StationUpAt(FloorAt) : FVector::ZeroVector;
	Up = !StationUp.IsZero() ? StationUp : (Under ? Under->UpAt(FloorAt) : Mother->GetActorUpVector());
	NearCm = 0.0;
	FVector Floor;
	if (FloorUnder(FloorAt, Floor))
	{
		FloorAt = Floor;
	}
	Mood = EMood::Calm;
	Foe = nullptr;
	if (USpaceAnimInstance* Pose = Body ? Cast<USpaceAnimInstance>(Body->GetAnimInstance()) : nullptr)
	{
		Pose->SetShipErgonomicPose(FSpaceShipErgonomicPoseTarget());
		Pose->Ride.bOn = false;
	}
	ReadWeapon();
	Mag = GunMag;
	Body->SetCullDistance(60000.f);
	Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
}

void ASpaceNpc::ReturnAboard()
{
	if (!Mother)
	{
		return;
	}
	ReleaseActiveSmartClaim();
	ClearNpcCombatState(this);
	bInCover = false;
	bCoverLow = false;
	bPeeking = false;
	SetBerth(Mother);
	const FSpaceShipClass& Kind = Berth->Class();
	AtM = Berth->RampFootM();
	Route = Kind.Walk(AtM, StationM);
	Mood = EMood::Calm;
	Foe = nullptr;
	Crouch = 0.0;
	Way.Reset();
	SetActorTickInterval(0.f);
	Body->SetCullDistance(0.f);
}

void ASpaceNpc::TickFollow(const double Dt)
{
	const ASpaceCharacter* Player = PlayerOf(GetWorld());
	if (!Mother || !Player)
	{
		Present(Dt, 0.0, FVector::ZeroVector, Facing, false);
		return;
	}
	// The ship is going, or they have been sent back: aboard.
	const FVector Ramp = Mother->FromShipM(Mother->RampFootM());
	if (Mother->HasPilot() || !Mother->IsLanded())
	{
		ReturnAboard();
		return;
	}
	const bool bHome = Told == EOrder::Post || Player->IsAboard();
	FVector Goal = PostCm;
	FVector Look = Facing;
	if (bHome)
	{
		Goal = Ramp;
		if (FVector::Dist(FloorAt, Ramp) < 220.0)
		{
			// At the foot of a shut ramp: down it comes for them, and up they go once it is.
			if (Mother->HasRampDoor() && !Mother->IsRampOpen())
			{
				Mother->SetRamp(true, false);
				Present(Dt, 0.0, FVector::ZeroVector, Mother->GetActorLocation() - FloorAt, false);
				return;
			}
			ReturnAboard();
			return;
		}
	}
	else if (Told == EOrder::Follow)
	{
		// A place of their own behind the player, to one side or the other.
		const FVector PlayerUp = Player->GetActorUpVector();
		FVector Ahead = Player->GetActorForwardVector();
		Ahead = (Ahead - PlayerUp * FVector::DotProduct(Ahead, PlayerUp)).GetSafeNormal();
		const FVector Right = FVector::CrossProduct(PlayerUp, Ahead);
		const double Row = 1.0 + FollowSlot / 2;
		Goal = Player->GetActorLocation() - PlayerUp * 91.0 - Ahead * 190.0 * Row + Right * (FollowSlot % 2 == 0 ? -140.0 : 140.0) * Row;
		Look = Ahead;
	}
	const FVector ToGoal = Goal - FloorAt;
	const double Left = (ToGoal - Up * FVector::DotProduct(ToGoal, Up)).Size();
	double Speed = 0.0;
	MoveDir = FVector::ZeroVector;
	if (Left > (Told == EOrder::Follow && !bHome ? 130.0 : 50.0))
	{
		Speed = Left > 650.0 ? RunCm * 1.05 : Left > 280.0 ? TrotCm : WalkCm;
		// Whether they are gaining on it at all (sliding along a wall is not getting there).
		FollowLag = Left > FollowLeft - Speed * Dt * 0.25 ? FollowLag + Dt : FMath::Max(FollowLag - Dt * 2.0, 0.0);
		FollowLeft = Left;
		RouteClock -= Dt;
		bSoftSteps = false;
		if (Way.Num() > 0 && (FVector::Dist(Way.Last(), Goal) > 420.0 || Left < 260.0))
		{
			// The way round was to where the player was; they are somewhere else now (or in plain reach).
			Way.Reset();
		}
		if (Way.Num() > 0)
		{
			FollowRoute(Speed, Dt);
		}
		else if (Advance(ToGoal, Speed, Dt))
		{
			StuckFor = 0.0;
		}
		else
		{
			StuckFor += Dt;
		}
		if (Way.IsEmpty() && (StuckFor > 0.4 || FollowLag > 1.2) && RouteClock <= 0.0)
		{
			// Something in the way: round by the place's own walks, as anyone who knew it would go.
			const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
			const ASpaceSite* Round = Game ? Game->SiteNear(FloorAt) : nullptr;
			if (Round && Round == Game->SiteNear(Goal))
			{
				Way = Round->Route(FloorAt, Goal);
				if (Way.Num() < 2)
				{
					Way.Reset(); // (the same straight line again)
				}
				else
				{
					StuckFor = 0.0;
					FollowLag = 0.0;
				}
			}
			RouteClock = 1.5;
		}
		// Left behind, or stuck fast: they catch up out of sight.
		if (Left > 7000.0 || StuckFor > 3.0 || FollowLag > 6.0)
		{
			FVector Floor;
			if (FloorUnder(Goal, Floor))
			{
				FloorAt = Floor;
			}
			Way.Reset();
			StuckFor = 0.0;
			FollowLag = 0.0;
		}
	}
	else
	{
		Way.Reset();
		FollowLag = 0.0;
		FollowLeft = Left;
	}
	Present(Dt, Speed, MoveDir, Speed > 0.0 ? MoveDir : Look, false);
}

void ASpaceNpc::DeliverSpeech(FSpaceNpcAnimBridgeState& OutBridge)
{
	IncidentalLineUntil = 0.0; // An interrupted aside must not resume after a new turn.
	OutBridge.bIsSpeaking = ReplyElapsed < ReplyLength;
	OutBridge.bSpeakingToPlayer = bInDialogue;
	OutBridge.ReplyTime = ReplyElapsed;
	OutBridge.Articulation = SpeechShape();
	OutBridge.Form = SpeechDetail();
	OutBridge.Mood = ReplyMood;
	static const bool bLegacyMotion = FParse::Param(FCommandLine::Get(), TEXT("LegacyConversationMotion"));
	const bool bPerform = !bLegacyMotion && (bInDialogue || StreetPeer.IsValid()) && !OnDayTrip() && !Leading();
	OutBridge.SpeechCue = Delivery ? Delivery->Sample(ReplyElapsed, bPerform) : SpaceSpeech::FCue{};
	if (bPerform && Delivery && Delivery->Reply.Direct && bInDialogue)
	{
		Delivery->Reply.Apply(OutBridge.SpeechCue, ReplyElapsed, ReplyLength, Delivery->LineSeed);
	}
	else if (bPerform)
	{
		SpaceSpeech::Listen(OutBridge.SpeechCue, ReplyElapsed - ReplyLength,
			Delivery ? Delivery->LineSeed : SpeakerSeed(), bInDialogue);
	}
	OutBridge.Gesture = ESpaceConversationGesture::IdleListen;
	if (OutBridge.SpeechCue.HandDuration > 0.f)
	{
		const auto FollowUp = ReplyGesture == ESpaceConversationGesture::NodAgree
			? ESpaceConversationGesture::ExplainHands : ESpaceConversationGesture::NodAgree;
		OutBridge.Gesture = OutBridge.SpeechCue.bAnswer ? FollowUp : ReplyGesture;
	}
	OutBridge.FacialWeights = FSpaceConversationDirector::EvaluateFacialWeights(ReplyMood,
		OutBridge.bIsSpeaking, OutBridge.Gesture, ReplyElapsed, bInDialogue, 1.0f);
	OutBridge.FacialWeights.JawTalk = OutBridge.Articulation.X;
}
