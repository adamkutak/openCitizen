// A wood stands on the land as it is drawn, not on the land as it will be. (-PriorSeatedWoods: as before.)
//
// From 300 m up most of the wood within two kilometres was the painted one half a minute after arriving, although its trees had been made in the first seconds: ten to seventy made squares lay
// and waited until the land under them had come, step by step, to the height they were planted for (l38hillair, 31 December). Now each tree is set up or down by as much as the drawn tile under
// it is off, and when a finer tile takes its place the trees go with it in the same picture. So none hangs or is buried, and no wood waits for land that is only coarse.
// Squares with a building, a pad or a road near them keep the older rule: there the land is fine by the time it matters, and clearings know their trees by their true places.

bool APlanetActor::DrawnLandAt(const int32 Face, const double U, const double V, uint64& TileKey, float& HeightM) const
{
	const auto Holds = [&](const uint64 Key, planet::NodeBounds& Box)
	{
		if (Key == MAX_uint64) { return false; }
		const planet::NodeId Tile = planet::unpackNodeId(Key);
		Box = planet::nodeBounds(Tile);
		return int32(Tile.face) == Face && U >= Box.u0 && V >= Box.v0 && U <= Box.u0 + Box.size && V <= Box.v0 + Box.size;
	};
	planet::NodeBounds Box;
	if (!Holds(TileKey, Box))
	{
		const planet::Vec3d Dir = planet::faceUvToDirection(Face, U, V);
		const int32 Level = TerrainDepthAt(Dir);
		if (Level == INDEX_NONE) { TileKey = MAX_uint64; return false; }
		TileKey = planet::packNodeId(planet::nodeContaining(Dir, Level));
		Box = planet::nodeBounds(planet::unpackNodeId(TileKey));
	}
	const auto* Land = Stream->Drawn.Find(TileKey);
	if (!Land || !Land->IsValid()) { return false; }
	const FDrawnLand& Grid = **Land;
	const int32 N = Grid.Cells;
	const double X = FMath::Clamp((U - Box.u0) / Box.size, 0., 1.) * N, Y = FMath::Clamp((V - Box.v0) / Box.size, 0., 1.) * N;
	const int32 I = FMath::Min(N - 1, int32(X)), J = FMath::Min(N - 1, int32(Y));
	const float* At = &Grid.HeightM[J * (N + 1) + I];
	const double A = X - I, B = Y - J, H00 = At[0], H10 = At[1], H01 = At[N + 1], H11 = At[N + 2];
	// (the two triangles of buildChunkMesh, which meet along the line from 00 to 11)
	HeightM = float(A >= B ? H00 + A * (H10 - H00) + B * (H11 - H10) : H00 + B * (H01 - H00) + A * (H11 - H01));
	return true;
}

bool APlanetActor::ViewLacksLand() const
{
	const FVector Up = PlanetUnreal::Direction(planet::normalized(StreamEyeM));
	const FVector Ahead = (StreamLook - Up * StreamLook.Dot(Up)).GetSafeNormal(), Aside = Up.Cross(Ahead);
	if (Ahead.IsNearlyZero()) { return false; }
	const double EyeM = planet::length(StreamEyeM);
	for (const double AwayM : {700., 2000., 4500., 9000.})
	{
		for (const double Turn : {0., -.55, .55})
		{
			const FVector Way = Ahead * FMath::Cos(Turn) + Aside * FMath::Sin(Turn), To = (Up * EyeM + Way * AwayM).GetSafeNormal();
			if (TerrainDepthAt(planet::Vec3d(To.X, -To.Y, To.Z)) == INDEX_NONE) { return true; }
		}
	}
	return false;
}

bool APlanetActor::SeatSquare(const uint64 Key, const double Slack)
{
	FWoodSeat* Seat = Stream->Seats.Find(Key);
	if (!Seat) { return false; }
	const planet::NodeId Node = planet::unpackNodeId(Key);
	const planet::NodeBounds Box = planet::nodeBounds(Node);
	const FVector Up = PlanetUnreal::Direction(planet::nodeCenterDirection(Node));
	uint64 Tile = MAX_uint64;
	TArray<TArray<float>, TInlineAllocator<16>> New;
	double Most = 0.;
	// (A square holds up to twenty thousand trees. Every fiftieth tells whether it has to be touched at all; close by each is asked, for there one that is left hanging is seen.)
	const int32 Step = Slack < .7 ? 1 : 50;
	for (const FWoodSeat::FPart& Part : Seat->Parts)
	{
		for (int32 K = 0; K < Part.Feet.Num(); K += Step) { Most = FMath::Max(Most, double(FMath::Abs(SeatOf(Node, Box, Part.Feet[K], Tile, Part.Off[K]) - Part.Off[K]))); }
	}
	if (Most <= Slack) { Seat->Right = FMath::Min(Seat->Right, Slack); return false; }
	Seat->Right = .3;
	for (const FWoodSeat::FPart& Part : Seat->Parts)
	{
		TArray<float>& Off = New.AddDefaulted_GetRef();
		Off.SetNumUninitialized(Part.Feet.Num());
		for (int32 K = 0; K < Part.Feet.Num(); ++K)
		{
			Off[K] = SeatOf(Node, Box, Part.Feet[K], Tile, Part.Off[K]);
		}
	}
	static const bool bTold = FString(FCommandLine::Get()).Contains(TEXT("-SeenLog="));
	for (int32 P = 0; bTold && P < Seat->Parts.Num(); ++P)
	{
		const FWoodSeat::FPart& Part = Seat->Parts[P];
		for (int32 K = 0; K < Part.Feet.Num(); ++K)
		{
			const float Jump = FMath::Abs(New[P][K] - Part.Off[K]);
			if (Jump <= 0.f) { continue; }
			const double Away = FootAwayM(Node, Box, Part.Feet[K], New[P][K]);
			float& Known = Stream->SeatJump[Away < 300. ? 0 : Away < 1000. ? 1 : 2];
			Known = FMath::Max(Known, Jump);
			Stream->SeatJumps += Away < 300. && Jump > .5f;
			if (Away < 300.)
			{
				// (By the picture's own edges, for a tree of twenty metres: from 150 m up the nearest 290 m lie below it.)
				const planet::Vec3d Foot = planet::faceUvToDirection(Node.face, Box.u0 + Part.Feet[K].U * (Box.size / 65535.), Box.v0 + Part.Feet[K].V * (Box.size / 65535.));
				const FVector To = PlanetUnreal::Direction(Foot * (Model->radiusM() + Part.Feet[K].LandM + New[P][K] + 20.) - StreamEyeM), Sky = PlanetUnreal::Direction(planet::normalized(StreamEyeM));
				const FVector Side = Sky.Cross(StreamLook).GetSafeNormal(), Head = StreamLook.Cross(Side);
				const double Deep = To.Dot(StreamLook);
				if (Deep > 0. && FMath::Abs(To.Dot(Side)) < Deep && FMath::Abs(To.Dot(Head)) < .5625 * Deep)
				{
					Stream->SeatJumpSeen = FMath::Max(Stream->SeatJumpSeen, Jump); Stream->SeatJumpsSeen += Jump > .5f;
				}
			}
		}
	}
	for (int32 P = 0; P < Seat->Parts.Num(); ++P)
	{
		FWoodSeat::FPart& Part = Seat->Parts[P];
		UHierarchicalInstancedStaticMeshComponent* Trees = Part.Trees.Get();
		if (!Trees || Trees->PerInstanceSMData.Num() != Part.Feet.Num()) { continue; }
		TArray<FInstancedStaticMeshInstanceData> Data = Trees->PerInstanceSMData;
		for (int32 K = 0; K < Data.Num(); ++K) { Data[K].Transform.SetOrigin(Data[K].Transform.GetOrigin() + Up * (100. * (New[P][K] - Part.Off[K]))); }
		Trees->BatchUpdateInstancesData(0, Data.Num(), Data.GetData(), true, true);
		Part.Off = MoveTemp(New[P]);
	}
	return true;
}

double APlanetActor::FootAwayM(const planet::NodeId& Node, const planet::NodeBounds& Box, const FTreeFoot& Foot, const float Off) const
{
	return planet::length(planet::faceUvToDirection(Node.face, Box.u0 + Foot.U * (Box.size / 65535.), Box.v0 + Foot.V * (Box.size / 65535.)) * (Model->radiusM() + Foot.LandM + Off) - StreamEyeM);
}

float APlanetActor::SeatOf(const planet::NodeId& Node, const planet::NodeBounds& Box, const FTreeFoot& Foot, uint64& Tile, const float Else) const
{
	float Drawn = 0.f;
	if (!DrawnLandAt(int32(Node.face), Box.u0 + Foot.U * (Box.size / 65535.), Box.v0 + Foot.V * (Box.size / 65535.), Tile, Drawn)) { return Else; }
	if (int32(planet::unpackNodeId(Tile).level) >= MaxLevel - 1) { return 0.f; } // (the finest tiles are the land itself)
	float Off = Drawn - Foot.LandM;
	// (A coarse tile cuts capes and dunes off under the sea: a tree of the dry land is not set into the water.)
	if (VisualConfig.bHasWater && Foot.LandM > 0.f && Foot.LandM + Off < .5f) { Off = FMath::Min(0.f, .5f - Foot.LandM); }
	return FMath::Abs(Off) < .3f ? 0.f : FMath::Clamp(Off, -600.f, 600.f);
}

// The tiles that have just changed take the woods on them along, before the picture is drawn.
void APlanetActor::SeatWoods(TConstArrayView<uint64> Changed)
{
	if (!Stream || Stream->Seats.IsEmpty() || Changed.IsEmpty() || Layers.IsEmpty()) { return; }
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceSeatWoods);
	const double From = FPlatformTime::Seconds();
	const int32 Level = Layers[0].CellLevel;
	TSet<uint64> Over, Within; // whole tiles over a square, and squares that hold a finer tile
	for (const uint64 Key : Changed)
	{
		planet::NodeId Tile = planet::unpackNodeId(Key);
		if (int32(Tile.level) <= Level) { Over.Add(Key); continue; }
		while (int32(Tile.level) > Level) { Tile = {Tile.face, uint8(Tile.level - 1), Tile.x >> 1, Tile.y >> 1}; }
		Within.Add(planet::packNodeId(Tile));
	}
	for (auto& Pair : Stream->Seats)
	{
		bool bOn = Within.Contains(Pair.Key);
		for (planet::NodeId Up = planet::unpackNodeId(Pair.Key); !bOn && !Over.IsEmpty(); Up = {Up.face, uint8(Up.level - 1), Up.x >> 1, Up.y >> 1})
		{
			bOn = Over.Contains(planet::packNodeId(Up));
			if (Up.level < 3) { break; }
		}
		if (bOn) { Stream->SeatDue.Add(Pair.Key); Pair.Value.Right = 1.e30; }
	}
	Stream->SeatS += FPlatformTime::Seconds() - From;
}

// Nearest first, and all that is nearer than 700 m at once. The rest has five milliseconds in a picture: a tile of six kilometres can carry sixty squares, and from there two or three pictures of
// a wood a few points too high or too low are not seen, a long picture is.
void APlanetActor::SeatDueWoods()
{
	if (!Stream || Stream->SeatDue.IsEmpty()) { return; }
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceSeatWoods);
	const double From = FPlatformTime::Seconds();
	TArray<TPair<double, uint64>> Order;
	for (const uint64 Key : Stream->SeatDue)
	{
		Order.Emplace(FMath::Max(SeenFromM, planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Key)) * planet::length(StreamEyeM) - StreamEyeM)), Key);
	}
	Order.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });
	for (const auto& Next : Order)
	{
		if (Next.Key > 700. && FPlatformTime::Seconds() - From > .005) { break; }
		Stream->SeatDue.Remove(Next.Value);
		++Stream->SeatAsked;
		Stream->SeatMoved += SeatSquare(Next.Value, FMath::Max(.3, .0012 * Next.Key));
	}
	const double Took = FPlatformTime::Seconds() - From;
	Stream->SeatS += Took;
	Stream->SeatWorstS = FMath::Max(Stream->SeatWorstS, Took);
}

// A building comes to stand near this wood: its trees go back to their true places, and the square keeps the older rule from here on.
void APlanetActor::UnseatWood(const UHierarchicalInstancedStaticMeshComponent* Of)
{
	if (!Stream || Stream->Seats.IsEmpty()) { return; }
	for (auto It = Stream->Seats.CreateIterator(); It; ++It)
	{
		if (!It.Value().Parts.ContainsByPredicate([Of](const FWoodSeat::FPart& Part) { return Part.Trees.Get() == Of; })) { continue; }
		const FVector Up = PlanetUnreal::Direction(planet::nodeCenterDirection(planet::unpackNodeId(It.Key())));
		for (FWoodSeat::FPart& Part : It.Value().Parts)
		{
			UHierarchicalInstancedStaticMeshComponent* Trees = Part.Trees.Get();
			if (!Trees || Trees->PerInstanceSMData.Num() != Part.Off.Num() || !Part.Off.ContainsByPredicate([](const float Off) { return Off != 0.f; })) { continue; }
			TArray<FInstancedStaticMeshInstanceData> Data = Trees->PerInstanceSMData;
			for (int32 K = 0; K < Data.Num(); ++K) { Data[K].Transform.SetOrigin(Data[K].Transform.GetOrigin() - Up * (100. * Part.Off[K])); }
			Trees->BatchUpdateInstancesData(0, Data.Num(), Data.GetData(), true, true);
		}
		It.RemoveCurrent();
		return;
	}
}

// How far the woods within two kilometres are, and what they wait for: once a second in test films (-SeenLog=).
void APlanetActor::TellWoodTimes()
{
	static double SaidAt = 0.;
	static double WorstS = 0., CalledAt = 0.;
	const double Now = FPlatformTime::Seconds();
	if (CalledAt > 0.) { WorstS = FMath::Max(WorstS, Now - CalledAt); } // (by the wall: the engine's own number ends at one second)
	CalledAt = Now;
	if (Now - SaidAt < 1. || !Stream || !Model || !Model->nature() || Layers.IsEmpty() || SeenFromM > 12000.) { return; }
	const double Since = FMath::Min(Now - SaidAt, 60.);
	SaidAt = Now;
	TSet<uint64> Waiting;
	for (const FPlanetCell& One : Stream->Held) { if (One.Layer == 0) { Waiting.Add(One.Key); } }
	int32 Due[2] = {}, Stands[2] = {}, Hidden[2] = {}, Held[2] = {}, AtWork[2] = {};
	const planet::Vec3d Eye = planet::normalized(StreamEyeM);
	for (const planet::NodeId& Node : NodesAround(Eye, Model->radiusM(), Layers[0].CellLevel, 2000.))
	{
		const planet::Vec3d Dir = planet::nodeCenterDirection(Node), Off = Dir * planet::length(StreamEyeM) - StreamEyeM;
		const double Away = planet::length(Off);
		if (Away > 2000.) { continue; }
		const uint64 Key = planet::packNodeId(Node);
		const bool bSeen = Away < 500. || PlanetUnreal::Direction(Off).Dot(StreamLook) > .6 * Away;
		for (int32 K = 0; K < (bSeen ? 2 : 1); ++K)
		{
			++Due[K];
			if (const auto* Parts = Layers[0].Cells.Find(Key))
			{
				const bool bShown = Parts->IsEmpty() || Parts->ContainsByPredicate([](const auto& One) { return One && One->IsVisible(); });
				++(bShown ? Stands[K] : Hidden[K]);
			}
			else if (Waiting.Contains(Key)) { ++Held[K]; }
			else if (Layers[0].Pending.Contains(Key)) { ++AtWork[K]; }
		}
	}
	// What stands near by: how far a tree is off the land that is drawn under it, and how far off its true place, where its solid trunk is.
	double Hangs = 0., Aside = 0.;
	for (const auto& Pair : Stream->Seats)
	{
		const planet::NodeId Node = planet::unpackNodeId(Pair.Key);
		const planet::NodeBounds Box = planet::nodeBounds(Node);
		if (planet::length(planet::nodeCenterDirection(Node) * planet::length(StreamEyeM) - StreamEyeM) > 300. + Layers[0].CellEdgeM) { continue; }
		uint64 Tile = MAX_uint64;
		for (const FWoodSeat::FPart& Part : Pair.Value.Parts)
		{
			const auto* Trees = Part.Trees.Get();
			if (!Trees || !Trees->IsVisible()) { continue; }
			for (int32 K = 0; K < Part.Feet.Num(); ++K)
			{
				const double Away = FootAwayM(Node, Box, Part.Feet[K], Part.Off[K]);
				if (Away > 300.) { continue; }
				Hangs = FMath::Max(Hangs, double(FMath::Abs(SeatOf(Node, Box, Part.Feet[K], Tile, Part.Off[K]) - Part.Off[K])));
				if (Away < 130.) { Aside = FMath::Max(Aside, double(FMath::Abs(Part.Off[K]))); }
			}
		}
	}
	double Cores = 0.;
#if PLATFORM_LINUX
	static double WasCore = 0.;
	rusage Use;
	if (getrusage(RUSAGE_SELF, &Use) == 0)
	{
		const double Core = Use.ru_utime.tv_sec + Use.ru_stime.tv_sec + 1.e-6 * (Use.ru_utime.tv_usec + Use.ru_stime.tv_usec);
		Cores = (Core - WasCore) / Since;
		WasCore = Core;
	}
#endif
	static int64 Was[3] = {};
	const int64 Is[3] = {WoodTimes::LandUs.load(), WoodTimes::TreesUs.load(), WoodTimes::RestUs.load()};
	double Busy[3];
	for (int32 K = 0; K < 3; ++K) { Busy[K] = 1.e-6 * (Is[K] - Was[K]) / Since; Was[K] = Is[K]; }
	const int64 Made = WoodTimes::Squares.exchange(0), Shown = WoodTimes::Shown.exchange(0);
	UE_LOG(LogTemp, Display, TEXT("[woodtime] %.1f s after the leap, %.0f m up at %.0f m/s: squares within 2 km in view %d: stand %d, hidden %d, made and waiting %d, at work %d; all round %d: %d, %d, %d, %d. ")
		TEXT("Workers busy with land %.2f, trees %.2f, other plants %.2f; the whole game %.2f cores of %d, %.0f ms a picture, the longest %.0f. Tree squares made %lld at %.0f ms each, %.1f s in the queue; shown %lld after waiting %.1f s. Seats asked %d, moved %d in %.1f ms, worst %.1f ms, still due %d. ")
		TEXT("Moved at once at most %.2f m within 300 m (%d trees over half a metre), %.2f m within 1 km, %.2f m beyond; within 300 m off the drawn land by %.2f m, within 130 m off the solid trunk by %.2f m; in the picture within 300 m %.2f m (%d trees). Shown in %.0f ms trees, %.0f ms other plants%s"),
		Now - LeptAt, SeenFromM, EyeSpeedMps, Due[1], Stands[1], Hidden[1], Held[1], AtWork[1], Due[0], Stands[0], Hidden[0], Held[0], AtWork[0],
		Busy[0], Busy[1], Busy[2], Cores, FPlatformMisc::NumberOfCoresIncludingHyperthreads(), 1000. * FApp::GetDeltaTime(), 1000. * WorstS,
		Made, Made ? .001 * WoodTimes::MadeUs.exchange(0) / Made : 0., Made ? 1.e-6 * WoodTimes::QueueUs.exchange(0) / Made : 0., Shown, Shown ? 1.e-6 * WoodTimes::WaitedUs.exchange(0) / Shown : 0.,
		Stream->SeatAsked, Stream->SeatMoved, 1000. * Stream->SeatS, 1000. * Stream->SeatWorstS, Stream->SeatDue.Num(),
		Stream->SeatJump[0], Stream->SeatJumps, Stream->SeatJump[1], Stream->SeatJump[2], Hangs, Aside, Stream->SeatJumpSeen, Stream->SeatJumpsSeen, 1000. * WoodTimes::TreesShowS, 1000. * WoodTimes::PlantsShowS, bWoodsAhead ? TEXT(", with time in hand") : TEXT(""));
	WoodTimes::TreesShowS = WoodTimes::PlantsShowS = 0.;
	WorstS = 0.;
	for (float& One : Stream->SeatJump) { One = 0.f; }
	Stream->SeatJumps = Stream->SeatJumpsSeen = 0; Stream->SeatJumpSeen = 0.f;
	Stream->SeatAsked = Stream->SeatMoved = 0; Stream->SeatS = Stream->SeatWorstS = 0.;
}
