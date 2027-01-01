// The ground of the open country (PlanetSurface.h): each patch carries a picture of its own colour and
// of what lies there, and one material draws it from boot height to orbit. (Part of PlanetActor.cpp.)
// It is used where the world has its natural country and the material is installed; -PriorGround keeps
// the older ground materials.
namespace CountryGround
{
	const TCHAR* const Package = TEXT("/Game/Planet/M_PlanetGround_Country");

	bool On(const planet::TerrainModel& Terrain)
	{
		static const bool bInstalled = !FParse::Param(FCommandLine::Get(), TEXT("PriorGround")) && FPackageName::DoesPackageExist(Package);
		return bInstalled && Terrain.nature() != nullptr;
	}

	void Halve(TArray<TArray<uint8>>& Mips, int32 Size)
	{
		for (; Size > 1; Size /= 2)
		{
			const TArray<uint8>& From = Mips.Last();
			const int32 Half = Size / 2;
			TArray<uint8> To;
			To.SetNumUninitialized(Half * Half * 4);
			for (int32 Y = 0; Y < Half; ++Y)
			{
				for (int32 X = 0; X < Half; ++X)
				{
					const int32 At = (Y * 2 * Size + X * 2) * 4;
					for (int32 C = 0; C < 4; ++C)
					{
						To[(Y * Half + X) * 4 + C] = uint8((int32(From[At + C]) + From[At + 4 + C] + From[At + Size * 4 + C] + From[At + Size * 4 + 4 + C] + 2) / 4);
					}
				}
			}
			Mips.Add(MoveTemp(To));
		}
	}

	// (On a worker thread.) Half as fine as the picture of the slopes: colour needs no more.
	void Pack(const planet::TerrainModel& Terrain, const planet::NodeId& Node, const planet::ChunkDetail& Detail, const planet::ChunkMesh& Drawn, FPlanetPatch& Patch)
	{
		planet::ChunkCountry Country;
		planet::buildChunkCountry(Terrain, Node, FMath::Max(Detail.size / 2, 16), Country, &Drawn, &Detail);
		if (Country.size <= 0) { return; }
		Patch.CountrySize = Country.size;
		const auto Keep = [&](const std::vector<uint8_t>& From, TArray<TArray<uint8>>& To)
		{
			TArray<uint8>& Top = To.AddDefaulted_GetRef();
			Top.SetNumUninitialized(int32(From.size()));
			for (int32 I = 0; I < Top.Num(); I += 4) // (stored blue, green, red, alpha)
			{
				Top[I] = From[I + 2]; Top[I + 1] = From[I + 1]; Top[I + 2] = From[I]; Top[I + 3] = From[I + 3];
			}
			Halve(To, Country.size);
		};
		Keep(Country.colour, Patch.CountryMips);
		Keep(Country.layers, Patch.LayerMips);
	}

	// Every picture made for a patch, until it is given back (APlanetActor::GiveBackPictures).
	struct FPicture { TWeakObjectPtr<UTexture2D> Texture; double Since = 0.; int32 Missed = 0; };
	TArray<FPicture>& MadePictures() { static TArray<FPicture> All; return All; }
	int32& PicturesMade() { static int32 Count = 0; return Count; }
	void Keep(UTexture2D* Texture) { MadePictures().Add({Texture, FPlatformTime::Seconds(), 0}); ++PicturesMade(); }

	UTexture2D* Picture(const TArray<TArray<uint8>>& Mips, int32 Size)
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(Size, Size, PF_B8G8R8A8);
		Texture->SRGB = false;
		Texture->CompressionSettings = TC_Masks;
		Texture->Filter = TF_Trilinear;
		Texture->AddressX = Texture->AddressY = TA_Clamp;
		Texture->NeverStream = true;
		FTexturePlatformData* Data = Texture->GetPlatformData();
		for (int32 Level = 0; Level < Mips.Num(); ++Level, Size = FMath::Max(Size / 2, 1))
		{
			if (Level > 0) { Data->Mips.Add(new FTexture2DMipMap(Size, Size, 1)); }
			FByteBulkData& Bulk = Data->Mips[Level].BulkData;
			Bulk.Lock(LOCK_READ_WRITE);
			FMemory::Memcpy(Bulk.Realloc(Mips[Level].Num()), Mips[Level].GetData(), Mips[Level].Num());
			Bulk.Unlock();
		}
		Texture->UpdateResource();
		Keep(Texture);
		return Texture;
	}

	UMaterialInterface* Material(const FPlanetPatch& Patch)
	{
		if (Patch.CountryMips.IsEmpty()) { return nullptr; }
		static TWeakObjectPtr<UMaterialInterface> Base;
		if (!Base.IsValid())
		{
			UMaterialInterface* Loaded = LoadObject<UMaterialInterface>(nullptr, *(FString(Package) + TEXT(".") + FPackageName::GetShortName(FString(Package))));
			if (Loaded) { Loaded->AddToRoot(); }
			Base = Loaded;
			UE_LOG(LogTemp, Display, TEXT("[country] ground material %s"), *GetNameSafe(Loaded));
		}
		return Base.Get();
	}

	// The scans that give each world's ground its grain; an empty name keeps the material's own.
	struct FScan { const TCHAR* Layer; const TCHAR* Path; };
	TArray<TPair<FName, UTexture*>> Scans(const EPlanetArchetype World)
	{
		static const FScan Living[] = {{TEXT("Rock"), TEXT("Vesper/Textures/T_TundraLichenedRockVjbode1mw")}, {TEXT("Stones"), TEXT("Arden/Textures/T_GravelGroundVixscfddw")},
			{TEXT("Litter"), TEXT("Arden/Textures/T_ForestFloorVmcjadofw")}, {TEXT("Soil"), TEXT("Arden/Textures/T_SoilMudSgekddoa")},
			{TEXT("Snow"), TEXT("Vesper/Textures/T_FreshWindsweptSnowUehnaazn")}};
		static const FScan Desert[] = {{TEXT("Stones"), TEXT("Kharis/Textures/T_CanyonRockyGroundUlrkbiqdy")}, {TEXT("Sand"), TEXT("Kharis/Textures/T_BrightDesertSandSjzkfega")},
			{TEXT("Soil"), TEXT("Kharis/Textures/T_DryCrackedMudWdrecez")}};
		TArray<TPair<FName, UTexture*>> Out;
		const TConstArrayView<FScan> List = World == EPlanetArchetype::Desert ? TConstArrayView<FScan>(Desert) : TConstArrayView<FScan>(Living);
		for (const FScan& Scan : List)
		{
			const TPair<const TCHAR*, const TCHAR*> Kinds[] = {{TEXT("D"), TEXT("_BC")}, {TEXT("N"), TEXT("_N")}, {TEXT("A"), TEXT("_ORM")}};
			TArray<TPair<FName, UTexture*>> Three;
			for (const auto& Kind : Kinds)
			{
				const FString Asset = FString(TEXT("/Game/Materials/Megascans/Surfaces/")) + Scan.Path + Kind.Value;
				UTexture* Texture = FPackageName::DoesPackageExist(Asset) ? LoadObject<UTexture>(nullptr, *(Asset + TEXT(".") + FPackageName::GetShortName(Asset))) : nullptr;
				if (Texture) { Three.Emplace(FName(FString(Scan.Layer) + Kind.Key), Texture); }
			}
			// (Never parts of two scans together.)
			if (Three.Num() == 3) { Out.Append(Three); }
			UE_LOG(LogTemp, Display, TEXT("[country] %s %s maps=%d"), Scan.Layer, Scan.Path, Three.Num());
		}
		return Out;
	}

	// Where the last standing grass ends.
	double GrassM()
	{
		static const double Reach = []() { double M = 158.; FParse::Value(FCommandLine::Get(), TEXT("FullGrassM="), M);
			// (The field's groups go down between .62 and .97 of their end, PlanetFieldStream.cpp.)
			if (!FParse::Param(FCommandLine::Get(), TEXT("PriorFieldGrass")) && !FParse::Param(FCommandLine::Get(), TEXT("NativeGrass"))) { double End = 480.; FParse::Value(FCommandLine::Get(), TEXT("FieldEndM="), End); M = FMath::Max(M, .85 * FMath::Clamp(End, 120., 960.)); }
			 return FMath::Clamp(M, 20., 820.); }();
		return Reach;
	}

	// The land's own meshes tell the texture streamer nothing about how near their pictures are, so it kept those that no other object
	// shows at whatever was left over: litter, soil and grass without a grain at the feet. These few stay whole.
	TArray<TWeakObjectPtr<UTexture2D>>& Kept() { static TArray<TWeakObjectPtr<UTexture2D>> All; return All; }
	void KeepWhole(UMaterialInstanceDynamic* Ground)
	{
		static const bool bLoose = FParse::Param(FCommandLine::Get(), TEXT("LooseScans")); // (for comparison)
		for (const TCHAR* Layer : {TEXT("Rock"), TEXT("Stones"), TEXT("Sand"), TEXT("Plants"), TEXT("Litter"), TEXT("Soil"), TEXT("Snow")})
		{
			for (const TCHAR* Kind : {TEXT("D"), TEXT("N"), TEXT("A")})
			{
				UTexture* Any = nullptr;
				Ground->GetTextureParameterValue(FMaterialParameterInfo(FName(FString(Layer) + Kind)), Any);
				UTexture2D* Scan = Cast<UTexture2D>(Any);
				if (!Scan || Kept().Contains(Scan)) { continue; }
				Kept().Add(Scan);
				if (!bLoose) { Scan->bForceMiplevelsToBeResident = true; Scan->bIgnoreStreamingMipBias = true; }
			}
		}
	}
	void TellScans(const TCHAR* Where)
	{
		FString Line;
		for (const auto& One : Kept())
		{
			if (const UTexture2D* Scan = One.Get()) { Line += FString::Printf(TEXT(" %s %d/%d"), *Scan->GetName(), Scan->GetNumResidentMips(), Scan->GetNumMips()); }
		}
		UE_LOG(LogTemp, Display, TEXT("[country-mips] %s:%s"), Where, *Line);
	}

	// A patch that is drawn finer keeps its old pictures beside the new ones for half a second, and the material goes over from one to
	// the other: else a far slope jumps before one's eyes.
	struct FPast { UTexture* Pictures[3] = {}; float Texels = 0.f, CountryTexels = 0.f; };
	const FName PastNames[3][2] = {{TEXT("Detail"), TEXT("DetailOld")}, {TEXT("Country"), TEXT("CountryOld")}, {TEXT("Layers"), TEXT("LayersOld")}};
	struct FFading { TWeakObjectPtr<UMaterialInstanceDynamic> Ground; double From = 0.; };
	TArray<FFading>& Fading() { static TArray<FFading> All; return All; }
	FPast PastOf(const UMaterialInterface* Any)
	{
		FPast Past;
		const UMaterialInstanceDynamic* Ground = Cast<UMaterialInstanceDynamic>(Any);
		static const bool bJump = FParse::Param(FCommandLine::Get(), TEXT("PriorPictureJump"));
		if (!Ground || bJump) { return Past; }
		for (int32 K = 0; K < 3; ++K)
		{
			UTexture* Old = nullptr;
			if (!Ground->GetTextureParameterValue(FMaterialParameterInfo(PastNames[K][1]), Old) || !Ground->GetTextureParameterValue(FMaterialParameterInfo(PastNames[K][0]), Past.Pictures[K])) { return FPast(); } // (an older material)
		}
		Ground->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Texels")), Past.Texels);
		Ground->GetScalarParameterValue(FMaterialParameterInfo(TEXT("CountryTexels")), Past.CountryTexels);
		return Past;
	}
	void GoOver(UMaterialInstanceDynamic* Ground, const FPast& Past, const FLinearColor& Window = FLinearColor(0.f, 0.f, 1.f))
	{
		if (!Ground || !Past.Pictures[0] || !Past.Pictures[1] || !Past.Pictures[2]) { return; }
		for (int32 K = 0; K < 3; ++K) { Ground->SetTextureParameterValue(PastNames[K][1], Past.Pictures[K]); }
		Ground->SetScalarParameterValue(TEXT("TexelsOld"), Past.Texels);
		Ground->SetScalarParameterValue(TEXT("CountryTexelsOld"), Past.CountryTexels);
		Ground->SetVectorParameterValue(TEXT("OldWindow"), Window);
		Ground->SetScalarParameterValue(TEXT("Blend"), 0.f);
		Fading().RemoveAll([Ground](const FFading& One) { return One.Ground == Ground; });
		Fading().Add({Ground, FPlatformTime::Seconds()});
	}
	// Where one large patch gives way to finer ones, each of them begins with its part of the large one's pictures: whole rock faces
	// changed their pattern between two frames, the most seen jump in a fast flight. (-PriorSplits: at once, as before)
	void FromLarger(UProceduralMeshComponent* Fine, const planet::NodeId& Node, const UProceduralMeshComponent* Large, const planet::NodeId& Over)
	{
		UMaterialInstanceDynamic* Ground = Fine ? Cast<UMaterialInstanceDynamic>(Fine->GetMaterial(0)) : nullptr;
		FLinearColor Any;
		if (!Ground || !Large || !Ground->GetVectorParameterValue(FMaterialParameterInfo(TEXT("OldWindow")), Any)) { return; } // (an older material)
		const int32 Steps = int32(Node.level) - int32(Over.level);
		if (Steps <= 0 || Steps > 16 || Node.face != Over.face || (Node.x >> Steps) != Over.x || (Node.y >> Steps) != Over.y) { return; }
		const uint32 Many = 1u << Steps;
		GoOver(Ground, PastOf(Large->GetMaterial(0)), FLinearColor(float(Node.x & (Many - 1u)) / Many, float(Node.y & (Many - 1u)) / Many, 1.f / Many));
	}
	void StepFading()
	{
		const double Now = FPlatformTime::Seconds();
		for (int32 I = Fading().Num() - 1; I >= 0; --I)
		{
			UMaterialInstanceDynamic* Ground = Fading()[I].Ground.Get();
			const float Share = static_cast<float>(FMath::Clamp((Now - Fading()[I].From) / .5, 0., 1.));
			if (Ground) { Ground->SetScalarParameterValue(TEXT("Blend"), FMath::SmoothStep(0.f, 1.f, Share)); }
			if (Ground && Share >= 1.f)
			{
				// (The old ones are let go.)
				for (const auto& Name : PastNames) { UTexture* New = nullptr; if (Ground->GetTextureParameterValue(FMaterialParameterInfo(Name[0]), New) && New) { Ground->SetTextureParameterValue(Name[1], New); } }
			}
			if (!Ground || Share >= 1.f) { Fading().RemoveAtSwap(I); }
		}
	}

	// The far view (-WholeView): the ground shows the wood wherever no trees stand yet, and takes it away as they arrive.
	bool WholeView()
	{
		static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("WholeView"));
		return bOn;
	}
	// In the open country the land itself says where trees and bushes grow, and the ground is coloured to match. The older map of biomes
	// (planet_biomes.json) only says which kinds; it struck out a fifth of Arden's wood. Round settlements it is still obeyed. (-PriorWoodMap = everywhere)
	bool LandDecides(const planet::TerrainModel& Terrain, const planet::Vec3d& Dir)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorWoodMap"));
		return !bPrior && Terrain.nature() && Terrain.lifeAt(Dir) >= 1.;
	}
	// Which cells of the wood stand, one point to a cell, 64 x 64 of them laid over each face again and again: far wider than trees reach.
	struct FStanding
	{
		static constexpr int32 Side = 64;
		TStrongObjectPtr<UTexture2D> Map;
		TStaticArray<float, Side * Side> Share{InPlace, 0.f};
		double Last = 0.;
		static int32 At(const planet::NodeId& Cell) { return ((int32(Cell.x) + Cell.face * 11) & (Side - 1)) + Side * (int32(Cell.y) & (Side - 1)); }
	};
	static FStanding& StandingOf(const void* World)
	{
		static TMap<const void*, TUniquePtr<FStanding>> All;
		TUniquePtr<FStanding>& One = All.FindOrAdd(World);
		if (!One)
		{
			One = MakeUnique<FStanding>();
			UTexture2D* Map = UTexture2D::CreateTransient(FStanding::Side, FStanding::Side, PF_G8);
			Map->SRGB = false;
			Map->Filter = TF_Nearest;
			Map->NeverStream = true;
			void* Bytes = Map->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
			FMemory::Memzero(Bytes, FStanding::Side * FStanding::Side);
			Map->GetPlatformData()->Mips[0].BulkData.Unlock();
			Map->UpdateResource();
			One->Map.Reset(Map);
		}
		return *One;
	}
	template <typename FCells> void StepStanding(const void* World, const FCells& Cells, const TFunctionRef<void(TBitArray<>&)>& More)
	{
		if (!WholeView()) { return; }
		FStanding& Here = StandingOf(World);
		const double Now = FPlatformTime::Seconds();
		const float Step = float(FMath::Clamp(Now - Here.Last, 0., .1) / .5);
		Here.Last = Now;
		TBitArray<> Stands(false, FStanding::Side * FStanding::Side);
		// (A patch that is hidden while its land is wrong does not stand: its wood is painted for so long.)
		const auto Shows = [](const auto& Parts) { for (const auto& Part : Parts) { if (Part && !Part->IsVisible()) { return false; } } return true; };
		for (const auto& Cell : Cells) { if (Shows(Cell.Value)) { Stands[FStanding::At(planet::unpackNodeId(Cell.Key))] = true; } }
		More(Stands);
		bool bChanged = false;
		for (int32 I = 0; I < FStanding::Side * FStanding::Side; ++I)
		{
			const float To = Stands[I] ? 1.f : 0.f;
			if (Here.Share[I] != To) { Here.Share[I] = FMath::FInterpConstantTo(Here.Share[I], To, 1.f, Step); bChanged = true; }
		}
		if (!bChanged) { return; }
		uint8* Bytes = static_cast<uint8*>(FMemory::Malloc(FStanding::Side * FStanding::Side));
		for (int32 I = 0; I < FStanding::Side * FStanding::Side; ++I) { Bytes[I] = uint8(FMath::RoundToInt32(FMath::SmoothStep(0.f, 1.f, Here.Share[I]) * 255.f)); }
		FUpdateTextureRegion2D* Whole = new FUpdateTextureRegion2D(0, 0, 0, 0, FStanding::Side, FStanding::Side);
		Here.Map->UpdateTextureRegions(0, 1, Whole, FStanding::Side, 1, Bytes, [](uint8* Data, const FUpdateTextureRegion2D* Region) { FMemory::Free(Data); delete Region; });
	}
	void BindStanding(UMaterialInstanceDynamic* Ground, const void* World, const int32 Level, const planet::NodeId& Node)
	{
		if (!WholeView()) { return; }
		Ground->SetScalarParameterValue(TEXT("StandOn"), 1.f);
		if (Level <= 0) { return; } // (a world without trees)
		const FStanding& Here = StandingOf(World);
		const planet::NodeBounds Box = planet::nodeBounds(Node);
		const double Across = double(uint64(1) << Level) / FStanding::Side;
		Ground->SetTextureParameterValue(TEXT("Standing"), Here.Map.Get());
		Ground->SetVectorParameterValue(TEXT("StandGrid"), FLinearColor(float(FMath::Frac((Box.u0 + 1.) * .5 * Across + Node.face * 11. / FStanding::Side)),
			float(FMath::Frac((Box.v0 + 1.) * .5 * Across)), float(Box.size * .5 * Across), 0.f));
	}

	// The same for the pages of real grass, 128 x 128 of them (3 km). (-PaintUntilGrass; not seen in the game yet.)
	bool PaintsUntilGrass() { static const bool bOn = PlanetUnreal::Bundled(TEXT("PaintUntilGrass")); return bOn; }
	struct FBlades
	{
		static constexpr int32 Side = 128;
		TStrongObjectPtr<UTexture2D> Map;
		TArray<float> Share;
		double Last = 0.;
		static int32 At(const planet::NodeId& Page) { return ((int32(Page.x) + Page.face * 11) & (Side - 1)) + Side * (int32(Page.y) & (Side - 1)); }
	};
	static FBlades& BladesOf(const void* World)
	{
		static TMap<const void*, TUniquePtr<FBlades>> All;
		TUniquePtr<FBlades>& One = All.FindOrAdd(World);
		if (!One)
		{
			One = MakeUnique<FBlades>();
			One->Share.Init(1.f, FBlades::Side * FBlades::Side); // (all is well until something is known to be missing)
			UTexture2D* Map = UTexture2D::CreateTransient(FBlades::Side, FBlades::Side, PF_G8);
			Map->SRGB = false;
			Map->Filter = TF_Nearest;
			Map->NeverStream = true;
			FMemory::Memset(Map->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE), 255, FBlades::Side * FBlades::Side);
			Map->GetPlatformData()->Mips[0].BulkData.Unlock();
			Map->UpdateResource();
			One->Map.Reset(Map);
		}
		return *One;
	}
	// Mark: sets the pages that stand. bNone: no field is laid at all (another way of drawing grass), so none is missing.
	void StepBlades(const void* World, const bool bNone, const TFunctionRef<void(TBitArray<>&)>& Mark)
	{
		if (!PaintsUntilGrass()) { return; }
		FBlades& Here = BladesOf(World);
		const double Now = FPlatformTime::Seconds();
		const float Step = float(FMath::Clamp(Now - Here.Last, 0., .1) / .3);
		Here.Last = Now;
		constexpr int32 All = FBlades::Side * FBlades::Side;
		TBitArray<> Stands(bNone, All);
		if (!bNone) { Mark(Stands); }
		bool bChanged = false;
		for (int32 I = 0; I < All; ++I)
		{
			// (Gone at once: a page only goes with its ground or far behind the last blade. Come gently, over the blades that now stand there.)
			const float To = Stands[I] ? FMath::Min(1.f, Here.Share[I] + Step) : 0.f;
			if (Here.Share[I] != To) { Here.Share[I] = To; bChanged = true; }
		}
		if (!bChanged) { return; }
		uint8* Bytes = static_cast<uint8*>(FMemory::Malloc(All));
		for (int32 I = 0; I < All; ++I) { Bytes[I] = uint8(FMath::RoundToInt32(Here.Share[I] * 255.f)); }
		FUpdateTextureRegion2D* Whole = new FUpdateTextureRegion2D(0, 0, 0, 0, FBlades::Side, FBlades::Side);
		Here.Map->UpdateTextureRegions(0, 1, Whole, FBlades::Side, 1, Bytes, [](uint8* Data, const FUpdateTextureRegion2D* Region) { FMemory::Free(Data); delete Region; });
	}
	void BindBlades(UMaterialInstanceDynamic* Ground, const void* World, const planet::NodeId& Node)
	{
		if (!PaintsUntilGrass()) { return; }
		const planet::NodeBounds Box = planet::nodeBounds(Node);
		const double Across = double(uint64(1) << planet::grass::pageLevel) / FBlades::Side;
		Ground->SetTextureParameterValue(TEXT("Blades"), BladesOf(World).Map.Get());
		Ground->SetVectorParameterValue(TEXT("FieldGrid"), FLinearColor(float(FMath::Frac((Box.u0 + 1.) * .5 * Across + Node.face * 11. / FBlades::Side)),
			float(FMath::Frac((Box.v0 + 1.) * .5 * Across)), float(Box.size * .5 * Across), 0.f));
	}

	void Bind(UMaterialInstanceDynamic* Ground, const FPlanetPatch& Patch, const EPlanetArchetype World, const double RadiusM, const double GrassM, const double TreesM)
	{
		Ground->SetTextureParameterValue(TEXT("Country"), Picture(Patch.CountryMips, Patch.CountrySize));
		Ground->SetTextureParameterValue(TEXT("Layers"), Picture(Patch.LayerMips, Patch.CountrySize));
		static TMap<uint8, TArray<TPair<FName, UTexture*>>> Known;
		TArray<TPair<FName, UTexture*>>* Set = Known.Find(uint8(World));
		const bool bFirst = !Set;
		if (!Set)
		{
			Set = &Known.Add(uint8(World), Scans(World));
			for (const auto& One : *Set) { One.Value->AddToRoot(); }
		}
		for (const auto& One : *Set) { Ground->SetTextureParameterValue(One.Key, One.Value); }
		if (bFirst) { KeepWhole(Ground); }
		static const bool bRunning = FParse::Param(FCommandLine::Get(), TEXT("RunningWater")); // (rain running off the slopes and pools that grow)
		Ground->SetScalarParameterValue(TEXT("Running"), bRunning ? 1.f : 0.f);
		static const bool bPriorPools = FParse::Param(FCommandLine::Get(), TEXT("PriorPools")); // (puddles on slopes and mounds, as they lay until 31 December)
		Ground->SetScalarParameterValue(TEXT("LevelPools"), bPriorPools ? 0.f : 1.f);
		static const bool bWoods = !FParse::Param(FCommandLine::Get(), TEXT("PriorWoodFloor")); // (humus, needles and moss under the trees, on whatever ground they stand)
		Ground->SetScalarParameterValue(TEXT("Humus"), bWoods ? 1.f : 0.f);
		Ground->SetScalarParameterValue(TEXT("CountryTexels"), float(Patch.CountrySize));
		Ground->SetScalarParameterValue(TEXT("Arid"), World == EPlanetArchetype::Desert ? 1.f : 0.f);
		// The scans lie along the patch grid, a whole even number of tiles of about two metres to the finest patch.
		const planet::NodeId Node = planet::unpackNodeId(Patch.Key);
		const planet::NodeBounds Box = planet::nodeBounds(Node);
		const double FaceM = RadiusM * UE_DOUBLE_HALF_PI;
		const double Tiles = 65536. * FMath::Max(2., 2. * FMath::RoundToDouble(FaceM / 65536. / 3.8)); // to a face of the cube
		const double Here = Tiles * Box.size * .5;
		Ground->SetVectorParameterValue(TEXT("Grid"), FLinearColor(float(FMath::RoundToDouble((Box.u0 + 1.) * .5 * Tiles)), float(FMath::RoundToDouble((Box.v0 + 1.) * .5 * Tiles)), float(Here), 0.f));
		Ground->SetScalarParameterValue(TEXT("TileM"), float(FaceM / Tiles));
		Ground->SetScalarParameterValue(TEXT("GridW"), float(Patch.OriginCm.Size() * .01 - RadiusM));
		const planet::Vec3d Mid = planet::nodeCenterDirection(Node);
		const double Mu = Box.u0 + Box.size * .5, Mv = Box.v0 + Box.size * .5, Step = Box.size * .25;
		const auto Along = [&](const planet::Vec3d& To) { const planet::Vec3d D = To - Mid; return PlanetUnreal::Direction(planet::normalized(D - Mid * planet::dot(D, Mid))); };
		Ground->SetVectorParameterValue(TEXT("AxisU"), FLinearColor(Along(planet::faceUvToDirection(Node.face, Mu + Step, Mv))));
		Ground->SetVectorParameterValue(TEXT("AxisV"), FLinearColor(Along(planet::faceUvToDirection(Node.face, Mu, Mv + Step))));
		// (-FarEarly: the painted wood stands whole where the first trees go, not where the last one ends. Not judged yet.)
		static const float Early = FParse::Param(FCommandLine::Get(), TEXT("FarEarly")) ? .76f : 0.f;
		Ground->SetVectorParameterValue(TEXT("Reach"), FLinearColor(float(GrassM), float(TreesM), Early));
		// (The open country behind the last blade: how light it begins there and how far its tufts stand out, measured against the drawn grass by
		// Tools/planet_lab/field_paint.py. Goes with the grain below. -PriorFarField: neither, as before; -FieldTone=light,depth: other values.)
		static const FLinearColor Tone = []()
		{
			FString Text; TArray<FString> Parts;
			const float Dry = FParse::Param(FCommandLine::Get(), TEXT("DrySoil")) ? 1.f : 0.f; // (straw, small stones and ragged crusts between the plants of dry land)
			if (FParse::Value(FCommandLine::Get(), TEXT("FieldTone="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 2) { return FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), Dry); }
			if (FParse::Param(FCommandLine::Get(), TEXT("FieldLook"))) { return FLinearColor(.35f, 1.f, Dry); }
			return FParse::Param(FCommandLine::Get(), TEXT("PriorFarField")) ? FLinearColor(0.f, 0.f, Dry) : FLinearColor(.41f, .60f, Dry);
		}();
		Ground->SetVectorParameterValue(TEXT("FieldTone"), Tone);
		// The painted wood past the last tree, seen from above and seen flat, and its grain: measured against real trees at the same points, 25 December.
		// (-FarPaint=r,g,b,grain and -FarPaintFlat=r,g,b: other values. -PriorFarPaint: greyer and smooth, as before)
		static const TPair<FLinearColor, FLinearColor> Paint = []()
		{
			TPair<FLinearColor, FLinearColor> V(FLinearColor(1.19f, 2.02f, 2.75f, 1.f), FLinearColor(1.5f, 2.25f, 3.12f, 0.f));
			FString Text; TArray<FString> Parts;
			if (FParse::Param(FCommandLine::Get(), TEXT("PriorFarPaint"))) { return TPair<FLinearColor, FLinearColor>(FLinearColor(1.f, 1.f, 1.f, 0.f), FLinearColor(1.f, 1.f, 1.f, 0.f)); }
			if (FParse::Value(FCommandLine::Get(), TEXT("-FarPaint="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 4)
			{
				V.Key = FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2]), FCString::Atof(*Parts[3])); V.Value = V.Key;
			}
			if (FParse::Value(FCommandLine::Get(), TEXT("-FarPaintFlat="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 3) { V.Value = FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2])); }
			return V;
		}();
		Ground->SetVectorParameterValue(TEXT("FarTone"), Paint.Key);
		Ground->SetVectorParameterValue(TEXT("FarFlat"), Paint.Value);
		// (-NearTone=r,g,b,round: single painted crowns nearer than some three kilometres, before their trees stand. Off until measured and seen; the far wood keeps its tone.)
		static const FLinearColor Near = []()
		{
			FString Text; TArray<FString> Parts;
			if (FParse::Value(FCommandLine::Get(), TEXT("-NearTone="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 4) { return FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2]), FCString::Atof(*Parts[3])); }
			return FLinearColor(0.f, 0.f, 0.f, 1.f);
		}();
		Ground->SetVectorParameterValue(TEXT("NearTone"), Near);
		Ground->SetScalarParameterValue(TEXT("NearRound"), Near.A);
		// (-NeedleTone: painted conifers in the olive of the planted ones; -NeedleTone=r,g,b: other values. Seen on 31 December from 300 and 1,500 m, and c21high unchanged: on; -PriorNeedleTone: as before.)
		static const FLinearColor Needle = []()
		{
			FString Text; TArray<FString> Parts;
			if (FParse::Value(FCommandLine::Get(), TEXT("-NeedleTone="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 3) { return FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2])); }
			return !FParse::Param(FCommandLine::Get(), TEXT("PriorNeedleTone")) ? FLinearColor(1.12f, .83f, 1.02f) : FLinearColor(1.f, 1.f, 1.f);
		}();
		Ground->SetVectorParameterValue(TEXT("NeedleTone"), Needle);
		// (-RockFace: steep bare rock on a living world has clefts, broken ledges and joints; -RockFace=form,dark,green: other strengths. A dry world has its own cliffs. Until seen.)
		static const FLinearColor RockFace = []()
		{
			FString Text; TArray<FString> Parts;
			if (FParse::Value(FCommandLine::Get(), TEXT("-RockFace="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 3) { return FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2])); }
			return FParse::Param(FCommandLine::Get(), TEXT("RockFace")) ? FLinearColor(.55f, .45f, .6f) : FLinearColor(0.f, 0.f, 0.f);
		}();
		Ground->SetVectorParameterValue(TEXT("RockFace"), World != EPlanetArchetype::Desert ? RockFace : FLinearColor(0.f, 0.f, 0.f));
		// (-SandBeds: the wind's ripples on open sand from the feet to the next dune, Tools/planet/sand_beds.hlsl; -SandBeds=form,tone: other strengths. Until seen.)
		static const FLinearColor SandBeds = []()
		{
			FString Text; TArray<FString> Parts;
			if (FParse::Value(FCommandLine::Get(), TEXT("-SandBeds="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 2) { return FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), 0.f); }
			return FParse::Param(FCommandLine::Get(), TEXT("SandBeds")) ? FLinearColor(1.f, .10f, 0.f) : FLinearColor(0.f, 0.f, 0.f);
		}();
		Ground->SetVectorParameterValue(TEXT("SandBeds"), World == EPlanetArchetype::Desert ? SandBeds : FLinearColor(0.f, 0.f, 0.f));
		// (-ClosedWoods: from near too a painted wood is as closed and as dark as the planted one. Until judged by itself.)
		// (-StoodWoods, with it: painted crowns that stand, lit and shaded each by itself, Tools/planet/stood_crowns.hlsl. Not seen in the game yet.)
		static const float Closed = !PlanetUnreal::Bundled(TEXT("ClosedWoods")) ? 0.f : FParse::Param(FCommandLine::Get(), TEXT("StoodWoods")) ? 2.f : FParse::Param(FCommandLine::Get(), TEXT("PriorPaintedAges")) ? 1.f : 1.25f; // (over 1.1: young wood is dense too, seen aslant)
		Ground->SetScalarParameterValue(TEXT("ClosedWoods"), Closed);
		// (-FarShape: the painted crowns stand up, and leave the rivers and their banks open. Until judged by itself.)
		// (Its third part: ripples, pools and torn weed on tidal flats, with -TrueShores.)
		static const float Tides = FParse::Param(FCommandLine::Get(), TEXT("TrueShores")) ? 1.f : 0.f;
		static const FLinearColor Shape = FParse::Param(FCommandLine::Get(), TEXT("FarShape")) ? FLinearColor(1.f, 2.5f, Tides) : FLinearColor(0.f, 0.f, Tides);
		Ground->SetVectorParameterValue(TEXT("FarShape"), Shape);
		// (-FarMix=fine,wide,cut: shares of its fine and its wide grain, and how much finer than a point of the screen a size may be. 1,1,1 is the game.)
		static const FLinearColor Mix = []()
		{
			FString Text; TArray<FString> Parts;
			if (FParse::Value(FCommandLine::Get(), TEXT("-FarMix="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 3) { return FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FMath::Max(.1f, FCString::Atof(*Parts[2]))); }
			return FLinearColor(1.f, 1.f, 1.f);
		}();
		Ground->SetVectorParameterValue(TEXT("FarMix"), Mix);
		// (-FarTufts=from,to: past the drawn blades single tufts in the paint, Tools/planet/far_tufts.hlsl. Off until filmed. The two colours, foot and
		// top of a blade, only matter by how far they lie apart. -FarTuftColours=r,g,b,r,g,b)
		static const TTuple<FLinearColor, FLinearColor, FLinearColor> Tufts = []()
		{
			TTuple<FLinearColor, FLinearColor, FLinearColor> V(FLinearColor(0.f, 0.f, 0.f), FLinearColor(.05f, .055f, .02f), FLinearColor(.21f, .20f, .08f));
			FString Text; TArray<FString> Parts;
			if (FParse::Value(FCommandLine::Get(), TEXT("-FarTufts="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 2) { V.Get<0>() = FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), .44f); }
			if (FParse::Value(FCommandLine::Get(), TEXT("-FarTuftColours="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) == 6)
			{
				V.Get<1>() = FLinearColor(FCString::Atof(*Parts[0]), FCString::Atof(*Parts[1]), FCString::Atof(*Parts[2])); V.Get<2>() = FLinearColor(FCString::Atof(*Parts[3]), FCString::Atof(*Parts[4]), FCString::Atof(*Parts[5]));
			}
			return V;
		}();
		Ground->SetVectorParameterValue(TEXT("FarTuft"), Tufts.Get<0>()); Ground->SetVectorParameterValue(TEXT("TuftLow"), Tufts.Get<1>()); Ground->SetVectorParameterValue(TEXT("TuftHigh"), Tufts.Get<2>());
		// (-FieldGrain=spread,size: the speckle of the drawn grass goes on in the paint behind it, Tools/planet/field_grain.hlsl. -PriorFarField: smooth, as before. -GrainHue=red,blue,share: the colour
		// of that grass against its green, and how far the paint takes it on; .885,1.02,1 with the grain, unless said.)
		static FLinearColor FieldLight(0.f, 0.f, 0.f); // (-FieldLight=level,upright,through: the far meadow lit as upright blades, not as a floor; measured on the drawn grass with ground/lightfit.py. Not seen in the game yet)
		static const TPair<FLinearColor, FLinearColor> Grain = []()
		{
			auto Three = [](const TCHAR* Name, FLinearColor Or)
			{
				FString Text; TArray<FString> Parts;
				if (FParse::Value(FCommandLine::Get(), Name, Text, false)) { Text.ParseIntoArray(Parts, TEXT(",")); for (int32 k = 0; k < FMath::Min(Parts.Num(), 3); ++k) { Or.Component(k) = FCString::Atof(*Parts[k]); } }
				return Or;
			};
			float End = 480.f; FParse::Value(FCommandLine::Get(), TEXT("-FieldEndM="), End);
			FLinearColor V = Three(TEXT("-FieldGrain="), FLinearColor(FParse::Param(FCommandLine::Get(), TEXT("PriorFarField")) ? 0.f : .80f, .75f, End)); V.B = End;
			FieldLight = Three(TEXT("-FieldLight="), FLinearColor(0.f, 0.f, 0.f));
			return TPair<FLinearColor, FLinearColor>(V, Three(TEXT("-GrainHue="), FLinearColor(.885f, 1.02f, 1.f)));
		}();
		Ground->SetVectorParameterValue(TEXT("FieldGrain"), Grain.Key); Ground->SetVectorParameterValue(TEXT("GrainHue"), Grain.Value); Ground->SetVectorParameterValue(TEXT("FieldLight"), FieldLight);
		static const float Frays = []() { float V = 0.f; FParse::Value(FCommandLine::Get(), TEXT("-SnowFray="), V); return FMath::Clamp(V, 0.f, 1.5f); }(); // (country_ground.hlsl; until seen)
		static const float WallWays = FParse::Param(FCommandLine::Get(), TEXT("WallWays")) || FParse::Param(FCommandLine::Get(), TEXT("RockFace")) ? 1.f : 0.f; // (rock laid from four sides, not two: a face that looks at a corner of the grid had its scan drawn out to nearly twice its length, aslant; until seen)
		static const FLinearColor CrownLight = []() { FString V; TArray<FString> N; FParse::Value(FCommandLine::Get(), TEXT("-CrownLight="), V, false); V.ParseIntoArray(N, TEXT(",")); return N.Num() == 3 ? FLinearColor(FCString::Atof(*N[0]), FCString::Atof(*N[1]), FCString::Atof(*N[2])) : FLinearColor(0.f, 0.f, 0.f); }(); // (until seen)
		Ground->SetVectorParameterValue(TEXT("CrownLight"), CrownLight);
		Ground->SetVectorParameterValue(TEXT("Cures"), FLinearColor(Frays, WallWays, FParse::Param(FCommandLine::Get(), TEXT("SnowWoods")) ? 1.f : 0.f));
		Ground->SetScalarParameterValue(TEXT("FarGrain"), Paint.Key.A);
		static const float Floor = []() { float V = PlanetUnreal::Bundled(TEXT("FloorGrain")) ? .8f : 0.f; FParse::Value(FCommandLine::Get(), TEXT("-FloorGrain="), V); return FMath::Clamp(V, 0.f, 1.5f); }(); // (until seen)
		Ground->SetScalarParameterValue(TEXT("FloorGrain"), Floor);
	}
}
