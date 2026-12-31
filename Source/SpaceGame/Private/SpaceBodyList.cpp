// Some 20 s after every start the game stood still once, for 8 to 12 s.
//
// Chaos builds its search tree over all bodies beside the game. Whatever the game adds meanwhile also goes on a waiting list, and when a tree is ready
// FPBDRigidsEvolutionBase::FlushExternalAccelerationQueue takes every body that is in it off that list, one at a time, with TArray::RemoveAtSwap. That call gives
// memory back whenever 16 KB are free: with a city's hundreds of thousands of bodies the rest of the list was copied to a new place after every few hundred
// of them, gigabytes in one frame (sampled on the game thread: all of the stop is that one Realloc).
//
// The engine is used as it comes, so the list is laid aside here while it is long, from the start of physics to just after its end. The engine finds
// a short one, takes the new tree, and then the same rule is applied here in one pass: what the tree has already is dropped, what it has not is put in and kept.
// A short list is never touched. Back with -PriorBodyList.

#include "SpaceBodyList.h"

#include "CoreMinimal.h"
#include "Chaos/Framework/PhysicsSolverBase.h"
#include "Chaos/ISpatialAcceleration.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/PendingSpatialData.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"

namespace
{
	constexpr int32 LongList = 4096; // bodies; below that the engine's own way costs next to nothing

	using FList = Chaos::FPendingSpatialDataQueue;
	using FTree = Chaos::ISpatialAcceleration<Chaos::FAccelerationStructureHandle, Chaos::FReal, 3>;

	// The list is a protected member of the solver; this only names it, no object of the kind is ever made.
	struct FListOf : public Chaos::FPhysicsSolverBase
	{
		static TUniquePtr<FList> Chaos::FPhysicsSolverBase::* Where() { return &FListOf::PendingSpatialOperations_External; }
	};

	struct FKeeper
	{
		struct FStep : public FTickFunction
		{
			FKeeper* Of = nullptr;
			bool bAside = false;

			virtual void ExecuteTick(float, ELevelTick, ENamedThreads::Type, const FGraphEventRef&) override
			{
				if (bAside) { Of->LayAside(); } else { Of->PutBack(); }
			}
			virtual FString DiagnosticMessage() override { return bAside ? TEXT("SpaceBodyList aside") : TEXT("SpaceBodyList back"); }
			virtual FName DiagnosticContext(bool) override { return FName(TEXT("SpaceBodyList")); }
		};

		TWeakObjectPtr<UWorld> World;
		FStep Aside, Back;
		FList Held;
		const FTree* TreeThen = nullptr;

		explicit FKeeper(UWorld& In) : World(&In)
		{
			// (In the group that starts physics and after it: the group behind it is not waited for before physics ends.)
			Aside.Of = Back.Of = this;
			Aside.bAside = true;
			Aside.TickGroup = Aside.EndTickGroup = TG_StartPhysics;
			Back.TickGroup = Back.EndTickGroup = TG_PostPhysics;
			Back.bHighPriority = true; // (whoever asks for a line of sight in this group finds the whole tree)
			for (FStep* Step : {&Aside, &Back})
			{
				Step->bCanEverTick = Step->bStartWithTickEnabled = true;
				Step->bRunOnAnyThread = false;
				Step->RegisterTickFunction(In.PersistentLevel);
			}
			Aside.AddPrerequisite(&In, In.StartPhysicsTickFunction);
		}

		Chaos::FPhysicsSolver* Solver() const
		{
			UWorld* Here = World.Get();
			FPhysScene* Scene = Here ? Here->GetPhysicsScene() : nullptr;
			return Scene ? Scene->GetSolver() : nullptr;
		}

		static void Put(FList& List, const Chaos::FPendingSpatialData& One)
		{
			List.ParticleToPendingData.Add(One.UniqueIdx(), List.PendingData.Add(One));
		}

		void LayAside()
		{
			PutBack(); // (nothing, unless a frame ended early)
			Chaos::FPhysicsSolver* Of = Solver();
			if (!Of) { return; }
			Chaos::FPhysicsSceneGuardScopedWrite Lock(Of->GetExternalDataLock_External());
			FList& List = *(Of->*FListOf::Where());
			if (List.PendingData.Num() < LongList) { return; }
			TreeThen = World->GetPhysicsScene()->GetSpacialAcceleration();
			Swap(Held.PendingData, List.PendingData);
			Swap(Held.ParticleToPendingData, List.ParticleToPendingData);
		}

		void PutBack()
		{
			if (Held.PendingData.IsEmpty()) { return; }
			Chaos::FPhysicsSolver* Of = Solver();
			if (!Of) { Held = FList(); return; }
			const double Begun = FPlatformTime::Seconds();
			Chaos::FPhysicsSceneGuardScopedWrite Lock(Of->GetExternalDataLock_External());
			FList& List = *(Of->*FListOf::Where());
			FTree* Tree = World->GetPhysicsScene()->GetSpacialAcceleration();
			if (!Tree || Tree == TreeThen)
			{
				// No new tree: everything goes on waiting. What came in meanwhile is the later word on its body.
				for (const Chaos::FPendingSpatialData& New : List.PendingData)
				{
					if (const int32* At = Held.ParticleToPendingData.Find(New.UniqueIdx())) { Held.PendingData[*At] = New; }
					else { Put(Held, New); }
				}
				Swap(Held.PendingData, List.PendingData);
				Swap(Held.ParticleToPendingData, List.ParticleToPendingData);
				Held = FList();
				return;
			}
			const int32 Before = Held.PendingData.Num(), Stamp = Tree->GetSyncTimestamp();
			int32 Kept = 0;
			for (const Chaos::FPendingSpatialData& One : Held.PendingData)
			{
				if (One.SyncTimestamp < Stamp || List.ParticleToPendingData.Find(One.UniqueIdx())) { continue; }
				if (One.Operation == Chaos::EPendingSpatialDataOperation::Delete) { Tree->RemoveElementFrom(One.AccelerationHandle, One.SpatialIdx); }
				else
				{
					Chaos::FGeometryParticle* Body = One.AccelerationHandle.GetExternalGeometryParticle_ExternalThread();
					const bool bBounds = Body->GetGeometry() && Body->GetGeometry()->HasBoundingBox();
					Chaos::FAABB3 Box;
					if (bBounds) { Box = Body->GetGeometry()->BoundingBox().TransformedAABB(Chaos::FRigidTransform3(Body->X(), Body->R())); }
					Tree->UpdateElementIn(Body, Box, bBounds, One.SpatialIdx);
				}
				Put(List, One);
				++Kept;
			}
			Held = FList();
			UE_LOG(LogTemp, Display, TEXT("[bodies] a new search tree: %d bodies off the waiting list in %.1f ms, %d go on waiting"),
				Before - Kept, 1000. * (FPlatformTime::Seconds() - Begun), Kept);
		}
	};

	TMap<const UWorld*, TUniquePtr<FKeeper>>& Keepers()
	{
		static TMap<const UWorld*, TUniquePtr<FKeeper>> All;
		return All;
	}
}

void SpaceBodyList::Begin()
{
	FWorldDelegates::OnPostWorldInitialization.AddLambda([](UWorld* World, const UWorld::InitializationValues)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorBodyList"));
		if (bPrior || !World || !World->IsGameWorld() || !World->PersistentLevel || !World->GetPhysicsScene()) { return; }
		Keepers().Add(World, MakeUnique<FKeeper>(*World));
	});
	FWorldDelegates::OnWorldCleanup.AddLambda([](UWorld* World, bool, bool) { Keepers().Remove(World); });
}
