// -LateWoods: no tree springs up before the eyes of somebody who already stands there.
//
// After a landing the plain soil lay bare for some seconds, and then a whole wood stood round the player at once (l56land, 31 December). What is made too late now comes in unseen: out of the
// picture at once, in the picture only from sixty metres outwards. The nearer ones wait until the player has turned away or walked on; so nobody keeps a bare field for good. A tree that waits is
// a speck at its own foot, takes part in everything else (seats, clearings), and its solid post waits with it: nothing invisible stands in the way. Until seen.

namespace
{
	constexpr double LateNearCm = 6000.;
	bool LateWoods() { static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("LateWoods")); return bOn; }
}

// Whether somebody stands or walks here with open eyes: not in flight, not behind the black of an arrival, and not in the first moment after it.
bool APlanetActor::HoldsLateTrees() const
{
	if (!LateWoods() || !Stream || !Model || !Model->nature() || SeenFromM > 40. || EyeSpeedMps > 15.) { return false; }
	static double DarkAt = 0.;
	const double Now = FPlatformTime::Seconds();
	const APlayerController* Eyes = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!Eyes || !Eyes->PlayerCameraManager) { return false; }
	if (Eyes->PlayerCameraManager->FadeAmount > .5f) { DarkAt = Now; }
	return Now - FMath::Max(DarkAt, LeptAt) > 1.5;
}

// Any part of a tree in the picture: its foot, its middle and its top, each as wide as the crown, against the corner of the picture and a few degrees more.
bool APlanetActor::TreeInSight(const FVector& FootCm, const double HighCm, const double WideCm) const
{
	const APlayerController* Eyes = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	const double Half = FMath::Tan(FMath::DegreesToRadians(.5 * (Eyes && Eyes->PlayerCameraManager ? Eyes->PlayerCameraManager->GetFOVAngle() : 90.f)));
	const double Corner = FMath::Atan(Half * 1.1474) + .07;
	const FVector Eye = PlanetUnreal::Position(StreamEyeM), Up = FootCm.GetSafeNormal();
	for (const double Part : {0., .5, 1.})
	{
		const FVector To = FootCm + Up * (HighCm * Part) - Eye;
		const double Away = To.Size();
		if (Away <= WideCm || FMath::Acos(FMath::Clamp(To.Dot(StreamLook) / Away, -1., 1.)) - FMath::Asin(WideCm / Away) < Corner) { return true; }
	}
	return false;
}

// Before a new batch of trees is drawn. (Not for one that takes the place of a batch that stands.)
int32 APlanetActor::HoldLateTrees(UHierarchicalInstancedStaticMeshComponent& Trees, const FVector& OriginCm, TArray<FTransform>& Transforms)
{
	const FVector Eye = PlanetUnreal::Position(StreamEyeM), Size = Trees.GetStaticMesh() ? Trees.GetStaticMesh()->GetBounds().BoxExtent : FVector(300., 300., 1000.);
	int32 Held = 0;
	for (int32 K = 0; K < Transforms.Num(); ++K)
	{
		const FVector Foot = OriginCm + Transforms[K].GetLocation(), Scale = Transforms[K].GetScale3D();
		const double Away = FVector::Dist(Foot, Eye);
		if (Scale.X < .01 || Away > LateNearCm) { continue; }
		double High = 2. * Size.Z * Scale.Z, Wide = FMath::Max(Size.X, Size.Y) * Scale.X;
		if (Transforms[K].GetUnitAxis(EAxis::Z).Dot(Foot.GetSafeNormal()) < .7) { Wide = High; High = 0.; } // (one that lies)
		if (Away > 250. && !TreeInSight(Foot, High, Wide)) { continue; }
		Stream->Late.Add({&Trees, K, Scale, Foot, High, Wide});
		Transforms[K].SetScale3D(FVector(.001));
		++Held;
	}
	return Held;
}

// The solid posts of the trees that wait, in one batch of posts. They lie under the ground meanwhile.
void APlanetActor::HoldLatePosts(UHierarchicalInstancedStaticMeshComponent& Posts)
{
	const FVector Origin = Posts.GetRelativeLocation();
	bool bAny = false;
	for (int32 K = 0; K < Posts.GetInstanceCount(); ++K)
	{
		FTransform Post;
		if (!Posts.GetInstanceTransform(K, Post, false) || Post.GetScale3D().X < .01) { continue; }
		const FVector Middle = Origin + Post.GetLocation(), Along = Post.GetUnitAxis(EAxis::Z);
		for (FLateTree& Tree : Stream->Late)
		{
			if (Tree.Post.IsValid()) { continue; }
			const FVector Off = Tree.FootCm - Middle;
			const double Up = Off.Dot(Along);
			if (FMath::Abs(Up) > Post.GetScale3D().Z * 50. + 400. || (Off - Along * Up).SizeSquared() > 900.) { continue; }
			Tree.Post = &Posts; Tree.PostIndex = K; Tree.PostWas = Post;
			FTransform Gone = Post;
			Gone.SetScale3D(FVector(.001));
			Gone.AddToTranslation(-Middle.GetSafeNormal() * 30000.);
			Posts.UpdateInstanceTransform(K, Gone, false, false, true);
			bAny = true;
			break;
		}
	}
	if (bAny) { Posts.BuildTreeIfOutdated(true, false); }
}

// Once a picture: those that may come, come.
void APlanetActor::LetLateTreesIn()
{
	if (!Stream || Stream->Late.IsEmpty()) { return; }
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceLateWoods);
	const bool bOpen = HoldsLateTrees() || SeenFromM > 40. || EyeSpeedMps > 15.; // (behind the black all of them come at once)
	const FVector Eye = PlanetUnreal::Position(StreamEyeM);
	TSet<UHierarchicalInstancedStaticMeshComponent*> Touched;
	const int32 Before = Stream->Late.Num();
	int32 Turned = 0;
	const auto Set = [&](UHierarchicalInstancedStaticMeshComponent* On, const int32 Index, const FTransform& Is)
	{
		// (Something may have come to stand here since: a ship, a camp. Then it stays away and its place is kept with that clearing.)
		TArray<FTransform> One = {Is};
		ApplyClearingsToTransforms(On->GetRelativeLocation(), One, On, true, true, nullptr, Index);
		On->UpdateInstanceTransform(Index, One[0], false, false, true);
		Touched.Add(On);
	};
	for (int32 K = Stream->Late.Num() - 1; K >= 0; --K)
	{
		const FLateTree Tree = Stream->Late[K];
		UHierarchicalInstancedStaticMeshComponent* Trees = Tree.Trees.Get();
		const bool bGone = !Trees || Tree.Index >= Trees->GetInstanceCount(); // (its square was left behind)
		const double Away = FVector::Dist(Tree.FootCm, Eye);
		const bool bSeen = TreeInSight(Tree.FootCm, Tree.HighCm, Tree.WideCm);
		if (!bGone && bOpen && Away < LateNearCm && (Away < 250. || bSeen)) { continue; }
		Turned += !bGone && Away < LateNearCm && !bSeen;
		Stream->Late.RemoveAtSwap(K, 1, EAllowShrinking::No);
		if (!bGone)
		{
			FTransform Is;
			if (Trees->GetInstanceTransform(Tree.Index, Is, false)) { Is.SetScale3D(Tree.Scale); Set(Trees, Tree.Index, Is); }
		}
		if (UHierarchicalInstancedStaticMeshComponent* Posts = Tree.Post.Get(); Posts && Tree.PostIndex < Posts->GetInstanceCount()) { Set(Posts, Tree.PostIndex, Tree.PostWas); }
	}
	for (UHierarchicalInstancedStaticMeshComponent* One : Touched) { One->BuildTreeIfOutdated(true, false); One->MarkRenderStateDirty(); }
	if (Before != Stream->Late.Num()) { UE_LOG(LogTemp, Display, TEXT("[latewoods] %d trees come in, %d of them near and out of the picture; %d still wait"), Before - Stream->Late.Num(), Turned, Stream->Late.Num()); }
}
