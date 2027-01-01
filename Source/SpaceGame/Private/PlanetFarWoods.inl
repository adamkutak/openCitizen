// The woods beyond the single trees: patches of forest 41 m wide from where the trees end (6 km) out to some 15 km (scatterGroves of PlanetStands.h says which
// belongs where, make_groves.py built them out of the very same trees, so that shape and colour go on by themselves). Part of PlanetActor.cpp.
// A forest never looks thinner anywhere: a tree goes only where a patch comes, both at the same distance, and the ground keeps the wood painted on it until
// the patches there are drawn. Only with -FarWoods, until judged better than trees to 6 km and paint behind them. -FarWoodsNoShadow, -FarWoodsReach=<m>: for measuring.
namespace FarWoods
{
	struct FPatchForm { float Roof, TallM, Share[5]; };
	static const FPatchForm Forms[] = {
#include "PlanetGroveTable.inl"
	};
	constexpr int32 FormCount = UE_ARRAY_COUNT(Forms);
	constexpr double PatchM = 982. / 24.;
	constexpr double LapM = 45.; // (one patch is so much deeper than the line at which the trees end)

	struct FDone
	{
		uint64 Key = 0;
		int32 World = 0;
		FVector OriginCm = FVector::ZeroVector;
		TArray<TPair<int32, TArray<FTransform>>> Kinds;
		double PlacedMs = 0.;
		uint32 Held = 0; // which quarters lie on a settlement's land, where no patches are laid: there trees and paint stay as they were
	};
	struct FStand
	{
		uint32 Held = 0;
		bool bWhole = false; // every part of it is up
		TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>> Parts;
	};
	struct FWoods
	{
		int32 Level = 0, Pieces = 1;
		double EdgeM = 1000., ReachM = 0., FromM = 0.;
		TArray<TStrongObjectPtr<UStaticMesh>> Meshes;
		TMap<uint64, FStand> Blocks;
		TSet<uint64> Wanted, Pending;
		TArray<planet::NodeId> Queue; // the first last
		TArray<FDone> Raising;
		TSharedPtr<TQueue<FDone, EQueueMode::Mpsc>, ESPMode::ThreadSafe> Done = MakeShared<TQueue<FDone, EQueueMode::Mpsc>, ESPMode::ThreadSafe>();
		const planet::TerrainModel* Land = nullptr;
		planet::Vec3d Eye, Ahead;
		int32 World = 0; // counts up when the land is laid anew: what was asked for the old one is dropped
		bool bOn = false;
		double Began = 0., Told = 0., PlacedMs = 0., UploadMs = 0., WorstMs = 0., WholeAt = 0.;
		int64 Placed = 0;
	};
	static TMap<TWeakObjectPtr<const UObject>, TUniquePtr<FWoods>>& All()
	{
		static TMap<TWeakObjectPtr<const UObject>, TUniquePtr<FWoods>> Every;
		return Every;
	}
	static FWoods* Of(const UObject* Planet)
	{
		TUniquePtr<FWoods>* One = All().Find(Planet);
		return One && (*One)->bOn ? One->Get() : nullptr;
	}
	static bool Asked()
	{
		static const bool bAsked = CountryGround::WholeView() && FParse::Param(FCommandLine::Get(), TEXT("FarWoods"));
		return bAsked;
	}
	static double GroundReachM(const UObject* Planet, const double Else)
	{
		const FWoods* Woods = Of(Planet);
		return Woods ? Woods->ReachM : Else;
	}
	// The cells of the ground's map in which a wood really stands at that distance: trees as far as they are drawn, patches behind. Any other keeps its paint.
	static void Mark(const UObject* Planet, TBitArray<>& Stands)
	{
		const FWoods* Woods = Of(Planet);
		if (!Woods) { return; }
		TBitArray<> Behind(false, Stands.Num()), Here(false, Stands.Num());
		const double Ground = planet::length(Woods->Eye);
		for (const uint64 Key : Woods->Wanted)
		{
			const FStand* Block = Woods->Blocks.Find(Key);
			for (uint32 I = 0; I < 4; ++I)
			{
				planet::NodeId Part = planet::unpackNodeId(Key);
				++Part.level; Part.x = Part.x * 2 + (I & 1); Part.y = Part.y * 2 + (I >> 1);
				const double Far = planet::length(planet::nodeCenterDirection(Part) * Ground - Woods->Eye), Half = .36 * Woods->EdgeM;
				const int32 At = CountryGround::FStanding::At(Part);
				Here[At] = true;
				const bool bTrees = Far - Half > Woods->FromM || Stands[At], bPatches = Far + Half < Woods->FromM || (Block && Block->bWhole && !(Block->Held >> I & 1));
				Behind[At] = bTrees && bPatches && Far - Half < Woods->ReachM;
			}
		}
		for (int32 I = 0; I < Stands.Num(); ++I) { if (Here[I]) { Stands[I] = Behind[I]; } }
	}
	static void Clear(FWoods& Woods)
	{
		for (auto& Block : Woods.Blocks) { for (const auto& Part : Block.Value.Parts) { if (Part.IsValid()) { Part->DestroyComponent(); } } }
		Woods.Blocks.Reset(); Woods.Wanted.Reset(); Woods.Pending.Reset(); Woods.Queue.Reset(); Woods.Raising.Reset();
		++Woods.World;
		Woods.Eye = planet::Vec3d();
	}
	static FDone Place(const planet::TerrainModel& Land, const uint64 Key, const int32 Pieces, const double Scale)
	{
		const double Began = FPlatformTime::Seconds();
		FDone Out;
		Out.Key = Key;
		const planet::NodeId Node = planet::unpackNodeId(Key);
		const planet::Vec3d Middle = planet::nodeCenterDirection(Node) * Land.radiusM();
		Out.OriginCm = PlanetUnreal::Position(Middle);
		const planet::NodeBounds Box = planet::nodeBounds(Node);
		for (int32 J = 0; J <= 8; ++J)
		{
			for (int32 I = 0; I <= 8; ++I)
			{
				if (Land.lifeAt(planet::faceUvToDirection(Node.face, Box.u0 + Box.size * I / 8, Box.v0 + Box.size * J / 8)) >= 1.) { continue; }
				for (int32 B = (J - 1) / 4; B <= FMath::Min(J / 4, 1); ++B) { for (int32 A = (I - 1) / 4; A <= FMath::Min(I / 4, 1); ++A) { Out.Held |= 1u << (A + 2 * B); } }
			}
		}
		std::vector<planet::GrovePlace> Places;
		planet::scatterGroves(Land, Node, Pieces, Places);
		TArray<int32> SlotOf; SlotOf.Init(INDEX_NONE, FormCount);
		for (const planet::GrovePlace& One : Places)
		{
			// The form most like what ought to stand here; among those that are nearly as like, by lot.
			int32 Best = 0; double Least = TNumericLimits<double>::Max();
			for (int32 F = 0; F < FormCount; ++F)
			{
				double Off = FMath::Square(3. * (Forms[F].Roof - One.roof)) + FMath::Square(.05 * (Forms[F].TallM - One.tallM));
				for (int32 K = 0; K < 5; ++K) { Off += FMath::Square(.8 * (Forms[F].Share[K] - One.share[K])); }
				Off = FMath::Sqrt(Off) + .16 * planet::hashToUnit(planet::mix64((uint64(One.lot) << 8) + uint64(F)));
				if (Off < Least) { Least = Off; Best = F; }
			}
			if (SlotOf[Best] == INDEX_NONE) { SlotOf[Best] = Out.Kinds.Emplace(Best, TArray<FTransform>()); }
			// Turned four ways and mirrored. (The patches hold trees up to their very edge, so side by side they show no seam and no row.)
			const FVector Up = PlanetUnreal::Direction(planet::toDouble(One.up)), Ahead = PlanetUnreal::Direction(planet::toDouble(One.ahead)), Across = FVector::CrossProduct(Up, Ahead);
			const FVector Way = (One.lot & 1 ? Ahead : Across) * (One.lot & 2 ? 1. : -1.);
			const double Wide = Scale * One.wide;
			Out.Kinds[SlotOf[Best]].Value.Emplace(FRotationMatrix::MakeFromZX(Up, Way).ToQuat(), PlanetUnreal::Position(One.position - Middle), FVector(Wide, One.lot & 4 ? -Wide : Wide, Scale));
		}
		Out.PlacedMs = (FPlatformTime::Seconds() - Began) * 1000.;
		return Out;
	}
}

void APlanetActor::StepFarWoods()
{
	if (!FarWoods::Asked() || !Model.IsValid() || !Stream.IsValid() || Layers.IsEmpty() || !bHasCamera) { return; }
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceFarWoods);
	for (auto It = FarWoods::All().CreateIterator(); It; ++It) { if (!It.Key().IsValid()) { It.RemoveCurrent(); } }
	TUniquePtr<FarWoods::FWoods>& Held = FarWoods::All().FindOrAdd(this);
	if (!Held) { Held = MakeUnique<FarWoods::FWoods>(); }
	FarWoods::FWoods& Woods = *Held;
	const double Radius = Model->radiusM(), Start = FPlatformTime::Seconds();
	if (Woods.Land != Model.Get())
	{
		FarWoods::Clear(Woods);
		Woods.Land = Model.Get();
		Woods.bOn = false;
		if (!Stream->bStands || !bHasTrees || !Model->nature()) { return; }
		int32 Missing = 0;
		if (Woods.Meshes.IsEmpty())
		{
			for (int32 F = 0; F < FarWoods::FormCount; ++F)
			{
				const FString Name = FString::Printf(TEXT("SM_Grove_%02d"), F), Path = TEXT("/Game/Planet/Groves/") + Name;
				Woods.Meshes.Emplace(FPackageName::DoesPackageExist(Path) ? LoadObject<UStaticMesh>(nullptr, *(Path + TEXT(".") + Name)) : nullptr);
			}
		}
		for (const auto& Mesh : Woods.Meshes) { Missing += !Mesh.IsValid(); }
		Woods.Level = Layers[0].CellLevel - 1;
		planet::NodeId Any;
		Any.level = static_cast<uint8>(FMath::Max(0, Woods.Level));
		Woods.EdgeM = planet::nodeEdgeLengthM(Any, Radius);
		Woods.Pieces = FMath::Max(1, FMath::RoundToInt32(Woods.EdgeM / FarWoods::PatchM));
		Woods.FromM = TreeRangeM(0.);
		float Reach = 15000.f;
		FParse::Value(FCommandLine::Get(), TEXT("FarWoodsReach="), Reach);
		Woods.ReachM = FMath::Clamp(double(Reach), Woods.FromM, 14. * Woods.EdgeM); // (the ground's map of standing cells is 64 across)
		Woods.bOn = Missing == 0 && Woods.Level > 2;
		Woods.Began = Start; Woods.WholeAt = 0.;
		if (!Woods.bOn) { UE_LOG(LogTemp, Error, TEXT("[farwoods] OFF: %d of %d patches of wood are missing"), Missing, FarWoods::FormCount); return; }
		UE_LOG(LogTemp, Display, TEXT("[farwoods] on: %d forms, blocks of %.0f m with %d patches to an edge, from %.0f to %.0f m, read in %.0f ms"), FarWoods::FormCount, Woods.EdgeM, Woods.Pieces,
			Woods.FromM, Woods.ReachM, (FPlatformTime::Seconds() - Start) * 1000.);
	}
	if (!Woods.bOn) { return; }

	const planet::Vec3d Eye = LayerCamera;
	const bool bTurned = planet::dot(VistaCamForward, Woods.Ahead) < .94;
	if (planet::length(Eye - Woods.Eye) > 60. || bTurned)
	{
		Woods.Eye = Eye; Woods.Ahead = VistaCamForward;
		const planet::Vec3d Down = planet::normalized(Eye);
		const double Ground = Radius + FMath::Max(0., Model->heightAt(Down, 60.)), Above = planet::length(Eye) - Ground;
		Woods.Wanted.Reset();
		TArray<TPair<double, planet::NodeId>> Missing;
		if (Above < Woods.ReachM)
		{
			for (const planet::NodeId& Node : NodesAround(Down, Radius, Woods.Level, Woods.ReachM + 1.6 * Woods.EdgeM))
			{
				const planet::Vec3d To = planet::nodeCenterDirection(Node) * Ground - Eye;
				const double Far = planet::length(To);
				const uint64 Key = planet::packNodeId(Node);
				// (Asked for within its reach, given up a good way behind it: no block comes and goes. Not wanted where the trees reach over all of it, with room to fly on.)
				if (Far > Woods.ReachM + (Woods.Blocks.Contains(Key) ? 1.4 : .7) * Woods.EdgeM) { continue; }
				if (Far < Woods.FromM - (Woods.Blocks.Contains(Key) ? 1.6 : 1.1) * Woods.EdgeM) { continue; }
				Woods.Wanted.Add(Key);
				if (Woods.Blocks.Contains(Key) || Woods.Pending.Contains(Key)) { continue; }
				// What one looks at first, and of that the nearest.
				const bool bSeen = planet::dot(To * (1. / FMath::Max(1., Far)), VistaCamForward) > .55;
				Missing.Emplace(bSeen ? Far : Far + 100000., Node);
			}
		}
		Missing.Sort([](const auto& A, const auto& B) { return A.Key > B.Key; });
		Woods.Queue.Reset();
		for (const auto& One : Missing) { Woods.Queue.Add(One.Value); }
		for (auto It = Woods.Blocks.CreateIterator(); It; ++It)
		{
			if (Woods.Wanted.Contains(It.Key())) { continue; }
			for (const auto& Part : It.Value().Parts) { if (Part.IsValid()) { Part->DestroyComponent(); } }
			Woods.Raising.RemoveAll([&It](const FarWoods::FDone& One) { return One.Key == It.Key(); });
			It.RemoveCurrent();
		}
	}
	// Laid out beside the game, some 50 ms a block. The single trees come first: when patches took the workers from them, hillsides 3 to 8 km off stood bare for
	// half a minute on arrival. In flight a few tree cells are always on their way, so then one block at a time still goes.
	const int32 TreesToCome = Layers[0].Pending.Num() + Layers[0].LaunchQueue.Num();
	const int32 Most = TreesToCome > 12 ? 0 : TreesToCome > 0 ? 1 : 3;
	while (Woods.Pending.Num() < Most && !Woods.Queue.IsEmpty())
	{
		const uint64 Key = planet::packNodeId(Woods.Queue.Pop(EAllowShrinking::No));
		if (Woods.Blocks.Contains(Key) || Woods.Pending.Contains(Key)) { continue; }
		Woods.Pending.Add(Key);
		const double Scale = Woods.EdgeM / Woods.Pieces / FarWoods::PatchM;
		UE::Tasks::Launch(UE_SOURCE_LOCATION, [Land = Stream->Model, Done = Woods.Done, Key, World = Woods.World, Pieces = Woods.Pieces, Scale]()
		{
			FarWoods::FDone Out = FarWoods::Place(*Land, Key, Pieces, Scale);
			Out.World = World;
			Done->Enqueue(MoveTemp(Out));
		}, UE::Tasks::ETaskPriority::BackgroundHigh);
	}
	FarWoods::FDone Block;
	while (Woods.Done->Dequeue(Block))
	{
		if (Block.World != Woods.World) { continue; }
		Woods.Pending.Remove(Block.Key);
		if (!Woods.Wanted.Contains(Block.Key) || Woods.Blocks.Contains(Block.Key)) { continue; }
		Woods.PlacedMs += Block.PlacedMs;
		Woods.Blocks.Add(Block.Key).Held = Block.Held;
		Woods.Raising.Add(MoveTemp(Block));
	}
	// Put up a few parts a frame. A block counts, and takes the paint off its ground, only once all of it stands.
	static const bool bShadow = !FParse::Param(FCommandLine::Get(), TEXT("FarWoodsNoShadow"));
	const double Began = FPlatformTime::Seconds();
	while (!Woods.Raising.IsEmpty() && FPlatformTime::Seconds() - Began < .002)
	{
		FarWoods::FDone& Next = Woods.Raising[0];
		FarWoods::FStand& Stand = Woods.Blocks.FindChecked(Next.Key);
		if (Next.Kinds.IsEmpty()) { Stand.bWhole = true; Woods.Raising.RemoveAt(0); continue; }
		const auto Kind = Next.Kinds.Pop(EAllowShrinking::No);
		UInstancedStaticMeshComponent* Part = NewObject<UInstancedStaticMeshComponent>(this);
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetupAttachment(Root);
		Part->SetRelativeLocation(Next.OriginCm);
		Part->SetStaticMesh(Woods.Meshes[Kind.Key].Get());
		Part->SetCollisionProfileName(TEXT("NoCollision"));
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCanEverAffectNavigation(false);
		Part->InstancingRandomSeed = int32(GetTypeHash(Next.Key)) + Kind.Key;
		Part->SetCastShadow(bShadow);
		Part->bCastFarShadow = false;
		Part->bAffectDynamicIndirectLighting = false;
		Part->bAffectDistanceFieldLighting = false;
		Part->bUseAsOccluder = false;
		Part->bEvaluateWorldPositionOffset = false;
		Part->bDisableCollision = true;
		Part->InstanceMinDrawDistance = int32((Woods.FromM - FarWoods::LapM) * 100.);
		Part->SetCullDistances(int32(1.2 * Woods.ReachM * 100.), int32(1.2 * Woods.ReachM * 100.));
		Part->AddInstances(Kind.Value, false, false, false);
		Part->RegisterComponent();
		Stand.Parts.Add(Part);
		Woods.Placed += Kind.Value.Num();
	}
	const double Took = (FPlatformTime::Seconds() - Began) * 1000.;
	Woods.UploadMs += Took; Woods.WorstMs = FMath::Max(Woods.WorstMs, Took);
	const double Now = FPlatformTime::Seconds();
	const bool bAll = Woods.Queue.IsEmpty() && Woods.Pending.IsEmpty() && Woods.Raising.IsEmpty() && !Woods.Wanted.IsEmpty();
	if (bAll && Woods.WholeAt <= 0.) { Woods.WholeAt = Now; Woods.Told = 0.; }
	if (Now - Woods.Told > 20.)
	{
		Woods.Told = Now;
		int32 Parts = 0, Whole = 0;
		for (const auto& Each : Woods.Blocks) { Parts += Each.Value.Parts.Num(); Whole += Each.Value.bWhole; }
		UE_LOG(LogTemp, Display, TEXT("[farwoods] blocks %d of %d%s, %d components, %lld patches placed so far in %.0f ms beside the game, put up in %.0f ms (worst %.1f)"),
			Whole, Woods.Wanted.Num(), Woods.WholeAt > 0. ? *FString::Printf(TEXT(" (all stood after %.1f s)"), Woods.WholeAt - Woods.Began) : TEXT(""), Parts, Woods.Placed, Woods.PlacedMs, Woods.UploadMs, Woods.WorstMs);
	}
}
