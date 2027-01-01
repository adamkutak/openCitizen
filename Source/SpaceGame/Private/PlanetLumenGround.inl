// -LumenGround (part of PlanetActor.cpp; off until seen): the land as Lumen sees it. The tiles of the ground are meshes made while the game runs, and such a mesh has no distance field and no place in
// Lumen's store of surfaces: in Lumen's own picture of a wood there was open sky where the floor should be (w61lumV3, 1 January). A ray going down brought back sky or nothing, never the land's own light.
// Hidden plates lie a hand's breadth under the surface round the eye: six metres wide to 60 m, twenty-four to 260 m (Lumen looks 200 m far), tilted as the land is, in its own colour. They are never
// drawn, cast nothing and stop nobody. Clouds shade them as they do the ground above; trees only with -WoodInLumen, since Lumen looks for the sun through distance fields: a wood that is not in Lumen
// would have a sunlit floor. Their number never changes: a component that gains or loses an instance leaves Lumen and comes back without its stored light, and at every third step of a walk the light
// from below would drop. So a stock of plates lies far down from the start, and one that is needed is only moved; when none is left down there, the farthest one is taken.
// None within a settlement: its floors are real meshes, and below them there may be rooms.
struct FLumenGround
{
	struct FPlate { uint64 Key = 0; FTransform At; FVector3f Colour = FVector3f::ZeroVector; bool bLies = false; };
	struct FBatch { int32 Ring = 0; TArray<FPlate> Plates; double Ms = 0.; };
	static constexpr int32 Rings = 2;
	static constexpr int32 Level[Rings] = {18, 16};
	static constexpr double ReachM[Rings] = {60., 260.}, MarginM[Rings] = {.15, .40}, ThickM[Rings] = {3., 8.};
	static constexpr int32 Stock[Rings] = {640, 800}; // (314 and 369 are in reach on even land, up to two thirds more near the corners of the planet's cube)
	TWeakObjectPtr<UInstancedStaticMeshComponent> Form[Rings];
	TArray<uint64> Slots[Rings];           // the plate in each place of the component; kDown: still far down
	TSet<uint64> Lying[Rings];
	static constexpr uint64 kDown = ~0ull;
	TSet<uint64> Known[Rings];             // asked for, lying, or found to be built over
	TQueue<FBatch, EQueueMode::Mpsc> Made;
	FVector AnchorCm = FVector::ZeroVector;
	planet::Vec3d LaidFrom;
	int32 AtWork = 0;
	double Ms = 0., SaidAt = 0.;
	int32 Short = 0;
	bool bBegun = false, bMissing = false;

	void Clear()
	{
		for (int32 R = 0; R < Rings; ++R)
		{
			if (UInstancedStaticMeshComponent* Old = Form[R].Get()) { Old->DestroyComponent(); }
			Form[R] = nullptr; Slots[R].Reset(); Lying[R].Reset(); Known[R].Reset();
		}
		bBegun = false;
	}
	static bool On() { static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("LumenGround")); return bOn; }
	static FPlate Lay(const planet::TerrainModel& Land, const planet::NodeId& Node, int32 Ring);
	static void Update(AActor& Owner, USceneComponent* Root, const TSharedPtr<FPlanetStream, ESPMode::ThreadSafe>& Stream, const planet::Vec3d& EyeM, double UpM, double SpeedMps);
};

FLumenGround::FPlate FLumenGround::Lay(const planet::TerrainModel& Land, const planet::NodeId& Node, const int32 Ring)
{
	using planet::Vec3d;
	FPlate Out;
	Out.Key = planet::packNodeId(Node);
	const double Radius = Land.radiusM();
	const auto Child = [&Node](const uint32 X, const uint32 Y) { return planet::nodeCenterDirection(planet::NodeId{Node.face, static_cast<uint8_t>(Node.level + 1), Node.x * 2 + X, Node.y * 2 + Y}); };
	const Vec3d Up = planet::nodeCenterDirection(Node), First = Child(0, 0), AlongU = Child(1, 0) - First, AlongV = Child(0, 1) - First;
	const double WideU = 2. * planet::length(AlongU) * Radius, WideV = 2. * planet::length(AlongV) * Radius;
	const Vec3d U = planet::normalized(AlongU - Up * planet::dot(AlongU, Up)), V0 = planet::normalized(AlongV - Up * planet::dot(AlongV, Up)), V = planet::normalized(V0 - U * planet::dot(V0, U));
	double High[3][3], Mean = 0.;
	bool bWet = false;
	for (int32 Y = 0; Y < 3; ++Y)
	{
		for (int32 X = 0; X < 3; ++X)
		{
			const Vec3d Way = planet::normalized(Up + (U * ((X - 1) * .5 * WideU) + V * ((Y - 1) * .5 * WideV)) * (1. / Radius));
			if (Land.siteBlendAt(Way) > .02) { return Out; }
			const planet::TerrainSample At = Land.sampleAt(Way);
			High[Y][X] = At.underWater() ? At.waterHeightM : At.heightM;
			if (X == 1 && Y == 1) { bWet = At.underWater(); }
			Mean += High[Y][X] / 9.;
		}
	}
	double RiseU = 0., RiseV = 0., Sink = 0.;
	for (int32 K = 0; K < 3; ++K) { RiseU += (High[K][2] - High[K][0]) / (3. * WideU); RiseV += (High[2][K] - High[0][K]) / (3. * WideV); }
	for (int32 Y = 0; Y < 3; ++Y) { for (int32 X = 0; X < 3; ++X) { Sink = FMath::Max(Sink, Mean + RiseU * (X - 1) * .5 * WideU + RiseV * (Y - 1) * .5 * WideV - High[Y][X]); } }
	const Vec3d Out3 = planet::normalized(Up - U * RiseU - V * RiseV), Along = planet::normalized(U + Up * RiseU);
	const FVector Z = PlanetUnreal::Direction(Out3).GetSafeNormal(), X = (PlanetUnreal::Direction(Along) - Z * PlanetUnreal::Direction(Along).Dot(Z)).GetSafeNormal(), Y = Z.Cross(X);
	const double Steep = FMath::Sqrt(1. + RiseU * RiseU + RiseV * RiseV), Over = 1.05 * Steep; // (they overlap a little, more on a slope)
	const FVector TopCm = PlanetUnreal::Position(Up * (Radius + Mean - Sink - MarginM[Ring] * Steep));
	// The engine's cube is a metre wide.
	Out.At = FTransform(FMatrix(X, Y, Z, FVector::ZeroVector).ToQuat(), TopCm - Z * (ThickM[Ring] * 50.), FVector(WideU * Over, WideV * Over, ThickM[Ring]));
	const planet::TerrainSample Mid = Land.sampleAt(Up);
	const double Slope = Land.slopeDegAt(Up, 3.);
	Vec3d Tone(.02, .035, .04);
	if (!bWet)
	{
		Tone = planet::surfaceColourAt(Land, Up, Mid, Slope, WideU * .5).ground;
		const double Snow = FMath::Clamp(planet::groundMixAt(Land, Up, Mid, Slope, WideU * .5).snow, 0., 1.);
		Tone = Tone * (1. - Snow) + Vec3d(.72, .75, .80) * Snow;
	}
	Out.Colour = FVector3f(FMath::Clamp(Tone.x, .01, .85), FMath::Clamp(Tone.y, .01, .85), FMath::Clamp(Tone.z, .01, .85));
	Out.bLies = true;
	return Out;
}

void FLumenGround::Update(AActor& Owner, USceneComponent* Root, const TSharedPtr<FPlanetStream, ESPMode::ThreadSafe>& Stream, const planet::Vec3d& EyeM, const double UpM, const double SpeedMps)
{
	if (!On() || !Root || !Stream || !Stream->Model || !Stream->Model->nature()) { return; }
	if (!Stream->LumenGround) { Stream->LumenGround = MakeShared<FLumenGround, ESPMode::ThreadSafe>(); }
	FLumenGround& Me = *Stream->LumenGround;
	if (Me.bMissing) { return; }
	const double Radius = Stream->Model->radiusM(), Far = planet::length(EyeM);
	// Plates made meanwhile. (Before anything is cleared, so that none is counted for the ground of before.)
	const auto OffM = [&](const uint64 Key) { return planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Key)) * Far - EyeM); };
	FBatch Batch;
	while (Me.Made.Dequeue(Batch))
	{
		--Me.AtWork; Me.Ms += Batch.Ms;
		UInstancedStaticMeshComponent* Form = Me.Form[Batch.Ring].Get();
		if (!Form) { continue; }
		const int32 R = Batch.Ring;
		for (const FPlate& One : Batch.Plates)
		{
			if (!One.bLies || !Me.Known[R].Contains(One.Key) || Me.Lying[R].Contains(One.Key)) { continue; }
			int32 Slot = Me.Slots[R].Find(kDown);
			if (Slot == INDEX_NONE)
			{
				double Farthest = OffM(One.Key);
				for (int32 K = 0; K < Me.Slots[R].Num(); ++K) { if (const double Off = OffM(Me.Slots[R][K]); Off > Farthest) { Farthest = Off; Slot = K; } }
				if (Slot == INDEX_NONE) { Me.Known[R].Remove(One.Key); ++Me.Short; continue; }
				Me.Known[R].Remove(Me.Slots[R][Slot]); Me.Lying[R].Remove(Me.Slots[R][Slot]);
			}
			FTransform At = One.At; At.AddToTranslation(-Me.AnchorCm);
			const float Tone[3] = {One.Colour.X, One.Colour.Y, One.Colour.Z};
			Form->SetCustomData(Slot, MakeArrayView(Tone, 3), false);
			Form->UpdateInstanceTransform(Slot, At, false, true, true);
			Me.Slots[R][Slot] = One.Key; Me.Lying[R].Add(One.Key);
		}
	}
	if (UpM > 320. || SpeedMps > 90. || Me.AtWork > 0) { return; } // (from higher up Lumen's two hundred metres end above the ground)
	const double MovedM = Me.bBegun ? planet::length(EyeM - Me.LaidFrom) : 1.e9;
	if (MovedM < 3.) { return; }
	const FVector EyeCm = PlanetUnreal::Position(EyeM);
	if (Me.bBegun && FVector::Dist(EyeCm, Me.AnchorCm) > 2.e5) { Me.Clear(); } // (two kilometres on: laid anew, so that places stay small numbers)
	if (!Me.bBegun)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		UMaterialInterface* Skin = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_LumenGround.M_LumenGround"));
		if (!Cube || !Skin) { Me.bMissing = true; UE_LOG(LogTemp, Warning, TEXT("[lumen-ground] nothing is laid: %s is missing (import job ground)"), Cube ? TEXT("M_LumenGround") : TEXT("the engine's cube")); return; }
		Me.AnchorCm = EyeCm;
		for (int32 R = 0; R < Rings; ++R)
		{
			UInstancedStaticMeshComponent* Form = NewObject<UInstancedStaticMeshComponent>(&Owner);
			Form->SetMobility(EComponentMobility::Movable);
			Form->SetupAttachment(Root);
			Form->SetRelativeLocation(Me.AnchorCm);
			Form->SetStaticMesh(Cube);
			Form->SetMaterial(0, Skin);
			Form->SetNumCustomDataFloats(3);
			Form->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Form->SetCanEverAffectNavigation(false);
			Form->SetCastShadow(false);
			Form->bAffectDynamicIndirectLighting = true;
			Form->bAffectDistanceFieldLighting = true;
			Form->bAffectIndirectLightingWhileHidden = true;
			Form->bNeverDistanceCull = true;
			Form->SetHiddenInGame(true);
			const FVector DownCm = PlanetUnreal::Direction(planet::normalized(EyeM)) * -2.e5;
			TArray<FTransform> Down; Down.Init(FTransform(FQuat::Identity, DownCm), Stock[R]);
			Form->AddInstances(Down, false, false, false);
			Form->RegisterComponent();
			Me.Slots[R].Init(kDown, Stock[R]);
			Me.Form[R] = Form;
		}
		Me.bBegun = true;
	}
	Me.LaidFrom = EyeM;
	const planet::Vec3d Up = planet::normalized(EyeM);
	for (int32 R = 0; R < Rings; ++R)
	{
		UInstancedStaticMeshComponent* Form = Me.Form[R].Get();
		if (!Form) { Me.Clear(); return; }
		const double EdgeM = planet::nodeEdgeLengthM(planet::nodeContaining(Up, Level[R]), Radius);
		for (auto It = Me.Known[R].CreateIterator(); It; ++It) { if (!Me.Lying[R].Contains(*It) && OffM(*It) > 1.15 * ReachM[R] + EdgeM) { It.RemoveCurrent(); } } // (one that lies stays known till its place is taken)
		TArray<TPair<double, planet::NodeId>> Due;
		for (const planet::NodeId& Node : NodesAround(Up, Radius, Level[R], ReachM[R]))
		{
			const uint64 Key = planet::packNodeId(Node);
			if (!Me.Known[R].Contains(Key)) { Me.Known[R].Add(Key); Due.Emplace(OffM(Key), Node); }
		}
		if (Due.IsEmpty()) { continue; }
		Due.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });
		++Me.AtWork;
		UE::Tasks::Launch(UE_SOURCE_LOCATION, [Stream, Due = MoveTemp(Due), R]()
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceLumenGround);
			const double From = FPlatformTime::Seconds();
			FBatch Done; Done.Ring = R; Done.Plates.Reserve(Due.Num());
			for (const auto& One : Due) { Done.Plates.Add(Lay(*Stream->Model, One.Value, R)); }
			Done.Ms = (FPlatformTime::Seconds() - From) * 1000.;
			Stream->LumenGround->Made.Enqueue(MoveTemp(Done));
		}, UE::Tasks::ETaskPriority::BackgroundNormal);
	}
	if (FPlatformTime::Seconds() - Me.SaidAt > 5.)
	{
		Me.SaidAt = FPlatformTime::Seconds();
		UE_LOG(LogTemp, Display, TEXT("[lumen-ground] %d plates of 6 m and %d of 24 m lie, %d and %d known, %d found no place; the worker took %.0f ms for all so far"), Me.Lying[0].Num(), Me.Lying[1].Num(), Me.Known[0].Num(), Me.Known[1].Num(), Me.Short, Me.Ms);
	}
}
