#include "PlanetActor.h"
#include "PlanetSizes.h"
#include "PlanetBundle.h"
#include <algorithm>
#include "Async/ParallelFor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Scalability.h"
#include "Misc/PackageName.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Components/MeshComponent.h"
#include "UObject/UObjectHash.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "TextureResource.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "PixelFormat.h"
#include "PlanetBiomeRuntime.h"
#include "SpaceCloudscape.h"
#include "PlanetChunkMesh.h"
#include "PlanetCliff.h"
#include "PlanetGrassPages.h"
#include "PlanetCrags.h"
#include "PlanetCubeSphere.h"
#include "PlanetDesertGrowth.h"
#include "PlanetNoise.h"
#include "PlanetOutlook.h"
#include "PlanetPreview.h"
#include "PlanetTracks.h"
#include "PlanetQuadtree.h"
#include "PlanetScatter.h"
#include "PlanetIslandCanopy.h"
#include "PlanetForest.h"
#include "PlanetMeadow.h"
#include "PlanetMeadowGrid.h"
#include "PlanetGrove.h"
#include "PlanetPavement.h"
#include "PlanetSurfaceScans.h"
#include "PlanetRushes.h"
#include "PlanetWoodland.h"
#include "PlanetStamps.h"
#include "PlanetStands.h"
#include "PlanetSurface.h"
#include "PlanetUndergrowth.h"
#include "PlanetTreeProfile.h"
#include "PlanetUnreal.h"
#include "Engine/World.h"
#include "ProceduralMeshComponent.h"
#include "Tasks/Task.h"
#include "SpaceDailyRain.h"
#include "SpaceMeridianEdge.h"
#include <initializer_list>
#include <memory>
#include <string>
#include <unordered_map>
#if PLATFORM_LINUX
#include <sys/resource.h>
#endif

// Where the time goes when land is loaded: added up by the workers, read by the film of views.
namespace LoadCosts
{
	// (Queued: from the hand-over to the first line of the job. Core: what the processor really gave the jobs. Landing: made, waiting
	// to be uploaded. Showing: uploaded, waiting for the others of its exchange.)
	enum { Mesh, Slopes, Colours, Rest, Plants, Uploads, WorstUpload, Queued, Core, Landing, Showing, Kinds };
	static std::atomic<int64> Us[Kinds], Patches, Cells;
	static int64 Now() { return static_cast<int64>(FPlatformTime::Seconds() * 1.0e6); }
	static int64 CoreNow()
	{
#if PLATFORM_LINUX
		timespec T;
		return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &T) == 0 ? int64(T.tv_sec) * 1000000 + T.tv_nsec / 1000 : 0;
#else
		return 0;
#endif
	}
}

// What the squares of trees near the eye wait for (PlanetSeats.inl, TellWoodTimes): microseconds, added up by the workers.
namespace WoodTimes { static std::atomic<int64> LandUs, TreesUs, RestUs, Squares, MadeUs, QueueUs, Shown, WaitedUs; static double TreesShowS, PlantsShowS; }

namespace
{
	const TCHAR* TerrainMaterialPath = TEXT("/Game/Planet/M_PlanetGround.M_PlanetGround");
	const TCHAR* SeaMaterialPath = TEXT("/Game/Planet/M_Sea.M_Sea");
	const TCHAR* RockMaterialPath = TEXT("/Game/Space/M_Rock.M_Rock");
	const TCHAR* CliffMaterialPath = TEXT("/Game/Planet/Cliffs/M_CliffRock.M_CliffRock");
	const TCHAR* TreeMaterialPath = TEXT("/Game/Planet/M_TreePreview.M_TreePreview");

	// Fallback tree when the scanned ones are missing: the engine's unit cone, 100 cm tall and
	// 100 cm across, centred on its middle.
	const TCHAR* ConeMeshPath = TEXT("/Engine/BasicShapes/Cone.Cone");
	// Megascans folders are scanned FIRST so any Megascans foliage/rocks placed under
	// /Game/Megascans/ automatically augment or supersede Poly Haven meshes without colliding
	// with Tools/unreal/build_content.py's /Game/Planet cleanup.
	const TCHAR* MegascansTreeFolder = TEXT("/Game/Megascans/Trees");
	const TCHAR* MegascansCoverFolder = TEXT("/Game/Megascans/Cover");
	const TCHAR* MegascansFoliageFolder = TEXT("/Game/Megascans/Foliage");
	const TCHAR* MegascansRocksFolder = TEXT("/Game/Megascans/Rocks");
	const TCHAR* MegascansFabFolder = TEXT("/Game/Fab/Megascans");
	// Every static mesh named SM_* in these folders is a tree, ground cover, or sculpted cliff formation
	// (made by Tools/unreal/build_content.py).
	const TCHAR* TreeFolder = TEXT("/Game/Planet/Trees");
	const TCHAR* DesertFolder = TEXT("/Game/Planet/Desert"); // the dry worlds' plants, dead wood and stones, whole scans (import_desert_growth.py)
	// -DesertGrowth: they stand in groups (PlanetDesertGrowth.h). All of them or none: one missing would shift the numbers of the others.
	bool DesertGrowth()
	{
		static const bool bOn = []
		{
			if (!FParse::Param(FCommandLine::Get(), TEXT("DesertGrowth"))) { return false; }
			for (const planet::DesertPiece& Piece : planet::desertPieces())
			{
				const FString Package = FString::Printf(TEXT("%s/SM_%s"), DesertFolder, UTF8_TO_TCHAR(Piece.mesh));
				if (!FPackageName::DoesPackageExist(Package)) { UE_LOG(LogTemp, Error, TEXT("[nature] desert growth MISSING, none of it stands: %s"), *Package); return false; }
			}
			UE_LOG(LogTemp, Display, TEXT("[desert] whole scans in groups"));
			return true;
		}();
		return bOn;
	}
	const TCHAR* WildFolder = TEXT("/Game/Planet/Wild"); // plants of the open country, Nanite assemblies (import_country_trees.py)
	const TCHAR* CoverFolder = TEXT("/Game/Planet/Cover");
	const TCHAR* CliffFolder = TEXT("/Game/Planet/Cliffs");

	// Legacy mesh fallback only. Native Nanite plants have no draw cutoff.
	constexpr int32 TreeFadeStartCm = 180000;
	constexpr int32 TreeFadeEndCm = 240000;

	// Continuous keeps every tuft as a separate transform. Rooted uses the
	// same scans, grouping 50 neighbouring tufts in each Nanite mesh.
	enum class EFieldCover : int32 { Baseline, Stands, Dense, Continuous, Rooted, Meadow };
	EFieldCover FieldCover()
	{
		static const auto Mode = []()
		{
			int32 Requested = int32(EFieldCover::Continuous);
			FParse::Value(FCommandLine::Get(), TEXT("FieldCover="), Requested);
			return static_cast<EFieldCover>(FMath::Clamp(Requested, 0, 5));
		}();
		return Mode;
	}

	double MeadowRangeM()
	{
		static const double Range = []()
		{
			float Radius = 88.f;
			FParse::Value(FCommandLine::Get(), TEXT("FullGrassM="), Radius);
			return FMath::Clamp(double(Radius), 48., 400.);
		}();
		return Range;
	}

	bool FullFrameGrass()
	{
		static const bool bRequested = FParse::Param(FCommandLine::Get(), TEXT("AutoQA"))
			&& (FParse::Param(FCommandLine::Get(), TEXT("FullFrameGrass")) || FParse::Param(FCommandLine::Get(), TEXT("FieldControl")))
			&& FieldCover() == EFieldCover::Continuous;
		return bRequested;
	}

	bool OpenFieldDraw()
	{
		// The cell selection is the residency budget. Nanite chooses visible
		// geometry within each resident batch. Never trim it a second time.
		static const bool bOpen=!FParse::Param(FCommandLine::Get(), TEXT("PriorNaturalCull"))
			|| FParse::Param(FCommandLine::Get(), TEXT("NoFieldDrawLimit"));
		return bOpen;
	}

	// Use an exactly representable grid for the coarse position. The shader
	// reduces rotated and rectangular repeats to fractional turns per block.
	// A separate small offset preserves sub-millimetre texels in the patch.
	constexpr double TextureSnapCm = 9600.0;

	// Runtime A/B toggle for real-Lidar spherical terrain stamps (also overridable via -NoLidarStamps).
	TAutoConsoleVariable<int32> CVarLidarStamps(
		TEXT("r.SpaceGame.LidarStamps"),
		1,
		TEXT("Enable real-Lidar spherical terrain stamps and TErosion masks (0 = procedural baseline, 1 = Lidar stamps)."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Var)
		{
			const bool bCliOff = FParse::Param(FCommandLine::Get(), TEXT("NoLidarStamps"));
			planet::setLidarStampsEnabled(!bCliOff && Var && Var->GetInt() != 0);
		}),
		ECVF_Default);

	const TCHAR* StampManifestSubpathForTerrain(const planet::EPlanetTerrainKind Kind)
	{
		switch (Kind)
		{
		case planet::EPlanetTerrainKind::Earthlike: return TEXT("Terrain/Stamps/arden/arden_stamps_manifest.json");
		case planet::EPlanetTerrainKind::Desert:    return TEXT("Terrain/Stamps/kharis/kharis_stamps_manifest.json");
		case planet::EPlanetTerrainKind::Alpine:    return TEXT("Terrain/Stamps/vesper/vesper_stamps_manifest.json");
		case planet::EPlanetTerrainKind::Volcanic:  return TEXT("Terrain/Stamps/cinder/cinder_stamps_manifest.json");
		default: return nullptr;
		}
	}

	FCriticalSection GStampBankMutex;
	TMap<uint8, std::shared_ptr<const planet::StampBank>> GStampBankCache;
}

EPlanetArchetype FPlanetVisualConfig::ArchetypeFromTerrain(const planet::EPlanetTerrainKind Kind)
{
	switch (Kind)
	{
	case planet::EPlanetTerrainKind::Moon: return EPlanetArchetype::Moon;
	case planet::EPlanetTerrainKind::Volcanic: return EPlanetArchetype::Volcanic;
	case planet::EPlanetTerrainKind::IceMoon: return EPlanetArchetype::IceMoon;
	case planet::EPlanetTerrainKind::Desert: return EPlanetArchetype::Desert;
	case planet::EPlanetTerrainKind::Alpine: return EPlanetArchetype::Alpine;
	case planet::EPlanetTerrainKind::Ocean: return EPlanetArchetype::Ocean;
	case planet::EPlanetTerrainKind::Toxic: return EPlanetArchetype::Toxic;
	default: return EPlanetArchetype::Earthlike;
	}
}

planet::TerrainParams FPlanetVisualConfig::MakeTerrainForArchetype(const EPlanetArchetype InArchetype, const double RadiusM, const uint32 Seed)
{
	switch (InArchetype)
	{
	case EPlanetArchetype::Moon: return planet::makeMoonParams(RadiusM, Seed);
	case EPlanetArchetype::Volcanic: return planet::makeCinderParams(RadiusM, Seed);
	case EPlanetArchetype::IceMoon: return planet::makeIceMoonParams(RadiusM, Seed);
	case EPlanetArchetype::Desert: return planet::makeDesertParams(RadiusM, Seed);
	case EPlanetArchetype::Alpine: return planet::makeAlpineParams(RadiusM, Seed);
	case EPlanetArchetype::Ocean: return planet::makeOceanParams(RadiusM, Seed);
	case EPlanetArchetype::Toxic: return planet::makeToxicParams(RadiusM, Seed);
	default: return planet::makeEarthlikeParams(RadiusM, Seed);
	}
}

FPlanetVisualConfig FPlanetVisualConfig::MakeVisualConfig(const EPlanetArchetype InArchetype)
{
	FPlanetVisualConfig V;
	V.Archetype = InArchetype;
	switch (InArchetype)
	{
	case EPlanetArchetype::Earthlike:
		V.bBare = false;
		V.BiomeTint = FLinearColor(1.0f, 1.0f, 1.0f, 1.f);
		V.BiomeMode = 0.0f;
		V.WetShoreStrength = 1.0f;
		V.RoughnessScale = 1.0f;
		V.bHasWater = true;
		V.WaterDeepColor = FLinearColor(0.020f, 0.078f, 0.20f, 1.f);
		V.WaterShallowColor = FLinearColor(0.06f, 0.26f, 0.32f, 1.f);
		V.Atmo.bHasAtmosphere = true;
		V.Atmo.AtmoHeightKm = 30.f;
		V.Atmo.RayleighTint = FLinearColor(0.24f, 0.56f, 1.0f, 1.f);
		V.Atmo.RayleighScale = 1.0f;
		V.Atmo.MieScale = 1.0f;
		V.Atmo.GroundAlbedo = FLinearColor(0.25f, 0.30f, 0.22f, 1.f);
		V.Atmo.bHasClouds = true;
		V.Atmo.CloudCoverage = 0.50f;
		V.Atmo.CloudDensity = 1.0f;
		V.Atmo.CloudTint = FLinearColor(1.0f, 1.0f, 1.0f, 1.f);
		V.Atmo.CloudAltKm = 4.6f;
		V.Atmo.FogDensity = 0.00011f;
		V.Atmo.FogInscatteringColor = FLinearColor(0.46f, 0.62f, 0.68f, 1.f);
		V.Atmo.FogDirectionalInscatteringColor = FLinearColor(1.0f, 0.76f, 0.42f, 1.f);
		V.Atmo.FogMaxOpacity = 0.12f;
		V.Atmo.FogStartDistanceM = 480.f;
		V.Atmo.MieAnisotropy = 0.84f;
		V.Atmo.AerialPerspectiveScale = 0.62f;
		V.SkyTint = FLinearColor(0.38f, 0.62f, 0.48f, 1.f);
		V.SkyAtmoTint = FLinearColor(0.30f, 0.60f, 1.0f, 1.f);
		V.SkyAtmoStrength = 0.85f;
		V.SkyOceanSpec = 0.65f;
		V.SkyCloudAmount = 0.50f;
		V.SkySurfaceTexture = TEXT("/Game/Space/T_Moon.T_Moon");
		break;

	case EPlanetArchetype::Moon:
		V.bBare = true;
		V.BareTint = FLinearColor(0.44f, 0.44f, 0.455f, 1.f);
		V.BareDark = 0.80f;
		V.BiomeTint = V.BareTint;
		V.BiomeMode = 0.0f;
		V.WetShoreStrength = 0.0f;
		V.RoughnessScale = 1.05f;
		V.bHasWater = false;
		V.Atmo.bHasAtmosphere = false;
		V.Atmo.bHasClouds = false;
		V.Atmo.FogDensity = 0.0f;
		V.Atmo.FogMaxOpacity = 0.0f;
		V.Atmo.AerialPerspectiveScale = 0.0f;
		V.bTintRocks = true;
		V.RockTint = FLinearColor(0.50f, 0.50f, 0.52f, 1.f);
		V.RockDesaturate = 0.92f;
		V.RockRoughness = 0.92f;
		V.SkyTint = FLinearColor(0.62f, 0.61f, 0.60f, 1.f);
		V.SkyAtmoTint = FLinearColor(0.60f, 0.60f, 0.62f, 1.f);
		V.SkyAtmoStrength = 0.0f;
		V.SkyOceanSpec = 0.0f;
		V.SkyCloudAmount = 0.0f;
		V.SkySurfaceTexture = TEXT("/Game/Space/T_Moon.T_Moon");
		break;

	case EPlanetArchetype::Volcanic:
		V.bBare = true;
		V.BareTint = FLinearColor(0.34f, 0.15f, 0.075f, 1.f);
		V.BareDark = 0.16f;
		V.BiomeTint = FLinearColor(0.95f, 0.36f, 0.12f, 1.f);
		V.BiomeMode = 4.0f;
		V.LavaLevelM = 1050.f;
		V.LavaGlow = 1.85f;
		V.WetShoreStrength = 0.0f;
		V.RoughnessScale = 0.90f;
		V.bHasWater = false;
		V.bLavaOcean = false;
		V.Atmo.bHasAtmosphere = true;
		V.Atmo.AtmoHeightKm = 18.f;
		V.Atmo.RayleighTint = FLinearColor(0.85f, 0.32f, 0.12f, 1.f);
		V.Atmo.RayleighScale = 0.35f;
		V.Atmo.MieScale = 1.60f;
		V.Atmo.GroundAlbedo = FLinearColor(0.14f, 0.07f, 0.04f, 1.f);
		V.Atmo.bHasClouds = FParse::Param(FCommandLine::Get(), TEXT("WorldAirs")); // clouds of ash, see SpaceCloudscape.cpp
		V.Atmo.CloudTint = FLinearColor(0.11f, 0.075f, 0.058f, 1.f);
		V.Atmo.FogDensity = 0.00072f;
		V.Atmo.FogInscatteringColor = FLinearColor(0.42f, 0.20f, 0.12f, 1.f);
		V.Atmo.FogDirectionalInscatteringColor = FLinearColor(1.0f, 0.52f, 0.22f, 1.f);
		V.Atmo.FogMaxOpacity = 0.40f;
		V.Atmo.FogStartDistanceM = 180.f;
		V.Atmo.MieAnisotropy = 0.78f;
		V.Atmo.AerialPerspectiveScale = 1.25f;
		V.bTintRocks = true;
		V.RockTint = FLinearColor(0.14f, 0.125f, 0.125f, 1.f);
		V.RockDesaturate = 0.88f;
		V.RockRoughness = 0.65f;
		V.SkyTint = FLinearColor(0.55f, 0.36f, 0.27f, 1.f);
		V.SkyAtmoTint = FLinearColor(0.95f, 0.35f, 0.12f, 1.f);
		V.SkyAtmoStrength = 0.35f;
		V.SkyOceanSpec = 0.0f;
		V.SkyCloudAmount = 0.0f;
		V.SkySurfaceTexture = TEXT("/Game/Space/T_Cinder.T_Cinder");
		break;

	case EPlanetArchetype::IceMoon:
		V.bBare = true;
		V.BareTint = FLinearColor(0.46f, 0.53f, 0.64f, 1.f);
		V.BareDark = 0.50f;
		V.BiomeTint = FLinearColor(0.76f, 0.88f, 1.0f, 1.f);
		V.BiomeMode = 5.0f;
		V.WetShoreStrength = 0.0f;
		V.RoughnessScale = 0.58f;
		V.bHasWater = false;
		V.Atmo.bHasAtmosphere = false;
		V.Atmo.bHasClouds = false;
		V.Atmo.FogDensity = 0.0f;
		V.Atmo.FogMaxOpacity = 0.0f;
		V.Atmo.AerialPerspectiveScale = 0.0f;
		V.bTintRocks = true;
		V.RockTint = FLinearColor(0.80f, 0.92f, 1.06f, 1.f);
		V.RockDesaturate = 0.80f;
		V.RockRoughness = 0.34f;
		V.SkyTint = FLinearColor(0.82f, 0.90f, 1.0f, 1.f);
		V.SkyAtmoTint = FLinearColor(0.62f, 0.82f, 1.0f, 1.f);
		V.SkyAtmoStrength = 0.18f;
		V.SkyOceanSpec = 0.25f;
		V.SkyCloudAmount = 0.0f;
		V.SkySurfaceTexture = TEXT("/Game/Space/T_Moon.T_Moon");
		break;

	case EPlanetArchetype::Desert:
		V.bBare = false;
		V.BareTint = FLinearColor(0.78f, 0.48f, 0.26f, 1.f);
		V.BareDark = 0.62f;
		V.BiomeTint = FLinearColor(1.04f, 0.76f, 0.42f, 1.f);
		V.BiomeMode = 1.0f;
		V.WetShoreStrength = 0.0f;
		V.RoughnessScale = 0.96f;
		V.bHasWater = false;
		V.Atmo.bHasAtmosphere = true;
		V.Atmo.AtmoHeightKm = 26.f;
		V.Atmo.RayleighTint = FLinearColor(0.92f, 0.58f, 0.28f, 1.f);
		V.Atmo.RayleighScale = 0.85f;
		V.Atmo.MieScale = 2.20f;
		V.Atmo.GroundAlbedo = FLinearColor(0.52f, 0.32f, 0.16f, 1.f);
		V.Atmo.bHasClouds = true;
		V.Atmo.CloudCoverage = 0.18f;
		V.Atmo.CloudDensity = 0.65f;
		V.Atmo.CloudTint = FLinearColor(1.0f, 0.88f, 0.72f, 1.f);
		V.Atmo.CloudAltKm = 8.5f;
		V.Atmo.FogDensity = 0.00058f;
		V.Atmo.FogInscatteringColor = FLinearColor(0.92f, 0.72f, 0.46f, 1.f);
		V.Atmo.FogDirectionalInscatteringColor = FLinearColor(1.0f, 0.82f, 0.46f, 1.f);
		V.Atmo.FogMaxOpacity = 0.36f;
		V.Atmo.FogStartDistanceM = 220.f;
		V.Atmo.MieAnisotropy = 0.84f;
		V.Atmo.AerialPerspectiveScale = 1.25f;
		V.bTintRocks = true;
		V.RockTint = FLinearColor(0.68f, 0.36f, 0.18f, 1.f);
		V.RockDesaturate = 0.25f;
		V.RockRoughness = 0.88f;
		V.SkyTint = FLinearColor(0.86f, 0.58f, 0.32f, 1.f);
		V.SkyAtmoTint = FLinearColor(0.95f, 0.64f, 0.32f, 1.f);
		V.SkyAtmoStrength = 0.68f;
		V.SkyOceanSpec = 0.0f;
		V.SkyCloudAmount = 0.18f;
		V.SkySurfaceTexture = TEXT("/Game/Space/T_Cinder.T_Cinder");
		break;

	case EPlanetArchetype::Alpine:
		V.bBare = false;
		V.BiomeTint = FLinearColor(0.86f, 0.96f, 0.92f, 1.f);
		V.BiomeMode = 2.0f;
		V.WetShoreStrength = 0.85f;
		V.RoughnessScale = 0.88f;
		V.bHasWater = true;
		V.WaterDeepColor = FLinearColor(0.012f, 0.045f, 0.11f, 1.f);
		V.WaterShallowColor = FLinearColor(0.05f, 0.22f, 0.28f, 1.f);
		V.Atmo.bHasAtmosphere = true;
		V.Atmo.AtmoHeightKm = 24.f;
		V.Atmo.RayleighTint = FLinearColor(0.20f, 0.55f, 1.0f, 1.f);
		V.Atmo.RayleighScale = 0.92f;
		V.Atmo.MieScale = 0.75f;
		V.Atmo.GroundAlbedo = FLinearColor(0.34f, 0.40f, 0.38f, 1.f);
		V.Atmo.bHasClouds = true;
		V.Atmo.CloudCoverage = 0.32f;
		V.Atmo.CloudDensity = 0.85f;
		V.Atmo.CloudTint = FLinearColor(0.95f, 0.98f, 1.0f, 1.f);
		V.Atmo.CloudAltKm = 5.5f;
		V.Atmo.FogDensity = 0.00032f;
		V.Atmo.FogInscatteringColor = FLinearColor(0.66f, 0.80f, 0.94f, 1.f);
		V.Atmo.FogDirectionalInscatteringColor = FLinearColor(1.0f, 0.88f, 0.66f, 1.f);
		V.Atmo.FogMaxOpacity = 0.26f;
		V.Atmo.FogStartDistanceM = 300.f;
		V.Atmo.MieAnisotropy = 0.82f;
		V.Atmo.AerialPerspectiveScale = 1.05f;
		V.SkyTint = FLinearColor(0.48f, 0.66f, 0.58f, 1.f);
		V.SkyAtmoTint = FLinearColor(0.30f, 0.66f, 1.0f, 1.f);
		V.SkyAtmoStrength = 0.72f;
		V.SkyOceanSpec = 0.35f;
		V.SkyCloudAmount = 0.32f;
		V.SkySurfaceTexture = TEXT("/Game/Space/T_Moon.T_Moon");
		break;

	case EPlanetArchetype::Ocean:
		V.bBare = false;
		V.BiomeTint = FLinearColor(0.88f, 1.0f, 0.94f, 1.f);
		V.BiomeMode = 3.0f;
		V.WetShoreStrength = 1.25f;
		V.RoughnessScale = 0.85f;
		V.bHasWater = true;
		V.WaterDeepColor = FLinearColor(0.015f, 0.16f, 0.34f, 1.f);
		V.WaterShallowColor = FLinearColor(0.08f, 0.72f, 0.76f, 1.f);
		V.Atmo.bHasAtmosphere = true;
		V.Atmo.AtmoHeightKm = 32.f;
		V.Atmo.RayleighTint = FLinearColor(0.16f, 0.48f, 1.0f, 1.f);
		V.Atmo.RayleighScale = 1.15f;
		V.Atmo.MieScale = 1.10f;
		V.Atmo.GroundAlbedo = FLinearColor(0.22f, 0.56f, 0.78f, 1.f);
		V.Atmo.bHasClouds = true;
		V.Atmo.CloudCoverage = 0.45f;
		V.Atmo.CloudDensity = 1.15f;
		V.Atmo.CloudTint = FLinearColor(0.98f, 0.99f, 1.0f, 1.f);
		V.Atmo.CloudAltKm = 6.0f;
		V.Atmo.FogDensity = 0.00045f;
		V.Atmo.FogInscatteringColor = FLinearColor(0.54f, 0.80f, 0.94f, 1.f);
		V.Atmo.FogDirectionalInscatteringColor = FLinearColor(1.0f, 0.88f, 0.62f, 1.f);
		V.Atmo.FogMaxOpacity = 0.30f;
		V.Atmo.FogStartDistanceM = 260.f;
		V.Atmo.MieAnisotropy = 0.82f;
		V.Atmo.AerialPerspectiveScale = 1.15f;
		V.SkyTint = FLinearColor(0.16f, 0.48f, 0.78f, 1.f);
		V.SkyAtmoTint = FLinearColor(0.22f, 0.58f, 1.0f, 1.f);
		V.SkyAtmoStrength = 0.95f;
		V.SkyOceanSpec = 0.95f;
		V.SkyCloudAmount = 0.45f;
		V.SkySurfaceTexture = TEXT("/Game/Space/T_Moon.T_Moon");
		break;

	case EPlanetArchetype::Toxic:
		V.bBare = false;
		V.BareTint = FLinearColor(0.56f, 0.60f, 0.22f, 1.f);
		V.BareDark = 0.42f;
		V.BiomeTint = FLinearColor(0.78f, 0.84f, 0.28f, 1.f);
		V.BiomeMode = 5.0f;
		V.LavaLevelM = -10000.f;
		V.LavaGlow = 0.35f;
		V.WetShoreStrength = 0.65f;
		V.RoughnessScale = 0.90f;
		V.bHasWater = true;
		V.WaterDeepColor = FLinearColor(0.12f, 0.18f, 0.03f, 1.f);
		V.WaterShallowColor = FLinearColor(0.38f, 0.48f, 0.08f, 1.f);
		V.Atmo.bHasAtmosphere = true;
		V.Atmo.AtmoHeightKm = 28.f;
		V.Atmo.RayleighTint = FLinearColor(0.68f, 0.80f, 0.22f, 1.f);
		V.Atmo.RayleighScale = 1.25f;
		V.Atmo.MieScale = 2.60f;
		V.Atmo.GroundAlbedo = FLinearColor(0.30f, 0.34f, 0.10f, 1.f);
		V.Atmo.bHasClouds = true;
		V.Atmo.CloudCoverage = 0.68f;
		V.Atmo.CloudDensity = 1.30f;
		V.Atmo.CloudTint = FLinearColor(0.86f, 0.90f, 0.48f, 1.f);
		V.Atmo.CloudAltKm = 5.0f;
		V.Atmo.FogDensity = 0.00088f;
		V.Atmo.FogInscatteringColor = FLinearColor(0.56f, 0.64f, 0.24f, 1.f);
		V.Atmo.FogDirectionalInscatteringColor = FLinearColor(0.94f, 0.90f, 0.36f, 1.f);
		V.Atmo.FogMaxOpacity = 0.45f;
		V.Atmo.FogStartDistanceM = 160.f;
		V.Atmo.MieAnisotropy = 0.76f;
		V.Atmo.AerialPerspectiveScale = 1.35f;
		V.bTintRocks = true;
		V.RockTint = FLinearColor(0.34f, 0.38f, 0.16f, 1.f);
		V.RockDesaturate = 0.72f;
		V.RockRoughness = 0.78f;
		V.SkyTint = FLinearColor(0.62f, 0.68f, 0.28f, 1.f);
		V.SkyAtmoTint = FLinearColor(0.72f, 0.84f, 0.24f, 1.f);
		V.SkyAtmoStrength = 0.85f;
		V.SkyOceanSpec = 0.22f;
		V.SkyCloudAmount = 0.65f;
		V.SkySurfaceTexture = TEXT("/Game/Space/T_Cinder.T_Cinder");
		break;
	}
	return V;
}

// One kind of ground cover: where it grows, how thickly, and how far from the camera it is
// drawn. Each kind dissolves between FadeStartM and RangeM, so there is never a hard edge.
// Its meshes are the ones named SM_<Name>_* (made by Tools/unreal/build_content.py).
static constexpr const TCHAR* DriftMeshPath = TEXT("/Game/Planet/SM_Country_Drift.SM_Country_Drift");

struct FCoverKind
{
	const TCHAR* Name;
	double NodeEdgeM;   // size of the quadtree node instances are scattered in
	int32 CellShift;    // a cell (one set of components, built and removed together) is 2^CellShift nodes across
	double FadeStartM;
	double RangeM;
	double SinkM;            // how far the base is pushed into the ground
	double ForestMin;        // grows only where tree cover (0..1) is within these bounds
	double ForestMax;
	double RiverDistanceMin; // minimum distance from river channels (0 disables)
	bool bCastShadow;
	bool bSolid;             // can be stood on and bumped into (needs collision shapes on its meshes)
	bool bGeological;        // rock/crag/boulder layer that accepts world rock tinting
	bool bTalusCluster;      // cluster richly on foothill/mountain-base talus & riverbanks, sparse field stones on flat meadows
	bool bCliffFormation;    // sculpted 3D alpine cliff wall, ridge outcrop, or coastal cliff using M_CliffRock
	planet::ScatterLayer Rules;
	double MinDrawM = 0.; // skip enlarged stands up close
	double Uneven = 0.; // so much of the range is taken off by chance, cell by cell
	bool bEachEnds = false; // plant by plant instead: every mesh of a cell has its own end, and the cell stays until the last of them
	double Spread = 1.;
};

// Where a tree stands on its square, in 65535ths, and how high its land is (-SeatedWoods; a square holds up to twenty thousand).
struct FTreeFoot { uint16 U = 0, V = 0; float LandM = 0.f; };

// How high a tile is drawn at the corners of its grid, in metres (-SeatedWoods).
struct FDrawnLand
{
	int32 Cells = 0;
	TArray<float> HeightM;
};

// (-FineRelief) Of a tile's mesh, what its picture of slopes asks for, and how steep the tile is: the root of its mean squared slope.
struct FSlimLand
{
	TSharedPtr<planet::ChunkMesh, ESPMode::ThreadSafe> Mesh;
	float Steep = 0.f;
};
// (-FineRelief) A finer picture of slopes, for when one comes back.
struct FFineKept
{
	TArray<TArray<uint8>> Detail, Erosion;
	int32 Size = 0;
	double Used = 0.;
	int64 Bytes() const { int64 All = 0; for (const TArray<uint8>& One : Detail) { All += One.Num(); } for (const TArray<uint8>& One : Erosion) { All += One.Num(); } return All; }
};

// One terrain patch, computed on a background thread and handed to Unreal on the game thread.
struct FPlanetPatch
{
	TSharedPtr<FDrawnLand, ESPMode::ThreadSafe> Drawn;
	FSlimLand Slim;
	TSharedPtr<planet::grass::PagePatch, ESPMode::ThreadSafe> FieldGround;
	uint64 Key = 0;
	int64 MadeUs = 0; // when its worker was done with it
	bool bDraft = false;    // its pictures are half as fine as they will be
	bool bPictures = false; // only the pictures, for a patch that stands already
	bool bCoarse = false;   // its middle is no finer than its edge yet
	bool bWhole = false;    // all of it as fine as it will be, for a patch that stands already
	bool bAtOnce = false;   // the same for one that does not stand yet: close to the eye nobody waits twice
	bool bPassing = false; // made for a ship in flight (-FlightTiles)
	bool bFine = false; // the picture of its slopes alone, finer than a tile of its size has it at first (-FineRelief)
	float Error = 0.f;     // (planet::landError, for -FlightTiles)
	FVector OriginCm = FVector::ZeroVector;
	TArray<FVector> Vertices;
	TArray<FVector> Normals;
	TArray<FLinearColor> Weights;
	TArray<FVector2D> UV0;
	TArray<FVector2D> UV1;
	TArray<FVector2D> UV2;
	TArray<FVector2D> UV3;
	TArray<int32> Triangles;
	TArray<FVector> SeaVertices;
	TArray<FVector> SeaNormals;
	TArray<FVector2D> OceanAxis[3];
	TArray<FVector2D> CurrentMps;
	TArray<FLinearColor> SeaColors; // red freshwater, green shelf depth, blue basin depth
	TArray<int32> SeaTriangles;
	// The rock skin of steep ground (PlanetCliff.h): drawn with the patch's own material, which knows it by its red.
	TArray<FVector> RockVertices, RockNormals;
	TArray<FVector2D> RockMarks, RockTones, RockHeights, RockPlaces; // hard and hollow, bed and rubble, shade of trees and height, place on the patch
	TArray<FLinearColor> RockColors;
	TArray<int32> RockTriangles;
	// The detail picture (see planet::ChunkDetail), as BGRA bytes, with its smaller copies.
	int32 DetailSize = 0;
	TArray<TArray<uint8>> DetailMips;
	// Optional real-Lidar erosion masks as BGRA bytes (B=Wear, G=Talus, R=Flow, A=Strata) with mips.
	TArray<TArray<uint8>> ErosionMips;
	// The colour of the open country and what lies there (PlanetCountryGround.inl); empty in the older ground.
	int32 CountrySize = 0;
	TArray<TArray<uint8>> CountryMips, LayerMips;
	FVector DetailEast = FVector::ZeroVector;
	FVector DetailNorth = FVector::ZeroVector;
	FVector DetailUp = FVector::ZeroVector;
	FVector TextureOriginM = FVector::ZeroVector;
	// Smoothly edge-blended multi-biome classification at this patch's center.
	planet::ResolvedBiome Biome;
};

// The instances of one cell of trees or ground cover, placed relative to the cell's origin.
struct FPlanetCell
{
	int32 Layer = 0;
	uint64 Key = 0;
	FVector OriginCm = FVector::ZeroVector;
	planet::ERuntimeBiomeId DominantBiome = planet::ERuntimeBiomeId::Unknown;
	FVector3f Bedrock = FVector3f::ZeroVector; // open country: the colour of the rock that loose rocks here broke from
	FVector3f Floor = FVector3f::ZeroVector; // and of the ground they lie on, whose dust they carry
	float Mossy = 0.f, Snowy = 0.f; // 0..1, by the climate of the place
	bool bByNet = false; // trees whose feet are read from the net, to be made again before one comes near
	TArray<planet::Vec3d> Places; // (-LandForWoods) where the highest trees of its sixteenths stand, then the lowest of its eighths
	TArray<float> PlaceLand; // how high the land is there
	int32 Tops = 0; // so many of them are the highest
	TArray<TArray<FTreeFoot>> Feet; // (-SeatedWoods)
	mutable int8 Built = -1; // whether a building or a pad lies near it (-1: not asked yet)
	int64 MadeUs = 0;
	TArray<TArray<FTransform>> Transforms; // per mesh of the layer
	TArray<TArray<FVector4f>> Soil;       // dry soil, shade, gust phase and individual age
};

// A standing square of trees: by how much each tree has been set up or down to the land that is drawn under it.
struct FWoodSeat
{
	struct FPart { TWeakObjectPtr<UHierarchicalInstancedStaticMeshComponent> Trees; TArray<FTreeFoot> Feet; TArray<float> Off; };
	TArray<FPart> Parts;
	double Right = 1.e30; // no tree of it stands farther off its land than this, as last asked; its land has changed since: unknown
};

// (-LateWoods, PlanetLateWoods.inl) A tree that came too late to spring up in the picture, and its solid post.
struct FLateTree
{
	TWeakObjectPtr<UHierarchicalInstancedStaticMeshComponent> Trees; int32 Index = 0;
	FVector Scale, FootCm; double HighCm = 0., WideCm = 0.;
	TWeakObjectPtr<UHierarchicalInstancedStaticMeshComponent> Post; int32 PostIndex = 0; FTransform PostWas;
};

#include "PlanetGrove.inl"
#include "PlanetCountryGround.inl"

void APlanetActor::TraceFlightMaterials(int32 ViewNumber) const
{
	UE_LOG(LogTemp, Display, TEXT("[flight-surface] survey #%d ground=%s visible=%d ready=%d pending=%d queued=%d exchanges=%d"),
		ViewNumber, *GetNameSafe(TerrainMaterial.Get()), ShownChunks.Num(), ReadyChunks.Num(),
		PendingChunks.Num(), ChunkLaunchQueue.Num(), ExchangesLeft);
}

// Everything the background threads read, and the queues they deliver into. Set up once in
// Configure and not changed afterwards, apart from the queues. It outlives the actor if work
// is still running when the actor goes.
struct FLumenGround; // (-LumenGround, PlanetLumenGround.inl)
struct FPlanetStream
{
	TSharedPtr<FLumenGround, ESPMode::ThreadSafe> LumenGround;
	TSharedPtr<const planet::TerrainModel, ESPMode::ThreadSafe> Model;
	TSharedPtr<const planet::BiomeRegistry, ESPMode::ThreadSafe> BiomeRegistry;
	EPlanetArchetype Archetype = EPlanetArchetype::Earthlike;
	bool bBuildWater = true;
	bool bFieldSurface = false;
	TSharedPtr<FPlanetGrove,ESPMode::ThreadSafe> Grove;
	bool bIslandCanopy = false;
	bool bStrataCliffs = false;
	// Mutable only on the game thread. Never read this footprint cache on workers.
	bool bIslandCutsDirty = true;
	planet::island::Clearings IslandCuts;

	bool bCones = false;
	TArray<int32> TreeKind;     // per tree mesh: 0 temperate broadleaf, 1 conifer, 2 dry-country, 3 tropical/island
	TArray<float> TreeWeight;   // how often each is picked relative to the others of its kind
	struct FTreeAsset
	{
		planet::Timber Kind;
		double HeightM;
		planet::Wood Wood = planet::Wood::Count; // only the trees of the open country have one
		bool bDead = false;
		double CrownM = 2.;
	};
	bool bStands = false; // the open country has its own trees (PlanetStands.h)
	bool bWoodFloor = false; // all plants of the wood's floor have meshes (PlanetWoodland.h)
	bool bMeadow = false; // the open country has its own plants (PlanetMeadow.h)
	bool bLowPlants = false; // heather, fern and their kind have meshes (PlanetUndergrowth.h)
	// The scans of planet::cragForms in its order: one metre of the table in the mesh's own units, whether its front looks along
	// +Y or -Y, and where the table's origin lies on that axis.
	struct FCragShape { double Unit = 1.0, Front = 1.0, OriginY = 0.0; };
	TArray<FCragShape> Crags;
	TArray<FCragShape> FieldRocks; // the same for planet::fieldForms
	TArray<FTreeAsset> TreeAssets; // Game-thread bounds and measured trunk class copied to scatter jobs

	// Per-ERuntimeBiomeId isolated tree pools (indices into TreeMeshes + weights).
	TArray<TArray<int32>> BiomeTreeMeshes;
	TArray<TArray<float>> BiomeTreeWeights;

	struct FFragment
	{
		FVector AnchorCm;
		double WidthCm;
		double HeightCm;
		int32 Index;
	};
	TArray<FFragment> Stones;
	TArray<FFragment> Straw;

	TArray<FCoverKind> Kinds;
	TArray<TArray<int32>> KindMeshes;      // per kind: indices into the actor's cover meshes
	TArray<TArray<float>> KindWeights;     // per kind: how often each of those is picked
	TArray<TArray<float>> KindMeshRadiusM; // per kind: horizontal footprint half-extent (m) at scale 1
	TArray<TArray<float>> KindMeshHeightM; // per kind: vertical height (m) at scale 1

	// Per-ERuntimeBiomeId isolated cover pools: [BiomeIdx][KindIndex] -> local indices into KindMeshes[KindIndex].
	TArray<TArray<TArray<int32>>> BiomeKindMeshes;
	TArray<TArray<TArray<float>>> BiomeKindWeights;
	// CoverMeshes indices loaded from Megascans (keep native photogrammetry PBR materials instead of generic rock tint).
	TSet<int32> MegascansCoverMeshIndices;
	TSet<int32> GroundHuggingMeshIndices; // low rosettes whose basal plane follows the soil
	int32 ProppedMeshIndex = INDEX_NONE;    // the fallen trunk that was scanned standing on one root

	TQueue<FPlanetPatch, EQueueMode::Mpsc> Patches;
	TQueue<std::shared_ptr<const planet::Outlook>, EQueueMode::Mpsc> Sights;

	// Retain the ground-before-vegetation rule during a large jump.
	bool bFillingHorizon = false;
	TOptional<planet::ArrivalView> Arrival;
	planet::LandWatch Watch; // (for the word that no land arrives)
	// -FlightTiles: orders for land that no worker has begun, nearest need first. Workers fetch them themselves, and a new plan takes them back.
	struct FLandOrder { planet::NodeId Leaf; int64 Asked = 0; bool bNear = false; };
	FCriticalSection LandLock;
	TArray<FLandOrder> LandNext;
	int32 LandRunners = 0, LandMost = 0; // (both under LandLock)
	std::atomic<float> TileS{.06f};      // what one tile takes a worker of this machine
	double FlyingUntil = -1.;
	bool bFlying = false;
	TOptional<planet::ArrivalView> Landing; // where the ship on its way down will touch the ground
	double MissingSince = -1., RefiningSince = -1., NextTerrainTrace = 0., NextViewSample = 0.;
	int32 SampledLevel = -2;
	TQueue<FPlanetCell, EQueueMode::Mpsc> Cells;
	TArray<FPlanetCell> Held; // made, and waiting for the ground under them (game thread only)
	TMap<uint64, double> WoodFaults; // (-LandForWoods) tiles that keep made trees waiting, and when that was last so
	TSet<uint64> FinerLand; // tiles that go one step finer than the view asks, since trees would hang over them for good
	double WoodPlannedAt = -1.;
	bool bFinerNew = false;
	// -SeatedWoods: the grids of the tiles, and the squares of trees that stand on them.
	TMap<uint64, TSharedPtr<FDrawnLand, ESPMode::ThreadSafe>> Drawn;
	TMap<uint64, FSlimLand> Slims; TMap<uint64, FFineKept> FineKept; // (-FineRelief)
	double FineLookAt = 0.; const TCHAR* FineWaits = TEXT(""); // (when it looks again, and what it last waited for)
	TMap<uint64, FWoodSeat> Seats;
	TSet<uint64> SeatDue; // squares whose land has changed since
	TArray<FLateTree> Late; // (-LateWoods)
	int32 SeatAsked = 0, SeatMoved = 0;
	double SeatS = 0., SeatWorstS = 0.;
	float SeatJump[3] = {}; // the most a tree was moved at once: nearer than 300 m, than a kilometre, beyond (test films)
	int32 SeatJumps = 0;     // trees nearer than 300 m that went more than half a metre at once
	int32 SeatJumpsSeen = 0; // and those of them that are in the picture
	float SeatJumpSeen = 0.f;
};

namespace
{
	constexpr uint32 OutcropLayer = 120; // (slopecrop: planet::FieldSize::Body)
	FCoverKind MakeKind(const TCHAR* Name, const uint32 LayerId, const double SpacingM, const double NodeEdgeM,
		const int32 CellShift, const double FadeStartM, const double RangeM)
	{
		FCoverKind Kind{Name, NodeEdgeM, CellShift, FadeStartM, RangeM, 0.02, 0.0, 1.0, 0.0, false, false, false, false, false, {}};
		Kind.Rules.layerId = LayerId;
		Kind.Rules.spacingM = SpacingM;
		Kind.Rules.maxSlopeDeg = 38.0;
		Kind.Rules.minTempC = 1.0;
		Kind.Rules.maxTempC = 45.0;
		Kind.Rules.minMoisture = 0.12;
		Kind.Rules.densityScale = 0.97;
		Kind.Rules.clusterWavelengthM = 0.0;
		Kind.Rules.scaleMin = 0.8f;
		Kind.Rules.scaleMax = 1.35f;
		return Kind;
	}

	bool ArchetypeHasTrees(const EPlanetArchetype Archetype)
	{
		return Archetype == EPlanetArchetype::Earthlike || Archetype == EPlanetArchetype::Alpine || Archetype == EPlanetArchetype::Ocean;
	}

	TArray<FCoverKind> MakeCoverKindsForArchetype(const EPlanetArchetype Archetype, const bool bRooted)
	{
		TArray<FCoverKind> Kinds;
		const bool bIsMoon = Archetype == EPlanetArchetype::Moon;
		const bool bIsIceMoon = Archetype == EPlanetArchetype::IceMoon;
		const bool bIsAirlessMoon = bIsMoon || bIsIceMoon;
		const bool bIsVolcanic = Archetype == EPlanetArchetype::Volcanic;
		const bool bBareWorld = bIsAirlessMoon || bIsVolcanic;
		const bool bHasFoliage = Archetype == EPlanetArchetype::Earthlike || Archetype == EPlanetArchetype::Alpine || Archetype == EPlanetArchetype::Ocean;
		const bool bIsDesert = Archetype == EPlanetArchetype::Desert;
		const bool bIsToxic = Archetype == EPlanetArchetype::Toxic;
		const bool bIsAlpine = Archetype == EPlanetArchetype::Alpine;
		const bool bIsOcean = Archetype == EPlanetArchetype::Ocean;

		if (bHasFoliage)
		{
			// Keep the original metre spacing near the walker. The wider bands
			// below are only registered for Nanite scans from the same biome.
			FCoverKind GrassNear = MakeKind(TEXT("grass_near"), 10, 0.30, 8.0, 1, 18.0, 26.0);
			FCoverKind GrassMid = MakeKind(TEXT("grass_mid"), 11, 0.48, 16.0, 1, 50.0, 72.0);
			FCoverKind GrassFar = MakeKind(TEXT("grass_far"), 12, 0.85, 32.0, 1, 115.0, 160.0);
			GrassNear.bCastShadow = false;
			GrassMid.bCastShadow = false;
			GrassFar.bCastShadow = false;
			GrassNear.Rules.minAltitudeM = bIsOcean ? 0.50 : 0.75;
			GrassMid.Rules.minAltitudeM = bIsOcean ? 0.65 : 0.95;
			GrassFar.Rules.minAltitudeM = bIsOcean ? 0.90 : 1.25;
			GrassNear.Rules.densityScale = 1.0;
			GrassMid.Rules.densityScale = 1.0;
			GrassFar.Rules.densityScale = 1.0;
			GrassNear.Rules.scaleMin = 0.78f;
			GrassNear.Rules.scaleMax = 1.18f;
			GrassMid.Rules.scaleMin = 0.72f;
			GrassMid.Rules.scaleMax = 1.12f;
			GrassFar.Rules.scaleMin = 0.75f;
			GrassFar.Rules.scaleMax = 1.15f;
			if (bIsAlpine)
			{
				GrassNear.Rules.minTempC = -4.0;
				GrassMid.Rules.minTempC = -4.0;
				GrassFar.Rules.minTempC = -4.0;
			}
			const bool bOpenCountry = !bIsOcean && FieldCover() != EFieldCover::Baseline;
			if (bOpenCountry)
			{
				GrassFar.RangeM = FieldCover() == EFieldCover::Dense ? 440. : 212.;
			}
			const bool bMeadow = FieldCover() == EFieldCover::Meadow && Archetype == EPlanetArchetype::Earthlike;
			if (Archetype == EPlanetArchetype::Earthlike)
			{
				GrassNear.Rules = planet::meadowLayer(10);
				GrassMid.Rules = planet::meadowLayer(11);
				GrassFar.Rules = planet::meadowLayer(12);
			}
			if ((FieldCover() == EFieldCover::Continuous || FieldCover() == EFieldCover::Meadow) && !bIsOcean)
			{
				// Keep all three detailed scans throughout the loaded area, with
				// identical spacing and footprints to those beside the camera.
				float CellRadius = 158.f;
				FParse::Value(FCommandLine::Get(),TEXT("FullGrassM="),CellRadius);
				GrassNear.RangeM = GrassMid.RangeM = GrassFar.RangeM = bMeadow ? MeadowRangeM() : FMath::Clamp(CellRadius,48.f,400.f);
				// Same scatter nodes and seeds. Batch small neighbours together
				// for upload without changing a single surviving plant.
				GrassNear.CellShift = bMeadow ? 1 : 2;
				GrassMid.CellShift = bMeadow ? 0 : 1;
				GrassFar.CellShift = bMeadow ? 0 : 1;
				if (!bMeadow && Archetype == EPlanetArchetype::Earthlike)
				{
					// A meadow does not end in a line. The close tufts stop first and the wide ones last, each patch of them at a
					// distance of its own (EndsAtM), so that the field thins out; there are no more tufts in all than with one end.
					GrassMid.RangeM = FMath::Min(1.36 * GrassMid.RangeM, 400.);
					GrassFar.RangeM = FMath::Min(2.10 * GrassFar.RangeM, 400.);
					GrassNear.Uneven = GrassMid.Uneven = GrassFar.Uneven = .40;
				}
			}
			if (bRooted)
			{
				// One mesh covers pi*1.01554^2 square metres. All four
				// species share a fixed pitch. Biome density still applies.
				float Radius=690.f;
				FParse::Value(FCommandLine::Get(),TEXT("FullGrassM="),Radius);
				FCoverKind Bed = GrassNear;
				Bed.Name = TEXT("grass_bed");
				Bed.NodeEdgeM = 64.;
				Bed.CellShift = 0;
				Bed.RangeM = FMath::Clamp(Radius,48.f,1600.f);
				Bed.FadeStartM = .85*Bed.RangeM;
				Bed.Rules.layerId = 15;
				Bed.Rules.spacingM = 1.80;
				Bed.Rules.jitterScale = .325; // +/-13% so rooted neighbours overlap
				Bed.Rules.scaleMin = .916f;
				Bed.Rules.scaleMax = 1.084f;
				Kinds.Add(Bed);
			}
			else
			{
				Kinds.Add(GrassNear);
				Kinds.Add(GrassMid);
				Kinds.Add(GrassFar);
			}
			if (!bRooted && bOpenCountry && (FieldCover() == EFieldCover::Stands || FieldCover() == EFieldCover::Rooted))
			{
				// Cover several distinct fans of blades per placement once the
				// individual stems are subpixel. New bands sample their own sites
				// but inherit the same water, heat and slope limits as grass_far.
				FCoverKind Fans = GrassFar;
				Fans.Name = TEXT("grass_fans");
				Fans.Rules.layerId = 13;
				Fans.Rules.spacingM = 1.86;
				Fans.NodeEdgeM = 64.;
				Fans.MinDrawM = 108.;
				Fans.FadeStartM = 312.;
				Fans.RangeM = 452.;
				Fans.Spread = 1.68;
				Kinds.Add(Fans);
				FCoverKind Patches = Fans;
				Patches.Name = TEXT("grass_patches");
				Patches.Rules.layerId = 14;
				Patches.Rules.spacingM = 4.14;
				Patches.NodeEdgeM = 128.;
				Patches.MinDrawM = 258.;
				Patches.FadeStartM = 610.;
				Patches.RangeM = 868.;
				Patches.Spread = 2.63;
				Kinds.Add(Patches);
			}

			// Optional, distance-independent control for matched density trials.
			// No other vegetation, random draws, or streaming radii are touched.
			float GrassFraction=1.f;
			if (FParse::Value(FCommandLine::Get(),TEXT("GrassFraction="),GrassFraction))
			{
				for (FCoverKind& Grass : Kinds)
				{
					if (!FCString::Strncmp(Grass.Name,TEXT("grass_"),6))
					{
						Grass.Rules.densityScale *= FMath::Clamp(GrassFraction,0.f,1.f);
					}
				}
			}

			// Leafy plants, meadow herbs & heather tufts standing in the grass, in clustered drifts.
			FCoverKind Plant = MakeKind(TEXT("plant"), 21, 1.35, 16.0, 1, 32.0, 46.0);
			Plant.bCastShadow = false;
			Plant.Rules.minAltitudeM = bIsOcean ? 0.65 : 1.5;
			Plant.Rules.densityScale = 0.72;
			Plant.Rules.clusterWavelengthM = bIsOcean ? 14.0 : 18.0;
			Plant.Rules.scaleMin = 0.75f;
			Plant.Rules.scaleMax = 1.25f;
			if (bIsAlpine)
			{
				Plant.Rules.minTempC = -3.0;
			}
			Kinds.Add(Plant);

			// Wildflowers in vibrant clustered sunlit open-meadow drifts (scaled cleanly for knee-high grass).
			FCoverKind Flower = MakeKind(TEXT("flower"), 22, bIsOcean ? 2.1 : 2.6, 32.0, 1, 65.0, 95.0);
			Flower.SinkM = -0.01;
			Flower.ForestMax = bIsOcean ? 0.85 : 0.34;
			Flower.bCastShadow = false;
			Flower.Rules.minAltitudeM = bIsOcean ? 0.65 : 1.5;
			Flower.Rules.maxSlopeDeg = bIsOcean ? 26.0 : 24.0;
			Flower.Rules.minTempC = bIsAlpine ? -1.5 : 1.0;
			Flower.Rules.densityScale = 0.95;
			Flower.Rules.clusterWavelengthM = bIsOcean ? 16.0 : 22.0;
			Flower.Rules.scaleMin = bIsOcean ? 1.30f : 1.35f;
			Flower.Rules.scaleMax = bIsOcean ? 2.00f : 2.05f;
			Kinds.Add(Flower);

			// Ferns: forest floors & shady riverbanks on Earthlike/Alpine, lush tropical islet carpets on Ocean.
			FCoverKind Fern = MakeKind(TEXT("fern"), 20, bIsOcean ? 1.35 : 1.55, 32.0, 0, 46.0, 66.0);
			Fern.SinkM = 0.03;
			Fern.ForestMin = bIsOcean ? 0.0 : bIsAlpine ? 0.1 : 0.3;
			Fern.bCastShadow = false;
			Fern.Rules.minAltitudeM = bIsOcean ? 0.70 : 1.5;
			Fern.Rules.maxSlopeDeg = 35.0;
			Fern.Rules.minTempC = bIsAlpine ? -3.0 : 4.0;
			Fern.Rules.minMoisture = bIsOcean ? 0.14 : 0.22;
			Fern.Rules.densityScale = bIsOcean ? 0.92 : 0.90;
			Fern.Rules.clusterWavelengthM = bIsOcean ? 13.0 : 16.0;
			Fern.Rules.scaleMin = bIsOcean ? 0.75f : 0.72f;
			Fern.Rules.scaleMax = bIsOcean ? 1.25f : 1.20f;
			Kinds.Add(Fern);

			// Knee- to waist-high bushes & low meadow heather shrubs (contact AO via Lumen, no VSM shadow bloat).
			FCoverKind Bush = MakeKind(TEXT("bush"), 23, bIsOcean ? 2.4 : 2.2, 64.0, 1, 130.0, 175.0);
			Bush.SinkM = 0.05;
			Bush.bCastShadow = false;
			Bush.Rules.minAltitudeM = bIsOcean ? 0.95 : 2.4;
			Bush.Rules.minTempC = bIsAlpine ? -4.0 : 1.0;
			Bush.Rules.densityScale = bIsOcean ? 0.68 : 0.74;
			Bush.Rules.clusterWavelengthM = bIsOcean ? 24.0 : 34.0;
			Bush.Rules.scaleMax = 1.35f;
			Kinds.Add(Bush);

			// Head-high shrubs, mostly at the edge of the woods and out in the open.
			FCoverKind Thicket = MakeKind(TEXT("thicket"), 24, 6.0, 64.0, 1, 220.0, 300.0);
			Thicket.SinkM = 0.08;
			Thicket.ForestMax = 0.8;
			Thicket.bCastShadow = true;
			Thicket.Rules.minAltitudeM = bIsOcean ? 1.2 : 1.5;
			Thicket.Rules.minTempC = bIsAlpine ? -4.0 : 1.0;
			Thicket.Rules.densityScale = 0.5;
			Thicket.Rules.clusterWavelengthM = 90.0;
			Thicket.Rules.scaleMax = 1.5f;
			Kinds.Add(Thicket);

			// Fallen branches & twigs under trees and washed onto gravel bars / wooded riverbanks.
			FCoverKind Branch = MakeKind(TEXT("branch"), 25, 1.9, 32.0, 0, 48.0, 68.0);
			Branch.ForestMin = bIsOcean ? 0.0 : 0.3;
			Branch.bCastShadow = false;
			Branch.Rules.minAltitudeM = bIsOcean ? 0.75 : 1.5;
			Branch.Rules.minTempC = bIsAlpine ? -4.0 : 1.0;
			Branch.Rules.densityScale = bIsOcean ? 0.65 : 0.92;
			Kinds.Add(Branch);

			// Stumps, root clusters, and fallen mossy trunks in woods and along riverbanks/lakeshores
			// (rare, tasteful woodland accents — never a dense stump plantation).
			FCoverKind DeadWood = MakeKind(TEXT("deadwood"), 26, 14.5, 64.0, 1, 140.0, 190.0);
			DeadWood.SinkM = 0.08;
			DeadWood.ForestMin = bIsOcean ? 0.0 : 0.35;
			DeadWood.bCastShadow = true;
			DeadWood.bSolid = true;
			DeadWood.Rules.minAltitudeM = bIsOcean ? 0.85 : 1.5;
			DeadWood.Rules.minTempC = bIsAlpine ? -4.0 : 1.0;
			DeadWood.Rules.maxSlopeDeg = 28.0;
			DeadWood.Rules.densityScale = bIsOcean ? 0.32 : 0.28;
			DeadWood.Rules.scaleMin = 0.80f;
			DeadWood.Rules.scaleMax = 1.25f;
			Kinds.Add(DeadWood);

			// Big-leaved tropical understory (anthurium & calathea): rich across tropical Ocean islets
			// and humid volcanic slopes, and in wet shady woods/riverbanks on Earthlike (excluded on Alpine).
			if (!bIsAlpine)
			{
				FCoverKind Understory = MakeKind(TEXT("understory"), 27, bIsOcean ? 1.45 : 2.1, 32.0, 0, bIsOcean ? 60.0 : 48.0, bIsOcean ? 86.0 : 68.0);
				Understory.ForestMin = bIsOcean ? 0.0 : 0.35;
				Understory.bCastShadow = false;
				Understory.Rules.minAltitudeM = bIsOcean ? 0.65 : 1.5;
				Understory.Rules.minMoisture = bIsOcean ? 0.14 : 0.35;
				Understory.Rules.densityScale = bIsOcean ? 0.94 : 0.82;
				Understory.Rules.clusterWavelengthM = bIsOcean ? 12.0 : 18.0;
				Understory.Rules.scaleMin = bIsOcean ? 0.95f : 0.8f;
				Understory.Rules.scaleMax = bIsOcean ? 1.70f : 1.35f;
				Kinds.Add(Understory);
			}
		}

		// Deeply recessed 3D strata buttresses (walls only, zero spires) embedded into steep
		// mountain faces, desert sandstone canyon walls, volcanic caldera scarps, lunar crater walls,
		// and glacial ice crevasse faces (slope > 42 deg).
		FCoverKind MegaCliff = MakeKind(TEXT("megacliff"), 37,
			(bBareWorld || bIsDesert) ? 118.0 : 165.0, 256.0, 3, 3600.0, 4800.0);
		MegaCliff.SinkM = 7.5;
		MegaCliff.RiverDistanceMin = bHasFoliage ? 120.0 : 0.0;
		MegaCliff.bCastShadow = true;
		MegaCliff.bSolid = true;
		MegaCliff.bGeological = true;
		MegaCliff.bCliffFormation = true;
		MegaCliff.Rules.minAltitudeM = (bBareWorld || bIsDesert) ? -1.0e5 : 220.0;
		MegaCliff.Rules.minSlopeDeg = (bBareWorld || bIsDesert) ? 42.0 : 46.0;
		MegaCliff.Rules.maxSlopeDeg = 84.0;
		MegaCliff.Rules.minTempC = -400.0;
		MegaCliff.Rules.maxTempC = 800.0;
		MegaCliff.Rules.minMoisture = -1.0;
		MegaCliff.Rules.densityScale = bIsVolcanic ? 0.70 : bIsAirlessMoon ? 0.66 : bIsDesert ? 0.58 : 0.45;
		MegaCliff.Rules.clusterWavelengthM = (bBareWorld || bIsDesert) ? 280.0 : 420.0;
		MegaCliff.Rules.scaleMin = 0.72f;
		MegaCliff.Rules.scaleMax = (bBareWorld || bIsDesert) ? 1.25f : 1.15f;
		Kinds.Add(MegaCliff);

		// Grounded rocky outcrop spines on rolling meadows, lunar/ice pressure ridges, volcanic basalt
		// shoulders, and rocky desert badlands (kept off smooth golden desert sand dunes in BuildCoverCell).
		FCoverKind RidgeCrest = MakeKind(TEXT("ridgecrest"), 38, bBareWorld ? 88.0 : 115.0, 256.0, 1, 1450.0, 2100.0);
		RidgeCrest.SinkM = 2.6;
		RidgeCrest.ForestMax = 0.22;
		RidgeCrest.RiverDistanceMin = bHasFoliage ? 90.0 : 0.0;
		RidgeCrest.bCastShadow = true;
		RidgeCrest.bSolid = true;
		RidgeCrest.bGeological = true;
		RidgeCrest.bCliffFormation = true;
		RidgeCrest.Rules.minAltitudeM = (bBareWorld || bIsDesert) ? -1.0e5 : 25.0;
		RidgeCrest.Rules.maxAltitudeM = (bBareWorld || bIsDesert) ? 1.0e9 : 340.0;
		RidgeCrest.Rules.minSlopeDeg = bBareWorld ? 7.5 : bIsDesert ? 16.0 : 6.0;
		RidgeCrest.Rules.maxSlopeDeg = bBareWorld ? 32.0 : bIsDesert ? 34.0 : 25.0;
		RidgeCrest.Rules.minTempC = -400.0;
		RidgeCrest.Rules.maxTempC = 800.0;
		RidgeCrest.Rules.minMoisture = -1.0;
		RidgeCrest.Rules.densityScale = bBareWorld ? 0.46 : bIsDesert ? 0.36 : 0.30;
		RidgeCrest.Rules.clusterWavelengthM = bBareWorld ? 190.0 : 300.0;
		RidgeCrest.Rules.scaleMin = 0.65f;
		RidgeCrest.Rules.scaleMax = bBareWorld ? 1.25f : 1.10f;
		Kinds.Add(RidgeCrest);

		// Rare coastal sea-cliff rock strata recessed flush into genuinely steep rocky coastal bluffs.
		if (bHasFoliage)
		{
			FCoverKind ShoreCliff = MakeKind(TEXT("shorecliff"), 39, bIsOcean ? 58.0 : 75.0, 128.0, 1, 650.0, 950.0);
			ShoreCliff.SinkM = 3.2;
			ShoreCliff.RiverDistanceMin = 50.0;
			ShoreCliff.bCastShadow = true;
			ShoreCliff.bSolid = true;
			ShoreCliff.bGeological = true;
			ShoreCliff.bCliffFormation = true;
			ShoreCliff.Rules.minAltitudeM = 2.0;
			ShoreCliff.Rules.maxAltitudeM = 140.0;
			ShoreCliff.Rules.minSlopeDeg = bIsOcean ? 34.0 : 38.0;
			ShoreCliff.Rules.maxSlopeDeg = 78.0;
			ShoreCliff.Rules.minTempC = -400.0;
			ShoreCliff.Rules.maxTempC = 800.0;
			ShoreCliff.Rules.minMoisture = -1.0;
			ShoreCliff.Rules.densityScale = bIsOcean ? 0.42 : 0.28;
			ShoreCliff.Rules.clusterWavelengthM = 220.0;
			ShoreCliff.Rules.scaleMin = 0.60f;
			ShoreCliff.Rules.scaleMax = 1.05f;
			Kinds.Add(ShoreCliff);
		}

		// Solid watertight angular crag boulders & weathered rock outcrops (scale 1.2..2.2):
		// - Airless moons (Moon/IceMoon): large angular impact blocks clustered around crater rims & ridges.
		// - Volcanic (Cinder): dense angular obsidian/basalt crag clusters.
		// - Desert (Kharis): terracotta sandstone crags strictly on rocky canyon/mesa walls (never in dune ergs).
		FCoverKind Crag = MakeKind(TEXT("crag"), 31,
			bIsVolcanic ? 12.0 : bIsAirlessMoon ? 13.0 : bIsToxic ? 15.0 : 20.0,
			128.0, 1, bBareWorld ? 850.0 : 750.0, bBareWorld ? 1200.0 : 1050.0);
		Crag.SinkM = bBareWorld ? 0.34 : 0.40;
		Crag.bCastShadow = true;
		Crag.bSolid = true;
		Crag.bGeological = true;
		Crag.Rules.minAltitudeM = (bBareWorld || bIsDesert) ? -1.0e5 : 3.0;
		Crag.Rules.minSlopeDeg = bIsAirlessMoon ? 6.0 : bIsVolcanic ? 9.0 : bIsDesert ? 22.0 : bIsToxic ? 15.0 : 18.0;
		Crag.Rules.maxSlopeDeg = bBareWorld ? 64.0 : bHasFoliage ? 34.0 : 54.0;
		Crag.Rules.minTempC = -400.0;
		Crag.Rules.maxTempC = 800.0;
		Crag.Rules.minMoisture = -1.0;
		Crag.Rules.densityScale = bIsVolcanic ? 0.80 : bIsAirlessMoon ? 0.78 : bIsToxic ? 0.68 : 0.56;
		Crag.Rules.clusterWavelengthM = bBareWorld ? 105.0 : 210.0;
		Crag.Rules.scaleMin = 1.20f;
		Crag.Rules.scaleMax = 2.20f;
		Kinds.Add(Crag);

		// Rounded mossy boulders, water-worn cobbles & warm coral reef shore rocks clustered around
		// beaches (clamped to >= -0.06 m on Ocean coral reef shelves, >= -0.04 m on Earthlike/Alpine
		// wet sand) AND freshwater riverbanks/lakeshores (down to -0.14 m along shallow riverbed edges).
		if (bHasFoliage || bIsToxic)
		{
			FCoverKind ShoreRock = MakeKind(TEXT("shorerock"), 32, bIsOcean ? 2.6 : 3.8, 64.0, 1, 160.0, 230.0);
			ShoreRock.SinkM = 0.24;
			ShoreRock.bCastShadow = true;
			ShoreRock.bSolid = true;
			ShoreRock.bGeological = true;
			ShoreRock.Rules.minAltitudeM = -0.14;
			ShoreRock.Rules.maxAltitudeM = 1.0e9;
			ShoreRock.Rules.maxSlopeDeg = 58.0;
			ShoreRock.Rules.minTempC = -400.0;
			ShoreRock.Rules.maxTempC = 800.0;
			ShoreRock.Rules.minMoisture = -1.0;
			ShoreRock.Rules.densityScale = bIsOcean ? 0.96 : 0.88;
			ShoreRock.Rules.clusterWavelengthM = bIsOcean ? 16.0 : 22.0;
			ShoreRock.Rules.scaleMin = bIsOcean ? 0.24f : 0.28f;
			ShoreRock.Rules.scaleMax = bIsOcean ? 1.85f : 1.75f;
			Kinds.Add(ShoreRock);
		}

		// Dry country / desert flora (quiver trees, didelta scrub, succulents, terracotta boulders)
		// & angular impact/basalt boulder fields on bare worlds.
		if (Archetype == EPlanetArchetype::Earthlike || bIsDesert || bIsToxic || bBareWorld)
		{
			const auto Dry = [bIsDesert, bIsToxic, bBareWorld](FCoverKind Kind, const double MaxMoisture)
			{
				Kind.Rules.minMoisture = -1.0;
				Kind.Rules.maxMoisture = (bIsDesert || bIsToxic || bBareWorld) ? 2.0 : MaxMoisture;
				Kind.Rules.minTempC = bBareWorld ? -400.0 : bIsToxic ? -50.0 : bIsDesert ? -10.0 : 8.0;
				Kind.Rules.maxTempC = bBareWorld ? 800.0 : bIsToxic ? 120.0 : 85.0;
				return Kind;
			};
			if (Archetype == EPlanetArchetype::Earthlike || bIsDesert)
			{
				FCoverKind AridTree = Dry(MakeKind(TEXT("aridtree"), 33, bIsDesert ? 24.0 : 24.0, 128.0, 1, 550.0, 780.0), 0.40);
				AridTree.SinkM = 0.12;
				AridTree.bCastShadow = true;
				AridTree.bSolid = true;
				AridTree.Rules.minAltitudeM = bIsDesert ? -1.0e5 : 1.5;
				AridTree.Rules.maxAltitudeM = bIsDesert ? 1900.0 : 1.0e9;
				AridTree.Rules.maxSlopeDeg = bIsDesert ? 32.0 : 38.0;
				AridTree.Rules.densityScale = bIsDesert ? 0.52 : 0.70;
				AridTree.Rules.clusterWavelengthM = bIsDesert ? 170.0 : 300.0;
				AridTree.Rules.scaleMin = bIsDesert ? 0.85f : 0.80f;
				AridTree.Rules.scaleMax = bIsDesert ? 1.65f : 1.50f;
				Kinds.Add(AridTree);
			}
			if (Archetype == EPlanetArchetype::Earthlike || bIsDesert || bIsToxic)
			{
				FCoverKind AridBush = Dry(MakeKind(TEXT("aridbush"), 34, bIsToxic ? 11.0 : bIsDesert ? 5.2 : 6.0, 64.0, 1, 180.0, 260.0), 0.42);
				AridBush.SinkM = 0.06;
				AridBush.bCastShadow = true;
				AridBush.Rules.minAltitudeM = bIsDesert ? -1.0e5 : 1.5;
				AridBush.Rules.densityScale = bIsToxic ? 0.28 : bIsDesert ? 0.56 : 0.55;
				AridBush.Rules.clusterWavelengthM = bIsDesert ? 46.0 : 60.0;
				AridBush.Rules.scaleMin = 0.75f;
				AridBush.Rules.scaleMax = bIsDesert ? 1.55f : 1.35f;
				Kinds.Add(AridBush);

				FCoverKind AridPlant = Dry(MakeKind(TEXT("aridplant"), 35, bIsToxic ? 3.2 : 1.65, 16.0, 1, 34.0, 48.0), 0.42);
				AridPlant.Rules.minAltitudeM = bIsDesert ? -1.0e5 : 1.5;
				AridPlant.Rules.densityScale = bIsToxic ? 0.25 : bIsDesert ? 0.52 : 0.50;
				AridPlant.Rules.clusterWavelengthM = 16.0;
				AridPlant.Rules.scaleMin = 0.80f;
				AridPlant.Rules.scaleMax = bIsDesert ? 1.50f : 1.35f;
				Kinds.Add(AridPlant);
			}

			// Terracotta Namaqualand desert boulders on Desert; angular mid-scale impact/basalt boulder fields
			// (11..12 m spacing, wide 0.28..2.35 scale) on Moon, IceMoon, and Volcanic.
			FCoverKind AridRock = Dry(MakeKind(TEXT("aridrock"), 36,
				bIsVolcanic ? 10.5 : bIsAirlessMoon ? 11.5 : bIsDesert ? 9.5 : 13.5,
				64.0, 1, bBareWorld ? 340.0 : 280.0, bBareWorld ? 480.0 : 390.0), 0.46);
			AridRock.SinkM = bBareWorld ? 0.34 : 0.28;
			AridRock.bCastShadow = true;
			AridRock.bSolid = true;
			AridRock.bGeological = true;
			AridRock.bTalusCluster = bHasFoliage;
			AridRock.Rules.minAltitudeM = (bBareWorld || bIsDesert) ? -1.0e5 : 0.5;
			AridRock.Rules.maxSlopeDeg = bHasFoliage ? 34.0 : 65.0;
			AridRock.Rules.densityScale = bIsVolcanic ? 0.78 : bIsAirlessMoon ? 0.76 : bIsDesert ? 0.68 : 0.68;
			AridRock.Rules.clusterWavelengthM = bBareWorld ? 68.0 : bIsDesert ? 64.0 : 95.0;
			AridRock.Rules.scaleMin = bIsAirlessMoon ? 0.28f : bIsDesert ? 0.35f : 0.48f;
			AridRock.Rules.scaleMax = bIsAirlessMoon ? 2.35f : bIsVolcanic ? 2.15f : bIsDesert ? 2.05f : 1.85f;
			Kinds.Add(AridRock);
		}

		// Boulders, cobbles & cliff-base talus/scree aprons (omitted on Desert so Kharis uses 100%
		// terracotta aridrock boulders + sandstone crags/cliffs with ZERO mossy Arden stones).
		// On Moon & IceMoon, dense near-to-mid regolith/ice cobble & boulder fields (scale 0.25..1.85)
		// give walking on airless worlds the exact physical ground density of Arden!
		if (!bIsDesert)
		{
			FCoverKind Rock = MakeKind(TEXT("rock"), 30,
				bIsAirlessMoon ? 3.8 : bIsVolcanic ? 4.8 : bHasFoliage ? 8.2 : 9.5,
				bIsAirlessMoon ? 32.0 : bIsVolcanic ? 48.0 : 64.0,
				1,
				bIsAirlessMoon ? 130.0 : bIsVolcanic ? 150.0 : bHasFoliage ? 180.0 : 140.0,
				bIsAirlessMoon ? 185.0 : bIsVolcanic ? 215.0 : bHasFoliage ? 260.0 : 200.0);
			Rock.SinkM = bBareWorld ? 0.26 : 0.16;
			Rock.bCastShadow = true;
			Rock.bSolid = true;
			Rock.bGeological = true;
			Rock.bTalusCluster = bHasFoliage;
			Rock.Rules.minAltitudeM = bBareWorld ? -1.0e5 : 0.5;
			Rock.Rules.maxSlopeDeg = bHasFoliage ? 34.0 : 70.0;
			Rock.Rules.minTempC = -400.0;
			Rock.Rules.maxTempC = 800.0;
			Rock.Rules.minMoisture = -1.0;
			Rock.Rules.densityScale = bIsAirlessMoon ? 0.68 : bIsVolcanic ? 0.72 : bHasFoliage ? 0.68 : 0.45;
			Rock.Rules.clusterWavelengthM = bBareWorld ? 42.0 : bHasFoliage ? 58.0 : 75.0;
			Rock.Rules.scaleMin = bIsAirlessMoon ? 0.25f : bIsVolcanic ? 0.28f : bHasFoliage ? 0.38f : 0.5f;
			Rock.Rules.scaleMax = bIsAirlessMoon ? 1.85f : bIsVolcanic ? 1.70f : bHasFoliage ? 1.85f : 1.50f;
			Kinds.Add(Rock);
		}

		// Dedicated ground-debris / scree / pebble / driftwood / volcanic-slag scatter layer
		// (rare tasteful accents on woodland worlds so stumps/logs never carpet the forest floor).
		FCoverKind Debris = MakeKind(TEXT("debris"), 40, bHasFoliage ? 15.5 : (bBareWorld ? 6.5 : 8.5), 32.0, 1, 75.0, 145.0);
		Debris.SinkM = 0.08;
		Debris.bCastShadow = false;
		Debris.bSolid = false;
		Debris.bGeological = true;
		Debris.bTalusCluster = bHasFoliage;
		Debris.Rules.minAltitudeM = (bBareWorld || bIsDesert) ? -1.0e5 : 0.4;
		Debris.Rules.maxSlopeDeg = bHasFoliage ? 30.0 : 40.0;
		Debris.Rules.minTempC = -400.0;
		Debris.Rules.maxTempC = 800.0;
		Debris.Rules.minMoisture = -1.0;
		Debris.Rules.densityScale = bHasFoliage ? 0.18 : 0.48;
		Debris.Rules.clusterWavelengthM = bHasFoliage ? 52.0 : 36.0;
		Debris.Rules.scaleMin = 0.35f;
		Debris.Rules.scaleMax = bHasFoliage ? 1.05f : 1.25f;
		Kinds.Add(Debris);
		if (Archetype == EPlanetArchetype::Earthlike && !FParse::Param(FCommandLine::Get(), TEXT("NoReedBeds")))
		{
			FCoverKind Reeds = MakeKind(TEXT("reedbed"), 28, 3.1, 32., 0, 58., 86.);
			Reeds.bCastShadow = true;
			Kinds.Add(Reeds);
		}
		if (Archetype == EPlanetArchetype::Earthlike && !FParse::Param(FCommandLine::Get(), TEXT("NoWoodland")))
		{
			// Use the walking surface's leaf level for the fallen material.
			if (!FParse::Param(FCommandLine::Get(),TEXT("NoDuff")))
			{
				// (As far as a leaf is more than a pixel or two; it ended eleven metres from one's feet.)
				Kinds.Add(MakeKind(TEXT("litter"), 29, .5, 19., 0, 34., 46.));
			}
			if (!FParse::Param(FCommandLine::Get(),TEXT("NoSaplings")))
			{
				FCoverKind Young = MakeKind(TEXT("saplings"), 30, 4.1, 48., 0, 52., 72.);
				Young.bCastShadow = true;
				Kinds.Add(Young);
			}
		}
		if (!FParse::Param(FCommandLine::Get(),TEXT("PriorShingle")))
		{
			// Same level as the mesh beneath a walker. These small pieces
			// sit on the exact drawn triangle and never affect collision.
			FCoverKind Shingle=MakeKind(TEXT("shingle"),75,1.,19.,0,32.,44.);
			Shingle.bCastShadow=true;
			Shingle.SinkM=0.;
			Kinds.Add(Shingle);
		}
		if ((Archetype == EPlanetArchetype::Earthlike || bIsDesert) && !FParse::Param(FCommandLine::Get(), TEXT("PriorCrags")))
		{
			// Rock set into the steep faces of the open country (PlanetCrags.h). Bodies only for the ones a walker can touch;
			// both kinds ask the same nodes and so get the same rocks.
			FCoverKind Wall = MakeKind(TEXT("wallrock"), 76, 9., 128., 0, 760., 900.);
			Wall.bCastShadow = true;
			Wall.bGeological = true;
			Kinds.Add(Wall);
			FCoverKind Body = MakeKind(TEXT("wallbody"), 77, 9., 128., 0, 40., 60.);
			Body.bSolid = true;
			Body.bGeological = true;
			Kinds.Add(Body);
			// The slabs of the high walls, seen as far as mountains are.
			FCoverKind Great = MakeKind(TEXT("wallgreat"), 90, 9., planet::kGreatCragNodeM, 0, 2700., 3000.);
			Great.bCastShadow = true;
			Great.bGeological = true;
			Kinds.Add(Great);
			// Ledges, blocks, scree and boulder fields on open slopes, each size as far as it is larger than a few pixels.
			if (!FParse::Param(FCommandLine::Get(), TEXT("PriorRocks")))
			{
				static const TCHAR* const Names[] = {TEXT("slopegreat"), TEXT("slopemiddle"), TEXT("slopesmall")};
				const double Ranges[] = {3000., 1400., 450.};
				for (int32 Size = 0; Size < 3; ++Size)
				{
					FCoverKind Rocks = MakeKind(Names[Size], 91 + Size, 9., planet::fieldNodeEdgeM(static_cast<planet::FieldSize>(Size)), 0, .88 * Ranges[Size], Ranges[Size]);
					Rocks.bCastShadow = true;
					Rocks.bGeological = true;
					Rocks.Uneven = .25; // (or a whole ring of them comes at once)
					Kinds.Add(Rocks);
				}
				if (!bIsDesert)
				{
					// (A crest of twenty metres is still a mark on the skyline from nine kilometres.)
					FCoverKind Crops = MakeKind(TEXT("slopecrop"), OutcropLayer, 9., planet::fieldNodeEdgeM(planet::FieldSize::Body), 0, 8000., 9000.);
					Crops.bCastShadow = true;
					Crops.bGeological = true;
					Crops.Uneven = .25;
					Kinds.Add(Crops);
				}
				FCoverKind Felt = MakeKind(TEXT("slopebody"), 94, 9., 128., 0, 90., 110.);
				Felt.bSolid = true;
				Felt.bGeological = true;
				Kinds.Add(Felt);
			}
		}
		if ((Archetype == EPlanetArchetype::Earthlike || bIsDesert) && !FParse::Param(FCommandLine::Get(), TEXT("PriorUndergrowth")))
		{
			// Heather, bilberry, fern and desert scrub of the open country (PlanetUndergrowth.h).
			for (int32 Low = 0; Low < static_cast<int32>(planet::LowPlant::Count); ++Low)
			{
				const planet::LowPlantHabit& Habit = planet::habitOf(static_cast<planet::LowPlant>(Low));
				if (!planet::growsOn(static_cast<planet::LowPlant>(Low), bIsDesert)) { continue; }
				static TStaticArray<FString, static_cast<uint32>(planet::LowPlant::Count)> Names; // (a kind keeps only a pointer to its name)
				Names[Low] = UTF8_TO_TCHAR(Habit.layer);
				FCoverKind Kind = MakeKind(*Names[Low], 78 + Low, Habit.spacingM, Habit.nodeEdgeM, 0, 0.8 * Habit.rangeM, Habit.rangeM);
				Kind.SinkM = Habit.sinkM;
				Kind.bCastShadow = Habit.rangeM > 100.;
				Kinds.Add(Kind);
			}
		}
		if (Archetype == EPlanetArchetype::Earthlike && !FParse::Param(FCommandLine::Get(), TEXT("PriorWoodFloor")))
		{
			// What stands from ankle to overhead under and about the trees of the open country (PlanetWoodland.h).
			for (int32 Plant = 0; Plant < static_cast<int32>(planet::WoodPlant::Count); ++Plant)
			{
				const planet::WoodPlantHabit& Habit = planet::habitOf(static_cast<planet::WoodPlant>(Plant));
				static TStaticArray<FString, static_cast<uint32>(planet::WoodPlant::Count)> Names; // (a kind keeps only a pointer to its name)
				Names[Plant] = UTF8_TO_TCHAR(Habit.layer);
				FCoverKind Kind = MakeKind(*Names[Plant], 84 + Plant, Habit.spacingM, Habit.nodeEdgeM, 0, .8 * Habit.rangeM, Habit.rangeM);
				Kind.SinkM = Habit.sinkM;
				Kind.bCastShadow = Habit.highM > .6f;
				Kind.Uneven = .35;
				Kinds.Add(Kind);
			}
		}
		if (bIsDesert && DesertGrowth())
		{
			// (In the place of the thinned trees and bushes that stood evenly strewn.)
			Kinds.RemoveAll([](const FCoverKind& K) { return !FCString::Strcmp(K.Name, TEXT("aridtree")) || !FCString::Strcmp(K.Name, TEXT("aridbush")); });
			for (int32 Of = 0; Of < static_cast<int32>(planet::DesertLayer::Count); ++Of)
			{
				const planet::DesertLayer Layer = static_cast<planet::DesertLayer>(Of);
				const planet::DesertLayerHabit& Habit = planet::habitOf(Layer);
				static TStaticArray<FString, static_cast<uint32>(planet::DesertLayer::Count)> Names; // (a kind keeps only a pointer to its name)
				Names[Of] = UTF8_TO_TCHAR(Habit.layer);
				FCoverKind Kind = MakeKind(*Names[Of], planet::kDesertLayer + Of, 14., Habit.nodeEdgeM, 0, .8 * Habit.rangeM, Habit.rangeM);
				Kind.SinkM = 0.; // (each piece is sunk by its own measure)
				Kind.bCastShadow = true;
				Kind.bSolid = Layer == planet::DesertLayer::Tree || Layer == planet::DesertLayer::Boulder;
				Kind.bGeological = Layer == planet::DesertLayer::Boulder || Layer == planet::DesertLayer::Stone;
				Kind.Uneven = .3;
				Kind.bEachEnds = true;
				Kinds.Add(Kind);
			}
		}
		if ((Archetype == EPlanetArchetype::Earthlike || bIsDesert) && !FParse::Param(FCommandLine::Get(), TEXT("PriorMeadow")))
		{
			// What stands between and above the grass of the open country, and on dry land (PlanetMeadow.h).
			for (int32 Plant = 0; Plant < static_cast<int32>(planet::MeadowPlant::Count); ++Plant)
			{
				const planet::MeadowPlantHabit& Habit = planet::habitOf(static_cast<planet::MeadowPlant>(Plant));
				if (bIsDesert ? !Habit.desert : !Habit.living) { continue; }
				// (Not seen in the game yet: -LonePlants.)
				if (static_cast<planet::MeadowPlant>(Plant) == planet::MeadowPlant::Lone && !FParse::Param(FCommandLine::Get(), TEXT("LonePlants"))) { continue; }
				static TStaticArray<FString, static_cast<uint32>(planet::MeadowPlant::Count)> Names; // (a kind keeps only a pointer to its name)
				Names[Plant] = UTF8_TO_TCHAR(Habit.layer);
				FCoverKind Kind = MakeKind(*Names[Plant], planet::kMeadowLayer + Plant, Habit.spacingM, Habit.nodeEdgeM, 0, .8 * Habit.rangeM, Habit.rangeM);
				Kind.SinkM = Habit.sinkM;
				Kind.bCastShadow = Habit.highM > .6f;
				Kind.Uneven = .35;
				Kinds.Add(Kind);
			}
		}
		// (-WholeView) What grows ends where it is two points tall in the picture, whatever the world and however high the eye;
		// from there on the ground draws it (country_ground.hlsl). The cells end unevenly, so that no ring shows.
		if (FParse::Param(FCommandLine::Get(), TEXT("WholeView")))
		{
			static const TPair<const TCHAR*, double> TallM[] = {{TEXT("plant"), .35}, {TEXT("flower"), .42}, {TEXT("fern"), .60}, {TEXT("bush"), 1.30}, {TEXT("thicket"), 2.60},
				{TEXT("branch"), .30}, {TEXT("deadwood"), 1.00}, {TEXT("understory"), .55}, {TEXT("reedbed"), 1.60}, {TEXT("saplings"), 1.80}, {TEXT("debris"), .40}, {TEXT("shorerock"), .80},
				{TEXT("aridtree"), 4.00}, {TEXT("aridbush"), 1.10}, {TEXT("aridplant"), .42}, {TEXT("wild_heather"), .30}, {TEXT("wild_bilberry"), .30}, {TEXT("wild_bracken"), .60},
				{TEXT("wild_greasewood"), 1.40}, {TEXT("wild_verbena"), .30}, {TEXT("mead_tussock"), .42}, {TEXT("mead_stalk"), .50}, {TEXT("mead_forb"), .40},
				{TEXT("mead_shrub"), 1.30}, {TEXT("mead_young"), 2.40}, {TEXT("mead_dryshrub"), .70}, {TEXT("mead_drytuft"), .30}};
			for (FCoverKind& Kind : Kinds)
			{
				for (const auto& One : TallM)
				{
					if (FCString::Strcmp(Kind.Name, One.Key) != 0) { continue; }
					const double Reach = One.Value * 1000. / 2.2; // (about 1000 points to a radian at 1080 lines)
					if (Reach <= Kind.RangeM) { break; }
					Kind.RangeM = Reach; Kind.FadeStartM = .8 * Reach;
					Kind.Uneven = .35;
				}
			}
			// The low plants of the open country, each kind by the height of its tall ones: until those are so many points high (-FarPlantPx=).
			// They ended at 45 to 120 m, up to seven points tall, and that was the edge one saw standing in a meadow. (Only with -FarPlants, until judged by itself.)
			if (FParse::Param(FCommandLine::Get(), TEXT("FarPlants")))
			{
				double Points = 2.; FParse::Value(FCommandLine::Get(), TEXT("FarPlantPx="), Points); Points = FMath::Clamp(Points, 1., 12.);
				const auto Carry = [&Kinds, Points](const char* Layer, const double TallM)
				{
					if (TallM < .15) { return; } // (litter, twigs and moss are the ground's own picture before that)
					const FString Name = UTF8_TO_TCHAR(Layer);
					for (FCoverKind& Kind : Kinds)
					{
						if (Name != Kind.Name) { continue; }
						const double Reach = FMath::Min(.8 * TallM * 1000. / Points, 900.);
						if (Reach > Kind.RangeM) { Kind.RangeM = Reach; Kind.FadeStartM = .8 * Reach; }
						Kind.Uneven = .35; Kind.bEachEnds = true;
					}
				};
				for (int32 Q = 0; Q < int32(planet::MeadowPlant::Count); ++Q) { const auto& Habit = planet::habitOf(static_cast<planet::MeadowPlant>(Q)); Carry(Habit.layer, Habit.highM); }
				for (int32 Q = 0; Q < int32(planet::WoodPlant::Count); ++Q) { const auto& Habit = planet::habitOf(static_cast<planet::WoodPlant>(Q)); if (static_cast<planet::WoodPlant>(Q) != planet::WoodPlant::Foot) { Carry(Habit.layer, Habit.highM); } }
			}
		}
		return Kinds;
	}

	// How often a mesh is picked among those of its kind, where it should not be an even draw.
	float CoverMeshWeight(const FString& Name, const bool bMegascans)
	{
		float Weight = 1.f;
		if (Name.Contains(TEXT("grass_near_tall")) || Name.Contains(TEXT("rooibos")))
		{
			Weight = 1.5f;
		}
		else if (Name.Contains(TEXT("flower_heliophila")))
		{
			Weight = 2.0f;
		}
		else if (Name.Contains(TEXT("Stump")) || Name.Contains(TEXT("stump")))
		{
			// (Two of them were scanned with the bare ground they stand in: a brown heap on any floor but their own.)
			Weight = Name.Contains(TEXT("tree_stump_0")) && !FParse::Param(FCommandLine::Get(), TEXT("PriorWoodFloor")) ? 0.f : 0.20f;
		}
		else if (Name.Contains(TEXT("root_cluster")) || Name.Contains(TEXT("TreeFallen")))
		{
			// (A clod of earth with a cut edge. On a flat floor it lies there like a thing laid down.)
			Weight = FParse::Param(FCommandLine::Get(), TEXT("PriorWoodFloor")) ? 1.f : 0.f;
		}
		else if (Name.Contains(TEXT("grass_near_mid")) || Name.Contains(TEXT("dead_tree_trunk")))
		{
			Weight = 0.5f;
		}
		return bMegascans ? Weight * 2.f : Weight;
	}

	// Only instantiate the solid base of the closest stems.
	constexpr double TrunkRangeM = 130.0;

	constexpr double TreeScatterEdgeM = 200.0;
	// Assemble 4x4 of the same scatter nodes per component. Wider forests
	// retain the exact trunk locations with fewer per-species HISM trees.
	constexpr int32 TreeCellShift = 2;
	constexpr double TreeSpacingM = 13.8; // airy old-growth spacing & dappled sunlight gaps (~20% fewer instances than 12.4 m)

	planet::ScatterLayer MakeForestScatterLayer()
	{
		planet::ScatterLayer Forest = planet::forestLayer();
		Forest.spacingM = TreeSpacingM;
		// The scatter's variant number is used as a random draw; which tree it means depends on the climate.
		Forest.variantCount = 4096;
		return Forest;
	}

	// Streaming radius controls CPU placement work, independent of renderer LOD.
	// In flight the trees must be there before they are flown over (-FlightWoods). Measured on 26 December: over closed woods 100 % of what lay nearer than eight kilometres was paint, since a
	// cell of trees was dear, waited for the last ground under it, and found one hand to plant it as long as any ground was missing.
	bool FlightWoods() { static const bool bOn = PlanetUnreal::Bundled(TEXT("FlightWoods")); return bOn; }
	bool FlightTiles() { static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("FlightTiles")); return bOn; } // (what it does: above FlightAimS)
	// A square of painted wood with edges like a ruler stood for a minute among real trees (t37w, 30 December). Its trees were made and waited, not for good land but for the last tile: seen from 700 m
	// up a square 400 m ahead counted as one at the feet, and farther out it was asked how large the tile is, not how far it is off. And a single tree over the finished tile kept its square away
	// for good, 8 of 47 in the mountains. Now a square asks only whether its trees would hang or be buried, the land it waits for comes first, and what is still wrong when all is made goes a step finer.
	// (-PriorSeenFirst takes it away: after a leap first the land that fills the picture, then what is far too coarse in it, then the rest. A hundred stand-ins behind the eye and beyond the horizon came before the one tile of
	// 49 km under the whole middle distance was refined, and a hundred finished squares of trees waited for it: painted woods for 25 seconds.)
	bool SeenFirst() { static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorSeenFirst")); return bOn; }
	bool LandForWoods() { static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("LandForWoods")); return bOn; } // (until seen)
	// Farther away than this a cell of trees stands on the net it was judged on; nearer it is made again on the land itself, while its trees are still small on the screen.
	double NetTreesFrom();
	// (-LightSteps: after a leap the land comes in steps, and every step in between was made with pictures as fine as if it were to stay; one hand of four even made such tiles finer that were gone a second
	// later. The steps come with pictures a quarter as large, as in fast flight, and only what stays is made finer. Until seen.)
	bool LightSteps() { static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("LightSteps")); return bOn; }
	// The land's gullies and ribs are in its heights, but a tile's picture of slopes held 5 to 10 points of the screen in one of its own, so mountains looked soft like paint from 200 m to 5 km. With nothing else to do
	// the steep tiles in view get a picture two and then four times as fine, asked of the land itself and not of the tile's mesh. The switch may name how far, in metres.
	double FineReliefM()
	{
		static const double M = [] { float To = 0.f; FParse::Value(FCommandLine::Get(), TEXT("-FineRelief="), To); return To > 0.f ? double(To) : FParse::Param(FCommandLine::Get(), TEXT("FineRelief")) ? 7000. : 0.; }();
		return M;
	}
	bool SeatedWoods() { static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorSeatedWoods")) && FlightWoods(); return bOn; } // (PlanetSeats.inl; seen on 31 December)
	double NetTreesFrom() { return SeatedWoods() ? 600. : 1400.; } // (a seat takes up what the net is off)

	double TreeRangeM(const double AltitudeM)
	{
		const double FadeEndM = TreeFadeEndCm * 0.01;
		// A valley can expose the opposite slope all the way to the tree
		// fade. Switching to the shorter ground radius cut a visible line.
		static const bool bOld = FParse::Param(FCommandLine::Get(), TEXT("PriorTreeReach"));
		if (OpenFieldDraw() && !bOld)
		{
			static const double StreamRadius = [FadeEndM]()
			{
				// Eight kilometres: a tree is still two points tall there. Against six that costs 3 to 5 ms a frame on a T4 and up to 1 GB of video memory,
				// so the lower two settings for plants keep six. (-ForestStreamM=6000: as before 25 December)
				const bool bWhole = FParse::Param(FCommandLine::Get(), TEXT("WholeView"));
				float Requested = !bWhole ? 4500.f : Scalability::GetQualityLevels().FoliageQuality <= 1 ? 6000.f : 8000.f;
				FParse::Value(FCommandLine::Get(),TEXT("ForestStreamM="),Requested);
				if (bWhole) { Requested = FMath::Max(Requested, 6000.f); }
				return FMath::Clamp(double(Requested),FadeEndM,12000.); // (over 8 km only on the command line, to measure the paint against real trees)
			}();
			return StreamRadius;
		}
		if (AltitudeM > FadeEndM) { return 0.; }
		return bOld ? FMath::Clamp(1350.0 + AltitudeM * 18.0, 1350.0, FadeEndM) : FadeEndM;
	}

	// The quadtree nodes at Level within RangeM of a point on the ground, seamlessly crossing
	// cube-face edges and 3-face corners so trees and rocks never drop along face seams.
	TArray<planet::NodeId> NodesAround(const planet::Vec3d& GroundDir, const double RadiusM, const int Level, const double RangeM)
	{
		std::vector<planet::NodeId> RawNodes;
		planet::nodesWithinRange(GroundDir, RadiusM, Level, RangeM, RawNodes);
		TArray<planet::NodeId> Nodes;
		Nodes.Reserve(static_cast<int32>(RawNodes.size()));
		for (const planet::NodeId& Node : RawNodes)
		{
			Nodes.Add(Node);
		}
		return Nodes;
	}

	// Calls Visit for each of the 4^Shift nodes, Shift levels down, that tile Cell.
	template <typename FVisit>
	void ForEachNodeOf(const planet::NodeId& Cell, const int32 Shift, FVisit&& Visit)
	{
		const uint32 Across = 1u << Shift;
		for (uint32 Y = 0; Y < Across; ++Y)
		{
			for (uint32 X = 0; X < Across; ++X)
			{
				planet::NodeId Node;
				Node.face = Cell.face;
				Node.level = static_cast<uint8>(Cell.level + Shift);
				Node.x = (Cell.x << Shift) + X;
				Node.y = (Cell.y << Shift) + Y;
				Visit(Node);
			}
		}
	}

	// Where a cell's components sit: on the ground at the middle of the cell.
	planet::Vec3d CellOriginM(const planet::TerrainModel& Terrain, const planet::NodeId& Cell)
	{
		const planet::Vec3d Dir = planet::nodeCenterDirection(Cell);
		const double GroundH = Terrain.heightAt(Dir);
		return Dir * (Terrain.radiusM() + (Terrain.params().living ? FMath::Max(GroundH, 0.0) : GroundH));
	}

	// Upright on the planet, turned by Yaw about the local vertical.
	FQuat UprightRotation(const FVector& Up, const float YawRad)
	{
		return FRotationMatrix::MakeFromZ(Up).ToQuat() * FQuat(FVector::UpVector, YawRad);
	}

	// Conservative deep-ocean fast skip for Ocean worlds (Pelagos): if a cell's 3x3 sample grid
	// (center, 4 corners, 4 edge midpoints) is entirely deep open-ocean seafloor (< -40 m), no
	// terrestrial tree, grass, flower, or shoreline rock can exist inside it — avoiding thousands
	// of wasted Terrain.sampleAt() calls over open water around island outposts like Tidewatch.
	bool IsDeepOceanCell(const planet::TerrainModel& Terrain, const planet::NodeId& Cell, const double CellEdgeM)
	{
		if (CellEdgeM > 260.0)
		{
			return false;
		}
		const planet::NodeBounds B = planet::nodeBounds(Cell);
		const double DeepFloorM = -40.0;
		for (int32 Iy = 0; Iy < 3; ++Iy)
		{
			const double V = B.v0 + B.size * (0.5 * static_cast<double>(Iy));
			for (int32 Ix = 0; Ix < 3; ++Ix)
			{
				const double U = B.u0 + B.size * (0.5 * static_cast<double>(Ix));
				const planet::Vec3d Dir = planet::faceUvToDirection(Cell.face, U, V);
				if (Terrain.heightAt(Dir) > DeepFloorM)
				{
					return false;
				}
			}
		}
		return true;
	}

	// Smooth, deterministic 2-octave 2D value noise in [-1, +1] for organic wavy grass-clearing fringes.
	double ClearingValueNoise2D(const double X, const double Y, const uint64 Seed)
	{
		const int64 Ix = FMath::FloorToInt64(X);
		const int64 Iy = FMath::FloorToInt64(Y);
		const double Fx = X - static_cast<double>(Ix);
		const double Fy = Y - static_cast<double>(Iy);
		const double U = Fx * Fx * (3.0 - 2.0 * Fx);
		const double V = Fy * Fy * (3.0 - 2.0 * Fy);
		const auto HashCorner = [Seed](const int64 Cx, const int64 Cy) -> double
		{
			const uint64 H = planet::mix64(
				(static_cast<uint64>(Cx) * 0x9E3779B97F4A7C15ull)
				^ (static_cast<uint64>(Cy) * 0xBF58476D1CE4E5B9ull)
				^ Seed);
			return planet::hashToUnit(H) * 2.0 - 1.0;
		};
		const double N00 = HashCorner(Ix, Iy);
		const double N10 = HashCorner(Ix + 1, Iy);
		const double N01 = HashCorner(Ix, Iy + 1);
		const double N11 = HashCorner(Ix + 1, Iy + 1);
		const double Nx0 = FMath::Lerp(N00, N10, U);
		const double Nx1 = FMath::Lerp(N01, N11, U);
		return FMath::Lerp(Nx0, Nx1, V);
	}

	double ClearingEdgeNoise2DWithSeeds(const double Xcm, const double Ycm, const uint64 SeedA, const uint64 SeedB)
	{
		const double Broad = ClearingValueNoise2D(Xcm / 220.0, Ycm / 220.0, SeedA);
		const double Fine = ClearingValueNoise2D(Xcm / 75.0, Ycm / 75.0, SeedB);
		return FMath::Clamp(Broad * 0.68 + Fine * 0.32, -1.0, 1.0);
	}

	void LoadMeshes(const TCHAR* Folder, TArray<FAssetData>& OutAssets, const bool bRecursive = false, const bool bRequireSmPrefix = true)
	{
		IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		Registry.ScanPathsSynchronous({FString(Folder)});
		TArray<FAssetData> Found;
		Registry.GetAssetsByPath(FName(Folder), Found, bRecursive);
		const FTopLevelAssetPath StaticMeshClassPath = UStaticMesh::StaticClass()->GetClassPathName();
		Found.RemoveAll([&StaticMeshClassPath, bRequireSmPrefix](const FAssetData& Asset)
		{
			if (Asset.AssetClassPath != StaticMeshClassPath)
			{
				return true;
			}
			return bRequireSmPrefix && !Asset.AssetName.ToString().StartsWith(TEXT("SM_"));
		});
		Found.Sort([](const FAssetData& A, const FAssetData& B) { return A.AssetName.LexicalLess(B.AssetName); });
		OutAssets.Append(Found);
	}

	// --- background work: nothing below this line and above the actor touches Unreal objects ---

	// Build identical mip chains for the live grid and the completed survey.
	void PackSurfaceMaps(const planet::ChunkDetail& Detail, FPlanetPatch& Patch)
	{
		Patch.DetailSize = Detail.size;
		Patch.DetailEast = PlanetUnreal::Direction(Detail.east);
		Patch.DetailNorth = PlanetUnreal::Direction(Detail.north);
		Patch.DetailUp = PlanetUnreal::Direction(Detail.up);
		TArray<uint8>& Top = Patch.DetailMips.AddDefaulted_GetRef();
		Top.SetNumUninitialized(Detail.size * Detail.size * 4);
		for (int32 Texel = 0; Texel < Detail.size * Detail.size; ++Texel)
		{
			// Stored blue, green, red, alpha; the material reads lean east as red (ch 2), north as green (ch 1).
			Top[Texel * 4 + 0] = Detail.texels[Texel * 4 + 2];
			Top[Texel * 4 + 1] = Detail.texels[Texel * 4 + 1];
			Top[Texel * 4 + 2] = Detail.texels[Texel * 4 + 0];
			Top[Texel * 4 + 3] = Detail.texels[Texel * 4 + 3];
		}
		for (int32 Size = Detail.size; Size > 1;)
		{
			const int32 Half = FMath::Max(Size / 2, 1);
			const TArray<uint8>& From = Patch.DetailMips.Last();
			TArray<uint8> Smaller;
			Smaller.SetNumUninitialized(Half * Half * 4);
			for (int32 Y = 0; Y < Half; ++Y)
			{
				for (int32 X = 0; X < Half; ++X)
				{
					const int32 X1 = FMath::Min(X * 2 + 1, Size - 1);
					const int32 Y1 = FMath::Min(Y * 2 + 1, Size - 1);
					const int32 Offsets[4] = {
						(Y * 2 * Size + X * 2) * 4,
						(Y * 2 * Size + X1) * 4,
						(Y1 * Size + X * 2) * 4,
						(Y1 * Size + X1) * 4
					};
					// Linearly average scalar masks (channel 0 = rock, channel 3 = snow/dryness).
					const int32 SumB = From[Offsets[0] + 0] + From[Offsets[1] + 0] + From[Offsets[2] + 0] + From[Offsets[3] + 0];
					const int32 SumA = From[Offsets[0] + 3] + From[Offsets[1] + 3] + From[Offsets[2] + 3] + From[Offsets[3] + 3];
					Smaller[(Y * Half + X) * 4 + 0] = static_cast<uint8>((SumB + 2) / 4);
					Smaller[(Y * Half + X) * 4 + 3] = static_cast<uint8>((SumA + 2) / 4);

					// Renormalize the 3D tangent-space normal vector (R = east, G = north, U = sqrt(1 - e^2 - n^2))
					// across the 2x2 footprint to eliminate normal-map mip darkening and crease artifacts.
					double SumEast = 0.0;
					double SumNorth = 0.0;
					double SumUp = 0.0;
					for (int32 SampleIdx = 0; SampleIdx < 4; ++SampleIdx)
					{
						const double LeanNorth = (static_cast<double>(From[Offsets[SampleIdx] + 1]) - 128.0) / 127.0;
						const double LeanEast = (static_cast<double>(From[Offsets[SampleIdx] + 2]) - 128.0) / 127.0;
						const double LeanUp = FMath::Sqrt(FMath::Max(0.0, 1.0 - LeanEast * LeanEast - LeanNorth * LeanNorth));
						SumEast += LeanEast;
						SumNorth += LeanNorth;
						SumUp += LeanUp;
					}
					const double NormLen = FMath::Sqrt(SumEast * SumEast + SumNorth * SumNorth + SumUp * SumUp);
					const double OutEast = NormLen > 1.0e-6 ? SumEast / NormLen : 0.0;
					const double OutNorth = NormLen > 1.0e-6 ? SumNorth / NormLen : 0.0;
					Smaller[(Y * Half + X) * 4 + 1] = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt32(128.0 + 127.0 * OutNorth), 1, 255));
					Smaller[(Y * Half + X) * 4 + 2] = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt32(128.0 + 127.0 * OutEast), 1, 255));
				}
			}
			Patch.DetailMips.Add(MoveTemp(Smaller));
			Size = Half;
		}

		// Pack optional real-Lidar erosion masks (Flow, Talus, Wear, Strata) into PF_B8G8R8A8 mips
		// directly from buildChunkDetail's already-fetched samples (zero extra sampleAt() loops!).
		if (Detail.erosionTexels.size() == static_cast<size_t>(Detail.size) * static_cast<size_t>(Detail.size) * 4u)
		{
			TArray<uint8>& ErosionTop = Patch.ErosionMips.AddDefaulted_GetRef();
			ErosionTop.SetNumUninitialized(Detail.size * Detail.size * 4);
			for (int32 Texel = 0; Texel < Detail.size * Detail.size; ++Texel)
			{
				// PF_B8G8R8A8 layout: byte 0 -> .b (Wear), byte 1 -> .g (Talus), byte 2 -> .r (Flow), byte 3 -> .a (Strata).
				ErosionTop[Texel * 4 + 0] = Detail.erosionTexels[Texel * 4 + 2]; // B = Wear
				ErosionTop[Texel * 4 + 1] = Detail.erosionTexels[Texel * 4 + 1]; // G = Talus
				ErosionTop[Texel * 4 + 2] = Detail.erosionTexels[Texel * 4 + 0]; // R = Flow
				ErosionTop[Texel * 4 + 3] = Detail.erosionTexels[Texel * 4 + 3]; // A = Strata
			}
			for (int32 Size = Detail.size; Size > 1;)
			{
				const int32 Half = FMath::Max(Size / 2, 1);
				const TArray<uint8>& From = Patch.ErosionMips.Last();
				TArray<uint8> Smaller;
				Smaller.SetNumUninitialized(Half * Half * 4);
				for (int32 Y = 0; Y < Half; ++Y)
				{
					for (int32 X = 0; X < Half; ++X)
					{
						const int32 X1 = FMath::Min(X * 2 + 1, Size - 1);
						const int32 Y1 = FMath::Min(Y * 2 + 1, Size - 1);
						const int32 Offsets[4] = {
							(Y * 2 * Size + X * 2) * 4,
							(Y * 2 * Size + X1) * 4,
							(Y1 * Size + X * 2) * 4,
							(Y1 * Size + X1) * 4
						};
						uint8* Dst = &Smaller[(Y * Half + X) * 4];
						for (int32 Ch = 0; Ch < 4; ++Ch)
						{
							const int32 Sum = From[Offsets[0] + Ch] + From[Offsets[1] + Ch]
								+ From[Offsets[2] + Ch] + From[Offsets[3] + Ch];
							Dst[Ch] = static_cast<uint8>((Sum + 2) / 4);
						}
					}
				}
				Patch.ErosionMips.Add(MoveTemp(Smaller));
				Size = Half;
			}
		}
	}

	void BuildPatch(const planet::TerrainModel& Terrain, const planet::BiomeRegistry* Biomes, const bool bAllowWater,
		const planet::NodeId& Node, bool bFieldSurface, bool bIslandCanopy, FPlanetPatch& Patch)
	{
		const double Radius = Terrain.radiusM();
		static const bool bStrataLOD = FParse::Param(FCommandLine::Get(), TEXT("StrataLOD"));
		static const bool bDrafts = !FParse::Param(FCommandLine::Get(), TEXT("NoDrafts"));
		static const bool bPriorEdges = FParse::Param(FCommandLine::Get(), TEXT("PriorEdges")); // (each size of patch with a border of its own, for comparison)
		if (Patch.bPictures)
		{
			// The patch stands already with pictures of half the fineness: only the full ones are made, for the same mesh.
			planet::ChunkMesh Mesh;
			planet::ChunkMeshParams MeshParams;
			if (bStrataLOD) { MeshParams = planet::strataLandscape(Terrain, Node); }
			else { MeshParams.resolution = planet::landscapeResolution(Terrain, Node); }
			MeshParams.sharedEdge = !bPriorEdges;
			const int64 Us0 = LoadCosts::Now();
			planet::buildChunkMesh(Terrain, Node, MeshParams, Mesh);
			const int64 Us1 = LoadCosts::Now();
			planet::ChunkDetail Detail;
			Detail.keepGround = true;
			planet::buildChunkDetail(Terrain, Node, planet::chunkDetailResolution(Node, Radius, MeshParams), Detail, &Mesh, true);
			const int64 Us2 = LoadCosts::Now();
			PackSurfaceMaps(Detail, Patch);
			CountryGround::Pack(Terrain, Node, Detail, Mesh, Patch);
			LoadCosts::Us[LoadCosts::Mesh] += Us1 - Us0;
			LoadCosts::Us[LoadCosts::Slopes] += Us2 - Us1;
			LoadCosts::Us[LoadCosts::Colours] += LoadCosts::Now() - Us2;
			return;
		}
		if (Biomes)
		{
			const planet::Vec3d CenterDir = planet::nodeCenterDirection(Node);
			const planet::TerrainSample CenterSample = Terrain.sampleAt(CenterDir, 20.0);
			const double CenterSlope = Terrain.slopeDegAt(CenterDir, 8.0);
			Patch.Biome = Biomes->resolveAt(Terrain, CenterDir, CenterSample, CenterSlope);
		}
		planet::ChunkMesh Mesh;
		planet::ChunkMeshParams MeshParams;
		Mesh.keepSamples = CountryGround::On(Terrain);
		if (bStrataLOD) { MeshParams = planet::strataLandscape(Terrain, Node); }
		else { MeshParams.resolution = planet::landscapeResolution(Terrain, Node); }
		MeshParams.sharedEdge = !bPriorEdges;
		MeshParams.skirts = !FParse::Param(FCommandLine::Get(), TEXT("NoSkirts")); // (to look at the joins bare)
		// A steep patch has a middle two or four times finer than its edge, and up to sixteen times the heights to work out: in flight
		// that was four fifths of all the work, and the ground ahead was still missing when the ship came. So it stands with a coarse
		// middle first. The edge is the same in both (planet_lab rims), so the fine one takes its place without a seam.
		if (bDrafts && !Patch.bWhole && !Patch.bAtOnce && MeshParams.strataEdge > 0 && MeshParams.resolution > MeshParams.strataEdge && CountryGround::On(Terrain) && Terrain.nature()->rockWalls <= 0.
			&& Terrain.wildAt(planet::nodeCenterDirection(Node)) >= 1.)
		{
			MeshParams.resolution = MeshParams.strataEdge;
			Patch.bDraft = Patch.bCoarse = true;
		}
		const int64 Us0 = LoadCosts::Now();
		planet::buildChunkMesh(Terrain, Node, MeshParams, Mesh);
		if (FlightTiles() || LandForWoods()) { Patch.Error = static_cast<float>(planet::landError(Terrain, Node)); }
		const int64 Us1 = LoadCosts::Now();
		const bool bLivingArden = Terrain.params().terrainKind == planet::EPlanetTerrainKind::Earthlike && Terrain.params().living;
		const bool bMeadow = FieldCover() == EFieldCover::Meadow && bLivingArden;
		const bool bGrassSites = FullFrameGrass() && bLivingArden;
		static const bool bShelteredMeadow = !FParse::Param(FCommandLine::Get(), TEXT("PriorSedge"))
			&& !FParse::Param(FCommandLine::Get(), TEXT("NoWoodland")) && !FParse::Param(FCommandLine::Get(), TEXT("NoDuff"));

		Patch.OriginCm = PlanetUnreal::Position(Mesh.origin);
		if (const double Edge = planet::nodeEdgeLengthM(Node, Radius); FineReliefM() > 0. && CountryGround::On(Terrain) && Edge > 80. && Edge < 7000. && Mesh.surfaceVertexCount > 0)
		{
			auto Slim = MakeShared<planet::ChunkMesh, ESPMode::ThreadSafe>();
			Slim->node = Mesh.node; Slim->origin = Mesh.origin; Slim->broad = Mesh.broad; Slim->steep = Mesh.steep;
			if (!Mesh.steep.empty()) { Slim->normals.assign(Mesh.normals.begin(), Mesh.normals.begin() + Mesh.surfaceVertexCount); }
			Slim->surfaceVertexCount = Mesh.surfaceVertexCount; Slim->cellSizeM = Mesh.cellSizeM;
			Slim->heights.assign(1, *std::max_element(Mesh.heights.begin(), Mesh.heights.begin() + Mesh.surfaceVertexCount)); // (its top tells whether snow can lie at all)
			double Sum = 0.;
			for (uint32 V = 0; V < Mesh.surfaceVertexCount; ++V) { Sum += 1. - FMath::Square(planet::dot(planet::toDouble(Mesh.normals[V]), planet::normalized(Mesh.origin + planet::toDouble(Mesh.positions[V])))); }
			Patch.Slim.Mesh = Slim;
			Patch.Slim.Steep = float(FMath::Sqrt(FMath::Max(Sum, 0.) / Mesh.surfaceVertexCount));
		}
		if (SeatedWoods())
		{
			Patch.Drawn = MakeShared<FDrawnLand, ESPMode::ThreadSafe>();
			Patch.Drawn->Cells = MeshParams.resolution;
			Patch.Drawn->HeightM.SetNumUninitialized(FMath::Square(MeshParams.resolution + 1));
			for (int32 V = 0; V < Patch.Drawn->HeightM.Num(); ++V) { Patch.Drawn->HeightM[V] = float(planet::length(Mesh.origin + planet::toDouble(Mesh.positions[V])) - Radius); }
		}
		const FVector SnapCm(FMath::FloorToDouble(Patch.OriginCm.X / TextureSnapCm) * TextureSnapCm,
			FMath::FloorToDouble(Patch.OriginCm.Y / TextureSnapCm) * TextureSnapCm,
			FMath::FloorToDouble(Patch.OriginCm.Z / TextureSnapCm) * TextureSnapCm);

		const int32 VertexCount = static_cast<int32>(Mesh.positions.size());
		const int32 PerSide = MeshParams.resolution + 1;
		if (bFieldSurface && bLivingArden)
		{
			Patch.FieldGround = MakeShared<planet::grass::PagePatch, ESPMode::ThreadSafe>();
			Patch.FieldGround->node = Node;
			Patch.FieldGround->origin = Mesh.origin;
			Patch.FieldGround->resolution = MeshParams.resolution;
			Patch.FieldGround->vertices.resize(Mesh.surfaceVertexCount);
			// (-GrassGroundLater: what grows on each point is worked out when the grass comes near, by the worker that lays it. The open ground's own pictures
			// say all the rest, and nearly every tile laid from a fast ship is gone again before any blade is due on it.)
			static const bool bGrassLater = FParse::Param(FCommandLine::Get(), TEXT("GrassGroundLater"));
			if (bGrassLater && CountryGround::On(Terrain))
			{
				auto Raw = std::make_shared<planet::grass::PageGround>();
				Raw->masks.resize(Mesh.surfaceVertexCount); Raw->heights.resize(Mesh.surfaceVertexCount); Raw->waters.resize(Mesh.surfaceVertexCount); Raw->slopes.resize(Mesh.surfaceVertexCount);
				Raw->fineM = planet::askedFineM(Mesh);
				Patch.FieldGround->later = MoveTemp(Raw);
			}
		}
		Patch.Vertices.SetNumUninitialized(VertexCount);
		Patch.Normals.SetNumUninitialized(VertexCount);
		Patch.Weights.SetNumUninitialized(VertexCount);
		Patch.TextureOriginM = SnapCm * .01;
		Patch.UV0.SetNumUninitialized(VertexCount);
		Patch.UV1.SetNumUninitialized(VertexCount);
		Patch.UV2.SetNumUninitialized(VertexCount);
		Patch.UV3.SetNumUninitialized(VertexCount);
		bool bHasWater = false;
		const double FineM = planet::askedFineM(Mesh);
		const bool bOpenGround = CountryGround::On(Terrain);
		planet::grass::PageGround* const Later = Patch.FieldGround ? Patch.FieldGround->later.get() : nullptr;
		for (int32 V = 0; V < VertexCount; ++V)
		{
			const planet::Vec3d Local = planet::toDouble(Mesh.positions[V]);
			const planet::Vec3d Normal = planet::toDouble(Mesh.normals[V]);
			const planet::Vec3d Dir = planet::normalized(Mesh.origin + Local);
			planet::TerrainSample At;
			At.heightM = static_cast<double>(Mesh.heights[V]);
			At.waterHeightM = static_cast<double>(Mesh.waters[V]);
			// Use the same drainage, scree and exposed-ridge inputs as the
			// trees. Reuse the sample taken at this tile's displayed LOD.
			Mesh.masks[V].applyToGround(At);
			const double SlopeDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(planet::dot(Normal, Dir), -1.0, 1.0)));
			bHasWater = bHasWater || (bAllowWater && At.underWater());

			Patch.Vertices[V] = PlanetUnreal::Position(Local);
			Patch.Normals[V] = PlanetUnreal::Direction(Normal);
			if (V >= static_cast<int32>(Mesh.surfaceVertexCount) && FParse::Param(FCommandLine::Get(), TEXT("SkirtsUp")))
			{
				// (To see the skirts for what they are: stood up out of the ground instead of hung under it.)
				Patch.Vertices[V] = PlanetUnreal::Position(Local + Dir * (Mesh.cellSizeM * 6.0));
			}

			// Keep the vertex channels for older ground material packages. Current
			// terrain derives metres from the full-precision local position.
			const FVector P = (Patch.OriginCm + Patch.Vertices[V] - SnapCm) * 0.01;
			// (Four pairs of numbers can ride on a vertex: the position takes three numbers, the
			// climate two, and the last pair says where the vertex is on the patch's detail picture.)
			Patch.UV0[V] = FVector2D(P.X, P.Y);

			// (The open ground takes its layers from its own pictures; only the grass still asks where the trees' shade falls.)
			const planet::GroundMix Mix = bOpenGround && (!Patch.FieldGround || Later) && !bGrassSites && !bMeadow ? planet::GroundMix() : planet::groundMixAt(Terrain, Dir, At, SlopeDeg, FineM);
			// Only the combined rock + snow fraction is needed for the
			// weight denominator. Their separate masks come from Detail.
			// Alpha carries a signed lake/river bank height every 2 cm,
			// independently of the biome, slope, and rock material.
			const double Bank = At.waterHeightM > .1 ? At.heightM-At.waterHeightM : 3.;
			Patch.Weights[V] = FLinearColor(static_cast<float>(Mix.forestFloor),
				static_cast<float>(FMath::Clamp(Mix.rock + Mix.snow,0.,1.)),static_cast<float>(Mix.sand),
				static_cast<float>(FMath::Clamp((128.+Bank*50.)/255.,0.,1.)));
			if (bOpenGround) { Patch.Weights[V].G = float(planet::canopyToneAt(Terrain, Dir, At.heightM, Terrain.nature() && Terrain.nature()->woodCountry > 0. ? Mesh.cellSizeM : 0.)); Patch.Weights[V].R = Terrain.paintedAges ? float(.8 * planet::standAgeAt(Terrain, Dir)) : 0.f; } // (red over .9 marks the rock skin; below it the age of the wood)
			Patch.UV1[V] = FVector2D(P.Z, Mix.dryness);
			if (bIslandCanopy)
			{
				// The Ocean variant consumes the two free meadow channels.
				// Preserve UV2 for the original litter, beach and signed water heights.
				const auto Grove = planet::island::grove(Terrain, Dir, At, SlopeDeg);
				Patch.UV0[V] = FVector2D(Grove.chance, Grove.suitability);
			}
			if (Later)
			{
				if (V < static_cast<int32>(Mesh.surfaceVertexCount))
				{
					Patch.FieldGround->vertices[V].offset = Mesh.positions[V];
					Later->masks[V] = Mesh.masks[V]; Later->heights[V] = Mesh.heights[V]; Later->waters[V] = Mesh.waters[V]; Later->slopes[V] = SlopeDeg;
				}
			}
			else if (Patch.FieldGround)
			{
				// The geometric and optical forms are driven by one site and the
				// same moisture, growth and tree shelter on the visible terrain.
				const auto Site = planet::meadowSiteAt(Terrain, Biomes, Dir, At, SlopeDeg, FineM);
				const auto Field = planet::meadowFootprintForSite(Terrain, Site, Dir, At, Mix.forest, Mesh.cellSizeM, bShelteredMeadow);
				Patch.UV0[V] = FVector2D(Field.projectedDensity,Field.pasture);
				Patch.UV1[V].X = Field.aspect;
				if (V < static_cast<int32>(Mesh.surfaceVertexCount))
				{
					Patch.FieldGround->vertices[V] = {Mesh.positions[V],float(Site.density),float(Site.pasture),float(Mix.forest),float(At.flowMask),float(Site.fresh)};
				}
			}
			else if (bGrassSites)
			{
				// A site count is independent of the blade width and the lens.
				// Deposit growth on each tile after interpolation on the drawn mesh.
				const auto Site = planet::meadowSiteAt(Terrain, Biomes, Dir, At, SlopeDeg, FineM);
				Patch.UV0[V] = FVector2D(Site.density, Site.pasture);
				Patch.UV1[V].X = At.flowMask;
			}
			else if (bMeadow)
			{
				// New materials derive their projection from the precise position.
				// The three free components now carry the field the walker sees.
				const auto Field = planet::meadowFootprintAt(Terrain, Biomes, Dir, At, SlopeDeg, Mix.forest, Mesh.cellSizeM, bShelteredMeadow);
				Patch.UV0[V] = FVector2D(Field.projectedDensity, Field.pasture);
				Patch.UV1[V].X = Field.aspect;
			}
			Patch.UV2[V] = FVector2D(Mix.forest, At.heightM);
			const int32 Surface = static_cast<int32>(Mesh.surfaceVertexCount);
			if (V < Surface)
			{
				Patch.UV3[V] = FVector2D((V % PerSide) / static_cast<double>(PerSide - 1), (V / PerSide) / static_cast<double>(PerSide - 1));
			}
			else
			{
				// A skirt vertex hangs from a border vertex and looks the same; buildChunkMesh lays the skirts out as four
				// aprons and then four curtains, each set in this order: bottom, right, top (right to left), left (top to bottom).
				const int32 K = (V - Surface) % PerSide;
				const bool bPlaced = !Mesh.places.empty(); // (a border with more points than its land: every vertex past the grid says itself where it is)
				const int32 Strip = bPlaced ? Mesh.places[V - Surface].side : ((V - Surface) / PerSide) % 4;
				const int32 Last = PerSide - 1;
				const double I = bPlaced ? Mesh.places[V - Surface].column : Strip == 0 ? K : Strip == 1 ? Last : Strip == 2 ? Last - K : 0;
				const double J = bPlaced ? Mesh.places[V - Surface].row : Strip == 0 ? 0 : Strip == 1 ? K : Strip == 2 ? Last : Last - K;
				// (In the open country its place runs on past the edge, which tells the material that this is a strip and lets the
				// scans go on over it; the pictures end at the edge.)
				const double Past = bOpenGround ? 1.6 * (MeshParams.strataEdge > 0 ? MeshParams.resolution / MeshParams.strataEdge : 1) / Last : 0.;
				Patch.UV3[V] = FVector2D(I / Last + (Strip == 1 ? Past : Strip == 3 ? -Past : 0.),
					J / Last + (Strip == 2 ? Past : Strip == 0 ? -Past : 0.));
			}
		}

		std::vector<uint8_t> Hangs; // (triangles that would stand before a rock wall: PlanetCliff.h)
		if (bOpenGround && Terrain.nature()->rockWalls > 0.)
		{
			planet::CliffSkin Skin;
			planet::buildCliffSkin(Terrain, Node, Mesh, Skin);
			if (!Skin.indices.empty())
			{
				const int32 Surface = static_cast<int32>(Mesh.surfaceVertexCount), Last = PerSide - 1;
				for (int32 V = 0; V < VertexCount; ++V)
				{
					// (The land goes down behind the skin, and the strips at its edge with it.)
					int32 On = V;
					if (V >= Surface)
					{
						const int32 K = (V - Surface) % PerSide, Strip = ((V - Surface) / PerSide) % 4;
						On = (Strip == 0 ? 0 : Strip == 1 ? K : Strip == 2 ? Last : Last - K) * PerSide + (Strip == 0 ? K : Strip == 1 ? Last : Strip == 2 ? Last - K : 0);
					}
					Patch.Vertices[V] -= PlanetUnreal::Direction(planet::normalized(Mesh.origin + planet::toDouble(Mesh.positions[V]))) * (100. * Skin.sinkM[On]);
				}
				Hangs = std::move(Skin.hangs);
				const int32 Many = static_cast<int32>(Skin.positions.size());
				Patch.RockVertices.SetNumUninitialized(Many); Patch.RockNormals.SetNumUninitialized(Many); Patch.RockColors.SetNumUninitialized(Many);
				Patch.RockMarks.SetNumUninitialized(Many); Patch.RockTones.SetNumUninitialized(Many); Patch.RockHeights.SetNumUninitialized(Many); Patch.RockPlaces.SetNumUninitialized(Many);
				for (int32 V = 0; V < Many; ++V)
				{
					const float* Mark = &Skin.marks[size_t(V) * 4];
					Patch.RockVertices[V] = PlanetUnreal::Position(planet::toDouble(Skin.positions[V]));
					Patch.RockNormals[V] = PlanetUnreal::Direction(planet::toDouble(Skin.normals[V]));
					Patch.RockMarks[V] = FVector2D(Mark[0], Mark[1]);
					Patch.RockTones[V] = FVector2D(Mark[2], Mark[3]);
					Patch.RockHeights[V] = FVector2D(0., Skin.heights[V]);
					Patch.RockPlaces[V] = FVector2D(Skin.uvs[size_t(V) * 2], Skin.uvs[size_t(V) * 2 + 1]);
					Patch.RockColors[V] = FLinearColor(1.f, .5f, Skin.shares[V], 1.f);
				}
				Patch.RockTriangles.SetNumUninitialized(static_cast<int32>(Skin.indices.size()));
				for (int32 I = 0; I < Patch.RockTriangles.Num(); ++I) { Patch.RockTriangles[I] = static_cast<int32>(Skin.indices[I]); }
			}
		}

		// Geometry and final control maps travel together. Waiting for an
		// idle flight queue to sharpen a visible patch can starve indefinitely.
		const int64 Us2 = LoadCosts::Now();
		planet::ChunkDetail Detail;
		Detail.keepGround = CountryGround::On(Terrain);
		// Every texel asks for the whole land, and that is most of what loading costs. A great patch comes with a quarter of them
		// first, and is drawn finer when nothing else waits (SharpenPatches). Where the mesh lends its own samples there is no need.
		int32 DetailSize = planet::chunkDetailResolution(Node, Radius, MeshParams);
		if (bDrafts && !Patch.bWhole && !Patch.bAtOnce && bOpenGround && DetailSize > 64 && Mesh.samples.empty()) { DetailSize = 64; Patch.bDraft = true; }
		// (-FlightTiles: from a fast ship a near tile comes with pictures of 32 points to a side, which is what its parent showed of this ground, and gets the full ones when hands are free. The ground is
		// asked for at every point of them, four thousand times where the mesh takes a thousand: with their colours they were more than half of a tile's work.)
		static const bool bPassing = !FParse::Param(FCommandLine::Get(), TEXT("FullPassing"));
		if (bPassing && bDrafts && Patch.bPassing && !Patch.bWhole && bOpenGround && DetailSize == 64) { DetailSize = 32; Patch.bDraft = true; }
		planet::buildChunkDetail(Terrain, Node, DetailSize, Detail, &Mesh, bOpenGround);
		const int64 Us3 = LoadCosts::Now();
		PackSurfaceMaps(Detail, Patch);
		if (CountryGround::On(Terrain)) { CountryGround::Pack(Terrain, Node, Detail, Mesh, Patch); }
		LoadCosts::Us[LoadCosts::Mesh] += Us1 - Us0;
		LoadCosts::Us[LoadCosts::Rest] += Us2 - Us1;
		LoadCosts::Us[LoadCosts::Slopes] += Us3 - Us2;
		LoadCosts::Us[LoadCosts::Colours] += LoadCosts::Now() - Us3;

		const std::vector<uint32_t>& Drawn = Mesh.land.empty() ? Mesh.indices : Mesh.land;
		const int32 IndexCount = static_cast<int32>(Drawn.size());
		Patch.Triangles.Reset(IndexCount);
		for (int32 I = 0; I + 2 < IndexCount; I += 3)
		{
			const int32 A = static_cast<int32>(Drawn[I]), B = static_cast<int32>(Drawn[I + 1]), D = static_cast<int32>(Drawn[I + 2]);
			if (size_t(I / 3) < Hangs.size() && Hangs[size_t(I / 3)]) { continue; }
			Patch.Triangles.Append({A, B, D});
		}

		if (bHasWater)
		{
			// The water: the same patch laid on the surface of the sea or river, without the
			// skirt. Where a vertex has no water its surface stays safely under the ground: strictly
			// flat at sea level (0.0) on ocean patches so low beaches & islets never get diagonal
			// white water tears, and safely below freshwater level on inland lake/river patches.
			const int32 SurfaceVertices = static_cast<int32>(Mesh.surfaceVertexCount);
			const int32 SurfaceIndices = static_cast<int32>(Mesh.surfaceIndexCount);
			Patch.SeaVertices.SetNumUninitialized(SurfaceVertices);
			Patch.SeaNormals.SetNumUninitialized(SurfaceVertices);
			// A packed tangent basis can quantize the radial coordinate by
			// kilometres at this radius. Use the three previously empty UV
			// pairs for coarse and fine parts of a unit vector, both small
			// enough for the half-precision procedural vertex buffer.
			for (auto& Axis : Patch.OceanAxis) { Axis.SetNumUninitialized(SurfaceVertices); }
			Patch.CurrentMps.SetNumZeroed(SurfaceVertices);
			Patch.SeaColors.SetNumUninitialized(SurfaceVertices);
			// On patches holding an inland lake or river, keep dry cliff/bank vertices safely below the
			// water surface rather than jumping up to Height - 3 m (which creates vertical water combs).
			double PatchFreshFloor = 0.0;
			bool bHasFreshWater = false;
			for (int32 V = 0; V < SurfaceVertices; ++V)
			{
				const double W = static_cast<double>(Mesh.waters[V]);
				if (W > 0.5)
				{
					PatchFreshFloor = bHasFreshWater ? FMath::Min(PatchFreshFloor, W) : W;
					bHasFreshWater = true;
				}
			}
			// How open the sea is changes over kilometres: asked for on a wide grid, closer on the large patches, whose surf is still seen from 4 km up.
			const int32 Wide = planet::nodeEdgeLengthM(Node, Radius) < 12000. ? 8 : 24;
			TArray<double> Open;
			static const bool bShelter = !FParse::Param(FCommandLine::Get(), TEXT("PriorSurf"));
			if (bShelter && Terrain.nature() && planet::nodeEdgeLengthM(Node, Radius) < 60000.)
			{
				const planet::NodeBounds Box = planet::nodeBounds(Node);
				for (int32 J = 0; J <= Wide; ++J) { for (int32 I = 0; I <= Wide; ++I) { Open.Add(Terrain.openWaterAt(planet::faceUvToDirection(Node.face, Box.u0 + Box.size * I / Wide, Box.v0 + Box.size * J / Wide))); } }
			}
			// How far the quays of a city shut the water in, asked of the land as it stands with the city: 1 in its river, 0 on the open front and in coves
			// between natural rock. It goes on top of Closed (which is 1 all round the city), where a sea material that does not know it reads 1 as before.
			TArray<double> Quays;
			int32 QuayWide = 0;
			static const bool bHarbour = !FParse::Param(FCommandLine::Get(), TEXT("PriorHarbourWater"));
			if (const double EdgeM = planet::nodeEdgeLengthM(Node, Radius); bHarbour && !Open.IsEmpty() && EdgeM < 12000.)
			{
				const planet::TerrainModel::Site* City = nullptr;
				for (const planet::TerrainModel::Site& Site : Terrain.sites()) { if (Site.terraceField.gridW > 0 && planet::length(Site.dir - planet::nodeCenterDirection(Node)) * Radius < Site.radiusM + 1500. + EdgeM) { City = &Site; } }
				const planet::NodeBounds Box = planet::nodeBounds(Node);
				QuayWide = City ? FMath::Clamp(FMath::CeilToInt(EdgeM / 150.), 8, 48) : 0;
				for (int32 K = 0; City && K < (QuayWide + 1) * (QuayWide + 1); ++K)
				{
					const planet::Vec3d At = planet::faceUvToDirection(Node.face, Box.u0 + Box.size * (K % (QuayWide + 1)) / QuayWide, Box.v0 + Box.size * (K / (QuayWide + 1)) / QuayWide);
					const planet::Vec3d East = planet::normalized(planet::cross(FMath::Abs(At.z) < .98 ? planet::Vec3d(0., 0., 1.) : planet::Vec3d(1., 0., 0.), At)), North = planet::cross(At, East);
					double Sum = 0.;
					int32 Met = 0, Built = 0;
					for (int32 Way = 0; Way < 16 && Sum < .28 * 16.; ++Way) // (every fifth way round, so that open sea is known after a few)
					{
						const double Turn = UE_DOUBLE_TWO_PI * (Way * 5 % 16) / 16., Rim = 800.;
						double Seen = 0.;
						for (const double Far : {60., 130., 220., 330., 460., 620., Rim})
						{
							const planet::Vec3d Hit = planet::normalized(At + (East * FMath::Cos(Turn) + North * FMath::Sin(Turn)) * (Far / Radius));
							if (Terrain.heightAt(Hit, 30.) > .5)
							{
								const planet::Vec3d Off = Hit - City->dir;
								double Floor = 0., Share = 0.;
								++Met;
								Built += planet::TerrainModel::sampleTerraceFieldAt(City->terraceField, planet::dot(Off, City->east) * Radius, planet::dot(Off, City->north) * Radius, Floor, Share) && Share > .5;
								break;
							}
							Seen = Far;
						}
						Sum += Seen / Rim;
					}
					Quays.Add((1. - FMath::SmoothStep(.14, .28, Sum / 16.)) * FMath::SmoothStep(.5, .8, double(Built) / FMath::Max(Met, 1)));
				}
			}
			// (On a wide tile that holds a lake or a river too, every dry corner was taken for lake water: the last triangle of the sea before
			// the coast rose toward the lake's level and was painted as dark as a lake, straight-edged shards round every island from orbit. A dry corner
			// that touches the sea and no lake lies at the sea's level, as on tiles without a lake. Back with -PriorFarShore.)
			static const bool bFarShore = !FParse::Param(FCommandLine::Get(), TEXT("PriorFarShore"));
			TArray<uint8> Touches; // 1: a corner of the sea, 2: of a lake or river
			if (bFarShore && bHasFreshWater && Mesh.cellSizeM > 100.)
			{
				Touches.SetNumZeroed(SurfaceVertices);
				for (int32 I = 0; I + 2 < SurfaceIndices; I += 3)
				{
					uint8 Of = 0;
					for (int32 K = 0; K < 3; ++K)
					{
						const double W = static_cast<double>(Mesh.waters[Mesh.indices[I + K]]);
						if (W > planet::kNoWaterM * .5) { Of |= W > .5 ? 2 : W < .02 ? 1 : 0; }
					}
					for (int32 K = 0; K < 3; ++K) { Touches[Mesh.indices[I + K]] |= Of; }
				}
			}
			for (int32 V = 0; V < SurfaceVertices; ++V)
			{
				const planet::Vec3d Dir = planet::normalized(Mesh.origin + planet::toDouble(Mesh.positions[V]));
				const double Height = static_cast<double>(Mesh.heights[V]);
				const double Water = static_cast<double>(Mesh.waters[V]);
				const double DryLevel = bHasFreshWater && !(!Touches.IsEmpty() && Touches[V] == 1)
					? FMath::Min(Height - 4.0, PatchFreshFloor - 2.0)
					: 0.0;
				const double Level = Water > planet::kNoWaterM * 0.5 ? Water : DryLevel;
				Patch.SeaVertices[V] = PlanetUnreal::Position(Dir * (Radius + Level) - Mesh.origin);
				Patch.SeaNormals[V] = PlanetUnreal::Direction(Dir);
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					const double Scaled = Patch.SeaNormals[V][Axis] * 1024.;
					const double Whole = FMath::RoundToDouble(Scaled);
					Patch.OceanAxis[Axis][V] = FVector2D(Whole, Scaled-Whole);
				}
				// Pass the same bathymetry to both water shaders. The signed
				// inshore channel interpolates through zero on sloping beaches.
				// A coarser second channel covers open water down to 3.8 km.
				const double Depth = Level - Height;
				if (Water > .1 && Depth > -1. && Mesh.cellSizeM < 48.)
				{
					planet::Vec3d Drift, FreeSurface;
					const auto Channel = Terrain.currentAt(Dir,Drift,FreeSurface);
					if (Channel.found && FMath::Abs(Channel.waterHeightM-Water) < 1.)
					{
						const FVector& Radial = Patch.SeaNormals[V];
						const FVector Pole = FMath::Abs(Radial.Z) < .98 ? FVector::UpVector : FVector::ForwardVector;
						const FVector Across = Pole.Cross(Radial).GetSafeNormal();
						const FVector Speed = PlanetUnreal::Direction(Drift);
						Patch.CurrentMps[V] = FVector2D(Speed.Dot(Across),Speed.Dot(Radial.Cross(Across)));
						// The UV basis remains radial. Use the physical water
						// gradient only for the local lighting normal.
						Patch.SeaNormals[V] = PlanetUnreal::Direction(FreeSurface);
					}
				}
				if (Level <= .02)
				{
					// The surf follows the lie of the ground as a wave feels it, over some ninety metres, not every hump.
					double Felt = Depth;
					if (Depth > -8. && Depth < 26. && Terrain.nature()) { Felt = FMath::Lerp(-Terrain.heightAt(Dir, FMath::Max(90., 2. * Mesh.cellSizeM)), Depth, .35); }
					double Closed = 0.;
					if (!Open.IsEmpty())
					{
						const double X = FMath::Min(Wide * double(V % PerSide) / (PerSide - 1), Wide - 1e-6), Y = FMath::Min(Wide * double(V / PerSide) / (PerSide - 1), Wide - 1e-6);
						const int32 I = static_cast<int32>(X), J = static_cast<int32>(Y); const double* At = &Open[J * (Wide + 1) + I];
						Closed = 1. - FMath::BiLerp(At[0], At[1], At[Wide + 1], At[Wide + 2], X - I, Y - J);
						if (!Quays.IsEmpty())
						{
							const double U = X * QuayWide / Wide, W = Y * QuayWide / Wide;
							const int32 A = FMath::Min(static_cast<int32>(U), QuayWide - 1), B = FMath::Min(static_cast<int32>(W), QuayWide - 1);
							const double* Q = &Quays[B * (QuayWide + 1) + A];
							Closed += FMath::SmoothStep(.9, 1., Closed) * FMath::BiLerp(Q[0], Q[1], Q[QuayWide + 1], Q[QuayWide + 2], U - A, W - B);
						}
					}
					Patch.CurrentMps[V] = FVector2D(FMath::Clamp(Felt, -60., 500.), Closed);
				}
				Patch.SeaColors[V] = FLinearColor(static_cast<float>(FMath::Clamp(Level, 0., 1.)),
					static_cast<float>(FMath::Clamp((Depth + 51.) / 306., 0., 1.)),
					static_cast<float>(FMath::Clamp(Depth / 3825., 0., 1.)),
					// Signed shore depth. Keep zero at byte 128 and 1 cm
					// resolution on either side of every water crossing.
					static_cast<float>(FMath::Clamp((128. + Depth*100.)/255., 0., 1.)));
			}
			Patch.SeaTriangles.SetNumUninitialized(SurfaceIndices);
			for (int32 I = 0; I < SurfaceIndices; ++I)
			{
				Patch.SeaTriangles[I] = static_cast<int32>(Mesh.indices[I]);
			}
		}
	}

	// Picks a tree mesh for a place strictly matching the planet archetype:
	// - Ocean (Pelagos): 100% Tropical/Island trees (Kind == 3: island_tree_01/02/03, jacaranda, tree_small_02).
	// - Alpine (Vesper): 100% Cold Boreal Conifers (Kind == 1: fir, pine, fir_tree_01, fir_sapling_medium).
	// - Earthlike (Arden): authentic northern temperate broadleaf (0) + conifer (1) + dry (2) mix (no tropical island trees).
	int32 PickTree(const FPlanetStream& Stream, const double TemperatureC, const double Moisture, const double DrawKind, const double DrawMesh, const double Needles = -1.)
	{
		const int32 MeshCount = Stream.TreeWeight.Num();
		int32 Order[4];
		if (Stream.Archetype == EPlanetArchetype::Ocean)
		{
			Order[0] = 3; Order[1] = 0; Order[2] = 2; Order[3] = 1;
		}
		else if (Stream.Archetype == EPlanetArchetype::Alpine)
		{
			Order[0] = 1; Order[1] = 0; Order[2] = 2; Order[3] = 3;
		}
		else
		{
			const double DryShare = 1.0 - FMath::SmoothStep(0.30, 0.50, Moisture);
			const double ConiferShare = Needles >= 0. ? Needles : 1.0 - FMath::SmoothStep(8.0, 19.0, TemperatureC);
			if (DrawKind < DryShare)
			{
				Order[0] = 2; Order[1] = 0; Order[2] = 1; Order[3] = 3;
			}
			else if ((DrawKind - DryShare) / FMath::Max(1.0 - DryShare, 1e-6) < ConiferShare)
			{
				Order[0] = 1; Order[1] = 0; Order[2] = 2; Order[3] = 3;
			}
			else
			{
				Order[0] = 0; Order[1] = 1; Order[2] = 2; Order[3] = 3;
			}
		}
		// The wanted kind, or the next best that exists.
		for (const int32 Kind : Order)
		{
			double Total = 0.0;
			for (int32 Index = 0; Index < MeshCount; ++Index)
			{
				Total += Stream.TreeKind[Index] == Kind ? Stream.TreeWeight[Index] : 0.0;
			}
			if (Total <= 0.0)
			{
				continue;
			}
			double Remaining = DrawMesh * Total;
			int32 Last = 0;
			for (int32 Index = 0; Index < MeshCount; ++Index)
			{
				if (Stream.TreeKind[Index] != Kind)
				{
					continue;
				}
				Last = Index;
				Remaining -= Stream.TreeWeight[Index];
				if (Remaining <= 0.0)
				{
					return Index;
				}
			}
			return Last;
		}
		return 0;
	}

	// Deterministic tropical archipelago tree scatter for Ocean worlds (Pelagos):
	// keeps curving white sand beaches & sandbar spits crisp and clean below 1.15 m, crowns tiny
	// sandy cays with 1-4 swaying palms on their central mound, and carpets larger tropical island
	// interiors with lush, continuous palm & island-tree canopies.
	void ScatterOceanTreeNode(const planet::TerrainModel& Terrain, const planet::NodeId& Node,
		std::vector<planet::ScatterInstance>& OutInstances)
	{
		const double Radius = Terrain.radiusM();
		const planet::NodeBounds Bounds = planet::nodeBounds(Node);
		const double EdgeM = planet::nodeEdgeLengthM(Node, Radius);
		constexpr double OceanTreeSpacingM = planet::island::spacingM;
		const int32 GridCells = FMath::Clamp(FMath::RoundToInt32(EdgeM / OceanTreeSpacingM), 1, 256);
		const double CellUv = Bounds.size / static_cast<double>(GridCells);

		const uint64 LayerKey = (static_cast<uint64>(Terrain.params().seed) << 32) | 109ull;
		const uint64 NodeSeed = planet::mix64(planet::packNodeId(Node) ^ planet::mix64(LayerKey));

		auto NextUnit = [](uint64& State) -> double
		{
			State = planet::mix64(State);
			return planet::hashToUnit(State);
		};

		for (int32 Cy = 0; Cy < GridCells; ++Cy)
		{
			for (int32 Cx = 0; Cx < GridCells; ++Cx)
			{
				const uint64 CellIdx = static_cast<uint64>(Cy) * static_cast<uint64>(GridCells) + static_cast<uint64>(Cx);
				uint64 RngState = NodeSeed + CellIdx * 0x9E3779B97F4A7C15ull;

				const double JitterU = 0.12 + 0.76 * NextUnit(RngState);
				const double JitterV = 0.12 + 0.76 * NextUnit(RngState);
				const double KeepDraw = NextUnit(RngState);
				const double YawDraw = NextUnit(RngState);
				const double ScaleDraw = NextUnit(RngState);
				const double VariantDraw = NextUnit(RngState);

				const double U = Bounds.u0 + CellUv * (static_cast<double>(Cx) + JitterU);
				const double V = Bounds.v0 + CellUv * (static_cast<double>(Cy) + JitterV);
				const planet::Vec3d Dir = planet::faceUvToDirection(Node.face, U, V);

				const planet::TerrainSample Sample = Terrain.sampleAt(Dir);
				if (Sample.underWater())
				{
					continue;
				}
				const double AboveM = planet::heightAboveWaterM(Sample);
				const double SlopeDeg = Terrain.slopeDegAt(Dir);
				const double MinTreeAltM = planet::island::lowWaterLimitM(SlopeDeg);
				const double Density = planet::island::grove(Terrain, Dir, Sample, SlopeDeg).chance;
				if (KeepDraw >= Density)
				{
					continue;
				}

				const double IsletScaleFactor = 0.80 + 0.26 * planet::smoothstep(MinTreeAltM, 6.5, AboveM);
				const double TreeScale = FMath::Lerp(0.80, 1.28, ScaleDraw) * IsletScaleFactor;

				planet::ScatterInstance Inst;
				Inst.position = Dir * (Radius + Sample.heightM);
				Inst.up = planet::toFloat(Dir);
				Inst.yawRad = static_cast<float>(YawDraw * 2.0 * planet::kPi);
				Inst.scale = static_cast<float>(TreeScale);
				const uint32 Pick = static_cast<uint32>(VariantDraw * 4096.0);
				Inst.variant = Pick < 4096u ? Pick : 4095u;
				OutInstances.push_back(Inst);
			}
		}
	}

	// Picks a weighted mesh index from a per-biome pool, returning INDEX_NONE if empty.
	int32 PickWeightedFromPool(const TArray<int32>& Pool, const TArray<float>& Weights, const double UnitDraw)
	{
		if (Pool.IsEmpty() || Pool.Num() != Weights.Num())
		{
			return INDEX_NONE;
		}
		double Total = 0.0;
		for (const float W : Weights)
		{
			Total += W;
		}
		if (Total <= 0.0)
		{
			return Pool[0];
		}
		double Rem = FMath::Clamp(UnitDraw, 0.0, 0.999999) * Total;
		for (int32 i = 0; i < Pool.Num(); ++i)
		{
			Rem -= Weights[i];
			if (Rem <= 0.0)
			{
				return Pool[i];
			}
		}
		return Pool.Last();
	}

	// Rendering and nearby collision both resolve the same weighted, biome-filtered stand.
	// A biome that rejects a tree must also reject its invisible collision cylinder.
	int32 TreeMeshAt(const FPlanetStream& Stream, const planet::ScatterInstance& Tree, const planet::Vec3d& Dir,
		const planet::ScatterGround* Ground)
	{
		if (Stream.bCones)
		{
			return 0;
		}
		const planet::TerrainModel& Terrain = *Stream.Model;
		const double Radius = Terrain.radiusM();
		const planet::BiomeRegistry* Biomes = Stream.BiomeRegistry.Get();
		const bool bOceanWorld = Stream.Archetype == EPlanetArchetype::Ocean;
		const bool bHasBiomeTreePools = Biomes && !bOceanWorld
			&& Stream.BiomeTreeMeshes.Num() == static_cast<int32>(planet::ERuntimeBiomeId::Count);
		const double DrawKind = static_cast<double>(Tree.variant % 64u) / 64.0;
		// Trees of a kind grow together: across a stand a few hundred metres wide only a
		// narrow band of the species is drawn from, and the band shifts from stand to stand.
		const double Stand = planet::standDrawAt(Terrain, Dir);
		// A minority of trees use the whole species range. This keeps the boundaries
		// of a stand irregular and makes room for saplings among mature trees.
		const double Sample = static_cast<double>(Tree.variant / 64u) / 64.0;
		const double DrawMesh = DrawKind < 0.24 ? Sample : FMath::Frac(Stand * 2.3 + Sample * 0.50);

		int32 PickedTreeIdx = INDEX_NONE;
		// (-WholeView) In the open country kinds stand together in patches, needles here and leaves there, as the far wood is painted.
		if (CountryGround::WholeView() && Stream.Archetype == EPlanetArchetype::Earthlike && CountryGround::LandDecides(Terrain, Dir))
		{
			const planet::Climate Climate = Terrain.climateAt(Dir, planet::length(Tree.position) - Radius);
			return PickTree(Stream, Climate.temperatureC, Climate.moisture, DrawKind, DrawMesh, .04 + .92 * planet::needleShare(Terrain, Dir, Climate.temperatureC));
		}
		if (bHasBiomeTreePools)
		{
			const planet::TerrainSample TreeSample = Ground ? Ground->sample : Terrain.sampleAt(Dir);
			const planet::ResolvedBiome Resolved = Biomes->resolveAt(Terrain, Dir, TreeSample,
				Ground ? Ground->slopeDeg : Terrain.slopeDegAt(Dir));
			const uint64 EdgeHash = planet::mix64(static_cast<uint64>(Tree.variant) * 0x9E3779B97F4A7C15ull
				^ static_cast<uint64>(FMath::RoundToInt32(Tree.yawRad * 4096.0f)));
			const double EdgeDraw = planet::hashToUnit(EdgeHash);
			const planet::ERuntimeBiomeId ActiveBiome = (EdgeDraw < static_cast<double>(Resolved.primaryWeight))
				? Resolved.primary
				: Resolved.secondary;
			if (const planet::BiomeDefinition* Def = Biomes->findBiome(ActiveBiome))
			{
				// (Where the older map knows no kind the climate picks one. The desert's trees are a kind of cover, not a wood.)
				const bool bOpenCountry = Stream.Archetype == EPlanetArchetype::Earthlike && CountryGround::LandDecides(Terrain, Dir);
				if (!Def->slot(planet::EBiomeScatterSlot::Trees).enabled && !bOpenCountry)
				{
					return INDEX_NONE;
				}
				const int32 BIdx = static_cast<int32>(ActiveBiome);
				PickedTreeIdx = PickWeightedFromPool(Stream.BiomeTreeMeshes[BIdx], Stream.BiomeTreeWeights[BIdx], DrawMesh);
				if (PickedTreeIdx == INDEX_NONE && !bOpenCountry)
				{
					return INDEX_NONE;
				}
			}
		}
		if (PickedTreeIdx == INDEX_NONE)
		{
			const double HeightM = planet::length(Tree.position) - Radius;
			const planet::Climate Climate = Terrain.climateAt(Dir, HeightM);
			PickedTreeIdx = PickTree(Stream, Climate.temperatureC, Climate.moisture, DrawKind, DrawMesh);
		}
		return PickedTreeIdx;
	}

	struct FTreePlacement
	{
		planet::TreeShape Shape;
		FQuat Rotation;
		FVector Base;
	};

	// Renderer and collision stream on different grids. Both start at the same
	// world-space root and use the same roll, independent of visit order or LOD.
	FTreePlacement PlaceTree(const FPlanetStream& Stream, int32 Index, const planet::ScatterInstance& Tree,
		const FVector& Up, const FVector& Foot)
	{
		const FPlanetStream::FTreeAsset& Asset = Stream.TreeAssets[Index];
		const uint64 Angle = static_cast<uint64>(FMath::RoundToInt32(Tree.yawRad * 65536.f));
		const double Draw = planet::hashToUnit(planet::mix64((Angle << 16) ^ Tree.variant));
		const planet::TreeShape Shape = planet::shapeTree(Asset.Kind, Asset.HeightM, Tree.scale, Draw);
		return {Shape, UprightRotation(Up, Tree.yawRad) * FQuat(FVector::RightVector, Shape.leanRad),
			Foot - Up * (Shape.sinkM * 100.)};
	}

	// The mesh of this kind that is nearest in size, so that no sapling is a shrunken veteran; among those that fit, by lot.
	int32 StandMeshAt(const FPlanetStream& Stream, const planet::StandTree& Tree)
	{
		const auto Pick = [&](const bool bDead, const planet::Wood Wood)
		{
			int32 Best = INDEX_NONE;
			double Least = TNumericLimits<double>::Max();
			for (int32 Index = 0; Index < Stream.TreeAssets.Num(); ++Index)
			{
				const FPlanetStream::FTreeAsset& Asset = Stream.TreeAssets[Index];
				if (Asset.Wood != Wood || Asset.bDead != bDead) { continue; }
				const double Lot = planet::hashToUnit(planet::mix64((static_cast<uint64>(Tree.at.variant) << 8) + static_cast<uint64>(Index)));
				double Off = FMath::Max(0.0, FMath::Abs(FMath::Loge(double(Tree.heightM) / Asset.HeightM)) - 0.30) + 0.12 * Lot;
				// (And in build: a wide old one is not drawn as a pole.)
				if (!bDead && Stream.Model->nature() && Stream.Model->nature()->oldWoods > 0.) { Off += 0.6 * FMath::Max(0.0, FMath::Abs(FMath::Loge(Tree.crownM * Asset.HeightM / (Tree.heightM * Asset.CrownM))) - 0.22); }
				if (Off < Least) { Least = Off; Best = Index; }
			}
			return Best;
		};
		if (Tree.dead)
		{
			// (Without their bark and leaves the broad kinds are much alike.)
			for (const planet::Wood Wood : {Tree.wood, Tree.wood == planet::Wood::Spruce ? planet::Wood::Spruce : planet::Wood::Hornbeam, planet::Wood::Oak})
			{
				if (const int32 Dead = Pick(true, Wood); Dead != INDEX_NONE) { return Dead; }
			}
			if (Tree.fallen) { return INDEX_NONE; }
		}
		const int32 Own = Pick(false, Tree.wood);
		return Own == INDEX_NONE && Tree.wood == planet::Wood::Beech ? Pick(false, planet::Wood::Hornbeam) : Own;
	}

	FTreePlacement PlaceStandTree(const FPlanetStream& Stream, const int32 Index, const planet::StandTree& Tree, const FVector& Up, const FVector& Foot)
	{
		const uint64 Id = static_cast<uint64>(Tree.at.variant);
		const double Lot = planet::hashToUnit(planet::mix64(Id * 7919u + 3u)), Other = planet::hashToUnit(planet::mix64(Id * 104729u + 5u));
		const double Tall = Tree.heightM / Stream.TreeAssets[Index].HeightM;
		planet::TreeShape Shape;
		Shape.vertical = Tall;
		Shape.radial = Tall * (0.90 + 0.22 * Lot);
		Shape.leanRad = (Other - 0.5) * (Tree.dead ? 0.16 : 0.07);
		Shape.sinkM = 0.04 + FMath::Min(.10, .04 * Tree.heightM) + 0.012 * Tree.heightM; // (a hand deeper than its foot asks for: on the edge of a bank the drawn ground lies below the plain height)
		Shape.trunkDiameterM = planet::stemM(Tree) * 1.25;
		Shape.postHeightM = FMath::Min(6.0, 0.6 * double(Tree.heightM));
		if (Tree.fallen)
		{
			// Laid along the ground, a third sunk in, and turned about its own length.
			const FVector To = PlanetUnreal::Direction(planet::Vec3d{Tree.fallTo.x, Tree.fallTo.y, Tree.fallTo.z});
			Shape.postHeightM = 0.7 * Tree.heightM;
			return {Shape, FQuat::FindBetweenNormals(Up, To) * UprightRotation(Up, Tree.at.yawRad), Foot + Up * (Shape.trunkDiameterM * 17.)};
		}
		if (Tree.crownM * Stream.TreeAssets[Index].HeightM > 0. && Stream.Model->nature() && Stream.Model->nature()->oldWoods > 0.)
		{
			Shape.radial *= FMath::Clamp(Tree.crownM * Stream.TreeAssets[Index].HeightM / (Tree.heightM * Stream.TreeAssets[Index].CrownM), .88, 1.25);
		}
		return {Shape, UprightRotation(Up, Tree.at.yawRad) * FQuat(FVector::RightVector, Shape.leanRad), Foot - Up * (Shape.sinkM * 100.)};
	}

	void BuildTreeCell(const FPlanetStream& Stream, const planet::NodeId& Cell, FPlanetCell& Out)
	{
		const planet::TerrainModel& Terrain = *Stream.Model;
		const planet::BiomeRegistry* Biomes = Stream.BiomeRegistry.Get();
		const double Radius = Terrain.radiusM();
		const planet::Vec3d OriginM = CellOriginM(Terrain, Cell);
		Out.OriginCm = PlanetUnreal::Position(OriginM);
		Out.Transforms.SetNum(Stream.TreeWeight.Num());
		if (Biomes)
		{
			const planet::Vec3d CellDir = planet::nodeCenterDirection(Cell);
			const planet::TerrainSample CellSample = Terrain.sampleAt(CellDir, 15.0);
			Out.DominantBiome = Biomes->resolveAt(Terrain, CellDir, CellSample, Terrain.slopeDegAt(CellDir, 6.0)).primary;
		}

		planet::ScatterLayer Forest = MakeForestScatterLayer();
		Forest.yields = Stream.bStands && !Stream.bCones;
		const std::shared_ptr<const planet::StandSites> Sites = Stream.bStands ? planet::standSites(Terrain, Cell, TreeCellShift, SeatedWoods() && Out.bByNet ? 2 : 1) : nullptr; // (19 of 20 trees are the same, and a square is made in half the time)
		const bool bOceanWorld = Stream.Archetype == EPlanetArchetype::Ocean;
		std::vector<planet::ScatterInstance> Instances;
		std::vector<planet::ScatterGround> Grounds;
		std::vector<planet::StandTree> Stand;
		const bool bSeated = SeatedWoods() && !Stream.bCones;
		if (bSeated) { Out.Feet.SetNum(Out.Transforms.Num()); }
		const planet::NodeBounds Whole = planet::nodeBounds(Cell);
		const auto Foot3 = [&](const planet::Vec3d& At)
		{
			const planet::FaceUv Uv = planet::directionToFaceUv(planet::normalized(At));
			return FTreeFoot{uint16(FMath::Clamp(65535. * (Uv.u - Whole.u0) / Whole.size + .5, 0., 65535.)), uint16(FMath::Clamp(65535. * (Uv.v - Whole.v0) / Whole.size + .5, 0., 65535.)), float(planet::length(At) - Radius)};
		};
		ForEachNodeOf(Cell, TreeCellShift, [&](const planet::NodeId& Node)
		{
			Instances.clear();
			Grounds.clear();
			if (bOceanWorld)
			{
				if (IsDeepOceanCell(Terrain, Node, planet::nodeEdgeLengthM(Node, Radius)))
				{
					return;
				}
				ScatterOceanTreeNode(Terrain, Node, Instances);
			}
			else
			{
				planet::scatterForestNode(Terrain, Node, Forest, Instances, &Grounds);
			}
			for (size_t Index=0; Index<Instances.size(); ++Index)
			{
				const auto& Tree=Instances[Index];
				const planet::Vec3d Dir = planet::normalized(Tree.position);
				const FVector Up = PlanetUnreal::Direction(Dir);
				const FVector Foot = PlanetUnreal::Position(Tree.position - OriginM);
				if (Stream.bCones)
				{
					// The engine's cone is 1 m tall and wide, centred on its middle.
					const FQuat Rotation = UprightRotation(Up, Tree.yawRad);
					const double HeightM = 11.0 * Tree.scale * 1.30;
					const double WidthM = 4.8 * Tree.scale * 1.30;
					Out.Transforms[0].Add(FTransform(Rotation, Foot + Up * ((HeightM * 0.5 + 0.8) * 100.0), FVector(WidthM, WidthM, HeightM)));
					continue;
				}
				if (Stream.bStands && planet::standsRule(Terrain, Dir)) { continue; }
				const int32 PickedTreeIdx = TreeMeshAt(Stream, Tree, Dir, Index<Grounds.size() ? &Grounds[Index] : nullptr);
				if (PickedTreeIdx == INDEX_NONE)
				{
					continue;
				}
				const FTreePlacement Pose = PlaceTree(Stream, PickedTreeIdx, Tree, Up, Foot);
				Out.Transforms[PickedTreeIdx].Add(FTransform(Pose.Rotation, Pose.Base,
					FVector(Pose.Shape.radial, Pose.Shape.radial, Pose.Shape.vertical)));
				if (bSeated) { Out.Feet[PickedTreeIdx].Add(Foot3(Tree.position)); }
			}
			if (!Stream.bStands) { return; }
			Stand.clear();
			planet::scatterStands(Terrain, Node, Stand, Sites.get(), Out.bByNet);
			for (const planet::StandTree& Tree : Stand)
			{
				const int32 Index = StandMeshAt(Stream, Tree);
				if (Index == INDEX_NONE) { continue; }
				const FVector Up = PlanetUnreal::Direction(planet::normalized(Tree.at.position));
				const FTreePlacement Pose = PlaceStandTree(Stream, Index, Tree, Up, PlanetUnreal::Position(Tree.at.position - OriginM));
				Out.Transforms[Index].Add(FTransform(Pose.Rotation, Pose.Base, FVector(Pose.Shape.radial, Pose.Shape.radial, Pose.Shape.vertical)));
				if (bSeated) { Out.Feet[Index].Add(Foot3(Tree.at.position)); }
			}
		});
		if (!LandForWoods()) { return; }
		// Where its land will be judged. (Here and not in the picture: it is a walk over a thousand trees.)
		const planet::NodeBounds Box = planet::nodeBounds(Cell);
		double High[16], Low[8]; planet::Vec3d Top[16], Deep[8];
		for (double& One : High) { One = -1.; }
		for (double& One : Low) { One = 1.e30; }
		for (const TArray<FTransform>& Kind : Out.Transforms)
		{
			for (const FTransform& Tree : Kind)
			{
				const planet::Vec3d Stands = PlanetUnreal::ToPlanetPosition(Out.OriginCm + Tree.GetLocation()), Dir = planet::normalized(Stands);
				const planet::FaceUv Uv = planet::directionToFaceUv(Dir);
				const int32 I = FMath::Clamp(int32(4. * (Uv.u - Box.u0) / Box.size), 0, 3), J = FMath::Clamp(int32(4. * (Uv.v - Box.v0) / Box.size), 0, 3);
				const double Rises = planet::length(Stands);
				if (Rises > High[I + 4 * J]) { High[I + 4 * J] = Rises; Top[I + 4 * J] = Dir; }
				if (Rises < Low[I / 2 + 2 * J]) { Low[I / 2 + 2 * J] = Rises; Deep[I / 2 + 2 * J] = Dir; }
			}
		}
		for (int32 Part = 0; Part < 16; ++Part) { if (High[Part] > 0.) { Out.Places.Add(Top[Part]); } }
		Out.Tops = Out.Places.Num();
		for (int32 Part = 0; Part < 8; ++Part) { if (Low[Part] < 1.e29) { Out.Places.Add(Deep[Part]); } }
		for (const planet::Vec3d& At : Out.Places) { Out.PlaceLand.Add(float(Terrain.heightAt(At, 8.))); }
	}

	// Tree trunks as plain posts, for bumping into: the same trees BuildTreeCell places, one
	// scatter node at a time. Only the ground near the player gets these.
	void BuildTrunkCell(const FPlanetStream& Stream, const planet::NodeId& Cell, FPlanetCell& Out)
	{
		const planet::TerrainModel& Terrain = *Stream.Model;
		const planet::Vec3d OriginM = CellOriginM(Terrain, Cell);
		Out.OriginCm = PlanetUnreal::Position(OriginM);
		Out.Transforms.SetNum(1);
		planet::ScatterLayer Forest = MakeForestScatterLayer();
		Forest.yields = Stream.bStands;
		std::vector<planet::ScatterInstance> Instances;
		std::vector<planet::ScatterGround> Grounds;
		std::vector<planet::StandTree> Stand;
		if (Stream.Archetype == EPlanetArchetype::Ocean)
		{
			if (IsDeepOceanCell(Terrain, Cell, planet::nodeEdgeLengthM(Cell, Terrain.radiusM())))
			{
				return;
			}
			ScatterOceanTreeNode(Terrain, Cell, Instances);
		}
		else
		{
			planet::scatterForestNode(Terrain, Cell, Forest, Instances, &Grounds);
		}
		for (size_t Index=0; Index<Instances.size(); ++Index)
		{
			const auto& Tree=Instances[Index];
			const planet::Vec3d Dir = planet::normalized(Tree.position);
			if (Stream.bStands && planet::standsRule(Terrain, Dir)) { continue; }
			const int32 MeshIndex = TreeMeshAt(Stream, Tree, Dir, Index<Grounds.size() ? &Grounds[Index] : nullptr);
			if (MeshIndex == INDEX_NONE)
			{
				continue;
			}
			const FVector Up = PlanetUnreal::Direction(Dir);
			const FVector Foot = PlanetUnreal::Position(Tree.position - OriginM);
			const FTreePlacement Pose = PlaceTree(Stream, MeshIndex, Tree, Up, Foot);
			const double Width = Pose.Shape.trunkDiameterM;
			const double Height = Pose.Shape.postHeightM;
			Out.Transforms[0].Add(FTransform(Pose.Rotation, Pose.Base + Pose.Rotation.GetUpVector() * (Height * 50.),
				FVector(Width, Width, Height)));
		}
		if (!Stream.bStands) { return; }
		planet::scatterStands(Terrain, Cell, Stand);
		for (const planet::StandTree& Tree : Stand)
		{
			const int32 Index = StandMeshAt(Stream, Tree);
			if (Index == INDEX_NONE || Tree.heightM < 3.0f || Tree.wood == planet::Wood::Hazel) { continue; } // (one walks through bushes)
			const FVector Up = PlanetUnreal::Direction(planet::normalized(Tree.at.position));
			const FTreePlacement Pose = PlaceStandTree(Stream, Index, Tree, Up, PlanetUnreal::Position(Tree.at.position - OriginM));
			// (-SeatedWoods: the tree may stand a little lower for a while, with the coarse land under it. The post reaches down there; it stands on the same spot in any case, for trees go only up and down. One that lies would stick out past its roots.)
			const double Deep = SeatedWoods() && !Tree.fallen ? 4. : 0., Width = Pose.Shape.trunkDiameterM, Height = Pose.Shape.postHeightM + Deep;
			Out.Transforms[0].Add(FTransform(Pose.Rotation, Pose.Base + Pose.Rotation.GetUpVector() * (Height * 50. - Deep * 100.), FVector(Width, Width, Height)));
		}
	}

	// Custom deterministic shoreline & riparian boulder/cobble scatter spanning both coastal beaches
	// (clamped to AboveM >= -0.04 m on wet sand, never out in open surf) and inland freshwater
	// riverbanks/lakeshores at any elevation (AboveM >= -0.14 m along shallow cobble shoals).
	void ScatterShoreRockNode(const planet::TerrainModel& Terrain, const EPlanetArchetype Archetype,
		const planet::NodeId& Node, const planet::ScatterLayer& Rules, std::vector<planet::ScatterInstance>& OutInstances)
	{
		const double Radius = Terrain.radiusM();
		const planet::NodeBounds Bounds = planet::nodeBounds(Node);
		const double EdgeM = planet::nodeEdgeLengthM(Node, Radius);
		const int32 GridCells = FMath::Clamp(FMath::RoundToInt32(EdgeM / Rules.spacingM), 1, 256);
		const double CellUv = Bounds.size / static_cast<double>(GridCells);
		const bool bOceanWorld = Archetype == EPlanetArchetype::Ocean;
		const double MaxCoastAltM = bOceanWorld ? 12.0 : 8.5;

		const uint64 LayerKey = (static_cast<uint64>(Terrain.params().seed) << 32) | static_cast<uint64>(Rules.layerId);
		const uint64 NodeSeed = planet::mix64(planet::packNodeId(Node) ^ planet::mix64(LayerKey));
		const uint32 ClusterSeed = Terrain.params().seed + 7000u + Rules.layerId * 977u;

		auto NextUnit = [](uint64& State) -> double
		{
			State = planet::mix64(State);
			return planet::hashToUnit(State);
		};

		for (int32 Cy = 0; Cy < GridCells; ++Cy)
		{
			for (int32 Cx = 0; Cx < GridCells; ++Cx)
			{
				const uint64 CellIdx = static_cast<uint64>(Cy) * static_cast<uint64>(GridCells) + static_cast<uint64>(Cx);
				uint64 RngState = NodeSeed + CellIdx * 0x9E3779B97F4A7C15ull;

				const double JitterU = 0.1 + 0.8 * NextUnit(RngState);
				const double JitterV = 0.1 + 0.8 * NextUnit(RngState);
				const double KeepDraw = NextUnit(RngState);
				const double YawDraw = NextUnit(RngState);
				const double ScaleDraw = NextUnit(RngState);
				const double VariantDraw = NextUnit(RngState);
				const double AnchorDraw = NextUnit(RngState);

				const double U = Bounds.u0 + CellUv * (static_cast<double>(Cx) + JitterU);
				const double V = Bounds.v0 + CellUv * (static_cast<double>(Cy) + JitterV);
				const planet::Vec3d Dir = planet::faceUvToDirection(Node.face, U, V);

				const planet::TerrainSample Sample = Terrain.sampleAt(Dir);
				const double AboveM = planet::heightAboveWaterM(Sample);
				const bool bFreshWater = Sample.waterHeightM > 0.5;
				const double MinAboveM = bFreshWater ? -0.14 : (bOceanWorld ? -0.06 : -0.04);
				if (AboveM < MinAboveM)
				{
					continue;
				}
				const double CoastalBand = !bFreshWater
					? (1.0 - planet::smoothstep(bOceanWorld ? 1.8 : 2.6, MaxCoastAltM, AboveM))
					: 0.0;
				const double FreshShoreBand = bFreshWater
					? (1.0 - planet::smoothstep(2.2, 4.4, AboveM))
					: 0.0;
				const double RiverBankBand = (Sample.riverDistanceM < 18.0 && AboveM < 6.5)
					? (1.0 - planet::smoothstep(5.5, 16.0, Sample.riverDistanceM)) * (1.0 - planet::smoothstep(3.2, 6.5, AboveM))
					: 0.0;
				const double WaterlineMask = FMath::Max3(CoastalBand, FreshShoreBand, RiverBankBand);
				if (WaterlineMask <= 0.01)
				{
					continue;
				}

				const double SlopeDeg = Terrain.slopeDegAt(Dir);
				if (SlopeDeg >= Rules.maxSlopeDeg)
				{
					continue;
				}

				// Organic 22 m shoal-pocket mask so dense clusters of 4-10 cobbles & anchor boulders
				// form natural rocky gravel bars alternating with mossy grassy/sandy stretches.
				const double ShoalBroad = planet::gradientNoise3(Dir * (Radius / Rules.clusterWavelengthM), ClusterSeed);
				const double ShoalFine = planet::gradientNoise3(Dir * (Radius / 8.5), ClusterSeed + 31u);
				const double ShoalMask = planet::smoothstep(-0.06, 0.34, ShoalBroad * 0.72 + ShoalFine * 0.28);
				// Fade density smoothly right up to the clamped shoreline edge (-0.04 m ocean, -0.14 m freshwater).
				const double ShallowFade = 0.45 + 0.55 * planet::smoothstep(MinAboveM, 0.25, AboveM);

				double Density = Rules.densityScale * WaterlineMask * ShallowFade * (0.06 + 0.94 * ShoalMask);
				Density *= 1.0 - planet::smoothstep(Rules.maxSlopeDeg * 0.65, Rules.maxSlopeDeg, SlopeDeg);
				if (KeepDraw >= Density)
				{
					continue;
				}

				// On a flat coast the land is that low for kilometres: a stone of the shore lies where water is really near, and hardly one
				// of them in a wood.
				if (Terrain.nature() && Terrain.nature()->soilHidesStones > 0. && Terrain.lifeAt(Dir) >= 1.)
				{
					const planet::Vec3d East = planet::normalized(planet::cross(planet::Vec3d(0., 0., 1.), Dir)), North = planet::cross(Dir, East);
					bool bWater = RiverBankBand > .01;
					for (int32 Side = 0; Side < 12 && !bWater; ++Side)
					{
						const double Turn = UE_DOUBLE_TWO_PI * Side / 6. + (Side > 5 ? .52 : 0.), AwayM = Side > 5 ? 30. : 12.;
						bWater = Terrain.sampleAt(planet::normalized(Dir + (East * FMath::Cos(Turn) + North * FMath::Sin(Turn)) * (AwayM / Radius)), 6.).underWater();
					}
					if (!bWater || KeepDraw >= Density * (1. - .8 * planet::forestCoverAt(Terrain, Dir, Sample, SlopeDeg))) { continue; }
				}

				// Wide scale mix (0.28..1.75): bias smaller water-worn cobbles near the water edge
				// with occasional big mossy anchor boulders (1.20..1.75) along the wet shoreline apron.
				double RockScale = 0.0;
				const bool bWaterEdgeZone = AboveM >= MinAboveM && AboveM <= 0.80;
				if (bWaterEdgeZone && ShoalMask > 0.30 && AnchorDraw > (bOceanWorld ? 0.70 : 0.76))
				{
					RockScale = FMath::Lerp(1.20, static_cast<double>(Rules.scaleMax), ScaleDraw);
				}
				else if (bFreshWater && AboveM < -0.05)
				{
					// Skip tiny pebbles that would sit completely submerged below the freshwater waterline.
					continue;
				}
				else if (AboveM < 1.35)
				{
					const double CobbleBias = FMath::Pow(ScaleDraw, 1.85);
					RockScale = FMath::Lerp(static_cast<double>(Rules.scaleMin), 1.15, CobbleBias);
				}
				else
				{
					const double BankBias = FMath::Pow(ScaleDraw, 1.40);
					RockScale = FMath::Lerp(static_cast<double>(Rules.scaleMin), static_cast<double>(Rules.scaleMax) * 0.92, BankBias);
				}

				planet::ScatterInstance Inst;
				Inst.position = Dir * (Radius + Sample.heightM);
				Inst.up = planet::toFloat(Dir);
				Inst.yawRad = static_cast<float>(YawDraw * 2.0 * planet::kPi);
				Inst.scale = static_cast<float>(RockScale);
				const uint32 Variants = Rules.variantCount > 0u ? Rules.variantCount : 1u;
				const uint32 Pick = static_cast<uint32>(VariantDraw * static_cast<double>(Variants));
				Inst.variant = Pick < Variants ? Pick : Variants - 1u;
				OutInstances.push_back(Inst);
			}
		}
	}

	// What lies on the stones of a place: the dust of its ground, moss where it is damp, snow where the ground has it.
	void SkinOfPlace(const planet::TerrainModel& Terrain, const planet::Vec3d& Middle, FPlanetCell& Out)
	{
		const planet::TerrainSample Site = Terrain.sampleAt(Middle, 20.);
		const planet::Vec3d Floor = planet::surfaceColourAt(Terrain, Middle, Site, 4., 20.).ground;
		const planet::Climate Air = Terrain.climateAt(Middle, Site.heightM);
		Out.Floor = FVector3f(float(Floor.x), float(Floor.y), float(Floor.z));
		if (Terrain.params().living)
		{
			// (As planet::rockCoverAt has it: damp and cool under a roof of leaves, and what shows of the stone dark with age.)
			const double Roof = Terrain.nature() && Terrain.nature()->soilHidesStones > 0. && Terrain.lifeAt(Middle) >= 1. ? planet::smoothstep(.08, .55, planet::forestCoverAt(Terrain, Middle, Site, Terrain.slopeDegAt(Middle, 20.))) : 0.;
			Out.Mossy = float(planet::smoothstep(.50, .78, Air.moisture + .20 * Roof) * planet::smoothstep(-3., 4., Air.temperatureC) * (1. - planet::smoothstep(20. + 4. * Roof, 27. + 4. * Roof, Air.temperatureC)));
			if (Roof > 0. && Out.Bedrock.X > 0.f)
			{
				const float Light = (Out.Bedrock.X + Out.Bedrock.Y + Out.Bedrock.Z) / 3.f * .46f;
				Out.Bedrock = FMath::Lerp(Out.Bedrock, FVector3f(1.10f, 1.f, .80f) * Light, .85f * float(Roof));
			}
			Out.Snowy = float(planet::groundDetailAt(Terrain, Middle, Site, 12., 0., 20.).snow);
		}
	}

	void BuildCoverCell(const FPlanetStream& Stream, const int32 KindIndex, const planet::NodeId& Cell, FPlanetCell& Out)
	{
		const planet::TerrainModel& Terrain = *Stream.Model;
		const planet::BiomeRegistry* Biomes = Stream.BiomeRegistry.Get();
		const double Radius = Terrain.radiusM();
		const FCoverKind& Kind = Stream.Kinds[KindIndex];
		const TArray<float>& Weights = Stream.KindWeights[KindIndex];
		double TotalWeight = 0.0;
		for (const float Weight : Weights)
		{
			TotalWeight += Weight;
		}
		const planet::Vec3d OriginM = CellOriginM(Terrain, Cell);
		if (Kind.bGeological && Terrain.nature())
		{
			const planet::Vec3d Middle = planet::nodeCenterDirection(Cell);
			if (Terrain.lifeAt(Middle) >= 1.0)
			{
				// (What this place would look like as a bare face, with no one bed of the rock picked out.)
				const planet::Vec3d Bare = planet::surfaceColourAt(Terrain, Middle, Terrain.sampleAt(Middle, 40.0), 58.0, 40.0).ground;
				Out.Bedrock = FVector3f(static_cast<float>(Bare.x), static_cast<float>(Bare.y), static_cast<float>(Bare.z));
				SkinOfPlace(Terrain, Middle, Out);
			}
		}
		Out.OriginCm = PlanetUnreal::Position(OriginM);
		Out.Transforms.SetNum(Weights.Num());
		Out.Soil.SetNum(Weights.Num());
		if ((!FCString::Strcmp(Kind.Name, TEXT("deadwood")) || !FCString::Strcmp(Kind.Name, TEXT("branch"))) && !Weights.IsEmpty())
		{
			SkinOfPlace(Terrain, planet::nodeCenterDirection(Cell), Out);
		}
		if (FCString::Strcmp(Kind.Name,TEXT("shingle"))==0)
		{
			if (Weights.IsEmpty()) return;
			std::vector<planet::PavementItem> Grains;
			static const bool bRiverStones=FParse::Param(FCommandLine::Get(),TEXT("RiverStones"));
			planet::scatterPavement(Terrain,Cell,Grains,bRiverStones);
			if (Terrain.nature() && Terrain.lifeAt(planet::nodeCenterDirection(Cell)) >= 1.)
			{
				// Gravel is broken from the rock round about and powdered with the ground it lies on: nearly that colour, a little darker.
				const planet::Vec3d Middle = planet::nodeCenterDirection(Cell);
				const planet::TerrainSample Site = Terrain.sampleAt(Middle, 1.);
				const planet::Vec3d Ground = planet::surfaceColourAt(Terrain, Middle, Site, Terrain.slopeDegAt(Middle, 4.), 1.).ground;
				const planet::Vec3d Bare = planet::surfaceColourAt(Terrain, Middle, Terrain.sampleAt(Middle, 40.), 58., 40.).ground;
				const planet::Vec3d Mixed = Ground * .52 + Bare * .28;
				Out.Bedrock = FVector3f(float(Mixed.x), float(Mixed.y), float(Mixed.z));
				SkinOfPlace(Terrain, Middle, Out);
			}
			for (const auto& Grain : Grains)
			{
				const bool bPlant=Grain.kind==planet::PavementKind::DryGrass;
				const auto& Pool=bPlant ? Stream.Straw : Stream.Stones;
				if (Pool.IsEmpty()) continue;
				const auto& Piece=Grain.form;
				const auto& Shape=Pool[Piece.variant % uint32(Pool.Num())];
				const double Width=double(Piece.scale)*100./Shape.WidthCm;
				const FVector Size(Width,Width*Grain.depthScale,Width*Grain.heightScale);
				const FVector Normal=PlanetUnreal::Direction(planet::toDouble(Piece.up));
				const FQuat Orientation=UprightRotation(Normal,Piece.yawRad);
				const FVector Contact=PlanetUnreal::Position(Piece.position-OriginM);
				FVector Root=Shape.AnchorCm;
				Root.Z+=Shape.HeightCm*Grain.sink;
				Out.Transforms[Shape.Index].Emplace(Orientation,Contact-Orientation.RotateVector(Root*Size),Size);
				Out.Soil[Shape.Index].Emplace(bPlant ? .79f : .33f,.2f,0.f,.43f);
			}
			return;
		}
		const bool bFirs = FCString::Strcmp(Kind.Name,TEXT("saplings")) == 0;
		if (bFirs || FCString::Strcmp(Kind.Name,TEXT("litter")) == 0)
		{
			if (Weights.IsEmpty()) return;
			const auto Centre = planet::nodeCenterDirection(Cell);
			const auto Site = Terrain.sampleAt(Centre, 3.);
			if (Biomes)
			{
				Out.DominantBiome = Biomes->resolveAt(Terrain,Centre,Site,Terrain.slopeDegAt(Centre,6.)).primary;
			}
			const bool bPines = Out.DominantBiome == planet::ERuntimeBiomeId::Arden_ConiferHighlands;
			if (bFirs)
			{
				std::vector<planet::ScatterInstance> Plants;
				planet::scatterSaplings(Terrain,Cell,bPines,Plants);
				for (const auto& Tree : Plants)
				{
					const int32 Variant = static_cast<int32>(Tree.variant);
					if (!Weights.IsValidIndex(Variant)) continue;
					const double Height = Stream.KindMeshHeightM[KindIndex][Variant];
					const FVector Up = PlanetUnreal::Direction(planet::toDouble(Tree.up));
					const FVector Root = PlanetUnreal::Position(Tree.position-OriginM) - Up*(2.4+Tree.scale*2.);
					Out.Transforms[Variant].Emplace(UprightRotation(Up,Tree.yawRad),Root,FVector(Tree.scale/Height));
					Out.Soil[Variant].Emplace(.0f,.0f,.0f,.0f);
				}
			}
			else
			{
				std::vector<planet::ForestFloorItem> Floor;
				planet::scatterForestFloor(Terrain,Cell,bPines,Floor,Stream.bStands);
				for (const auto& Item : Floor)
				{
					const auto& Group = Item.form;
					const int32 Variant = static_cast<int32>(Group.variant);
					if (!Weights.IsValidIndex(Variant)) continue;
					const FVector Up = PlanetUnreal::Direction(planet::toDouble(Group.up));
					Out.Transforms[Variant].Emplace(UprightRotation(Up,Group.yawRad),
						PlanetUnreal::Position(Group.position-OriginM),FVector(Group.scale));
					Out.Soil[Variant].Emplace(Item.dryness,Item.shade,Item.phase,Item.age);
				}
			}
			return;
		}
		if (const bool bSlope = FCString::Strncmp(Kind.Name, TEXT("slope"), 5) == 0; bSlope || FCString::Strncmp(Kind.Name, TEXT("wall"), 4) == 0)
		{
			const TArray<FPlanetStream::FCragShape>& Shapes = bSlope ? Stream.FieldRocks : Stream.Crags;
			// (One mesh more than there are scans: what the wind lays behind them.)
			const bool bDrifts = bSlope && Weights.Num() == Shapes.Num() + 1;
			if ((Shapes.Num() != Weights.Num() && !bDrifts) || Weights.IsEmpty()) return;
			std::vector<planet::CragPiece> Pieces;
			// What can be touched is asked for in small cells: of a larger node only what stands in this one.
			const auto Within = [&](const double EdgeM, const auto& Scatter)
			{
				planet::NodeId Node = Cell;
				const int32 Level = FMath::Min<int32>(planet::levelForEdgeLength(Radius, EdgeM), Cell.level);
				while (Node.level > Level) { Node.x >>= 1; Node.y >>= 1; --Node.level; }
				std::vector<planet::CragPiece> All;
				Scatter(Node, All);
				for (const planet::CragPiece& Piece : All)
				{
					if (planet::packNodeId(planet::nodeContaining(planet::normalized(Piece.position), Cell.level)) == planet::packNodeId(Cell)) { Pieces.push_back(Piece); }
				}
			};
			const auto Walls = [&](const planet::NodeId& Node, std::vector<planet::CragPiece>& Found) { planet::scatterCrags(Terrain, Node, Found, true); };
			if (Kind.Rules.layerId == 90) { Walls(Cell, Pieces); }
			else if (!bSlope)
			{
				planet::scatterCrags(Terrain, Cell, Pieces);
				if (Kind.bSolid) { Within(planet::kGreatCragNodeM, Walls); }
			}
			else if (!Kind.bSolid) { planet::scatterFieldRocks(Terrain, Cell, Kind.Rules.layerId == OutcropLayer ? planet::FieldSize::Body : static_cast<planet::FieldSize>(Kind.Rules.layerId - 91), Pieces); }
			else
			{
				for (const planet::FieldSize Size : {planet::FieldSize::Great, planet::FieldSize::Middle, planet::FieldSize::Small, planet::FieldSize::Body})
				{
					Within(planet::fieldNodeEdgeM(Size), [&](const planet::NodeId& Node, std::vector<planet::CragPiece>& Found) { planet::scatterFieldRocks(Terrain, Node, Size, Found); });
				}
			}
			for (const planet::CragPiece& Piece : Pieces)
			{
				if (!Weights.IsValidIndex(Piece.form)) continue;
				const FPlanetStream::FCragShape& Shape = Shapes[Piece.form];
				const double Scale = Piece.scale * Shape.Unit;
				const FVector Up = PlanetUnreal::Direction(Piece.up), Ahead = PlanetUnreal::Direction(Piece.out) * Shape.Front;
				Out.Transforms[Piece.form].Emplace(FRotationMatrix::MakeFromZY(Up, Ahead).ToQuat(),
					PlanetUnreal::Position(Piece.position - OriginM) - Ahead * (Shape.OriginY * Scale), FVector(Scale));
				if (Out.Soil.IsValidIndex(Piece.form))
				{
					// (What it carries is what the ground at its foot carries: country_rock.hlsl.)
					static const bool bSkin = FParse::Param(FCommandLine::Get(), TEXT("RockSkin"));
					const planet::RockCover On = bSkin ? planet::rockCoverAt(Terrain, planet::normalized(planet::length(Piece.asks) > .5 ? Piece.asks : Piece.position), bSlope ? nullptr : &Piece) : planet::RockCover();
					// (And the colour of the ground it stands in, three times eight bits as roots in one number; 0: that of its cell.)
					const auto Eight = [](const double V) { return FMath::Clamp(FMath::RoundToInt32(255. * FMath::Sqrt(FMath::Max(V, 0.))), 1, 255); };
					// (At the sea the snow gives way to the foot's height over the water, and 20: the swell blackens it as far up as it reaches.)
					const double OverSea = planet::length(Piece.position) - Terrain.radiusM();
					const bool bAtSea = bSkin && OverSea < 9. && OverSea > -12. && Terrain.nature() && Stream.Archetype != EPlanetArchetype::Desert;
					Out.Soil[Piece.form].Emplace(float(On.moss), float(On.sand), bAtSea ? float(20. + OverSea) : float(On.snow),
						bSkin && On.bare ? float(Eight(On.stone.x) + 256 * Eight(On.stone.y) + 65536 * Eight(On.stone.z)) : 0.f);
				}
				if (planet::DriftPiece Drift; bDrifts && planet::driftBehind(Terrain, Piece, Drift))
				{
					Out.Transforms.Last().Emplace(FRotationMatrix::MakeFromZX(PlanetUnreal::Direction(Drift.up), PlanetUnreal::Direction(Drift.along)).ToQuat(),
						PlanetUnreal::Position(Drift.position - OriginM), FVector(Drift.lengthM, Drift.widthM, Drift.heightM));
					Out.Soil.Last().Emplace(.0f, .0f, .0f, .0f);
				}
			}
			return;
		}
		if (FCString::Strncmp(Kind.Name, TEXT("wild_"), 5) == 0)
		{
			if (Weights.IsEmpty()) return;
			std::vector<planet::ScatterInstance> Plants;
			planet::scatterLowPlants(Terrain, Cell, static_cast<planet::LowPlant>(Kind.Rules.layerId - 78), Plants);
			for (const planet::ScatterInstance& Plant : Plants)
			{
				const int32 Variant = static_cast<int32>(Plant.variant) * Weights.Num() / 4096;
				const FVector Up = PlanetUnreal::Direction(planet::toDouble(Plant.up));
				Out.Transforms[Variant].Emplace(UprightRotation(Up, Plant.yawRad),
					PlanetUnreal::Position(Plant.position - OriginM) - Up * (100. * Kind.SinkM * Plant.scale), FVector(Plant.scale));
				if (Out.Soil.IsValidIndex(Variant)) { Out.Soil[Variant].Emplace(.0f, .0f, .0f, .0f); }
			}
			return;
		}
		if (FCString::Strncmp(Kind.Name, TEXT("des_"), 4) == 0)
		{
			if (Weights.IsEmpty()) return;
			std::vector<planet::ScatterInstance> Pieces;
			planet::scatterDesertGrowth(Terrain, Cell, static_cast<planet::DesertLayer>(Kind.Rules.layerId - planet::kDesertLayer), Pieces);
			for (const planet::ScatterInstance& Piece : Pieces)
			{
				const int32 Variant = static_cast<int32>(Piece.variant);
				if (!Weights.IsValidIndex(Variant)) { continue; }
				Out.Transforms[Variant].Emplace(UprightRotation(PlanetUnreal::Direction(planet::toDouble(Piece.up)), Piece.yawRad), PlanetUnreal::Position(Piece.position - OriginM), FVector(Piece.scale));
				if (Out.Soil.IsValidIndex(Variant)) { Out.Soil[Variant].Emplace(.0f, .0f, .0f, .0f); }
			}
			return;
		}
		const bool bMeadowKind = FCString::Strncmp(Kind.Name, TEXT("mead_"), 5) == 0;
		if (bMeadowKind || FCString::Strncmp(Kind.Name, TEXT("wood_"), 5) == 0)
		{
			if (!(bMeadowKind ? Stream.bMeadow : Stream.bWoodFloor) || Weights.IsEmpty()) return;
			std::vector<planet::ScatterInstance> Plants;
			if (bMeadowKind) { planet::scatterMeadow(Terrain, Cell, static_cast<planet::MeadowPlant>(Kind.Rules.layerId - planet::kMeadowLayer), Plants); }
			else { planet::scatterWoodFloor(Terrain, Cell, static_cast<planet::WoodPlant>(Kind.Rules.layerId - 84), Plants); }
			for (const planet::ScatterInstance& Plant : Plants)
			{
				double Draw = static_cast<double>(Plant.variant) / 4096. * TotalWeight;
				int32 Variant = 0;
				while (Variant + 1 < Weights.Num() && (Draw -= Weights[Variant]) > 0.) { ++Variant; }
				const FVector Up = PlanetUnreal::Direction(planet::toDouble(Plant.up));
				const float Scale = Plant.scale / Stream.KindMeshHeightM[KindIndex][Variant];
				Out.Transforms[Variant].Emplace(UprightRotation(Up, Plant.yawRad),
					PlanetUnreal::Position(Plant.position - OriginM) - Up * (100. * Kind.SinkM * Plant.scale), FVector(Scale));
				if (Out.Soil.IsValidIndex(Variant)) { Out.Soil[Variant].Emplace(.0f, .0f, .0f, .0f); }
			}
			return;
		}
		if (FCString::Strcmp(Kind.Name, TEXT("reedbed")) == 0)
		{
			if (Weights.IsEmpty()) return;
			std::vector<planet::BankPlant> Colony;
			planet::scatterRushes(Terrain, Cell, Colony);
			for (const planet::BankPlant& Plant : Colony)
			{
				const auto& Root = Plant.form;
				const int32 Variant = static_cast<int32>(Root.variant);
				if (!Weights.IsValidIndex(Variant)) continue;
				const FVector Up = PlanetUnreal::Direction(planet::normalized(Root.position));
				Out.Transforms[Variant].Emplace(UprightRotation(Up, Root.yawRad),
					PlanetUnreal::Position(Root.position - OriginM), FVector(Root.scale));
				Out.Soil[Variant].Emplace(Plant.dry, Plant.shade, Plant.phase, Plant.age);
			}
			return;
		}
		if (Stream.Archetype == EPlanetArchetype::Ocean && IsDeepOceanCell(Terrain, Cell, planet::nodeEdgeLengthM(Cell, Radius)))
		{
			return;
		}
		const planet::EBiomeScatterSlot CoverSlot = FPlanetBiomeRuntime::ScatterSlotForCoverKindName(Kind.Name);
		const bool bHasBiomeCoverPools = Biomes
			&& Biomes->findPlanet(Terrain.params().terrainKind) != nullptr
			&& CoverSlot != planet::EBiomeScatterSlot::Count
			&& Stream.BiomeKindMeshes.Num() == static_cast<int32>(planet::ERuntimeBiomeId::Count);
		if (bHasBiomeCoverPools)
		{
			const planet::Vec3d CellDir = planet::nodeCenterDirection(Cell);
			const planet::TerrainSample CellSample = Terrain.sampleAt(CellDir, 12.0);
			Out.DominantBiome = Biomes->resolveAt(Terrain, CellDir, CellSample, Terrain.slopeDegAt(CellDir, 6.0)).primary;
		}

		const planet::ScatterLayer Forest = planet::forestLayer();
		planet::ScatterLayer Rules = Kind.Rules;
		Rules.variantCount = 4096; // used as a random draw for picking the mesh
		// -GrassByLand: the scatter's grass keeps to what the open country is (planet::wildFlora: no turf on heath, stones and bare earth) and holds on banks as
		// steep as earth will lie, as the pages have it. Without it every slope and plain has grass that is mild and moist enough.
		static const bool bGrassByLand = FParse::Param(FCommandLine::Get(), TEXT("GrassByLand"));
		const bool bLandGrass = bGrassByLand && Terrain.nature() && Stream.Archetype == EPlanetArchetype::Earthlike && Rules.layerId >= 10 && Rules.layerId <= 12;
		const double MeadowSlopeDeg = Rules.maxSlopeDeg;
		if (bLandGrass && Terrain.nature()->bumps > 0.0) { Rules.maxSlopeDeg = 54.0; }
		const bool bForestMatters = Kind.ForestMin > 0.0 || Kind.ForestMax < 1.0;
		const bool bIsMegaCliff = Kind.bCliffFormation && FCString::Strcmp(Kind.Name, TEXT("megacliff")) == 0;
		const bool bIsRidgeCrest = Kind.bCliffFormation && FCString::Strcmp(Kind.Name, TEXT("ridgecrest")) == 0;
		const bool bIsShoreCliff = Kind.bCliffFormation && !bIsMegaCliff && !bIsRidgeCrest;
		const bool bIsGrassNear = FCString::Strcmp(Kind.Name, TEXT("grass_near")) == 0;
		const bool bIsGrassMid = FCString::Strcmp(Kind.Name, TEXT("grass_mid")) == 0;
		const bool bIsGrassFar = FCString::Strcmp(Kind.Name, TEXT("grass_far")) == 0
			|| Kind.MinDrawM > 0.;
		const bool bIsBed = FCString::Strcmp(Kind.Name, TEXT("grass_bed")) == 0;
		const bool bIsGrass = bIsGrassNear || bIsGrassMid || bIsGrassFar || bIsBed;
		const bool bIsShoreRock = FCString::Strcmp(Kind.Name, TEXT("shorerock")) == 0;
		const bool bIsCragLayer = FCString::Strcmp(Kind.Name, TEXT("crag")) == 0;
		const bool bIsRockLayer = FCString::Strcmp(Kind.Name, TEXT("rock")) == 0;
		const bool bIsPlant = FCString::Strcmp(Kind.Name, TEXT("plant")) == 0;
		const bool bIsFlower = FCString::Strcmp(Kind.Name, TEXT("flower")) == 0;
		const bool bIsFern = FCString::Strcmp(Kind.Name, TEXT("fern")) == 0;
		const bool bIsBush = FCString::Strcmp(Kind.Name, TEXT("bush")) == 0;
		const bool bIsBranch = FCString::Strcmp(Kind.Name, TEXT("branch")) == 0;
		const bool bIsDeadWood = FCString::Strcmp(Kind.Name, TEXT("deadwood")) == 0;
		const bool bIsUnderstory = FCString::Strcmp(Kind.Name, TEXT("understory")) == 0;
		const bool bIsAridTree = FCString::Strcmp(Kind.Name, TEXT("aridtree")) == 0;
		const bool bIsAridBush = FCString::Strcmp(Kind.Name, TEXT("aridbush")) == 0;
		const bool bIsAridPlant = FCString::Strcmp(Kind.Name, TEXT("aridplant")) == 0;
		const bool bIsAridRock = FCString::Strcmp(Kind.Name, TEXT("aridrock")) == 0;
		static const bool bSnowPlants = !FParse::Param(FCommandLine::Get(), TEXT("PriorSnowPlants"));
		const bool bAlpineWorld = Stream.Archetype == EPlanetArchetype::Alpine;
		Rules.snowSensitive = bSnowPlants && (bAlpineWorld || Stream.Archetype == EPlanetArchetype::Earthlike)
			&& (bIsGrass || bIsFlower || bIsPlant || bIsFern || bIsUnderstory);
		const bool bHasFoliageWorld = ArchetypeHasTrees(Stream.Archetype);
		const bool bIsOceanWorld = Stream.Archetype == EPlanetArchetype::Ocean;
		const bool bIsDesertWorld = Stream.Archetype == EPlanetArchetype::Desert;
		const bool bIsAirlessMoon = Stream.Archetype == EPlanetArchetype::Moon || Stream.Archetype == EPlanetArchetype::IceMoon;
		const bool bIsVolcanicWorld = Stream.Archetype == EPlanetArchetype::Volcanic;
		const bool bIsDesertCover = bIsDesertWorld
			&& (bIsAridTree || bIsAridBush || bIsAridPlant || bIsAridRock || bIsRidgeCrest || bIsMegaCliff || bIsCragLayer);
		const bool bHasErosionStamps = Terrain.hasActiveStamps();
		// In the open country a plant stands where its own community does (planet::wildFlora), not everywhere it could live.
		const bool bWildRocks = Kind.bGeological && !Kind.bCliffFormation && !bIsShoreRock && Terrain.nature() != nullptr;
		const bool bWildPlants = Terrain.nature() && Stream.Archetype == EPlanetArchetype::Earthlike
			&& (bIsFern || bIsBush || bIsUnderstory || bIsPlant || bIsFlower);
		const bool bDryPlants = Terrain.nature() && (bIsAridTree || bIsAridBush || bIsAridPlant);
		const bool bOwnLowPlants = bWildPlants && Stream.bLowPlants; // (then heath and fern slopes have plants of their own)
		const bool bNeedsSample = bHasBiomeCoverPools || Kind.RiverDistanceMin > 0.0 || Kind.bTalusCluster || bIsShoreRock
			|| bIsFern || bIsBush || bIsBranch || bIsDeadWood || bIsUnderstory || bWildPlants
			|| bIsDesertCover
			|| (bHasErosionStamps && (bIsGrass || bIsFlower || bIsCragLayer || bIsRidgeCrest || bIsMegaCliff || bIsRockLayer || bIsAridRock))
			|| ((bIsAirlessMoon || bIsVolcanicWorld) && (bIsRockLayer || bIsAridRock || bIsCragLayer));
		std::vector<planet::ScatterInstance> Instances;
		// Reuse the scatter pass's terrain sample and four slope probes for every survivor.
		std::vector<planet::ScatterGround> Grounds;
		const bool bAlpineGrass = bIsGrass && bAlpineWorld && Rules.snowSensitive;
		const bool bLivingFloor = bAlpineGrass || (Stream.Archetype == EPlanetArchetype::Earthlike
			&& (bIsGrass || bIsFern || bIsBush || bIsBranch || bIsDeadWood || bIsUnderstory));
		ForEachNodeOf(Cell, Kind.CellShift, [&](const planet::NodeId& Node)
		{
			Instances.clear();
			if (bIsShoreRock)
			{
				ScatterShoreRockNode(Terrain, Stream.Archetype, Node, Rules, Instances);
			}
			else
			{
				Grounds.clear();
				planet::scatterNode(Terrain, Node, Rules, Instances, &Grounds);
			}
			for (size_t ItemIndex = 0; ItemIndex < Instances.size(); ++ItemIndex)
			{
				const planet::ScatterInstance& Item = Instances[ItemIndex];
				const planet::Vec3d Dir = planet::normalized(Item.position);
				const planet::ScatterGround* Ground = bIsShoreRock ? nullptr : &Grounds[ItemIndex];
				const double HeightM = planet::length(Item.position) - Radius;
				if (Kind.bCliffFormation && Terrain.siteAt(Dir) > 0.05)
				{
					continue;
				}
				// The open country's walls are set with rock of their own (scatterCrags).
				if (Kind.bCliffFormation && !Stream.Crags.IsEmpty() && Terrain.wildAt(Dir) >= 1.0)
				{
					continue;
				}
				planet::TerrainSample LocalSample;
				double AboveWaterM = HeightM;
				if (bNeedsSample)
				{
					LocalSample = Ground ? Ground->sample : Terrain.sampleAt(Dir);
					AboveWaterM = planet::heightAboveWaterM(LocalSample);
				}
				if (Kind.RiverDistanceMin > 0.0 && LocalSample.riverDistanceM < Kind.RiverDistanceMin)
				{
					continue;
				}
				if (bLandGrass)
				{
					const double Wild = Terrain.lifeAt(Dir), Steep = Ground ? Ground->slopeDeg : Terrain.slopeDegAt(Dir);
					double Share = 1.0;
					if (Wild < 1.0 && Rules.maxSlopeDeg > MeadowSlopeDeg)
					{
						// (Built country keeps the slopes it had, from the same roots.)
						const auto Holds = [Steep](const double Most) { return 1.0 - planet::smoothstep(0.6 * Most, Most, Steep); };
						Share = FMath::Lerp(Holds(MeadowSlopeDeg) / FMath::Max(Holds(Rules.maxSlopeDeg), 1.e-6), 1.0, Wild);
					}
					if (Wild > 0.0)
					{
						const planet::Flora Grows = planet::wildFlora(Terrain, Dir, LocalSample, Steep, Terrain.climateAt(Dir, LocalSample.heightM), Terrain.flowAt(Dir, LocalSample), 0.0);
						const double Lies = 1.0 - planet::smoothstep(0.80, 1.35, FMath::Tan(FMath::DegreesToRadians(FMath::Min(Steep, 60.0))));
						Share *= FMath::Lerp(1.0, FMath::Clamp(Grows.grass(), 0.0, 1.0) * Lies, Wild);
					}
					if (planet::hashToUnit(planet::mix64(static_cast<uint64>(Item.variant) * 0x94D049BB133111EBull
						^ static_cast<uint64>(FMath::RoundToInt32(Item.yawRad * 65536.0f)) ^ 0x6A09E667F3BCC909ull)) > Share)
					{
						continue;
					}
				}
				if (bWildRocks && Terrain.lifeAt(Dir) >= 1.0)
				{
					// Loose rock lies where it fell or was left: in fields below steep ground and in scattered groups, hardly any on
					// an open plain, and none on a dune, which has long since buried it.
					const planet::NatureSample Lie = Terrain.natureAt(Dir, 0.0);
					if (Lie.sandM > 0.3 && Terrain.dunesLieAt(Dir, Lie.sandM, 2.0).sandM > 0.4) { continue; }
					const double Below = planet::smoothstep(7.0, 24.0, Terrain.slopeDegAt(Dir, 70.0));
					const double Group = planet::gradientNoise3(Dir * (Radius / 46.0), Terrain.params().seed + 9251u)
						+ 0.6 * planet::gradientNoise3(Dir * (Radius / 15.0), Terrain.params().seed + 9252u);
					double Share = planet::smoothstep(0.34 - 0.50 * Below, 0.62 - 0.40 * Below, Group) * (1.0 - planet::smoothstep(2.0, 14.0, Lie.sandM));
					if (bIsRockLayer && !bIsDesertWorld && Terrain.nature()->soilHidesStones > 0.0)
					{
						// (Deep soil and a wood's litter have long since closed over nearly all of them.)
						Share *= FMath::Lerp(0.05, 1.0, Below) * (1.0 - 0.7 * planet::forestCoverAt(Terrain, Dir, LocalSample, Ground ? Ground->slopeDeg : Terrain.slopeDegAt(Dir)));
					}
					if (planet::hashToUnit(planet::mix64(static_cast<uint64>(Item.variant) * 0x94D049BB133111EBull
						^ static_cast<uint64>(FMath::RoundToInt32(Item.yawRad * 65536.0f)))) > Share)
					{
						continue;
					}
				}
				if (bDryPlants && Terrain.lifeAt(Dir) >= 1.0)
				{
					// In dry country what grows follows the water that came once: along washes, on gravel, in groups with bare ground
					// between them, and not on moving sand.
					const planet::NatureSample Lie = Terrain.natureAt(Dir, 0.0);
					const double Clump = planet::smoothstep(-0.05, 0.38, planet::gradientNoise3(Dir * (Radius / 27.0), Terrain.params().seed + 9261u)
						+ 0.6 * planet::gradientNoise3(Dir * (Radius / 110.0), Terrain.params().seed + 9262u));
					const double Wash = planet::smoothstep(0.30, 0.58, Lie.flow), Still = 1.0 - planet::smoothstep(0.2, 1.5, Lie.sandM);
					const double Share = !bIsDesertWorld ? (bIsAridTree ? 0.45 : 0.6) * Clump
						: Still * Clump * (bIsAridTree ? 0.10 + 0.55 * Wash : bIsAridBush ? 0.03 + 0.40 * Wash : 0.10 + 0.35 * Wash + 0.25 * Lie.alluvium);
					if (planet::hashToUnit(planet::mix64(static_cast<uint64>(Item.variant) * 0x94D049BB133111EBull
						^ static_cast<uint64>(FMath::RoundToInt32(Item.yawRad * 65536.0f)))) > Share)
					{
						continue;
					}
				}
				if (bWildPlants && Terrain.lifeAt(Dir) >= 1.0)
				{
					if (Stream.bMeadow) { continue; } // (scatterMeadow, scatterLowPlants and scatterWoodFloor plant there)
					const double Slope = Ground ? Ground->slopeDeg : Terrain.slopeDegAt(Dir);
					const planet::Climate Air = Terrain.climateAt(Dir, LocalSample.heightM);
					planet::Flora Grows = planet::wildFlora(Terrain, Dir, LocalSample, Slope, Air, Terrain.flowAt(Dir, LocalSample), 0.0);
					if (bOwnLowPlants) { Grows.heath *= 0.15; Grows.bracken = 0.0; }
					// (Under and about the trees the wood's own floor grows: scatterWoodFloor.)
					const double Shade = Stream.bWoodFloor ? 0. : planet::scatterDensityAt(Terrain, Forest, Dir, LocalSample, Slope);
					const double Clump = planet::smoothstep(-0.10, 0.30, planet::gradientNoise3(Dir * (Radius / 11.0), Terrain.params().seed + 9241u)
						+ 0.5 * planet::gradientNoise3(Dir * (Radius / 37.0), Terrain.params().seed + 9242u));
					const double Damp = planet::smoothstep(0.50, 0.68, Air.moisture + 0.2 * LocalSample.flowMask);
					// Green leaves need water. In dry summer grass a lone lush stalk looks set there by mistake.
					const double Fresh = planet::smoothstep(0.36, 0.52, Air.moisture + 0.2 * LocalSample.flowMask + 0.16 * (1.0 - planet::smoothstep(4.0, 40.0, LocalSample.bankM())));
					const double Share = bIsFern ? Grows.bracken * (0.35 + 0.6 * Clump) + 0.60 * Shade * Damp * Clump
						: bIsUnderstory ? 0.45 * Shade * Damp * Clump
						: bIsBush ? 0.45 * Grows.heath + 0.10 * Grows.bracken + 0.22 * Shade * Clump
						: bIsPlant ? Fresh * (0.50 * Grows.heath + 0.35 * (Grows.turf + Grows.sedge) * Clump)
						: Fresh * 0.55 * Grows.turf * Clump;
					if (planet::hashToUnit(planet::mix64(static_cast<uint64>(Item.variant) * 0x94D049BB133111EBull
						^ static_cast<uint64>(FMath::RoundToInt32(Item.yawRad * 65536.0f)))) > Share)
					{
						continue;
					}
				}

				const bool bNearFreshShore = LocalSample.waterHeightM > 0.0 && AboveWaterM >= 0.0 && AboveWaterM < 3.5;
				const bool bRiparianTimber = (bIsDeadWood || bIsBranch)
					&& ((LocalSample.riverDistanceM < 16.0 && AboveWaterM >= 0.0 && AboveWaterM < 3.5) || bNearFreshShore);
				const bool bOuterRiparianTimber = (bIsDeadWood || bIsBranch) && !bRiparianTimber
					&& LocalSample.riverDistanceM < 24.0 && AboveWaterM >= 0.0 && AboveWaterM < 5.5;
				const bool bRiparianBank = (bIsFern || bIsBush || bIsUnderstory)
					&& ((LocalSample.riverDistanceM < 20.0 && AboveWaterM >= 0.0 && AboveWaterM < 5.5)
						|| (LocalSample.waterHeightM > 0.0 && AboveWaterM >= 0.0 && AboveWaterM < 4.5));
				const bool bFlowGullyFoliage = bHasErosionStamps && (bIsFern || bIsBush || bIsUnderstory)
					&& LocalSample.flowMask > 0.28f;
				const bool bRiparianFoliage = bRiparianBank || bFlowGullyFoliage
					|| ((bIsFern || bIsBush || bIsUnderstory) && LocalSample.riverDistanceM < 30.0 && AboveWaterM >= 0.0 && AboveWaterM < 7.5);
				const bool bHasRiparianBoost = bRiparianTimber || bOuterRiparianTimber || bRiparianFoliage;

				const bool bNeedsForestCover = (bForestMatters && !bHasRiparianBoost) || (bIsBush && !bRiparianBank)
					|| bIsPlant || bLivingFloor;
				double TreeCover = 0.0;
				if (bNeedsForestCover)
				{
					const double SlopeForForest = Ground ? Ground->slopeDeg : Terrain.slopeDegAt(Dir);
					TreeCover = planet::scatterDensityAt(Terrain, Forest, Dir,
						Ground ? Ground->sample : LocalSample, SlopeForForest);
					if (bForestMatters && !bHasRiparianBoost && (TreeCover < Kind.ForestMin || TreeCover > Kind.ForestMax))
					{
						continue;
					}
				}

				const uint64 ItemHash = planet::mix64(static_cast<uint64>(Item.variant) * 0x9E3779B97F4A7C15ull
					^ static_cast<uint64>(FMath::RoundToInt32(Item.yawRad * 4096.0f))
					^ (static_cast<uint64>(Kind.Rules.layerId) * 0xBF58476D1CE4E5B9ull));
				const double ItemRand = planet::hashToUnit(ItemHash);
				planet::GroundGrowth Growth;
				if (bLivingFloor)
				{
					Growth = planet::groundGrowthAt(Dir * Radius, Terrain.params().seed, TreeCover, LocalSample.flowMask);
					if (bIsGrass)
					{
						static const bool bShelter = !FParse::Param(FCommandLine::Get(), TEXT("PriorSedge"))
							&& !FParse::Param(FCommandLine::Get(), TEXT("NoWoodland"))
							&& !FParse::Param(FCommandLine::Get(), TEXT("NoDuff"));
						if (bAlpineGrass)
						{
							// Vesper's exposed hollows carry shorter grass, with thin
							// straw tips near the drifts. Share scale across all three LODs.
							Growth.grassHeight *= .77;
							Growth.grassSpread *= .85;
							Growth.senescence = .22 + .62 * Growth.senescence;
						}
						else if (bShelter) { planet::shelterForestFloor(Growth,Dir*Radius,Terrain.params().seed,TreeCover); }
						if (planet::hashToUnit(planet::mix64(ItemHash ^ 0xB541AEC3ull)) > Growth.grassChance)
						{
							continue;
						}
					}
				}

				float ScaleMult = 1.0f;
				double CoastalDryBoost = 0.0;
				bool bMeadowStone = false;
				double FlowerDrift = 0.0;

				// Riparian bank boosts & open-meadow heather pockets: keep lush fallen driftwood,
				// branches, ferns, and clustered shrubs along riverbanks/lakeshores while shaping
				// open-meadow bushes/plants into low heather pockets beside wildflower drifts.
				if (bIsDeadWood)
				{
					if (bRiparianTimber)
					{
						ScaleMult = 1.08f;
					}
					else if (ItemRand > (bOuterRiparianTimber ? 0.42 : 0.12 + 0.62 * Growth.litter))
					{
						continue;
					}
				}
				else if (bIsBranch)
				{
					if (bRiparianTimber)
					{
						ScaleMult = 1.06f;
					}
					else if (ItemRand > (bOuterRiparianTimber ? 0.58 : 0.21 + 0.68 * Growth.litter))
					{
						continue;
					}
				}
				else if (bIsFern)
				{
					if (bIsOceanWorld)
					{
						if (AboveWaterM < 0.70)
						{
							continue;
						}
						const double TropicFernClump = planet::smoothstep(-0.30, 0.28,
							planet::gradientNoise3(Dir * (Radius / 13.0), Terrain.params().seed + 9241u));
						if (ItemRand > (0.34 + 0.66 * TropicFernClump))
						{
							continue;
						}
						ScaleMult = static_cast<float>(0.96 + 0.24 * TropicFernClump);
					}
					else if (bRiparianBank)
					{
						const double FernClump = planet::smoothstep(-0.35, 0.20,
							planet::gradientNoise3(Dir * (Radius / 12.0), Terrain.params().seed + 9241u));
						if (ItemRand > (0.48 + 0.52 * FernClump))
						{
							continue;
						}
						ScaleMult = 1.14f;
					}
					else if (bRiparianFoliage)
					{
						if (ItemRand > 0.72)
						{
							continue;
						}
						ScaleMult = 1.06f;
					}
					else if (ItemRand > (bLivingFloor ? 0.05 + 0.95 * Growth.fronds : 0.46))
					{
						continue;
					}
					else if (bLivingFloor)
					{
						ScaleMult = static_cast<float>(1.00 + 0.64 * Growth.fronds);
					}
				}
				else if (bIsBush)
				{
					if (bRiparianBank)
					{
						const double BankClump = planet::smoothstep(-0.32, 0.24,
							planet::gradientNoise3(Dir * (Radius / 16.0), Terrain.params().seed + 9277u));
						if (ItemRand > (0.46 + 0.54 * BankClump))
						{
							continue;
						}
						ScaleMult = 1.06f;
					}
					else if (TreeCover < 0.25)
					{
						// Scattered low heather/scrub pockets in open meadows alongside wildflower drifts.
						const double HeatherNoise = planet::gradientNoise3(Dir * (Radius / 24.0), Terrain.params().seed + 9341u);
						const double HeatherPocket = planet::smoothstep(0.02, 0.42, HeatherNoise);
						if (ItemRand > (0.08 + 0.76 * HeatherPocket))
						{
							continue;
						}
						ScaleMult = 0.72f;
					}
					else if (!bRiparianFoliage && ItemRand > (bLivingFloor ? 0.16 + 0.77 * Growth.fronds : 0.56))
					{
						continue;
					}
				}
				else if (bIsPlant)
				{
					if (TreeCover < 0.25)
					{
						// Co-locate leafy meadow plants & heather tufts around open-meadow scrub pockets.
						const double PlantHeatherNoise = planet::gradientNoise3(Dir * (Radius / 24.0), Terrain.params().seed + 9341u);
						const double PlantHeatherPocket = planet::smoothstep(-0.08, 0.35, PlantHeatherNoise);
						if (ItemRand > (0.22 + 0.78 * PlantHeatherPocket))
						{
							continue;
						}
						ScaleMult = static_cast<float>(0.92 + 0.26 * PlantHeatherPocket);
					}
				}
				else if (bIsFlower)
				{
					// Keep wildflowers strictly off steep 24+ deg faces (fine 4 m check) and boost
					// sunlit open-meadow drifts so vibrant blooms rise cleanly above the grass canopy.
					if (Terrain.slopeDegAt(Dir, 4.0) > 24.0)
					{
						continue;
					}
					const double SunlitMeadow = 1.0 - planet::smoothstep(0.08, 0.34, TreeCover);
					const double DriftNoise = planet::gradientNoise3(Dir * (Radius / 22.0), Terrain.params().seed + 9397u);
					FlowerDrift = SunlitMeadow * planet::smoothstep(-0.18, 0.32, DriftNoise);
					ScaleMult = static_cast<float>(0.96 + 0.18 * FlowerDrift);
				}
				else if (bIsUnderstory)
				{
					if (bIsOceanWorld)
					{
						if (AboveWaterM < 0.65)
						{
							continue;
						}
						const double TropicUnderClump = planet::smoothstep(-0.28, 0.30,
							planet::gradientNoise3(Dir * (Radius / 12.0), Terrain.params().seed + 9463u));
						if (ItemRand > (0.36 + 0.64 * TropicUnderClump))
						{
							continue;
						}
						ScaleMult = static_cast<float>(0.96 + 0.28 * TropicUnderClump);
					}
					else if (!bRiparianFoliage)
					{
						if (Terrain.climateAt(Dir, HeightM).moisture < 0.43 || ItemRand > 0.16 + 0.8 * Growth.fronds)
						{
							continue;
						}
					}
				}
				else if (bIsDesertCover)
				{
					// Desert (Kharis): inside smooth golden dune ergs (duneProvinceAt > 0.35, mountain < 0.22),
					// skip all rocks, shrubs, trees, and cliff meshes on dune slopes (> 8 deg) and keep even
					// flat interdune troughs 90%+ pure windswept golden sand (MAWI look), while preserving rich
					// quiver-tree/succulent/terracotta-boulder oases in rocky canyons and mesa bases (< 0.35).
					const double DuneProvince = Terrain.duneProvinceAt(Dir);
					const double DesertFineSlope = Terrain.slopeDegAt(Dir, 4.0);
					const double DesertBroadSlope = Terrain.slopeDegAt(Dir, 28.0);
					const double DesertMaxSlope = FMath::Max(DesertFineSlope, DesertBroadSlope);
					const bool bInDuneErg = DuneProvince > 0.35 && LocalSample.mountain < 0.22;
					if (bInDuneErg)
					{
						if (bIsRidgeCrest || bIsMegaCliff || bIsCragLayer || DesertFineSlope > 8.0)
						{
							continue;
						}
						// Even flat interdune troughs stay >= 90% pure windswept sand.
						const double InterduneNoise = planet::gradientNoise3(Dir * (Radius / 55.0), Terrain.params().seed + 9511u);
						const double InterdunePocket = planet::smoothstep(0.28, 0.68, InterduneNoise)
							* (1.0 - planet::smoothstep(3.5, 8.0, DesertFineSlope))
							* (1.0 - planet::smoothstep(0.35, 0.72, DuneProvince));
						const double DuneKeep = 0.02 + 0.08 * InterdunePocket;
						if (ItemRand > DuneKeep)
						{
							continue;
						}
						if (bIsAridRock)
						{
							ScaleMult = 0.68f;
						}
					}
					else if (!bIsMegaCliff && !bIsRidgeCrest && !bIsCragLayer)
					{
						// Rocky canyon fringes, mesa bases, and badland washes: rich desert oasis & terracotta talus!
						const double RockyWash = planet::smoothstep(-0.18, 0.36,
							planet::gradientNoise3(Dir * (Radius / 48.0), Terrain.params().seed + 9529u));
						const double FringeKeep = FMath::Clamp(0.45 + 0.55 * RockyWash + planet::smoothstep(14.0, 30.0, DesertMaxSlope) * 0.25, 0.0, 1.0);
						if (ItemRand > FringeKeep)
						{
							continue;
						}
						if (bIsAridRock)
						{
							ScaleMult = static_cast<float>(0.85 + 0.40 * planet::smoothstep(16.0, 36.0, DesertMaxSlope));
						}
					}
				}
				else if ((bIsAirlessMoon || bIsVolcanicWorld) && (bIsRockLayer || bIsAridRock || bIsCragLayer))
				{
					// Arden-level airless moon (Hale / Pale) & volcanic (Cinder) multi-scale rock/boulder fields:
					// cluster angular boulders & tiny regolith/ice cobbles richly around crater rims, rille edges,
					// fracture lips, and rocky ridges while keeping wide power-law scale variety (0.25..2.4).
					const double BareFineSlope = Terrain.slopeDegAt(Dir, 4.0);
					const double BareBroadSlope = Terrain.slopeDegAt(Dir, 28.0);
					const double BareEffSlope = FMath::Max(BareFineSlope, BareBroadSlope);
					const double RimRidgeMask = FMath::Max(
						planet::smoothstep(6.0, 22.0, BareEffSlope),
						planet::smoothstep(0.12, 0.45, LocalSample.mountain) * 0.90);
					const double EjectaField = planet::smoothstep(-0.22, 0.38,
						planet::gradientNoise3(Dir * (Radius / 82.0), Terrain.params().seed + 9601u));
					const double LocalClump = planet::smoothstep(-0.25, 0.35,
						planet::gradientNoise3(Dir * (Radius / 18.0), Terrain.params().seed + 9619u));
					const double BareCluster = FMath::Max(RimRidgeMask, EjectaField * (0.45 + 0.55 * LocalClump));
					const double BaseFloor = bIsRockLayer ? 0.34 : bIsAridRock ? 0.26 : 0.20;
					const double BareKeep = FMath::Clamp(BaseFloor + (1.0 - BaseFloor) * BareCluster, 0.0, 1.0);
					if (ItemRand > BareKeep)
					{
						continue;
					}
					// Power-law size modulation: abundant small regolith/ice cobbles beside occasional massive angular impact blocks.
					const uint64 SizeHash = planet::mix64(ItemHash ^ 0xD1B54A32D192ED03ull);
					const double SizeUnit = planet::hashToUnit(SizeHash);
					if (bIsRockLayer)
					{
						ScaleMult = static_cast<float>(0.52 + 0.72 * FMath::Pow(SizeUnit, 1.75) + 0.18 * RimRidgeMask);
					}
					else
					{
						ScaleMult = static_cast<float>(0.62 + 0.58 * FMath::Pow(SizeUnit, 1.35) + 0.20 * RimRidgeMask);
					}
				}

				if (bIsGrass && HeightM < 6.5)
				{
					// Organic noise-clustered coastal marram-grass transition across the upper beach apron
					// so grass drifts naturally onto sandy shores instead of stopping on a straight contour.
					const uint32 CoastalSeed = Terrain.params().seed + 9137u;
					const double BroadPatch = planet::gradientNoise3(Dir * (Radius / 26.0), CoastalSeed);
					const double FineClump = planet::gradientNoise3(Dir * (Radius / 7.5), CoastalSeed + 19u);
					const double EffCoastAlt = HeightM + BroadPatch * (bIsOceanWorld ? 0.85 : 1.45) + FineClump * (bIsOceanWorld ? 0.45 : 0.75);
					const double ApronKeep = bIsOceanWorld
						? planet::smoothstep(0.80, 2.35, EffCoastAlt)
						: planet::smoothstep(1.10, 4.60, EffCoastAlt);
					const uint64 CoastHash = planet::mix64(static_cast<uint64>(Item.variant) * 0xBF58476D1CE4E5B9ull
						^ static_cast<uint64>(FMath::RoundToInt32(Item.yawRad * 4096.0f)) ^ 0x94D049BB133111EBull);
					if (planet::hashToUnit(CoastHash) > ApronKeep)
					{
						continue;
					}
					ScaleMult = static_cast<float>(0.68 + 0.32 * planet::smoothstep(bIsOceanWorld ? 0.60 : 1.35, bIsOceanWorld ? 2.60 : 5.20, EffCoastAlt));
					CoastalDryBoost = (1.0 - planet::smoothstep(bIsOceanWorld ? 0.55 : 1.15, bIsOceanWorld ? 2.40 : 5.40, EffCoastAlt)) * (bIsOceanWorld ? 0.35 : 0.72);
				}
				if (Kind.bTalusCluster)
				{
					// Cluster boulders richly on foothill slopes (10-44 deg), mountain bases, and river/lake banks,
					// plus subtle low-profile mossy stone pockets on rolling open grassy hills (5-28 deg).
					const double FineSlope = Terrain.slopeDegAt(Dir, 4.0);
					const double BroadSlope = Terrain.slopeDegAt(Dir, 30.0);
					if (bHasFoliageWorld)
					{
						// Hard-skip loose boulders on steep >34 deg alpine/cliff faces across fine and mid scales
						// so small boulders never perch or float above steep mountain cliffs.
						const double MidSlope = Terrain.slopeDegAt(Dir, 12.0);
						if (FMath::Max3(FineSlope, Terrain.slopeDegAt(Dir), MidSlope) > 34.0)
						{
							continue;
						}
					}
					const double EffSlope = FMath::Max(FineSlope, BroadSlope);
					const double TalusSlope = planet::smoothstep(8.0, 18.0, EffSlope) * (1.0 - 0.35 * planet::smoothstep(38.0, 46.0, EffSlope));
					const double MountainApron = planet::smoothstep(0.15, 0.50, LocalSample.mountain) * 0.85;
					const double RiverApron = 1.0 - planet::smoothstep(6.0, 42.0, LocalSample.riverDistanceM);
					const double LakeApron = (LocalSample.waterHeightM > planet::kNoWaterM * 0.5 && AboveWaterM < 5.0) ? 0.65 : 0.0;
					const double WaterApron = FMath::Max(RiverApron, LakeApron);
					const bool bMeadowHill = bIsRockLayer && FineSlope >= 5.0 && FineSlope <= 28.0
						&& LocalSample.mountain < 0.35 && WaterApron < 0.35;
					const double KnollNoise = bMeadowHill
						? planet::gradientNoise3(Dir * (Radius / 36.0), Terrain.params().seed + 9421u)
						: -1.0;
					const double MeadowKnoll = bMeadowHill ? planet::smoothstep(0.02, 0.50, KnollNoise) * 0.78 : 0.0;
					// Real-Lidar erosion-guided boulder clustering: concentrate scree boulders strongly on
					// talusMask > 0.25 cliff-base aprons and cobbles inside moist flowMask > 0.30 gullies!
					const double ErosionTalus = (bHasErosionStamps && LocalSample.stampWeight > 0.05f)
						? planet::smoothstep(0.22, 0.65, static_cast<double>(LocalSample.talusMask)) * planet::smoothstep(6.0, 16.0, EffSlope)
						: 0.0;
					const double ErosionFlowCobble = (bHasErosionStamps && LocalSample.stampWeight > 0.05f)
						? planet::smoothstep(0.28, 0.72, static_cast<double>(LocalSample.flowMask)) * 0.78
						: 0.0;
					const double ClusterPeak = FMath::Max(
						FMath::Max(FMath::Max3(TalusSlope, MountainApron, WaterApron), MeadowKnoll),
						FMath::Max(ErosionTalus, ErosionFlowCobble));
					const double KeepChance = FMath::Clamp(0.14 + 0.86 * ClusterPeak, 0.14, 1.0);
					const uint64 KeepHash = planet::mix64(static_cast<uint64>(Item.variant) * 0x9E3779B97F4A7C15ull ^ static_cast<uint64>(FMath::RoundToInt32(Item.yawRad * 1000.0f)));
					if (planet::hashToUnit(KeepHash) > KeepChance)
					{
						continue;
					}
					if (bMeadowHill && MeadowKnoll >= FMath::Max(TalusSlope * 0.85, MountainApron) && ErosionTalus < 0.25)
					{
						bMeadowStone = true;
						ScaleMult = static_cast<float>(0.58 + 0.30 * MeadowKnoll);
					}
					else
					{
						ScaleMult = static_cast<float>(1.0 + 0.35 * TalusSlope + 0.28 * ErosionTalus);
					}
				}

				// Erosion-mask-guided 3D scatter for exposed wear crests, banded cliffs, and meadow grass/flowers.
				if (bHasErosionStamps && LocalSample.stampWeight > 0.05f)
				{
					if (bIsCragLayer || bIsRidgeCrest)
					{
						const double WearAffinity = 0.28 + 0.72 * planet::smoothstep(0.18, 0.68, static_cast<double>(LocalSample.wearMask));
						if (ItemRand > WearAffinity)
						{
							continue;
						}
						ScaleMult *= static_cast<float>(0.92 + 0.22 * LocalSample.wearMask);
					}
					else if (bIsMegaCliff)
					{
						const double StrataAffinity = 0.45 + 0.55 * planet::smoothstep(0.14, 0.62, static_cast<double>(LocalSample.strataMask));
						if (ItemRand > StrataAffinity)
						{
							continue;
						}
					}
					else if (bIsGrass || bIsFlower)
					{
						// Thin grass & wildflowers cleanly off active steep talus scree and wind-scoured bare rock crests
						// while keeping calm low-slope meadows and moist flow swales lush.
						const double FloraSlope = Terrain.slopeDegAt(Dir, 4.0);
						const double SteepFactor = planet::smoothstep(9.0, 20.0, FloraSlope);
						const double BareScree = planet::smoothstep(0.42, 0.78, static_cast<double>(LocalSample.talusMask)) * SteepFactor;
						const double BareCrest = planet::smoothstep(0.46, 0.80, static_cast<double>(LocalSample.wearMask)) * SteepFactor;
						const double FloraKeep = FMath::Clamp((1.0 - 0.80 * BareScree) * (1.0 - 0.82 * BareCrest), 0.08, 1.0);
						if (FloraKeep < 0.99 && ItemRand > FloraKeep)
						{
							continue;
						}
					}
				}

				const double CliffStepM = bIsMegaCliff ? 12.0 : 8.0;
				const double CliffSlopeDeg = Kind.bCliffFormation ? Terrain.slopeDegAt(Dir, CliffStepM) : 0.0;
				// Enforce strict geometric slope gates for cliff formations so PlanetScatter's soft
				// minSlopeDeg skirt never leaks megacliffs/shorecliffs onto smooth hillsides.
				if (bIsMegaCliff && CliffSlopeDeg < 42.0)
				{
					continue;
				}
				if (bIsShoreCliff && CliffSlopeDeg < 34.0)
				{
					continue;
				}
				if (bIsRidgeCrest && (CliffSlopeDeg < FMath::Max(5.5, Kind.Rules.minSlopeDeg - 0.5)
					|| CliffSlopeDeg > Kind.Rules.maxSlopeDeg + 1.0))
				{
					continue;
				}

				int32 Mesh = INDEX_NONE;
				planet::ERuntimeBiomeId ItemBiome = Out.DominantBiome;
				if (bHasBiomeCoverPools)
				{
					const double BiomeSlope = Kind.bCliffFormation ? CliffSlopeDeg
						: (Ground ? Ground->slopeDeg : Terrain.slopeDegAt(Dir));
					const planet::ResolvedBiome Resolved = Biomes->resolveAt(Terrain, Dir, LocalSample, BiomeSlope);
					const uint64 EdgeHash = planet::mix64(ItemHash ^ 0x517CC1B727220A95ull);
					const double EdgeDraw = planet::hashToUnit(EdgeHash);
					const planet::ERuntimeBiomeId ActiveBiome = (EdgeDraw < static_cast<double>(Resolved.primaryWeight))
						? Resolved.primary
						: Resolved.secondary;
					ItemBiome = ActiveBiome;
					if (const planet::BiomeDefinition* Def = Biomes->findBiome(ActiveBiome))
					{
						const bool bByLand = CoverSlot == planet::EBiomeScatterSlot::Bushes && CountryGround::LandDecides(Terrain, Dir);
						if (!Def->slot(CoverSlot).enabled && !bByLand)
						{
							continue;
						}
						const int32 BIdx = static_cast<int32>(ActiveBiome);
						if (Stream.BiomeKindMeshes[BIdx].IsValidIndex(KindIndex)
							&& !Stream.BiomeKindMeshes[BIdx][KindIndex].IsEmpty())
						{
							Mesh = PickWeightedFromPool(
								Stream.BiomeKindMeshes[BIdx][KindIndex],
								Stream.BiomeKindWeights[BIdx][KindIndex],
								static_cast<double>(Item.variant) / 4096.0);
						}
						else if (!bByLand)
						{
							// Strictly isolated: if this biome has zero meshes registered for this kind, do not leak another biome's mesh.
							continue;
						}
					}
				}
				if (Mesh == INDEX_NONE)
				{
					Mesh = Weights.Num() - 1;
					double Draw = static_cast<double>(Item.variant) / 4096.0 * TotalWeight;
					for (int32 Candidate = 0; Candidate < Weights.Num(); ++Candidate)
					{
						Draw -= Weights[Candidate];
						if (Draw <= 0.0)
						{
							Mesh = Candidate;
							break;
						}
					}
				}

				const FVector Up = PlanetUnreal::Direction(Dir);
				const float EffScale = Item.scale * ScaleMult;
				double SinkM = Kind.SinkM;
				FVector RecessCm = FVector::ZeroVector;
				FVector CliffPlaneN = FVector::ZeroVector;
				FVector ScaleVec(EffScale);
				// Normalize grass height from actual mesh bounds so both 0.35 m Poly Haven tufts and
				// 0.90-1.25 m Megascans clumps sit at natural knee/shin height (~0.25-0.44 m), while
				// keeping lush meadow tuft breadth across mid/far crossed cards.
				if (bIsBed)
				{
					// Width of each plant is already baked. Scaling a whole bed
					// like a single blade opens gaps between adjoining patches.
					const double Span = 1.15*FMath::Lerp(1., Growth.grassSpread, .19);
					ScaleVec = FVector(Span,Span,EffScale * Growth.grassHeight);
					SinkM = .022;
				}
				else if (bIsGrass)
				{
					const float RawGrassHeightM = (Stream.KindMeshHeightM.IsValidIndex(KindIndex) && Stream.KindMeshHeightM[KindIndex].IsValidIndex(Mesh))
						? Stream.KindMeshHeightM[KindIndex][Mesh]
						: 0.42f;
					const bool bTallPastureBiome = (ItemBiome == planet::ERuntimeBiomeId::Arden_FoothillFarmland);
					if (bTallPastureBiome)
					{
						// Foothill farmland / wild pasture: let rough_meadow_grass_skfjj & wild_grass_vczndjqja
						// stand at natural waist-high tall pasture / wheatfield height (~0.75-0.95 m).
						const float TargetHeightM = bIsGrassNear ? 0.78f : (bIsGrassMid ? 0.84f : 0.90f);
						const float HeightNorm = FMath::Clamp(TargetHeightM / FMath::Max(RawGrassHeightM, 0.35f), 0.65f, 1.12f);
						const float HorizBoost = bIsGrassNear ? 1.12f : (bIsGrassMid ? 1.24f : 1.38f);
						ScaleVec = FVector(EffScale * HorizBoost, EffScale * HorizBoost, EffScale * HeightNorm);
					}
					else
					{
						// Natural Arden meadows / highlands / marsh (wild_grass_vlkhcbxia native 0.20-0.54 m):
						// preserve native short-tuft proportions (never over-squash) with generous overlapping
						// horizontal spread across near, mid, and far rings so meadows stay lush out to 160 m.
						const float TargetMeadowHeightM = bIsGrassNear ? 0.38f : (bIsGrassMid ? 0.42f : 0.46f);
						const float HeightNorm = FMath::Clamp(TargetMeadowHeightM / FMath::Max(RawGrassHeightM, 0.30f), 0.75f, 1.08f);
						const float HorizBoost = bIsGrassNear ? 1.38f : (bIsGrassMid ? 1.68f : 2.35f);
						ScaleVec = FVector(EffScale * HorizBoost, EffScale * HorizBoost, EffScale * HeightNorm);
					}
					const double Across = Growth.grassSpread * Kind.Spread;
					ScaleVec *= FVector(Across, Across, Growth.grassHeight * (1. + .14 * (Kind.Spread - 1.)));
				}
				else if (bLivingFloor && (bIsFern || bIsUnderstory))
				{
					// One compact rosette scan supplies both mature fronds
					// and the lower juveniles around a clearing. Break up
					// repeated crowns with unequal growth along each axis.
					const double Age = planet::hashToUnit(planet::mix64(ItemHash ^ 0xDABE69AF41ull));
					const double Long = planet::hashToUnit(planet::mix64(ItemHash ^ 0xBC40FA9128ull));
					const double Size = (bIsFern ? .60 : .40) + (.46 + .16*Growth.fronds) * Age;
					ScaleVec *= FVector(Size*(.83+.33*Long), Size*(1.17-.33*Long), Size*(.89+.24*Age));
				}
				else if (bIsFlower)
				{
					// Slightly broaden wildflower clump footprints so blooms read vibrantly across meadows.
					ScaleVec = FVector(EffScale * 1.10f, EffScale * 1.10f, EffScale * 0.92f);
				}
				// Dry shrubs and rosettes can share a scatter pool. Only the wide,
				// low crowns need all their leaf roots seated on the local slope.
				const bool bRosette = bIsAridPlant && Stream.KindMeshes[KindIndex].IsValidIndex(Mesh)
					&& Stream.GroundHuggingMeshIndices.Contains(Stream.KindMeshes[KindIndex][Mesh]);
				// The restored grass crowns have many real roots across the mesh.
				// Rotate their contact plane about the original placement point.
				const bool bAlpineClump = bAlpineWorld && (bIsGrassMid || bIsGrassFar)
					&& Stream.KindMeshes[KindIndex].IsValidIndex(Mesh)
					&& Stream.GroundHuggingMeshIndices.Contains(Stream.KindMeshes[KindIndex][Mesh]);
				const FVector RootUp = (bIsBed || bRosette || bAlpineClump) && Ground
					? PlanetUnreal::Direction(planet::toDouble(Ground->normal)).GetSafeNormal() : Up;
				if (bRosette)
				{
					// The crown includes up to 16 mm of uneven basal stem.
					// Embed in the slope normal so that width never adds a gap.
					SinkM = .020 * EffScale;
				}
				FQuat Rot = UprightRotation(RootUp, Item.yawRad);
				static const bool bLyingWood = FParse::Param(FCommandLine::Get(), TEXT("RockSkin"));
				if (bLyingWood && (bIsDeadWood || bIsBranch) && Stream.KindMeshRadiusM.IsValidIndex(KindIndex) && Stream.KindMeshRadiusM[KindIndex].IsValidIndex(Mesh)
					&& Stream.KindMeshHeightM[KindIndex][Mesh] < .9f * Stream.KindMeshRadiusM[KindIndex][Mesh])
				{
					// A log or a limb lies on the ground at its own two ends (stumps, being tall, stay upright), and settles where a hump would hold it up.
					const double Half = FMath::Clamp(.75 * Stream.KindMeshRadiusM[KindIndex][Mesh] * EffScale, .3, 6.);
					const planet::Vec3d Pole = FMath::Abs(Dir.z) < .99 ? planet::Vec3d(0., 0., 1.) : planet::Vec3d(1., 0., 0.);
					const planet::Vec3d East = planet::normalized(planet::cross(Pole, Dir)), North = planet::cross(Dir, East);
					const auto At = [&](const planet::Vec3d& Way) { return Terrain.heightAt(planet::normalized(Dir + Way * (Half / Radius))); };
					const double E1 = At(East), E0 = At(East * -1.), N1 = At(North), N0 = At(North * -1.);
					const planet::Vec3d Lies = planet::normalized(Dir - East * ((E1 - E0) / (2. * Half)) - North * ((N1 - N0) / (2. * Half)));
					Rot = UprightRotation(PlanetUnreal::Direction(Lies), Item.yawRad);
					SinkM += FMath::Clamp(.6 * (planet::length(Item.position) - Radius - .25 * (E1 + E0 + N1 + N0)), 0., .35 * Stream.KindMeshHeightM[KindIndex][Mesh] * EffScale);
					// One scanned trunk stood on a root: its longer half (its own +X) rises a tenth of its length and hung most of a metre in the air.
					if (Stream.ProppedMeshIndex != INDEX_NONE && Stream.KindMeshes[KindIndex].IsValidIndex(Mesh) && Stream.KindMeshes[KindIndex][Mesh] == Stream.ProppedMeshIndex)
					{
						Rot = Rot * FQuat(FVector::RightVector, .107);
						SinkM += .48 * EffScale;
					}
				}
				if (Kind.bCliffFormation)
				{
					const double SlopeSin = FMath::Sin(FMath::DegreesToRadians(FMath::Clamp(CliffSlopeDeg, 0.0, 82.0)));
					const planet::Vec3d Pole = FMath::Abs(Dir.z) < 0.99 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
					const planet::Vec3d TanE = planet::normalized(planet::cross(Pole, Dir));
					const planet::Vec3d TanN = planet::cross(Dir, TanE);
					const double StepArc = CliffStepM / Radius;
					const double dE = (Terrain.heightAt(planet::normalized(Dir + TanE * StepArc))
						- Terrain.heightAt(planet::normalized(Dir - TanE * StepArc))) / (2.0 * CliffStepM);
					const double dN = (Terrain.heightAt(planet::normalized(Dir + TanN * StepArc))
						- Terrain.heightAt(planet::normalized(Dir - TanN * StepArc))) / (2.0 * CliffStepM);

					// Exact downhill gradient vector in the planet tangent plane.
					const planet::Vec3d DownhillPlanet = -TanE * dE - TanN * dN;
					const double GradLen = planet::length(DownhillPlanet);
					const FVector SurfNormal = PlanetUnreal::Direction(planet::normalized(Dir + DownhillPlanet));
					CliffPlaneN = SurfNormal;
					// Stay upright along planet Up with gentle 15% lean into the hillside slope.
					const FVector TiltedUp = FMath::Lerp(Up, SurfNormal, 0.15f).GetSafeNormal();
					const FVector DownhillUnreal = GradLen > 1.0e-4
						? PlanetUnreal::Direction(DownhillPlanet * (1.0 / GradLen))
						: FQuat(Up, Item.yawRad).RotateVector(PlanetUnreal::Direction(TanE));

					const double JitterUnit = FMath::Sin(static_cast<double>(Item.yawRad) * 3.7);
					if (bIsRidgeCrest)
					{
						// Grounded rocky meadow outcrop aligned along the hill contour, deeply sunk into grass.
						const FVector ContourDir = FVector::CrossProduct(Up, DownhillUnreal).GetSafeNormal();
						const double FlipSign = FMath::Cos(static_cast<double>(Item.yawRad) * 2.3) >= 0.0 ? 1.0 : -1.0;
						const FVector SpineAxis = ContourDir.IsNearlyZero() ? DownhillUnreal : ContourDir * FlipSign;
						const float JitterRad = static_cast<float>(FMath::DegreesToRadians(25.0 * JitterUnit));
						Rot = FRotationMatrix::MakeFromZX(TiltedUp, SpineAxis).ToQuat() * FQuat(FVector::UpVector, JitterRad);
						ScaleVec = FVector(EffScale * 1.18f, EffScale * 1.10f, EffScale * 0.72f);
						SinkM = Kind.SinkM + 4.2 * static_cast<double>(EffScale) * SlopeSin;
					}
					else
					{
						// Broad, low-profile cliff strata buttresses recessed deeply INTO the cliff face
						// along -DownhillUnreal so only natural strata ribs protrude cleanly.
						const float JitterRad = static_cast<float>(FMath::DegreesToRadians(14.0 * JitterUnit));
						Rot = FRotationMatrix::MakeFromZY(TiltedUp, -DownhillUnreal).ToQuat() * FQuat(FVector::UpVector, JitterRad);
						if (bIsMegaCliff)
						{
							ScaleVec = FVector(EffScale * 1.45f, EffScale * 1.30f, EffScale * 0.52f);
							SinkM = Kind.SinkM + 18.0 * static_cast<double>(EffScale) * SlopeSin;
							RecessCm = -DownhillUnreal * (9.5 * static_cast<double>(EffScale) * SlopeSin * 100.0);
						}
						else
						{
							ScaleVec = FVector(EffScale * 1.15f, EffScale * 1.05f, EffScale * 0.70f);
							SinkM = Kind.SinkM + 7.5 * static_cast<double>(EffScale) * SlopeSin;
							RecessCm = -DownhillUnreal * (4.8 * static_cast<double>(EffScale) * SlopeSin * 100.0);
						}
					}
				}
				else if (Kind.bGeological)
				{
					// Embed rocks & outcrops deeply using exact Radius * tan(slope) plus downhill
					// perimeter and convex-ridge probes so steep alpine cliffs never show floating rocks.
					const double Slope2M = Terrain.slopeDegAt(Dir, 2.0);
					const double Slope4M = Terrain.slopeDegAt(Dir, 4.0);
					const double Slope12M = Terrain.slopeDegAt(Dir, 12.0);
					const double LocalSlopeDeg = FMath::Max(Slope2M, Slope4M);
					const double MaxSlopeDeg = FMath::Max(LocalSlopeDeg, Slope12M);
					if (bHasFoliageWorld && (bIsRockLayer || bIsAridRock || bIsCragLayer) && MaxSlopeDeg > 34.0)
					{
						continue;
					}

					double MeadowExtraSinkM = 0.0;
					if (bIsCragLayer)
					{
						if (bIsAirlessMoon || bIsVolcanicWorld)
						{
							// Angular impact blocks and jagged volcanic crags keep crisp boulder proportions.
							ScaleVec = FVector(EffScale * 1.08f, EffScale * 1.05f, EffScale * 0.90f);
						}
						else
						{
							// Grounded chunky alpine outcrops (avoid thin flat pancakes that overhang steep slopes).
							ScaleVec = FVector(EffScale * 1.05f, EffScale * 1.05f, EffScale * 0.88f);
						}
					}
					else if (bIsShoreRock && LocalSlopeDeg < 20.0)
					{
						// Rounded wave-worn coastal & river stones/cobbles nestled naturally into gravel and sand.
						ScaleVec = FVector(EffScale * 1.12f, EffScale * 1.08f, EffScale * 0.72f);
					}
					else if (bMeadowStone)
					{
						// Subtle low-profile embedded mossy stones nestled into open grassy hills.
						ScaleVec = FVector(EffScale * 1.12f, EffScale * 1.06f, EffScale * 0.62f);
						MeadowExtraSinkM = 0.12 * static_cast<double>(EffScale);
					}

					const double FallbackFootRadiusM = bIsCragLayer ? 1.70 : bIsShoreRock ? 1.05 : 1.35;
					const double FallbackHeightM = bIsCragLayer ? 1.45 : bIsShoreRock ? 0.90 : 1.10;
					const double RawRadiusM = (Stream.KindMeshRadiusM.IsValidIndex(KindIndex) && Stream.KindMeshRadiusM[KindIndex].IsValidIndex(Mesh))
						? static_cast<double>(Stream.KindMeshRadiusM[KindIndex][Mesh])
						: FallbackFootRadiusM;
					const double RawHeightM = (Stream.KindMeshHeightM.IsValidIndex(KindIndex) && Stream.KindMeshHeightM[KindIndex].IsValidIndex(Mesh))
						? static_cast<double>(Stream.KindMeshHeightM[KindIndex][Mesh])
						: FallbackHeightM;
					const double BoulderRadiusM = RawRadiusM * static_cast<double>(FMath::Max(ScaleVec.X, ScaleVec.Y));
					const double BoulderHeightM = RawHeightM * static_cast<double>(ScaleVec.Z);

					const planet::Vec3d Pole = FMath::Abs(Dir.z) < 0.99 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
					const planet::Vec3d TanE = planet::normalized(planet::cross(Pole, Dir));
					const planet::Vec3d TanN = planet::cross(Dir, TanE);
					const double StepArc = 4.0 / Radius;
					const double dE = (Terrain.heightAt(planet::normalized(Dir + TanE * StepArc))
						- Terrain.heightAt(planet::normalized(Dir - TanE * StepArc))) / 8.0;
					const double dN = (Terrain.heightAt(planet::normalized(Dir + TanN * StepArc))
						- Terrain.heightAt(planet::normalized(Dir - TanN * StepArc))) / 8.0;
					const planet::Vec3d DownhillPlanet = -TanE * dE - TanN * dN;
					const double GradLen = planet::length(DownhillPlanet);
					const planet::Vec3d DownhillDir = GradLen > 1.0e-4 ? (DownhillPlanet * (1.0 / GradLen)) : TanE;
					const FVector DownhillUnreal = PlanetUnreal::Direction(DownhillDir);
					const FVector SurfNormal = PlanetUnreal::Direction(planet::normalized(Dir + DownhillPlanet));

					// Exact downhill tangent drop (Radius * tan(slope)) + direct perimeter height probe
					// so convex cliff lips & steep alpine shoulders NEVER leave an air gap below a rock!
					const double SlopeRad = FMath::DegreesToRadians(FMath::Clamp(LocalSlopeDeg, 0.0, 70.0));
					const double SlopeTan = FMath::Tan(SlopeRad);
					const double TangentDropM = BoulderRadiusM * SlopeTan;
					const double ProbeArc = FMath::Max(BoulderRadiusM, 1.0) / Radius;
					const double HDown = Terrain.heightAt(planet::normalized(Dir + DownhillDir * ProbeArc));
					const planet::Vec3d CrossDir = planet::normalized(planet::cross(Dir, DownhillDir));
					const double HSideA = Terrain.heightAt(planet::normalized(Dir + CrossDir * ProbeArc));
					const double HSideB = Terrain.heightAt(planet::normalized(Dir - CrossDir * ProbeArc));
					const double MinFootHeightM = FMath::Min3(HDown, HSideA, HSideB);
					const double DirectDropM = FMath::Max(0.0, HeightM - MinFootHeightM);
					const double RequiredSlopeDropM = FMath::Max(TangentDropM, DirectDropM);

					double BaseSinkM = 0.0;
					if (bIsShoreRock)
					{
						// Deeper embedment on ocean coasts (0.24 * EffScale) vs freshwater river/lake shoals
						// (0.20 * EffScale) so coastal boulders and riverbed cobbles sit solidly planted.
						const bool bFreshShoreRock = LocalSample.waterHeightM > 0.5;
						BaseSinkM = (bFreshShoreRock ? 0.20 : 0.24) * static_cast<double>(EffScale);
					}
					else
					{
						BaseSinkM = Kind.SinkM * FMath::Max(0.85, static_cast<double>(EffScale) * 0.75);
					}
					SinkM = BaseSinkM + RequiredSlopeDropM + MeadowExtraSinkM;

					if ((bIsRockLayer || bIsShoreRock || bIsAridRock || bIsCragLayer) && MaxSlopeDeg > 28.0)
					{
						// Extra embedment and uphill recess into steep >28 deg slopes so rocks sit securely below the downhill tangent.
						const double SteepBlend = planet::smoothstep(28.0, 36.0, MaxSlopeDeg);
						SinkM += TangentDropM * 0.25 * SteepBlend;
						RecessCm = -DownhillUnreal * (BoulderRadiusM * 0.22 * SteepBlend * 100.0);
					}
					if (bIsCragLayer)
					{
						// Distant crags (visible out to 750..1050 m) sit over coarser terrain LOD triangles:
						// absorb convex ridge chord undershoot so distant alpine crags never appear to hover!
						const double RidgeArc = 8.0 / Radius;
						const double HAvg8M = 0.25 * (
							Terrain.heightAt(planet::normalized(Dir + TanE * RidgeArc))
							+ Terrain.heightAt(planet::normalized(Dir - TanE * RidgeArc))
							+ Terrain.heightAt(planet::normalized(Dir + TanN * RidgeArc))
							+ Terrain.heightAt(planet::normalized(Dir - TanN * RidgeArc)));
						const double ConvexityDropM = FMath::Max(0.0, HeightM - HAvg8M);
						SinkM += ConvexityDropM;
					}
					if (bHasFoliageWorld && (bIsRockLayer || bIsAridRock || bIsCragLayer) && SinkM >= BoulderHeightM * 0.82)
					{
						// Skip loose rocks on sharp convex cliff lips where grounding requires burying >82% of the mesh.
						continue;
					}

					const float TiltAlpha = bIsCragLayer ? 0.42f : 0.32f;
					const FVector TiltedUp = FMath::Lerp(Up, SurfNormal, TiltAlpha).GetSafeNormal();
					Rot = UprightRotation(TiltedUp, Item.yawRad);
				}
				const FVector Location = PlanetUnreal::Position(Item.position - OriginM) - (bRosette ? RootUp : Up) * (SinkM * 100.0) + RecessCm;
				const double Moisture = Terrain.climateAt(Dir, HeightM).moisture;
				const double DrynessVal = FMath::Max(1.0 - planet::smoothstep(0.2, 0.6, Moisture), CoastalDryBoost);
				Out.Transforms[Mesh].Add(FTransform(Rot, Location, ScaleVec));
				const float Age = static_cast<float>(planet::hashToUnit(planet::mix64(ItemHash ^ 0xDABE69AF41ull)));
				if (Kind.bCliffFormation && Stream.bStrataCliffs)
				{
					// Terrain contact plane in metres relative to the recessed
					// mesh origin. Retain the full grade before any artistic tilt.
					const double Offset = CliffPlaneN.Dot(RecessCm*.01 - Up*SinkM);
					Out.Soil[Mesh].Add(FVector4f(FVector3f(CliffPlaneN),static_cast<float>(Offset)));
				}
				else
				{
					Out.Soil[Mesh].Add(FVector4f(static_cast<float>(DrynessVal), static_cast<float>(Growth.shade),
						static_cast<float>(Growth.phase), static_cast<float>(.52 * Age + .48 * Growth.senescence)));
				}
				if (bIsFlower && FlowerDrift > 0.35)
				{
					// Add a tight same-species companion bloom in peak sunlit open-meadow drifts
					// so wildflowers form rich natural patches blooming above the grass canopy.
					const uint64 CompHash = planet::mix64(ItemHash ^ 0xA0761D6478BD642Full);
					const double CompAngle = planet::hashToUnit(CompHash) * 2.0 * planet::kPi;
					const double CompDistM = 0.55 + 0.60 * planet::hashToUnit(planet::mix64(CompHash));
					const planet::Vec3d CompPole = FMath::Abs(Dir.z) < 0.99 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
					const planet::Vec3d CompTanE = planet::normalized(planet::cross(CompPole, Dir));
					const planet::Vec3d CompTanN = planet::cross(Dir, CompTanE);
					const planet::Vec3d CompDir = planet::normalized(Dir
						+ (CompTanE * FMath::Cos(CompAngle) + CompTanN * FMath::Sin(CompAngle)) * (CompDistM / Radius));
					const planet::TerrainSample CompSample = Terrain.sampleAt(CompDir);
					if (planet::heightAboveWaterM(CompSample) >= 0.9 && Terrain.slopeDegAt(CompDir, 4.0) <= 24.0)
					{
						const FVector CompUp = PlanetUnreal::Direction(CompDir);
						const planet::Vec3d CompPosM = CompDir * (Radius + CompSample.heightM);
						const FVector CompLoc = PlanetUnreal::Position(CompPosM - OriginM) - CompUp * (SinkM * 100.0);
						const float CompYaw = Item.yawRad + 2.1f;
						const FQuat CompRot = UprightRotation(CompUp, CompYaw);
						const double CompScaleFactor = 0.82 + 0.24 * planet::hashToUnit(planet::mix64(CompHash ^ 0xE7037ED1A0B428DBull));
						Out.Transforms[Mesh].Add(FTransform(CompRot, CompLoc, ScaleVec * CompScaleFactor));
						Out.Soil[Mesh].Add(FVector4f(static_cast<float>(DrynessVal),0.f,0.f,Age));
					}
				}
			}
		});
	}
}

APlanetActor::APlanetActor()
{
	PrimaryActorTick.bCanEverTick = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	SetRootComponent(Root);
}

bool APlanetActor::HasActiveStreamWork() const
{
	if (bHasCamera || !ShownChunks.IsEmpty() || !ReadyChunks.IsEmpty()
		|| !WantedChunks.IsEmpty() || !PendingChunks.IsEmpty() || !ChunkLaunchQueue.IsEmpty())
	{
		return true;
	}
	for (const FLayer& Layer : Layers)
	{
		if (!Layer.Cells.IsEmpty() || !Layer.Wanted.IsEmpty() || !Layer.Pending.IsEmpty() || !Layer.LaunchQueue.IsEmpty())
		{
			return true;
		}
	}
	return false;
}

#include "PlanetLumenGround.inl"

void APlanetActor::CommitUpdatedTerrainModel(const TSharedPtr<planet::TerrainModel, ESPMode::ThreadSafe>& UpdatedModel)
{
	ResetFieldPages();
	Model = UpdatedModel;
	if (Stream.IsValid())
	{
		TSharedPtr<FPlanetStream, ESPMode::ThreadSafe> UpdatedStream = MakeShared<FPlanetStream, ESPMode::ThreadSafe>();
		UpdatedStream->Model = UpdatedModel;
		UpdatedStream->BiomeRegistry = Stream->BiomeRegistry;
		UpdatedStream->Archetype = Stream->Archetype;
		UpdatedStream->bBuildWater = Stream->bBuildWater;
		UpdatedStream->bFieldSurface = Stream->bFieldSurface;
		UpdatedStream->Grove = Stream->Grove;
		UpdatedStream->bIslandCanopy = Stream->bIslandCanopy;
		UpdatedStream->bStrataCliffs = Stream->bStrataCliffs;
		UpdatedStream->bCones = Stream->bCones;
		UpdatedStream->TreeKind = Stream->TreeKind;
		UpdatedStream->TreeWeight = Stream->TreeWeight;
		UpdatedStream->TreeAssets = Stream->TreeAssets;
		UpdatedStream->bStands = Stream->bStands;
		UpdatedStream->Crags = Stream->Crags;
		UpdatedStream->FieldRocks = Stream->FieldRocks;
		UpdatedStream->bLowPlants = Stream->bLowPlants;
		UpdatedStream->bWoodFloor = Stream->bWoodFloor;
		UpdatedStream->bMeadow = Stream->bMeadow;
		UpdatedStream->Stones = Stream->Stones;
		UpdatedStream->Straw = Stream->Straw;
		UpdatedStream->BiomeTreeMeshes = Stream->BiomeTreeMeshes;
		UpdatedStream->BiomeTreeWeights = Stream->BiomeTreeWeights;
		UpdatedStream->Kinds = Stream->Kinds;
		UpdatedStream->KindMeshes = Stream->KindMeshes;
		UpdatedStream->KindWeights = Stream->KindWeights;
		UpdatedStream->KindMeshRadiusM = Stream->KindMeshRadiusM;
		UpdatedStream->KindMeshHeightM = Stream->KindMeshHeightM;
		UpdatedStream->BiomeKindMeshes = Stream->BiomeKindMeshes;
		UpdatedStream->BiomeKindWeights = Stream->BiomeKindWeights;
		UpdatedStream->MegascansCoverMeshIndices = Stream->MegascansCoverMeshIndices;
		UpdatedStream->GroundHuggingMeshIndices = Stream->GroundHuggingMeshIndices;
		UpdatedStream->ProppedMeshIndex = Stream->ProppedMeshIndex;
		if (Stream->LumenGround) { Stream->LumenGround->Clear(); } // (laid anew on the new land)
		Stream = MoveTemp(UpdatedStream);
		Sight.reset(); // (a look-out still under way delivers to the old queue)
		bLookingOut = false;
	}

	for (TPair<uint64, TObjectPtr<UProceduralMeshComponent>>& Pair : ShownChunks)
	{
		if (Pair.Value)
		{
			Pair.Value->DestroyComponent();
		}
	}
	ShownChunks.Reset();
	for (TPair<uint64, TObjectPtr<UProceduralMeshComponent>>& Pair : ReadyChunks)
	{
		if (Pair.Value)
		{
			Pair.Value->DestroyComponent();
		}
	}
	ReadyChunks.Reset();
	for (TObjectPtr<UProceduralMeshComponent>& Retired : PendingDestroyChunks)
	{
		if (Retired)
		{
			Retired->DestroyComponent();
		}
	}
	PendingDestroyChunks.Reset();
	PatchExchanges.clear();
	ExchangesLeft = 0;
	WantedChunks.Reset(); StepChunks.Reset();
	TakeBackLand();
	PendingChunks.Reset();
	DraftChunks.Reset();
	LandErrors.Reset();
	CoarseChunks.Reset();
	CoarseSince.Reset();
	SharpeningChunks.Reset(); RefiningChunks.Reset(); FineChunks.Reset();
	ChunkLaunchQueue.Reset();

	CellRetirements.reset();
	bDirtyMeadow = true;
	CellLaunches.reset();
	for (FLayer& Layer : Layers)
	{
		for (TPair<uint64, TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>>>& CellPair : Layer.Cells)
		{
			for (UHierarchicalInstancedStaticMeshComponent* Comp : CellPair.Value)
			{
				if (Comp)
				{
					Comp->DestroyComponent();
				}
			}
		}
		Layer.Cells.Reset();
		Layer.CellInstances.Reset();
		Layer.Wanted.Reset();
		Layer.PreviousWanted.Reset();
		Layer.Pending.Reset();
		Layer.LaunchQueue.Reset();
	}
	for (FClearing& Clearing : Clearings)
	{
		Clearing.Hidden.Reset();
	}
	TreeCount = 0;
	CoverCount = 0;
	bHasCamera = false;
	bVistaTerrainHintDirty = true;
	bVistaLayerHintDirty = true;
	bUpToDate = false;
}

double APlanetActor::AddSite(const planet::Vec3d& GroundDir, const double RadiusM, const double BlendM,
	const double PitOuterHalfM, const double PitInnerHalfM, const double PitDepthM)
{
	if (!Model.IsValid())
	{
		return 0.0;
	}

	// Fast startup path (before the planet has streamed any chunks or scatter tasks): mutate in-place.
	if (!HasActiveStreamWork())
	{
		return const_cast<planet::TerrainModel&>(*Model).addSite(
			GroundDir, RadiusM, BlendM, PitOuterHalfM, PitInnerHalfM, PitDepthM).heightM;
	}

	// Thread-safe runtime site flattening: clone TerrainModel & FPlanetStream so any in-flight worker tasks
	// finish safely against their immutable snapshot, then invalidate cached chunks & cover cells for rebuild.
	TSharedPtr<planet::TerrainModel, ESPMode::ThreadSafe> UpdatedModel =
		MakeShared<planet::TerrainModel, ESPMode::ThreadSafe>(*Model);
	const double SiteHeightM = UpdatedModel->addSite(
		GroundDir, RadiusM, BlendM, PitOuterHalfM, PitInnerHalfM, PitDepthM).heightM;
	CommitUpdatedTerrainModel(UpdatedModel);
	return SiteHeightM;
}

double APlanetActor::AddMicroGradedSite(const planet::Vec3d& SiteDir, const planet::Vec3d& SiteNorth,
	const double OuterBoundRadiusM, const TArray<planet::TerrainModel::SitePadPatch>& Patches)
{
	if (!Model.IsValid())
	{
		return 0.0;
	}

	std::vector<planet::TerrainModel::SitePadPatch> StdPatches;
	StdPatches.reserve(static_cast<size_t>(Patches.Num()));
	for (const planet::TerrainModel::SitePadPatch& Patch : Patches)
	{
		StdPatches.push_back(Patch);
	}

	if (!HasActiveStreamWork())
	{
		return const_cast<planet::TerrainModel&>(*Model).addMicroGradedSite(
			SiteDir, SiteNorth, OuterBoundRadiusM, StdPatches).heightM;
	}

	TSharedPtr<planet::TerrainModel, ESPMode::ThreadSafe> UpdatedModel =
		MakeShared<planet::TerrainModel, ESPMode::ThreadSafe>(*Model);
	const double SiteHeightM = UpdatedModel->addMicroGradedSite(
		SiteDir, SiteNorth, OuterBoundRadiusM, StdPatches).heightM;
	CommitUpdatedTerrainModel(UpdatedModel);
	return SiteHeightM;
}

double APlanetActor::AddTerracedCitySite(const planet::Vec3d& SiteDir, const planet::Vec3d& SiteNorth,
	const planet::TerrainModel::SiteTerraceField& Given,
	const TArray<planet::TerrainModel::SitePadPatch>& PadPatches)
{
	if (!Model.IsValid())
	{
		return 0.0;
	}
	planet::TerrainModel::SiteTerraceField Field = Given;
	// (-MeridianEdge: Port Meridian's new outskirts. The land comes up to their floors.)
	static const bool bEdge = FParse::Param(FCommandLine::Get(), TEXT("MeridianEdge"));
	static bool bEdgeSaid = false;
	if (!bEdge && !bEdgeSaid) { bEdgeSaid = true; UE_LOG(LogTemp, Display, TEXT("[edge] land strip off: no -MeridianEdge, no file read, no ground moved")); }
	if (const planet::Vec3d Meridian(.8595, .05199, -.50854); bEdge && Model->nature() && !Field.rim && planet::length(SiteDir - Meridian) * Model->radiusM() < 2000. && Model->radiusM() > 9.e5)
	{
		TArray<uint8> Bytes;
		const FString File = FPaths::ProjectContentDir() / TEXT("Terrain/Stamps/arden/meridian_edge.rim");
		if (FFileHelper::LoadFileToArray(Bytes, *File)) { Field.rim = planet::RimStrip::read(Bytes.GetData(), static_cast<size_t>(Bytes.Num())); }
		if (Field.rim) { UE_LOG(LogTemp, Display, TEXT("[edge] the land rises to the city's outer floors, %d small landing places keep the wood away"), int32(Field.rim->boxes.size())); }
		else { UE_LOG(LogTemp, Error, TEXT("[nature] meridian_edge.rim MISSING or REFUSED: the land stays below the city's outer floors")); }
	}

	std::vector<planet::TerrainModel::SitePadPatch> StdPatches;
	StdPatches.reserve(static_cast<size_t>(PadPatches.Num()));
	for (const planet::TerrainModel::SitePadPatch& Patch : PadPatches)
	{
		StdPatches.push_back(Patch);
	}

	if (!HasActiveStreamWork())
	{
		return const_cast<planet::TerrainModel&>(*Model).addTerracedCitySite(
			SiteDir, SiteNorth, Field, StdPatches).heightM;
	}

	TSharedPtr<planet::TerrainModel, ESPMode::ThreadSafe> UpdatedModel =
		MakeShared<planet::TerrainModel, ESPMode::ThreadSafe>(*Model);
	const double SiteHeightM = UpdatedModel->addTerracedCitySite(
		SiteDir, SiteNorth, Field, StdPatches).heightM;
	CommitUpdatedTerrainModel(UpdatedModel);
	return SiteHeightM;
}

planet::Vec3d APlanetActor::ToPlanetM(const FVector& WorldCm) const
{
	return PlanetUnreal::ToPlanetPosition(WorldCm - GetActorLocation());
}

FString APlanetActor::DescribeLocalCover(const FVector& LensCm, const double RangeM) const
{
	if (!Stream || !Model)
	{
		return TEXT("inactive");
	}
	const planet::Vec3d Dir = planet::normalized(ToPlanetM(LensCm));
	const planet::TerrainSample At = Model->sampleAt(Dir);
	const planet::Climate Region = Model->climateAt(Dir, At.heightM);
	const double Slope = Model->slopeDegAt(Dir);
	const double Forest = planet::forestCoverAt(*Model, Dir, At, Slope);
	const FVector GroundCm = GetActorLocation() + PlanetUnreal::Position(Dir * (Model->radiusM() + At.heightM));
	FString Summary = FString::Printf(TEXT("agl=%.2f site=%.3f slope=%.1f temp=%.1f wet=%.2f forest=%.2f"),
		planet::length(ToPlanetM(LensCm)) - Model->radiusM() - At.heightM, Model->siteAt(Dir), Slope,
		Region.temperatureC, Region.moisture, Forest);
	if (BiomeRegistry)
	{
		const auto Biome = BiomeRegistry->resolveAt(*Model, Dir, At, Slope);
		Summary += FString::Printf(TEXT(" %s"), ANSI_TO_TCHAR(planet::BiomeRegistry::biomeIdToString(Biome.primary)));
	}
	const double RangeCm = RangeM * 100.;
	double RenderHeightCm;
	int32 RenderLevel;
	VisibleGround(GroundCm, RenderHeightCm, RenderLevel);
	Summary += FString::Printf(TEXT(" mesh=%.2fcm L%d/%d retiring=%d"), RenderHeightCm, RenderLevel, MaxLevel, CellRetirements.count());
	const bool bTraceBands = FParse::Param(FCommandLine::Get(), TEXT("TraceFieldCover"));
	int32 Fans[6] = {};
	int64 DirectInView = 0;
	double LastDirectInViewM = 0.;
	int64 Grouped = SurveyGroups + FieldGroups, GrassRecords = Grouped + FieldRoots, GrassTufts = SurveyTufts + FieldRootCount;
	double LastTreeM = 0., LastGrassM = FMath::Max(SurveyLastM,FieldEndM);
	for (int32 Index = 0; Index + 1 < Layers.Num(); ++Index)
	{
		const FLayer& Layer = Layers[Index];
		int32 Count = 0;
		TSet<UStaticMesh*> Meshes;
		double Best = RangeCm * RangeCm;
		FVector Close = FVector::ZeroVector;
		FString Nearest;
		double Tip = 0.;
		const bool bGrassBand = Index > 0 && FCString::Strncmp(Stream->Kinds[Index-1].Name, TEXT("grass_"),6) == 0;
		for (const auto& Cell : Layer.Cells)
		{
			for (UHierarchicalInstancedStaticMeshComponent* Batch : Cell.Value)
			{
				if (bTraceBands && Batch && (Index == 0 || bGrassBand))
				{
					// Count only meshes actually present inside their component's
					// draw interval. GPU frustum and occlusion tests come later.
					const bool bGrouped = bGrassBand && Batch->GetStaticMesh() &&
						Batch->GetStaticMesh()->GetName().StartsWith(TEXT("SM_Patch_MS_"));
					const FVector Eye = Batch->GetComponentTransform().InverseTransformPosition(LensCm);
					for (int32 I = 0; I < Batch->GetInstanceCount(); ++I)
					{
						FTransform Transform;
						if (!Batch->GetInstanceTransform(I,Transform,false) || Transform.GetScale3D().X <= .01) { continue; }
						const double Cm = FVector::Dist(Transform.GetLocation(),Eye);
						if (Cm < Batch->InstanceMinDrawDistance ||
							(Batch->InstanceEndCullDistance > 0 && Cm > Batch->InstanceEndCullDistance)) { continue; }
						const double Metres = .01 * Cm;
						if (!Index) { LastTreeM = FMath::Max(LastTreeM,Metres); }
						else
						{
							++GrassRecords;
							if (GrassLens.IsSet() && !bGrouped && GrassLens->intersects(
								ToPlanetM(Batch->GetComponentTransform().TransformPosition(Transform.GetLocation())),0.))
							{
								++DirectInView;
								LastDirectInViewM = FMath::Max(LastDirectInViewM,Metres);
							}
							if (bGrouped) { ++Grouped; }
							GrassTufts += bGrouped ? 50 : 1;
							LastGrassM = FMath::Max(LastGrassM,Metres);
							++Fans[Metres < 80. ? 0 : Metres < 160. ? 1 : Metres < 320. ? 2 :
								Metres < 480. ? 3 : Metres < 640. ? 4 : 5];
						}
					}
				}
				if (!Batch || !Batch->Bounds.GetBox().ExpandBy(RangeCm).IsInside(GroundCm))
				{
					continue;
				}
				const FVector Local = Batch->GetComponentTransform().InverseTransformPosition(GroundCm);
				for (int32 I = 0; I < Batch->GetInstanceCount(); ++I)
				{
					FTransform T;
					if (Batch->GetInstanceTransform(I, T, false) && T.GetScale3D().X > 0.01
						&& FVector::DistSquared(T.GetLocation(), Local) <= RangeCm * RangeCm)
					{
						++Count;
						Meshes.Add(Batch->GetStaticMesh());
						const double Sq = FVector::DistSquared(T.GetLocation(), Local);
						if (Sq < Best && Index == 1 && Batch->GetStaticMesh())
						{
							Best = Sq;
							const FTransform InWorld = T * Batch->GetComponentTransform();
							Close = InWorld.GetLocation();
							Nearest = Batch->GetStaticMesh()->GetName();
							const FBox Box = Batch->GetStaticMesh()->GetBoundingBox();
							Tip = FVector::DotProduct(InWorld.TransformVector(FVector::UpVector * Box.Max.Z), UpAt(Close));
						}
					}
				}
			}
		}
		if (Count || Index < 4)
		{
			const TCHAR* Name = Index ? Stream->Kinds[Index - 1].Name : TEXT("tree");
			Summary += FString::Printf(TEXT(" %s=%d/%d"), Name, Count, Meshes.Num());
			if (!Nearest.IsEmpty())
			{
				double Drawn;
				int32 Depth;
				VisibleGround(Close, Drawn, Depth);
				Summary += FString::Printf(TEXT("(%s %.0fcm root=%.2fcm tip=%.2fcm L%d)"), *Nearest,
					FMath::Sqrt(Best), -Drawn, Tip-Drawn, Depth);
			}
		}
	}
	if (bTraceBands)
	{
		Summary += FString::Printf(TEXT(" records=%lld grouped=%lld clumps=%lld"),GrassRecords,Grouped,GrassTufts);
		if (GrassLens.IsSet())
		{
			Summary += FString::Printf(TEXT(" directInFrame=%lld directLast=%.2fm groupedTufts=%lld"),DirectInView,LastDirectInViewM,SurveyTufts + FieldRootCount - FieldRoots);
		}
		if (FieldMode) { Summary += FString::Printf(TEXT(" fieldMode=%d cards=%d roots=%d"),FieldMode,FieldCards,FieldRoots); }
		Summary += FString::Printf(TEXT(" field=%.1fm treeline=%.1fm grass80/160/320/480/640/more=%d/%d/%d/%d/%d/%d"),
			LastGrassM, LastTreeM, Fans[0], Fans[1], Fans[2], Fans[3], Fans[4], Fans[5]);
	}
	return Summary;
}

planet::WeatherClimate APlanetActor::Climate() const
{
	planet::WeatherClimate Region;
	const FPlanetAtmoConfig& Air = VisualConfig.Atmo;
	Region.radiusM = Model ? Model->radiusM() : 0.;
	Region.seed = Model ? Model->params().seed : 0u;
	Region.coverage = Air.bHasClouds ? Air.CloudCoverage : 0.;
	Region.atmosphereTopM = Air.bHasAtmosphere ? Air.AtmoHeightKm * 1000. : 0.;
	Region.density = Air.bHasAtmosphere ? FMath::Max(.1f, Air.CloudDensity) : 0.;
	Region.cloudFloorM = FMath::Clamp(Air.CloudAltKm * .55, 2.5, 6.) * 1000. - 650.;
	const auto Type = VisualConfig.Archetype;
	Region.waterCycle = Air.bHasClouds && (Type == EPlanetArchetype::Earthlike || Type == EPlanetArchetype::Alpine
		|| Type == EPlanetArchetype::Ocean || Type == EPlanetArchetype::IceMoon);
	static const planet::WeatherPattern Pattern = []()
	{
		FString Name;
		FParse::Value(FCommandLine::Get(), TEXT("WeatherQA="), Name);
		if (Name.Equals(TEXT("clear"), ESearchCase::IgnoreCase)) return planet::WeatherPattern::Clear;
		if (Name.Equals(TEXT("rain"), ESearchCase::IgnoreCase)) return planet::WeatherPattern::Rain;
		if (Name.Equals(TEXT("snow"), ESearchCase::IgnoreCase)) return planet::WeatherPattern::Snow;
		return planet::WeatherPattern::Natural;
	}();
	Region.pattern = SpaceDailyRain::bHoldDry ? planet::WeatherPattern::Clear : Pattern;
	if (Type == EPlanetArchetype::Earthlike && Region.seed == 42u && FMath::Abs(Region.radiusM-planet::kArdenRadiusM) < 1.)
	{
		static const bool bPlanetWide = FParse::Param(FCommandLine::Get(), TEXT("WeatherEverywhere"));
		if (!bPlanetWide) { Region.showerCentre = planet::kArdenValley; }
		Region.lowCentre = planet::kArdenLow;
	}
	switch (VisualConfig.Archetype)
	{
	case EPlanetArchetype::Volcanic: Region.speedMps = 21.; break;
	case EPlanetArchetype::Desert: Region.speedMps = 18.; break;
	case EPlanetArchetype::Alpine: Region.speedMps = 15.; break;
	case EPlanetArchetype::Ocean: Region.speedMps = 22.; break;
	case EPlanetArchetype::Toxic: Region.speedMps = -23.; break;
	case EPlanetArchetype::IceMoon: Region.speedMps = 10.; break;
	default: break;
	}
	SpaceCloudscape::Tell(Region, *this);
	return Region;
}

planet::Weather APlanetActor::WeatherAt(const FVector& WorldCm) const
{
	const UWorld* World = GetWorld();
	const auto Region = Climate();
	const auto P = ToPlanetM(WorldCm);
	auto Air = planet::weatherAt(Region, P, SpaceCloudscape::Clock(World));
	if (Air.shower > 0. && Model)
	{
		const auto Local = Model->climateAt(planet::normalized(P), planet::length(P) - Region.radiusM);
		Air.snowFraction = planet::snowFraction(Local.temperatureC, Region.pattern);
	}
	return Air;
}

FVector APlanetActor::WindMpsAt(const FVector& WorldCm) const
{
	return PlanetUnreal::Direction(WeatherAt(WorldCm).windMps);
}

FVector APlanetActor::FromPlanetM(const planet::Vec3d& PlanetM) const
{
	return GetActorLocation() + PlanetUnreal::Position(PlanetM);
}

double APlanetActor::HeightAboveGroundM(const FVector& WorldCm) const
{
	const planet::Vec3d At = ToPlanetM(WorldCm);
	const double SurfaceH = Model->heightAt(planet::normalized(At));
	const double FloorH = (VisualConfig.bHasWater && !bBare) ? FMath::Max(SurfaceH, 0.0) : SurfaceH;
	return planet::length(At) - Model->radiusM() - FloorH;
}

FVector APlanetActor::GroundUnder(const FVector& WorldCm) const
{
	const planet::Vec3d Dir = planet::normalized(ToPlanetM(WorldCm));
	// (Worlds with an ocean stop at sea level; dry worlds' basins and craters go as deep as they go.)
	const double High = Model->heightAt(Dir);
	const double FloorH = (VisualConfig.bHasWater && !bBare) ? FMath::Max(High, 0.0) : High;
	return FromPlanetM(Dir * (Model->radiusM() + FloorH));
}

const UMaterialInterface* APlanetActor::VisibleSurfaceMaterial(const FVector& Eye) const
{
	const UMaterialInterface* Found=nullptr;
	FVector Point;
	int32 Level=INDEX_NONE;
	const FVector Up=UpAt(Eye);
	// Aim the diagnostic ray at the actual surface. A fixed 600 m probe
	// could never identify a high flight's terrain material. Keep a short
	// segment around the radial sample even when the observer is in orbit.
	if (!Model || ShownChunks.IsEmpty()) { return nullptr; }
	const planet::Vec3d At=ToPlanetM(Eye);
	const double Radius=planet::length(At);
	if (Radius<1.) { return nullptr; }
	const double GroundRadius=Model->radiusM()+Model->heightAt(planet::normalized(At));
	const FVector Target=Eye-Up*((Radius-GroundRadius)*100.);
	const double PadCm=100.*FMath::Clamp(.002*FMath::Abs(Radius-GroundRadius),600.,5000.);
	TraceDrawnSection(Target+Up*PadCm,Target-Up*PadCm,Point,Level,0,&Found);
	return Found;
}

bool APlanetActor::VisibleGround(const FVector& AboveCm, double& OutHeightCm, int32& OutLevel) const
{
	// Physics may still have a parent tile, or no collider for a newly
	// promoted tile. Test the mesh section referenced by the renderer.
	OutHeightCm = 0.;
	OutLevel = INDEX_NONE;
	const FVector UpAxis = UpAt(AboveCm);
	constexpr double ProbeCm = 1250.;
	FVector Contact;
	if (!TraceDrawnGround(AboveCm + ProbeCm*UpAxis, AboveCm - ProbeCm*UpAxis, Contact, OutLevel)) { return false; }
	OutHeightCm = FVector::DotProduct(Contact-AboveCm, UpAxis);
	return true;
}

bool APlanetActor::TraceDrawnGround(const FVector& FromCm, const FVector& ToCm, FVector& PointCm, int32& OutLevel) const
{
	return TraceDrawnSection(FromCm, ToCm, PointCm, OutLevel, 0);
}

bool APlanetActor::TraceDrawnWater(const FVector& FromCm, const FVector& ToCm, FVector& PointCm, int32& OutLevel) const
{
	return TraceDrawnSection(FromCm, ToCm, PointCm, OutLevel, 1);
}

bool APlanetActor::TraceDrawnSection(const FVector& FromCm, const FVector& ToCm, FVector& PointCm, int32& OutLevel,
	const int32 SectionIndex, const UMaterialInterface** HitMaterial) const
{
	OutLevel = INDEX_NONE;
	const FVector Delta = ToCm-FromCm;
	double Nearest = Delta.SizeSquared();
	if (Nearest < UE_SMALL_NUMBER || Delta.ContainsNaN()) { return false; }
	const FBox Span = FBox(FromCm.ComponentMin(ToCm), FromCm.ComponentMax(ToCm)).ExpandBy(.25);
	for (const auto& Entry : ShownChunks)
	{
		UProceduralMeshComponent* Tile = Entry.Value.Get();
		if (!Tile || !Tile->IsVisible() || !Tile->Bounds.GetBox().Intersect(Span)) { continue; }
		if (Tile->GetNumSections() <= SectionIndex) { continue; }
		const FProcMeshSection* Section = Tile->GetProcMeshSection(SectionIndex);
		if (!Section || !Section->bSectionVisible) { continue; }
		const auto& Vertices = Section->ProcVertexBuffer;
		const auto& Indices = Section->ProcIndexBuffer;
		const FTransform& ToWorld = Tile->GetComponentTransform();
		const FVector Start = ToWorld.InverseTransformPosition(FromCm);
		const FVector End = ToWorld.InverseTransformPosition(ToCm);
		if (!FMath::LineBoxIntersection(Section->SectionLocalBox.ExpandBy(.25), Start, End, End - Start)) { continue; }
		for (int32 Index = 2; Index < Indices.Num(); Index += 3)
		{
			FVector Point, Normal;
			if (FMath::SegmentTriangleIntersection(Start, End, Vertices[Indices[Index - 2]].Position,
				Vertices[Indices[Index - 1]].Position, Vertices[Indices[Index]].Position, Point, Normal))
			{
				const FVector At = ToWorld.TransformPosition(Point);
				const double Distance2 = FVector::DistSquared(At, FromCm);
				if (Distance2 <= Nearest)
				{
					PointCm = At;
					Nearest = Distance2;
					if (HitMaterial) { *HitMaterial=Tile->GetMaterial(SectionIndex); }
					OutLevel = static_cast<int32>(planet::unpackNodeId(Entry.Key).level);
				}
			}
		}
	}
	return OutLevel != INDEX_NONE;
}

void APlanetActor::ResetRuntimeState()
{
	ClearGrassSurvey();
	ResetFieldPages();
	FieldMode = 0;
	bFieldFailed = false;
	MeadowLive = nullptr;
	MeadowLiveLevel = INDEX_NONE;
	bDirtyMeadow = true;
	for (TPair<uint64, TObjectPtr<UProceduralMeshComponent>>& Pair : ShownChunks)
	{
		if (Pair.Value)
		{
			Pair.Value->DestroyComponent();
		}
	}
	ShownChunks.Reset();
	for (TPair<uint64, TObjectPtr<UProceduralMeshComponent>>& Pair : ReadyChunks)
	{
		if (Pair.Value)
		{
			Pair.Value->DestroyComponent();
		}
	}
	ReadyChunks.Reset();
	for (TObjectPtr<UProceduralMeshComponent>& Retired : PendingDestroyChunks)
	{
		if (Retired)
		{
			Retired->DestroyComponent();
		}
	}
	PendingDestroyChunks.Reset();
	PatchExchanges.clear();
	ExchangesLeft = 0;
	WantedChunks.Reset(); StepChunks.Reset();
	TakeBackLand();
	PendingChunks.Reset();
	DraftChunks.Reset();
	LandErrors.Reset();
	CoarseChunks.Reset();
	CoarseSince.Reset();
	SharpeningChunks.Reset(); RefiningChunks.Reset(); FineChunks.Reset();
	ChunkLaunchQueue.Reset();

	if (Stream && Stream->LumenGround) { Stream->LumenGround->Clear(); }
	CellRetirements.reset();
	CellLaunches.reset();
	for (FLayer& Layer : Layers)
	{
		for (TPair<uint64, TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>>>& CellPair : Layer.Cells)
		{
			for (UHierarchicalInstancedStaticMeshComponent* Comp : CellPair.Value)
			{
				if (Comp)
				{
					Comp->DestroyComponent();
				}
			}
		}
		Layer.Cells.Reset();
		Layer.CellInstances.Reset();
		Layer.Wanted.Reset();
		Layer.PreviousWanted.Reset();
		Layer.Pending.Reset();
		Layer.LaunchQueue.Reset();
	}
	Layers.Reset();

	for (UHierarchicalInstancedStaticMeshComponent* Comp : WarmUpComponents)
	{
		if (Comp)
		{
			Comp->DestroyComponent();
		}
	}
	WarmUpComponents.Reset();
	Clearings.Reset();
	ClearingById.Reset();
	ClearingGrid.Reset();
	LargeClearings.Reset();
	TreeMeshes.Reset();
	CoverMeshes.Reset();
	Understory.Reset();
	LastBreezeTime = -1.;
	SeaDynamicMaterial = nullptr;
	OrbitSeaMaterial = nullptr;
	SeaSampleTime = -1.;
	LastSeaOrbitBlend = -1.0f;
	bUseOrbitSea = false;
	RockTintMaterial = nullptr;
	CliffMaterial = nullptr;
	BiomeSurfaceTextures.Reset();
	DefaultGrain = {};
	LooseGrain = {};
	SurfaceScanMaps.Reset();
	BiomeRockMaterials.Reset();
	BiomeCliffMaterials.Reset();
	bVistaFrustumActive = false;
	bVistaFastUpload = false;
	bVistaTerrainHintDirty = false;
	bVistaLayerHintDirty = false;
	bHasCamera = false;
	bUpToDate = false;
	TreeCount = 0;
	CoverCount = 0;
	WorstMs = FVector::ZeroVector;
}

void APlanetActor::Configure(const double RadiusM, const uint32 Seed)
{
	Configure(planet::makeEarthlikeParams(RadiusM, Seed));
}

void APlanetActor::Configure(const planet::TerrainParams& Params)
{
	const EPlanetArchetype DerivedArchetype = FPlanetVisualConfig::ArchetypeFromTerrain(Params.terrainKind);
	FPlanetVisualConfig DerivedVisual = FPlanetVisualConfig::MakeVisualConfig(DerivedArchetype);
	DerivedVisual.bBare = !Params.living;
	ApplyConfiguration(Params, DerivedVisual);
}

void APlanetActor::ConfigurePlanet(const planet::TerrainParams& InTerrain, const FPlanetVisualConfig& InVisual, const FVector& InCenterCm)
{
	SetActorLocation(InCenterCm);
	ApplyConfiguration(InTerrain, InVisual);
}

bool APlanetActor::AreLidarStampsEnabled()
{
	if (FParse::Param(FCommandLine::Get(), TEXT("NoLidarStamps")))
	{
		return false;
	}
	return CVarLidarStamps.GetValueOnAnyThread() != 0 && planet::isLidarStampsEnabled();
}

void APlanetActor::SetTier2ErosionModes(const float InWeight, const float InDebugMask)
{
	Tier2ErosionWeight = FMath::Clamp(InWeight, 0.0f, 1.0f);
	Tier2DebugMask = FMath::Clamp(InDebugMask, 0.0f, 1.0f);
	auto ApplyToChunkMap = [this](TMap<uint64, TObjectPtr<UProceduralMeshComponent>>& ChunkMap)
	{
		for (auto& Pair : ChunkMap)
		{
			if (UProceduralMeshComponent* Chunk = Pair.Value.Get())
			{
				if (UMaterialInstanceDynamic* Ground = Cast<UMaterialInstanceDynamic>(Chunk->GetMaterial(0)))
				{
					Ground->SetScalarParameterValue(TEXT("Tier2ErosionWeight"), Tier2ErosionWeight);
					Ground->SetScalarParameterValue(TEXT("Tier2DebugMask"), Tier2DebugMask);
				}
			}
		}
	};
	ApplyToChunkMap(ShownChunks);
	ApplyToChunkMap(ReadyChunks);
}

planet::ResolvedBiome APlanetActor::ResolveBiomeAtWorldPos(const FVector& WorldCm) const
{
	if (!Model.IsValid() || !BiomeRegistry.IsValid())
	{
		return planet::ResolvedBiome{};
	}
	const planet::Vec3d Dir = planet::normalized(ToPlanetM(WorldCm));
	const planet::TerrainSample Sample = Model->sampleAt(Dir);
	const double SlopeDeg = Model->slopeDegAt(Dir);
	return BiomeRegistry->resolveAt(*Model, Dir, Sample, SlopeDeg);
}

planet::ResolvedBiome APlanetActor::ResolveBiomeAtLatLon(const double LatDeg, const double LonDeg) const
{
	if (!Model.IsValid() || !BiomeRegistry.IsValid())
	{
		return planet::ResolvedBiome{};
	}
	return BiomeRegistry->resolveAtLatLon(*Model, LatDeg, LonDeg);
}

planet::ERuntimeBiomeId APlanetActor::ResolveBiomeForStamp(const FString& StampId) const
{
	if (!BiomeRegistry.IsValid() || !Model.IsValid())
	{
		return planet::ERuntimeBiomeId::Unknown;
	}
	const std::string PlanetId = planet::BiomeRegistry::planetIdForTerrainKind(Model->params().terrainKind);
	const FTCHARToUTF8 StampUtf8(*StampId);
	return BiomeRegistry->resolveByLidarStampId(PlanetId, std::string(StampUtf8.Get(), StampUtf8.Length()));
}

planet::ERuntimeBiomeId APlanetActor::ResolveBiomeForSettlementTarget(const FString& BiomeTarget) const
{
	if (!BiomeRegistry.IsValid() || !Model.IsValid())
	{
		return planet::ERuntimeBiomeId::Unknown;
	}
	const std::string PlanetId = planet::BiomeRegistry::planetIdForTerrainKind(Model->params().terrainKind);
	const FTCHARToUTF8 TargetUtf8(*BiomeTarget);
	return BiomeRegistry->resolveBySettlementTarget(PlanetId, std::string(TargetUtf8.Get(), TargetUtf8.Length()));
}

FString APlanetActor::GetActiveBiomeIdAtWorldPos(const FVector& WorldCm) const
{
	const planet::ResolvedBiome Resolved = ResolveBiomeAtWorldPos(WorldCm);
	return FString(UTF8_TO_TCHAR(planet::BiomeRegistry::biomeIdToString(Resolved.primary)));
}

std::shared_ptr<const planet::StampBank> APlanetActor::GetStampBankForTerrain(const planet::EPlanetTerrainKind Kind)
{
	const TCHAR* Subpath = StampManifestSubpathForTerrain(Kind);
	if (!Subpath)
	{
		return nullptr;
	}
	const uint8 Key = static_cast<uint8>(Kind);
	{
		FScopeLock Lock(&GStampBankMutex);
		if (std::shared_ptr<const planet::StampBank>* Cached = GStampBankCache.Find(Key))
		{
			return *Cached;
		}
	}

	const FString FullPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / Subpath);
	if (!FPaths::FileExists(FullPath))
	{
		UE_LOG(LogTemp, Error, TEXT("[stamps] MISSING manifest: %s (falling back to procedural terrain)"), *FullPath);
		FScopeLock Lock(&GStampBankMutex);
		GStampBankCache.Add(Key, nullptr);
		return nullptr;
	}

	const double T0 = FPlatformTime::Seconds();
	std::shared_ptr<planet::StampBank> Loaded = std::make_shared<planet::StampBank>();
	const FTCHARToUTF8 PathUtf8(*FullPath);
	const bool bOk = Loaded->loadManifest(std::string(PathUtf8.Get(), PathUtf8.Length()));
	const double ElapsedMs = (FPlatformTime::Seconds() - T0) * 1000.0;

	std::shared_ptr<const planet::StampBank> Result = bOk ? std::shared_ptr<const planet::StampBank>(Loaded) : nullptr;
	if (Result)
	{
		UE_LOG(LogTemp, Display, TEXT("[stamps] loaded %zu Lidar stamps (%zu dramatic + %zu calm, %.1f MiB mipped) from %s in %.1f ms"),
			Result->count(), Result->dramaticCount(), Result->calmCount(),
			static_cast<double>(Result->memoryBytes()) / (1024.0 * 1024.0), *FullPath, ElapsedMs);
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("[stamps] REFUSED manifest: %s"), *FullPath);
	}

	FScopeLock Lock(&GStampBankMutex);
	if (std::shared_ptr<const planet::StampBank>* Existing = GStampBankCache.Find(Key))
	{
		return *Existing;
	}
	GStampBankCache.Add(Key, Result);
	return Result;
}

#include "CountrySeaWinds.inl"

// The waves of the open sea are loops laid on the globe by pairs of whole wave vectors, along and across the wind (country_sea.hlsl).
// When the wind turns or the eye has gone far, one pair of a size after the other is faded out, laid anew and faded in again; the
// other carries the whole sea meanwhile. ElapsedS 0: all at once.
void APlanetActor::SteerSea(const FVector& Up, const FVector& Wind, double ElapsedS)
{
	const double Speed = FVector::VectorPlaneProject(Wind, Up).Size();
	int32 Row = 0;
	while (Row < UE_ARRAY_COUNT(kSeaWinds) - 2 && Speed > kSeaWinds[Row + 1][0]) { ++Row; }
	const float Part = FMath::Clamp((static_cast<float>(Speed) - kSeaWinds[Row][0]) / (kSeaWinds[Row + 1][0] - kSeaWinds[Row][0]), 0.f, 1.f);
	const auto Mix = [&](int32 At) { return FMath::Lerp(kSeaWinds[Row][At], kSeaWinds[Row + 1][At], Part); };
	SeaDynamicMaterial->SetVectorParameterValue(TEXT("SeaTall"), FLinearColor(Mix(1), Mix(2), Mix(3), Mix(4)));

	// Cycles in 3072 m, and how far the pair is turned from the wind: unlike ones, so that no square of the loops is seen twice.
	static constexpr double Cycles[6] = {6., 7.6, 32., 41., 192., 233.}, Turned[6] = {0., .62, .12, -.5, .1, -.7};
	static const TCHAR* Names[6][2] = {{TEXT("SeaWaveA1"), TEXT("SeaWaveA2")}, {TEXT("SeaWaveA3"), TEXT("SeaWaveA4")}, {TEXT("SeaWaveB1"), TEXT("SeaWaveB2")},
		{TEXT("SeaWaveB3"), TEXT("SeaWaveB4")}, {TEXT("SeaWaveC1"), TEXT("SeaWaveC2")}, {TEXT("SeaWaveC3"), TEXT("SeaWaveC4")}};
	const FVector Down = (Speed > .4 ? FVector::VectorPlaneProject(Wind, Up) : FVector::CrossProduct(Up, FVector(.3, .2, .93))).GetSafeNormal();
	const auto Whole = [&Up](const FVector& Want)
	{
		// The part along the vertical does not matter on the water: of the whole vectors take the one that lies best without it.
		FVector Best = FVector::ZeroVector;
		double Least = 1.e30;
		for (int32 Lift = -8; Lift <= 8; ++Lift)
		{
			const FVector Raw = Want + Up * (.5 * Lift), Try(FMath::RoundToDouble(Raw.X), FMath::RoundToDouble(Raw.Y), FMath::RoundToDouble(Raw.Z));
			const double Off = FVector::DistSquared(FVector::VectorPlaneProject(Try, Up), Want);
			if (Off < Least) { Least = Off; Best = Try; }
		}
		return Best;
	};
	const auto Lay = [&](int32 Pair)
	{
		const FVector Along = Down.RotateAngleAxis(FMath::RadiansToDegrees(Turned[Pair]), Up), I = Whole(Along * Cycles[Pair]);
		const FVector Flat = FVector::VectorPlaneProject(I, Up), J = Whole(FVector::CrossProduct(Up, Flat));
		SeaPairs[Pair][0] = I;
		SeaPairs[Pair][1] = J;
		for (int32 K = 0; K < 2; ++K) { SeaDynamicMaterial->SetVectorParameterValue(Names[Pair][K], FLinearColor(FVector(SeaPairs[Pair][K]))); }
	};
	const auto Off = [&](int32 Pair)
	{
		const FVector Along = Down.RotateAngleAxis(FMath::RadiansToDegrees(Turned[Pair]), Up);
		const FVector I = FVector::VectorPlaneProject(SeaPairs[Pair][0], Up), J = FVector::VectorPlaneProject(SeaPairs[Pair][1], Up);
		// (a long pair can only be laid to some seven degrees)
		return FVector::DotProduct(I.GetSafeNormal(), Along) < .93 || FMath::Abs(FVector::DotProduct(I.GetSafeNormal(), J.GetSafeNormal())) > .22
			|| FMath::Abs(I.Size() / Cycles[Pair] - 1.) > .22;
	};
	const bool bAll = !bSeaSteered || ElapsedS <= 0.;
	if (bAll)
	{
		for (int32 Pair = 0; Pair < 6; ++Pair) { Lay(Pair); }
		SeaShare = FVector(.5);
		SeaTurning = -1;
	}
	if (SeaTurning < 0)
	{
		for (int32 Pair = 0; Pair < 6; ++Pair) { if (Off(Pair)) { SeaTurning = Pair; bSeaLaid = false; break; } }
	}
	if (SeaTurning >= 0)
	{
		// Four seconds down, laid anew, four seconds back to an even share.
		double& Share = SeaShare[SeaTurning / 2];
		const double Gone = SeaTurning % 2 == 0 ? 0. : 1., Step = ElapsedS / 8.;
		Share = FMath::FInterpConstantTo(Share, bSeaLaid ? .5 : Gone, 1., Step);
		if (!bSeaLaid && Share == Gone) { Lay(SeaTurning); bSeaLaid = true; }
		else if (bSeaLaid && Share == .5) { SeaTurning = -1; }
	}
	SeaDynamicMaterial->SetVectorParameterValue(TEXT("SeaShare"), FLinearColor(SeaShare));
	bSeaSteered = true;
}

// Again when the natural country is laid: it brings its own sea.
void APlanetActor::MakeSea(const FPlanetVisualConfig& InVisual)
{
	bSeaSteered = false;
	// The natural worlds have a sea with swell, surf and pack ice (build_country_sea.py); -PriorSea keeps the older one.
	const bool bCountrySea = Terrain().nature() && !FParse::Param(FCommandLine::Get(), TEXT("PriorSea"))
		&& FPackageName::DoesPackageExist(TEXT("/Game/Planet/M_Sea_Country")) && FPackageName::DoesPackageExist(TEXT("/Game/Planet/M_OrbitalOcean_Country"));
	SeaMaterial = LoadObject<UMaterialInterface>(nullptr, bCountrySea ? TEXT("/Game/Planet/M_Sea_Country.M_Sea_Country") : SeaMaterialPath);
	if (SeaMaterial && (InVisual.bHasWater || InVisual.bLavaOcean))
	{
		SeaDynamicMaterial = UMaterialInstanceDynamic::Create(SeaMaterial, this);
		SeaDynamicMaterial->SetVectorParameterValue(TEXT("DeepColor"), InVisual.WaterDeepColor);
		SeaDynamicMaterial->SetVectorParameterValue(TEXT("ShallowColor"), InVisual.WaterShallowColor);
		SeaDynamicMaterial->SetScalarParameterValue(TEXT("LavaOcean"), InVisual.bLavaOcean ? 1.f : 0.f);
		SeaDynamicMaterial->SetScalarParameterValue(TEXT("LavaGlow"), InVisual.LavaGlow);
		if (FParse::Param(FCommandLine::Get(), TEXT("UnfilteredSea")))
		{
			SeaDynamicMaterial->SetScalarParameterValue(TEXT("SlopeFilter"), 0.f);
		}
		// What a metre of the water swallows, and what it scatters back: a cool sea with some life in it; the clear one of the islands.
		const bool bClear = InVisual.WaterShallowColor.G > .5f;
		SeaDynamicMaterial->SetVectorParameterValue(TEXT("SeaSwallow"), bClear ? FLinearColor(.36f, .050f, .022f) : FLinearColor(.45f, .11f, .055f));
		static const float SteepDepth = FParse::Param(FCommandLine::Get(), TEXT("SteepShoreDepth")) ? 1.f : 0.f; // (the depth over steep ground from the coarse byte; off until its pair)
		SeaDynamicMaterial->SetVectorParameterValue(TEXT("SeaCloudy"), bClear ? FLinearColor(.0055f, .0080f, .0115f, SteepDepth) : FLinearColor(.008f, .0105f, .0150f, SteepDepth));
		static const float Silt = FParse::Param(FCommandLine::Get(), TEXT("TrueShores")) ? 1.f : 0.f; // (the brown water of a tidal flat)
		const float Harbour = !bClear && !FParse::Param(FCommandLine::Get(), TEXT("PriorHarbourWater")) ? 1.f : 0.f; // (the water between a city's quays: silty, see country_sea_look.hlsl; -PriorHarbourWater: as clear as the sea)
		SeaDynamicMaterial->SetVectorParameterValue(TEXT("SeaWaveSilt"), FLinearColor(Silt, Harbour, 0.f));
		LastSeaOrbitBlend = -1.0f;
		bUseOrbitSea = false;
	}
	if (SeaDynamicMaterial && InVisual.bHasWater && !InVisual.bLavaOcean)
	{
		// The far ocean drops refraction, but retains shelves, sediment and
		// the same sun response as the water during descent. Old installations
		// without the orbital material keep the ordinary water shader.
		if (FPackageName::DoesPackageExist(TEXT("/Game/Planet/M_OrbitalOcean")))
		{
			if (UMaterialInterface* FarWater = LoadObject<UMaterialInterface>(nullptr,
				bCountrySea ? TEXT("/Game/Planet/M_OrbitalOcean_Country.M_OrbitalOcean_Country") : TEXT("/Game/Planet/M_OrbitalOcean.M_OrbitalOcean")))
			{
				OrbitSeaMaterial = UMaterialInstanceDynamic::Create(FarWater, this);
			}
		}
		for (UMaterialInstanceDynamic* WaterMID : {SeaDynamicMaterial.Get(), OrbitSeaMaterial.Get()})
		{
			if (!WaterMID) { continue; }
			WaterMID->SetVectorParameterValue(TEXT("BasinColor"), InVisual.WaterDeepColor);
			WaterMID->SetVectorParameterValue(TEXT("ShelfColor"), InVisual.WaterShallowColor);
			WaterMID->SetScalarParameterValue(TEXT("SeaRadiusKm"), static_cast<float>(Terrain().radiusM() * .001));
			// The sea freezes where the yearly mean falls below some five degrees of frost: the sine of that latitude.
			const planet::TerrainParams& World = Terrain().params();
			const double Cold = (World.equatorTempC + 5.) / FMath::Max(1., World.equatorTempC - World.poleTempC);
			WaterMID->SetScalarParameterValue(TEXT("IceLine"), World.living && Cold < 1. ? static_cast<float>(FMath::Pow(Cold, 1. / 2.2)) : 2.f);
		}
	}
}

void APlanetActor::ApplyConfiguration(const planet::TerrainParams& InParams, const FPlanetVisualConfig& InVisual)
{
	ResetRuntimeState();

	planet::TerrainParams EffectiveParams = InParams;
	if (FParse::Param(FCommandLine::Get(), TEXT("ClassicRelief")))
	{
		EffectiveParams.regionalRelief = false;
	}
	const bool bCliNoStamps = FParse::Param(FCommandLine::Get(), TEXT("NoLidarStamps"));
	if (bCliNoStamps)
	{
		planet::setLidarStampsEnabled(false);
		EffectiveParams.enableLidarStamps = false;
	}
	else
	{
		planet::setLidarStampsEnabled(CVarLidarStamps.GetValueOnGameThread() != 0);
	}
	if (EffectiveParams.enableLidarStamps && !EffectiveParams.stampBank && AreLidarStampsEnabled())
	{
		EffectiveParams.stampBank = GetStampBankForTerrain(EffectiveParams.terrainKind);
	}

	// A world with a baked country of its own needs its older rivers only round the places that were there first.
	EffectiveParams.riversOnlyWhereBuilt = HasNature(EffectiveParams);
	// (-FineTile=12: finer ground at one's feet, 19 is the game's.)
	static const double FineTileM = []() { double M = 19.; FParse::Value(FCommandLine::Get(), TEXT("FineTile="), M); return FMath::Clamp(M, 9., 19.); }();
	if (EffectiveParams.riversOnlyWhereBuilt) { EffectiveParams.finestTileM = FineTileM; }
	const double RadiusM = EffectiveParams.radiusM;
	VisualConfig = InVisual;
	Tier2ErosionWeight = FParse::Param(FCommandLine::Get(), TEXT("NoLidarErosion")) ? 0.0f : 1.0f;
	Tier2DebugMask = FParse::Param(FCommandLine::Get(), TEXT("LidarErosionDebug")) ? 1.0f : 0.0f;
	bBare = InVisual.bBare || !EffectiveParams.living;
	BareTint = InVisual.BareTint;
	BareDark = InVisual.BareDark;
	bHasTrees = ArchetypeHasTrees(InVisual.Archetype);

	// A first visit samples the whole drainage basin before scenery can
	// be placed. These samples only read the immutable stamps and terrain
	// parameters. Keep the flood and flow reductions in their stable order.
	const double SurveyStart = FPlatformTime::Seconds();
	planet::TerrainModel::SurveyBatches Survey = nullptr;
	if (!FParse::Param(FCommandLine::Get(),TEXT("SerialDrainage")) && IsInGameThread())
	{
		Survey = [](int Count, const std::function<void(int)>& Sample)
		{
			ParallelFor(TEXT("SpaceSurveyDrainage"), Count, 1,
				[&Sample](int32 Batch) { Sample(Batch); }, EParallelForFlags::Unbalanced);
		};
	}
	Model = MakeShared<const planet::TerrainModel, ESPMode::ThreadSafe>(EffectiveParams, Survey);
	if (EffectiveParams.rivers)
	{
		UE_LOG(LogTemp, Display, TEXT("[drainage] %d cells, %d channels, workers=%d %.1fms"),
			Model->hydrology().cellCount(), Model->hydrology().riverSegmentCount(),
			int32(Survey!=nullptr), (FPlatformTime::Seconds()-SurveyStart)*1000.);
	}
	BiomeRegistry = FPlanetBiomeRuntime::GetBiomeRegistry();
	const TSharedPtr<const FPlanetMegascansCatalog, ESPMode::ThreadSafe> MegascansCatalog =
		FPlanetBiomeRuntime::GetMegascansCatalog();
	const planet::PlanetBiomeSet* ActivePlanetBiomes = BiomeRegistry.IsValid()
		? BiomeRegistry->findPlanet(EffectiveParams.terrainKind)
		: nullptr;
	// The finest patches are about 19 m across (0.6 m between vertices), whatever the planet's size.
	FootLevel = planet::levelForEdgeLength(RadiusM, 19.0);
	MaxLevel = FMath::Max(FootLevel, planet::levelForEdgeLength(RadiusM, EffectiveParams.finestTileM));
	if (Stream && Stream->LumenGround) { Stream->LumenGround->Clear(); }
	Stream = MakeShared<FPlanetStream, ESPMode::ThreadSafe>();
	Sight.reset(); // (a look-out still under way delivers to the old queue)
	bLookingOut = false;
	Stream->Model = Model;
	Stream->BiomeRegistry = BiomeRegistry;
	Stream->Archetype = InVisual.Archetype;
	Stream->bBuildWater = (InVisual.bHasWater || InVisual.bLavaOcean) && !bBare;
	constexpr int32 BiomeEnumCount = static_cast<int32>(planet::ERuntimeBiomeId::Count);
	Stream->BiomeTreeMeshes.SetNum(BiomeEnumCount);
	Stream->BiomeTreeWeights.SetNum(BiomeEnumCount);
	Stream->BiomeKindMeshes.SetNum(BiomeEnumCount);
	Stream->BiomeKindWeights.SetNum(BiomeEnumCount);

	// Only the living, mode-zero graph has the same static inputs as
	// this material. All patch-specific layers still bind below.
	const bool bArdenGround = !bBare && InVisual.Archetype == EPlanetArchetype::Earthlike
		&& InVisual.BiomeMode == 0.f && FParse::Param(FCommandLine::Get(), TEXT("ArdenGround"));
	TerrainMaterial = nullptr;
	KarrisYardGround = nullptr;
	if (bArdenGround)
	{
		// Select the live material first. Loading the old flight derivatives
		// on an older installation would reintroduce the plain middle band.
		int32 Mode = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("ArdenGrassLOD="), Mode)
			&& Mode >= 1 && Mode <= 4 && !FullFrameGrass() && FieldCover() == EFieldCover::Continuous
			&& EffectiveParams.living && EffectiveParams.terrainKind == planet::EPlanetTerrainKind::Earthlike && !planet::grass::pagesFit(MaxLevel))
		{
			UE_LOG(LogTemp, Error, TEXT("[field-pages] REFUSED: the land's finest tile has level %d, the pages %d, returning to native scatter"), MaxLevel, planet::grass::pageLevel); // (these last words are what the test runner looks for)
			Mode = 0;
		}
		if (Mode >= 1 && Mode <= 4 && !FullFrameGrass() && FieldCover() == EFieldCover::Continuous
			&& EffectiveParams.living && EffectiveParams.terrainKind == planet::EPlanetTerrainKind::Earthlike)
		{
			const FString Package = TEXT("/Game/Planet/M_PlanetGround_Arden_Sward41");
			UMaterialInterface* FieldBase = FPackageName::DoesPackageExist(Package)
				? LoadObject<UMaterialInterface>(nullptr, *(Package + TEXT(".M_PlanetGround_Arden_Sward41"))) : nullptr;
			UTexture* Detail = nullptr;
			if (FieldBase && FieldBase->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Detail")), Detail) && Detail)
			{
				TerrainMaterial = FieldBase;
				FieldMode = Mode;
				Stream->bFieldSurface = true; // projected density and aspect are vertex channels in every mode
				UE_LOG(LogTemp, Display, TEXT("[field-pages] enabled mode=%d"), Mode);
			}
			else
			{
				UE_LOG(LogTemp, Error, TEXT("[field-pages] Sward41 MISSING, returning to native scatter"));
			}
		}
	}
	if (bArdenGround && !TerrainMaterial && FPackageName::DoesPackageExist(TEXT("/Game/Planet/M_PlanetGround_Arden")))
	{
		TerrainMaterial = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Planet/M_PlanetGround_Arden.M_PlanetGround_Arden"));
	}
	if (!TerrainMaterial)
	{
		TerrainMaterial = LoadObject<UMaterialInterface>(nullptr, TerrainMaterialPath);
	}
	// The derivative is optional and retains the universal Ocean ground and
	// shore. Its calibration is specific to the 510 km island tree grid.
	if (!bBare && InVisual.Archetype == EPlanetArchetype::Ocean && InVisual.BiomeMode == 3.f
		&& EffectiveParams.terrainKind == planet::EPlanetTerrainKind::Ocean && EffectiveParams.living
		&& FMath::Abs(RadiusM - planet::kPelagosRadiusM) < .01 && OpenFieldDraw()
		&& !FParse::Param(FCommandLine::Get(),TEXT("PriorTreeReach"))
		&& FParse::Param(FCommandLine::Get(),TEXT("PelagosCanopy")))
	{
		const FString Package = TEXT("/Game/Planet/M_PlanetGround_PelagosCanopy30");
		FLinearColor Marker;
		UTexture* Map = nullptr;
		UMaterialInterface* Tropical = FPackageName::DoesPackageExist(Package)
			? LoadObject<UMaterialInterface>(nullptr, *(Package + TEXT(".M_PlanetGround_PelagosCanopy30"))) : nullptr;
		if (Tropical && Tropical->GetVectorParameterValue(FMaterialParameterInfo(TEXT("PelagosCut30")), Marker)
			&& Marker.R == -30.f && Tropical->GetTextureParameterValue(FMaterialParameterInfo(TEXT("MeadowLive")), Map)
			&& Map && Tropical->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Detail")), Map) && Map)
		{
			TerrainMaterial = Tropical;
			Stream->bIslandCanopy = true;
			UE_LOG(LogTemp, Display, TEXT("[island-stand] enabled range=%.1f m"), TreeRangeM(0.));
		}
		else { UE_LOG(LogTemp, Warning, TEXT("[island-stand] Missing compatible material, preserving Ocean ground")); }
	}
	// Compile-time climate values come from the same full UE graph. No
	// per-patch weights, textures, erosion or distance thresholds change.
	// A different wet-shore calibration keeps the original program.
	const bool bAllClimates = FParse::Param(FCommandLine::Get(), TEXT("BiomeShaders"));
	const bool bDesertOnly = InVisual.Archetype == EPlanetArchetype::Desert
		&& FParse::Param(FCommandLine::Get(), TEXT("KharisGround"));
	if (TerrainMaterial && !bArdenGround && (bAllClimates || bDesertOnly))
	{
		struct FClimate
		{
			EPlanetArchetype Kind;
			float Mode;
			bool bBareGround;
			bool bDry;
			const TCHAR* Variant;
		};
		static constexpr FClimate Profiles[] = {
			{EPlanetArchetype::Desert,   1.f, false, true,  TEXT("Desert")},
			{EPlanetArchetype::Alpine,   2.f, false, false, TEXT("Alpine")},
			{EPlanetArchetype::Moon,     0.f, true,  true,  TEXT("Moon")},
			{EPlanetArchetype::IceMoon,  5.f, true,  true,  TEXT("IceMoon")},
			{EPlanetArchetype::Volcanic, 4.f, true,  true,  TEXT("Volcanic")},
			{EPlanetArchetype::Toxic,    5.f, false, false, TEXT("Toxic")},
			{EPlanetArchetype::Ocean,    3.f, false, false, TEXT("Ocean")},
		};
		for (const FClimate& Profile : Profiles)
		{
			if (Profile.Kind != InVisual.Archetype || Profile.Mode != InVisual.BiomeMode
				|| Profile.bBareGround != bBare || (Profile.bDry && InVisual.WetShoreStrength != 0.f)) { continue; }
			const TCHAR* Variant = Stream->bIslandCanopy ? TEXT("Islands") : Profile.Variant;
			const FString MaterialName = FString::Printf(TEXT("M_PlanetGround_%s34"), Variant);
			const FString Package = TEXT("/Game/Planet/") + MaterialName;
			UMaterialInterface* Specialized = FPackageName::DoesPackageExist(Package)
				? LoadObject<UMaterialInterface>(nullptr, *(Package + TEXT(".") + MaterialName)) : nullptr;
			UTexture* Map = nullptr;
			FLinearColor Marker;
			const bool bReady = Specialized && Specialized->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Detail")), Map)
				&& Map && (!Stream->bIslandCanopy ||
					(Specialized->GetVectorParameterValue(FMaterialParameterInfo(TEXT("PelagosCut30")), Marker)
						&& Marker.R == -30.f && Specialized->GetTextureParameterValue(FMaterialParameterInfo(TEXT("MeadowLive")), Map) && Map));
			if (bReady) { TerrainMaterial = Specialized; }
			UE_LOG(LogTemp, Display, TEXT("[biome-shaders] %s active=%d source=%s"), Variant, int32(bReady),
				*GetNameSafe(TerrainMaterial.Get()));
			break;
		}
	}
	if (bArdenGround)
	{
		UE_LOG(LogTemp, Display, TEXT("[ArdenGround] material=%s"), *GetPathNameSafe(TerrainMaterial.Get()));
	}
	MeadowMask = PastureMask = nullptr;
	if ((FieldMode || FieldCover() == EFieldCover::Meadow) && InVisual.Archetype == EPlanetArchetype::Earthlike)
	{
		auto ReadMask = [](const TCHAR* Name) -> UTexture2D*
		{
			const FString Package = FString(TEXT("/Game/Planet/Ground/")) + Name;
			if (!FPackageName::DoesPackageExist(Package)) { return nullptr; }
			return LoadObject<UTexture2D>(nullptr, *(Package + TEXT(".") + Name));
		};
		MeadowMask = ReadMask(TEXT("T_ArdenField_Meadow"));
		PastureMask = ReadMask(TEXT("T_ArdenField_Pasture"));
		UE_LOG(LogTemp, Display, TEXT("[Meadow] %s + %s radius=%.1fm ready=%d"),
			*GetNameSafe(MeadowMask.Get()), *GetNameSafe(PastureMask.Get()), MeadowRangeM(), int32(MeadowMask && PastureMask));
	}
	MakeSea(InVisual);
	TreeMaterial = LoadObject<UMaterialInterface>(nullptr, TreeMaterialPath);
	if (!TerrainMaterial || !SeaMaterial || !TreeMaterial)
	{
		UE_LOG(LogTemp, Error, TEXT("Planet materials are missing. Run python3 Tools/ue.py content."));
	}

	if (InVisual.bTintRocks)
	{
		if (UMaterialInterface* BaseRockMat = LoadObject<UMaterialInterface>(nullptr, RockMaterialPath))
		{
			RockTintMaterial = UMaterialInstanceDynamic::Create(BaseRockMat, this);
			RockTintMaterial->SetVectorParameterValue(TEXT("Tint"), InVisual.RockTint);
			RockTintMaterial->SetScalarParameterValue(TEXT("Desaturate"), InVisual.RockDesaturate);
			RockTintMaterial->SetScalarParameterValue(TEXT("Roughness"), InVisual.RockRoughness);
		}
	}

	// Resolve once for the world and all its biome instances. The trial
	// never supplies a different instance layout to the original master.
	UMaterialInterface* CliffParent = nullptr;
	if (FParse::Param(FCommandLine::Get(),TEXT("StrataCliffs")) &&
		(InVisual.Archetype==EPlanetArchetype::Earthlike || InVisual.Archetype==EPlanetArchetype::Desert))
	{
		CliffParent = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Planet/Cliffs/M_CliffStrata.M_CliffStrata"));
		Stream->bStrataCliffs = CliffParent!=nullptr;
		UE_LOG(LogTemp,Display,TEXT("[cliff-strata] %s active=%d"),*GetName(),int32(Stream->bStrataCliffs));
	}
	if (!CliffParent) { CliffParent=LoadObject<UMaterialInterface>(nullptr,CliffMaterialPath); }
	if (UMaterialInterface* BaseCliffMat = CliffParent)
	{
		CliffMaterial = UMaterialInstanceDynamic::Create(BaseCliffMat, this);
		FLinearColor CliffRockTint(1.0f, 0.98f, 0.94f, 1.f);
		FLinearColor CliffMossTint(0.065f, 0.105f, 0.030f, 1.f);
		float CliffMossAmount = 0.0f;
		float CliffSnowAmount = 0.0f;
		float CliffDesaturate = 0.0f;
		float CliffRoughnessScale = 1.0f;
		switch (InVisual.Archetype)
		{
		case EPlanetArchetype::Earthlike:
			CliffRockTint = FLinearColor(1.0f, 0.98f, 0.94f, 1.f);
			CliffMossAmount = 0.85f;
			CliffMossTint = FLinearColor(0.065f, 0.105f, 0.030f, 1.f);
			CliffSnowAmount = 0.0f;
			break;
		case EPlanetArchetype::Alpine:
			CliffRockTint = FLinearColor(0.88f, 0.92f, 0.98f, 1.f);
			CliffMossAmount = 0.35f;
			CliffMossTint = FLinearColor(0.055f, 0.095f, 0.035f, 1.f);
			CliffSnowAmount = 0.85f;
			break;
		case EPlanetArchetype::Ocean:
			CliffRockTint = FLinearColor(0.76f, 0.78f, 0.82f, 1.f);
			CliffMossAmount = 0.90f;
			CliffMossTint = FLinearColor(0.045f, 0.110f, 0.032f, 1.f);
			break;
		case EPlanetArchetype::Desert:
			CliffRockTint = FLinearColor(1.48f, 0.42f, 0.20f, 1.f);
			CliffDesaturate = 0.04f;
			break;
		case EPlanetArchetype::Volcanic:
			CliffRockTint = FLinearColor(0.24f, 0.22f, 0.24f, 1.f);
			CliffDesaturate = 0.82f;
			CliffRoughnessScale = 0.78f;
			break;
		case EPlanetArchetype::IceMoon:
			CliffRockTint = FLinearColor(1.25f, 1.42f, 1.65f, 1.f);
			CliffDesaturate = 0.85f;
			CliffRoughnessScale = 0.45f;
			break;
		case EPlanetArchetype::Moon:
			CliffRockTint = FLinearColor(0.72f, 0.72f, 0.75f, 1.f);
			CliffDesaturate = 0.96f;
			break;
		case EPlanetArchetype::Toxic:
			CliffRockTint = FLinearColor(1.12f, 1.05f, 0.62f, 1.f);
			break;
		}
		CliffMaterial->SetVectorParameterValue(TEXT("RockTint"), CliffRockTint);
		CliffMaterial->SetScalarParameterValue(TEXT("MossAmount"), CliffMossAmount);
		CliffMaterial->SetVectorParameterValue(TEXT("MossTint"), CliffMossTint);
		CliffMaterial->SetScalarParameterValue(TEXT("SnowAmount"), CliffSnowAmount);
		CliffMaterial->SetScalarParameterValue(TEXT("Desaturate"), CliffDesaturate);
		CliffMaterial->SetScalarParameterValue(TEXT("RoughnessScale"), CliffRoughnessScale);
		CliffMaterial->SetVectorParameterValue(TEXT("PlanetCenter"), FLinearColor(GetActorLocation()));
	}

	// Keep the scan textures for each biome and fallback rock/cliff materials.
	if (ActivePlanetBiomes)
	{
		UMaterialInterface* BaseRockMat = LoadObject<UMaterialInterface>(nullptr, RockMaterialPath);
		UMaterialInterface* BaseCliffMat = CliffParent;
		for (const planet::BiomeDefinition& BiomeDef : ActivePlanetBiomes->biomes)
		{
			const uint8 BKey = static_cast<uint8>(BiomeDef.runtimeId);
			if (MegascansCatalog.IsValid())
			{
				if (UMaterialInterface* SurfaceOverride =
					FPlanetBiomeRuntime::LoadBiomeSurfaceMaterialOverride(*MegascansCatalog, BiomeDef.runtimeId))
				{
					FBiomeMegascansSurfaceTextures SurfTex;
					UTexture* BcTex = nullptr;
					UTexture* NorTex = nullptr;
					UTexture* OrmTex = nullptr;
					SurfaceOverride->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseColorMap")), BcTex);
					SurfaceOverride->GetTextureParameterValue(FMaterialParameterInfo(TEXT("NormalMap")), NorTex);
					SurfaceOverride->GetTextureParameterValue(FMaterialParameterInfo(TEXT("ORMMap")), OrmTex);
					if (BcTex)
					{
						SurfTex.BaseColor = BcTex;
						SurfTex.Normal = NorTex;
						SurfTex.ORM = OrmTex;
						if (NorTex && OrmTex)
						{
							if (const auto* Scan=PlanetSurfaceScans::Scales().Find(BcTex->GetFName()))
							{
								SurfTex.Relief=Scan->Profile;
							}
						}
						for (UTexture* T : {BcTex, NorTex, OrmTex})
						{
							if (T) { SurfaceScanMaps.AddUnique(T); }
							if (UTexture2D* T2D = Cast<UTexture2D>(T))
							{
								T2D->NeverStream = true;
							}
						}
						BiomeSurfaceTextures.Add(BKey, SurfTex);
					}
				}
			}
			if (BaseRockMat && InVisual.bTintRocks)
			{
				UMaterialInstanceDynamic* BiomeRockMid = UMaterialInstanceDynamic::Create(BaseRockMat, this);
				const FLinearColor BRockTint(
					static_cast<float>(BiomeDef.visual.rockTint.x),
					static_cast<float>(BiomeDef.visual.rockTint.y),
					static_cast<float>(BiomeDef.visual.rockTint.z), 1.0f);
				BiomeRockMid->SetVectorParameterValue(TEXT("Tint"), BRockTint);
				BiomeRockMid->SetScalarParameterValue(TEXT("Desaturate"), BiomeDef.visual.rockDesaturate);
				BiomeRockMid->SetScalarParameterValue(TEXT("Roughness"), BiomeDef.visual.rockRoughness);
				BiomeRockMaterials.Add(BKey, BiomeRockMid);
			}
			if (BaseCliffMat)
			{
				UMaterialInstanceDynamic* BiomeCliffMid = UMaterialInstanceDynamic::Create(BaseCliffMat, this);
				FLinearColor BCliffTint(
					static_cast<float>(BiomeDef.visual.cliffTint.x),
					static_cast<float>(BiomeDef.visual.cliffTint.y),
					static_cast<float>(BiomeDef.visual.cliffTint.z), 1.0f);
				float BCliffDesat = BiomeDef.visual.rockDesaturate;
				if (InVisual.Archetype == EPlanetArchetype::Desert)
				{
					BCliffTint = FLinearColor(1.48f, 0.42f, 0.20f, 1.0f);
					BCliffDesat = 0.04f;
				}
				BiomeCliffMid->SetVectorParameterValue(TEXT("RockTint"), BCliffTint);
				BiomeCliffMid->SetScalarParameterValue(TEXT("MossAmount"), BiomeDef.visual.cliffMossAmount);
				BiomeCliffMid->SetVectorParameterValue(TEXT("MossTint"), FLinearColor(0.060f, 0.102f, 0.030f, 1.f));
				BiomeCliffMid->SetScalarParameterValue(TEXT("SnowAmount"), BiomeDef.visual.cliffSnowAmount);
				BiomeCliffMid->SetScalarParameterValue(TEXT("Desaturate"), BCliffDesat);
				BiomeCliffMid->SetScalarParameterValue(TEXT("RoughnessScale"), BiomeDef.visual.roughnessMult);
				BiomeCliffMid->SetVectorParameterValue(TEXT("PlanetCenter"), FLinearColor(GetActorLocation()));
				BiomeCliffMaterials.Add(BKey, BiomeCliffMid);
			}
		}
		UE_LOG(LogTemp, Display, TEXT("[biomes] wired %d/%zu Megascans triplanar surface sets (planet=%s)"),
			BiomeSurfaceTextures.Num(), ActivePlanetBiomes->biomes.size(),
			UTF8_TO_TCHAR(ActivePlanetBiomes->displayName.c_str()));
	}

	// Sediment is deposited independently of the terrain patch's dominant
	// biome. On worlds without an authored scan table we still use the full
	// measured response, keeping the world's own palette and erosion masks.
	auto LoadGrain=[this](const TCHAR* Name, FBiomeMegascansSurfaceTextures& Set)
	{
		const auto* Source=PlanetSurfaceScans::Scales().Find(FName(Name));
		if (!Source || !FPackageName::DoesPackageExist(Source->Prefix+TEXT("_ORM"))) { return; }
		auto Map=[&](const TCHAR* Tag)
		{
			const FString Path=Source->Prefix+Tag;
			UTexture2D* Tex=LoadObject<UTexture2D>(nullptr,*(Path+TEXT(".")+FPaths::GetCleanFilename(Path)));
			if (Tex)
			{
				Tex->NeverStream=true;
				SurfaceScanMaps.AddUnique(Tex);
			}
			return Tex;
		};
		Set.BaseColor=Map(TEXT("_BC"));
		Set.Normal=Map(TEXT("_N"));
		Set.ORM=Map(TEXT("_ORM"));
		if (Set.BaseColor && Set.Normal && Set.ORM)
		{
			Set.Relief=Source->Profile;
		}
		else { Set={}; }
	};
	const TCHAR* Base = TEXT("T_GravelGroundVixscfddw_BC");
	const TCHAR* Loose = TEXT("T_IcelandicFineLavaSandSmtrcjdp_BC");
	switch (InVisual.Archetype)
	{
	case EPlanetArchetype::Earthlike:
		Base=TEXT("T_SoilMudSgekddoa_BC");
		Loose=TEXT("T_WildGrassPjwgw0_BC");
		break;
	case EPlanetArchetype::Desert:
		Base=TEXT("T_BrightDesertSandSjzkfega_BC");
		Loose=TEXT("T_DryRippledSandVl3jdcpg_BC");
		break;
	case EPlanetArchetype::Alpine: case EPlanetArchetype::IceMoon:
		Base=TEXT("T_TundraLichenedRockVjbode1mw_BC");
		Loose=TEXT("T_FreshWindsweptSnowUehnaazn_BC");
		break;
	case EPlanetArchetype::Volcanic:
		Base=TEXT("T_IcelandicBlackGravelTcflbekn_BC");
		break;
	case EPlanetArchetype::Ocean:
		Base=TEXT("T_ForestFloorVmcjadofw_BC");
		Loose=TEXT("T_BrightDesertSandSjzkfega_BC");
		break;
	case EPlanetArchetype::Toxic:
		Base=TEXT("T_DryCrackedMudWdrecez_BC");
		break;
	default: break;
	}
	LoadGrain(Base,DefaultGrain);
	LoadGrain(Loose,LooseGrain);
	if (InVisual.Archetype==EPlanetArchetype::Desert)
	{
		FBiomeMegascansSurfaceTextures Crust;
		LoadGrain(TEXT("T_DryCrackedMudWdrecez_BC"),Crust);
		if (Crust.BaseColor)
		{
			BiomeSurfaceTextures.Add(static_cast<uint8>(planet::ERuntimeBiomeId::Kharis_GravelSaltFlats),Crust);
		}
	}

	// Optional dielectric and transmission maps stay paired with their
	// actual scan source. Most dry rock and sand sets have no such map.
	auto AddOptics = [this](FBiomeMegascansSurfaceTextures& Set)
	{
		if (!Set.BaseColor || Set.Relief.R <= .01f) { return; }
		const auto* Data = PlanetSurfaceScans::Scales().Find(Set.BaseColor->GetFName());
		if (!Data) { return; }
		const FString Package = Data->Prefix + TEXT("_Optics");
		if (FPackageName::DoesPackageExist(Package))
		{
			const FString Path = Package + TEXT(".") + FPaths::GetCleanFilename(Package);
			if (auto* Texture = LoadObject<UTexture2D>(nullptr,*Path))
			{
				Set.Optics = Texture;
				SurfaceScanMaps.AddUnique(Texture);
			}
		}
	};
	AddOptics(DefaultGrain);
	AddOptics(LooseGrain);
	for (auto& Entry : BiomeSurfaceTextures) { AddOptics(Entry.Value); }

	// Trees (cataloged & scanned Megascans first, strictly biome-isolated, then Poly Haven fallback).
	if (bHasTrees)
	{
		// Track which biomes received native Megascans trees so they switch automatically to photogrammetry.
		TSet<uint8> BiomesWithMegascansTrees;
		auto AddTreeToBiomePool = [this](const planet::ERuntimeBiomeId BiomeId, UStaticMesh* Mesh, const int32 KindVal, const float Weight)
		{
			if (!Mesh)
			{
				return;
			}
			int32 TreeIdx = TreeMeshes.IndexOfByKey(Mesh);
			if (TreeIdx == INDEX_NONE)
			{
				TreeIdx = TreeMeshes.Add(Mesh);
				Stream->TreeKind.Add(KindVal);
				Stream->TreeWeight.Add(Weight);
			}
			const int32 BIdx = static_cast<int32>(BiomeId);
			if (Stream->BiomeTreeMeshes.IsValidIndex(BIdx) && !Stream->BiomeTreeMeshes[BIdx].Contains(TreeIdx))
			{
				Stream->BiomeTreeMeshes[BIdx].Add(TreeIdx);
				Stream->BiomeTreeWeights[BIdx].Add(Weight);
			}
		};

		// 1. Load per-biome Megascans trees from megascans_catalog.json (zero-rename auto-catalog).
		if (ActivePlanetBiomes && MegascansCatalog.IsValid())
		{
			for (const planet::BiomeDefinition& BiomeDef : ActivePlanetBiomes->biomes)
			{
				if (!BiomeDef.slot(planet::EBiomeScatterSlot::Trees).enabled)
				{
					continue;
				}
				TArray<UStaticMesh*> CatalogTrees;
				FPlanetBiomeRuntime::LoadBiomeSlotMegascansMeshes(
					*MegascansCatalog, BiomeDef.runtimeId, planet::EBiomeScatterSlot::Trees, CatalogTrees);
				const int32 DefaultKind = (BiomeDef.runtimeId == planet::ERuntimeBiomeId::Arden_ConiferHighlands
					|| BiomeDef.runtimeId == planet::ERuntimeBiomeId::Vesper_FrozenTundra) ? 1 : 0;
				for (UStaticMesh* Mesh : CatalogTrees)
				{
					AddTreeToBiomePool(BiomeDef.runtimeId, Mesh, DefaultKind, 2.0f);
					BiomesWithMegascansTrees.Add(static_cast<uint8>(BiomeDef.runtimeId));
				}
			}
		}

		// 2. Scan /Game/Megascans/{Trees,Foliage} directly for drop-in trees even before cataloging.
		TArray<FAssetData> MegascansTrees;
		LoadMeshes(MegascansTreeFolder, MegascansTrees, true, false);
		LoadMeshes(MegascansFoliageFolder, MegascansTrees, true, false);
		for (const FAssetData& Asset : MegascansTrees)
		{
			planet::ERuntimeBiomeId TargetBiome = planet::ERuntimeBiomeId::Unknown;
			planet::EBiomeScatterSlot TargetSlot = planet::EBiomeScatterSlot::Count;
			if (!FPlanetBiomeRuntime::ClassifyMegascansMeshForPlanet(
				Asset.PackagePath.ToString(), Asset.AssetName.ToString(),
				EffectiveParams.terrainKind, TargetBiome, TargetSlot)
				|| TargetSlot != planet::EBiomeScatterSlot::Trees)
			{
				continue;
			}
			if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset.GetAsset()))
			{
				const FString Lower = Asset.AssetName.ToString().ToLower();
				const int32 KindVal = (Lower.Contains(TEXT("fir")) || Lower.Contains(TEXT("pine")) || Lower.Contains(TEXT("spruce"))) ? 1 : 0;
				AddTreeToBiomePool(TargetBiome, Mesh, KindVal, 2.0f);
				BiomesWithMegascansTrees.Add(static_cast<uint8>(TargetBiome));
			}
		}

		// 3. The highland catalog contains only two mature alders. Mix in the real
		// fir scans, pines and younger cohorts even when those alders are installed.
		TArray<FAssetData> PolyTrees;
		LoadMeshes(TreeFolder, PolyTrees, false, true);
		for (const FAssetData& Asset : PolyTrees)
		{
			const FString Name = Asset.AssetName.ToString();
			const FString Lower = Name.ToLower();
			UStaticMesh* Mesh = Cast<UStaticMesh>(Asset.GetAsset());
			if (!Mesh)
			{
				continue;
			}
			int32 KindVal = 0; // Temperate Broadleaf (oak, birch, aspen, poplar, willow, maple)
			if (Lower.Contains(TEXT("island_tree")) || Lower.Contains(TEXT("jacaranda")) || Lower.Contains(TEXT("tree_small_02")))
			{
				KindVal = 3; // Tropical / Island
			}
			else if (Lower.Contains(TEXT("fir")) || Lower.Contains(TEXT("pine")) || Lower.Contains(TEXT("spruce")))
			{
				KindVal = 1; // Conifer
			}
			else if (Lower.Contains(TEXT("searsia")) || Lower.Contains(TEXT("acacia")))
			{
				KindVal = 2; // Dry
			}
			float BaseWeight = 1.0f;
			if (KindVal == 3)
			{
				BaseWeight = Lower.Contains(TEXT("island_tree")) ? 1.25f
					: Lower.Contains(TEXT("jacaranda")) ? 0.75f : 0.65f;
			}
			else if (Lower.Contains(TEXT("maple")))
			{
				BaseWeight = 0.15f;
			}
			else if (Lower.Contains(TEXT("fir_tree_01")) || Lower.Contains(TEXT("willow")) || Lower.Contains(TEXT("poplar")))
			{
				BaseWeight = 0.35f;
			}
			else if (Lower.Contains(TEXT("fir_sapling")))
			{
				BaseWeight = 0.75f;
			}
			const int32 TreeIdx = TreeMeshes.Add(Mesh);
			Stream->TreeKind.Add(KindVal);
			Stream->TreeWeight.Add(BaseWeight);

			if (ActivePlanetBiomes)
			{
				for (const planet::BiomeDefinition& BiomeDef : ActivePlanetBiomes->biomes)
				{
					const uint8 BKey = static_cast<uint8>(BiomeDef.runtimeId);
					const bool bHighlandFir = BiomeDef.runtimeId == planet::ERuntimeBiomeId::Arden_ConiferHighlands
						&& KindVal == 1;
					if ((BiomesWithMegascansTrees.Contains(BKey) && !bHighlandFir)
						|| !BiomeDef.slot(planet::EBiomeScatterSlot::Trees).enabled
						|| !FPlanetBiomeRuntime::IsFallbackTreeKindCompatibleWithBiome(KindVal, BiomeDef.runtimeId))
					{
						continue;
					}
					Stream->BiomeTreeMeshes[BKey].Add(TreeIdx);
					const float HighlandWeight = Lower.Contains(TEXT("fir_tree_01")) ? 2.2f :
						(Lower.Contains(TEXT("sapling")) ? 0.90f : Lower.Contains(TEXT("pine")) ? 0.65f : 0.36f);
					Stream->BiomeTreeWeights[BKey].Add(bHighlandFir ? HighlandWeight : BaseWeight);
				}
			}
		}

		if (TreeMeshes.IsEmpty())
		{
			UE_LOG(LogTemp, Warning, TEXT("No tree meshes found; drawing cones."));
			Stream->bCones = true;
			TreeMeshes.Add(LoadObject<UStaticMesh>(nullptr, ConeMeshPath));
			Stream->TreeKind.Add(1);
			Stream->TreeWeight.Add(1.f);
		}
		// The open country's own trees. No older place picks them: their kind is one that nobody asks for.
		if (!Stream->bCones && !FParse::Param(FCommandLine::Get(), TEXT("PriorStands")))
		{
			TArray<FAssetData> Wild;
			LoadMeshes(WildFolder, Wild, false, true);
			uint32 Woods = 0;
			for (const FAssetData& Asset : Wild)
			{
				const FString Name = Asset.AssetName.ToString().ToLower();
				const planet::Wood Wood = Name.StartsWith(TEXT("sm_tree_")) ? planet::woodForMesh(TCHAR_TO_UTF8(*Name)) : planet::Wood::Count;
				// (The beech's leaves are painted on cards, three quarters of them cut away: from some fifty metres on one looks through its crown. The hornbeam stands in for it.)
				static const bool bBeeches = FParse::Param(FCommandLine::Get(), TEXT("TrueBeeches"));
				if (Wood == planet::Wood::Beech && !bBeeches) { continue; }
				UStaticMesh* Mesh = Wood == planet::Wood::Count ? nullptr : Cast<UStaticMesh>(Asset.GetAsset());
				if (!Mesh || !Mesh->HasValidNaniteData()) { continue; }
				TreeMeshes.Add(Mesh);
				Stream->TreeKind.Add(99);
				Stream->TreeWeight.Add(0.f);
				if (!Name.Contains(TEXT("dead"))) { Woods |= 1u << static_cast<uint32>(Wood); }
			}
			constexpr uint32 Asked = (1u << static_cast<uint32>(planet::Wood::Beech)) - 1u; // (the beech has a stand-in)
			Stream->bStands = (Woods & Asked) == Asked;
			UE_LOG(LogTemp, Display, TEXT("[stands] %d meshes found, kinds %x: %s"), Wild.Num(), Woods, Stream->bStands ? TEXT("in use") : TEXT("not all there, the older trees stay"));
			if (!Stream->bStands) { UE_LOG(LogTemp, Error, TEXT("[nature] woods MISSING: not every kind of tree is there, the older trees stay")); }
		}
		for (const UStaticMesh* Mesh : TreeMeshes)
		{
			const FString Name = Mesh ? Mesh->GetName().ToLower() : FString();
			const double HeightM = Mesh && !Stream->bCones ? FMath::Max(0.15, Mesh->GetBounds().BoxExtent.Z * 0.02) : 11.;
			const bool bWild = Mesh && Mesh->GetPathName().StartsWith(WildFolder);
			Stream->TreeAssets.Add(FPlanetStream::FTreeAsset{planet::timberForMesh(TCHAR_TO_UTF8(*Name)), HeightM,
				bWild ? planet::woodForMesh(TCHAR_TO_UTF8(*Name)) : planet::Wood::Count, bWild && Name.Contains(TEXT("dead")),
				Mesh ? FMath::Max(.1, (Mesh->GetBounds().BoxExtent.X + Mesh->GetBounds().BoxExtent.Y) * .005) : 2.});
		}
		// The age of the wood goes to the ground with every tile, for the crowns painted there (-ClosedWoods). (It was set below, where the open country's own woods never come: all
		// of them were painted as saplings, pale dots on a dark floor, whatever stood there.)
		const_cast<planet::TerrainModel&>(*Model).paintedAges = PlanetUnreal::Bundled(TEXT("ClosedWoods")) && !FParse::Param(FCommandLine::Get(), TEXT("PriorPaintedAges")) && PlanetUnreal::NewWoodMaterials();
		UE_LOG(LogTemp, Display, TEXT("[woods] painted woods %s"), Model->paintedAges ? TEXT("have the age of their trees") : TEXT("are all of one age"));
		// (-WholeView) The ground paints the wood where no tree is drawn: as dense as these very trees make it, stand by stand (TreeMeshAt).
		if (CountryGround::WholeView() && InVisual.Archetype == EPlanetArchetype::Earthlike && !Stream->bCones && !Stream->bStands)
		{
			TArray<double> Hides;
			for (int32 Index = 0; Index < TreeMeshes.Num(); ++Index)
			{
				const FVector Half = TreeMeshes[Index] ? TreeMeshes[Index]->GetBounds().BoxExtent * .01 : FVector::ZeroVector;
				double Wide = 0.;
				for (int32 Try = 0; Try < 8; ++Try)
				{
					const planet::TreeShape Shape = planet::shapeTree(Stream->TreeAssets[Index].Kind, Stream->TreeAssets[Index].HeightM, .72 + .07 * Try, .5);
					Wide += Shape.radial * Shape.radial / 8.;
				}
				// Four fifths of the round are leaves, half as much again lies in shadow beside it; a full-grown tree hides 86 square metres (woodRoof).
				Hides.Add(PI * Half.X * Half.Y * Wide * .8 * 1.5 / 86.);
			}
			const auto Cover = std::make_shared<planet::StandCover>();
			static constexpr double Warm[] = {30., 0., 30.}, Damp[] = {1., 1., 0.}, Needles[] = {0., 1., 0.};
			constexpr int32 Tries = 32;
			for (int32 Kind = 0; Kind < planet::StandCover::kKinds; ++Kind)
			{
				double Weight = 0.;
				for (int32 Band = 0; Band < planet::StandCover::kBands; ++Band)
				{
					const double Stand = (Band + .5) / planet::StandCover::kBands;
					double Sum = 0.;
					for (int32 Try = 0; Try < Tries; ++Try)
					{
						const double Sample = (Try + .5) / Tries;
						Sum += .24 * Hides[PickTree(*Stream, Warm[Kind], Damp[Kind], .5, Sample, Needles[Kind])]
							+ .76 * Hides[PickTree(*Stream, Warm[Kind], Damp[Kind], .5, FMath::Frac(Stand * 2.3 + Sample * .50), Needles[Kind])];
					}
					const double Share = FMath::Clamp(Sum / Tries, .03, 1.8), Often = FMath::Exp(-FMath::Square((Stand - .5) / .17));
					Cover->hides[Kind][Band] = static_cast<float>(Share);
					Cover->mean[Kind] += static_cast<float>(Share * Often);
					Weight += Often;
				}
				Cover->mean[Kind] /= static_cast<float>(Weight);
			}
			const_cast<planet::TerrainModel&>(*Model).standCover = Cover;
			FString Line;
			for (int32 Index = 0; Index < TreeMeshes.Num(); ++Index) { Line += FString::Printf(TEXT(" %s:%d:%.2f"), TreeMeshes[Index] ? *TreeMeshes[Index]->GetName() : TEXT("-"), Stream->TreeKind[Index], Hides[Index]); }
			UE_LOG(LogTemp, Display, TEXT("[stand-cover] leaves %.2f, needles %.2f, dry %.2f of a full-grown wood;%s"), Cover->mean[0], Cover->mean[1], Cover->mean[2], *Line);
		}
	}

	// Ground cover & geological scatter on ALL worlds (strictly biome-isolated on hero planets).
	// Require the complete set before selecting a grouped grass layer. An
	// uncooked project can still use all of the original biome-specific tufts.
	TMap<FName,UStaticMesh*> Rooted;
	if (FieldCover() == EFieldCover::Rooted && InVisual.Archetype == EPlanetArchetype::Earthlike && ActivePlanetBiomes && MegascansCatalog.IsValid())
	{
		for (const TCHAR* SourceName : {TEXT("SM_MS_WildGrassVlkhcbxia"), TEXT("SM_MS_RoughMeadowGrassSkfjj"),
			TEXT("SM_MS_WildGrassVczndjqja"), TEXT("SM_MS_SwampGrassTefocd1r")})
		{
			const FString Name = FString(TEXT("SM_Patch_")) + FString(SourceName).RightChop(3);
			const FString Path = TEXT("/Game/Planet/GrassPatches/") + Name;
			if (FPackageName::DoesPackageExist(Path))
			{
				UStaticMesh* Bed = LoadObject<UStaticMesh>(nullptr, *(Path + TEXT(".") + Name));
				if (Bed && Bed->HasValidNaniteData()) { Rooted.Add(FName(SourceName),Bed); }
			}
		}
		UE_LOG(LogTemp,Display,TEXT("[Groundcover] Arden grouped grass %d/4 native Nanite scans, %s"), Rooted.Num(),
			Rooted.Num()==4 ? TEXT("50 rooted clumps per instance") : TEXT("individual tuft fallback"));
		if (Rooted.Num()!=4) { Rooted.Reset(); }
	}
	Stream->Kinds = MakeCoverKindsForArchetype(InVisual.Archetype, !Rooted.IsEmpty());
	if (FieldCover() == EFieldCover::Meadow && InVisual.Archetype == EPlanetArchetype::Earthlike && !(MeadowMask && PastureMask))
	{
		UE_LOG(LogTemp, Warning, TEXT("[Meadow] Missing mask pair, preserving full range and standard terrain"));
		for (FCoverKind& Layer : Stream->Kinds)
		{
			if (Layer.Rules.layerId >= 10 && Layer.Rules.layerId <= 12)
			{
				Layer.RangeM = FMath::Max(Layer.RangeM, 158.);
			}
		}
	}
	Stream->KindMeshes.SetNum(Stream->Kinds.Num());
	Stream->KindWeights.SetNum(Stream->Kinds.Num());
	Stream->KindMeshRadiusM.SetNum(Stream->Kinds.Num());
	Stream->KindMeshHeightM.SetNum(Stream->Kinds.Num());
	for (int32 BIdx = 0; BIdx < BiomeEnumCount; ++BIdx)
	{
		Stream->BiomeKindMeshes[BIdx].SetNum(Stream->Kinds.Num());
		Stream->BiomeKindWeights[BIdx].SetNum(Stream->Kinds.Num());
	}

	// Track which (BiomeId, Slot) pairs received Megascans meshes so they seamlessly take over from fallbacks.
	TSet<uint16> BiomeSlotsWithMegascans;
	auto MakeBiomeSlotKey = [](const planet::ERuntimeBiomeId BiomeId, const planet::EBiomeScatterSlot Slot) -> uint16
	{
		return static_cast<uint16>((static_cast<uint16>(BiomeId) << 4) | static_cast<uint16>(Slot));
	};

	auto RegisterCoverMeshForKind = [this](const int32 KindIndex, UStaticMesh* Mesh, const float Weight, const bool bMegascans,
		const planet::ERuntimeBiomeId SpecificBiome)
	{
		if (!Mesh || !Stream->Kinds.IsValidIndex(KindIndex))
		{
			return;
		}
		const int32 MeshIdx = CoverMeshes.AddUnique(Mesh);
		if (Mesh->GetName().Contains(TEXT("dead_tree_trunk_02"))) { Stream->ProppedMeshIndex = MeshIdx; }
		if (FCString::Strcmp(Stream->Kinds[KindIndex].Name, TEXT("aridplant")) == 0)
		{
			const FString Name = Mesh->GetName();
			if (Name.StartsWith(TEXT("SM_aridplant_cheiridopsis_succulent_"))
				|| Name.StartsWith(TEXT("SM_aridplant_crystalline_iceplant_")))
			{
				Stream->GroundHuggingMeshIndices.Add(MeshIdx);
			}
		}
		if (!bMegascans && Stream->Archetype == EPlanetArchetype::Alpine)
		{
			const FString Name = Mesh->GetName();
			// Restrict to SM_grass_mid_[a-e] and SM_grass_far_[a-e].
			if (Name.Len() == 14 && Name[13] >= 'a' && Name[13] <= 'e'
				&& (Name.StartsWith(TEXT("SM_grass_mid_")) || Name.StartsWith(TEXT("SM_grass_far_"))))
			{
				Stream->GroundHuggingMeshIndices.Add(MeshIdx);
			}
		}
		if (bMegascans)
		{
			Stream->MegascansCoverMeshIndices.Add(MeshIdx);
			// Keep source scans untouched. A planet with no generated
			// variant continues to use the mesh's own material.
			static const bool bOriginal = FParse::Param(FCommandLine::Get(), TEXT("StaticGroundcover"));
			FString SourceName = Mesh->GetName();
			if (SourceName.StartsWith(TEXT("SM_Patch_MS_"))) { SourceName.RemoveAt(3, 6); }
			if (!bOriginal && Stream->Archetype == EPlanetArchetype::Earthlike
				&& !Understory.Contains(MeshIdx) && SourceName.StartsWith(TEXT("SM_MS_")))
			{
				const FString Name = TEXT("MI_") + SourceName.Mid(3);
				const FString Package = TEXT("/Game/Planet/Growth/") + Name;
				if (FPackageName::DoesPackageExist(Package))
				{
					if (auto* Plant = LoadObject<UMaterialInterface>(nullptr, *(Package + TEXT(".") + Name)))
					{
						auto* Dynamic = UMaterialInstanceDynamic::Create(Plant, this);
						Understory.Add(MeshIdx, Dynamic);
						UE_LOG(LogTemp, Display, TEXT("[Groundcover] %s shared material"), *Name);
					}
				}
			}
		}
		int32 LocalIdx = Stream->KindMeshes[KindIndex].IndexOfByKey(MeshIdx);
		if (LocalIdx == INDEX_NONE)
		{
			const FBoxSphereBounds MeshBounds = Mesh->GetBounds();
			const float MeshRadiusM = FMath::Max(
				static_cast<float>(FMath::Max(MeshBounds.BoxExtent.X, MeshBounds.BoxExtent.Y) * 0.01),
				0.45f);
			const float MeshHeightM = FMath::Max(
				static_cast<float>(MeshBounds.BoxExtent.Z * 0.02),
				0.35f);
			LocalIdx = Stream->KindMeshes[KindIndex].Add(MeshIdx);
			Stream->KindWeights[KindIndex].Add(Weight);
			Stream->KindMeshRadiusM[KindIndex].Add(MeshRadiusM);
			Stream->KindMeshHeightM[KindIndex].Add(MeshHeightM);
		}
		if (SpecificBiome != planet::ERuntimeBiomeId::Unknown)
		{
			const int32 BIdx = static_cast<int32>(SpecificBiome);
			if (Stream->BiomeKindMeshes.IsValidIndex(BIdx)
				&& !Stream->BiomeKindMeshes[BIdx][KindIndex].Contains(LocalIdx))
			{
				Stream->BiomeKindMeshes[BIdx][KindIndex].Add(LocalIdx);
				Stream->BiomeKindWeights[BIdx][KindIndex].Add(Weight);
			}
		}
	};

	// Preserve local geology. Pick the unbroken, scan-complete specimens
	// whose proportions still read well when reduced to angular fragments.
	const int32 MineralLayer=Stream->Kinds.IndexOfByPredicate([](const FCoverKind& K)
	{
		return FCString::Strcmp(K.Name,TEXT("shingle"))==0;
	});
	if (MineralLayer!=INDEX_NONE)
	{
		auto Specimen=[&](const TCHAR* Folder, const TCHAR* Name, bool bPlant=false)
		{
			const FString Package=FString::Printf(TEXT("/Game/Art/Megascans/%s/%s/SM_MS_%s"),Folder,Name,Name);
			UStaticMesh* Mesh=FPackageName::DoesPackageExist(Package)
				? LoadObject<UStaticMesh>(nullptr,*FString::Printf(TEXT("%s.SM_MS_%s"),*Package,Name)) : nullptr;
			if (!Mesh || !Mesh->GetMaterial(0)) { return; }
			const auto Bounds=Mesh->GetBounds();
			const double Width=2.*FMath::Max(Bounds.BoxExtent.X,Bounds.BoxExtent.Y);
			if (Width<1. || Bounds.BoxExtent.Z<.1) { return; }
			RegisterCoverMeshForKind(MineralLayer,Mesh,1.f,true,planet::ERuntimeBiomeId::Unknown);
			const int32 Local=Stream->KindMeshes[MineralLayer].IndexOfByKey(CoverMeshes.IndexOfByKey(Mesh));
			if (Local==INDEX_NONE) { return; }
			FPlanetStream::FFragment Shape;
			Shape.Index=Local;
			Shape.WidthCm=Width;
			Shape.HeightCm=Bounds.BoxExtent.Z*2.;
			Shape.AnchorCm=FVector(Bounds.Origin.X,Bounds.Origin.Y,Bounds.Origin.Z-Bounds.BoxExtent.Z);
			(bPlant ? Stream->Straw : Stream->Stones).Add(Shape);
		};
		switch (InVisual.Archetype)
		{
		case EPlanetArchetype::Desert:
			Specimen(TEXT("3DAssets/KharisDesertWesternRock"),TEXT("DesertWesternRockSmall06Uk4pdco"));
			Specimen(TEXT("3DAssets/KharisDesertWesternRock"),TEXT("DesertWesternRockSmall10Ulmsfeu"));
			Specimen(TEXT("3DAssets/KharisDesertWesternRock"),TEXT("DesertWesternRockMedium15Ulmfcft"));
			Specimen(TEXT("Plants/Kharis"),TEXT("DryGrassTbbqejqr"),true);
			Specimen(TEXT("Plants/Kharis"),TEXT("GrassSlbm1"),true);
			break;
		case EPlanetArchetype::Volcanic: case EPlanetArchetype::Toxic:
			Specimen(TEXT("3DAssets/CinderVolcanicBoulder"),TEXT("TundraIcelandicRockBoulderVolcanicSmall04Yh3naco"));
			Specimen(TEXT("3DAssets/CinderVolcanicBoulder"),TEXT("TundraIcelandicRockBoulderVolcanicMedium01Yh1ifhj"));
			Specimen(TEXT("3DAssets/CinderVolcanicBoulder"),TEXT("TundraIcelandicRockBoulderVolcanicLarge02Yh2mdemga"));
			break;
		case EPlanetArchetype::Earthlike: case EPlanetArchetype::Ocean:
			Specimen(TEXT("3DAssets/ArdenNordicBeachBoulder"),TEXT("NordicBeachBoulderVebhcduva"));
			Specimen(TEXT("3DAssets/ArdenMossyForestBoulder"),TEXT("MossyForestBoulderWgptdfh"));
			Specimen(TEXT("3DAssets/ArdenMossyForestBoulder"),TEXT("MossyForestBoulderWgptafd"));
			break;
		default:
			Specimen(TEXT("3DAssets/VesperTundraBoulder"),TEXT("TundraBoulderViusbhwaw"));
			Specimen(TEXT("3DAssets/VesperTundraBoulder"),TEXT("TundraBoulderVixtbhndw"));
			break;
		}
		UE_LOG(LogTemp,Display,TEXT("[field] R=%.0fkm shingle=%d grass=%d"),
			RadiusM/1000.,Stream->Stones.Num(),Stream->Straw.Num());
	}

	// The scans for the walls, all or none: their places in the list are what planet::scatterCrags speaks of.
	if (InVisual.Archetype == EPlanetArchetype::Earthlike || InVisual.Archetype == EPlanetArchetype::Desert)
	{
		const bool bDesert = InVisual.Archetype == EPlanetArchetype::Desert;
		static const TCHAR* const Nordic[] = {TEXT("ArdenNordicForestCliff/NordicForestCliffLargeXibjbg3"), TEXT("ArdenNordicForestCliff/NordicForestCliffLargeXibldbu"),
			TEXT("ArdenNordicForestCliff/NordicForestCliffLargeXibsff1"), TEXT("ArdenNordicBeachBoulder/NordicBeachBoulderVebhcduva"),
			TEXT("ArdenNordicBeachBoulder/NordicBeachBoulderVenjcjyqx"), TEXT("ArdenNordicCoastalCliff/NordicCoastalCliffUlejebpfa")};
		static const TCHAR* const Desert[] = {TEXT("KharisDesertWesternCliff/DesertWesternCliffLayeredLarge01Vcbkeavga"), TEXT("KharisDesertWesternCliff/DesertWesternCliffLayeredLarge03Vbzmdd1ga"),
			TEXT("KharisDesertWesternCliff/DesertWesternCliffLayeredXl01Veoneio"), TEXT("KharisDesertWesternCliff/DesertWesternCliffLayeredXl03Vceoferfa"),
			TEXT("KharisDesertWesternCliff/DesertWesternCliffLayeredXl05Vcepaakga"), TEXT("KharisDesertWesternLedge/DesertWesternLedgeRockLarge03Vbvqbbofa"),
			TEXT("KharisDesertWesternRock/DesertWesternRockMedium15Ulmfcft"), TEXT("KharisDesertWesternRock/DesertWesternRockSmall10Ulmsfeu")};
		// Those of planet::fieldForms.
		static const TCHAR* const NordicField[] = {Nordic[0], Nordic[1], Nordic[2], TEXT("ArdenMossyForestBoulder/MossyForestBoulderWgsqdh2"), Nordic[3], Nordic[4], Nordic[5],
			TEXT("ArdenMossyForestBoulder/MossyForestBoulderWgprcas"), TEXT("ArdenMossyForestBoulder/MossyForestBoulderWgptdfh"), TEXT("ArdenMossyForestBoulder/MossyForestBoulderWjwtbb3"),
			// (Whole outcrops and the blocks at their feet, Tools/assets/build_outcrops.py. Where they are not imported yet PlanetNatureLay.cpp has none stand.)
			TEXT("/Game/Planet/Rocks/SM_block_a"), TEXT("/Game/Planet/Rocks/SM_block_b"), TEXT("/Game/Planet/Rocks/SM_block_c"), TEXT("/Game/Planet/Rocks/SM_block_d"),
			TEXT("/Game/Planet/Rocks/SM_crag_a"), TEXT("/Game/Planet/Rocks/SM_crag_b"), TEXT("/Game/Planet/Rocks/SM_crag_c"), TEXT("/Game/Planet/Rocks/SM_crag_d"), TEXT("/Game/Planet/Rocks/SM_crag_e"),
			TEXT("/Game/Planet/Rocks/SM_crag_f"), TEXT("/Game/Planet/Rocks/SM_crag_g"), TEXT("/Game/Planet/Rocks/SM_crag_h"), TEXT("/Game/Planet/Rocks/SM_crag_i"), TEXT("/Game/Planet/Rocks/SM_crag_j"),
			TEXT("/Game/Planet/Rocks/SM_foot_a"), TEXT("/Game/Planet/Rocks/SM_foot_b"), TEXT("/Game/Planet/Rocks/SM_foot_c")};
		static const TCHAR* const DesertField[] = {Desert[5], TEXT("KharisDesertWesternLedge/DesertWesternLedgeRockLayeredXl01Vcercdtfa"), Desert[1], Desert[2],
			TEXT("KharisDesertWesternRock/DesertWesternRockLarge11Ulbpfjj"), TEXT("KharisDesertWesternLedge/DesertWesternLedgeRockSmall07Uk5ebcp"), Desert[6], Desert[7]};
		struct FScan { double WidthM, FrontM; bool bOpen; };
		const auto Register = [&](const TArrayView<const TCHAR* const> Paths, const TArray<FScan>& Forms, TArray<FPlanetStream::FCragShape>& Shapes, const TArrayView<const TCHAR* const> LayerNames)
		{
			TArray<UStaticMesh*> Group;
			for (const TCHAR* Path : Paths)
			{
				FString Folder, Name;
				FString(Path).Split(TEXT("/"), &Folder, &Name);
				const bool bOurs = Path[0] == TEXT('/');
				const FString Package = bOurs ? FString(Path) : FString::Printf(TEXT("/Game/Art/Megascans/3DAssets/%s/%s/SM_MS_%s"), *Folder, *Name, *Name);
				UStaticMesh* Mesh = FPackageName::DoesPackageExist(Package) ? LoadObject<UStaticMesh>(nullptr, *(Package + TEXT(".") + FPackageName::GetShortName(Package))) : nullptr;
				if (!Mesh && bOurs) { break; } // (they are the last of the list, and none of them is asked for then)
				if (!Mesh || !Mesh->GetMaterial(0) || Mesh->GetBounds().BoxExtent.X < 1.) { UE_LOG(LogTemp, Error, TEXT("[nature] rocks MISSING, none of this set is laid: %s"), *Package); return; }
				Group.Add(Mesh);
			}
			if (Group.Num() != Forms.Num() && !(Group.Num() < Forms.Num() && Paths[Group.Num()][0] == TEXT('/'))) { UE_LOG(LogTemp, Error, TEXT("[nature] rocks REFUSED, none of this set is laid: %d scans for %d forms"), Group.Num(), Forms.Num()); return; }
			for (int32 Index = 0; Index < Group.Num(); ++Index)
			{
				const FBoxSphereBounds Box = Group[Index]->GetBounds();
				const FScan& Form = Forms[Index];
				FPlanetStream::FCragShape Shape;
				Shape.Unit = Form.WidthM * 100. / (2. * Box.BoxExtent.X);
				Shape.Front = Form.bOpen && Box.Origin.Y < -.1 * Box.BoxExtent.Y ? -1. : 1.;
				Shape.OriginY = Form.bOpen ? Shape.Front * Box.Origin.Y + Box.BoxExtent.Y - Form.FrontM * 100. / Shape.Unit : 0.;
				Shapes.Add(Shape);
				UE_LOG(LogTemp, Display, TEXT("[crags] %s middle %s half %s: unit %.3f front %+.0f origin %.0f"), *Group[Index]->GetName(),
					*Box.Origin.ToCompactString(), *Box.BoxExtent.ToCompactString(), Shape.Unit, Shape.Front, Shape.OriginY);
				for (const TCHAR* Layer : LayerNames)
				{
					const int32 Kind = Stream->Kinds.IndexOfByPredicate([&](const FCoverKind& K) { return FCString::Strcmp(K.Name, Layer) == 0; });
					if (Kind != INDEX_NONE) { RegisterCoverMeshForKind(Kind, Group[Index], 1.f, true, planet::ERuntimeBiomeId::Unknown); }
				}
			}
		};
		TArray<FScan> Walls, Slopes;
		for (const planet::CragForm& Form : planet::cragForms(bDesert)) { Walls.Add({Form.widthM, Form.frontM, Form.slab}); }
		for (const planet::FieldForm& Form : planet::fieldForms(bDesert)) { Slopes.Add({Form.widthM, Form.frontM, Form.kind == planet::FieldRock::Ledge}); }
		static const TCHAR* const WallLayers[] = {TEXT("wallrock"), TEXT("wallgreat"), TEXT("wallbody")};
		static const TCHAR* const SlopeLayers[] = {TEXT("slopegreat"), TEXT("slopemiddle"), TEXT("slopesmall"), TEXT("slopebody"), TEXT("slopecrop")};
		Register(bDesert ? MakeArrayView(Desert) : MakeArrayView(Nordic), Walls, Stream->Crags, MakeArrayView(WallLayers));
		Register(bDesert ? MakeArrayView(DesertField) : MakeArrayView(NordicField), Slopes, Stream->FieldRocks, MakeArrayView(SlopeLayers));
		// Behind the larger ones the wind lays snow or sand (planet::driftBehind).
		if (FParse::Param(FCommandLine::Get(), TEXT("RockSkin")) && !Stream->FieldRocks.IsEmpty())
		{
			UStaticMesh* Drift = LoadObject<UStaticMesh>(nullptr, *FString(DriftMeshPath), nullptr, LOAD_NoWarn | LOAD_Quiet);
			UE_LOG(LogTemp, Display, TEXT("[drifts] %s"), Drift ? TEXT("lie behind the rocks") : TEXT("mesh missing"));
			if (!Drift) { UE_LOG(LogTemp, Error, TEXT("[nature] drifts MISSING: %s"), *FString(DriftMeshPath)); }
			for (const TCHAR* Layer : {TEXT("slopegreat"), TEXT("slopemiddle")})
			{
				const int32 Kind = Stream->Kinds.IndexOfByPredicate([&](const FCoverKind& K) { return FCString::Strcmp(K.Name, Layer) == 0; });
				if (Drift && Kind != INDEX_NONE) { RegisterCoverMeshForKind(Kind, Drift, 1.f, false, planet::ERuntimeBiomeId::Unknown); }
			}
		}
	}

	// The low plants of the open country: every mesh in the folder of the wild plants that bears their name.
	{
		TArray<FAssetData> Wild;
		LoadMeshes(WildFolder, Wild, false, true);
		int32 Asked = 0, Found = 0;
		for (int32 Low = 0; Low < static_cast<int32>(planet::LowPlant::Count); ++Low)
		{
			const planet::LowPlantHabit& Habit = planet::habitOf(static_cast<planet::LowPlant>(Low));
			const int32 Kind = Stream->Kinds.IndexOfByPredicate([&](const FCoverKind& K) { return K.Rules.layerId == static_cast<uint32>(78 + Low) && !FCString::Strncmp(K.Name, TEXT("wild_"), 5); });
			if (Kind == INDEX_NONE) { continue; }
			++Asked;
			int32 Meshes = 0;
			for (const FAssetData& Asset : Wild)
			{
				if (!Asset.AssetName.ToString().ToLower().Contains(UTF8_TO_TCHAR(Habit.mesh))) { continue; }
				UStaticMesh* Mesh = Cast<UStaticMesh>(Asset.GetAsset());
				if (!Mesh || !Mesh->HasValidNaniteData()) { continue; }
				RegisterCoverMeshForKind(Kind, Mesh, 1.f, false, planet::ERuntimeBiomeId::Unknown);
				++Meshes;
			}
			Found += Meshes > 0;
			UE_LOG(LogTemp, Display, TEXT("[undergrowth] %s: %d meshes"), Stream->Kinds[Kind].Name, Meshes);
			if (!Meshes) { UE_LOG(LogTemp, Error, TEXT("[nature] undergrowth MISSING: no mesh for %s"), Stream->Kinds[Kind].Name); }
		}
		Stream->bLowPlants = Asked > 0 && Found == Asked;
	}

	// The wood's floor: each plant from the scans that fit it, one share each, made to the height the place gives it.
	{
		struct FFloorScan { int32 Plant; const TCHAR* Path; float Share; bool bMegascans; };
		static const FFloorScan Scans[] = {
			{0, TEXT("/Game/Art/Megascans/Plants/Arden/LadyFernWdvlditia/SM_MS_LadyFernWdvlditia"), 3.f, true},
			{0, TEXT("/Game/Planet/Cover/SM_fern_fern_02_a"), 1.f, false}, {0, TEXT("/Game/Planet/Cover/SM_fern_fern_02_b"), 1.f, false},
			{0, TEXT("/Game/Planet/Cover/SM_fern_fern_02_c"), 1.f, false}, {0, TEXT("/Game/Planet/Cover/SM_fern_fern_02_d"), 1.f, false},
			{1, TEXT("/Game/Art/Megascans/Plants/Arden/WildGrassVlkhcbxia/SM_MS_WildGrassVlkhcbxia"), 2.f, true},
			{1, TEXT("/Game/Art/Megascans/Plants/Arden/WildGrassVczndjqja/SM_MS_WildGrassVczndjqja"), 1.f, true},
			{1, TEXT("/Game/Planet/Cover/SM_plant_grass_medium_02_c"), 1.f, false}, {1, TEXT("/Game/Planet/Cover/SM_plant_grass_medium_02_d"), 1.f, false},
			{1, TEXT("/Game/Planet/Cover/SM_plant_grass_medium_02_e"), 1.f, false},
			{2, TEXT("/Game/Planet/Cover/SM_plant_periwinkle_plant_03"), 1.f, false}, {2, TEXT("/Game/Planet/Cover/SM_plant_periwinkle_plant_04"), 1.f, false},
			{2, TEXT("/Game/Planet/Cover/SM_plant_periwinkle_plant_05"), 1.f, false}, {2, TEXT("/Game/Planet/Cover/SM_plant_periwinkle_plant_06"), 1.f, false},
			{3, TEXT("/Game/Planet/Cover/SM_thicket_shrub_02_a"), 1.f, false}, {3, TEXT("/Game/Planet/Cover/SM_thicket_shrub_02_b"), 1.f, false},
			{3, TEXT("/Game/Planet/Cover/SM_thicket_shrub_02_c"), 1.f, false}, {3, TEXT("/Game/Planet/Cover/SM_thicket_shrub_02_d"), 1.f, false},
			{4, TEXT("/Game/BlackAlder/Geometry/SimpleWind/SM_BlackAlder_Seedling_01"), 2.f, false}, {4, TEXT("/Game/BlackAlder/Geometry/SimpleWind/SM_BlackAlder_Seedling_02"), 2.f, false},
			{4, TEXT("/Game/BlackAlder/Geometry/SimpleWind/SM_BlackAlder_Sapling_01"), 1.f, false}, {4, TEXT("/Game/BlackAlder/Geometry/SimpleWind/SM_BlackAlder_Sapling_02"), 1.f, false},
			{4, TEXT("/Game/BlackAlder/Geometry/SimpleWind/SM_BlackAlder_Sapling_03"), 1.f, false}, {4, TEXT("/Game/BlackAlder/Geometry/SimpleWind/SM_BlackAlder_Sapling_04"), 1.f, false}};
		// What lies on the floor (import_wood_beds.py): leaves in the first half of the litter's meshes, needles in the second.
		static const FFloorScan Beds[] = {
			{5, TEXT("/Game/Planet/Growth/SM_bed_leaves_a"), 1.f, false}, {5, TEXT("/Game/Planet/Growth/SM_bed_leaves_b"), 1.f, false},
			{5, TEXT("/Game/Planet/Growth/SM_bed_needles_a"), 1.f, false}, {5, TEXT("/Game/Planet/Growth/SM_bed_needles_b"), 1.f, false},
			{6, TEXT("/Game/Planet/Growth/SM_moss_a"), 1.f, false}, {6, TEXT("/Game/Planet/Growth/SM_moss_b"), 1.f, false},
			{7, TEXT("/Game/Planet/Growth/SM_twigs_a"), 2.f, false}, {7, TEXT("/Game/Planet/Growth/SM_twigs_b"), 2.f, false}, {7, TEXT("/Game/Planet/Growth/SM_floor_cone"), 1.f, false},
			{8, TEXT("/Game/Planet/Growth/SM_foot_leaves_a"), 1.f, false}, {8, TEXT("/Game/Planet/Growth/SM_foot_leaves_b"), 1.f, false},
			{8, TEXT("/Game/Planet/Growth/SM_foot_needles_a"), 1.f, false}, {8, TEXT("/Game/Planet/Growth/SM_foot_needles_b"), 1.f, false}};
		// The open country's plants, by planet::MeadowPlant. Neighbours in this list are neighbours on the ground: a drift draws from one end of it.
		#define ARDEN_SCAN(Name) TEXT("/Game/Art/Megascans/Plants/Arden/") TEXT(Name) TEXT("/SM_MS_") TEXT(Name)
		#define KHARIS_SCAN(Name) TEXT("/Game/Art/Megascans/Plants/Kharis/") TEXT(Name) TEXT("/SM_MS_") TEXT(Name)
		#define COVER(Name) TEXT("/Game/Planet/Cover/SM_") TEXT(Name)
		#define GROWTH(Name) TEXT("/Game/Planet/Growth/SM_") TEXT(Name)
		#define WILD(Name) TEXT("/Game/Planet/Wild/SM_") TEXT(Name)
		#define ALDER(Name) TEXT("/Game/BlackAlder/Geometry/SimpleWind/SM_BlackAlder_") TEXT(Name)
		static const FFloorScan Meadow[] = {
			{0, GROWTH("sedge_01"), 1.f, false}, {0, GROWTH("sedge_02"), 1.f, false}, {0, GROWTH("sedge_03"), 1.f, false}, {0, COVER("plant_grass_medium_02_c"), 1.f, false},
			{0, COVER("plant_grass_medium_02_d"), 1.f, false}, {0, COVER("plant_grass_medium_02_e"), 1.f, false}, {0, ARDEN_SCAN("SwampGrassTefocd1r"), 1.f, true},
			{1, GROWTH("floor_sorrel"), 1.5f, false}, {1, COVER("plant_periwinkle_plant_05"), 1.f, false}, {1, COVER("plant_periwinkle_plant_06"), 1.f, false},
			{1, COVER("plant_weed_plant_02_a"), 1.f, false}, {1, COVER("plant_weed_plant_02_b"), 1.f, false}, {1, COVER("flower_celandine_01_a"), 1.f, false},
			{2, COVER("plant_weed_plant_02_a"), 1.f, false}, {2, COVER("plant_weed_plant_02_b"), 1.f, false}, {2, COVER("plant_weed_plant_02_c"), 1.f, false},
			{2, COVER("plant_shrub_03_a"), 1.f, false}, {2, COVER("plant_shrub_03_b"), 1.f, false}, {2, COVER("plant_shrub_03_c"), 1.f, false}, {2, COVER("plant_shrub_03_d"), 1.f, false},
			{3, COVER("flower_celandine_01_a"), 1.f, false}, {3, COVER("flower_celandine_01_b"), 1.f, false}, {3, COVER("flower_celandine_01_e"), 1.f, false},
			{3, COVER("flower_flower_ursinia_c"), 1.f, false}, {3, COVER("flower_flower_ursinia_d"), 1.f, false}, {3, COVER("flower_flower_heliophila_small"), 1.5f, false},
			{3, COVER("flower_flower_heliophila_medium"), 1.5f, false},
			{4, ARDEN_SCAN("RoughMeadowGrassSkfjj"), 1.f, true}, {4, ARDEN_SCAN("WildGrassVczndjqja"), 1.f, true},
			{5, COVER("thicket_shrub_02_a"), 1.f, false}, {5, COVER("thicket_shrub_02_b"), 1.f, false}, {5, COVER("thicket_shrub_02_c"), 1.f, false}, {5, COVER("thicket_shrub_02_d"), 1.f, false},
			{5, ALDER("Sapling_01"), 1.f, false}, {5, ALDER("Sapling_04"), 1.f, false},
			{6, ALDER("Sapling_02"), 1.f, false}, {6, ALDER("Sapling_03"), 1.f, false}, {6, ALDER("Sapling_05"), 1.f, false}, {6, ALDER("Sapling_06"), 1.f, false},
			{7, KHARIS_SCAN("DryGrassTbbqejqr"), 2.f, true}, {7, KHARIS_SCAN("GrassSlbm1"), 1.f, true},
			{8, KHARIS_SCAN("DeadShrubsVdknafgha"), 1.f, true}, {8, KHARIS_SCAN("DeadShrubsVdknbbuha"), 1.f, true}, {8, COVER("aridbush_didelta_spinosa_small"), 1.f, false},
			{8, COVER("aridbush_didelta_spinosa_medium"), 1.f, false}, {8, COVER("bush_wild_rooibos_bush_a"), 1.f, false}, {8, COVER("bush_wild_rooibos_bush_b"), 1.f, false},
			{8, COVER("bush_wild_rooibos_bush_c"), 1.f, false}, {8, COVER("bush_wild_rooibos_bush_d"), 1.f, false}, {8, WILD("Shrub_Greasewood_01_A"), 1.f, false},
			{8, WILD("Shrub_Greasewood_01_C"), 1.f, false},
			{9, COVER("aridplant_flower_stinkkruid_c"), 1.f, false}, {9, COVER("aridplant_flower_stinkkruid_d"), 1.f, false}, {9, COVER("aridplant_cheiridopsis_succulent_e"), .5f, false},
			{9, COVER("aridplant_cheiridopsis_succulent_h"), .5f, false}, {9, WILD("Plant_Sand_Verbena_01_A"), 1.f, false}, {9, WILD("Plant_Sand_Verbena_01_D"), 1.f, false},
			{9, COVER("flower_flower_gazania_a"), .5f, false},
			{10, COVER("branch_dry_branches_medium_01_a"), 1.f, false}, {10, COVER("branch_dry_branches_medium_01_b"), 1.f, false}, {10, COVER("branch_dry_branches_medium_01_c"), 1.f, false},
			{10, GROWTH("twigs_a"), 1.f, false}, {10, GROWTH("twigs_b"), 1.f, false},
			{11, WILD("Tree_Utah_Juniper_01_A"), 1.f, false}, {11, WILD("Tree_Utah_Juniper_01_B"), 1.f, false}, {11, WILD("Tree_Utah_Juniper_01_C"), 1.f, false}, {11, WILD("Tree_Utah_Juniper_01_D"), 1.f, false},
			{11, COVER("thicket_shrub_02_a"), .7f, false}, {11, COVER("thicket_shrub_02_c"), .7f, false}, {11, COVER("thicket_shrub_02_d"), .7f, false}};
		#undef ARDEN_SCAN
		#undef KHARIS_SCAN
		#undef COVER
		#undef GROWTH
		#undef WILD
		#undef ALDER
		struct FFloorSet { TConstArrayView<FFloorScan> Scans; uint32 Layer; const TCHAR* Prefix; };
		uint32 Have = 0;
		for (const FFloorSet& Set : {FFloorSet{Scans, 84u, TEXT("wood_")}, FFloorSet{Beds, 84u, TEXT("wood_")}, FFloorSet{Meadow, planet::kMeadowLayer, TEXT("mead_")}})
		for (const FFloorScan& Scan : Set.Scans)
		{
			const int32 Kind = Stream->Kinds.IndexOfByPredicate([&](const FCoverKind& K) { return K.Rules.layerId == Set.Layer + static_cast<uint32>(Scan.Plant) && !FCString::Strncmp(K.Name, Set.Prefix, 5); });
			if (Kind == INDEX_NONE) { continue; }
			const FString Package = Scan.Path;
			// (Broad grey leaves and succulents are at home on Kharis. In a grass steppe they look like pot plants.)
			if (Stream->Archetype == EPlanetArchetype::Earthlike && (Package.Contains(TEXT("didelta")) || Package.Contains(TEXT("cheiridopsis")))) { continue; }
			if (Stream->Archetype == EPlanetArchetype::Desert && DesertGrowth() && (Package.Contains(TEXT("didelta")) || Package.Contains(TEXT("rooibos")))) { continue; } // (they stand there whole)
			UStaticMesh* Mesh = FPackageName::DoesPackageExist(Package) ? LoadObject<UStaticMesh>(nullptr, *(Package + TEXT(".") + FPackageName::GetShortName(Package))) : nullptr;
			if (!Mesh) { UE_LOG(LogTemp, Error, TEXT("[nature] wood floor MISSING: %s"), *Package); continue; }
			RegisterCoverMeshForKind(Kind, Mesh, Scan.Share, Scan.bMegascans, planet::ERuntimeBiomeId::Unknown);
			// (Its true height, from the ground up: the general measure holds no plant for lower than a hand's breadth or two.)
			const int32 Local = Stream->KindMeshes[Kind].IndexOfByKey(CoverMeshes.IndexOfByKey(Mesh));
			if (Stream->KindMeshHeightM[Kind].IsValidIndex(Local)) { Stream->KindMeshHeightM[Kind][Local] = Set.Layer == 84u && Scan.Plant == static_cast<int32>(planet::WoodPlant::Foot) ? 1.f : FMath::Max(.05f, static_cast<float>(Mesh->GetBoundingBox().Max.Z * .01)); }
			// (A rosette lies flat, 14 cm high and four times as wide. Grown to the height of a tall herb its leaves were a metre long.)
			if (Stream->KindMeshHeightM[Kind].IsValidIndex(Local) && Mesh->GetName().Contains(TEXT("weed_plant"))) { Stream->KindMeshHeightM[Kind][Local] = FMath::Max(Stream->KindMeshHeightM[Kind][Local], static_cast<float>(Mesh->GetBoundingBox().GetSize().Size2D() * .0075)); }
			UE_LOG(LogTemp, Display, TEXT("[wood-floor] %s %s %.2f m"), Stream->Kinds[Kind].Name, *Mesh->GetName(), Mesh->GetBoundingBox().Max.Z * .01);
			if (Set.Layer == 84u) { Have |= 1u << Scan.Plant; } else { Stream->bMeadow = true; }
		}
		// (The floor needs what stands on it; without the lying pieces it is only thinner.)
		constexpr uint32 Standing = (1u << static_cast<uint32>(planet::WoodPlant::Litter)) - 1u;
		Stream->bWoodFloor = (Have & Standing) == Standing;
	}

	if (Stream->Archetype == EPlanetArchetype::Desert && DesertGrowth())
	{
		for (int32 Of = 0; Of < static_cast<int32>(planet::DesertLayer::Count); ++Of)
		{
			const int32 Kind = Stream->Kinds.IndexOfByPredicate([&](const FCoverKind& K) { return K.Rules.layerId == planet::kDesertLayer + static_cast<uint32>(Of) && !FCString::Strncmp(K.Name, TEXT("des_"), 4); });
			if (Kind == INDEX_NONE) { continue; }
			int32 Count = 0;
			for (const int32 Number : planet::desertPiecesOf(static_cast<planet::DesertLayer>(Of)))
			{
				const FString Name = FString(TEXT("SM_")) + UTF8_TO_TCHAR(planet::desertPieces()[Number].mesh);
				UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), DesertFolder, *Name, *Name));
				if (!Mesh) { UE_LOG(LogTemp, Error, TEXT("[nature] desert growth MISSING: %s does not load, the rest of its layer stays out"), *Name); break; }
				RegisterCoverMeshForKind(Kind, Mesh, 1.f, Stream->Kinds[Kind].bGeological, planet::ERuntimeBiomeId::Unknown);
				++Count;
			}
			UE_LOG(LogTemp, Display, TEXT("[desert] %s: %d meshes"), Stream->Kinds[Kind].Name, Count);
		}
	}

	// Each ecological scatterer assigns its own zero-based species IDs.
	// Register a set atomically, so a missing mesh cannot shift those IDs.
	const auto AttachSet = [&](const TCHAR* LayerName, const TCHAR* Folder,
		std::initializer_list<const TCHAR*> Keys, bool bProfile)
	{
		const int32 Layer = Stream->Kinds.IndexOfByPredicate([&](const FCoverKind& K)
		{
			return FCString::Strcmp(K.Name, LayerName) == 0;
		});
		if (Layer == INDEX_NONE) return;
		TArray<UStaticMesh*> Group;
		for (const TCHAR* Key : Keys)
		{
			const FString Package = FString::Printf(TEXT("/Game/Planet/%s/SM_%s"), Folder, Key);
			UStaticMesh* Mesh = FPackageName::DoesPackageExist(Package) ?
				LoadObject<UStaticMesh>(nullptr,*FString::Printf(TEXT("%s.SM_%s"),*Package,Key)) : nullptr;
			if (!Mesh || !Mesh->GetMaterial(0))
			{
				UE_LOG(LogTemp,Error,TEXT("[nature] %s MISSING, none of it is laid: %s"),LayerName,*Package);
				return;
			}
			Group.Add(Mesh);
		}
		UMaterialInstanceDynamic* Growth = bProfile ?
			UMaterialInstanceDynamic::Create(Group[0]->GetMaterial(0),this) : nullptr;
		for (UStaticMesh* Mesh : Group)
		{
			RegisterCoverMeshForKind(Layer, Mesh, 1.f, false, planet::ERuntimeBiomeId::Unknown);
			if (Growth) { Understory.Add(CoverMeshes.IndexOfByKey(Mesh),Growth); }
		}
		UE_LOG(LogTemp, Display, TEXT("[Groundcover] %s loaded, %d variants"),LayerName,Group.Num());
	};
	AttachSet(TEXT("reedbed"),TEXT("Growth"),
		{TEXT("rush_01"),TEXT("rush_02"),TEXT("sedge_01"),TEXT("sedge_02"),TEXT("sedge_03")},true);
	AttachSet(TEXT("litter"),TEXT("Growth"),
		{TEXT("floor_needles"),TEXT("floor_cone"),TEXT("floor_oak"),TEXT("floor_maple"),
		 TEXT("floor_sorrel")},true);
	AttachSet(TEXT("saplings"),TEXT("Trees"),
		{TEXT("fir_sapling_medium_a"),TEXT("fir_sapling_medium_b"),TEXT("fir_sapling_medium_c")},false);

	// 1. Register Megascans meshes from megascans_catalog.json strictly per (BiomeId, Slot).
	if (ActivePlanetBiomes && MegascansCatalog.IsValid())
	{
		const planet::EBiomeScatterSlot CoverSlots[5] = {
			planet::EBiomeScatterSlot::Rocks,
			planet::EBiomeScatterSlot::Cliffs,
			planet::EBiomeScatterSlot::Debris,
			planet::EBiomeScatterSlot::Bushes,
			planet::EBiomeScatterSlot::Grass
		};
		for (const planet::BiomeDefinition& BiomeDef : ActivePlanetBiomes->biomes)
		{
			for (const planet::EBiomeScatterSlot Slot : CoverSlots)
			{
				if (!BiomeDef.slot(Slot).enabled)
				{
					continue;
				}
				TArray<UStaticMesh*> CatalogMeshes;
				FPlanetBiomeRuntime::LoadBiomeSlotMegascansMeshes(*MegascansCatalog, BiomeDef.runtimeId, Slot, CatalogMeshes);
				if (CatalogMeshes.IsEmpty())
				{
					continue;
				}
				bool bRegisteredAnyForSlot = false;
				for (int32 KindIdx = 0; KindIdx < Stream->Kinds.Num(); ++KindIdx)
				{
					if (FPlanetBiomeRuntime::ScatterSlotForCoverKindName(Stream->Kinds[KindIdx].Name) != Slot)
					{
						continue;
					}
					const bool bIsNonNearGrass = (Slot == planet::EBiomeScatterSlot::Grass
						&& FCString::Strcmp(Stream->Kinds[KindIdx].Name, TEXT("grass_near")) != 0);
					const bool bIsBranchLayer = FCString::Strcmp(Stream->Kinds[KindIdx].Name, TEXT("branch")) == 0;
					const bool bIsFernOrUnderstoryLayer =
						FCString::Strcmp(Stream->Kinds[KindIdx].Name, TEXT("fern")) == 0
						|| FCString::Strcmp(Stream->Kinds[KindIdx].Name, TEXT("understory")) == 0;
					const bool bIsFlatRockOrCliffLayer =
						(Slot == planet::EBiomeScatterSlot::Rocks || Slot == planet::EBiomeScatterSlot::Cliffs);
					for (UStaticMesh* Mesh : CatalogMeshes)
					{
						// 100% Opaque Contoured Nanite Megascans grass seamlessly covers ALL 3 rings (0-130 m!)
						// with sub-pixel cluster LOD and zero alpha overdraw; only skip non-Nanite meshes in mid/far!
						if (bIsNonNearGrass && (!Mesh || !Mesh->HasValidNaniteData()))
						{
							continue;
						}
						const FString MeshNameLower = Mesh ? Mesh->GetName().ToLower() : FString();
						// Enforce per-biome Arden grass identity cleanly (immune to stale packaged JSON):
						// - RiverMeadows & ConiferHighlands -> native short lush green wild_grass_vlkhcbxia ONLY
						// - FoothillFarmland -> tall pasture/prairie skfjj & vczndjqja ONLY
						// - CoastalMarsh -> swamp_grass_tefocd1r ONLY
						if (Slot == planet::EBiomeScatterSlot::Grass)
						{
							if (BiomeDef.runtimeId == planet::ERuntimeBiomeId::Arden_RiverMeadows
								|| BiomeDef.runtimeId == planet::ERuntimeBiomeId::Arden_ConiferHighlands)
							{
								if (!MeshNameLower.Contains(TEXT("vlkhcbxia")))
								{
									continue;
								}
							}
							else if (BiomeDef.runtimeId == planet::ERuntimeBiomeId::Arden_FoothillFarmland)
							{
								if (!MeshNameLower.Contains(TEXT("skfjj")) && !MeshNameLower.Contains(TEXT("vczndjqja")))
								{
									continue;
								}
							}
							else if (BiomeDef.runtimeId == planet::ERuntimeBiomeId::Arden_CoastalMarsh)
							{
								if (!MeshNameLower.Contains(TEXT("tefocd1r")))
								{
									continue;
								}
							}
						}
						// Never put 2m vertical stumps or large fallen logs into the dense small-twig 'branch' layer!
						if (bIsBranchLayer
							&& (MeshNameLower.Contains(TEXT("stump"))
								|| MeshNameLower.Contains(TEXT("fallen"))
								|| MeshNameLower.Contains(TEXT("trunk"))))
						{
							continue;
						}
						// (A rotted trunk scanned flat with the earth about it, made small and strewn: dark heaps on a wood's floor. Its stump belongs among dead wood only.)
						static const bool bHeaps = FParse::Param(FCommandLine::Get(), TEXT("PriorWoodFloor"));
						if (!bHeaps && (MeshNameLower.Contains(TEXT("treefallen"))
							|| (MeshNameLower.Contains(TEXT("stump")) && FCString::Strcmp(Stream->Kinds[KindIdx].Name, TEXT("deadwood")) != 0)))
						{
							continue;
						}
						// Keep Lady Ferns in shady woodland 'fern'/'understory' layers — never carpet open
						// sunlit flower/plant/bush meadows wall-to-wall with waist-high ferns!
						if (MeshNameLower.Contains(TEXT("fern")) && !bIsFernOrUnderstoryLayer)
						{
							continue;
						}
						// Exclude thin one-sided photogrammetry cliff/formation shells whose open backs float as
						// paper arches on curved planetary terrain; keep solid 360-deg closed Quixel boulders,
						// rock clusters, desert rocks, and snow piles!
						if (bIsFlatRockOrCliffLayer
							&& (MeshNameLower.Contains(TEXT("cliff"))
								|| MeshNameLower.Contains(TEXT("formation"))
								|| MeshNameLower.Contains(TEXT("outcrop"))
								|| MeshNameLower.Contains(TEXT("spire"))
								|| MeshNameLower.Contains(TEXT("ledge"))))
						{
							continue;
						}
						const float SlotWeight = MeshNameLower.Contains(TEXT("stump"))
							? 0.45f
							: (MeshNameLower.Contains(TEXT("deadshrub")) ? 0.65f : 2.0f);
						if (!Rooted.IsEmpty() && Slot == planet::EBiomeScatterSlot::Grass)
						{
							Mesh = Mesh ? Rooted.FindRef(Mesh->GetFName()) : nullptr;
							if (!Mesh) { continue; }
						}
						RegisterCoverMeshForKind(KindIdx, Mesh, SlotWeight, true, BiomeDef.runtimeId);
						if (Slot == planet::EBiomeScatterSlot::Grass
							&& FCString::Strcmp(Stream->Kinds[KindIdx].Name, TEXT("grass_near")) == 0)
						{
							UE_LOG(LogTemp, Display, TEXT("[biomes] grass_near registered: biome=%s mesh=%s nanite=%d"),
								ANSI_TO_TCHAR(planet::BiomeRegistry::biomeIdToString(BiomeDef.runtimeId)), *Mesh->GetName(),
								Mesh->HasValidNaniteData() ? 1 : 0);
						}
						bRegisteredAnyForSlot = true;
					}
				}
				// Let Megascans exclusively own geological Rocks (and Grass when populated), while
				// blending Megascans Bushes/Debris WITH existing woodland wildflowers & Kharis oasis/desert flora
				// so Kharis keeps its agave/scrub/oasis palms and Arden keeps open meadow wildflowers!
				if (bRegisteredAnyForSlot
					&& Slot != planet::EBiomeScatterSlot::Bushes
					&& Slot != planet::EBiomeScatterSlot::Debris)
				{
					BiomeSlotsWithMegascans.Add(MakeBiomeSlotKey(BiomeDef.runtimeId, Slot));
				}
			}
		}
	}

	// 2. Scan /Game/Megascans/{Cover,Rocks,Foliage} & /Game/Fab/Megascans directly with strict planet/biome isolation.
	TArray<FAssetData> MegascansCover;
	LoadMeshes(MegascansCoverFolder, MegascansCover, true, false);
	LoadMeshes(MegascansRocksFolder, MegascansCover, true, false);
	LoadMeshes(MegascansFoliageFolder, MegascansCover, true, false);
	LoadMeshes(MegascansFabFolder, MegascansCover, true, false);
	for (const FAssetData& Asset : MegascansCover)
	{
		const FString Name = Asset.AssetName.ToString();
		const FString Lower = Name.ToLower();
		const FString PkgLower = Asset.PackagePath.ToString().ToLower();
		if (Lower.Contains(TEXT("megacliff_spire")) || Lower.Contains(TEXT("crag_rock_face"))
			|| Lower.Contains(TEXT("crag_mountainside")) || Lower.Contains(TEXT("crag_drone_rock"))
			|| Lower.Contains(TEXT("_tier_0")) || PkgLower.Contains(TEXT("/raw/")))
		{
			continue;
		}
		planet::ERuntimeBiomeId TargetBiome = planet::ERuntimeBiomeId::Unknown;
		planet::EBiomeScatterSlot TargetSlot = planet::EBiomeScatterSlot::Count;
		if (!FPlanetBiomeRuntime::ClassifyMegascansMeshForPlanet(
			Asset.PackagePath.ToString(), Name, EffectiveParams.terrainKind, TargetBiome, TargetSlot)
			|| TargetSlot == planet::EBiomeScatterSlot::Trees)
		{
			continue;
		}
		UStaticMesh* Mesh = Cast<UStaticMesh>(Asset.GetAsset());
		if (!Mesh)
		{
			continue;
		}
		const float Weight = CoverMeshWeight(Name, true);
		for (int32 KindIdx = 0; KindIdx < Stream->Kinds.Num(); ++KindIdx)
		{
			if (FPlanetBiomeRuntime::ScatterSlotForCoverKindName(Stream->Kinds[KindIdx].Name) == TargetSlot)
			{
				if (TargetSlot == planet::EBiomeScatterSlot::Grass
					&& FCString::Strcmp(Stream->Kinds[KindIdx].Name, TEXT("grass_near")) != 0)
				{
					continue;
				}
				RegisterCoverMeshForKind(KindIdx, Mesh, Weight, true, TargetBiome);
			}
		}
		BiomeSlotsWithMegascans.Add(MakeBiomeSlotKey(TargetBiome, TargetSlot));
	}

	// 3. Register Poly Haven / sculpted cliff fallbacks for biomes/slots not yet populated by Megascans.
	TArray<FAssetData> PolyCover;
	LoadMeshes(CoverFolder, PolyCover, false, true);
	TArray<FAssetData> CliffAssets;
	LoadMeshes(CliffFolder, CliffAssets, false, true);

	// Keep the existing catalogue, weights and order so a seed selects the
	// same outcrop on a mixed install. Change only the referenced geometry.
	TMap<FName, UStaticMesh*> Bedrock;
	if (Stream->bStrataCliffs && FParse::Param(FCommandLine::Get(), TEXT("Bedrock")))
	{
		for (const FAssetData& Asset : CliffAssets)
		{
			const FString Name = Asset.AssetName.ToString();
			if (!Name.StartsWith(TEXT("SM_megacliff_wall_")) && !Name.StartsWith(TEXT("SM_ridgecrest_spine_"))
				&& !Name.StartsWith(TEXT("SM_shorecliff_ledge_"))) { continue; }
			const FString Package = TEXT("/Game/Planet/Bedrock/") + Name;
			if (!FPackageName::DoesPackageExist(Package)) { continue; }
			UStaticMesh* Solid = LoadObject<UStaticMesh>(nullptr, *(Package + TEXT(".") + Name));
			if (Solid && Solid->HasValidNaniteData()) { Bedrock.Add(Asset.AssetName, Solid); }
		}
		UE_LOG(LogTemp, Display, TEXT("[bedrock] %s %d/8 native Nanite outcrops, %s"), *GetName(), Bedrock.Num(),
			Bedrock.Num() == 8 ? TEXT("deep roots") : TEXT("original kit"));
		if (Bedrock.Num() != 8) { Bedrock.Reset(); }
	}

	const int32 CragKindIndex = Stream->Kinds.IndexOfByPredicate(
		[](const FCoverKind& K) { return FCString::Strcmp(K.Name, TEXT("crag")) == 0; });
	const bool bDesertArch = InVisual.Archetype == EPlanetArchetype::Desert;
	const bool bTintedOrDryCrag = InVisual.bTintRocks || bDesertArch;

	const auto RegisterFallbackCover = [&](const TArray<FAssetData>& Assets)
	{
		for (const FAssetData& Asset : Assets)
		{
			const FString Name = Asset.AssetName.ToString();
			const FString Lower = Name.ToLower();
			// Skip protruding megacliff spires and open-backed single-sided photogrammetry rock sheets
			// (which show hollow shredded backs or paper arches when placed on slopes).
			if (Lower.Contains(TEXT("megacliff_spire")) || Lower.Contains(TEXT("crag_rock_face"))
				|| Lower.Contains(TEXT("crag_mountainside")) || Lower.Contains(TEXT("crag_drone_rock")))
			{
				continue;
			}
			// (A dug-out root stands on its tips like a spider wherever it is laid.)
			static const bool bRoots = FParse::Param(FCommandLine::Get(), TEXT("PriorWoodFloor"));
			if (!bRoots && Stream->Archetype == EPlanetArchetype::Earthlike && Lower.Contains(TEXT("root_cluster"))) { continue; }
			const int32 KindIndex = Stream->Kinds.IndexOfByPredicate(
				[&Name](const FCoverKind& K) { return Name.StartsWith(FString::Printf(TEXT("SM_%s_"), K.Name)); });
			// Map solid watertight angular boulders into Crag so Crag never uses hollow photogrammetry sheets
			// (on Desert, Crag strictly receives terracotta SM_aridrock_boulder_* with zero mossy rocks).
			const bool bSolidAridBoulder = Lower.StartsWith(TEXT("sm_aridrock_boulder_"));
			const bool bSolidMossBoulder = Lower.Contains(TEXT("rock_moss_set_01_rock01"))
				|| Lower.Contains(TEXT("rock_moss_set_01_rock02"))
				|| Lower.Contains(TEXT("rock_moss_set_01_rock03"));
			const bool bAlsoCrag = CragKindIndex != INDEX_NONE && KindIndex != CragKindIndex
				&& ((bSolidAridBoulder && bTintedOrDryCrag) || (bSolidMossBoulder && !bDesertArch));

			if (KindIndex == INDEX_NONE && !bAlsoCrag) { continue; }
			UStaticMesh* Mesh = Bedrock.FindRef(Asset.AssetName);
			if (!Mesh) { Mesh = Cast<UStaticMesh>(Asset.GetAsset()); }
			if (!Mesh)
			{
				continue;
			}
			const float Weight = CoverMeshWeight(Name, false);
			auto AddFallbackToEligibleBiomes = [&](const int32 TargetKindIdx)
			{
				if (TargetKindIdx == INDEX_NONE)
				{
					return;
				}
				RegisterCoverMeshForKind(TargetKindIdx, Mesh, Weight, false, planet::ERuntimeBiomeId::Unknown);
				if (!ActivePlanetBiomes)
				{
					return;
				}
				const planet::EBiomeScatterSlot Slot = FPlanetBiomeRuntime::ScatterSlotForCoverKindName(Stream->Kinds[TargetKindIdx].Name);
				for (const planet::BiomeDefinition& BiomeDef : ActivePlanetBiomes->biomes)
				{
					if (BiomeSlotsWithMegascans.Contains(MakeBiomeSlotKey(BiomeDef.runtimeId, Slot)))
					{
						continue; // Megascans 100% Opaque Contoured Nanite photogrammetry owns this biome slot across all rings!
					}
					if (!FPlanetBiomeRuntime::IsFallbackCoverMeshCompatibleWithBiome(Name, Stream->Kinds[TargetKindIdx].Name, BiomeDef.runtimeId))
					{
						continue;
					}
					RegisterCoverMeshForKind(TargetKindIdx, Mesh, Weight, false, BiomeDef.runtimeId);
				}
			};
			AddFallbackToEligibleBiomes(KindIndex);
			if (bAlsoCrag)
			{
				AddFallbackToEligibleBiomes(CragKindIndex);
			}
		}
	};
	RegisterFallbackCover(PolyCover);
	RegisterFallbackCover(CliffAssets);

	// Layer 0 is the trees; each kind of ground cover follows; last come the tree trunks for
	// bumping into.
	TrunkMesh = bHasTrees ? LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")) : nullptr;
	Layers.SetNum(2 + Stream->Kinds.Num());
	const auto SetCells = [RadiusM](FLayer& Layer, const double NodeEdgeM, const int32 Shift)
	{
		Layer.CellLevel = FMath::Max(planet::levelForEdgeLength(RadiusM, NodeEdgeM) - Shift, 0);
		planet::NodeId Any;
		Any.level = static_cast<uint8>(Layer.CellLevel);
		Layer.CellEdgeM = planet::nodeEdgeLengthM(Any, RadiusM);
	};
	SetCells(Layers[0], TreeScatterEdgeM, TreeCellShift);
	SetCells(Layers.Last(), TreeScatterEdgeM, 0);
	for (int32 KindIndex = 0; KindIndex < Stream->Kinds.Num(); ++KindIndex)
	{
		FLayer& Layer = Layers[1 + KindIndex];
		const FCoverKind& Kind = Stream->Kinds[KindIndex];
		SetCells(Layer, Kind.NodeEdgeM, Kind.CellShift);
		Layer.GrassTier = Kind.Rules.layerId >= 10 && Kind.Rules.layerId <= 12 ? int32(Kind.Rules.layerId)-10 : INDEX_NONE;
		Layer.MeadowTier = INDEX_NONE;
		if (!FieldMode && MeadowMask && PastureMask && Kind.Rules.layerId >= 10 && Kind.Rules.layerId <= 12)
		{
			Layer.MeadowTier = int32(Kind.Rules.layerId) - 10;
			MeadowLiveLevel = FMath::Max(MeadowLiveLevel, Layer.CellLevel);
		}
	}
	// Continuous grass leaves the residency ring free for the optional
	// forest canopy on the same ground surface.
	const bool bCrownProjection=FParse::Param(FCommandLine::Get(),TEXT("ArdenCrowns"));
	const bool bGroveRequest=(FieldMode==1 || FieldMode==2)
		&& (bCrownProjection || FParse::Param(FCommandLine::Get(),TEXT("ArdenGrove")))
		&& Stream->bFieldSurface && bHasTrees && !Stream->bCones
		&& OpenFieldDraw() && TreeRangeM(0.)>=4500. && Layers[0].CellLevel==planet::grove::level
		&& FMath::Abs(RadiusM-planet::grove::radiusM)<.01 && MeadowLiveLevel==INDEX_NONE
		&& !FParse::Param(FCommandLine::Get(),TEXT("PriorMeadowGrid"))
		&& !FParse::Param(FCommandLine::Get(),TEXT("ReferenceGroundCost"));
	if (bGroveRequest) { MeadowLiveLevel=Layers[0].CellLevel; }
	if (MeadowLiveLevel != INDEX_NONE && !FParse::Param(FCommandLine::Get(), TEXT("PriorMeadowGrid")))
	{
		namespace M = planet::meadow;
		MeadowLive = UTexture2D::CreateTransient(M::width, M::height, PF_G8);
		if (MeadowLive)
		{
			MeadowLive->SRGB = false;
			MeadowLive->Filter = TF_Bilinear;
			MeadowLive->AddressX = TA_Wrap;
			MeadowLive->AddressY = TA_Clamp;
			MeadowLive->NeverStream = true;
			FByteBulkData& Bulk = MeadowLive->GetPlatformData()->Mips[0].BulkData;
			FMemory::Memzero(Bulk.Lock(LOCK_READ_WRITE), M::count);
			Bulk.Unlock();
			MeadowLive->UpdateResource();
			UE_LOG(LogTemp, Display, TEXT("[Meadow] live field grid %dx%d at L%d"), M::width, M::height, MeadowLiveLevel);
		}
	}
	if (bGroveRequest)
	{
		// Keep the full grass surface if the canopy inputs are incomplete.
		auto State=MakeShared<FPlanetGrove,ESPMode::ThreadSafe>();
		auto* GroveBase=FPlanetGrove::Load(bCrownProjection ? TEXT("Crowns41") : TEXT("Grove41"));
		if (MeadowLive && GroveBase && State->Measure(*Stream,TreeMeshes))
		{
			Stream->Grove=State;
			UE_LOG(LogTemp,Display,TEXT("[ArdenGrove] canopy material %s"), *GetNameSafe(GroveBase));
			State->Live=MeadowLive.Get();
			TerrainMaterial=GroveBase;
			Layers[0].MeadowTier=0; // reuse dirty tracking only, never a grass layer
			bDirtyMeadow=true;
			UE_LOG(LogTemp,Display,TEXT("[ArdenGrove] active L%d range=%.1f alder side=%.3f top=%.3f high-alder side=%.3f top=%.3f mask=%.0f"),
				MeadowLiveLevel,TreeRangeM(0.),State->Broad.R,State->Broad.G,State->High.R,State->High.G,State->Broad.B);
		}
		else
		{
			MeadowLive=nullptr;
			MeadowLiveLevel=INDEX_NONE;
			UE_LOG(LogTemp,Warning,TEXT("[ArdenGrove] Retaining Sward41 (canopy material or tree pool unavailable)"));
		}
	}
	// -WholeScans: Arden's branches, trunks, thickets and flowers as they were scanned, in the places of the thinned ones (Tools/assets/build_whole_cover.py).
	// Swapped after everything has been sorted in: same number, same name, same weight, so not one plant stands elsewhere.
	if (static const bool bWhole = FParse::Param(FCommandLine::Get(), TEXT("WholeScans")); bWhole && InVisual.Archetype == EPlanetArchetype::Earthlike)
	{
		int32 Swapped = 0;
		FString Thin;
		for (auto& Mesh : CoverMeshes)
		{
			if (!Mesh || !Mesh->GetPathName().StartsWith(CoverFolder)) { continue; }
			const FString Name = Mesh->GetName(), Package = TEXT("/Game/Planet/Whole/") + Name;
			UStaticMesh* Whole = FPackageName::DoesPackageExist(Package) ? LoadObject<UStaticMesh>(nullptr, *(Package + TEXT(".") + Name)) : nullptr;
			if (Whole && Whole->HasValidNaniteData()) { Mesh = Whole; ++Swapped; } else { Thin += TEXT(" ") + Name; }
		}
		UE_LOG(LogTemp, Display, TEXT("[whole] %d scans stand whole; still thinned:%s"), Swapped, *Thin);
	}
	UE_LOG(LogTemp, Display, TEXT("Planet (archetype %d, R=%.0f km): %d tree meshes, %d ground-cover meshes"),
		static_cast<int32>(InVisual.Archetype), RadiusM / 1000.0, TreeMeshes.Num(), CoverMeshes.Num());

	if (FParse::Param(FCommandLine::Get(),TEXT("TraceFieldCover")))
	{
		int32 NativeTrees=0,NativePlants=0;
		for (const auto& Tree : TreeMeshes) { NativeTrees+=int32(Tree && Tree->HasValidNaniteData()); }
		for (const auto& Plant : CoverMeshes) { NativePlants+=int32(Plant && Plant->HasValidNaniteData()); }
		for (const auto& Tree : TreeMeshes)
		{
			if (Tree && !Tree->HasValidNaniteData())
			{
				UE_LOG(LogTemp,Display,TEXT("[field] fallback tree %s"),*Tree->GetPathName());
			}
		}
		for (const auto& Plant : CoverMeshes)
		{
			if (Plant && !Plant->HasValidNaniteData())
			{
				UE_LOG(LogTemp,Display,TEXT("[field] fallback cover %s"),*Plant->GetPathName());
			}
		}
		UE_LOG(LogTemp,Display,TEXT("[field] R=%.0fkm NaniteTrees=%d/%d NaniteCover=%d/%d endCull=%d mode=%d"),
			RadiusM/1000.,NativeTrees,TreeMeshes.Num(),NativePlants,CoverMeshes.Num(),int32(!OpenFieldDraw()),int32(FieldCover()));
	}

	// The first time a kind of tree or plant is drawn, the graphics card's programs for it are
	// put together, and the frame waits: a stall of up to several seconds the first time a
	// forest or a meadow comes into view. So one of each is put in the scene now, at the
	// planet's centre where nothing can see it, and that work is done while the game starts.
	const auto WarmUp = [this](UStaticMesh* Mesh, const bool bPlant)
	{
		if (!Mesh)
		{
			return;
		}
		UHierarchicalInstancedStaticMeshComponent* One = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
		One->SetMobility(EComponentMobility::Movable);
		One->SetupAttachment(Root);
		One->SetStaticMesh(Mesh);
		One->SetCollisionProfileName(TEXT("NoCollision"));
		One->SetCanEverAffectNavigation(false);
		if (bPlant)
		{
			One->SetNumCustomDataFloats(1);
		}
		One->RegisterComponent();
		One->AddInstance(FTransform(FQuat::Identity, FVector::ZeroVector, FVector(0.01)));
		WarmUpComponents.Add(One);
	};
	for (UStaticMesh* Mesh : TreeMeshes)
	{
		WarmUp(Mesh, false);
	}
	for (UStaticMesh* Mesh : CoverMeshes)
	{
		WarmUp(Mesh, true);
	}
}

void APlanetActor::SetVistaFrustumHint(const planet::Vec3d& CamForwardPlanet, const double HalfFovRad, const bool bFastUpload)
{
	const double Len = planet::length(CamForwardPlanet);
	bVistaFrustumActive = Len > 1.0e-4;
	if (bVistaFrustumActive)
	{
		VistaCamForward = CamForwardPlanet * (1.0 / Len);
	}
	VistaHalfFovRad = FMath::Clamp(HalfFovRad, 0.1, planet::kPi);
	bVistaFastUpload = bFastUpload;
	bVistaTerrainHintDirty = true;
	bVistaLayerHintDirty = true;
	bUpToDate = false;
}

void APlanetActor::ClearVistaFrustumHint()
{
	if (bVistaFrustumActive || bVistaFastUpload)
	{
		bVistaTerrainHintDirty = true;
		bVistaLayerHintDirty = true;
	}
	bVistaFrustumActive = false;
	bVistaFastUpload = false;
}

FString APlanetActor::TakeLoadCosts()
{
	using namespace LoadCosts;
	const auto Ms = [](const int32 Kind) { return Us[Kind].exchange(0) / 1000.; };
	const int64 Lands = Patches.exchange(0), Planted = Cells.exchange(0);
	const double M = Ms(Mesh), S = Ms(Slopes), C = Ms(Colours), R = Ms(Rest), P = Ms(Plants), U = Ms(Uploads), W = Ms(WorstUpload), Q = Ms(Queued), K = Ms(Core), L = Ms(Landing), H = Ms(Showing);
	return FString::Printf(TEXT("%lld,%.0f,%.0f,%.0f,%.0f,%lld,%.0f,%.0f,%.1f,%.0f,%.0f,%.0f,%.0f"), Lands, M, S, C, R, Planted, P, U, W, Q, K, L, H);
}

bool APlanetActor::IsLandSettled() const
{
	return !ShownChunks.IsEmpty() && WantedChunks.IsEmpty() && ReadyChunks.IsEmpty() && PendingChunks.IsEmpty() && ChunkLaunchQueue.IsEmpty() && CoarseChunks.IsEmpty();
}

void APlanetActor::ProbeGround(const float Part)
{
	for (const auto& Shown : ShownChunks)
	{
		if (UMaterialInstanceDynamic* Ground = Shown.Value ? Cast<UMaterialInstanceDynamic>(Shown.Value->GetMaterial(0)) : nullptr) { Ground->SetScalarParameterValue(TEXT("Probe"), Part); }
	}
}

bool APlanetActor::IsViewSettled(const planet::Vec3d& EyeM, const FVector& Look, const bool bInSight) const
{
	if (ShownChunks.IsEmpty() || (bInSight && !Sight && bLookingOut)) { return false; }
	const auto Counts = [&](const uint64 Key) { return SightRank(planet::unpackNodeId(Key), EyeM, Look) <= (bInSight ? 0 : 1); };
	for (const uint64 Key : CoarseChunks) { if (Counts(Key)) { return false; } }
	return std::none_of(PatchExchanges.begin(), PatchExchanges.end(), [&](const planet::PatchExchange& Change) { return std::any_of(Change.reveal.begin(), Change.reveal.end(), Counts); });
}

int32 APlanetActor::SightRank(const planet::NodeId& Leaf, const planet::Vec3d& EyeM, const FVector& Look) const
{
	if (!InView(Leaf, EyeM, Look)) { return 2; }
	const double Radius = Model->radiusM();
	const bool bClose = planet::length(planet::nodeCenterDirection(Leaf) * planet::length(EyeM) - EyeM) < 200. + planet::nodeEdgeLengthM(Leaf, Radius);
	return !bClose && Sight && Sight->hides(Leaf) ? 1 : 0;
}

// Most of the land round a walker lies behind a ridge, and it took as much work as what is seen. A worker looks where the ridges
// are, a few hundredths of a second, whenever the eye has moved on; the order of loading follows it. Nothing is left out by this.
void APlanetActor::LookOut(const double AltitudeM)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorOrder"));
	if (bPrior || !Model->nature() || bVistaFrustumActive) { return; }
	std::shared_ptr<const planet::Outlook> Found;
	while (Stream->Sights.Dequeue(Found)) { bLookingOut = false; }
	if (Found)
	{
		const bool bFirst = !Sight || planet::length(Sight->eye() - Found->eye()) > 400.;
		Sight = Found;
		// (On the way every new outlook would only shuffle what is asked for already; the next choice of patches takes it up.)
		if (bFirst) { bNewSight = bVistaLayerHintDirty = true; }
		else if (EyeSpeedMps < 5.) // (at rest nothing else would ever ask again what the ridges hide from here)
		{
			static const bool bNearWoods = PlanetUnreal::Bundled(TEXT("NearWoods"));
			if (bNearWoods) { bVistaLayerHintDirty = true; }
		}
	}
	// (A ship is over the next ridge before the land behind it could be made: for one in flight nothing counts as hidden.)
	if (AltitudeM > 4000. || EyeSpeedMps > 30.) { Sight.reset(); return; }
	if (bLookingOut || (Sight && planet::length(Sight->eye() - StreamEyeM) < FMath::Max(12., .4 * AltitudeM))) { return; }
	if (Sight && planet::length(Sight->eye() - StreamEyeM) > 4000.) { Sight.reset(); } // (another place: the old ridges say nothing)
	bLookingOut = true;
	UE::Tasks::Launch(UE_SOURCE_LOCATION, [Shared = Stream, Eye = StreamEyeM]()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceLookOut);
		const auto Made = std::make_shared<planet::Outlook>();
		Made->look(*Shared->Model, Eye, Shared->Archetype == EPlanetArchetype::Desert ? 3. : 22.);
		Shared->Sights.Enqueue(Made);
	}, UE::Tasks::ETaskPriority::BackgroundHigh);
}

// Underfoot, or in front of the camera.
bool APlanetActor::InView(const planet::NodeId& Leaf, const planet::Vec3d& EyeM, const FVector& Look) const
{
	const double Radius = Model->radiusM(), Wide = planet::nodeEdgeLengthM(Leaf, Radius);
	const planet::Vec3d To = planet::nodeCenterDirection(Leaf) * planet::length(EyeM) - EyeM;
	const double Far = planet::length(To);
	return Far < 200. + Wide || FVector::DotProduct(PlanetUnreal::Direction(To), Look) > Far * .42 - Wide;
}

void APlanetActor::NearShares(const planet::Vec3d& AtM, const double WithinM, const double EyeM, double& Missing, double& Coarse) const
{
	const planet::Vec3d Up = planet::normalized(AtM), Side = planet::normalized(planet::cross(FMath::Abs(Up.z) < .9 ? planet::Vec3d(0., 0., 1.) : planet::Vec3d(1., 0., 0.), Up)), Ahead = planet::cross(Up, Side);
	int32 Gone = 0, Rough = 0;
	for (int32 K = 0; K < 17; ++K)
	{
		// (A patch is never wider than its distance once it is all it is going to be.)
		const double Off = K == 0 ? 0. : K < 9 ? .25 * WithinM : WithinM, Turn = K * planet::kPi / 4.;
		const planet::Vec3d There = planet::normalized(Up + (Side * FMath::Cos(Turn) + Ahead * FMath::Sin(Turn)) * (Off / Model->radiusM()));
		const int32 Depth = TerrainDepthAt(There);
		if (Depth == INDEX_NONE || (Depth < MaxLevel && planet::nodeEdgeLengthM(planet::nodeContaining(Up, Depth), Model->radiusM()) > FMath::Max(FMath::Sqrt(Off * Off + EyeM * EyeM), 25.))) { ++Gone; }
		else if (CoarseChunks.Contains(planet::packNodeId(planet::nodeContaining(There, Depth)))) { ++Rough; }
	}
	Missing = Gone / 17.;
	Coarse = Rough / 17.;
}

bool APlanetActor::IsNearSettled(const planet::Vec3d& AtM, const double WithinM, const double EyeM) const
{
	double Missing = 0., Coarse = 0.;
	NearShares(AtM, WithinM, EyeM, Missing, Coarse);
	return Missing + Coarse == 0.;
}

bool APlanetActor::IsNearPlanted(const planet::Vec3d& AtM, const double WithinM) const
{
	const planet::Vec3d Up = planet::normalized(AtM);
	int32 Due = 0;
	for (const FLayer& Layer : Layers)
	{
		for (const uint64 Key : Layer.Wanted)
		{
			if (planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Key)) - Up) * Model->radiusM() > WithinM + .7 * Layer.CellEdgeM) { continue; }
			if (!Layer.Cells.Contains(Key)) { return false; }
			++Due;
		}
	}
	return Due > 0;
}

void APlanetActor::ArrivalState(const planet::Vec3d& EyeM, const FVector& Look, const double WoodsM, bool& bLand, bool& bWoods) const
{
	bLand = bWoods = true;
	if (!Model || planet::length(EyeM) - Model->radiusM() > 20000.) { return; }
	// (A patch that stands coarse for now is land, and nobody sees it change from two kilometres: waiting for the last of them kept the picture black for the whole fifteen seconds.)
	int32 Coarse = 0, Missing = 0;
	const auto Seen = [&](const uint64 Key) { return SightRank(planet::unpackNodeId(Key), EyeM, Look) == 0; };
	for (const uint64 Key : CoarseChunks) { Coarse += planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Key)) - planet::normalized(EyeM)) * Model->radiusM() < 1.5 * WoodsM && Seen(Key); }
	for (const planet::PatchExchange& Change : PatchExchanges) { Missing += std::any_of(Change.reveal.begin(), Change.reveal.end(), Seen); }
	bLand = bHasCamera && !ShownChunks.IsEmpty() && (Sight || !bLookingOut) && Coarse == 0 && Missing == 0;
	static double Told = 0.;
	if (!bLand && FPlatformTime::Seconds() - Told > 2.) { Told = FPlatformTime::Seconds(); UE_LOG(LogTemp, Display, TEXT("[arrival] waits for %d coarse patches near by and %d changes in sight (%d shown)"), Coarse, Missing, ShownChunks.Num()); }
	if (!Model->nature() || Layers.IsEmpty() || !bHasTrees) { return; }
	bWoods = bHasCamera;
	const planet::Vec3d Up = planet::normalized(EyeM);
	for (const uint64 Key : Layers[0].Wanted)
	{
		if (!bWoods) { break; }
		bWoods = planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Key)) - Up) * Model->radiusM() > WoodsM || Layers[0].Cells.Contains(Key);
	}
}

static struct { int32 Many = 0; double Sum = 0., Longest = 0.; } GCoarseWait;

FString APlanetActor::TakeCoarseWait()
{
	const auto Was = GCoarseWait;
	GCoarseWait = {};
	return FString::Printf(TEXT("%d patches coarse for %.2f s on average, %.1f s at most"), Was.Many, Was.Many ? Was.Sum / Was.Many : 0., Was.Longest);
}

bool APlanetActor::IsSettled() const
{
	return bUpToDate;
}

bool APlanetActor::GroveEnabled() const
{
	return Stream && Stream->Grove.IsValid();
}

bool APlanetActor::IslandCanopyEnabled() const
{
	return Stream && Stream->bIslandCanopy;
}

// Rebuild the angular footprint list once after changes, including a whole
// settlement registered in the same frame. Do not filter any tree instances.
void APlanetActor::RefreshIslandCuts()
{
	Stream->bIslandCutsDirty = false;
	auto& Cuts = Stream->IslandCuts;
	Cuts.reset();
	for (const FClearing& Clearing : Clearings)
	{
		const double Pad = Clearing.bTreesAndRocksOnly && !Clearing.bLanding ? 0. : 420.;
		std::array<planet::Vec3d,4> Corners;
		for (int32 I=0; I<4; ++I)
		{
			const double X = I==1 || I==2 ? Clearing.Box.Max.X + Pad : Clearing.Box.Min.X - Pad;
			const double Y = I>=2 ? Clearing.Box.Max.Y + Pad : Clearing.Box.Min.Y - Pad;
			Corners[I] = PlanetUnreal::ToPlanetPosition(Clearing.Frame.TransformPosition(FVector(X,Y,0.)));
		}
		Cuts.add(Corners);
	}
	const auto Refresh = [this](const auto& Chunks)
	{
		for (const auto& Pair : Chunks)
		{
			if (auto* Chunk = Pair.Value.Get())
			{
				if (auto* Ground = Cast<UMaterialInstanceDynamic>(Chunk->GetMaterial(0)))
				{
					BindIslandCuts(Pair.Key, Ground);
				}
			}
		}
	};
	Refresh(ShownChunks);
	Refresh(ReadyChunks);
}

void APlanetActor::BindIslandCuts(uint64 Key, UMaterialInstanceDynamic* Ground)
{
	const auto Crop = Stream->IslandCuts.raster(planet::unpackNodeId(Key),Model->radiusM());
	if (Crop.side==0)
	{
		Ground->SetVectorParameterValue(TEXT("PelagosCut30"), FLinearColor(-30.f,0.f,0.f,1.f));
		return;
	}
	UTexture2D* Mask = UTexture2D::CreateTransient(Crop.side,Crop.side,PF_G8);
	if (!Mask)
	{
		// Never shade a pad with a missing clearance mask.
		Ground->SetVectorParameterValue(TEXT("PelagosCut30"), FLinearColor(-31.f,0.f,0.f,1.f));
		return;
	}
	Mask->SRGB = false;
	Mask->CompressionSettings = TC_Masks;
	Mask->Filter = TF_Bilinear;
	Mask->AddressX = Mask->AddressY = TA_Clamp;
	Mask->NeverStream = true;
	FByteBulkData& Bulk = Mask->GetPlatformData()->Mips[0].BulkData;
	void* Dest = Bulk.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Dest,Crop.pixels.data(),Crop.pixels.size());
	Bulk.Unlock();
	Mask->UpdateResource();
	Ground->SetTextureParameterValue(TEXT("MeadowLive"), Mask);
	Ground->SetVectorParameterValue(TEXT("PelagosCut30"), FLinearColor(Crop.x,Crop.y,Crop.scale,1.f));
}

void APlanetActor::PrimeTerrain(const planet::Vec3d& CameraPlanetM)
{
	// Do not move an active camera or start scatter against a temporary
	// player controller. The first UpdateFor will collect the same jobs.
	if (!Model || !Stream || bHasCamera || !WantedChunks.IsEmpty()
		|| planet::length(CameraPlanetM) < 1.) { return; }
	const double SurfaceH = Model->heightAt(planet::normalized(CameraPlanetM));
	// (-EarlyLand: called before the places are peopled, and with all the view may need. Sixteen tiles were made in the eight seconds that takes, of 540; the workers stood idle, and the first wood
	// waited half a minute behind the land. Until seen.)
	static const bool bEarly = FParse::Param(FCommandLine::Get(), TEXT("EarlyLand"));
	if (bEarly) { StreamEyeM = CameraPlanetM; }
	UpdateTerrain(CameraPlanetM, (VisualConfig.bHasWater && !bBare) ? FMath::Max(SurfaceH, 0.) : SurfaceH);
	// A first frame can be several seconds away. Keep the workers busy
	// while the player spawns, then use the normal four-job flight budget.
	PumpTerrainQueue(bEarly ? 320 : 16);
	if (bEarly) { UE_LOG(LogTemp, Display, TEXT("[land] %d tiles handed out before the first picture, %d more to come"), PendingChunks.Num(), ChunkLaunchQueue.Num()); }
}

// -FlightTiles: the land under a fast ship. Jobs were handed out once in a picture and the workers stood idle until the next; a tile waited for the sixteen of its group; what was due was
// reckoned a quarter of a second ahead; and what lay behind was never put together again. In the lab (Tools/planet_lab/more/low_flight.cpp, 200 m/s) 87 % of the ground within 2 km was coarser than
// due, half of it four times. This is chunked LOD with foresight (Ulrich): the tiles stay as they are, only what is asked for, in which order and by whom is new. Until seen in the game.
constexpr double FlightAimS = 2.; // (of 1 to 3 s the best in the lab, straight and weaving, at 200 and 600 m/s; the time a tile really takes was worse)

// What grows at one's feet, or where the ship will stand, before the woods in the distance. (Not seen in the game yet.)
// (-StonesEarly: rocks, bushes and small trees of the open country, all that is seen from 400 m, are made on the way down beside the land. Their jobs lay in the queue below all land unless they were nearer than
// 60 m to the ship, one at a time in turn with fifty kinds of herbs: Kharis was bare from 50 m up. Until seen.)
static bool StonesEarly() { static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("StonesEarly")); return bOn; }
constexpr double StonesFromM = 400., StonesWithinM = 600.;
static bool FeetFirst() { static const bool bOn = PlanetUnreal::Bundled(TEXT("FeetFirst")); return bOn; }
static bool GroundFirst() { static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("GroundFirst")); return bOn; }
// (default since a take-off from Valehaven was seen, way back -PriorSteadyWoods: hands that no land needs all plant, several cells each in a long picture; at Valehaven one of four did, one cell a picture, and the woods took 45 s when the land was done. On foot trees are
// made while the land still comes and wait beside the queue for their ground: behind the land the first one stood 65 s after the start. And as long as the picture is dark nothing is held back.)
static bool SteadyWoods() { static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorSteadyWoods")) && PlanetUnreal::Bundled(TEXT("FlightWoods")); return bOn; }
static bool PictureIsDark(const UWorld* World)
{
	const APlayerController* Who = World ? World->GetFirstPlayerController() : nullptr;
	return Who && Who->PlayerCameraManager && Who->PlayerCameraManager->bEnableFading && Who->PlayerCameraManager->FadeAmount > .99f;
}
constexpr double FeetM = 75.;
// The turn of a cell of small plants on foot, as a distance: the first ten metres all round before anything else, then what lies along the way of the next three seconds or before the eyes, and last what is left
// behind. By plain distance a runner's hands planted as much behind as ahead, and the ground was bare before the feet. (-PriorFeetOrder: by distance alone.)
static bool FeetOrder(const double SeenFromM, const double SpeedMps) { static const bool bOn = !FParse::Param(FCommandLine::Get(), TEXT("PriorFeetOrder")); return bOn && SeenFromM < 30. && SpeedMps < 15.; }
static double FeetTurn(const planet::Vec3d& OffsetM, const planet::Vec3d& EyeM, const planet::Vec3d& VelocityMps, const FVector& Look)
{
	const planet::Vec3d Up = planet::normalized(EyeM), Flat = OffsetM - Up * planet::dot(OffsetM, Up);
	const double Away = planet::length(Flat);
	if (Away < 10.) { return Away; }
	planet::Vec3d Way = VelocityMps - Up * planet::dot(VelocityMps, Up);
	const double Speed = planet::length(Way), Reach = Speed > 1. ? 3. * Speed : 0.;
	if (Reach == 0.) { Way = planet::Vec3d(Look.X, -Look.Y, Look.Z); Way = Way - Up * planet::dot(Way, Up); }
	const double Long = planet::length(Way);
	if (Long < .01) { return Away; }
	const double Ahead = planet::dot(Flat, Way) / Long, Along = FMath::Clamp(Ahead, 0., Reach);
	return (planet::length(Flat - Way * (Along / Long)) + .5 * Along) * (Ahead > .3 * Away ? 1. : Ahead > -.3 * Away ? 1.5 : 2.2);
}

void APlanetActor::UpdateFor(const planet::Vec3d& CameraPlanetM, const planet::Vec3d* ArrivalM,
	const planet::Vec3d& VelocityMps)
{
	check(Model);
	if (Stream && Stream->bIslandCanopy && Stream->bIslandCutsDirty) { RefreshIslandCuts(); }
	// Over water the sea surface is the ground the camera's height is measured from.
	const double SurfaceH = Model->heightAt(planet::normalized(CameraPlanetM));
	const double GroundHeightM = (VisualConfig.bHasWater && !bBare) ? FMath::Max(SurfaceH, 0.0) : SurfaceH;
	const double AltitudeM = planet::length(CameraPlanetM) - (Model->radiusM() + GroundHeightM);
	SeenFromM = AltitudeM;
	StreamEyeM = CameraPlanetM;
	if (const APlayerController* Eyes = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr; Eyes && Eyes->PlayerCameraManager) { StreamLook = Eyes->PlayerCameraManager->GetCameraRotation().Vector(); }
	EyeSpeedMps = planet::length(VelocityMps); EyeVelocityMps = VelocityMps;
	if (planet::length(CameraPlanetM - EyeWasM) > FMath::Max(3000., 3. * EyeSpeedMps * double(FApp::GetDeltaTime()))) { LeptAt = FPlatformTime::Seconds(); }
	EyeWasM = CameraPlanetM;
	if (FlightTiles() && Model->nature() && !ArrivalM && EyeSpeedMps > 30. && AltitudeM > 5.) { Stream->FlyingUntil = FPlatformTime::Seconds() + 6.; } // (and a while longer, for what is still missing where it stopped)
	Stream->bFlying = !ArrivalM && FPlatformTime::Seconds() < Stream->FlyingUntil;
	LookOut(AltitudeM);
	FLumenGround::Update(*this, Root, Stream, CameraPlanetM, AltitudeM, EyeSpeedMps);
	UpdateSeaMaterialForAltitude(AltitudeM, CameraPlanetM);
	static const bool bStillBreeze = FParse::Param(FCommandLine::Get(), TEXT("StillBreeze")); // for comparison
	if (AltitudeM < 450. && !Understory.IsEmpty() && !bStillBreeze) { UpdateUnderstory(CameraPlanetM); }

	const double T0 = FPlatformTime::Seconds();
	if (FeetFirst() && Model->nature())
	{
		planet::ArrivalView Stands;
		if (AltitudeM > 2. && AltitudeM < 900. && planet::foreseenLanding(CameraPlanetM, VelocityMps, AltitudeM, Model->radiusM(),
			[this](const planet::Vec3d& D) { const double H = Model->heightAt(D); return VisualConfig.bHasWater && !bBare ? FMath::Max(0., H) : H; }, Stands))
		{
			// (It holds still until the ship really turns elsewhere, or every moment would ask for other cells.)
			const planet::Vec3d At = planet::normalized(Stands.positionM);
			if (!TouchDown.IsSet() || planet::length(At - *TouchDown) * Model->radiusM() > 12.) { TouchDown = At; }
		}
		else if (TouchDown.IsSet() && (AltitudeM > 900. || planet::length(planet::normalized(CameraPlanetM) - *TouchDown) * Model->radiusM() > 150.)) { TouchDown.Reset(); }
	}
	// Select before upload so a teleport cannot register a finished HISM batch
	// for the old view. Keep retiring departures even after the eye stops.
	UpdateLayers(CameraPlanetM, GroundHeightM);
	if (CellRetirements.count() > 0)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceRetireCover);
		CellRetirements.drain(GFrameCounter, bVistaFastUpload,
			[this](int32 Index, uint64 Key) { return Layers[Index].Wanted.Contains(Key); },
			[this](int32 Index, uint64 Key) { RemoveCell(Layers[Index], Index, Key); });
	}
	const double T1 = FPlatformTime::Seconds();
	ShowFinishedWork();
	if (bDirtyMeadow && MeadowLive) { UpdateMeadowResidency(CameraPlanetM); }
	const double T2 = FPlatformTime::Seconds();
	const int64 UploadUs = static_cast<int64>((T2 - T1) * 1.0e6);
	LoadCosts::Us[LoadCosts::Uploads] += UploadUs;
	LoadCosts::Us[LoadCosts::WorstUpload] = FMath::Max(LoadCosts::Us[LoadCosts::WorstUpload].load(), UploadUs);
	UpdateTerrain(CameraPlanetM, GroundHeightM, ArrivalM, VelocityMps);
	SeatDueWoods();
	LetLateTreesIn();
	const double T3 = FPlatformTime::Seconds();
	PumpBackgroundQueues();
	RaiseRocks();
	// The unbounded photographic reference needs a complete silhouette
	// for its occlusion pass. Live fields only need local, visible ground.
	const bool bFieldCurrent = !FieldMode || (!ShownChunks.IsEmpty()
		&& (FieldMode != 4 || WantedChunks.IsEmpty()) && StreamField());
	const double T4 = FPlatformTime::Seconds();
	const double TotalMs = (T4 - T0) * 1000.0;
	const FVector CostsMs = FVector(T2 - T1, T3 - T2, (T1 - T0) + (T4 - T3)) * 1000.0;
	if (TotalMs > 15.0 && !bVistaFastUpload)
	{
		UE_LOG(LogTemp, Warning, TEXT("[planet-perf] UpdateFor %.1f ms (show=%.1f terrain=%.1f layers=%.1f arch=%d chunks=%d clearings=%d)"),
			TotalMs, CostsMs.X, CostsMs.Y, CostsMs.Z,
			static_cast<int32>(VisualConfig.Archetype), ShownChunks.Num(), Clearings.Num());
	}
	WorstMs = WorstMs.ComponentMax(CostsMs);
	bHasCamera = true;
	static const bool bTraceTerrain = FParse::Param(FCommandLine::Get(), TEXT("TraceFlightGround"));
	if (bTraceTerrain) { TraceTerrainCoverage(CameraPlanetM, AltitudeM); }

	if (bVistaFrustumActive)
	{
		// In -VistaFast frustum mode, wait only on desired in-frustum patches and layer cells
		// (ignoring discarded out-of-frustum background tasks from an earlier camera angle).
		bUpToDate = bFieldCurrent && !ShownChunks.IsEmpty()
			&& !bVistaTerrainHintDirty && !bVistaLayerHintDirty
			&& WantedChunks.IsEmpty() && ReadyChunks.IsEmpty() && ChunkLaunchQueue.IsEmpty();
		for (const FLayer& Layer : Layers)
		{
			if (!Layer.LaunchQueue.IsEmpty())
			{
				bUpToDate = false;
				break;
			}
			for (const uint64 Key : Layer.Pending)
			{
				if (Layer.Wanted.Contains(Key))
				{
					bUpToDate = false;
					break;
				}
			}
			if (!bUpToDate)
			{
				break;
			}
			for (const uint64 Key : Layer.Wanted)
			{
				if (!Layer.Cells.Contains(Key))
				{
					bUpToDate = false;
					break;
				}
			}
			if (!bUpToDate)
			{
				break;
			}
		}
	}
	else
	{
		// Only report settled once at least one terrain patch is shown, ZERO terrain patches are
		// pending/queued/ready to swap, and EVERY wanted foliage/grass/cover cell is populated!
		bUpToDate = bFieldCurrent && !ShownChunks.IsEmpty()
			&& WantedChunks.IsEmpty() && ReadyChunks.IsEmpty()
			&& PendingChunks.IsEmpty() && ChunkLaunchQueue.IsEmpty() && DraftChunks.IsEmpty() && SharpeningChunks.IsEmpty();
		for (const FLayer& Layer : Layers)
		{
			if (!bUpToDate)
			{
				break;
			}
			if (!Layer.Pending.IsEmpty() || !Layer.LaunchQueue.IsEmpty())
			{
				bUpToDate = false;
				break;
			}
			for (const uint64 Key : Layer.Wanted)
			{
				if (!Layer.Cells.Contains(Key))
				{
					bUpToDate = false;
					break;
				}
			}
		}
	}
}

// One tile, then the next worker's turn: other work of the same rank comes in between.
void APlanetActor::RunLand(const TSharedPtr<FPlanetStream, ESPMode::ThreadSafe>& Shared)
{
	UE::Tasks::Launch(UE_SOURCE_LOCATION, [Shared]()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceBuildPlanetChunk);
		FPlanetStream::FLandOrder Order;
		{
			FScopeLock Lock(&Shared->LandLock);
			if (Shared->LandNext.IsEmpty() || Shared->LandRunners > Shared->LandMost) { --Shared->LandRunners; return; }
			Order = Shared->LandNext[0];
			Shared->LandNext.RemoveAt(0, EAllowShrinking::No);
		}
		const int64 Began = LoadCosts::Now(), CoreFrom = LoadCosts::CoreNow();
		LoadCosts::Us[LoadCosts::Queued] += Began - Order.Asked;
		FPlanetPatch Patch;
		Patch.Key = planet::packNodeId(Order.Leaf);
		Patch.bAtOnce = Order.bNear;
		Patch.bPassing = true;
		++LoadCosts::Patches;
		BuildPatch(*Shared->Model, Shared->BiomeRegistry.Get(), Shared->bBuildWater, Order.Leaf, Shared->bFieldSurface, Shared->bIslandCanopy, Patch);
		LoadCosts::Us[LoadCosts::Core] += LoadCosts::CoreNow() - CoreFrom;
		Patch.MadeUs = LoadCosts::Now();
		WoodTimes::LandUs += Patch.MadeUs - Began;
		Shared->TileS = FMath::Lerp(Shared->TileS.load(), float((Patch.MadeUs - Began) * 1.e-6), .05f);
		Shared->Patches.Enqueue(MoveTemp(Patch));
		RunLand(Shared);
	}, UE::Tasks::ETaskPriority::BackgroundHigh);
}

void APlanetActor::PumpLand(const int32 Hands)
{
	// (As much as they get done until the next picture, and one each beyond that.)
	const int32 Ready = FMath::Clamp(FMath::CeilToInt32(Hands * (FApp::GetDeltaTime() / FMath::Max(.01f, Stream->TileS.load()) + 1.)), 2, 24);
	int32 Start = 0;
	{
		FScopeLock Lock(&Stream->LandLock);
		while (Stream->LandNext.Num() < Ready && !ChunkLaunchQueue.IsEmpty())
		{
			const planet::NodeId Leaf = ChunkLaunchQueue.Pop(EAllowShrinking::No);
			const uint64 Key = planet::packNodeId(Leaf);
			if (!WantedChunks.Contains(Key) || ShownChunks.Contains(Key) || ReadyChunks.Contains(Key) || PendingChunks.Contains(Key)) { continue; }
			PendingChunks.Add(Key);
			Stream->LandNext.Add({Leaf, LoadCosts::Now(), FromEyeM(Leaf) < 260.});
		}
		Stream->LandMost = Hands;
		Start = FMath::Clamp(FMath::Min(Hands, Stream->LandNext.Num()) - Stream->LandRunners, 0, Hands);
		Stream->LandRunners += Start;
	}
	for (int32 K = 0; K < Start; ++K) { RunLand(Stream); }
}

// What nobody has begun goes back: the new plan asks for it again if it is still due.
void APlanetActor::TakeBackLand()
{
	if (!Stream) { return; }
	FScopeLock Lock(&Stream->LandLock);
	for (const FPlanetStream::FLandOrder& Order : Stream->LandNext) { PendingChunks.Remove(planet::packNodeId(Order.Leaf)); }
	Stream->LandNext.Reset();
}

void APlanetActor::PumpTerrainQueue(const int32 MaxInFlightChunks)
{
	// Keep the terrain queue bounded so obsolete work drains quickly on
	// retarget. The builders run as BackgroundHigh, before all other background
	// work. The unpacking of meshes and textures is therefore kept off those
	// workers: TaskGraph.TaskPriorities.IoDispatcherAsyncTasks in DefaultEngine.ini.
	while (PendingChunks.Num() < MaxInFlightChunks && !ChunkLaunchQueue.IsEmpty())
	{
		const planet::NodeId Leaf = ChunkLaunchQueue.Pop(EAllowShrinking::No);
		const uint64 Key = planet::packNodeId(Leaf);
		if (!WantedChunks.Contains(Key) || ShownChunks.Contains(Key) || ReadyChunks.Contains(Key) || PendingChunks.Contains(Key))
		{
			continue;
		}
		PendingChunks.Add(Key);
		// Land goes before everything else done in the background: at the lowest priority it stood behind the cloud map of
		// a world just entered, for twenty seconds. How many of these run at once is limited where they are handed out.
		const auto Priority = UE::Tasks::ETaskPriority::BackgroundHigh;
		UE::Tasks::Launch(UE_SOURCE_LOCATION, [Shared = Stream, Leaf, Key, Asked = LoadCosts::Now(), bNear = FromEyeM(Leaf) < 260., bStep = StepChunks.Contains(Key)]()
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceBuildPlanetChunk);
			LoadCosts::Us[LoadCosts::Queued] += LoadCosts::Now() - Asked;
			const int64 CoreFrom = LoadCosts::CoreNow(), Began = LoadCosts::Now();
			FPlanetPatch Patch;
			Patch.Key = Key;
			Patch.bAtOnce = bNear && !bStep;
			Patch.bPassing = bStep;
			++LoadCosts::Patches;
			BuildPatch(*Shared->Model, Shared->BiomeRegistry.Get(), Shared->bBuildWater, Leaf, Shared->bFieldSurface, Shared->bIslandCanopy, Patch);
			LoadCosts::Us[LoadCosts::Core] += LoadCosts::CoreNow() - CoreFrom;
			Patch.MadeUs = LoadCosts::Now();
			WoodTimes::LandUs += Patch.MadeUs - Began;
			Shared->Patches.Enqueue(MoveTemp(Patch));
		}, Priority);
	}

}

void APlanetActor::TellScans(const TCHAR* Where) { CountryGround::TellScans(Where); }

// From the eye to the nearest edge of a patch, about.
double APlanetActor::FromEyeM(const planet::NodeId& Leaf) const
{
	const double Far = planet::length(planet::nodeCenterDirection(Leaf) * planet::length(StreamEyeM) - StreamEyeM);
	return FMath::Max(0., Far - .6 * planet::nodeEdgeLengthM(Leaf, Model->radiusM()));
}

// Patches that came coarse, in their mesh or only in their pictures, are made whole: meshes first, what lies before the camera
// before what lies behind it, and the nearest first.
void APlanetActor::SharpenPatches(const int32 Hands, const bool bSeenOnly)
{
	while (SharpeningChunks.Num() < Hands)
	{
		uint64 Best = 0;
		double Finest = -1.e30;
		for (auto It = DraftChunks.CreateIterator(); It; ++It)
		{
			if (!ShownChunks.Contains(*It) && !ReadyChunks.Contains(*It)) { CoarseChunks.Remove(*It); CoarseSince.Remove(*It); It.RemoveCurrent(); continue; } // (gone again)
			if (SharpeningChunks.Contains(*It) || StepChunks.Contains(*It) || (LightSteps() && !WantedChunks.IsEmpty() && !WantedChunks.Contains(*It))) { continue; } // (what is to go is not made finer)
			const planet::NodeId Leaf = planet::unpackNodeId(*It);
			const int32 Rank = SightRank(Leaf, StreamEyeM, StreamLook);
			if (bSeenOnly && Rank > 0) { continue; }
			const double First = 2.e7 * (2 - Rank) + (CoarseChunks.Contains(*It) ? 1.e7 : 0.) - FromEyeM(Leaf);
			if (First > Finest) { Finest = First; Best = *It; }
		}
		if (Finest < -1.e29) { return; }
		SharpeningChunks.Add(Best);
		UE::Tasks::Launch(UE_SOURCE_LOCATION, [Shared = Stream, Key = Best, bWhole = CoarseChunks.Contains(Best)]()
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceSharpenPlanetChunk);
			const int64 CoreFrom = LoadCosts::CoreNow(), Began = LoadCosts::Now();
			FPlanetPatch Patch;
			Patch.Key = Key;
			Patch.bWhole = bWhole;
			Patch.bPictures = !bWhole;
			if (bWhole) { BuildPatch(*Shared->Model, Shared->BiomeRegistry.Get(), Shared->bBuildWater, planet::unpackNodeId(Key), Shared->bFieldSurface, Shared->bIslandCanopy, Patch); }
			else { BuildPatch(*Shared->Model, nullptr, false, planet::unpackNodeId(Key), false, false, Patch); }
			LoadCosts::Us[LoadCosts::Core] += LoadCosts::CoreNow() - CoreFrom;
			Patch.MadeUs = LoadCosts::Now();
			WoodTimes::LandUs += Patch.MadeUs - Began;
			Shared->Patches.Enqueue(MoveTemp(Patch));
		}, UE::Tasks::ETaskPriority::BackgroundLow);
	}
}

// (-FineRelief) Only while no land and no tree in view is due: of the tiles in view the one that gains most, by how large it is in the picture and how steep. Flat ones stay as they are for good. Steep ones within a mile
// get a third step in the end. In flight a tile ahead is soon exchanged for finer ones, so there one hand is enough. What was made is kept a while: who turns round or flies back finds it.
static bool GainsFineRelief(const float Steep) { return Steep >= .10f; }
void APlanetActor::RefineRelief()
{
	if (!Stream || !Model || !Model->nature() || FPlatformTime::Seconds() < Stream->FineLookAt) { return; }
	const auto Wait = [this](const TCHAR* For) { Stream->FineWaits = For; };
	// (All that is wanted round about took over a minute on eight threads, all of what is seen half a minute. So one hand begins when only land and trees behind one's back are still due.)
	const auto Seen = [this](const uint64 Key) { return SightRank(planet::unpackNodeId(Key), StreamEyeM, StreamLook) <= 0; };
	// (It also waited for every picture of the first step, those behind one's back with them: in l61finear_1 not one tile was made in 94 seconds. Those in view are among the drafts below.)
	const bool bTreesDue = !Layers.IsEmpty() && !Layers[0].LaunchQueue.IsEmpty();
	if ((!ChunkLaunchQueue.IsEmpty() && Seen(planet::packNodeId(ChunkLaunchQueue.Last()))) || (bTreesDue && Seen(planet::packNodeId(Layers[0].LaunchQueue.Last())))) { Wait(TEXT("land or trees in view")); return; }
	for (const uint64 Key : DraftChunks) { if (Seen(Key)) { Wait(TEXT("first pictures in view")); return; } }
	for (const uint64 Key : PendingChunks) { if (Seen(Key)) { Wait(TEXT("land in view at work")); return; } }
	const int32 Hands = Stream->bFlying || bTreesDue || !ChunkLaunchQueue.IsEmpty() || !PendingChunks.IsEmpty() || !DraftChunks.IsEmpty() || !SharpeningChunks.IsEmpty() ? 1 : 3;
	Wait(TEXT("nothing"));
	while (RefiningChunks.Num() < Hands)
	{
		uint64 Best = 0;
		int32 Size = 0;
		double Most = 0.;
		for (const auto& One : ShownChunks)
		{
			const FSlimLand* Land = Stream->Slims.Find(One.Key);
			if (!Land || !GainsFineRelief(Land->Steep) || RefiningChunks.Contains(One.Key) || StepChunks.Contains(One.Key) || (!WantedChunks.IsEmpty() && !WantedChunks.Contains(One.Key))) { continue; }
			const int32 Has = FineChunks.FindRef(One.Key);
			const planet::NodeId Leaf = planet::unpackNodeId(One.Key);
			const double Off = FromEyeM(Leaf), Edge = planet::nodeEdgeLengthM(Leaf, Model->radiusM());
			// (Tiles under a kilometre have 64 points to a side at first, greater ones 128. A picture of 256 costs four times one of 128, so all of those come first.)
			const int32 Next = Has == 0 && Edge < 790. ? 128 : 256;
			if (Off > FineReliefM() || Has >= 256 || (Next == 256 && ((Edge < 790. && (Off > 1500. || Land->Steep < .25f)) || Stream->bFlying)) || SightRank(Leaf, StreamEyeM, StreamLook) > 0) { continue; }
			const double Gain = (Next == 128 ? 1000. : 1.) * Land->Steep * Edge / (Off + .5 * Edge);
			if (Gain > Most) { Most = Gain; Best = One.Key; Size = Next; }
		}
		if (Best == 0) { Stream->FineLookAt = FPlatformTime::Seconds() + .25; return; }
		RefiningChunks.Add(Best);
		if (const FFineKept* Kept = Stream->FineKept.Find(Best); Kept && Kept->Size >= Size)
		{
			FPlanetPatch Again;
			Again.Key = Best; Again.bPictures = Again.bFine = true;
			Again.DetailSize = Kept->Size; Again.DetailMips = Kept->Detail; Again.ErosionMips = Kept->Erosion;
			Stream->Patches.Enqueue(MoveTemp(Again));
			continue;
		}
		UE::Tasks::Launch(UE_SOURCE_LOCATION, [Shared = Stream, Key = Best, Size, Slim = Stream->Slims[Best].Mesh]()
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceRefineRelief);
			const int64 CoreFrom = LoadCosts::CoreNow();
			FPlanetPatch Patch;
			Patch.Key = Key;
			Patch.bPictures = Patch.bFine = true;
			// (Only light and shade: the mesh is not made again, nor the colours. Nearly all that is left is asking the land for its height, 17 thousand times.)
			const planet::NodeId Node = planet::unpackNodeId(Key);
			planet::ChunkDetail Detail;
			planet::buildChunkDetail(*Shared->Model, Node, Size, Detail, Slim.Get(), true);
			PackSurfaceMaps(Detail, Patch);
			LoadCosts::Us[LoadCosts::Core] += LoadCosts::CoreNow() - CoreFrom;
			Patch.MadeUs = LoadCosts::Now();
			Shared->Patches.Enqueue(MoveTemp(Patch));
		}, UE::Tasks::ETaskPriority::BackgroundLow);
	}
}

// How far it has come, and what it holds.
void APlanetActor::TellFine() const
{
	if (!Stream || !Model) { return; }
	int32 Gain = 0, Fine = 0, Four = 0; double Held = 0., Kept = 0.;
	for (const auto& One : ShownChunks)
	{
		const FSlimLand* Land = Stream->Slims.Find(One.Key);
		const planet::NodeId Leaf = planet::unpackNodeId(One.Key);
		if (!Land || !GainsFineRelief(Land->Steep) || FromEyeM(Leaf) > FineReliefM() || SightRank(Leaf, StreamEyeM, StreamLook) > 0) { continue; }
		const int32 Has = FineChunks.FindRef(One.Key);
		++Gain; Fine += Has >= 128; Four += Has >= 256;
	}
	for (const auto& One : FineChunks) { Held += FMath::Square(double(One.Value)) * 4. * 4. / 3. * 2. / 1048576.; }
	for (const auto& One : Stream->FineKept) { Kept += One.Value.Bytes() / 1048576.; }
	UE_LOG(LogTemp, Display, TEXT("[fine] steep tiles in view %d, finer %d, of them with 256 points %d; at work %d; on the card %d tiles, about %.0f MB; kept for later %d, %.0f MB; land for them %d; waits for %s, drafts %d, pictures at work %d"), Gain, Fine, Four, RefiningChunks.Num(), FineChunks.Num(), Held,
		Stream->FineKept.Num(), Kept, Stream->Slims.Num(), Stream->FineWaits, DraftChunks.Num(), SharpeningChunks.Num());
}

// -NearList: every mesh of the land within 30 m of the eye, how many, how near, how large against its scan, its triangles and the width of its picture.
// So nobody has to guess from a film which plant or stone it is that looks poor.
static void SayWhatIsNear(const AActor& Planet, const FVector& Eye)
{
	struct FNear { int32 Count = 0; double Nearest = 1.e9, Sizes = 0.; int32 Triangles = 0, Picture = 0; };
	TMap<FString, FNear> Found;
	TInlineComponentArray<UInstancedStaticMeshComponent*> Parts(&Planet);
	for (const UInstancedStaticMeshComponent* Part : Parts)
	{
		const UStaticMesh* Mesh = Part ? Part->GetStaticMesh().Get() : nullptr;
		if (!Mesh || !Part->IsVisible() || Part->Bounds.ComputeSquaredDistanceFromBoxToPoint(Eye) > FMath::Square(3000.)) { continue; }
		FNear* Of = nullptr;
		for (int32 I = 0; I < Part->GetInstanceCount(); ++I)
		{
			FTransform At;
			if (!Part->GetInstanceTransform(I, At, true) || At.GetScale3D().X < .01) { continue; }
			const double Away = FVector::Dist(At.GetLocation(), Eye);
			if (Away > 3000.) { continue; }
			if (!Of)
			{
				Of = &Found.FindOrAdd(Mesh->GetName());
				Of->Triangles = Mesh->GetNumNaniteTriangles();
				if (const UMaterialInterface* Look = Part->GetMaterial(0))
				{
					for (const TCHAR* Name : {TEXT("BaseColorMap"), TEXT("Colour"), TEXT("Albedo")})
					{
						UTexture* Picture = nullptr;
						if (Look->GetTextureParameterValue(FName(Name), Picture) && Picture) { Of->Picture = FMath::RoundToInt32(Picture->GetSurfaceWidth()); break; }
					}
				}
			}
			++Of->Count; Of->Nearest = FMath::Min(Of->Nearest, Away); Of->Sizes += At.GetScale3D().Z;
		}
	}
	Found.ValueSort([](const FNear& A, const FNear& B) { return A.Nearest < B.Nearest; });
	UE_LOG(LogTemp, Display, TEXT("[near] %d kinds of mesh within 30 m"), Found.Num());
	for (const TPair<FString, FNear>& One : Found)
	{
		UE_LOG(LogTemp, Display, TEXT("[near] %s: %d, nearest %.1f m, size %.2f, %d triangles, picture %d"), *One.Key, One.Value.Count, One.Value.Nearest * .01, One.Value.Sizes / One.Value.Count, One.Value.Triangles, One.Value.Picture);
	}
}

// What a scan's colour has to be multiplied by to look broken from the rock of this place. The means of the scans' own
// pictures were measured from their files; a share of the scan's own hue is left, more on the living worlds with their lichen.
static FVector3f OwnColour(const FString& Mesh)
{
	if (Mesh.Contains(TEXT("SM_namaqualand"))) // (Namaqualand's stones: means of their pictures)
	{
		struct FMean { const TCHAR* Key; FVector3f Value; };
		static const FMean Of[] = {{TEXT("boulder_02"), {.136f, .078f, .041f}}, {TEXT("boulder_03"), {.153f, .087f, .039f}}, {TEXT("boulder_04"), {.174f, .091f, .041f}}, {TEXT("boulder_05"), {.371f, .258f, .147f}},
			{TEXT("boulder_06"), {.178f, .093f, .042f}}, {TEXT("rocks_01"), {.258f, .162f, .087f}}, {TEXT("rocks_02"), {.352f, .220f, .144f}}, {TEXT("stones_01"), {.246f, .171f, .109f}}};
		for (const auto& One : Of) { if (Mesh.Contains(One.Key)) { return One.Value; } }
	}
	return !Mesh.Contains(TEXT("DesertWestern")) ? FVector3f(.140f, .115f, .068f) : Mesh.Contains(TEXT("RockMedium")) || Mesh.Contains(TEXT("RockSmall"))
		|| Mesh.Contains(TEXT("WesternRockLarge")) ? FVector3f(.137f, .045f, .021f) : FVector3f(.225f, .102f, .061f);
}
static FLinearColor BedrockTint(const FString& Mesh, const FVector3f& Bedrock)
{
	const bool bDesert = Mesh.Contains(TEXT("DesertWestern")) || Mesh.Contains(TEXT("SM_namaqualand"));
	const FVector3f Own = OwnColour(Mesh);
	const float Share = bDesert ? .9f : .6f;
	const auto Of = [&](const float To, const float From) { return FMath::Lerp(1.f, FMath::Clamp(To / From, .2f, 7.f), Share); };
	return FLinearColor(Of(Bedrock.X, Own.X), Of(Bedrock.Y, Own.Y), Of(Bedrock.Z, Own.Z), 1.f);
}

void APlanetActor::ShowTrueLeaves(UStaticMeshComponent& On)
{
	static const bool bAsked = FParse::Param(FCommandLine::Get(), TEXT("TrueLeaves"));
	if (!bAsked || !GetPathNameSafe(On.GetStaticMesh()).StartsWith(WildFolder)) { return; }
	for (int32 Slot = 0; Slot < On.GetNumMaterials(); ++Slot)
	{
		UMaterialInterface* Plain = On.GetMaterial(Slot);
		float Now = 0.f;
		if (!Plain || !Plain->GetScalarParameterValue(FName(TEXT("LeafTrue")), Now) || Now > 0.f) { continue; }
		TObjectPtr<UMaterialInstanceDynamic>& Made = TrueLeaves.FindOrAdd(Plain);
		if (!Made)
		{
			Made = UMaterialInstanceDynamic::Create(Plain, this);
			Made->SetScalarParameterValue(TEXT("LeafTrue"), 1.f);
			UE_LOG(LogTemp, Display, TEXT("[planet] measured leaf colours on %s"), *Plain->GetName());
		}
		On.SetMaterial(Slot, Made);
	}
}

// The scan's own pictures in the open country's rock skin (country_rock.hlsl), which lays dust, moss, snow and rain on them.
// Null where that skin is not installed or the scan's material is of another make.
static UMaterialInstanceDynamic* DressRock(UMaterialInterface* Scan, const FVector& Up, const FVector3f& Floor, const float Mossy, const float Snowy, const bool bDesert, UObject* Owner)
{
	static UMaterialInterface* const Skin = []() -> UMaterialInterface*
	{
		UMaterialInterface* Found = !FParse::Param(FCommandLine::Get(), TEXT("RockSkin")) ? nullptr
			: LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_Rock_Country.M_Rock_Country"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (Found) { Found->AddToRoot(); }
		UE_LOG(LogTemp, Display, TEXT("[rock-skin] %s"), Found ? TEXT("dust, moss and snow lie on the stones") : TEXT("off: the scans stay bare"));
		if (!Found && FParse::Param(FCommandLine::Get(), TEXT("RockSkin"))) { UE_LOG(LogTemp, Error, TEXT("[nature] rock skin MISSING: the scans stay bare")); }
		return Found;
	}();
	if (!Skin) { return nullptr; }
	UTexture* Maps[3] = {};
	static const FName Names[3] = {TEXT("BaseColorMap"), TEXT("NormalMap"), TEXT("ORMMap")};
	for (int32 I = 0; I < 3; ++I) { if (!Scan->GetTextureParameterValue(Names[I], Maps[I]) || !Maps[I]) { return nullptr; } }
	UMaterialInstanceDynamic* Made = UMaterialInstanceDynamic::Create(Skin, Owner);
	for (int32 I = 0; I < 3; ++I) { Made->SetTextureParameterValue(Names[I], Maps[I]); }
	for (const TCHAR* Name : {TEXT("UVScale"), TEXT("RoughnessScale")})
	{
		float Value = 1.f;
		if (Scan->GetScalarParameterValue(FName(Name), Value)) { Made->SetScalarParameterValue(FName(Name), Value); }
	}
	Made->SetVectorParameterValue(TEXT("Up"), FLinearColor(FVector3f(Up).X, FVector3f(Up).Y, FVector3f(Up).Z, 0.f));
	Made->SetVectorParameterValue(TEXT("Dust"), FLinearColor(Floor.X, Floor.Y, Floor.Z, bDesert ? .75f : .22f));
	Made->SetVectorParameterValue(TEXT("Moss"), FLinearColor(.058f, .076f, .024f, Mossy));
	Made->SetScalarParameterValue(TEXT("SnowHere"), Snowy);
	return Made;
}

// How many land jobs and planting jobs may run at once: four and three on a small machine, more where cores lie idle.
static int32 IdleHands(const int32 Least, const int32 Of, const int32 Most)
{
	return FMath::Clamp(FPlatformMisc::NumberOfCoresIncludingHyperthreads() * Of / 8, Least, Most);
}

void APlanetActor::RaiseRocks()
{
	constexpr double Takes = 2.4;
	for (int32 Index = Rising.Num() - 1; Index >= 0; --Index)
	{
		const FRising& One = Rising[Index];
		const double Part = FMath::Clamp((FPlatformTime::Seconds() - One.Since) / Takes, 0., 1.);
		if (USceneComponent* Rocks = One.Rocks.Get()) { Rocks->SetRelativeLocation(One.HomeCm + One.UnderCm * FMath::Square(1. - Part)); }
		if (Part >= 1. || !One.Rocks.IsValid()) { Rising.RemoveAtSwap(Index); }
	}
}

#include "PlanetSeats.inl"
#include "PlanetLateWoods.inl"

void APlanetActor::PumpBackgroundQueues()
{
	// Every world draws its globe when the game begins, and all of them share the same hands. As long as land is missing where one
	// stands or is about to land, the others get one job at a time.
	static uint64 GroundWantedAt = 0;
	const bool bGlobe = Model && SeenFromM > .25 * Model->radiusM();
	if (!bGlobe && (!ChunkLaunchQueue.IsEmpty() || !PendingChunks.IsEmpty())) { GroundWantedAt = GFrameCounter; }
	const bool bGiveWay = bGlobe && GroundWantedAt != 0 && GFrameCounter <= GroundWantedAt + 2;
	// What is seen is finished, meshes and pictures, before anything hidden is begun.
	// In flight the woods need workers of their own (-FlightWoods). The land runs before everything else in the background and had more jobs than this machine has workers: as long as any land was
	// missing, and in flight some always is, no tree was planted at all (26 cells in 43 s where 436 were due). Now they share: half the workers for the trees while a wood nearer than three
	// kilometres lacks them, else a quarter. Where the land under the ship or two seconds ahead of it is still far too coarse, all but one go to the land.
	const bool bFlightWoods = FlightWoods() && Model && Model->nature() && SeenFromM > 60. && !bGlobe && !Layers.IsEmpty();
	bWoodsAhead = false;
	int32 TreeHands = 0, TreesAtWork = 0;
	const bool bSteadyWoods = SteadyWoods(), bDark = bSteadyWoods && !bGlobe && PictureIsDark(GetWorld());
	// (All threads of the machine but two are the engine's workers, and two of those are kept for each picture's own work: 4 of 8, 12 of 16, 20 of 24.)
	static const int32 Workers = []()
	{
		const int32 Hands = FMath::Max(2, FPlatformMisc::NumberOfWorkerThreadsToSpawn() - 2);
		UE_LOG(LogTemp, Display, TEXT("[planet] %d workers for land and plants on a machine of %d threads"), Hands, FPlatformMisc::NumberOfCoresIncludingHyperthreads());
		return Hands;
	}();
	if (bFlightWoods)
	{
		TreesAtWork = Layers[0].Pending.Num();
		for (const FPlanetCell& Waiting : Stream->Held) { TreesAtWork -= Waiting.Layer == 0; } // (made, and waiting for their ground: they keep no worker)
		if (!Layers[0].LaunchQueue.IsEmpty())
		{
			const planet::Vec3d Next = planet::nodeCenterDirection(Layers[0].LaunchQueue.Last());
			const bool bNear = planet::length(Next * planet::length(StreamEyeM) - StreamEyeM) < 3000. + .75 * Layers[0].CellEdgeM ||
				(Stream->Landing.IsSet() && planet::length(Next - planet::normalized(Stream->Landing->positionM)) * Model->radiusM() < 3000.);
			TreeHands = FMath::Max(1, Workers / (bNear ? 2 : 4));
			const auto Rough = [&](const planet::Vec3d& AtM)
			{
				const planet::Vec3d Under = planet::normalized(AtM);
				const int32 Lies = TerrainDepthAt(Under);
				return Lies == INDEX_NONE || planet::nodeEdgeLengthM(planet::nodeContaining(Under, Lies), Model->radiusM()) > 4. * FMath::Max(80., SeenFromM);
			};
			if (SeatedWoods())
			{
				// (A square that is looked at and nearer than two and a half kilometres takes all hands but one until it is made. No land has to come first for it.)
				const double Away = planet::length(Next * planet::length(StreamEyeM) - StreamEyeM);
				if (Away < 2500. && SightRank(Layers[0].LaunchQueue.Last(), StreamEyeM, StreamLook) <= 0) { TreeHands = FMath::Max(1, Workers - 1); }
				// (Except where the picture has holes: five seconds after a leap the sea was seen through land that had not come yet, and the trees had three of the four hands.)
				// (And where finished squares near by wait for their land: more trees farther off only make them wait longer.)
				bool bLandFirst = TreeHands > 1 && ViewLacksLand();
				for (int32 K = 0; TreeHands > 1 && !bLandFirst && K < Stream->Held.Num(); ++K)
				{
					const FPlanetCell& Of = Stream->Held[K];
					bLandFirst = Of.Layer == 0 && SightRank(planet::unpackNodeId(Of.Key), StreamEyeM, StreamLook) <= 0
						&& planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Of.Key)) * planet::length(StreamEyeM) - StreamEyeM) < 2000.;
				}
				if (bLandFirst) { TreeHands = 1; }
				// (In flight with the wood standing for three kilometres ahead there is time: every picture gave a fifth of itself to squares that nobody misses yet, and twice as many took over a tenth
				// of a second as without this. Then the share is halved, ShowFinishedWork.)
				bWoodsAhead = EyeSpeedMps > 30. && !bNear && !Stream->Held.ContainsByPredicate([&](const FPlanetCell& Of)
				{
					return Of.Layer == 0 && planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Of.Key)) * planet::length(StreamEyeM) - StreamEyeM) < 3000.;
				});
			}
			else if (Rough(StreamEyeM) || Rough(StreamEyeM + EyeVelocityMps * 2.)) { TreeHands = 1; }
			if (bSteadyWoods && ChunkLaunchQueue.IsEmpty() && PendingChunks.Num() < 2) { TreeHands = Workers * FMath::Clamp(FMath::RoundToInt32(FApp::GetDeltaTime() / .03), 1, 3); }
			static const bool bFlightCover = PlanetUnreal::Bundled(TEXT("FlightCover"));
			if (bFlightCover && TerrainDepthAt(StreamEyeM) == INDEX_NONE) { TreeHands = 0; } // (no land, no trees)
		}
	}
	static const bool bSeenLog = FString(FCommandLine::Get()).Contains(TEXT("-SeenLog="));
	if (bSeenLog) { TellWoodTimes(); }
	static double FineSaidAt = 0.;
	if (bSeenLog && FineReliefM() > 0. && FPlatformTime::Seconds() - FineSaidAt > 2.5) { FineSaidAt = FPlatformTime::Seconds(); TellFine(); }
	// (Where the workers' time for the land goes, in the last five seconds: for each tile made or made finer.)
	static double TilesSaidAt = 0.;
	if (bSeenLog && !bGlobe && Model && Model->nature() && FPlatformTime::Seconds() - TilesSaidAt > 5.)
	{
		static int64 Was[LoadCosts::Kinds] = {}, Made = 0;
		const double Over = FPlatformTime::Seconds() - TilesSaidAt;
		TilesSaidAt = FPlatformTime::Seconds();
		const int64 Now = LoadCosts::Patches.load(), New = FMath::Max<int64>(1, Now - Made);
		double Each[LoadCosts::Kinds];
		for (int32 K = 0; K < LoadCosts::Kinds; ++K) { const int64 Us = LoadCosts::Us[K].load(); Each[K] = (Us - Was[K]) * .001 / New; Was[K] = Us; }
		int32 InView = 0; for (const planet::NodeId& Leaf : ChunkLaunchQueue) { InView += SightRank(Leaf, StreamEyeM, StreamLook) <= 0; }
		UE_LOG(LogTemp, Display, TEXT("[tiles] %.1f new ones a second; each: mesh %.0f, rest %.0f, light and shade %.0f, colours %.0f ms, %.0f in the queue, %.0f until it is uploaded, %.0f until it is shown; still queued %d, of them in view %d, drafts %d"),
			double(Now - Made) / Over, Each[LoadCosts::Mesh], Each[LoadCosts::Rest], Each[LoadCosts::Slopes], Each[LoadCosts::Colours], Each[LoadCosts::Queued], Each[LoadCosts::Landing], Each[LoadCosts::Showing], ChunkLaunchQueue.Num(), InView, DraftChunks.Num());
		Made = Now;
	}
	static double WoodsSaidAt = 0.;
	if (bSeenLog && bFlightWoods && FPlatformTime::Seconds() - WoodsSaidAt > 3.)
	{
		WoodsSaidAt = FPlatformTime::Seconds();
		int32 HeldTrees = 0; for (const FPlanetCell& Waiting : Stream->Held) { HeldTrees += Waiting.Layer == 0; }
		UE_LOG(LogTemp, Display, TEXT("[woods] workers %d, for trees %d, trees at work %d, made and waiting for ground %d, stand %d of %d, still to begin %d; land at work %d, queued %d"), Workers, TreeHands, TreesAtWork, HeldTrees,
			Layers[0].Cells.Num(), Layers[0].Wanted.Num(), Layers[0].LaunchQueue.Num(), PendingChunks.Num(), ChunkLaunchQueue.Num());
	}
	// (-HandsAhead: jobs are handed out once in a picture, and a worker that is done waited for the next one. One job of land and one of trees more lie ready for it.)
	// (More of them the longer a picture takes: on the way down from orbit one took 300 ms, 650 tiles were due, and at the start of nearly every picture not one was being made.)
	static const bool bAhead = FParse::Param(FCommandLine::Get(), TEXT("HandsAhead"));
	const int32 TreeHandsNow = bFlightWoods ? TreeHands : 1;
	const int32 Ahead = bAhead || Stream->bFlying ? FMath::Clamp(FMath::RoundToInt32(Workers * FApp::GetDeltaTime() / .2), 1, Workers) : 0;
	const int32 LandHands = bFlightWoods ? FMath::Max(1, Workers - TreeHands) + Ahead : IdleHands(4, 6, 12);
	if (TreeHands > 0) { TreeHands += FMath::Max(FMath::Min(Ahead, TreeHands), SeatedWoods() ? 1 : 0); }
	if (Stream->bFlying) { PumpLand(bGiveWay ? 1 : FMath::Max(1, Workers - TreeHandsNow)); }
	else
	{
	const bool bOnlyUnseen = !bGiveWay && Sight && !ChunkLaunchQueue.IsEmpty() && SightRank(ChunkLaunchQueue.Last(), StreamEyeM, StreamLook) > 0;
	if (bOnlyUnseen) { SharpenPatches(LandHands - 1 - PendingChunks.Num(), true); }
	PumpTerrainQueue(bGiveWay ? 1 : bOnlyUnseen ? FMath::Max(1, LandHands - SharpeningChunks.Num() - RefiningChunks.Num()) : LandHands);
	}
	// Land that is wanted and does not come: say what it waits for (once in three seconds, only while nothing arrives, and after the jobs are handed out).
	if (Stream && Stream->Watch.late(!bGlobe && !WantedChunks.IsEmpty(), LoadCosts::Patches.load(), FPlatformTime::Seconds()))
	{
		int32 NoJob = 0;
		for (const uint64 Key : WantedChunks) { if (!ShownChunks.Contains(Key) && !ReadyChunks.Contains(Key) && !PendingChunks.Contains(Key)) { ++NoJob; } }
		const size_t First = PatchExchanges.empty() ? 0 : PatchExchanges.front().reveal.size();
		UE_LOG(LogTemp, Warning, TEXT("[planet-stall] %s: nothing for 3 s; shown %d, wanted %d (with no job %d), ready %d, at work %d, queued %d, coarse %d, drafts %d, sharpening %d, exchanges %d (first of %d tiles), unseen first %d"),
			*GetName(), ShownChunks.Num(), WantedChunks.Num(), NoJob, ReadyChunks.Num(), PendingChunks.Num(), ChunkLaunchQueue.Num(), CoarseChunks.Num(), DraftChunks.Num(), SharpeningChunks.Num(),
			ExchangesLeft, int32(First), int32(Sight && !ChunkLaunchQueue.IsEmpty() && SightRank(ChunkLaunchQueue.Last(), StreamEyeM, StreamLook) > 0));
	}
	// The ground at one's feet before anything that grows on it: until it is there one hand plants, no more.
	static const int32 Planters = IdleHands(3, 4, 8);
	const bool bBareFeet = std::any_of(PatchExchanges.begin(), PatchExchanges.begin() + FMath::Min<size_t>(NearExchanges, PatchExchanges.size()),
		[](const planet::PatchExchange& Change) { return !Change.reveal.empty(); });
	const bool bStones = StonesEarly() && Model && Model->nature() && !bGlobe && SeenFromM > 20. && SeenFromM < 1200.;
	const auto SeenFar = [this](const int32 Index) { return Index > 0 && Index < Layers.Num() - 1 && Layers[Index].GrassTier == INDEX_NONE && Stream->Kinds[Index - 1].RangeM >= StonesFromM; };
	const int32 MaxInFlightCells = bBareFeet ? (bStones ? FMath::Max(2, Planters - 1) : 1) : Planters;
	// (The hands that no missing land needs. One at least on the way: in a long flight something is always missing.)
	SharpenPatches(bGiveWay || bBareFeet ? 0 : ChunkLaunchQueue.IsEmpty() ? FMath::Max(1, LandHands - PendingChunks.Num()) : 1);
	if (FineReliefM() > 0. && !bGiveWay && !bBareFeet) { RefineRelief(); }
	int32 TotalPendingCells = 0;
	for (const FLayer& Layer : Layers)
	{
		TotalPendingCells += Layer.Pending.Num();
	}
	TotalPendingCells -= FMath::Min(Stream->Held.Num(), 160); // (those that only wait for their ground keep no hand from planting)
	int32 HeldWoods = 0; if (bSteadyWoods) { for (const FPlanetCell& Waiting : Stream->Held) { HeldWoods += Waiting.Layer == 0; } }
	static const bool bSerial = FParse::Param(FCommandLine::Get(),TEXT("SerialCover"));
	if (bSerial) { CellLaunches.reset(); }
	const bool bTreesBeside = bFlightWoods || (bSteadyWoods && Model && Model->nature() && (bDark || !bBareFeet) && TerrainDepthAt(planet::normalized(StreamEyeM)) != INDEX_NONE);
	const auto Launch = [this, bTreesBeside, bStones, &SeenFar](const int32 LayerIndex)
	{
		FLayer& Layer = Layers[LayerIndex];
		const bool bTrunks = (LayerIndex == Layers.Num() - 1);
		while (!Layer.LaunchQueue.IsEmpty())
		{
			const planet::NodeId Node = Layer.LaunchQueue.Pop(EAllowShrinking::No);
			const uint64 Key = planet::packNodeId(Node);
			if (!Layer.Wanted.Contains(Key) || (Layer.Cells.Contains(Key) && !(LayerIndex == 0 && NetTrees.Contains(Key))) || Layer.Pending.Contains(Key))
			{
				continue;
			}
			// A horizon stand-in can be hundreds of metres below the
			// analytic surface. Keep this cell on the queue until local
			// relief is visible. Other layers can work in the meantime.
			// Final terrain, including a naturally coarse distant LOD,
			// never has to wait. The collision layer follows the trees.
			// (In flight trees are made all the same: they wait beside the queue then, and do not hold up those behind them.)
			if (!bVistaFastUpload && !(bTreesBeside && LayerIndex == 0) && ExchangesLeft > 0 && Stream->bFillingHorizon
				&& TerrainDepthAt(planet::nodeCenterDirection(Node)) < FMath::Max(6,FootLevel-7))
			{
				Layer.LaunchQueue.Add(Node);
				return false;
			}
			Layer.Pending.Add(Key);
			// What grows at one's feet is not left for last. Behind the land it waited until the whole view was built: on a machine of four hands a
			// spruce wood stood on bare earth for twenty seconds, 27 cells planted where 200 were due. (-PriorNearPlants)
			static const bool bNearFirst = !FParse::Param(FCommandLine::Get(), TEXT("PriorNearPlants"));
			const bool bNear = (bNearFirst && planet::length(planet::nodeCenterDirection(Node) - planet::normalized(StreamEyeM)) * Model->radiusM() < 60. + .75 * Layer.CellEdgeM)
				|| (bStones && SeenFar(LayerIndex) && planet::length(planet::nodeCenterDirection(Node) * planet::length(StreamEyeM) - StreamEyeM) < StonesWithinM + .75 * Layer.CellEdgeM)
				|| ((bStones || GroundFirst()) && TouchDown.IsSet() && planet::length(planet::nodeCenterDirection(Node) - *TouchDown) * Model->radiusM() < 60. + .75 * Layer.CellEdgeM);
			const bool bByNet = LayerIndex == 0 && FlightWoods() && Model->nature()
				&& planet::length(planet::nodeCenterDirection(Node) * planet::length(StreamEyeM) - StreamEyeM) > NetTreesFrom() + .75 * Layer.CellEdgeM;
			UE::Tasks::Launch(UE_SOURCE_LOCATION, [Shared = Stream, Node, Key, LayerIndex, bTrunks, bByNet, Asked = LoadCosts::Now()]()
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SpaceBuildPlanetCell);
				const int64 Began = LoadCosts::Now();
				FPlanetCell Cell;
				Cell.Layer = LayerIndex;
				Cell.Key = Key;
				Cell.bByNet = bByNet;
				if (bTrunks)
				{
					BuildTrunkCell(*Shared, Node, Cell);
				}
				else if (LayerIndex == 0)
				{
					BuildTreeCell(*Shared, Node, Cell);
				}
				else
				{
					BuildCoverCell(*Shared, LayerIndex - 1, Node, Cell);
				}
				Cell.MadeUs = LoadCosts::Now();
				(LayerIndex == 0 ? WoodTimes::TreesUs : WoodTimes::RestUs) += Cell.MadeUs - Began;
				if (LayerIndex == 0) { ++WoodTimes::Squares; WoodTimes::MadeUs += Cell.MadeUs - Began; WoodTimes::QueueUs += Began - Asked; }
				Shared->Cells.Enqueue(MoveTemp(Cell));
				LoadCosts::Us[LoadCosts::Plants] += LoadCosts::Now() - Began;
				++LoadCosts::Cells;
			}, bNear || (bTreesBeside && LayerIndex == 0) ? UE::Tasks::ETaskPriority::BackgroundHigh : UE::Tasks::ETaskPriority::BackgroundLow);
			return true;
		}
		return false;
	};
	for (; bFlightWoods && TreesAtWork < TreeHands && Launch(0); ++TreesAtWork) {}
	// (Land in view comes before any wood: in l25flysteady33_hold1 the mountains behind Valehaven came five seconds later than without -SteadyWoods.)
	const bool bLandInView = !ChunkLaunchQueue.IsEmpty() && (!Sight || SightRank(ChunkLaunchQueue.Last(), StreamEyeM, StreamLook) <= 0);
	const bool bOwnHands = bSteadyWoods && bTreesBeside && !bFlightWoods && !bSerial && !Layers.IsEmpty(); // (on foot the woods have hands of their own, and herbs and stones keep theirs)
	if (bOwnHands)
	{
		int32 AtWork = FMath::Max(0, Layers[0].Pending.Num() - HeldWoods);
		TotalPendingCells = FMath::Max(0, TotalPendingCells - AtWork);
		const int32 Most = bLandInView ? 1 : bDark || (ChunkLaunchQueue.IsEmpty() && PendingChunks.Num() < 2) ? Workers * FMath::Clamp(FMath::RoundToInt32(FApp::GetDeltaTime() / .03), 1, 3) : FMath::Max(1, Workers / 2);
		for (; AtWork < Most && Launch(0); ++AtWork) {}
	}
	int32 Hands = MaxInFlightCells - TotalPendingCells;
	for (bool bMore = bStones && !bSerial; bMore && Hands > 0;)
	{
		int32 Of = INDEX_NONE; double Least = StonesWithinM;
		const planet::Vec3d Eye = planet::normalized(StreamEyeM);
		for (int32 Index = 1; Index < Layers.Num() - 1; ++Index)
		{
			if (Layers[Index].LaunchQueue.IsEmpty() || !SeenFar(Index)) { continue; }
			const double Away = planet::length(planet::nodeCenterDirection(Layers[Index].LaunchQueue.Last()) - Eye) * Model->radiusM() - .75 * Layers[Index].CellEdgeM;
			if (Away < Least) { Least = Away; Of = Index; }
		}
		bMore = Of != INDEX_NONE && Launch(Of);
		if (bMore) { --Hands; }
	}
	static const bool bNearList = FParse::Param(FCommandLine::Get(), TEXT("NearList"));
	static double NearSaidAt = 0.;
	if (bNearList && SeenFromM < 60. && !bGlobe && FPlatformTime::Seconds() - NearSaidAt > 5.)
	{
		NearSaidAt = FPlatformTime::Seconds();
		SayWhatIsNear(*this, GetActorTransform().TransformPosition(PlanetUnreal::Position(StreamEyeM)));
	}
	// (What of them stands within reach on the way down, once a second.)
	static double StonesSaidAt = 0.;
	if (bSeenLog && SeenFromM > 1. && SeenFromM < 1200. && !bGlobe && Model && Model->nature() && FPlatformTime::Seconds() - StonesSaidAt > 1.)
	{
		StonesSaidAt = FPlatformTime::Seconds();
		int32 Due = 0, Stand = 0, SmallDue = 0, SmallStand = 0, FeetDue = 0, FeetStand = 0, StepDue = 0, StepStand = 0, WayDue = 0, WayStand = 0;
		const planet::Vec3d EyeUp = planet::normalized(StreamEyeM);
		planet::Vec3d GoesTo = EyeSpeedMps > 1. ? EyeVelocityMps : planet::Vec3d(StreamLook.X, -StreamLook.Y, StreamLook.Z);
		GoesTo = planet::normalized(GoesTo - EyeUp * planet::dot(GoesTo, EyeUp));
		for (int32 Index = 1; Index < Layers.Num() - 1; ++Index)
		{
			for (const uint64 Key : Layers[Index].Wanted)
			{
				if (planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Key)) * planet::length(StreamEyeM) - StreamEyeM) > StonesWithinM) { continue; }
				const bool bStands = Layers[Index].Cells.Contains(Key);
				if (planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Key)) - planet::normalized(StreamEyeM)) * Model->radiusM() < 30. + .75 * Layers[Index].CellEdgeM) { ++FeetDue; FeetStand += bStands; }
				// (Ten metres round the feet, and the fifteen ahead two metres to either side: a cell counts when it reaches in.)
				const planet::Vec3d Flat = (planet::nodeCenterDirection(planet::unpackNodeId(Key)) - EyeUp) * Model->radiusM();
				const double Half = .6 * Layers[Index].CellEdgeM, Along = FMath::Clamp(planet::dot(Flat, GoesTo), 0., 15.);
				if (planet::length(Flat) < 10. + Half) { ++StepDue; StepStand += bStands; }
				if (planet::length(Flat - GoesTo * Along) < 2. + Half) { ++WayDue; WayStand += bStands; }
				if (SeenFar(Index)) { ++Due; Stand += bStands; } else { ++SmallDue; SmallStand += bStands; }
			}
		}
		UE_LOG(LogTemp, Display, TEXT("[stones] %.0f m up: cells of rocks and bushes within %.0f m stand %d of %d, of small plants %d of %d, of all kinds within 30 m on the ground %d of %d, within 10 m %d of %d, on the 15 m ahead %d of %d; land queued %d, at work %d"), SeenFromM, StonesWithinM, Stand, Due, SmallStand, SmallDue, FeetStand, FeetDue, StepStand, StepDue, WayStand, WayDue,
			ChunkLaunchQueue.Num(), PendingChunks.Num());
	}
	// (-GroundFirst: and with hands of their own. Until the last tile round the feet lay there one hand planted, and the trees always had it: from 170 m up until twelve seconds after a landing not one
	// fern was made, 29 cells of 3910. A cell of them is work for a fiftieth of a second, a square of trees for a tenth to a third. Made early they wait beside the queue for their ground.)
	int32 HerbHands = 0;
	if (GroundFirst() && FeetFirst() && !bSerial && !bGlobe && Model && Model->nature() && SeenFromM < 400.)
	{
		for (int32 Index = 1; Index < Layers.Num(); ++Index) { HerbHands -= Layers[Index].Pending.Num(); }
		for (const FPlanetCell& Waiting : Stream->Held) { HerbHands += Waiting.Layer > 0; }
		// (Running through a wood at 5 m/s some fifty cells a second come within 30 m, and a slow picture has to order enough for its whole length: l61wood_0 had 116 of 680 after forty seconds.)
		HerbHands = FMath::Clamp(FMath::RoundToInt32(FApp::GetDeltaTime() / (SeenFromM < 30. ? .0125 : .02)), 2, SeenFromM < 30. ? 10 : 4) - FMath::Max(0, -HerbHands);
	}
	// (-FeetFirst: the nearest cell of all kinds together, as long as one lies within a stone's throw. Every queue ends with its own nearest.)
	for (bool bMore = FeetFirst() && !bSerial && Model->nature(); bMore && (Hands > 0 || HerbHands > 0);)
	{
		int32 Of = INDEX_NONE; double Least = 1.e30;
		const planet::Vec3d Eye = planet::normalized(StreamEyeM);
		const bool bOrder = !TouchDown.IsSet() && FeetOrder(SeenFromM, EyeSpeedMps);
		for (int32 Index = HerbHands > 0 ? 1 : 0; Index < Layers.Num(); ++Index)
		{
			if (Layers[Index].LaunchQueue.IsEmpty()) { continue; }
			const planet::Vec3d At = planet::nodeCenterDirection(Layers[Index].LaunchQueue.Last());
			const double Away = (bOrder ? FeetTurn((At - Eye) * Model->radiusM(), StreamEyeM, EyeVelocityMps, StreamLook)
				: FMath::Min(planet::length(At - Eye), TouchDown.IsSet() ? planet::length(At - *TouchDown) : 1.e30) * Model->radiusM()) - .75 * Layers[Index].CellEdgeM;
			if (Away < Least) { Least = Away; Of = Index; }
		}
		bMore = Of != INDEX_NONE && Least < FeetM && Launch(Of);
		if (HerbHands > 0) { HerbHands = bMore ? HerbHands - 1 : 0; bMore = true; } // (none left near by, or its ground is still too coarse: the common hands go on)
		else if (bMore) { --Hands; }
	}
	// One cell of trees is work for a third of a second, and in turn with fifty kinds of herbs and stones they came too late for a fast flight: painted woods
	// stood without a tree. On foot one hand is always theirs, and from the air, where no herb is seen, all but one.
	static const bool bTreesFirst = !FParse::Param(FCommandLine::Get(), TEXT("PriorTreeTurn"));
	if (bTreesFirst && !bOwnHands && !bFlightWoods && !bSerial && !Layers.IsEmpty() && Model->nature())
	{
		for (int32 Most = SeenFromM > 60. || Layers[0].CellInstances.Num() < 4 ? FMath::Max(1, MaxInFlightCells - 1) : 1; Hands > 0 && Layers[0].Pending.Num() - HeldWoods < Most && Launch(0); --Hands) {}
	}
	CellLaunches.schedule(Layers.Num(), Hands, Launch);
	// How long after the start of the game the woods round the player stand, said once for each distance.
	static int32 WoodsSaid = 0;
	static double WoodsAskedAt = 0.;
	if (bSeenLog && WoodsSaid < 3 && !bGlobe && Model->nature() && !Layers.IsEmpty() && FPlatformTime::Seconds() - WoodsAskedAt > .25)
	{
		WoodsAskedAt = FPlatformTime::Seconds();
		const double Reach = WoodsSaid == 0 ? 1000. : WoodsSaid == 1 ? 2000. : 4000.;
		const planet::Vec3d Eye = planet::normalized(StreamEyeM);
		int32 Due = 0, Here = 0;
		for (const uint64 Key : Layers[0].Wanted) { if (planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Key)) - Eye) * Model->radiusM() < Reach) { ++Due; Here += Layers[0].Cells.Contains(Key) || (Layers[0].CellInstances.Contains(Key)); } }
		if (Due > 0 && Here == Due) { ++WoodsSaid; UE_LOG(LogTemp, Display, TEXT("[woods] all %d squares within %.0f m stand %.1f s after the start of the game"), Due, Reach, FPlatformTime::Seconds() - GStartTime); }
	}
}

void APlanetActor::SetCaravanFrame(const FTransform& City, bool bFringe)
{
	// Site JSON uses forward and negative right. The ground material
	// already carries the patch position in Unreal axes, in metres.
	CaravanCentreM = PlanetUnreal::Direction(ToPlanetM(City.GetLocation()));
	CaravanForward = City.GetUnitAxis(EAxis::X);
	CaravanAcross = -City.GetUnitAxis(EAxis::Y);

	// This runs after Configure chose the active climate. Only a complete
	// installation on the corresponding ground variant can extend the yards.
	KarrisYardGround = nullptr;
	if (!bFringe || !TerrainMaterial || VisualConfig.Archetype != EPlanetArchetype::Desert
		|| FParse::Param(FCommandLine::Get(), TEXT("NoKharisFringeWear"))) { return; }
	const FString Parent = FPackageName::ObjectPathToPackageName(TerrainMaterial->GetPathName());
	if (Parent != TEXT("/Game/Planet/M_PlanetGround") && Parent != TEXT("/Game/Planet/M_PlanetGround_Desert34"))
	{
		UE_LOG(LogTemp, Display, TEXT("[kharis-fringe] Keeping unrecognised ground %s"), *Parent);
		return;
	}
	const FString Package = Parent + TEXT("_Yards36");
	const FString Path = Package + TEXT(".") + FPackageName::GetShortName(Package);
	UMaterialInterface* Yard = FPackageName::DoesPackageExist(Package)
		? LoadObject<UMaterialInterface>(nullptr, *Path) : nullptr;
	UTexture* Survey = nullptr;
	UTexture* Detail = nullptr;
	if (Yard && Yard->GetTextureParameterValue(FMaterialParameterInfo(TEXT("KarrisYards36")), Survey)
		&& Survey && Survey->GetPathName() == TEXT("/Game/Planet/Ground/T_KarrisYards36.T_KarrisYards36")
		&& Yard->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Detail")), Detail) && Detail)
	{
		KarrisYardGround = Yard;
	}
	UE_LOG(LogTemp, Display, TEXT("[kharis-fringe] wear=%d source=%s"), int32(KarrisYardGround != nullptr), *Parent);
}

void APlanetActor::UpdateMeadowResidency(const planet::Vec3d& CameraPlanetM)
{
	namespace M = planet::meadow;
	if (!MeadowLive->GetResource()) { return; }
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceMeadowResidency);
	// Use the cells actually uploaded, including ones retiring over the next
	// few frames. Using the requested set leaves holes while workers finish.
	auto Bytes = MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
	Bytes->SetNumZeroed(M::count);
	const planet::Vec3d EyeDir = planet::normalized(CameraPlanetM);
	bool bTransition=false;
	if (Stream && Stream->Grove)
	{
		bTransition=Stream->Grove->Draw(Bytes->GetData(),EyeDir,Layers[0].CellInstances);
	}
	else
	{
		const double MaxRadius = MeadowRangeM() + 120.;
		for (const FLayer& Layer : Layers)
		{
			if (Layer.MeadowTier == INDEX_NONE) { continue; }
			for (const auto& Entry : Layer.CellInstances)
			{
				const auto Cell = planet::unpackNodeId(Entry.Key);
				// A teleport can leave retiring cells at the same wrapped address.
				if (planet::length(planet::nodeCenterDirection(Cell) - EyeDir) * Model->radiusM() > MaxRadius) { continue; }
				M::stamp(Bytes->GetData(), Cell, MeadowLiveLevel, Layer.MeadowTier);
			}
		}
	}
	static const FUpdateTextureRegion2D Whole(0, 0, 0, 0, M::width, M::height);
	// Keep the source alive through the deferred RHI upload.
	MeadowLive->UpdateTextureRegions(0, 1, &Whole, M::width, 1, Bytes->GetData(),
		[Bytes](uint8*, const FUpdateTextureRegion2D*) { (void)Bytes; });
	bDirtyMeadow = bTransition;
}

// A patch that is gone leaves up to four pictures behind. Left to the garbage collection they came due all at once: 500 deleted in a frame, a quarter of a
// second each time, for some seconds on end (forest_wall, December 24). So what no patch shows any more is given back here, a few a frame. (-PriorPictureReturn)
void APlanetActor::GiveBackPictures()
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorPictureReturn"));
	static const bool bAudit = FParse::Param(FCommandLine::Get(), TEXT("PictureAudit"));
	UWorld* const World = GetWorld();
	static uint64 Frame = 0; // (one planet does it for all)
	if (!World || Frame == GFrameCounter) { return; }
	Frame = GFrameCounter;
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceGiveBackPictures);
	TArray<CountryGround::FPicture>& Made = CountryGround::MadePictures();
	static TArray<TWeakObjectPtr<UTexture2D>> Spent;
	static double Looked = 0., Told = 0.;
	static int32 Given = 0, Named = 0, Gone = 0;
	// Every living mesh is asked, not this planet's lists: a patch that is being handed over may stand in none of them for a moment.
	const auto Mark = [World](UClass* Kind, TSet<const UTexture*>& InUse)
	{
		ForEachObjectOfClass(Kind, [&](UObject* One)
		{
			const UMeshComponent* Mesh = Cast<UMeshComponent>(One);
			if (!IsValid(Mesh) || Mesh->IsBeingDestroyed() || Mesh->GetWorld() != World) { return; }
			for (int32 M = Mesh->GetNumMaterials() - 1; M >= 0; --M)
			{
				const UMaterialInstanceDynamic* Ground = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(M));
				if (!Ground) { continue; }
				for (const FTextureParameterValue& Value : Ground->TextureParameterValues) { InUse.Add(Value.ParameterValue.Get()); }
			}
		}, true);
	};
	const double Now = FPlatformTime::Seconds();
	if (Now - Looked > 1.5)
	{
		Looked = Now;
		TSet<const UTexture*> InUse;
		Mark(UProceduralMeshComponent::StaticClass(), InUse);
		// (What was set aside and is shown again after all stays.)
		Spent.RemoveAll([&](const TWeakObjectPtr<UTexture2D>& One)
		{
			if (!One.IsValid()) { ++Gone; return true; }
			if (!InUse.Contains(One.Get())) { return false; }
			Made.Add({One, Now, 0});
			return true;
		});
		// Unused at two looks in a row, and five seconds old.
		Made.RemoveAllSwap([&](CountryGround::FPicture& One)
		{
			const UTexture2D* Texture = One.Texture.Get();
			if (!Texture) { ++Gone; return true; }
			One.Missed = InUse.Contains(Texture) ? 0 : One.Missed + 1;
			if (One.Missed < 2 || Now - One.Since < 5.) { return false; }
			Spent.Add(One.Texture);
			return true;
		});
	}
	const int32 Many = bPrior ? 0 : FMath::Min(Spent.Num(), FMath::Clamp(Spent.Num() / 90, 2, 8));
	TSet<const UTexture*> Living;
	if (bAudit && Many > 0) { Mark(UMeshComponent::StaticClass(), Living); } // (every mesh in the world, plants and strips too: dear, for a test run only)
	for (int32 I = 0; I < Many; ++I)
	{
		UTexture2D* Texture = Spent[I].Get();
		if (!Texture) { ++Gone; continue; }
		if (Living.Contains(Texture)) { ++Named; UE_LOG(LogTemp, Warning, TEXT("[pictures] %s given back while a material still names it"), *Texture->GetName()); }
		Texture->ReleaseResource();
		++Given;
	}
	Spent.RemoveAt(0, Many, EAllowShrinking::No);
	if (Now - Told > 20.)
	{
		Told = Now;
		UE_LOG(LogTemp, Display, TEXT("[pictures] made %d, given back %d, alive %d, waiting %d, left to the collection %d, given back while named %d%s"), CountryGround::PicturesMade(),
			Given, Made.Num(), Spent.Num(), Gone, Named, bAudit ? TEXT("") : TEXT(" (not checked)"));
	}
}

#include "PlanetFarWoods.inl"

static planet::LodParams TerrainLevels(const planet::TerrainModel& Model, bool bHasWater, int32 MaxLevel);
void APlanetActor::ShowFinishedWork()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpacePlanetUpload);
	GiveBackPictures();
	CountryGround::StepFading();
	StepFarWoods();
	CountryGround::StepBlades(this, !FieldMode || bFieldFailed, [this](TBitArray<>& Stands) { EachFieldPage([&Stands](const uint64 Page) { Stands[CountryGround::FBlades::At(planet::unpackNodeId(Page))] = true; }); });
	if (!Layers.IsEmpty()) { CountryGround::StepStanding(this, Layers[0].Cells, [this](TBitArray<>& Stands) { FarWoods::Mark(this, Stands); }); }
	// Each upload is atomic. Check the time and count limits between
	// uploads, then report any work item that consumed more than 6 ms.
	static const bool bTraceUploads = FParse::Param(FCommandLine::Get(), TEXT("AutoQA")) ||
		FParse::Param(FCommandLine::Get(), TEXT("TracePlanetUploads"));
	static const bool bSingleSoilUpdates = FParse::Param(FCommandLine::Get(), TEXT("SingleSoilUpdates"));
	const double Now = FPlatformTime::Seconds();
	// Recover a newly exposed horizon quickly, even if a different hemisphere
	// of this planet has already been rendered.
	const bool bInitialPlanetFill = ShownChunks.IsEmpty() || ExchangesLeft > 48;
	for (int32 Index = LeavingTrees.Num() - 1; Index >= 0; --Index)
	{
		if (GFrameCounter < LeavingTrees[Index].Key) { continue; }
		for (const auto& Component : LeavingTrees[Index].Value) { if (Component) { Component->DestroyComponent(); } }
		LeavingTrees.RemoveAtSwap(Index);
	}
	// (-FrameShare: a fixed three milliseconds are one tile a picture, and at sixteen pictures a second the land came at a quarter of the pace of sixty.)
	static const bool bFrameShare = PlanetUnreal::Bundled(TEXT("FrameShare"));
	const bool bLept = bFrameShare && Now - LeptAt < 6.; // (nothing but sea is there as yet: half of every picture goes to the land)
	const double Picture = bFrameShare ? FMath::Clamp(double(FApp::GetDeltaTime()), 0., .08) : 0.;
	const bool bAtOnce = bVistaFastUpload || (SteadyWoods() && PictureIsDark(GetWorld())); // (nobody sees a long picture)
	const double PatchDeadline = Now + (bAtOnce ? 0.150 : FMath::Max(bInitialPlanetFill ? 0.0060 : 0.0030, (bLept ? .5 : .14) * Picture));
	// Just arrived somewhere: two cells in a frame would take a minute to plant it. (Each cell is whole, so the time is what counts.)
	int32 Unplanted = 0;
	for (const FLayer& Layer : Layers) { Unplanted += FMath::Max(0, Layer.Wanted.Num() - Layer.Cells.Num()); }
	const bool bPlanting = Unplanted > 60;
	const double Deadline = Now + (bAtOnce ? 0.150 : FMath::Max(bPlanting ? 0.0050 : 0.0020, (bWoodsAhead ? .05 : .12) * Picture));
	int32 PatchesLeft = bAtOnce ? 64 : (bLept ? 40 : bInitialPlanetFill ? 8 : bFrameShare ? 12 : 3);
	int32 CellsLeft = bAtOnce ? 64 : bPlanting ? 24 : 2;
	int32 TreeCellsLeft = bAtOnce ? 64 : SteadyWoods() ? (bPlanting ? 12 : 2) : bPlanting ? 4 : 1;
	int32 HismCompsUploaded = 0;
	const TArray<FProcMeshTangent> NoTangents;

	// If a legacy caller mutated BareTint after Configure(), keep rock tint synchronized on bare worlds.
	if (RockTintMaterial && bBare && !BareTint.Equals(VisualConfig.BareTint, 1e-3f))
	{
		RockTintMaterial->SetVectorParameterValue(TEXT("Tint"), BareTint);
	}

	const auto ApplyMaps = [this](UProceduralMeshComponent* Chunk, FPlanetPatch& Patch)
	{
		if (TerrainMaterial)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceUploadMaps);
			// Each patch draws with its own copy of the ground material, holding its detail picture.
			UTexture2D* Detail = UTexture2D::CreateTransient(Patch.DetailSize, Patch.DetailSize, PF_B8G8R8A8);
			Detail->SRGB = false;
			Detail->CompressionSettings = TC_Masks; // numbers, not colours; the kind the material expects
			Detail->Filter = TF_Trilinear;
			Detail->AddressX = TA_Clamp;
			Detail->AddressY = TA_Clamp;
			Detail->NeverStream = true;
			FTexturePlatformData* Data = Detail->GetPlatformData();
			for (int32 Level = 0, Size = Patch.DetailSize; Level < Patch.DetailMips.Num(); ++Level, Size = FMath::Max(Size / 2, 1))
			{
				if (Level > 0)
				{
					Data->Mips.Add(new FTexture2DMipMap(Size, Size, 1));
				}
				FByteBulkData& Bulk = Data->Mips[Level].BulkData;
				const TArray<uint8>& Bytes = Patch.DetailMips[Level];
				Bulk.Lock(LOCK_READ_WRITE);
				void* To = Bulk.Realloc(Bytes.Num());
				FMemory::Memcpy(To, Bytes.GetData(), Bytes.Num());
				Bulk.Unlock();
			}
			Detail->UpdateResource();
			CountryGround::Keep(Detail);
			UMaterialInterface* SourceMaterial = TerrainMaterial.Get();
			// Never combine pieces of unrelated captures. A missing channel
			// falls back to the planet's complete substrate, then its base material.
			const auto Ready = [](const FBiomeMegascansSurfaceTextures* Scan)
			{
				return Scan && Scan->BaseColor && Scan->Normal && Scan->ORM && Scan->Relief.R > .01f;
			};
			const auto* Surface = BiomeSurfaceTextures.Find(static_cast<uint8>(Patch.Biome.primary));
			if (Ready(&DefaultGrain) && (!Ready(Surface) || Surface->BaseColor == LooseGrain.BaseColor))
			{
				Surface = &DefaultGrain;
			}
			// The caravan yard extends the same desert material with a local route mask.
			if (KarrisYardGround && !CaravanForward.IsZero())
			{
				const double YardEdgeM = planet::nodeEdgeLengthM(planet::unpackNodeId(Patch.Key), Model->radiusM());
				if ((Patch.TextureOriginM - CaravanCentreM).SizeSquared() < FMath::Square(800. + 1.4 * YardEdgeM))
				{
					SourceMaterial = KarrisYardGround.Get();
				}
			}
			UMaterialInterface* const OpenGround = SourceMaterial == KarrisYardGround.Get() && KarrisYardGround ? nullptr : CountryGround::Material(Patch);
			if (OpenGround) { SourceMaterial = OpenGround; }
			UMaterialInstanceDynamic* Ground = UMaterialInstanceDynamic::Create(SourceMaterial, Chunk);
			if (OpenGround) { CountryGround::Bind(Ground, Patch, VisualConfig.Archetype, Model->radiusM(), CountryGround::GrassM(), FarWoods::GroundReachM(this, TreeRangeM(0.)));
				CountryGround::BindStanding(Ground, this, Layers.IsEmpty() ? 0 : Layers[0].CellLevel, planet::unpackNodeId(Patch.Key)); CountryGround::BindBlades(Ground, this, planet::unpackNodeId(Patch.Key)); }
			Ground->SetTextureParameterValue(TEXT("Detail"), Detail);
			if (!Patch.ErosionMips.IsEmpty())
			{
				UTexture2D* Erosion = UTexture2D::CreateTransient(Patch.DetailSize, Patch.DetailSize, PF_B8G8R8A8);
				Erosion->SRGB = false;
				Erosion->CompressionSettings = TC_Masks;
				Erosion->Filter = TF_Trilinear;
				Erosion->AddressX = TA_Clamp;
				Erosion->AddressY = TA_Clamp;
				Erosion->NeverStream = true;
				FTexturePlatformData* ErosionData = Erosion->GetPlatformData();
				for (int32 Level = 0, Size = Patch.DetailSize; Level < Patch.ErosionMips.Num(); ++Level, Size = FMath::Max(Size / 2, 1))
				{
					if (Level > 0)
					{
						ErosionData->Mips.Add(new FTexture2DMipMap(Size, Size, 1));
					}
					FByteBulkData& Bulk = ErosionData->Mips[Level].BulkData;
					const TArray<uint8>& Bytes = Patch.ErosionMips[Level];
					Bulk.Lock(LOCK_READ_WRITE);
					void* To = Bulk.Realloc(Bytes.Num());
					FMemory::Memcpy(To, Bytes.GetData(), Bytes.Num());
					Bulk.Unlock();
				}
				Erosion->UpdateResource();
				CountryGround::Keep(Erosion);
				Ground->SetTextureParameterValue(TEXT("Erosion"), Erosion);
			}
			else
			{
				if (!FlatErosionTexture)
				{
					FlatErosionTexture = UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8);
					FlatErosionTexture->SRGB = false;
					FlatErosionTexture->CompressionSettings = TC_Masks;
					FlatErosionTexture->Filter = TF_Bilinear;
					FlatErosionTexture->AddressX = TA_Clamp;
					FlatErosionTexture->AddressY = TA_Clamp;
					FlatErosionTexture->NeverStream = true;
					FByteBulkData& Bulk = FlatErosionTexture->GetPlatformData()->Mips[0].BulkData;
					Bulk.Lock(LOCK_READ_WRITE);
					void* To = Bulk.Realloc(4 * 4 * 4);
					FMemory::Memzero(To, 4 * 4 * 4);
					Bulk.Unlock();
					FlatErosionTexture->UpdateResource();
				}
				Ground->SetTextureParameterValue(TEXT("Erosion"), FlatErosionTexture);
			}
			Ground->SetScalarParameterValue(TEXT("Texels"), static_cast<float>(Patch.DetailSize));
			Ground->SetVectorParameterValue(TEXT("East"), FLinearColor(Patch.DetailEast));
			Ground->SetVectorParameterValue(TEXT("North"), FLinearColor(Patch.DetailNorth));
			Ground->SetVectorParameterValue(TEXT("Up"), FLinearColor(Patch.DetailUp));
			Ground->SetVectorParameterValue(TEXT("TextureOriginM"), FLinearColor(Patch.TextureOriginM));
			const FVector PatchOffsetM = Patch.OriginCm * .01 - Patch.TextureOriginM;
			Ground->SetVectorParameterValue(TEXT("PatchOffsetM"), FLinearColor(PatchOffsetM));
			if (!CaravanForward.IsZero())
			{
				const FVector DeltaM = Patch.TextureOriginM - CaravanCentreM;
				const double EdgeM = planet::nodeEdgeLengthM(planet::unpackNodeId(Patch.Key),Model->radiusM());
				if (DeltaM.SizeSquared() < FMath::Square(2950. + 1.4*EdgeM))
				{
					Ground->SetVectorParameterValue(TEXT("WayLocal"), FLinearColor(
						float(DeltaM.Dot(CaravanForward)),float(DeltaM.Dot(CaravanAcross)),CaravanTracks ? 2.f : 1.f,0.f));
					Ground->SetVectorParameterValue(TEXT("WayForward"),FLinearColor(CaravanForward));
					Ground->SetVectorParameterValue(TEXT("WayAcross"),FLinearColor(CaravanAcross));
				}
			}
			Ground->SetScalarParameterValue(TEXT("Bare"), bBare ? 1.f : 0.f);
			Ground->SetVectorParameterValue(TEXT("BareTint"), BareTint);
			Ground->SetScalarParameterValue(TEXT("BareDark"), BareDark);
			// Rich multi-biome shader parameters (smoothly edge-blended across primary & secondary biomes).
			FLinearColor PatchBiomeTint = VisualConfig.BiomeTint;
			float PatchRoughnessScale = VisualConfig.RoughnessScale;
			if (BiomeRegistry.IsValid() && Patch.Biome.primary != planet::ERuntimeBiomeId::Unknown)
			{
				const FBlendedBiomeVisual Blended =
					FPlanetBiomeRuntime::ComputeBlendedBiomeVisual(*BiomeRegistry, Patch.Biome);
				PatchBiomeTint = FLinearColor(
					VisualConfig.BiomeTint.R * Blended.GroundTint.R,
					VisualConfig.BiomeTint.G * Blended.GroundTint.G,
					VisualConfig.BiomeTint.B * Blended.GroundTint.B,
					1.0f);
				PatchRoughnessScale = FMath::Clamp(VisualConfig.RoughnessScale * Blended.RoughnessMult, 0.35f, 1.35f);
			}
			Ground->SetVectorParameterValue(TEXT("BiomeTint"), PatchBiomeTint);
			Ground->SetScalarParameterValue(TEXT("BiomeMode"), VisualConfig.BiomeMode);
			Ground->SetScalarParameterValue(TEXT("LavaLevelM"), VisualConfig.LavaLevelM);
			Ground->SetScalarParameterValue(TEXT("LavaGlow"), VisualConfig.LavaGlow);
			Ground->SetScalarParameterValue(TEXT("WetShoreStrength"), VisualConfig.WetShoreStrength);
			Ground->SetScalarParameterValue(TEXT("RoughnessScale"), PatchRoughnessScale);
			Ground->SetScalarParameterValue(TEXT("Tier2ErosionWeight"), Tier2ErosionWeight);
			Ground->SetScalarParameterValue(TEXT("Tier2DebugMask"), Tier2DebugMask);
			static const bool bNoParallax = FParse::Param(FCommandLine::Get(), TEXT("FlatSurfaceScan"));
			if (bNoParallax) { Ground->SetScalarParameterValue(TEXT("ParallaxAmount"),0.f); }
			if (Ready(Surface))
			{
				Ground->SetTextureParameterValue(TEXT("BiomeSurfD"),Surface->BaseColor.Get());
				Ground->SetTextureParameterValue(TEXT("BiomeSurfN"),Surface->Normal.Get());
				Ground->SetTextureParameterValue(TEXT("BiomeSurfORM"),Surface->ORM.Get());
				Ground->SetVectorParameterValue(TEXT("ScanProfile"),Surface->Relief);
				FLinearColor Optical(0.f,0.f,0.f,1.f);
				if (Surface->Optics)
				{
					Ground->SetTextureParameterValue(TEXT("ScanOptics"),Surface->Optics.Get());
					Optical.R=1.f;
				}
				if (Ready(&LooseGrain) && LooseGrain.BaseColor != Surface->BaseColor)
				{
					Ground->SetTextureParameterValue(TEXT("LooseD"),LooseGrain.BaseColor.Get());
					Ground->SetTextureParameterValue(TEXT("LooseN"),LooseGrain.Normal.Get());
					Ground->SetTextureParameterValue(TEXT("LooseORM"),LooseGrain.ORM.Get());
					Ground->SetVectorParameterValue(TEXT("LooseProfile"),LooseGrain.Relief);
					if (LooseGrain.Optics)
					{
						Ground->SetTextureParameterValue(TEXT("LooseOptics"),LooseGrain.Optics.Get());
						Optical.G=1.f;
					}
				}
				Ground->SetVectorParameterValue(TEXT("OpticalMaps"),Optical);
			}
			static const bool bOldForest = FParse::Param(FCommandLine::Get(), TEXT("NoWoodland"))
				|| FParse::Param(FCommandLine::Get(), TEXT("NoMoss"));
			if (bOldForest) { Ground->SetScalarParameterValue(TEXT("WoodlandStrength"),0.f); }
			static const bool bNoCanopy = FParse::Param(FCommandLine::Get(), TEXT("PriorGrassCanopy"));
			if (Stream->Grove) { Stream->Grove->Bind(Ground,Patch.Key); }
			if (FieldMode || bFieldFailed) { SetFieldParameters(Ground); }
			else if (bNoCanopy) { Ground->SetScalarParameterValue(TEXT("CanopyStrength"),0.f); }
			else if (MeadowMask && PastureMask)
			{
				static const FLinearColor FieldSettings = []()
				{
					float Gain = 1.f;
					FParse::Value(FCommandLine::Get(), TEXT("MeadowGain="), Gain);
					const bool bInspect = FParse::Param(FCommandLine::Get(), TEXT("MeadowView"));
					return FLinearColor(float(MeadowRangeM()), FMath::Clamp(Gain, .15f, 3.f), bInspect ? 1.f : 0.f);
				}();
				Ground->SetTextureParameterValue(TEXT("CanopyMeadow"), MeadowMask.Get());
				Ground->SetTextureParameterValue(TEXT("CanopyPasture"), PastureMask.Get());
				Ground->SetVectorParameterValue(TEXT("MeadowView"), FieldSettings);
				if (MeadowLive)
				{
					const auto Grid = planet::meadow::address(planet::unpackNodeId(Patch.Key), MeadowLiveLevel);
					Ground->SetTextureParameterValue(TEXT("MeadowLive"), MeadowLive.Get());
					Ground->SetVectorParameterValue(TEXT("MeadowGrid"), FLinearColor(Grid.x, Grid.y, Grid.span));
				}
				Ground->SetScalarParameterValue(TEXT("CanopyStrength"), 1.f);
			}
			if (Stream->bIslandCanopy)
			{
				static const int32 MaskMode = []()
				{
					int32 Mode = 0;
					if (FParse::Param(FCommandLine::Get(),TEXT("AutoQA")))
					{
						FParse::Value(FCommandLine::Get(),TEXT("PelagosCanopyMask="),Mode);
					}
					return FMath::Clamp(Mode,0,4);
				}();
				Ground->SetVectorParameterValue(TEXT("MeadowView"), FLinearColor(0.f,float(TreeRangeM(0.)),-float(MaskMode),1.f));
				BindIslandCuts(Patch.Key,Ground);
			}
			static const bool bOldRiverbed = FParse::Param(FCommandLine::Get(), TEXT("PriorRiverbed"));
			if (bOldRiverbed) { Ground->SetScalarParameterValue(TEXT("BedStrength"),0.f); }
			static const bool bOldErg = FParse::Param(FCommandLine::Get(), TEXT("PriorDunes"));
			if (bOldErg) { Ground->SetScalarParameterValue(TEXT("ErgStrength"),0.f); }
			// Biome scans supply textures to the ground. Replacing the MID
			// here would discard its erosion, patch frame and other layers.
			UMaterialInterface* FinalChunkMat = Ground;
#if !UE_BUILD_SHIPPING
			// A diagnostic reference for GPU cost. Keep geometry, depth, instance
			// distribution, render settings and the complete map upload unchanged.
			static const bool bMeasureGround = FParse::Param(FCommandLine::Get(), TEXT("AutoQA"))
				&& FParse::Param(FCommandLine::Get(), TEXT("ReferenceGroundCost"));
			if (bMeasureGround)
			{
				FinalChunkMat = UMaterial::GetDefaultMaterial(MD_Surface);
			}
#endif
			Chunk->SetMaterial(0, FinalChunkMat);
		}
	};

	FPlanetPatch Patch;
	if (!bHasCamera) { PatchesLeft = FMath::Max(PatchesLeft, 16); }
	while (PatchesLeft > 0 && (!bHasCamera || FPlatformTime::Seconds() < PatchDeadline)
		&& Stream->Patches.Dequeue(Patch))
	{
		if (Patch.bFine)
		{
			RefiningChunks.Remove(Patch.Key);
			const TObjectPtr<UProceduralMeshComponent>* Stands = ShownChunks.Find(Patch.Key);
			UMaterialInstanceDynamic* Ground = Stands && *Stands ? Cast<UMaterialInstanceDynamic>((*Stands)->GetMaterial(0)) : nullptr;
			if (Ground && !Patch.DetailMips.IsEmpty())
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SpaceUploadRelief);
				--PatchesLeft;
				const CountryGround::FPast Past = CountryGround::PastOf(Ground);
				Ground->SetTextureParameterValue(TEXT("Detail"), CountryGround::Picture(Patch.DetailMips, Patch.DetailSize));
				if (!Patch.ErosionMips.IsEmpty()) { Ground->SetTextureParameterValue(TEXT("Erosion"), CountryGround::Picture(Patch.ErosionMips, Patch.DetailSize)); }
				Ground->SetScalarParameterValue(TEXT("Texels"), static_cast<float>(Patch.DetailSize));
				CountryGround::GoOver(Ground, Past);
				FineChunks.Add(Patch.Key, Patch.DetailSize);
			}
			if (FFineKept* Had = Stream->FineKept.Find(Patch.Key); Had && Had->Size >= Patch.DetailSize) { Had->Used = FPlatformTime::Seconds(); }
			else if (!Patch.DetailMips.IsEmpty())
			{
				FFineKept& Kept = Stream->FineKept.FindOrAdd(Patch.Key);
				Kept.Size = Patch.DetailSize; Kept.Used = FPlatformTime::Seconds();
				Kept.Detail = MoveTemp(Patch.DetailMips); Kept.Erosion = MoveTemp(Patch.ErosionMips);
				int64 All = 0; for (const auto& One : Stream->FineKept) { All += One.Value.Bytes(); }
				while (All > 160ll << 20)
				{
					uint64 Oldest = 0; double Since = 1.e30;
					for (const auto& One : Stream->FineKept) { if (One.Value.Used < Since) { Since = One.Value.Used; Oldest = One.Key; } }
					All -= Stream->FineKept[Oldest].Bytes(); Stream->FineKept.Remove(Oldest);
				}
			}
			continue;
		}
		if (Patch.bPictures)
		{
			SharpeningChunks.Remove(Patch.Key);
			const TObjectPtr<UProceduralMeshComponent>* Stands = ShownChunks.Find(Patch.Key);
			if (!Stands) { Stands = ReadyChunks.Find(Patch.Key); }
			UMaterialInstanceDynamic* Ground = Stands && *Stands && DraftChunks.Contains(Patch.Key) ? Cast<UMaterialInstanceDynamic>((*Stands)->GetMaterial(0)) : nullptr;
			DraftChunks.Remove(Patch.Key);
			if (Ground && !Patch.CountryMips.IsEmpty() && !Patch.DetailMips.IsEmpty())
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SpaceUploadPictures);
				--PatchesLeft;
				const CountryGround::FPast Past = CountryGround::PastOf(Ground);
				Ground->SetTextureParameterValue(TEXT("Detail"), CountryGround::Picture(Patch.DetailMips, Patch.DetailSize));
				if (!Patch.ErosionMips.IsEmpty()) { Ground->SetTextureParameterValue(TEXT("Erosion"), CountryGround::Picture(Patch.ErosionMips, Patch.DetailSize)); }
				Ground->SetScalarParameterValue(TEXT("Texels"), static_cast<float>(Patch.DetailSize));
				CountryGround::Bind(Ground, Patch, VisualConfig.Archetype, Model->radiusM(), CountryGround::GrassM(), FarWoods::GroundReachM(this, TreeRangeM(0.)));
				CountryGround::BindStanding(Ground, this, Layers.IsEmpty() ? 0 : Layers[0].CellLevel, planet::unpackNodeId(Patch.Key)); CountryGround::BindBlades(Ground, this, planet::unpackNodeId(Patch.Key));
				CountryGround::GoOver(Ground, Past);
			}
			continue;
		}
		UProceduralMeshComponent* Standing = nullptr; // the coarse one, whose place the whole one takes
		if (Patch.bWhole)
		{
			SharpeningChunks.Remove(Patch.Key);
			const bool bAwaited = CoarseChunks.Remove(Patch.Key) > 0;
			if (double Since = 0.; CoarseSince.RemoveAndCopyValue(Patch.Key, Since))
			{
				const double Waited = FPlatformTime::Seconds() - Since;
				++GCoarseWait.Many;
				GCoarseWait.Sum += Waited;
				GCoarseWait.Longest = FMath::Max(GCoarseWait.Longest, Waited);
			}
			DraftChunks.Remove(Patch.Key);
			const TObjectPtr<UProceduralMeshComponent>* Stands = ShownChunks.Find(Patch.Key);
			if (!Stands) { Stands = ReadyChunks.Find(Patch.Key); }
			Standing = Stands ? Stands->Get() : nullptr;
			if (!bAwaited || !Standing) { continue; }
		}
		else
		{
			PendingChunks.Remove(Patch.Key);
			if (!WantedChunks.Contains(Patch.Key) || ShownChunks.Contains(Patch.Key) || ReadyChunks.Contains(Patch.Key))
			{
				continue;
			}
		}
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceUploadPatch);
		const double BeginPatch = FPlatformTime::Seconds();
		LoadCosts::Us[LoadCosts::Landing] += LoadCosts::Now() - Patch.MadeUs;
		--PatchesLeft;
		UProceduralMeshComponent* Chunk = Standing ? Standing : NewObject<UProceduralMeshComponent>(this);
		if (!Standing)
		{
			Chunk->SetMobility(EComponentMobility::Movable);
			Chunk->SetupAttachment(Root);
		}
		// Each patch sits at its own origin, so its vertices are small numbers however large the planet is.
		Chunk->SetRelativeLocation(Patch.OriginCm);
		// The two finest levels, which is the ground within a stone's throw of the camera, are
		// solid: things can stand on them and be hit. Their collision is prepared off the game thread.
		const int32 PatchLevel = static_cast<int32>(planet::unpackNodeId(Patch.Key).level);
		const bool bSolid = PatchLevel >= FootLevel - 1;
		Chunk->bUseAsyncCooking = true;
		Chunk->SetCollisionObjectType(ECC_WorldStatic);
		Chunk->SetCollisionResponseToAllChannels(ECR_Block);
		Chunk->SetCollisionEnabled(bSolid ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
		Chunk->SetCanEverAffectNavigation(false);
		// Procedural terrain isn't in Lumen's surface cache; skip unnecessary indirect/SDF/far-shadow passes,
		// and treat terrain patches as background for occlusion queries so hardware occlusion precision limits
		// on remote planets (10^11-10^12 cm LWC coordinates) NEVER falsely cull chunks into checkerboard holes,
		// while still acting as occluders (bUseAsOccluder=true) for hidden forests/cover behind ridges.
		Chunk->bAffectDynamicIndirectLighting = false;
		Chunk->bAffectDistanceFieldLighting = false;
		Chunk->bCastFarShadow = false;
		Chunk->bNeverDistanceCull = true;
		Chunk->bTreatAsBackgroundForOcclusion = true;
		Chunk->SetBoundsScale(1.4f);
		// The planet-wide shells share too many pages with the sky for VSM, so only the finer rings of tiles may cast a shadow, and until now none did: what looked like the shadow of a hill was
		// that of the trees on it, and at a low sun a bare crest or a missing square of wood left a straight lane of light across the whole valley (seen from 1,500 m, 30 December).
		// -HillShadows: every tile of up to six kilometres casts, those with water too (the engine never lets water itself cast). Until seen. -SunRidges=n: the n finest rings, none with water.
		static const bool bHills = FParse::Param(FCommandLine::Get(), TEXT("HillShadows"));
		static const int32 ShadowRings = []()
		{
			int32 Depth = 0;
			if (!FParse::Value(FCommandLine::Get(), TEXT("SunRidges="), Depth) && FParse::Param(FCommandLine::Get(), TEXT("HillShadows"))) { Depth = 9; }
			return FMath::Clamp(Depth, 0, 12); // (-HillShadows -SunRidges=11: tiles of up to 25 km too, so that a crest does not begin to cast when it is already near)
		}();
		static const bool bSkipAirless = FParse::Param(FCommandLine::Get(), TEXT("BareNoShadow"));
		Chunk->SetCastShadow(ShadowRings > 0 && PatchLevel > FootLevel - ShadowRings
			&& (bHills || Patch.SeaVertices.IsEmpty()) && !(bBare && bSkipAirless));
		Chunk->bUseAsOccluder = true;
		// Hidden until the whole set it belongs to is ready.
		if (!Standing) { Chunk->SetVisibility(false); }
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceUploadSection);
			if (!Standing) { Chunk->RegisterComponent(); }
			Chunk->CreateMeshSection_LinearColor(0, Patch.Vertices, Patch.Triangles, Patch.Normals, Patch.UV0, Patch.UV1, Patch.UV2,
				Patch.UV3, Patch.Weights, NoTangents, bSolid, false);
		}
		const double GroundReady = FPlatformTime::Seconds();
		const CountryGround::FPast Past = Standing ? CountryGround::PastOf(Chunk->GetMaterial(0)) : CountryGround::FPast();
		ApplyMaps(Chunk, Patch);
		if (Standing) { CountryGround::GoOver(Cast<UMaterialInstanceDynamic>(Chunk->GetMaterial(0)), Past); }
		const double MapsReady = FPlatformTime::Seconds();
		if (!Patch.SeaVertices.IsEmpty())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceUploadSea);
			Chunk->CreateMeshSection_LinearColor(1, Patch.SeaVertices, Patch.SeaTriangles, Patch.SeaNormals,
				Patch.OceanAxis[0], Patch.OceanAxis[1], Patch.OceanAxis[2], Patch.CurrentMps, Patch.SeaColors,
				NoTangents, false, false);
			UMaterialInterface* ActiveSeaMat = (bUseOrbitSea && OrbitSeaMaterial)
				? static_cast<UMaterialInterface*>(OrbitSeaMaterial.Get())
				: (SeaDynamicMaterial ? static_cast<UMaterialInterface*>(SeaDynamicMaterial.Get()) : SeaMaterial.Get());
			if (ActiveSeaMat)
			{
				Chunk->SetMaterial(1, ActiveSeaMat);
			}
		}
		else if (Standing && Chunk->GetNumSections() > 1) { Chunk->ClearMeshSection(1); } // (its coarse middle dipped under water, this one does not)
		if (!Patch.RockVertices.IsEmpty())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceUploadRock);
			Chunk->CreateMeshSection_LinearColor(2, Patch.RockVertices, Patch.RockTriangles, Patch.RockNormals, Patch.RockMarks, Patch.RockTones,
				Patch.RockHeights, Patch.RockPlaces, Patch.RockColors, NoTangents, bSolid, false);
			Chunk->SetMaterial(2, Chunk->GetMaterial(0));
		}
		else if (Standing && Chunk->GetNumSections() > 2) { Chunk->ClearMeshSection(2); }
		if (Patch.FieldGround && Patch.FieldGround->later)
		{
			const auto Biomes = Stream->BiomeRegistry; // (kept alive by the tile: it is asked long after this upload)
			Patch.FieldGround->later->biomes = std::shared_ptr<const planet::BiomeRegistry>(Biomes.Get(), [Biomes](const planet::BiomeRegistry*) {});
		}
		if (FieldMode && FieldMode != 3 && Patch.FieldGround) { FieldGround.Add(Patch.Key, MoveTemp(Patch.FieldGround)); }
		FineChunks.Remove(Patch.Key); // (new pictures, plain ones)
		if (Patch.Slim.Mesh)
		{
			Stream->Slims.Add(Patch.Key, MoveTemp(Patch.Slim));
			if (Stream->Slims.Num() > ShownChunks.Num() + ReadyChunks.Num() + 100)
			{
				const auto Gone = [&](const uint64 Key) { return Key != Patch.Key && !ShownChunks.Contains(Key) && !ReadyChunks.Contains(Key); };
				for (auto It = Stream->Slims.CreateIterator(); It; ++It) { if (Gone(It.Key())) { It.RemoveCurrent(); } }
				for (auto It = FineChunks.CreateIterator(); It; ++It) { if (Gone(It.Key())) { It.RemoveCurrent(); } }
			}
		}
		if (Patch.Drawn)
		{
			Stream->Drawn.Add(Patch.Key, MoveTemp(Patch.Drawn));
			if (Standing && Chunk->IsVisible()) { SeatWoods(MakeArrayView(&Patch.Key, 1)); }
			if (Stream->Drawn.Num() > ShownChunks.Num() + ReadyChunks.Num() + 200)
			{
				for (auto It = Stream->Drawn.CreateIterator(); It; ++It) { if (It.Key() != Patch.Key && !ShownChunks.Contains(It.Key()) && !ReadyChunks.Contains(It.Key())) { It.RemoveCurrent(); } }
			}
		}
		if (!Standing)
		{
			if (FlightTiles() || LandForWoods()) { LandErrors.Add(Patch.Key, Patch.Error); }
			ReadyChunks.Add(Patch.Key, Chunk);
			LandedUs.Add(Patch.Key, LoadCosts::Now());
			if (Patch.bDraft) { DraftChunks.Add(Patch.Key); }
			else { DraftChunks.Remove(Patch.Key); }
			if (Patch.bCoarse) { CoarseChunks.Add(Patch.Key); CoarseSince.Add(Patch.Key, FPlatformTime::Seconds()); }
			else { CoarseChunks.Remove(Patch.Key); }
		}
		if (bTraceUploads && FPlatformTime::Seconds() - BeginPatch > .006)
		{
			UE_LOG(LogTemp, Display, TEXT("[planet-work] level=%d solid=%d size=%d ground=%.2f maps=%.2f sea=%.2f ms"),
				PatchLevel, bSolid, Patch.DetailSize, (GroundReady-BeginPatch)*1000., (MapsReady-GroundReady)*1000.,
				(FPlatformTime::Seconds()-MapsReady)*1000.);
		}
	}

	// A cell goes down once the ground under it is what it is meant to be. (On a coarse stand-in its stones hung in the air until the
	// fine ground came.)
	static const bool bLooseCover = FParse::Param(FCommandLine::Get(), TEXT("LooseCover"));
	// Whether trees would stand in the air: a tile that is late cuts the tops off ridges, and a strip of sky showed under the wood. Asked at five places of the cell, against the tile that lies there; anew only
	// when another tile does. Where no finer one is due the trees stand as they are. (Two points of the screen are let pass.)
	struct FHang { uint32 Tiles = 0; bool bHangs = false; };
	static TMap<uint64, FHang> Hang;
	static const planet::TerrainModel* HangOn = nullptr;
	// (The home planet is asked in every picture too, however far away. What is known here belongs to the world that has woods about the eye; each other one wiped it out again.)
	const bool bOurs = !Layers.IsEmpty() && !Layers[0].Wanted.IsEmpty();
	if (Hang.Num() > 4000 || (bOurs && HangOn != Model.Get())) { Hang.Reset(); HangOn = Model.Get(); }
	int32 Fresh = 0;
	// (-FirmWoods: asked where trees really stand, at the highest of every sixteenth of the cell, also where no finer land is due and at the far corners of a cell whose near edge is right. The wood stays painted there until its land is right.
	// Until seen.)
	static const bool bFirm = PlanetUnreal::Bundled(TEXT("FirmWoods"));
	using FSpots = TArray<planet::Vec3d, TInlineAllocator<24>>;
	static TMap<uint64, planet::ChunkMeshParams> TilePlans; // (how a tile is drawn; judging it costs eighty questions to the land)
	static const planet::TerrainModel* PlansOn = nullptr; // (they were thrown away whenever Hang was empty, and since trees are asked one by one it always is: eighty questions again for every tile, in every picture)
	if (TilePlans.Num() > 6000 || (bOurs && PlansOn != Model.Get())) { TilePlans.Reset(); PlansOn = Model.Get(); }
	static TMap<uint64, FSpots> TreeSpots;
	if (TreeSpots.Num() > 12000) { TreeSpots.Reset(); }
	// How far the land is drawn below each of those trees is kept, and asked again only under a tree whose tile has changed: by whole cells, three to a picture, the standing woods took every turn while land
	// streamed in, and up to three hundred made squares waited over ground that had long been right (seen on 29 December). A picture gives it a millisecond, half of that to the woods that stand.
	struct FFooting { TArray<uint32, TInlineAllocator<24>> Tile; TArray<float, TInlineAllocator<24>> Land, Gap; int32 Tops = MAX_int32; }; // (from Tops on: the lowest trees, which can only be buried)
	static TMap<uint64, FFooting> Footings;
	static const planet::TerrainModel* FootingsOn = nullptr;
	if (Footings.Num() > 6000 || (bOurs && FootingsOn != Model.Get())) { Footings.Reset(); FootingsOn = Model.Get(); }
	double JudgedS = 0.;
	double WorstGapM = 0.;
	// One such question can take ten milliseconds, and until all were answered each picture asked at least one: nothing was left for planting. Now a worker answers for a whole square at once and the picture only
	// takes the answers in. (-PriorJudging: as before.)
	static const bool bAside = !FParse::Param(FCommandLine::Get(), TEXT("PriorJudging"));
	struct FAsked { int32 K = 0; uint32 Lies = 0; planet::NodeId Tile; bool bCoarse = false; planet::Vec3d At; float Land = MAX_flt, Gap = 0.f; };
	struct FAnswer { const planet::TerrainModel* On = nullptr; uint64 Key = 0; int32 Of = 0; TArray<FAsked> Spots; };
	static const TSharedRef<TQueue<FAnswer, EQueueMode::Mpsc>, ESPMode::ThreadSafe> Answers = MakeShared<TQueue<FAnswer, EQueueMode::Mpsc>, ESPMode::ThreadSafe>();
	static TSet<uint64> Judging;
	static int32 AtJudging = 0;
	for (FAnswer One; bAside && bOurs && Answers->Dequeue(One);)
	{
		--AtJudging;
		if (One.On != Model.Get()) { continue; }
		Judging.Remove(One.Key);
		FFooting* Known = Footings.Find(One.Key);
		if (!Known || Known->Tile.Num() != One.Of) { continue; }
		for (const FAsked& Spot : One.Spots) { Known->Land[Spot.K] = Spot.Land; Known->Gap[Spot.K] = Spot.Gap; Known->Tile[Spot.K] = Spot.Lies; }
	}
	static const planet::TerrainModel* JudgingOn = nullptr;
	if (bOurs && JudgingOn != Model.Get()) { Judging.Reset(); JudgingOn = Model.Get(); }
	const auto AskAside = [&](const uint64 Key, const FFooting& Known, const FSpots& At)
	{
		if (AtJudging >= 3 || Judging.Contains(Key)) { return; }
		TArray<FAsked> Spots;
		for (int32 K = 0; K < At.Num(); ++K)
		{
			const int32 Level = TerrainDepthAt(At[K]);
			if (Level == INDEX_NONE || Level >= MaxLevel - 1) { continue; }
			const planet::NodeId Tile = planet::nodeContaining(At[K], Level);
			const bool bCoarse = CoarseChunks.Contains(planet::packNodeId(Tile));
			const uint32 Lies = 2u * uint32(Level) + (bCoarse ? 1u : 0u) + 1u;
			if (Known.Tile[K] != Lies) { Spots.Add({K, Lies, Tile, bCoarse, At[K], Known.Land[K]}); }
		}
		if (Spots.IsEmpty()) { return; }
		Judging.Add(Key); ++AtJudging;
		UE::Tasks::Launch(UE_SOURCE_LOCATION, [Land = Model, Into = Answers, Key, Of = At.Num(), Spots = MoveTemp(Spots)]() mutable
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SpaceJudgeWood);
			TMap<uint64, planet::ChunkMeshParams> Plans;
			for (FAsked& Spot : Spots)
			{
				const uint64 TileKey = planet::packNodeId(Spot.Tile);
				const planet::ChunkMeshParams* Drawn = Plans.Find(TileKey);
				planet::ChunkMeshParams Plan = Drawn ? *Drawn : Plans.Add(TileKey, planet::strataLandscape(*Land, Spot.Tile));
				if (Plan.strataEdge > 0 && Spot.bCoarse) { Plan.resolution = Plan.strataEdge; }
				if (Spot.Land == MAX_flt) { Spot.Land = float(Land->heightAt(Spot.At, 8.)); }
				Spot.Gap = Spot.Land - float(planet::drawnLandM(*Land, Spot.Tile, Plan, Spot.At));
			}
			Into->Enqueue({Land.Get(), Key, Of, MoveTemp(Spots)});
		}, UE::Tasks::ETaskPriority::BackgroundHigh);
	};
	const auto StandsWell = [&](const uint64 Key, const FSpots& At, const double UntilS, const double Slack = 1., const bool bBuried = false) // 0 yes, 1 no, 2 not known yet
	{
		FFooting& Known = Footings.FindOrAdd(Key);
		if (Known.Tile.Num() != At.Num()) { Known.Tile.Init(0, At.Num()); Known.Land.Init(MAX_flt, At.Num()); Known.Gap.Init(0.f, At.Num()); }
		if (bAside) { AskAside(Key, Known, At); }
		bool bOpen = false;
		int32 Under = 0;
		// The tile that keeps trees waiting: it comes first, and if nothing finer is due there it goes a step finer.
		const auto Blame = [&](const planet::Vec3d& Spot, const uint64 TileKey, const int32 Level, const bool bCoarse)
		{
			const planet::Vec3d Off = Spot * planet::length(StreamEyeM) - StreamEyeM;
			const double Far = planet::length(Off);
			if (!LandForWoods() || Far > 6500. || PlanetUnreal::Direction(Off).Dot(StreamLook) < .5 * Far) { return; }
			Stream->WoodFaults.Add(TileKey, FPlatformTime::Seconds());
			if (!bCoarse && Level < MaxLevel - 1 && Stream->FinerLand.Num() < 400 && !Stream->FinerLand.Contains(TileKey) && !IsGroundToCome(Spot)) { Stream->FinerLand.Add(TileKey); Stream->bFinerNew = true; }
		};
		for (int32 K = 0; K < At.Num(); ++K)
		{
			const int32 Level = TerrainDepthAt(At[K]);
			if (Level == INDEX_NONE) { return 1; }
			const planet::NodeId Tile = planet::nodeContaining(At[K], Level);
			const uint64 TileKey = planet::packNodeId(Tile);
			const bool bCoarse = CoarseChunks.Contains(TileKey);
			const uint32 Lies = 2u * uint32(Level) + (bCoarse ? 1u : 0u) + 1u;
			if (Known.Tile[K] != Lies)
			{
				if (Level >= MaxLevel - 1) { Known.Gap[K] = 0.f; } // (the finest tiles are the land itself)
				else
				{
					if (bAside || JudgedS > UntilS) { bOpen = true; continue; }
					const double From = FPlatformTime::Seconds();
					const planet::ChunkMeshParams* Drawn = TilePlans.Find(TileKey);
					planet::ChunkMeshParams Plan = Drawn ? *Drawn : TilePlans.Add(TileKey, planet::strataLandscape(*Model, Tile));
					if (Plan.strataEdge > 0 && bCoarse) { Plan.resolution = Plan.strataEdge; }
					if (Known.Land[K] == MAX_flt) { Known.Land[K] = float(Model->heightAt(At[K], 8.)); }
					Known.Gap[K] = Known.Land[K] - float(planet::drawnLandM(*Model, Tile, Plan, At[K]));
					JudgedS += FPlatformTime::Seconds() - From;
				}
				Known.Tile[K] = Lies;
			}
			if (Known.Gap[K] > Slack * FMath::Max(3., .0024 * planet::length(At[K] * planet::length(StreamEyeM) - StreamEyeM))) { WorstGapM = Known.Gap[K]; Blame(At[K], TileKey, Level, bCoarse); return 1; } // (two and a half points of the screen)
			// (A low place far under the drawn land: its trees lie buried. Such a tile comes first, whether they stand or wait; with half of the eight buried the square stays painted until then.)
			if (K >= Known.Tops && -Known.Gap[K] > 2.5 * FMath::Max(3., .0024 * planet::length(At[K] * planet::length(StreamEyeM) - StreamEyeM))) { Blame(At[K], TileKey, Level, bCoarse); if (bBuried && ++Under > 3) { return 1; } }
		}
		return bOpen ? 2 : 0;
	};
	static const bool bByTrees = bFirm && !FParse::Param(FCommandLine::Get(), TEXT("PriorFooting"));
	const auto Hangs = [&](const planet::NodeId& Node, const double Away)
	{
		if (const FSpots* Trees = bByTrees ? TreeSpots.Find(planet::packNodeId(Node)) : nullptr) { return StandsWell(planet::packNodeId(Node), *Trees, .001) != 0; }
		const planet::NodeBounds Box = planet::nodeBounds(Node);
		constexpr double Places[5][2] = {{.5, .5}, {.15, .15}, {.85, .15}, {.15, .85}, {.85, .85}};
		const uint64 Key = planet::packNodeId(Node);
		FSpots At; TArray<int32, TInlineAllocator<16>> Lies; uint32 Tiles = 1; bool bToCome = false;
		if (const FSpots* Trees = bFirm ? TreeSpots.Find(Key) : nullptr) { At = *Trees; }
		else { for (const auto& Place : Places) { At.Add(planet::faceUvToDirection(Node.face, Box.u0 + Place[0] * Box.size, Box.v0 + Place[1] * Box.size)); } }
		for (const planet::Vec3d& Spot : At)
		{
			const int32 Level = TerrainDepthAt(Spot);
			if (Level == INDEX_NONE) { return true; }
			Lies.Add(Level);
			Tiles = Tiles * 33 + uint32(Level) + (bFirm && CoarseChunks.Contains(planet::packNodeId(planet::nodeContaining(Spot, Level))) ? 17 : 0);
			bToCome |= IsGroundToCome(Spot);
		}
		if (bFirm) { Tiles = Tiles * 33 + uint32(FMath::Clamp(Away * .001, 0., 15.)); } // (what is a point on the screen from far off is a gap from near)
		else if (!bToCome) { return false; }
		if (const FHang* Known = Hang.Find(Key); Known && Known->Tiles == Tiles) { return Known->bHangs; }
		if (++Fresh > (bFirm ? 3 : 6) || (bAside && JudgedS > .001)) { Fresh = FMath::Max(Fresh, 100); return true; } // (the rest in the next pictures)
		const double From = FPlatformTime::Seconds();
		ON_SCOPE_EXIT { JudgedS += FPlatformTime::Seconds() - From; };
		bool bHangs = false;
		for (int32 K = 0; K < At.Num() && !bHangs; ++K)
		{
			if (bFirm && Lies[K] >= MaxLevel - 1) { continue; } // (the finest tiles are the land itself)
			const planet::NodeId Tile = planet::nodeContaining(At[K], Lies[K]);
			double Drawn = 0.;
			if (bFirm)
			{
				const uint64 TileKey = planet::packNodeId(Tile);
				const planet::ChunkMeshParams* Known = TilePlans.Find(TileKey);
				planet::ChunkMeshParams Plan = Known ? *Known : TilePlans.Add(TileKey, planet::strataLandscape(*Model, Tile));
				if (Plan.strataEdge > 0 && CoarseChunks.Contains(TileKey)) { Plan.resolution = Plan.strataEdge; }
				Drawn = planet::drawnLandM(*Model, Tile, Plan, At[K]);
			}
			else
			{
			const planet::NodeBounds Area = planet::nodeBounds(Tile);
			const planet::FaceUv Uv = planet::directionToFaceUv(At[K]);
			const int32 Cells = planet::landscapeResolution(*Model, Tile);
			const double Wave = planet::shownWavelengthM(*Model, Tile, Cells), X = FMath::Clamp((Uv.u - Area.u0) / Area.size, 0., 1.) * Cells, Y = FMath::Clamp((Uv.v - Area.v0) / Area.size, 0., 1.) * Cells;
			const int32 I = FMath::Min(Cells - 1, int32(X)), J = FMath::Min(Cells - 1, int32(Y));
			const auto High = [&](const int32 A, const int32 B) { return Model->heightDrawn(planet::faceUvToDirection(Tile.face, Area.u0 + Area.size * A / Cells, Area.v0 + Area.size * B / Cells), Wave); };
			Drawn = FMath::Lerp(FMath::Lerp(High(I, J), High(I + 1, J), X - I), FMath::Lerp(High(I, J + 1), High(I + 1, J + 1), X - I), Y - J);
			}
			const double Far = bFirm ? planet::length(At[K] * planet::length(StreamEyeM) - StreamEyeM) : Away;
			bHangs = Model->heightAt(At[K], 8.) - Drawn > FMath::Max(3., (bFirm ? .0024 : .0012) * Far); // (-FirmWoods: two and a half points of the screen)
		}
		Hang.Add(Key, {Tiles, bHangs});
		return bHangs;
	};
	const auto MaySeat = [&](const FPlanetCell& Of)
	{
		if (Of.Feet.IsEmpty()) { return false; }
		if (Of.Built < 0)
		{
			const double Reach = 75. * Layers[0].CellEdgeM + 5000.;
			const FBox Around(Of.OriginCm - FVector(Reach), Of.OriginCm + FVector(Reach));
			Of.Built = 0;
			for (const FClearing& One : Clearings) { if (One.WorldBounds.Intersect(Around)) { Of.Built = 1; break; } }
		}
		return Of.Built == 0;
	};
	const auto Waits = [&](const FPlanetCell& Of)
	{
		if (bLooseCover || !Model->nature() || !Layers.IsValidIndex(Of.Layer) || !Layers[Of.Layer].Wanted.Contains(Of.Key)) { return false; }
		const planet::NodeId Node = planet::unpackNodeId(Of.Key);
		const planet::NodeBounds Box = planet::nodeBounds(Node);
		if (Of.Layer == 0 && MaySeat(Of))
		{
			// (Trees that stand on the drawn land wait for no better one, only for some land that is not absurdly coarse from where the eye is. Within 300 m it has to lie within a hand's breadth
			// of the true one, a tile of 200 m, for there a tree that goes up or down with its land is seen. Behind the camera any land will do: in l56land_1 a finished wood stood out for twenty
			// seconds because one far corner, or a square a little behind, was still a tile of three kilometres. From 176 m up nothing nearer than 300 m is in the picture any more: it begins some 35
			// degrees under the level line. In l59air_1, 298 m up, the first square of the view stayed painted for half a minute over a tile that nobody could see it move with.)
			// (On a landing, land as fine as that often came only with the touch-down: a wood that was ready all the way down stayed away, and then stood round the ship at once: l61land_1, 1 January.
			// Above 60 m a tile of up to 800 m will do; it lies a metre or two from the truth, and trees that go up or down by so much are the smaller fault. -PriorNearWait: as before.)
			static const bool bNearWait = FParse::Param(FCommandLine::Get(), TEXT("PriorNearWait"));
			const double NearEdgeM = !bNearWait && SeenFromM > 60. ? 800. : 210.;
			const bool bNearSeen = 1.7 * SeenFromM < 300.;
			const planet::FaceUv Eye = planet::directionToFaceUv(planet::normalized(StreamEyeM));
			constexpr double Places[5][2] = {{.5, .5}, {.02, .02}, {.98, .02}, {.02, .98}, {.98, .98}};
			for (int32 K = Eye.face == int(Node.face) ? -1 : 0; K < 5; ++K)
			{
				const double U = K < 0 ? FMath::Clamp((Eye.u - Box.u0) / Box.size, .02, .98) : Places[K][0], V = K < 0 ? FMath::Clamp((Eye.v - Box.v0) / Box.size, .02, .98) : Places[K][1];
				const planet::Vec3d Spot = planet::faceUvToDirection(Node.face, Box.u0 + U * Box.size, Box.v0 + V * Box.size), Off = Spot * planet::length(StreamEyeM) - StreamEyeM;
				const double Flat = planet::length(Off), Away = FMath::Max(SeenFromM, Flat);
				const int32 Lies = TerrainDepthAt(Spot);
				if (Lies == INDEX_NONE) { return true; }
				const double Edge = planet::nodeEdgeLengthM(planet::nodeContaining(Spot, Lies), Model->radiusM());
				const bool bNear = bNearSeen && Away < 300., bSeen = bNear || PlanetUnreal::Direction(Off).Dot(StreamLook) > .3 * Flat;
				if (bSeen && Edge > (bNear ? NearEdgeM : FMath::Max(SeenFirst() && SeenFromM > 200. ? 3200. : 0., 8. * Away))) { return true; } // (a tile of 3 km has points every 24 m)
			}
			return false;
		}
		// A cell of trees is hundreds of metres wide, and its far corners come among the last of the view: one stood on bare ground until then, and the whole
		// wood appeared at once. It waits only for the ground where the cell is nearest to the eye. (Seen in r21near, 25 Dec. -PriorTreesByNear: as before.)
		static const bool bTreesByNear = !FParse::Param(FCommandLine::Get(), TEXT("PriorTreesByNear"));
		if (bTreesByNear && Of.Layer == 0)
		{
			if (bByTrees && FlightWoods() && LandForWoods() && Of.PlaceLand.Num() == Of.Places.Num())
			{
				if (Of.Places.IsEmpty()) { return false; } // (not a tree on it: it waits for nothing)
				if (!TreeSpots.Contains(Of.Key))
				{
					TreeSpots.Add(Of.Key).Append(Of.Places);
					FFooting& Known = Footings.FindOrAdd(Of.Key);
					Known.Tile.Init(0, Of.Places.Num()); Known.Gap.Init(0.f, Of.Places.Num()); Known.Land = Of.PlaceLand; Known.Tops = Of.Tops;
				}
				double Away = 1.e30;
				for (int32 K = 0; K < Of.Places.Num(); ++K) { Away = FMath::Min(Away, planet::length(Of.Places[K] * (Model->radiusM() + Of.PlaceLand[K]) - StreamEyeM)); }
				if (Away > 450. + .15 * Layers[0].CellEdgeM) { return StandsWell(Of.Key, TreeSpots[Of.Key], .001, 1., true) != 0; }
			}
			else if (bFirm && FlightWoods() && !TreeSpots.Contains(Of.Key))
			{
				FSpots& Spots = TreeSpots.Add(Of.Key);
				double Highest[16]; planet::Vec3d Top[16];
				for (double& One : Highest) { One = -1.; }
				for (const TArray<FTransform>& Kind : Of.Transforms)
				{
					for (const FTransform& Tree : Kind)
					{
						const planet::Vec3d Stands = PlanetUnreal::ToPlanetPosition(Of.OriginCm + Tree.GetLocation()), Dir = planet::normalized(Stands);
						const planet::FaceUv Uv = planet::directionToFaceUv(Dir);
						const int32 Part = FMath::Clamp(int32(4. * (Uv.u - Box.u0) / Box.size), 0, 3) + 4 * FMath::Clamp(int32(4. * (Uv.v - Box.v0) / Box.size), 0, 3);
						if (const double High = planet::length(Stands); High > Highest[Part]) { Highest[Part] = High; Top[Part] = Dir; }
					}
				}
				for (int32 Part = 0; Part < 16; ++Part) { if (Highest[Part] > 0.) { Spots.Add(Top[Part]); } }
			}
			const planet::Vec3d Eye = planet::normalized(StreamEyeM);
			const planet::FaceUv At = planet::directionToFaceUv(Eye);
			if (FlightWoods())
			{
				// Far off nearly right ground is enough: a tile not much longer than its distance lies within a metre or two of the land, a point on the screen, and the trees stand
				// right already when the finer one comes. (Every tile in view was always one or two steps behind, so no wood was ever let down.)
				const planet::Vec3d Near = At.face != int(Node.face) ? planet::nodeCenterDirection(Node) : planet::faceUvToDirection(Node.face, FMath::Clamp(At.u, Box.u0, Box.u0 + Box.size), FMath::Clamp(At.v, Box.v0, Box.v0 + Box.size));
				const double Away = planet::length(Near * planet::length(StreamEyeM) - StreamEyeM);
				if (const int32 Lies = TerrainDepthAt(Near); Away > 450. && Lies != INDEX_NONE && planet::nodeEdgeLengthM(planet::nodeContaining(Near, Lies), Model->radiusM()) < 1.6 * Away) { return Hangs(Node, Away); }
				if (bFirm && Hangs(Node, Away)) { return true; }
			}
			if (At.face != int(Node.face)) { return IsGroundToCome(planet::nodeCenterDirection(Node)); }
			const planet::Vec3d Beside = planet::faceUvToDirection(Node.face, FMath::Clamp(At.u, Box.u0 + .02 * Box.size, Box.u0 + .98 * Box.size), FMath::Clamp(At.v, Box.v0 + .02 * Box.size, Box.v0 + .98 * Box.size));
			const bool bToCome = IsGroundToCome(Beside);
			if (const int32 Lies = bToCome && LandForWoods() ? TerrainDepthAt(Beside) : INDEX_NONE; Lies != INDEX_NONE) { Stream->WoodFaults.Add(planet::packNodeId(planet::nodeContaining(Beside, Lies)), FPlatformTime::Seconds()); }
			return bToCome;
		}
		// Rocks and outcrops also wait where the eye has come so near since the land was last asked for that finer ground is due: by the older list the coarse ground is final, and
		// a slab hung metres over a ridge in fast flight. At rest nothing is due that is not on the list, and nothing waits. (Not seen in the game yet: -RocksWithGround.)
		static const bool bWithGround = FParse::Param(FCommandLine::Get(), TEXT("RocksWithGround"));
		if (bWithGround && !WantedChunks.IsEmpty() && Of.Layer > 0 && Of.Layer < Layers.Num() - 1 && Stream->Kinds[Of.Layer - 1].bGeological)
		{
			const planet::Vec3d Middle = planet::nodeCenterDirection(Node), Off = Middle * planet::length(StreamEyeM) - StreamEyeM;
			const int32 Shown = TerrainDepthAt(Middle);
			if (Shown != INDEX_NONE && Shown < MaxLevel)
			{
				const planet::NodeId Tile = planet::nodeContaining(Middle, Shown);
				const double Edge = planet::nodeEdgeLengthM(Tile, Model->radiusM());
				const planet::Vec3d ToTile = planet::nodeCenterDirection(Tile) * planet::length(StreamEyeM) - StreamEyeM;
				// (A little inside the distance at which the tile is asked to split, so that rounding never leaves a cell waiting for what will not come.)
				if (planet::length(Off) < 2000. && planet::length(ToTile) < .95 * (.75 + TerrainLevels(*Model, Stream->bBuildWater, MaxLevel).splitDistanceFactor) * Edge) { return true; }
			}
		}
		for (const double U : {.1, .9}) { for (const double V : {.1, .9}) { if (IsGroundToCome(planet::faceUvToDirection(Node.face, Box.u0 + U * Box.size, Box.v0 + V * Box.size))) { return true; } } }
		return IsGroundToCome(planet::nodeCenterDirection(Node));
	};
	// Those that stand already, a few in each picture: hidden while their land is coarser than they were planted for, shown again when it is right.
	if (bFirm && FlightWoods() && Model->nature() && !Layers.IsEmpty() && !Layers[0].Cells.IsEmpty())
	{
		static TArray<uint64> Round;
		if (Round.IsEmpty()) { Layers[0].Cells.GetKeys(Round); }
		int32 Seated = 0;
		for (int32 Look = 0; Look < 12 && !Round.IsEmpty(); ++Look)
		{
			const uint64 Key = Round.Pop(EAllowShrinking::No);
			const auto* Standing = Layers[0].Cells.Find(Key);
			if (!Standing || Standing->IsEmpty()) { continue; }
			const planet::NodeId Node = planet::unpackNodeId(Key);
			const double Away = planet::length(planet::nodeCenterDirection(Node) * planet::length(StreamEyeM) - StreamEyeM);
			if (Stream->Seats.Contains(Key)) // (it hangs nowhere; but what was a point on the screen from far off is a gap from near)
			{
				// (Every tree of the squares near by was asked in every picture, for ever: ten milliseconds in a dense wood, more than planting has in all. In w61seeB, 31 December, made ferns
				// lay beside the queue for five minutes and not one went down. Now every tree once for each step nearer, and after that one of fifty.)
				const double Slack = FMath::Max(.3, .0012 * FMath::Max(Away, SeenFromM)), From = FPlatformTime::Seconds();
				const bool bAllOfThem = Slack < .7 && Slack < .8 * Stream->Seats[Key].Right;
				Stream->SeatMoved += SeatSquare(Key, bAllOfThem ? Slack : FMath::Max(.7, Slack));
				Stream->SeatS += FPlatformTime::Seconds() - From;
				if (bAllOfThem || ++Seated > 3) { break; }
				continue;
			}
			const int32 Before = Fresh;
			const FSpots* Trees = bByTrees && Away > 1200. ? TreeSpots.Find(Key) : nullptr;
			// Seven patches 6.5 to 8 km ahead went out and came back in one climb from Valehaven, and one of its sixteen highest trees three points over a tile was reason enough.
			// Hardly anybody sees that, a wood that goes out everybody. In view and nearer than 10 km it stays unless the land lies far below it. (-PriorKeepInView: as before.)
			static const bool bKeep = !FParse::Param(FCommandLine::Get(), TEXT("PriorKeepInView"));
			const bool bSeen = PlanetUnreal::Direction(planet::nodeCenterDirection(Node) * planet::length(StreamEyeM) - StreamEyeM).Dot(StreamLook) > .6 * Away;
			const bool bStoodSo = Standing->ContainsByPredicate([](const auto& One) { return One && One->IsVisible(); });
			const int32 Stands = Trees ? StandsWell(Key, *Trees, .0005, bKeep && bSeen && bStoodSo && Away < 10000. ? 2.5 : 1.) : 0;
			if (Stands == 2) { Round.Push(Key); break; } // (known in one of the next pictures)
			const bool bAir = Trees ? Stands == 1 : Away > 1200. && Hangs(Node, Away);
			if (Fresh > 3 && bAir && Before != Fresh) { break; } // (not asked, only put off)
			bool bTurned = false;
			for (const auto& Component : *Standing) { if (Component && Component->IsVisible() == bAir) { Component->SetVisibility(!bAir); bTurned = true; } }
			// (A film counts these: more than a few near ones in view would be popping of a new kind.)
			static const bool bTold = FString(FCommandLine::Get()).Contains(TEXT("-SeenLog="));
			if (bTurned && bTold)
			{
				const planet::Vec3d Off = planet::nodeCenterDirection(Node) * planet::length(StreamEyeM) - StreamEyeM;
				UE_LOG(LogTemp, Display, TEXT("[woods] a standing patch %s at %.0f m, %s, land %.0f m under its trees"), bAir ? TEXT("hidden") : TEXT("shown again"), Away, PlanetUnreal::Direction(Off).Dot(StreamLook) > .8 * Away ? TEXT("in view") : TEXT("out of view"), bAir ? WorstGapM : 0.);
			}
		}
	}
	// Where the next square of trees does not stand yet, the wood ended on a line as straight as a ruler. (-RaggedWoods: near such a side each tree has a distance of its own to it, up to a third of the
	// square, and what stands nearer waits. The painted wood runs on under it for as far. As soon as the next square stands all of them come, so a wood that has grown is not a tree
	// thinner for it, and nothing more has to be reckoned. Until seen.)
	static const bool bRagged = FParse::Param(FCommandLine::Get(), TEXT("RaggedWoods"));
	struct FEdgeTrees { TWeakObjectPtr<UHierarchicalInstancedStaticMeshComponent> Into; FVector OriginCm; TArray<FTransform> Trees; };
	struct FEdge { uint8 Bare = 0; TArray<FEdgeTrees> Parts; };
	static TMap<const APlanetActor*, TMap<uint64, FEdge>> AllEdges;
	TMap<uint64, FEdge>* Edges = bRagged && !Layers.IsEmpty() ? &AllEdges.FindOrAdd(this) : nullptr;
	const auto BareSides = [&](const uint64 Key) // 1, 2: before and behind in u, 4, 8: in v
	{
		const planet::NodeId Node = planet::unpackNodeId(Key);
		const uint32 Last = (1u << Node.level) - 1u;
		uint8 Bare = 0;
		for (int32 Side = 0; Side < 4; ++Side)
		{
			planet::NodeId Beside = Node;
			uint32& At = Side < 2 ? Beside.x : Beside.y;
			if (Side & 1 ? At >= Last : At == 0) { continue; } // (over an edge of the cube nothing waits)
			At += Side & 1 ? 1 : -1;
			if (!Layers[0].Cells.Contains(planet::packNodeId(Beside))) { Bare |= uint8(1 << Side); }
		}
		return Bare;
	};
	const auto Keeps = [&](const planet::NodeBounds& Box, const FVector& AtCm, const uint8 Bare)
	{
		const planet::Vec3d Dir = planet::normalized(PlanetUnreal::ToPlanetPosition(AtCm));
		const planet::FaceUv Uv = planet::directionToFaceUv(Dir);
		const double U = (Uv.u - Box.u0) / Box.size, V = (Uv.v - Box.v0) / Box.size, Off[4] = {U, 1. - U, V, 1. - V};
		double Nearest = 1.;
		for (int32 Side = 0; Side < 4; ++Side) { if (Bare & (1 << Side)) { Nearest = FMath::Min(Nearest, Off[Side]); } }
		if (Nearest >= .334) { return true; }
		// (Tongues and bays some 150 m wide, and every tree by its own lot.)
		const double Wave = planet::saturate(.5 + .9 * planet::gradientNoise3(Dir * (Model->radiusM() / 150.), 7717u));
		const double Lot = planet::hashToUnit(planet::mix64(uint64(FMath::RoundToInt64(AtCm.X)) * 73856093ull ^ uint64(FMath::RoundToInt64(AtCm.Y)) * 19349663ull ^ uint64(FMath::RoundToInt64(AtCm.Z)) * 83492791ull));
		return Nearest >= .333 * (.55 * Wave + .45 * Lot);
	};
	if (Edges)
	{
		// (Two squares a picture were too few where pictures are slow: from 3 km bare lanes lay straight through a wood that already stood on both sides of them, 29 December. Now as many as fit into
		// two milliseconds, and always two.)
		int32 Done = 0;
		const double Until = FPlatformTime::Seconds() + .002;
		for (auto It = Edges->CreateIterator(); It && (Done < 2 || FPlatformTime::Seconds() < Until); ++It)
		{
			if (!Layers[0].Cells.Contains(It.Key())) { It.RemoveCurrent(); continue; }
			FEdge& Edge = It.Value();
			const uint8 Bare = BareSides(It.Key()) & Edge.Bare; // (what stood once and has gone again takes no tree away)
			if (Bare == Edge.Bare) { continue; }
			bool bBusy = false;
			for (const FEdgeTrees& Part : Edge.Parts) { bBusy |= Part.Into.IsValid() && Part.Into->IsAsyncBuilding(); }
			if (bBusy) { continue; }
			Edge.Bare = Bare; ++Done;
			const planet::NodeBounds Box = planet::nodeBounds(planet::unpackNodeId(It.Key()));
			int32 Came = 0;
			for (FEdgeTrees& Part : Edge.Parts)
			{
				UHierarchicalInstancedStaticMeshComponent* Into = Part.Into.Get();
				if (!Into) { Part.Trees.Reset(); continue; }
				TArray<FTransform> Comes;
				for (int32 I = Part.Trees.Num() - 1; I >= 0; --I)
				{
					if (!Bare || Keeps(Box, Part.OriginCm + Part.Trees[I].GetLocation(), Bare)) { Comes.Add(Part.Trees[I]); Part.Trees.RemoveAtSwap(I, 1, EAllowShrinking::No); }
				}
				if (Comes.IsEmpty()) { continue; }
				ApplyClearingsToTransforms(Part.OriginCm, Comes, Into, true, true, nullptr, Into->GetInstanceCount());
				Into->AddInstances(Comes, false, false, false);
				Into->BuildTreeIfOutdated(true, false);
				Into->MarkRenderStateDirty();
				Came += Comes.Num();
			}
			Layers[0].CellInstances.FindOrAdd(It.Key()) += Came;
			TreeCount += Came;
			if (!Bare) { It.RemoveCurrent(); }
		}
	}
	int32 Asked = 0;
	const auto Next = [&](FPlanetCell& Into)
	{
		for (; Asked < Stream->Held.Num(); ++Asked)
		{
			if (Waits(Stream->Held[Asked])) { continue; }
			Into = MoveTemp(Stream->Held[Asked]);
			Stream->Held.RemoveAt(Asked, 1, EAllowShrinking::No);
			return true;
		}
		while (Stream->Cells.Dequeue(Into))
		{
			if (!Waits(Into)) { return true; }
			Stream->Held.Add(MoveTemp(Into));
			Asked = Stream->Held.Num();
		}
		return false;
	};
	FPlanetCell Cell;
	// (Land and standing woods come first, but they never take all of it. A single tile judged for the trees on it costs up to ten milliseconds, and without the seated woods too 380 of 632 cells
	// round the feet lay made and never went down: w61priorB, 31 December.)
	static double LateS = 0., LateMost = 0.; static int32 LateSaid = 0, LatePictures = 0;
	const double CellsFrom = FPlatformTime::Seconds(), CellsUntil = FMath::Max(Deadline, CellsFrom + FMath::Max(.002, .6 * (Deadline - Now)));
	if (bTraceUploads)
	{
		LateS += CellsFrom - Now; LateMost = FMath::Max(LateMost, CellsFrom - Now); LatePictures += CellsFrom > Deadline;
		if (++LateSaid == 120) { UE_LOG(LogTemp, Display, TEXT("[planting] before the plants' turn %.1f ms of each picture, at most %.1f; %d of 120 pictures had nothing left for them"), LateS / .12, LateMost * 1000., LatePictures); LateS = LateMost = 0.; LateSaid = LatePictures = 0; }
	}
	while (CellsLeft > 0 && FPlatformTime::Seconds() < CellsUntil && Next(Cell))
	{
		if (!Layers.IsValidIndex(Cell.Layer))
		{
			continue;
		}
		FLayer& Layer = Layers[Cell.Layer];
		Layer.Pending.Remove(Cell.Key);
		const bool bAgain = Cell.Layer == 0 && !Cell.bByNet && NetTrees.Contains(Cell.Key); // the same trees, now on the land itself
		if (!Layer.Wanted.Contains(Cell.Key) || (Layer.Cells.Contains(Cell.Key) && !bAgain))
		{
			continue;
		}
		const bool bStood = Layer.Cells.Contains(Cell.Key);
		if (bAgain && Layer.Cells.Contains(Cell.Key))
		{
			// (Those on the net stay for some pictures more, until the new ones are surely drawn.)
			TreeCount -= Layer.CellInstances.FindRef(Cell.Key);
			LeavingTrees.Emplace(GFrameCounter + 8, MoveTemp(Layer.Cells[Cell.Key]));
			Layer.Cells.Remove(Cell.Key); Layer.CellInstances.Remove(Cell.Key);
		}
		if (Cell.Layer == 0) { if (Cell.bByNet) { NetTrees.Add(Cell.Key); } else { NetTrees.Remove(Cell.Key); } }
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceUploadCover);
		const double BeginCell = FPlatformTime::Seconds();
		const bool bTrees = Cell.Layer == 0;
		const bool bTrunks = Cell.Layer == Layers.Num() - 1;
		const FCoverKind* Kind = bTrees || bTrunks ? nullptr : &Stream->Kinds[Cell.Layer - 1];
		TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>>& Components = Layer.Cells.Add(Cell.Key);
		int32 Total = 0;
		FWoodSeat* Seat = nullptr;
		if (bTrees)
		{
			Stream->Seats.Remove(Cell.Key);
			if (!Edges && MaySeat(Cell)) { Seat = &Stream->Seats.Add(Cell.Key); }
			++WoodTimes::Shown; WoodTimes::WaitedUs += LoadCosts::Now() - Cell.MadeUs;
		}
		uint64 SeatTile = MAX_uint64;
		const bool bHoldLate = bTrees && HoldsLateTrees();
		int32 LateHeld = 0;
		uint8 Bare = 0;
		if (Edges && bTrees)
		{
			Edges->Remove(Cell.Key);
			// (Near the eye a square stands whole at once.)
			if (!bAgain && planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Cell.Key)) * planet::length(StreamEyeM) - StreamEyeM) > 1500.) { Bare = BareSides(Cell.Key); }
			if (Bare) { Edges->Add(Cell.Key).Bare = Bare; }
		}
		for (int32 Index = 0; Index < Cell.Transforms.Num(); ++Index)
		{
			TArray<FTransform>& Transforms = Cell.Transforms[Index];
			TArray<FTransform> Waiting;
			if (Bare)
			{
				const planet::NodeBounds Box = planet::nodeBounds(planet::unpackNodeId(Cell.Key));
				for (int32 I = Transforms.Num() - 1; I > 0; --I) // (one stays, for the others to come to)
				{
					if (!Keeps(Box, Cell.OriginCm + Transforms[I].GetLocation(), Bare)) { Waiting.Add(Transforms[I]); Transforms.RemoveAtSwap(I, 1, EAllowShrinking::No); }
				}
			}
			if (Transforms.IsEmpty())
			{
				continue;
			}
			const bool bSolid = bTrunks || (Kind && Kind->bSolid);
			const bool bIsTreeLayer = bTrees || bTrunks;
			const bool bIsSolidOrTree = bIsTreeLayer || bSolid;
			bool bDeferLanding = false;
			if (!bIsTreeLayer)
			{
				// Sweep the postern and caravan roads before hiding cover for
				// temporary landing clearings. Stones small enough to sit in
				// a wheel rut remain on both the track and its shoulders.
				if (CaravanTracks && Kind && FCString::Strcmp(Kind->Name,TEXT("shingle"))!=0 &&
					(Cell.OriginCm*.01-CaravanCentreM).SizeSquared() < FMath::Square(3150.))
				{
					const bool bPlant=FCString::Strcmp(Kind->Name,TEXT("aridplant"))==0 ||
						FCString::Strcmp(Kind->Name,TEXT("aridtree"))==0 ||
						FCString::Strcmp(Kind->Name,TEXT("aridbush"))==0;
					const auto* Mesh=CoverMeshes[Stream->KindMeshes[Cell.Layer-1][Index]].Get();
					const double Radius=Mesh ? Mesh->GetBoundingBox().GetExtent().Size2D()*.01 : 0.;
					// Keep each per-instance tint and gust phase paired with its root.
					const int32 Original=Transforms.Num();
					check(Cell.Soil[Index].Num()==Original);
					for (int32 I=Original-1; I>=0; --I)
					{
						const auto& T=Transforms[I];
						const FVector Delta=(Cell.OriginCm+T.GetLocation())*.01-CaravanCentreM;
						const double Allowance=FMath::Clamp(Radius*T.GetScale3D().GetAbsMax(),.08,4.);
						if (!bPlant && !bSolid && Allowance<.22) { continue; }
						if (!CaravanTracks->swept(Delta.Dot(CaravanForward),Delta.Dot(CaravanAcross),
							Allowance+(bPlant ? 1.32 : .28))) { continue; }
						Transforms.RemoveAtSwap(I,1,EAllowShrinking::No);
						Cell.Soil[Index].RemoveAtSwap(I,1,EAllowShrinking::No);
					}
					const int32 Removed=Original-Transforms.Num();
					static const bool bTraceTracks=FParse::Param(FCommandLine::Get(),TEXT("TraceTrackBed"));
					if (Removed && bTraceTracks)
					{
						UE_LOG(LogTemp,Display,TEXT("[caravan] swept %d %s"),Removed,Kind->Name);
					}
					if (!Transforms.Num()) { continue; }
				}
				// Pre-filter decorative cover batches BEFORE allocating a UHierarchicalInstancedStaticMeshComponent
				// so 100%-cleared batches inside dense megacities (Port Meridian 9,115 clearings) create
				// ZERO UObject/PendingKill GC churn and ZERO empty render proxies.
				ApplyClearingsToTransforms(Cell.OriginCm, Transforms, nullptr, false, bIsSolidOrTree, &bDeferLanding);
				bool bAnyVisible = false;
				for (const FTransform& T : Transforms)
				{
					if (T.GetScale3D().X > 0.01)
					{
						bAnyVisible = true;
						break;
					}
				}
				if (!bAnyVisible)
				{
					continue;
				}
			}
			UHierarchicalInstancedStaticMeshComponent* Instances = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
			Instances->SetMobility(EComponentMobility::Movable);
			Instances->SetupAttachment(Root);
			// Instances are stored relative to the component, so it sits in the middle of its cell.
			Instances->SetRelativeLocation(Cell.OriginCm);
			Instances->SetStaticMesh(bTrunks ? TrunkMesh.Get() : bTrees ? TreeMeshes[Index].Get() : CoverMeshes[Stream->KindMeshes[Cell.Layer - 1][Index]].Get());
			Instances->SetCollisionProfileName(bSolid ? TEXT("BlockAll") : TEXT("NoCollision"));
			bool bHasLeafData = false;
			bool bHasCliffData = false;
			Instances->SetCanEverAffectNavigation(false);
			const bool bNativeField=OpenFieldDraw() && !bTrunks && Instances->GetStaticMesh()
				&& Instances->GetStaticMesh()->HasValidNaniteData();
			// Keep HISM distance fading on the older masked and billboard paths.
			if (bTrunks)
			{
				// Felt, not seen: the tree drawn at the same spot is what the player looks at.
				Instances->SetVisibility(false);
				Instances->SetCastShadow(false);
			}
			else if (bTrees)
			{
#if !UE_BUILD_SHIPPING
				// Same generated stand, collision, ground-cover exclusions and
				// streaming. Only the rendering of the tree components changes.
				static const bool bMeasureWithoutTrees = FParse::Param(FCommandLine::Get(), TEXT("AutoQA"))
					&& FParse::Param(FCommandLine::Get(), TEXT("ReferenceNoTrees"));
				if (bMeasureWithoutTrees)
				{
					Instances->SetVisibility(false);
					Instances->SetCastShadow(false);
				}
#endif
				if (Stream->bCones && TreeMaterial)
				{
					Instances->SetMaterial(0, TreeMaterial);
				}
				// Native Nanite trees remain intact throughout the streamed stand. The open country's own sway in the wind close by.
				Instances->bEvaluateWorldPositionOffset = GetPathNameSafe(Instances->GetStaticMesh()).StartsWith(WildFolder);
				if (Instances->bEvaluateWorldPositionOffset && Stream->TreeAssets.IsValidIndex(Index)) { Instances->SetDefaultCustomPrimitiveDataFloat(0, float(Stream->TreeAssets[Index].HeightM)); } // (its shade knows how high in the crown a leaf is: wild_plant.hlsl)
				static const bool bPriorSwayRead = FParse::Param(FCommandLine::Get(), TEXT("PriorSwayRead")); // for comparison: crowns drawn as voxels tell of a motion they do not make
				static const bool bTrueSwayRead = !bPriorSwayRead && FParse::Param(FCommandLine::Get(), TEXT("TrueSwayRead")), bSteadySway = FParse::Param(FCommandLine::Get(), TEXT("SteadySway"));
				Instances->SetDefaultCustomPrimitiveDataFloat(1, (bTrueSwayRead ? 1.f : 0.f) + (bSteadySway ? 2.f : 0.f) + (FParse::Param(FCommandLine::Get(), TEXT("SnowedRoots")) ? 4.f : 0.f) + (FParse::Param(FCommandLine::Get(), TEXT("PriorShinyCrowns")) || !PlanetUnreal::NewWoodMaterials() ? 0.f : 8.f)
					+ (PlanetUnreal::Bundled(TEXT("GreenTwigs")) && PlanetUnreal::NewWoodMaterials() && Stream->TreeAssets.IsValidIndex(Index) && !Stream->TreeAssets[Index].bDead ? 16.f : 0.f)
					+ (FParse::Param(FCommandLine::Get(), TEXT("EvenCrowns")) && PlanetUnreal::NewWoodMaterials() ? 32.f : 0.f)); // (far crowns without gloss on every side, not toward the sun alone)
				// (-StillCrowns=metres: crowns drawn as voxels stand still, yet told of the sway of their leaves, and the picture wiped them soft and pale. Not judged yet.)
				static const int32 SwayCm = [] { float M = 0.f; return FParse::Value(FCommandLine::Get(), TEXT("StillCrowns="), M) && M > 0.f ? FMath::RoundToInt32(M * 100.f) : 11000; }();
				Instances->WorldPositionOffsetDisableDistance = FMath::Min(SwayCm, 11000);
				// (-WoodInLumen: trees keep the sky's light out of a wood. Without it that light falls through every crown, and a wood under clouds is as
				// bright on its floor as a meadow. To be filmed and measured before it is taken over. -WoodInLumen=scene or =fields: only one of the two.)
				static const int32 WoodInLumen = [] { FString Which; if (FParse::Value(FCommandLine::Get(), TEXT("-WoodInLumen="), Which)) { return Which == TEXT("scene") ? 1 : Which == TEXT("fields") ? 2 : 3; }
					return FParse::Param(FCommandLine::Get(), TEXT("WoodInLumen")) ? 3 : 0; }();
				Instances->bAffectDynamicIndirectLighting = (WoodInLumen & 1) != 0;
				Instances->bAffectDistanceFieldLighting = (WoodInLumen & 2) != 0;
				Instances->bUseAsOccluder = false;
				Instances->bCastFarShadow = false;
				if (!bNativeField) { Instances->SetCullDistances(TreeFadeStartCm, TreeFadeEndCm); }
				else if (CountryGround::WholeView())
				{
					// No wood ends in a ring: each mesh of a cell has an end of its own over the last quarter, so the trees grow fewer
					// while the painted ones grow more (country_ground.hlsl, the same quarter).
					// (By cell as well, whole squares of a stand ended before their neighbours: from 4,500 m dark islands with straight sides. -EvenTreeEnds: each
					// mesh has one end everywhere, the meshes evenly spread, so every stand grows thinner alike. Until judged by itself.)
					static const bool bEvenEnds = FParse::Param(FCommandLine::Get(), TEXT("EvenTreeEnds"));
					const double Lot = bEvenEnds ? FMath::Frac(.5 + Index * .6180339887) : planet::hashToUnit(planet::mix64(Cell.Key ^ (uint64(Index + 1) * 0xCF2426DD900EDC3Full)));
					const bool bPieces = FarWoods::Of(this) != nullptr; // (then all trees go on to where the patches of wood begin)
					const int32 End = FMath::RoundToInt32(bPieces ? TreeRangeM(0.) * 100. : TreeRangeM(0.) * (.76 + .24 * Lot) * 100.);
					Instances->SetCullDistances(End * 9 / 10, End);
				}
			}
			else
			{
				const bool bIsGrass = FCString::Strncmp(Kind->Name, TEXT("grass_"), 6) == 0;
				Instances->SetCastShadow(Kind->bCastShadow);
				if (FCString::Strcmp(Kind->Name, TEXT("wallbody")) == 0 || FCString::Strcmp(Kind->Name, TEXT("slopebody")) == 0) { Instances->SetVisibility(false); } // (felt; what is seen there are the same rocks of the other kinds)
				double MinDrawM = Kind->MinDrawM;
				double RangeM = Kind->RangeM;
				if (bIsGrass && (FieldCover() == EFieldCover::Stands || FieldCover() == EFieldCover::Rooted) &&
					FCString::Strcmp(Kind->Name, TEXT("grass_bed")) != 0 &&
					(Kind->RangeM > 160. || (Kind->Rules.layerId == 11 && Stream->Archetype == EPlanetArchetype::Earthlike)))
				{
					// Stationary offsets per patch avoid a single circular skyline
					// when the Nanite path only consumes an end distance.
					const uint64 Key = planet::mix64(Cell.Key ^ (uint64(Kind->Rules.layerId) << 42)
						^ (uint64(Index + 1) * 0xCF2426DD900EDC3Full));
					RangeM *= .79 + .21 * planet::hashToUnit(Key);
					MinDrawM *= .81 + .27 * planet::hashToUnit(planet::mix64(Key));
				}
				Instances->InstanceMinDrawDistance = FMath::RoundToInt32(MinDrawM * 100.);
				if (!bNativeField)
				{
					Instances->SetCullDistances(FMath::RoundToInt32(FMath::Min(Kind->FadeStartM, .88 * RangeM) * 100.),
						FMath::RoundToInt32(RangeM * 100.));
				}
				else if (Kind->bEachEnds)
				{
					const double Lot = planet::hashToUnit(planet::mix64(Cell.Key ^ (uint64(Index + 1) * 0xCF2426DD900EDC3Full) ^ (uint64(Cell.Layer) << 42)));
					const int32 End = FMath::RoundToInt32(RangeM * (1. - Kind->Uneven * Lot) * 100.);
					Instances->SetCullDistances(End * 9 / 10, End);
				}
				Instances->SetNumCustomDataFloats(1);
				if (bIsGrass)
				{
					// Sway grass blades smoothly near the camera; skip WPO math past 24 m where
					// sub-pixel wind motion is invisible.
					Instances->WorldPositionOffsetDisableDistance = 2400;
					Instances->bAffectDynamicIndirectLighting = false;
					Instances->bAffectDistanceFieldLighting = false;
					Instances->bUseAsOccluder = false;
					Instances->bCastFarShadow = false;
				}
				else
				{
					Instances->bEvaluateWorldPositionOffset = GetPathNameSafe(Instances->GetStaticMesh()).StartsWith(WildFolder)
						|| (!Kind->bGeological && GetPathNameSafe(Instances->GetStaticMesh()).StartsWith(DesertFolder));
					static const int32 LowSwayCm = [] { float M = 0.f; return FParse::Value(FCommandLine::Get(), TEXT("StillCrowns="), M) && M > 0.f ? FMath::RoundToInt32(M * 100.f) : 3500; }();
					Instances->WorldPositionOffsetDisableDistance = FMath::Min(LowSwayCm, 3500);
					Instances->SetDefaultCustomPrimitiveDataFloat(1, (FParse::Param(FCommandLine::Get(), TEXT("TrueSwayRead")) ? 1.f : 0.f) + (FParse::Param(FCommandLine::Get(), TEXT("SteadySway")) ? 2.f : 0.f) + (FParse::Param(FCommandLine::Get(), TEXT("PriorShinyCrowns")) || !PlanetUnreal::NewWoodMaterials() ? 0.f : 8.f)); // (as for the trees above)
					if (Kind->bCliffFormation)
					{
						Instances->bAffectDistanceFieldLighting = false;
						Instances->bCastFarShadow = false;
					}
					// (The land itself is not in Lumen's scene. Rocks set into it were: they kept the sky out of a gorge and gave no light
					// back, so that all shade there was black. -PriorRockLight: as it was.)
					else if (static const bool bPriorRockLight = FParse::Param(FCommandLine::Get(), TEXT("PriorRockLight")); !Kind->bGeological || (!bPriorRockLight && Model->nature()))
					{
						Instances->bAffectDynamicIndirectLighting = false;
						Instances->bAffectDistanceFieldLighting = false;
						Instances->bUseAsOccluder = false;
						Instances->bCastFarShadow = false;
					}
				}
				const int32 CoverMeshIdx = Stream->KindMeshes[Cell.Layer - 1][Index];
				const bool bIsMegascansMesh = Stream->MegascansCoverMeshIndices.Contains(CoverMeshIdx);
				if (auto* Plant = Understory.Find(CoverMeshIdx); Plant && Plant->Get())
				{
					bHasLeafData = true;
					Instances->SetNumCustomDataFloats(4);
					Instances->SetMaterial(0, Plant->Get());
					// Preserve Nanite's fixed-function path for the two far rings.
					Instances->bEvaluateWorldPositionOffset = !bIsGrass || FCString::Strcmp(Kind->Name, TEXT("grass_near")) == 0
						|| FCString::Strcmp(Kind->Name, TEXT("grass_bed")) == 0;
					Instances->WorldPositionOffsetDisableDistance = 2200;
				}
				// Preserve native high-res Megascans PBR materials; harmonize volcanic & desert boulders into
				// Cinder's obsidian black and Kharis's deep iron-oxide redrock while preserving their original maps.
				if (Kind->bGeological && GetPathNameSafe(Instances->GetStaticMesh()) == DriftMeshPath)
				{
					// Rises with the snow, however far off; thin enough to do without a shadow of its own.
					Instances->SetCastShadow(false);
					Instances->bEvaluateWorldPositionOffset = true;
					Instances->WorldPositionOffsetDisableDistance = 0;
					if (!bNativeField) { const int32 Seen = Kind->Rules.layerId == 91 ? 140000 : 50000; Instances->SetCullDistances(Seen * 4 / 5, Seen); }
					if (UMaterialInterface* Laid = Instances->GetMaterial(0))
					{
						UMaterialInstanceDynamic* Local = UMaterialInstanceDynamic::Create(Laid, Instances);
						const FVector3f Up(Cell.OriginCm.GetSafeNormal());
						Local->SetVectorParameterValue(TEXT("Up"), FLinearColor(Up.X, Up.Y, Up.Z, 0.f));
						Local->SetVectorParameterValue(TEXT("Ground"), FLinearColor(Cell.Floor.X, Cell.Floor.Y, Cell.Floor.Z, 0.f));
						Local->SetScalarParameterValue(TEXT("SnowHere"), Cell.Snowy);
						Local->SetScalarParameterValue(TEXT("Sand"), Stream->Archetype == EPlanetArchetype::Desert ? 1.f : 0.f);
						Instances->SetMaterial(0, Local);
					}
				}
				else if (bIsMegascansMesh)
				{
					const bool bGravel = FCString::Strcmp(Kind->Name, TEXT("shingle")) == 0 && !GetNameSafe(Instances->GetStaticMesh()).Contains(TEXT("Grass"));
					if ((Kind->bGeological || bGravel) && Cell.Bedrock.X > 0.f)
					{
						if (UMaterialInterface* Scan = Instances->GetMaterial(0))
						{
							UMaterialInstanceDynamic* Local = DressRock(Scan, Cell.OriginCm.GetSafeNormal(), Cell.Floor, Cell.Mossy, Cell.Snowy, Stream->Archetype == EPlanetArchetype::Desert, Instances);
							// (Rocks of the walls and slopes each know what lies at their own place; gravel goes by its cell.)
							if (Local && (!FCString::Strncmp(Kind->Name, TEXT("wall"), 4) || !FCString::Strncmp(Kind->Name, TEXT("slope"), 5)))
							{
								Instances->SetNumCustomDataFloats(4);
								bHasLeafData = true;
								Local->SetScalarParameterValue(TEXT("Placed"), 1.f);
							}
							if (!Local) { Local = UMaterialInstanceDynamic::Create(Scan, Instances); }
							// (In a desert the scans keep their own red, but not where whole walls are carved: there they take the wall's.)
							const bool bDesert = Stream->Archetype == EPlanetArchetype::Desert, bOwn = bDesert && !(Stream->Model->nature() && Stream->Model->nature()->rockWalls > 0.);
							Local->SetVectorParameterValue(TEXT("Stone"), FLinearColor(Cell.Bedrock.X, Cell.Bedrock.Y, Cell.Bedrock.Z, bOwn ? 0.f : 1.f));
							if (bDesert) { const FVector3f Mean = OwnColour(GetNameSafe(Instances->GetStaticMesh())); Local->SetScalarParameterValue(TEXT("OwnLight"), (Mean.X + Mean.Y + Mean.Z) / 3.f); }
							Local->SetVectorParameterValue(TEXT("Tint"), BedrockTint(GetNameSafe(Instances->GetStaticMesh()), Cell.Bedrock));
							Instances->SetMaterial(0, Local);
						}
					}
					else if (!FCString::Strcmp(Kind->Name, TEXT("deadwood")) || !FCString::Strcmp(Kind->Name, TEXT("branch")))
					{
						// Fallen wood gets wet and gathers snow and moss as the stones beside it do.
						UMaterialInterface* Scan = Instances->GetMaterial(0);
						if (UMaterialInstanceDynamic* Local = Scan ? DressRock(Scan, Cell.OriginCm.GetSafeNormal(), Cell.Floor, .5f * Cell.Mossy, Cell.Snowy, false, Instances) : nullptr) { Instances->SetMaterial(0, Local); }
					}
					else if (Kind->bGeological
						&& (Stream->Archetype == EPlanetArchetype::Volcanic
							|| Stream->Archetype == EPlanetArchetype::Desert))
					{
						if (UMaterialInterface* BaseMsMat = Instances->GetMaterial(0))
						{
							UMaterialInstanceDynamic* HarmonizedMsMid = UMaterialInstanceDynamic::Create(BaseMsMat, Instances);
							if (Stream->Archetype == EPlanetArchetype::Volcanic)
							{
								HarmonizedMsMid->SetVectorParameterValue(TEXT("Tint"), FLinearColor(0.22f, 0.20f, 0.21f, 1.0f));
								HarmonizedMsMid->SetScalarParameterValue(TEXT("RoughnessScale"), 1.15f);
							}
							else
							{
								// Deep Monument-Valley / Jakku iron-oxide redrock sandstone tint on Kharis boulders
								HarmonizedMsMid->SetVectorParameterValue(TEXT("Tint"), FLinearColor(0.84f, 0.36f, 0.20f, 1.0f));
								HarmonizedMsMid->SetScalarParameterValue(TEXT("RoughnessScale"), 1.08f);
							}
							Instances->SetMaterial(0, HarmonizedMsMid);
						}
					}
				}
				else
				{
					const uint8 BiomeKey = static_cast<uint8>(Cell.DominantBiome);
					if (Kind->bCliffFormation)
					{
						UMaterialInstanceDynamic* ChosenCliffMat = nullptr;
						if (TObjectPtr<UMaterialInstanceDynamic>* FoundCliff = BiomeCliffMaterials.Find(BiomeKey))
						{
							ChosenCliffMat = FoundCliff->Get();
						}
						if (!ChosenCliffMat)
						{
							ChosenCliffMat = CliffMaterial.Get();
						}
						if (ChosenCliffMat)
						{
							bHasCliffData = Stream->bStrataCliffs;
							if (bHasCliffData) { Instances->SetNumCustomDataFloats(8); }
							Instances->SetMaterial(0, ChosenCliffMat);
						}
					}
					else if (Kind->bGeological)
					{
						const bool bKeepDesertTerracotta = (Stream->Archetype == EPlanetArchetype::Desert)
							&& (FCString::Strcmp(Kind->Name, TEXT("aridrock")) == 0 || FCString::Strcmp(Kind->Name, TEXT("crag")) == 0);
						if (!bKeepDesertTerracotta)
						{
							UMaterialInstanceDynamic* ChosenRockMat = nullptr;
							if (TObjectPtr<UMaterialInstanceDynamic>* FoundRock = BiomeRockMaterials.Find(BiomeKey))
							{
								ChosenRockMat = FoundRock->Get();
							}
							if (!ChosenRockMat)
							{
								ChosenRockMat = RockTintMaterial.Get();
							}
							if (ChosenRockMat)
							{
								Instances->SetMaterial(0, ChosenRockMat);
							}
						}
					}
				}
			}
			// Pre-filter clearing footprints directly on Transforms via our 24 m spatial hash BEFORE
			// AddInstances so dense outpost/city cells (Tidewatch 1,152 clearings, Meridian 8,233 clearings)
			// never run O(Clearings x Instances) GetInstanceTransform/UpdateInstanceTransform loops on the
			// Game Thread, and build each HISM cluster tree once asynchronously.
			if (bIsTreeLayer || bDeferLanding)
			{
				// Store reversible masks on the actual component even if the
				// ship arrived before the terrain batch finished streaming.
				ApplyClearingsToTransforms(Cell.OriginCm, Transforms, Instances, bIsTreeLayer, true);
			}
			if (Seat && Cell.Feet[Index].Num() == Transforms.Num())
			{
				const planet::NodeId Node = planet::unpackNodeId(Cell.Key);
				const planet::NodeBounds Box = planet::nodeBounds(Node);
				const FVector Up = PlanetUnreal::Direction(planet::nodeCenterDirection(Node));
				FWoodSeat::FPart& Part = Seat->Parts.AddDefaulted_GetRef();
				Part.Trees = Instances;
				Part.Feet = MoveTemp(Cell.Feet[Index]);
				Part.Off.SetNumUninitialized(Transforms.Num());
				for (int32 K = 0; K < Transforms.Num(); ++K)
				{
					Part.Off[K] = SeatOf(Node, Box, Part.Feet[K], SeatTile, 0.f);
					if (Part.Off[K] != 0.f) { Transforms[K].AddToTranslation(Up * (100. * Part.Off[K])); }
				}
			}
			if (bTrees && !bStood && bHoldLate) { LateHeld += HoldLateTrees(*Instances, Cell.OriginCm, Transforms); }
			ShowTrueLeaves(*Instances);
			Instances->bAutoRebuildTreeOnInstanceChanges = false;
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SpaceUploadInstances);
				Instances->RegisterComponent();
				Instances->AddInstances(Transforms, false, false, false);
				if (Kind && Kind->bGeological && !Kind->bSolid && FCString::Strncmp(Kind->Name, TEXT("slope"), 5) == 0)
				{
					const APlayerCameraManager* Eyes = GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->PlayerCameraManager : nullptr;
					// (Each size from well inside the distance it arrives at; the small ones come at 450 m.)
					const int32 Size = Kind->Rules.layerId == OutcropLayer ? 3 : FMath::Clamp(static_cast<int32>(Kind->Rules.layerId) - 91, 0, 2);
					static const double GrowsBeyondCm[] = {45000., 45000., 16000., 90000.}, UnderCm[] = {700., 300., 130., 2400.};
					if (Eyes && FVector::Dist(Eyes->GetCameraLocation(), Instances->GetComponentLocation()) > GrowsBeyondCm[Size])
					{
						const FVector Home = Instances->GetRelativeLocation();
						Rising.Add({Instances, Home, Cell.OriginCm.GetSafeNormal() * -UnderCm[Size], FPlatformTime::Seconds()});
						Instances->SetRelativeLocation(Home + Rising.Last().UnderCm);
					}
				}
				// The rock of a wall comes out of it. (All at once, a whole mountainside changed between two frames.)
				static const bool bWallsRise = !FParse::Param(FCommandLine::Get(), TEXT("PriorRocks"));
				if (bWallsRise && Kind && Kind->bGeological && !Kind->bSolid && FCString::Strncmp(Kind->Name, TEXT("wall"), 4) == 0)
				{
					const APlayerCameraManager* Eyes = GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->PlayerCameraManager : nullptr;
					FVector Out = FVector::ZeroVector;
					const double Front = Stream->Crags.IsValidIndex(Index) ? Stream->Crags[Index].Front : 1.;
					for (const FTransform& One : Transforms) { Out += One.GetUnitAxis(EAxis::Y) * Front; }
					Out /= FMath::Max(Transforms.Num(), 1);
					if (Eyes && FVector::Dist(Eyes->GetCameraLocation(), Instances->GetComponentLocation()) > 12000.)
					{
						// (Where they face all ways there is no one way out, and they come up from below.)
						const FVector Way = Out.SizeSquared() > .2 ? Out.GetSafeNormal() : Cell.OriginCm.GetSafeNormal(), Home = Instances->GetRelativeLocation();
						Rising.Add({Instances, Home, Way * (Kind->Rules.layerId == 90 ? -700. : -260.), FPlatformTime::Seconds()});
						Instances->SetRelativeLocation(Home + Rising.Last().UnderCm);
					}
				}
			}
			if (Kind)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SpaceUploadSoil);
				const TArray<FVector4f>& Soil = Cell.Soil[Index];
				check(Soil.Num() == Transforms.Num());
				// Before the initial cluster tree build, a single range
				// invalidation suffices for all four custom data channels.
				if (bHasCliffData)
				{
					// Pack only the sparse wall instances. Use planet coordinates
					// in double precision until the last conversion. The high
					// part is used for slow weathering, the low radial coordinate
					// and object-space offsets preserve individual beds.
					for (int32 I=0; I<Transforms.Num(); ++I)
					{
						const FVector AtM=(Cell.OriginCm+Transforms[I].GetLocation())*.01;
						const FVector4f& Plane=Soil[I];
						const float Values[]={float(AtM.X),float(AtM.Y),float(AtM.Z),
							float(AtM.Size()-Stream->Model->radiusM()),Plane.X,Plane.Y,Plane.Z,Plane.W};
						Instances->SetCustomData(I,MakeArrayView(Values),false);
					}
				}
				else if (!bSingleSoilUpdates && !Instances->IsAsyncBuilding() && !Soil.IsEmpty())
				{
					static_assert(sizeof(FVector4f) == sizeof(float) * 4);
					TArray<float,TInlineAllocator<256>> Single;
					if (!bHasLeafData)
					{
						Single.Reserve(Soil.Num());
						for (const FVector4f& V : Soil) { Single.Add(V.X); }
					}
					const TConstArrayView<float> Values = bHasLeafData
						? TConstArrayView<float>(&Soil[0].X, Soil.Num()*4) : TConstArrayView<float>(Single);
					auto* BaseInstances = static_cast<UInstancedStaticMeshComponent*>(Instances);
					BaseInstances->SetCustomData(0, Soil.Num()-1, Values, false);
				}
				else for (int32 Instance = 0; Instance < Soil.Num(); ++Instance)
				{
					const FVector4f& V = Soil[Instance];
					if (bHasLeafData)
					{
						const float Values[] = { V.X, V.Y, V.Z, V.W };
						Instances->SetCustomData(Instance, MakeArrayView(Values), false);
					}
					else { Instances->SetCustomDataValue(Instance, 0, V.X, false); }
				}
			}
			Instances->BuildTreeIfOutdated(true, false);
			Instances->MarkRenderStateDirty();
			Components.Add(Instances);
			++HismCompsUploaded;
			Total += Transforms.Num();
			if (!Waiting.IsEmpty()) { Edges->FindChecked(Cell.Key).Parts.Add({Instances, Cell.OriginCm, MoveTemp(Waiting)}); }
		}
		if (LateHeld > 0)
		{
			UE_LOG(LogTemp, Display, TEXT("[latewoods] %d trees wait to come in unseen"), LateHeld);
			for (const auto& Posts : Layers.Last().Cells) { for (const auto& One : Posts.Value) { if (One) { HoldLatePosts(*One); } } }
		}
		if (bTrunks && !Stream->Late.IsEmpty()) { for (const auto& One : Components) { if (One) { HoldLatePosts(*One); } } }
		const double AwayM = bTraceUploads ? planet::length(planet::nodeCenterDirection(planet::unpackNodeId(Cell.Key)) * planet::length(StreamEyeM) - StreamEyeM) : 0.;
		(bTrees ? WoodTimes::TreesShowS : WoodTimes::PlantsShowS) += FPlatformTime::Seconds() - BeginCell;
		if (bTraceUploads && (FPlatformTime::Seconds() - BeginCell > .006 || (bTrees && Total > 0 && AwayM < 600.)))
		{
			UE_LOG(LogTemp, Display, TEXT("[planet-work] layer=%d batches=%d instances=%d cost=%.2f ms, %.0f m away"),
				Cell.Layer, Components.Num(), Total, (FPlatformTime::Seconds()-BeginCell)*1000., AwayM);
		}
		CellsLeft -= Total > 0 ? 1 : 0;
		Layer.CellInstances.Add(Cell.Key, Total);
		if (Layer.MeadowTier != INDEX_NONE) { bDirtyMeadow = true; }
		if (!bTrunks)
		{
			(bTrees ? TreeCount : CoverCount) += Total;
		}
		else
		{
			Layer.CellInstances[Cell.Key] = 0; // trunks are not counted with what is drawn
		}
		if (!bAtOnce && Total > 0)
		{
			if (bTrees)
			{
				--TreeCellsLeft;
				if (TreeCellsLeft <= 0)
				{
					// Never stack a second tree cell or extra cover cells onto the same frame as a
					// multi-mesh Nanite forest cell upload (#31_arden_conifer_forest P99 smoothness).
					break;
				}
			}
			if (HismCompsUploaded >= (bPlanting ? (SteadyWoods() ? 120 : 40) : 6))
			{
				break;
			}
		}
	}
}

void APlanetActor::PromoteReadyTerrainChunks(bool bRetargeted)
{
	auto DeferDestroyChunk = [this](TObjectPtr<UProceduralMeshComponent>& Comp)
	{
		if (!Comp)
		{
			return;
		}
		if (bVistaFastUpload)
		{
			Comp->DestroyComponent();
		}
		else
		{
			Comp->SetVisibility(false);
			Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			PendingDestroyChunks.Add(Comp);
		}
	};

	// Drain retired terrain chunks smoothly (<= 3/frame) so destroying 60+ far-side patches after a
	// cross-planet teleport never stalls the Vulkan RenderThread (#19 Kharis, #34 Vesper).
	if (!PendingDestroyChunks.IsEmpty())
	{
		const int32 DestroyBudget = bVistaFastUpload ? PendingDestroyChunks.Num() : FMath::Min(PendingDestroyChunks.Num(), Stream->bFlying ? 10 : 3);
		for (int32 Idx = 0; Idx < DestroyBudget; ++Idx)
		{
			TObjectPtr<UProceduralMeshComponent> Retired = PendingDestroyChunks.Pop(EAllowShrinking::No);
			if (Retired)
			{
				Retired->DestroyComponent();
			}
		}
	}

	// Discard any stale ready chunks that are no longer wanted.
	for (auto It = ReadyChunks.CreateIterator(); It; ++It)
	{
		if (!WantedChunks.Contains(It.Key()))
		{
			FieldGround.Remove(It.Key());
			LandedUs.Remove(It.Key());
			DeferDestroyChunk(It.Value());
			It.RemoveCurrent();
		}
	}

	if (WantedChunks.IsEmpty()) { return; }
	// An exchange is atomic only over its own footprint. Neither another
	// hillside nor a grass asset request can hold a completed split back.
	// (-FlightTiles: groups of four, three of them in a picture. One group of sixteen a picture was the limit as soon as the workers were fast enough.)
	const int32 MaxSwaps = bVistaFastUpload ? 1024 : (!bHasCamera || Stream->bFlying ? 16 : 6);
	TArray<uint64,TInlineAllocator<16>> ChangedTiles, SeatedOn;
	if (!ReadyChunks.IsEmpty())
	{
		// Dispatch and publication follow the same dependency order.
		ExchangesLeft -= planet::publishTerrain(PatchExchanges, MaxSwaps,
			[this](uint64 Key) { return ShownChunks.Contains(Key); },
			[this](uint64 Key) { return ReadyChunks.Contains(Key); },
			[&](const planet::PatchExchange& Change)
		{
			for (const uint64 Key : Change.reveal)
			{
				TObjectPtr<UProceduralMeshComponent> Patch = ReadyChunks.FindAndRemoveChecked(Key);
				static const bool bSoftSplits = !FParse::Param(FCommandLine::Get(), TEXT("PriorSplits"));
				if (bSoftSplits)
				{
					const planet::NodeId Node = planet::unpackNodeId(Key);
					for (const uint64 Gone : Change.retire)
					{
						const TObjectPtr<UProceduralMeshComponent>* Large = ShownChunks.Find(Gone);
						if (Large) { CountryGround::FromLarger(Patch, Node, Large->Get(), planet::unpackNodeId(Gone)); }
					}
				}
				Patch->SetVisibility(true);
				ShownChunks.Add(Key, Patch);
				if (SeatedWoods()) { SeatedOn.Add(Key); }
				if (int64 Since = 0; LandedUs.RemoveAndCopyValue(Key, Since)) { LoadCosts::Us[LoadCosts::Showing] += LoadCosts::Now() - Since; }
				if (FieldState) { ChangedTiles.Add(Key); }
			}
			for (const uint64 Key : Change.retire)
			{
				FieldGround.Remove(Key);
				if (FieldState) { ChangedTiles.Add(Key); }
				TObjectPtr<UProceduralMeshComponent> Patch = ShownChunks.FindAndRemoveChecked(Key);
				DeferDestroyChunk(Patch);
			}
		});
	}

	SeatWoods(SeatedOn);

	// A long flight can change the target repeatedly without finishing the
	// horizon. Only keep old terrain that a pending exchange still covers.
	// Otherwise every previous horizon can accumulate in ShownChunks.
	const bool bFinished = ExchangesLeft == 0 && ReadyChunks.IsEmpty();
	if (bRetargeted || bFinished)
	{
		TSet<uint64> StillCovering;
		if (!bFinished)
		{
			for (const auto& Change : PatchExchanges)
			{
				if (Change.reveal.empty()) { continue; }
				for (const uint64 Key : Change.retire) { StillCovering.Add(Key); }
			}
		}
		for (auto It = ShownChunks.CreateIterator(); It; ++It)
		{
			const uint64 Key = It.Key();
			if (WantedChunks.Contains(Key) || StillCovering.Contains(Key)) { continue; }
			if (FieldState) { ChangedTiles.Add(Key); }
			FieldGround.Remove(Key);
			DeferDestroyChunk(It.Value());
			It.RemoveCurrent();
		}
	}
	if (bFinished)
	{
		WantedChunks.Reset(); StepChunks.Reset();
		PatchExchanges.clear();
	}
	if (!ChangedTiles.IsEmpty()) { FieldTerrainChanged(ChangedTiles); }
}

static planet::LodParams TerrainLevels(const planet::TerrainModel& Model, bool bHasWater, int32 MaxLevel)
{
	planet::LodParams Lod;
	Lod.radiusM = Model.radiusM();
	// A dry basin can lie below the datum. A zero lower bound there
	// would disable horizon rejection and request all six cube faces.
	Lod.minHeightM = bHasWater ? 0. : FMath::Min(0., Model.minHeightM());
	Lod.maxHeightM = Model.maxHeightM();
	Lod.minLevel = 4;
	Lod.maxLevel = MaxLevel;
	// (The open country has walls and towers far off that a coarser mesh would round away.)
	Lod.splitDistanceFactor = Model.nature() ? 1.3 : 1.18;
	static const bool bFineCoasts = !FParse::Param(FCommandLine::Get(), TEXT("PriorCoasts"));
	if (bFineCoasts && bHasWater && Model.natureMap()) { Lod.coast = &Model.natureMap()->coast(); }
	// (A city's quays in finer pieces, so that they stand as a line and not as teeth in the shallow water when one flies in.)
	static const bool bFineQuays = !FParse::Param(FCommandLine::Get(), TEXT("PriorQuays"));
	if (bFineQuays && bHasWater) { Lod.quays = &Model.steepShores(); }
	return Lod;
}

int32 APlanetActor::RequestedTerrainDepth(const planet::Vec3d& Eye, double AltitudeM) const
{
	return planet::eyeLeaf(planet::normalized(Eye), AltitudeM, TerrainLevels(*Model, Stream->bBuildWater, MaxLevel)).level;
}

void APlanetActor::WriteSeen(const FString& File, const planet::Vec3d& Eye, const planet::Vec3d& Look, const int32 Leg, const double Seconds) const
{
	TArray<uint8> Out;
	const auto Put = [&Out](const auto& Value) { Out.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value)); };
	const int32 Trees = Layers.IsEmpty() ? 0 : Layers[0].Cells.Num(), Wanted = Layers.IsEmpty() ? 0 : Layers[0].Wanted.Num();
	Put(int32(0x4e454553)); Put(Leg); Put(Seconds); Put(Eye.x); Put(Eye.y); Put(Eye.z); Put(Look.x); Put(Look.y); Put(Look.z);
	Put(ShownChunks.Num()); Put(Trees); Put(Wanted); Put(int32(0));
	for (const auto& Pair : ShownChunks) { Put(Pair.Key); }
	if (!Layers.IsEmpty()) { for (const auto& Pair : Layers[0].Cells) { Put(Pair.Key); } }
	FFileHelper::SaveArrayToFile(Out, *File, &IFileManager::Get(), FILEWRITE_Append);
}

float APlanetActor::TreesWithin(const planet::Vec3d& Dir, const double RangeM) const
{
	if (Layers.IsEmpty()) { return 1.f; }
	int32 All = 0, Stand = 0;
	for (const planet::NodeId& Node : NodesAround(Dir, Model->radiusM(), Layers[0].CellLevel, RangeM))
	{
		if (planet::length(planet::nodeCenterDirection(Node) - Dir) * Model->radiusM() < RangeM) { ++All; Stand += Layers[0].Cells.Contains(planet::packNodeId(Node)); }
	}
	return All ? float(Stand) / All : 1.f;
}

void APlanetActor::StandingNear(const planet::Vec3d& Dir, float Out[5]) const
{
	// Cells of trees within 600 m and 1,500 m, pages of grass within 150 m, and the edge of the land tile there in metres; last the cells of all that grows on the floor of a wood within 50 m
	// (grass alone said 100 % where one stood on bare earth: a wood has next to none).
	Out[0] = Out[1] = Out[2] = 1.f;
	if (!Layers.IsEmpty())
	{
		int32 All[2] = {}, Stand[2] = {};
		for (const planet::NodeId& Node : NodesAround(Dir, Model->radiusM(), Layers[0].CellLevel, 1500.))
		{
			const double Away = planet::length(planet::nodeCenterDirection(Node) - Dir) * Model->radiusM();
			for (int32 K = 0; K < 2; ++K) { if (Away < (K ? 1500. : 600.)) { ++All[K]; Stand[K] += Layers[0].Cells.Contains(planet::packNodeId(Node)); } }
		}
		for (int32 K = 0; K < 2; ++K) { Out[K] = All[K] ? float(Stand[K]) / All[K] : 1.f; }
	}
	TSet<uint64> Pages;
	EachFieldPage([&Pages](const uint64 Page) { Pages.Add(Page); });
	int32 Grass = 0, There = 0;
	for (const planet::NodeId& Node : NodesAround(Dir, Model->radiusM(), planet::grass::pageLevel, 150.))
	{
		if (planet::length(planet::nodeCenterDirection(Node) - Dir) * Model->radiusM() < 150.) { ++Grass; There += Pages.Contains(planet::packNodeId(Node)); }
	}
	Out[2] = Grass ? float(There) / Grass : 1.f;
	const int32 Lies = TerrainDepthAt(Dir);
	Out[3] = Lies == INDEX_NONE ? 1.e6f : float(planet::nodeEdgeLengthM(planet::nodeContaining(Dir, Lies), Model->radiusM()));
	int32 Floor = 0, Grown = 0;
	for (int32 Of = 1; Of < Layers.Num() - 1; ++Of)
	{
		if (Stream->Kinds[Of - 1].bGeological) { continue; }
		for (const planet::NodeId& Node : NodesAround(Dir, Model->radiusM(), Layers[Of].CellLevel, 50.)) { ++Floor; Grown += Layers[Of].Cells.Contains(planet::packNodeId(Node)); }
	}
	Out[4] = Floor ? float(Grown) / Floor : 1.f;
}

void APlanetActor::TraceTerrainCoverage(const planet::Vec3d& Eye, double AltitudeM) const
{
	// Measure the patch under the actual eye separately from distant
	// work. "Settled" also includes scatter and invisible retiring cells.
	const int32 Visible = TerrainDepthAt(Eye);
	const auto Dir = planet::normalized(Eye);
	const auto Levels = TerrainLevels(*Model, Stream->bBuildWater, MaxLevel);
	const auto Desired = planet::eyeLeaf(Dir, AltitudeM, Levels);
	const int32 Target = Desired.level;
	const double Now = FPlatformTime::Seconds();
	// A tile key alone cannot tell us that the player is below a rough
	// parent, or surrounded by empty sky. Sample the drawn triangles
	// and two rings of neighbours even during the first loading frames.
	if (Now >= Stream->NextViewSample || Visible != Stream->SampledLevel)
	{
		const double R = Model->radiusM();
		const auto Pole = FMath::Abs(Dir.z)<.95 ? planet::Vec3d{0.,0.,1.} : planet::Vec3d{1.,0.,0.};
		const auto Right = planet::normalized(planet::cross(Pole, Dir));
		const auto Ahead = planet::cross(Dir, Right);
		const double Span = planet::nodeEdgeLengthM(Desired, R);
		int32 Near = 0, Far = 0;
		for (int32 I=0; I<8; ++I)
		{
			const double Angle = I * UE_DOUBLE_PI / 4.;
			const auto Offset = (Right*FMath::Cos(Angle) + Ahead*FMath::Sin(Angle)) * Span;
			Near += int32(HasTerrainAt(Dir*R + Offset));
			Far += int32(HasTerrainAt(Dir*R + Offset*8.));
		}
		const FVector Up = PlanetUnreal::Direction(Dir);
		const FVector Bed = FromPlanetM(Dir*(R+Model->heightAt(Dir)));
		const double Pad = 100.*(Model->maxHeightM()-Model->minHeightM()+.002*R+1.);
		FVector Drawn;
		int32 HitLevel = INDEX_NONE;
		const bool bHit = Visible != INDEX_NONE && TraceDrawnGround(Bed+Up*Pad,Bed-Up*Pad,Drawn,HitLevel);
		const double DeltaM = bHit ? .01*FVector::DotProduct(Up,Drawn-Bed) : 0.;
		UE_LOG(LogTemp,Display,TEXT("[terrain-view] world=%s agl=%.1fm shown=%d target=%d near=%d/8 far=%d/8 span=%.1fm hit=%d bed_delta=%.3fm pending=%d ready=%d queued=%d spool=%d"),
			*GetName(),AltitudeM,Visible,Target,Near,Far,Span,HitLevel,DeltaM,PendingChunks.Num(),ReadyChunks.Num(),ChunkLaunchQueue.Num(),
			int32(Stream->Arrival.IsSet()));
		Stream->NextViewSample = Now + (Near<8 || Far<8 || Visible<Target ? .25 : 1.);
		Stream->SampledLevel = Visible;
	}
	const bool bMissing = Visible == INDEX_NONE;
	const bool bRefining = !bMissing && Visible < Target;
	if (bMissing && Stream->MissingSince < 0.) { Stream->MissingSince = Now; }
	if (bRefining && Stream->RefiningSince < 0.) { Stream->RefiningSince = Now; }
	const double Missing = Stream->MissingSince < 0. ? 0. : Now - Stream->MissingSince;
	const double Refining = Stream->RefiningSince < 0. ? 0. : Now - Stream->RefiningSince;
	if (FMath::Max(Missing, Refining) >= .25 && (Now >= Stream->NextTerrainTrace
		|| (!bMissing && Missing > 0.) || (!bRefining && Refining > 0.)))
	{
		UE_LOG(LogTemp, Display, TEXT("[terrain-coverage] world=%s agl=%.1fm shown=%d target=%d missing=%.3fs refining=%.3fs ready=%d building=%d queued=%d exchanges=%d"),
			*GetName(), AltitudeM, Visible, Target, Missing, Refining, ReadyChunks.Num(), PendingChunks.Num(), ChunkLaunchQueue.Num(), ExchangesLeft);
		Stream->NextTerrainTrace = Now + 1.;
	}
	if (!bMissing) { Stream->MissingSince = -1.; }
	if (!bRefining) { Stream->RefiningSince = -1.; }
}

bool APlanetActor::NeedsTerrainBackdrop() const
{
	if (ShownChunks.IsEmpty()) { return true; }
	return std::any_of(PatchExchanges.begin(), PatchExchanges.end(), planet::fillsTerrainHole);
}

bool APlanetActor::HasTerrainAt(const planet::Vec3d& CameraPlanetM) const
{
	return TerrainDepthAt(CameraPlanetM)!=INDEX_NONE;
}

bool APlanetActor::IsGroundToCome(const planet::Vec3d& AtM) const
{
	planet::NodeId Leaf = planet::nodeContaining(planet::normalized(AtM), MaxLevel);
	bool bWanted = false;
	while (true)
	{
		const uint64 Key = planet::packNodeId(Leaf);
		if (ShownChunks.Contains(Key)) { return false; }
		// (Finished work clears the list of what is wanted: then what is shown is all there will be.)
		bWanted |= WantedChunks.Contains(Key);
		if (bWanted || !Leaf.level) { return bWanted; }
		Leaf.x >>= 1;
		Leaf.y >>= 1;
		--Leaf.level;
	}
}

int32 APlanetActor::TerrainDepthAt(const planet::Vec3d& CameraPlanetM) const
{
	if (!Model || ShownChunks.IsEmpty()) { return INDEX_NONE; }
	planet::NodeId Leaf = planet::nodeContaining(planet::normalized(CameraPlanetM), MaxLevel);
	while (true)
	{
		if (ShownChunks.Contains(planet::packNodeId(Leaf))) { return Leaf.level; }
		if (!Leaf.level) { return INDEX_NONE; }
		Leaf.x >>= 1;
		Leaf.y >>= 1;
		--Leaf.level;
	}
}

void APlanetActor::UpdateTerrain(const planet::Vec3d& CameraPlanetM, const double GroundHeightM,
	const planet::Vec3d* ArrivalM, const planet::Vec3d& VelocityMps)
{
	const double Radius = Model->radiusM();
	const double GroundRadiusM = Radius + GroundHeightM;
	const double AltitudeM = planet::length(CameraPlanetM) - GroundRadiusM;
	const double TravelM = planet::length(CameraPlanetM - TerrainCamera);
	// Keep a single, disjoint set of surfaces through a jump on the same
	// planet. Only the real camera selects foliage, physics and atmosphere.
	const bool bNewArrival = ArrivalM
		? !Stream->Arrival.IsSet() || planet::length(*ArrivalM - Stream->Arrival->positionM) > .1
		: Stream->Arrival.IsSet();
	if (bNewArrival)
	{
		Stream->Arrival.Reset();
		if (ArrivalM)
		{
			const double H = Model->heightAt(planet::normalized(*ArrivalM));
			Stream->Arrival = planet::ArrivalView{*ArrivalM, Stream->bBuildWater ? FMath::Max(0., H) : H};
		}
	}
	// Camera motion can outrun the old focus. Let a pending local split
	// make progress, but never keep a landing plan hundreds of metres behind.
	const double FinestEdgeM = planet::nodeEdgeLengthM({0,static_cast<uint8>(MaxLevel),0,0},Radius);
	// Who turns round while land is still missing is given what they look at now.
	const bool bNewOrder = !WantedChunks.IsEmpty() && (bNewSight || (Model->nature() && FVector::DotProduct(StreamLook, PlannedLook) < .80 && FPlatformTime::Seconds() - PlannedAt > .5));
	bNewSight = false;
	// (Every two and a half seconds the land is put in order anew for the woods that wait for it.)
	bool bWoodOrder = false;
	if (LandForWoods() && Model->nature() && !bVistaFastUpload)
	{
		const double Now = FPlatformTime::Seconds();
		for (auto It = Stream->WoodFaults.CreateIterator(); It; ++It) { if (Now - It.Value() > 2.) { It.RemoveCurrent(); } }
		if (Stream->FinerLand.Num() > 200)
		{
			for (auto It = Stream->FinerLand.CreateIterator(); It; ++It) { if (planet::length(planet::nodeCenterDirection(planet::unpackNodeId(*It)) * Radius - CameraPlanetM) > 12000.) { It.RemoveCurrent(); } }
		}
		bWoodOrder = Now - Stream->WoodPlannedAt > 2.5 && (Stream->bFinerNew || (!WantedChunks.IsEmpty() && !Stream->WoodFaults.IsEmpty()));
	}
	const double PlanBegan = FPlatformTime::Seconds();
	const bool bForceReselect = bNewArrival || bVistaTerrainHintDirty || bNewOrder || bWoodOrder || (!WantedChunks.IsEmpty()
		&& planet::shouldRetargetTerrain(TerrainCamera, CameraPlanetM, GroundRadiusM,
			FinestEdgeM, ShownChunks.Contains(TerrainFocusKey)));
	// Keep draining retired components after the last exchange. Reuse ready
	// meshes on a large jump and discard only those outside the new request.
	if (!bForceReselect && (!WantedChunks.IsEmpty() || !PendingDestroyChunks.IsEmpty()))
	{
		PromoteReadyTerrainChunks();
		if (!WantedChunks.IsEmpty()) { return; }
	}
	if (bHasCamera && !bForceReselect && TravelM < FMath::Max(0.5, AltitudeM * 0.02))
	{
		return;
	}
	bVistaTerrainHintDirty = false;
	TerrainCamera = CameraPlanetM;

	const auto Lod = TerrainLevels(*Model, Stream->bBuildWater, MaxLevel);
	std::vector<planet::NodeId> Leaves;
	const planet::ArrivalView* Arrival = Stream->Arrival.IsSet() ? &Stream->Arrival.GetValue() : nullptr;
	// On the way down the land is begun where the ship will stand, not where it will be in a moment. (Level flight and driving gain
	// nothing from looking farther ahead: it takes the hands from what is needed now. planet_lab keepup, descend.)
	static const bool bForesee = PlanetUnreal::Bundled(TEXT("ForeseeLanding"));
	if (planet::ArrivalView Next; bForesee && !Arrival && !bVistaFrustumActive && Model->nature() && planet::foreseenLanding(CameraPlanetM, VelocityMps, AltitudeM, Radius,
		[this](const planet::Vec3d& D) { const double H = Model->heightAt(D); return Stream->bBuildWater ? FMath::Max(0., H) : H; }, Next))
	{
		// (It holds still until the ship really turns elsewhere: every new place begins some patches anew.)
		if (!Stream->Landing.IsSet() || planet::length(Next.positionM - Stream->Landing->positionM) > 15. + .05 * planet::length(Next.positionM - CameraPlanetM)) { Stream->Landing = Next; }
		Arrival = &Stream->Landing.GetValue();
	}
	else { Stream->Landing.Reset(); }
	planet::ArrivalView Advance;
	const bool bFlying = Stream->bFlying && !bVistaFrustumActive && !Stream->Arrival.IsSet();
	if (bFlying && !Arrival)
	{
		// Where the ship will be, as high above the ground as now; and everything on the way there.
		const planet::Vec3d There = planet::normalized(CameraPlanetM + VelocityMps * FlightAimS);
		const double H = Model->heightAt(There);
		Advance.groundHeightM = Stream->bBuildWater ? FMath::Max(0., H) : H;
		Advance.positionM = There * (Radius + Advance.groundHeightM + FMath::Max(5., AltitudeM));
		Arrival = &Advance;
		planet::selectLeavesAlong(CameraPlanetM, GroundHeightM, Advance.positionM, Advance.groundHeightM, Lod, Leaves);
	}
	else if (!Arrival && !bVistaFrustumActive && AltitudeM < Radius)
	{
		Advance.positionM = planet::projectTerrainEye(CameraPlanetM, VelocityMps, GroundRadiusM, planet::nodeEdgeLengthM({0,static_cast<uint8>(FootLevel),0,0},Radius));
		if (planet::length(Advance.positionM - CameraPlanetM) > .25)
		{
			const double H = Model->heightAt(planet::normalized(Advance.positionM));
			Advance.groundHeightM = Stream->bBuildWater ? FMath::Max(0., H) : H;
			// A forecast into a cliff must not disable horizon culling.
			const double Distance = planet::length(Advance.positionM);
			const double Floor = Radius + Advance.groundHeightM + 1.;
			if (Distance < Floor) { Advance.positionM = Advance.positionM * (Floor/Distance); }
			Arrival = &Advance;
		}
	}
	if (Leaves.empty()) { planet::selectLeaves(CameraPlanetM, GroundHeightM, Lod, Leaves, Arrival); }

	if (bVistaFrustumActive)
	{
		// -VistaFast only: keep all patches in the 360-deg near/shadow/reflection ring, all coarse
		// horizon-shell patches (level <= 5) in the forward hemisphere so distant ocean/planet horizons
		// remain 100% continuous, plus any finer patch whose bounding sphere overlaps the expanded frustum cone.
		const double MaxConeAngleRad = VistaHalfFovRad + FMath::DegreesToRadians(26.0);
		const bool bHasSeaFloor = VisualConfig.bHasWater && !bBare;
		std::vector<planet::NodeId> VisibleLeaves;
		VisibleLeaves.reserve(Leaves.size());
		for (const planet::NodeId& Leaf : Leaves)
		{
			const planet::Vec3d LeafDir = planet::nodeCenterDirection(Leaf);
			const double RawLeafH = Model->heightAt(LeafDir);
			const double LeafH = bHasSeaFloor ? FMath::Max(RawLeafH, 0.0) : RawLeafH;
			const planet::Vec3d PatchCenterM = LeafDir * (Radius + LeafH);
			const planet::Vec3d ToPatchM = PatchCenterM - CameraPlanetM;
			const double DistM = planet::length(ToPatchM);
			const double PatchEdgeM = planet::nodeEdgeLengthM(Leaf, Radius);
			const double NearRingM = FMath::Max(260.0, PatchEdgeM * 2.0);
			if (DistM <= NearRingM)
			{
				VisibleLeaves.push_back(Leaf);
				continue;
			}
			const double CosAngle = FMath::Clamp(planet::dot(ToPatchM * (1.0 / DistM), VistaCamForward), -1.0, 1.0);
			if (Leaf.level <= 5 && CosAngle >= -0.15)
			{
				VisibleLeaves.push_back(Leaf);
				continue;
			}
			const double PatchRadiusM = PatchEdgeM * 0.90;
			const double AngleRad = FMath::Acos(CosAngle);
			const double AngularRadiusRad = FMath::Asin(FMath::Clamp(PatchRadiusM / FMath::Max(DistM, 1.0), 0.0, 1.0));
			if (AngleRad - AngularRadiusRad <= MaxConeAngleRad)
			{
				VisibleLeaves.push_back(Leaf);
			}
		}
		Leaves.swap(VisibleLeaves);
	}

	if (LandForWoods() && !bVistaFrustumActive)
	{
		Stream->bFinerNew = false; Stream->WoodPlannedAt = PlanBegan;
		for (int32 Step = 0; Step < 2 && !Stream->FinerLand.IsEmpty(); ++Step)
		{
			std::vector<planet::NodeId> Finer;
			Finer.reserve(Leaves.size() + 64);
			for (const planet::NodeId& Leaf : Leaves)
			{
				if (Leaf.level >= MaxLevel || !Stream->FinerLand.Contains(planet::packNodeId(Leaf))) { Finer.push_back(Leaf); continue; }
				for (uint32 K = 0; K < 4; ++K) { Finer.push_back({Leaf.face, uint8(Leaf.level + 1), Leaf.x * 2 + (K & 1), Leaf.y * 2 + (K >> 1)}); }
			}
			if (Finer.size() == Leaves.size()) { break; }
			Leaves.swap(Finer);
		}
	}

	bool bChanged = static_cast<int32>(Leaves.size()) != ShownChunks.Num();
	if (!bChanged && !bForceReselect)
	{
		for (const planet::NodeId& Leaf : Leaves)
		{
			if (!ShownChunks.Contains(planet::packNodeId(Leaf))) { bChanged = true; break; }
		}
		if (!bChanged) { return; }
	}
	planet::orderTerrainLeaves(Leaves, planet::normalized(CameraPlanetM), MaxLevel, Arrival);
	// What is underfoot and what is looked at before what lies behind.
	if (const APlayerController* Eyes = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr; Eyes && Eyes->PlayerCameraManager && Model->nature())
	{
		const FVector Look = Eyes->PlayerCameraManager->GetCameraRotation().Vector();
		std::unordered_map<uint64_t, int32> Ranks;
		for (const planet::NodeId& Leaf : Leaves) { Ranks.emplace(planet::packNodeId(Leaf), SightRank(Leaf, CameraPlanetM, Look)); }
		std::stable_sort(Leaves.begin(), Leaves.end(), [&](const planet::NodeId& A, const planet::NodeId& B) { return Ranks[planet::packNodeId(A)] < Ranks[planet::packNodeId(B)]; });
		PlannedLook = Look;
		PlannedAt = FPlatformTime::Seconds();
	}
	TerrainFocusKey = Leaves.empty() ? MAX_uint64 : planet::packNodeId(Leaves.front());
	std::vector<uint64_t> Displayed;
	Displayed.reserve(ShownChunks.Num());
	for (const auto& Pair : ShownChunks) { Displayed.push_back(Pair.Key); }
	const double HorizonM = Arrival ? FMath::Max(AltitudeM, planet::length(Arrival->positionM) - Radius) : AltitudeM;
	const int32 HorizonLevel = HorizonM > .10 * Radius ? 2 : (HorizonM > .02 * Radius ? 3 : 5);
	// On bare arrival everything within 200 m comes first, patch by patch; the horizon and all that is finer than it wait for that.
	size_t NearCount = 9;
	// (-NearFirst=metres: farther out than that a large tile stays whole until all that is under it is made. From higher up only what lies ahead of the way down matters, and that is soon near.)
	static const double NearFirstM = []() { float V = 200.f; FParse::Value(FCommandLine::Get(), TEXT("-NearFirst="), V); return FMath::Clamp(double(V), 200., 3000.); }();
	// (-GroundFirst: what one stands on and what grows there first, then the wood round about. Two hundred metres round the feet are sixty to a hundred of the finest tiles, and until the last of them
	// lay there no fern was planted and no wood stood: six to eight seconds on brown soil after a landing, then trees out of nothing round whoever stood there. Until seen.)
	const bool bGroundFirst = GroundFirst();
	const double RoundFeetM = bGroundFirst && AltitudeM < 60. ? FMath::Min(NearFirstM, 110.) : NearFirstM;
	if (Model->nature() && AltitudeM < NearFirstM)
	{
		const planet::Vec3d Below = planet::normalized(CameraPlanetM);
		while (NearCount < Leaves.size() && planet::length(planet::nodeCenterDirection(Leaves[NearCount]) - Below) * Radius < RoundFeetM + .7 * planet::nodeEdgeLengthM(Leaves[NearCount], Radius)) { ++NearCount; }
	}
	// (-FlightCover: low and fast the two hundred metres are new ground at every moment. They were made again and again, and for forty seconds nothing else: a blue sea with trees in the air. Who flies
	// needs no exact ground under the ship but some ground everywhere, so the view is closed with coarse tiles first, and refined after that. Until seen.)
	static const bool bFlightCover = PlanetUnreal::Bundled(TEXT("FlightCover"));
	if (bFlightCover && Model->nature() && !Stream->Arrival.IsSet() && EyeSpeedMps > 30. && AltitudeM > 25.)
	{
		for (const double Ahead : {0., 2., 8.}) { if (TerrainDepthAt(CameraPlanetM + VelocityMps * Ahead) == INDEX_NONE) { NearCount = 0; } }
	}
	// (From so high the finest tiles are under the picture's lower edge, and thirty of them, some three seconds, went before the land one sees. Closing the view with the coarsest land and then refining all of it
	// evenly was no cure: after ten seconds the slope in front was still paint where a wood had stood after six. So the nine nearest stay single tiles and all that is missing comes as large as it looks.)
	const bool bSeenFirst = SeenFirst() && Model->nature() && !Stream->bFlying && !bVistaFrustumActive && !bVistaFastUpload && !Stream->Arrival.IsSet() && !Stream->Landing.IsSet();
	// (-EvenSteps: two levels at a time, what looks coarsest from here or from the landing place first, and what is out of the picture later. Until seen.)
	static const bool bEven = PlanetUnreal::Bundled(TEXT("EvenSteps"));
	planet::TileCoarseness Coarseness;
	planet::TileAhead Column;
	const bool bFeet = AltitudeM < 200. || Stream->Landing.IsSet() || Stream->Arrival.IsSet();
	const planet::Vec3d Foot = planet::normalized(Arrival ? Arrival->positionM : CameraPlanetM);
	if (bEven && Model->nature() && !bVistaFastUpload)
	{
		// (-LandingFirst: on the way down the tiles over the landing place come before all others until a wood can stand on them, and each step there makes only what lies toward the place. Whole steps made
		// sixteen tiles where seven do, and beside the rest of the view the place itself still lay in a tile of 12 km at 3 km up: its trees were made in time and waited for their ground. Until seen.)
		static const bool bLandingFirst = FParse::Param(FCommandLine::Get(), TEXT("LandingFirst")) || bGroundFirst;
		if (bLandingFirst && !bFlying && Stream->Landing.IsSet() && !Stream->Arrival.IsSet())
		{
			Column = [Radius, Foot](const planet::NodeId& Node)
			{
				const double Edge = planet::nodeEdgeLengthM(Node, Radius);
				const double Off = planet::length(planet::nodeCenterDirection(Node) - Foot) * Radius - .71 * Edge;
				return (Edge > 800. && Off < 600.) || (GroundFirst() && ((Edge > 210. && Off < 300.) || Off < 110.)); // (a wood within 300 m stands on tiles of 200 m, what is at the feet on the finest)
			};
		}
		if (LandForWoods() && !bFlying && LandErrors.Num() > 4 * (ShownChunks.Num() + ReadyChunks.Num()) + 2000)
		{
			for (auto It = LandErrors.CreateIterator(); It; ++It) { if (!ShownChunks.Contains(It.Key()) && !ReadyChunks.Contains(It.Key())) { It.RemoveCurrent(); } }
		}
		// (-LandForWoods: how much more a tile counts since woods wait for it, and by how far its land is off. A step that is not made yet has the shape of what stands there.)
		const auto Matters = [this](const planet::NodeId& Node)
		{
			double Counts = 1.;
			planet::NodeId Up = Node;
			for (int32 Step = 0; Step < 3 && !Stream->WoodFaults.IsEmpty(); ++Step)
			{
				if (Stream->WoodFaults.Contains(planet::packNodeId(Up))) { Counts = 6.; break; }
				if (!Up.level) { break; }
				Up = {Up.face, uint8(Up.level - 1), Up.x >> 1, Up.y >> 1};
			}
			const float* Error = LandErrors.Find(planet::packNodeId(Node));
			for (Up = Node; !Error && Up.level > 4;) { Up = {Up.face, uint8(Up.level - 1), Up.x >> 1, Up.y >> 1}; Error = LandErrors.Find(planet::packNodeId(Up)); }
			return Counts * (Error ? FMath::Clamp(.2 + 2400. * *Error, .2, 12.) : 1.);
		};
		Coarseness = [&, Matters, bColumn = bool(Column)](const planet::NodeId& Node)
		{
			const double Edge = planet::nodeEdgeLengthM(Node, Radius);
			const planet::Vec3d Middle = planet::nodeCenterDirection(Node) * GroundRadiusM;
			const double First = bColumn && Column(Node) ? 1.e4 : 1.;
			const auto From = [&](const planet::Vec3d& Eye) { return FMath::Max3(1., planet::length(Eye) - GroundRadiusM, planet::length(Middle - Eye) - .71 * Edge); };
			const double Away = Arrival ? FMath::Min(From(CameraPlanetM), From(Arrival->positionM)) : From(CameraPlanetM);
			// (The land round the feet, or round the place where the ship will stand, counts eight times: it has to be there first.)
			const double Off = planet::length(planet::nodeCenterDirection(Node) - Foot) * Radius - .71 * Edge;
			const double Near = bFeet ? 1. + 7. * FMath::Clamp((500. - Off) / 300., 0., 1.) : 1.;
			return First * Near * (LandForWoods() ? Matters(Node) : 1.) * Edge / Away * (SightRank(Node, CameraPlanetM, PlannedLook) > 0 ? .4 : 1.);
		};
	}
	planet::TileSteps Steps;
	if (bSeenFirst)
	{
		Steps.bySize = AltitudeM > 200.;
		// (Of a tile of 49 km at the feet of a hill sixteen quarters were made before one of them showed, most of them out of the picture. Near the eye only what lies in it goes two steps.)
		if (Steps.bySize && !Column)
		{
			Column = [Radius, CameraPlanetM, GroundRadiusM, this](const planet::NodeId& Node)
			{
				const double Edge = planet::nodeEdgeLengthM(Node, Radius);
				return Edge > 800. && planet::length(planet::nodeCenterDirection(Node) * GroundRadiusM - CameraPlanetM) - .71 * Edge < 3000. && SightRank(Node, CameraPlanetM, PlannedLook) == 0;
			};
		}
		const double HorizonSeenM = FMath::Sqrt(2. * Radius * FMath::Max(2., AltitudeM)) + 30000.; // (30 km more: peaks stand out behind it)
		Steps.seen = [&, HorizonSeenM](const planet::NodeId& Node)
		{
			const double Off = planet::length(planet::nodeCenterDirection(Node) * GroundRadiusM - CameraPlanetM) - .71 * planet::nodeEdgeLengthM(Node, Radius);
			return Off < 3000. || (Off < HorizonSeenM && SightRank(Node, CameraPlanetM, PlannedLook) < 2);
		};
	}
	if (bFlying)
	{
		// What looks coarsest from anywhere on the way, and four times as much what the ship flies over, in a strip half as wide to each side as she is high.
		const planet::Vec3d Goal = Arrival ? Arrival->positionM : CameraPlanetM;
		const auto OffWay = [](const planet::Vec3d& P, const planet::Vec3d& A, const planet::Vec3d& B)
		{
			const planet::Vec3d Way = B - A;
			const double Long2 = planet::dot(Way, Way);
			return planet::length(P - (A + Way * (Long2 > 1.e-6 ? FMath::Clamp(planet::dot(P - A, Way) / Long2, 0., 1.) : 0.)));
		};
		// (On the way down there is time for a few hundred tiles, and level by level over the whole view they were spent before the landing place had its turn: at 1 km up it lay in a tile of 3 km, and its
		// trees waited for their ground. Counted 32 times it goes first, to a kilometre round, and in the lab the rest of the view comes out better for it as well.)
		// And a far range before a far meadow: a tile counts by how far its land really lies from what is drawn (planet::landError). Counted by size alone everything beyond eight kilometres stood three
		// steps too coarse for a whole minute at 200 m/s, and a ridge of crags was a smooth hump (seen on 29 December). In the lab the shape is off by 1.5 to 4 pixels there now, where it was 5 to 13.
		const bool bLands = Stream->Landing.IsSet();
		if (LandErrors.Num() > 4 * (ShownChunks.Num() + ReadyChunks.Num()) + 2000)
		{
			for (auto It = LandErrors.CreateIterator(); It; ++It) { if (!ShownChunks.Contains(It.Key()) && !ReadyChunks.Contains(It.Key())) { It.RemoveCurrent(); } }
		}
		Coarseness = [this, bLands, Radius, GroundRadiusM, AltitudeM, CameraPlanetM, Goal, OffWay, From = planet::normalized(CameraPlanetM) * Radius, To = planet::normalized(Goal) * Radius](const planet::NodeId& Node)
		{
			const double Edge = planet::nodeEdgeLengthM(Node, Radius);
			const planet::Vec3d Middle = planet::nodeCenterDirection(Node);
			const double Away = FMath::Max3(1., AltitudeM, OffWay(Middle * GroundRadiusM, CameraPlanetM, Goal) - .71 * Edge);
			const double Off = OffWay(Middle * Radius, From, To) - .71 * Edge;
			const double Strip = 1. + 3. * FMath::Clamp(1. - (Off - .5 * AltitudeM + 100.) / 300., 0., 1.) * FMath::Clamp((1500. - AltitudeM) / 500., 0., 1.);
			const double Pull = bLands ? 1. + 31. * FMath::Clamp(1. - (planet::length(Middle * Radius - To) - .71 * Edge - 1000.) / 600., 0., 1.) : 1.;
			// (A step in between that is not made yet has the shape of the tile that stands there.)
			const float* Error = LandErrors.Find(planet::packNodeId(Node));
			for (planet::NodeId Up = Node; !Error && Up.level > 4;) { Up = {Up.face, uint8(Up.level - 1), Up.x >> 1, Up.y >> 1}; Error = LandErrors.Find(planet::packNodeId(Up)); }
			const double Shape = Error ? FMath::Clamp(.2 + 2400. * *Error, .2, 12.) : 1.;
			return FMath::Max(Strip, Pull) * Shape * Edge / Away * (Pull < 1.5 && SightRank(Node, CameraPlanetM, PlannedLook) > 0 ? .4 : 1.);
		};
		Steps.levels = 1;
		Steps.most = Leaves.size() * 3 / 2;
	}
	auto Plan = planet::planTerrainStream(Displayed, Leaves, bVistaFastUpload ? -1 : HorizonLevel, NearCount, Model->nature() ? 4 : planet::kMaxQuadtreeLevel, NearFirstM > 200. ? NearCount : 9, Coarseness, Column, Steps);
	NearExchanges = 0;
	for (size_t Near = 0; NearExchanges < Plan.exchanges.size() && Near < NearCount; ++NearExchanges) { Near += Plan.exchanges[NearExchanges].reveal.size(); }
	Stream->bFillingHorizon = Plan.coverEnd != 0;
	PatchExchanges = std::move(Plan.exchanges);
	WantedChunks.Reset(); StepChunks.Reset();
	ChunkLaunchQueue.Reset();
	TakeBackLand();
	for (const auto& Leaf : Leaves) { WantedChunks.Add(planet::packNodeId(Leaf)); }
	for (size_t K = 0; LightSteps() && Model->nature() && K < PatchExchanges.size(); ++K) { for (const uint64 Key : PatchExchanges[K].reveal) { if (!WantedChunks.Contains(Key)) { StepChunks.Add(Key); } } }
	// Enqueue only keys with a real exchange. Never strand an uploaded
	// temporary tile in ReadyChunks after a turn or a change in altitude.
	for (auto It = PatchExchanges.rbegin(); It != PatchExchanges.rend(); ++It)
	{
		for (auto Tile = It->reveal.rbegin(); Tile != It->reveal.rend(); ++Tile)
		{
			const uint64 Key = *Tile;
			WantedChunks.Add(Key);
			if (!ReadyChunks.Contains(Key) && !PendingChunks.Contains(Key))
			{
				ChunkLaunchQueue.Add(planet::unpackNodeId(Key));
			}
		}
	}
	ExchangesLeft = static_cast<int32>(PatchExchanges.size());
	if (bWoodOrder)
	{
		UE_LOG(LogTemp, Display, TEXT("[woods] the land in a new order: %d tiles keep trees waiting, %d go a step finer, %d queued, in %.1f ms"), Stream->WoodFaults.Num(), Stream->FinerLand.Num(), ChunkLaunchQueue.Num(), (FPlatformTime::Seconds() - PlanBegan) * 1000.);
	}
	if (bForceReselect || ExchangesLeft == 0)
	{
		PromoteReadyTerrainChunks(bForceReselect);
	}
}

void APlanetActor::UpdateUnderstory(const planet::Vec3d& CameraPlanetM)
{
	if (!GetWorld()) { return; }
	const double Now = GetWorld()->GetTimeSeconds();
	const double Dt = Now - LastBreezeTime;
	if (LastBreezeTime >= 0. && Dt >= 0. && Dt < .10) { return; }
	const bool bReset = LastBreezeTime < 0. || Dt < 0. || Dt > 1.;
	LastBreezeTime = Now;
	const planet::Weather Air = planet::weatherAt(Climate(), CameraPlanetM, SpaceCloudscape::Clock(GetWorld()));
	const FVector Breeze = PlanetUnreal::Direction(Air.windMps);
	LastBreeze = bReset ? Breeze : FMath::Lerp(LastBreeze, Breeze, 1. - FMath::Exp(-Dt*2.7));
	const FLinearColor Wind(static_cast<float>(LastBreeze.X), static_cast<float>(LastBreeze.Y),
		static_cast<float>(LastBreeze.Z), 1.f);
	for (const auto& Entry : Understory)
	{
		if (Entry.Value) { Entry.Value->SetVectorParameterValue(TEXT("Breeze"), Wind); }
	}
}

void APlanetActor::UpdateSeaMaterialForAltitude(const double AltitudeM, const planet::Vec3d& CameraPlanetM)
{
	if (!SeaDynamicMaterial || !VisualConfig.bHasWater || VisualConfig.bLavaOcean)
	{
		return;
	}
	// Finish fading to the far response by 34 km, before the 38–50 km
	// hysteresis band. Neither direction of travel reveals a material pop.
	const bool bWantOrbitSea = OrbitSeaMaterial != nullptr && (bUseOrbitSea ? (AltitudeM > 38000.0) : (AltitudeM > 50000.0));
	if (bWantOrbitSea != bUseOrbitSea)
	{
		bUseOrbitSea = bWantOrbitSea;
		UMaterialInterface* TargetSeaMat = bUseOrbitSea
			? static_cast<UMaterialInterface*>(OrbitSeaMaterial.Get())
			: static_cast<UMaterialInterface*>(SeaDynamicMaterial.Get());
		if (TargetSeaMat)
		{
			for (TPair<uint64, TObjectPtr<UProceduralMeshComponent>>& Pair : ShownChunks)
			{
				if (UProceduralMeshComponent* Chunk = Pair.Value.Get(); Chunk && Chunk->GetNumSections() > 1)
				{
					Chunk->SetMaterial(1, TargetSeaMat);
				}
			}
			for (TPair<uint64, TObjectPtr<UProceduralMeshComponent>>& Pair : ReadyChunks)
			{
				if (UProceduralMeshComponent* Chunk = Pair.Value.Get(); Chunk && Chunk->GetNumSections() > 1)
				{
					Chunk->SetMaterial(1, TargetSeaMat);
				}
			}
		}
	}

	// Use wind at the sea surface. The wind at the ship may be very
	// different, especially on the way out of an eyewall. In a continuous
	// flight short gusts can stir the water but cannot spin the swell.
	if (AltitudeM < 38000. && GetWorld())
	{
		const double Now = GetWorld()->GetTimeSeconds();
		const double Elapsed = Now - SeaSampleTime;
		const planet::Vec3d Surface = planet::normalized(CameraPlanetM) * Model->radiusM();
		const planet::Vec3d Offset = Surface - SeaSampleM;
		const bool bReset = SeaSampleTime < 0. || Elapsed < 0. || Elapsed > 2.
			|| planet::dot(Offset, Offset) > 1800.*1800.;
		if (bReset || Elapsed >= .12)
		{
			const planet::Weather Air = planet::weatherAt(Climate(), Surface, SpaceCloudscape::Clock(GetWorld()));
			const double Respond = bReset ? 1. : 1. - FMath::Exp(-Elapsed / 2.4);
			SeaBreeze = SeaBreeze + (Air.windMps - SeaBreeze) * Respond;
			SeaSampleM = Surface;
			SeaSampleTime = Now;
			const FVector Wind = PlanetUnreal::Direction(SeaBreeze);
			SeaDynamicMaterial->SetVectorParameterValue(TEXT("WindSea"), FLinearColor(
				static_cast<float>(Wind.X), static_cast<float>(Wind.Y), static_cast<float>(Wind.Z), 1.f));
			SteerSea(PlanetUnreal::Direction(planet::normalized(Surface)), Wind, bReset ? 0. : Elapsed);
		}
	}

	const float OrbitBlend = static_cast<float>(FMath::SmoothStep(5500., 34000., AltitudeM));
	if (LastSeaOrbitBlend >= 0.f && FMath::Abs(OrbitBlend - LastSeaOrbitBlend) < .003f
		&& OrbitBlend > 0.f && OrbitBlend < 1.f) { return; }
	if (LastSeaOrbitBlend == OrbitBlend) { return; }
	LastSeaOrbitBlend = OrbitBlend;
	SeaDynamicMaterial->SetScalarParameterValue(TEXT("ShelfBlend"), OrbitBlend);

}

void APlanetActor::IndexClearing(const int32 ClearingIdx, const bool bInsert)
{
	const FClearing& Clearing = Clearings[ClearingIdx];
	if (!Clearing.WorldBounds.IsValid) { return; }
	if (Clearing.WorldBounds.GetExtent().GetMax() > 16000.)
	{
		if (bInsert) { LargeClearings.Add(ClearingIdx); }
		else { LargeClearings.RemoveSingle(ClearingIdx); }
		return;
	}
	const int32 MinBx = static_cast<int32>(FMath::FloorToInt64(Clearing.WorldBounds.Min.X / ClearingGridCellCm));
	const int32 MaxBx = static_cast<int32>(FMath::FloorToInt64(Clearing.WorldBounds.Max.X / ClearingGridCellCm));
	const int32 MinBy = static_cast<int32>(FMath::FloorToInt64(Clearing.WorldBounds.Min.Y / ClearingGridCellCm));
	const int32 MaxBy = static_cast<int32>(FMath::FloorToInt64(Clearing.WorldBounds.Max.Y / ClearingGridCellCm));
	const int32 MinBz = static_cast<int32>(FMath::FloorToInt64(Clearing.WorldBounds.Min.Z / ClearingGridCellCm));
	const int32 MaxBz = static_cast<int32>(FMath::FloorToInt64(Clearing.WorldBounds.Max.Z / ClearingGridCellCm));
	for (int32 Bz = MinBz; Bz <= MaxBz; ++Bz)
	{
		for (int32 By = MinBy; By <= MaxBy; ++By)
		{
			for (int32 Bx = MinBx; Bx <= MaxBx; ++Bx)
			{
				const FIntVector Cell(Bx, By, Bz);
				if (bInsert)
				{
					ClearingGrid.FindOrAdd(Cell).Add(ClearingIdx);
				}
				else if (TArray<int32>* Bucket = ClearingGrid.Find(Cell))
				{
					Bucket->RemoveSingle(ClearingIdx);
					if (Bucket->IsEmpty()) { ClearingGrid.Remove(Cell); }
				}
			}
		}
	}
}

void APlanetActor::FClearing::Remember(UHierarchicalInstancedStaticMeshComponent* Mesh, int32 At,
	const FTransform& Before, bool bTree, bool bSolid)
{
	// A resident can keep a ship parked while revisiting the same
	// stream cell many times. Discard records for unloaded cells.
	if (Hidden.Num() >= 128 && Hidden.Num() % 128 == 0)
	{
		Hidden.RemoveAllSwap([](const FHidden& H) { return !H.Mesh.IsValid(); }, EAllowShrinking::No);
	}
	Hidden.Add(FHidden{Mesh, At, Before, bTree, bSolid});
}

void APlanetActor::ApplyClearingsToTransforms(const FVector& Origin, TArray<FTransform>& Transforms,
	UHierarchicalInstancedStaticMeshComponent* Instances, const bool bIsTreeLayer, const bool bIsSolidOrTree,
	bool* DeferLanding, int32 IndexOffset)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceFilterCover);
	if (Clearings.Num() == 0 || Transforms.IsEmpty())
	{
		return;
	}
	if (ClearingGrid.IsEmpty() && LargeClearings.IsEmpty())
	{
		return;
	}

	// Compute tight planet-local AABB of this mesh batch so open meadows/forests outside settlements
	// reject in O(1) without touching a single clearing.
	FBox InstBounds(ForceInit);
	for (const FTransform& T : Transforms)
	{
		InstBounds += (Origin + T.GetLocation());
	}
	if (!InstBounds.IsValid)
	{
		return;
	}
	TArray<int32,TInlineAllocator<8>> LargeHits;
	for (int32 I : LargeClearings)
	{
		if (Clearings[I].WorldBounds.Intersect(InstBounds)) { LargeHits.Add(I); }
	}
	if (LargeHits.IsEmpty())
	{
		const int32 MinBx = static_cast<int32>(FMath::FloorToInt64(InstBounds.Min.X / ClearingGridCellCm));
		const int32 MaxBx = static_cast<int32>(FMath::FloorToInt64(InstBounds.Max.X / ClearingGridCellCm));
		const int32 MinBy = static_cast<int32>(FMath::FloorToInt64(InstBounds.Min.Y / ClearingGridCellCm));
		const int32 MaxBy = static_cast<int32>(FMath::FloorToInt64(InstBounds.Max.Y / ClearingGridCellCm));
		const int32 MinBz = static_cast<int32>(FMath::FloorToInt64(InstBounds.Min.Z / ClearingGridCellCm));
		const int32 MaxBz = static_cast<int32>(FMath::FloorToInt64(InstBounds.Max.Z / ClearingGridCellCm));
		const int64 BucketCount = static_cast<int64>(MaxBx - MinBx + 1)
			* static_cast<int64>(MaxBy - MinBy + 1)
			* static_cast<int64>(MaxBz - MinBz + 1);
		if (BucketCount <= 512)
		{
			bool bAnyBucket = false;
			for (int32 Bz = MinBz; Bz <= MaxBz && !bAnyBucket; ++Bz)
			{
				for (int32 By = MinBy; By <= MaxBy && !bAnyBucket; ++By)
				{
					for (int32 Bx = MinBx; Bx <= MaxBx; ++Bx)
					{
						if (ClearingGrid.Contains(FIntVector(Bx, By, Bz)))
						{
							bAnyBucket = true;
							break;
						}
					}
				}
			}
			if (!bAnyBucket)
			{
				return;
			}
		}
	}

	constexpr double FringeWidthCm = 145.0;
	constexpr double MaxWarpCm = 45.0;

	auto TestClearing = [&](const int32 ClearingIdx, const int32 InstanceIdx, const FVector& At, FTransform& T) -> bool
	{
		FClearing& Clearing = Clearings[ClearingIdx];
		if (Clearing.bTreesAndRocksOnly && !bIsSolidOrTree)
		{
			return false;
		}
		if (!Clearing.WorldBounds.IsInsideOrOn(At))
		{
			return false;
		}
		if (Clearing.bLanding && DeferLanding)
		{
			*DeferLanding = true;
			return false;
		}
		const FVector In = Clearing.InvFrame.TransformPosition(At);
		if (FMath::Abs(In.Z) >= 6000.0)
		{
			return false;
		}
		const double CanopyPadCm = (bIsTreeLayer && (Clearing.bLanding || !Clearing.bTreesAndRocksOnly)) ? 420.0 : 0.0;
		const bool bOrganicFeather = !bIsSolidOrTree && !Clearing.bTreesAndRocksOnly;
		const double MinX = Clearing.Box.Min.X - CanopyPadCm;
		const double MaxX = Clearing.Box.Max.X + CanopyPadCm;
		const double MinY = Clearing.Box.Min.Y - CanopyPadCm;
		const double MaxY = Clearing.Box.Max.Y + CanopyPadCm;

		if (!bOrganicFeather)
		{
			if (In.X > MinX && In.X < MaxX && In.Y > MinY && In.Y < MaxY)
			{
				if (Instances)
				{
					const FTransform Was = T;
					Clearing.Remember(Instances, InstanceIdx + IndexOffset, Was, bIsTreeLayer, bIsSolidOrTree);
				}
				T.SetScale3D(FVector(0.001));
				T.AddToTranslation(-At.GetSafeNormal() * 30000.0);
				return true;
			}
			return false;
		}

		const double Dx = FMath::Max(0.0, FMath::Max(MinX - In.X, In.X - MaxX));
		const double Dy = FMath::Max(0.0, FMath::Max(MinY - In.Y, In.Y - MaxY));
		const double DistOutsideCm = FMath::Sqrt(Dx * Dx + Dy * Dy);
		if (DistOutsideCm >= FringeWidthCm + MaxWarpCm)
		{
			return false;
		}

		if (DistOutsideCm <= 0.0)
		{
			if (Instances)
			{
				const FTransform Was = T;
				Clearing.Remember(Instances, InstanceIdx + IndexOffset, Was, bIsTreeLayer, bIsSolidOrTree);
			}
			T.SetScale3D(FVector(0.001));
			T.AddToTranslation(-At.GetSafeNormal() * 30000.0);
			return true;
		}

		const double WarpCm = ClearingEdgeNoise2DWithSeeds(In.X, In.Y, Clearing.NoiseSeedA, Clearing.NoiseSeedB) * MaxWarpCm;
		const double WarpedDistCm = DistOutsideCm + WarpCm;
		if (WarpedDistCm >= FringeWidthCm)
		{
			return false;
		}

		if (WarpedDistCm <= 0.0)
		{
			if (Instances) { Clearing.Remember(Instances, InstanceIdx + IndexOffset, T, bIsTreeLayer, bIsSolidOrTree); }
			T.SetScale3D(FVector(0.001));
			T.AddToTranslation(-At.GetSafeNormal() * 30000.0);
			return true;
		}

		const double SmoothT = FMath::Clamp(WarpedDistCm / FringeWidthCm, 0.0, 1.0);
		const double KeepProb = SmoothT * SmoothT * (3.0 - 2.0 * SmoothT);
		const uint64 InstHash = planet::mix64(
			(static_cast<uint64>(FMath::RoundToInt64(In.X * 2.0)) * 0x9E3779B97F4A7C15ull)
			^ (static_cast<uint64>(FMath::RoundToInt64(In.Y * 2.0)) * 0xBF58476D1CE4E5B9ull)
			^ (static_cast<uint64>(Clearing.Id) * 0x94D049BB133111EBull));
		if (planet::hashToUnit(InstHash) > KeepProb)
		{
			if (Instances) { Clearing.Remember(Instances, InstanceIdx + IndexOffset, T, bIsTreeLayer, bIsSolidOrTree); }
			T.SetScale3D(FVector(0.001));
			T.AddToTranslation(-At.GetSafeNormal() * 30000.0);
			return true;
		}

		const double ScaleTaper = FMath::Lerp(0.35, 1.0, SmoothT * 0.65 + KeepProb * 0.35);
		if (Instances) { Clearing.Remember(Instances, InstanceIdx + IndexOffset, T, bIsTreeLayer, bIsSolidOrTree); }
		T.SetScale3D(T.GetScale3D() * ScaleTaper);
		return false;
	};

	const int32 Count = Transforms.Num();
	for (int32 InstanceIdx = 0; InstanceIdx < Count; ++InstanceIdx)
	{
		FTransform& T = Transforms[InstanceIdx];
		if (T.GetScale3D().X < 0.01)
		{
			continue;
		}
		const FVector At = Origin + T.GetLocation();
		const FIntVector BucketKey(
			static_cast<int32>(FMath::FloorToInt64(At.X / ClearingGridCellCm)),
			static_cast<int32>(FMath::FloorToInt64(At.Y / ClearingGridCellCm)),
			static_cast<int32>(FMath::FloorToInt64(At.Z / ClearingGridCellCm)));
		bool bHidden = false;
		if (const TArray<int32>* Bucket = ClearingGrid.Find(BucketKey))
		{
			for (const int32 ClearingIdx : *Bucket)
			{
				if (TestClearing(ClearingIdx, InstanceIdx, At, T))
				{
					bHidden = true;
					break;
				}
			}
		}
		if (!bHidden)
		{
			for (const int32 ClearingIdx : LargeHits)
			{
				if (TestClearing(ClearingIdx, InstanceIdx, At, T))
				{
					break;
				}
			}
		}
	}
}

bool APlanetActor::HideIn(FClearing& Clearing, UHierarchicalInstancedStaticMeshComponent* Instances,
	const double CellEdgeM, const bool bIsTreeLayer, const bool bIsSolidOrTree)
{
	if (!Instances || (Clearing.bTreesAndRocksOnly && !bIsSolidOrTree))
	{
		return false;
	}
	// (Instances are kept against their cell's middle; the clearing against the planet.)
	const FVector Origin = Instances->GetRelativeLocation();
	const FVector Middle = Clearing.CachedCenter;
	// For tall regional trees, add a canopy buffer around buildings/pads so trunks and branches never
	// clip into walls or landing decks while grass and wildflowers grow right up to the physical curb.
	const double CanopyPadCm = (bIsTreeLayer && (Clearing.bLanding || !Clearing.bTreesAndRocksOnly)) ? 420.0 : 0.0;
	// For non-solid ground cover (grass, wildflowers, ferns, herbs), feather the perimeter organically
	// across a 145 cm fringe warped by +/-45 cm 2D noise with smooth probabilistic thinning + scale taper
	// (0.35x -> 1.0x) so meadows naturally hug pads, paths, and walls with ZERO straight lawnmower edges.
	const bool bOrganicFeather = !bIsSolidOrTree && !Clearing.bTreesAndRocksOnly;
	constexpr double FringeWidthCm = 145.0;
	constexpr double MaxWarpCm = 45.0;
	const double OuterPadCm = bOrganicFeather ? (FringeWidthCm + MaxWarpCm) : CanopyPadCm;
	const double CellRadiusCm = FMath::Max(CellEdgeM * 85.0, 4000.0) + 2500.0;
	const double MaxDist = CellRadiusCm + Clearing.CachedRadius + OuterPadCm;
	if (FVector::DistSquared(Origin, Middle) > MaxDist * MaxDist)
	{
		return false;
	}
	if (bIsTreeLayer) { UnseatWood(Instances); } // (it is asked for its trees' true places)
	const double MinX = Clearing.Box.Min.X - CanopyPadCm;
	const double MaxX = Clearing.Box.Max.X + CanopyPadCm;
	const double MinY = Clearing.Box.Min.Y - CanopyPadCm;
	const double MaxY = Clearing.Box.Max.Y + CanopyPadCm;
	bool bAny = false;
	const int32 Count = Instances->GetInstanceCount();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FTransform Was;
		if (!Instances->GetInstanceTransform(Index, Was, false))
		{
			continue;
		}
		if (Was.GetScale3D().X < 0.01)
		{
			continue;
		}
		const FVector At = Origin + Was.GetLocation();
		if (Clearing.WorldBounds.IsValid && !Clearing.WorldBounds.IsInsideOrOn(At))
		{
			continue;
		}
		const FVector In = Clearing.InvFrame.TransformPosition(At);
		if (FMath::Abs(In.Z) >= 6000.0)
		{
			continue;
		}
		if (!bOrganicFeather)
		{
			if (In.X > MinX && In.X < MaxX && In.Y > MinY && In.Y < MaxY)
			{
				// Out of sight and out of the way: small, and three hundred metres down.
				Clearing.Remember(Instances, Index, Was, bIsTreeLayer, bIsSolidOrTree);
				FTransform Gone = Was;
				Gone.SetScale3D(FVector(0.001));
				Gone.AddToTranslation(-At.GetSafeNormal() * 30000.0);
				Instances->UpdateInstanceTransform(Index, Gone, false, false, true);
				bAny = true;
			}
			continue;
		}

		// Euclidean distance outside the hard-cleared core footprint (naturally rounds box corners too).
		const double Dx = FMath::Max(0.0, FMath::Max(MinX - In.X, In.X - MaxX));
		const double Dy = FMath::Max(0.0, FMath::Max(MinY - In.Y, In.Y - MaxY));
		const double DistOutsideCm = FMath::Sqrt(Dx * Dx + Dy * Dy);
		if (DistOutsideCm >= FringeWidthCm + MaxWarpCm)
		{
			continue;
		}

		if (DistOutsideCm <= 0.0)
		{
			// Strictly inside physical pad/building/road footprint: 100% hard-cleared.
			Clearing.Remember(Instances, Index, Was, bIsTreeLayer, bIsSolidOrTree);
			FTransform Gone = Was;
			Gone.SetScale3D(FVector(0.001));
			Gone.AddToTranslation(-At.GetSafeNormal() * 30000.0);
			Instances->UpdateInstanceTransform(Index, Gone, false, false, true);
			bAny = true;
			continue;
		}

		const double WarpCm = ClearingEdgeNoise2DWithSeeds(In.X, In.Y, Clearing.NoiseSeedA, Clearing.NoiseSeedB) * MaxWarpCm;
		const double WarpedDistCm = DistOutsideCm + WarpCm;
		if (WarpedDistCm >= FringeWidthCm)
		{
			continue;
		}

		if (WarpedDistCm <= 0.0)
		{
			// Inside the organic wavy edge: hide tuft cleanly.
			Clearing.Remember(Instances, Index, Was, bIsTreeLayer, bIsSolidOrTree);
			FTransform Gone = Was;
			Gone.SetScale3D(FVector(0.001));
			Gone.AddToTranslation(-At.GetSafeNormal() * 30000.0);
			Instances->UpdateInstanceTransform(Index, Gone, false, false, true);
			bAny = true;
			continue;
		}

		const double T = FMath::Clamp(WarpedDistCm / FringeWidthCm, 0.0, 1.0);
		const double KeepProb = T * T * (3.0 - 2.0 * T);
		const uint64 InstHash = planet::mix64(
			(static_cast<uint64>(FMath::RoundToInt64(In.X * 2.0)) * 0x9E3779B97F4A7C15ull)
			^ (static_cast<uint64>(FMath::RoundToInt64(In.Y * 2.0)) * 0xBF58476D1CE4E5B9ull)
			^ (static_cast<uint64>(Clearing.Id) * 0x94D049BB133111EBull));
		if (planet::hashToUnit(InstHash) > KeepProb)
		{
			Clearing.Remember(Instances, Index, Was, bIsTreeLayer, bIsSolidOrTree);
			FTransform Gone = Was;
			Gone.SetScale3D(FVector(0.001));
			Gone.AddToTranslation(-At.GetSafeNormal() * 30000.0);
			Instances->UpdateInstanceTransform(Index, Gone, false, false, true);
			bAny = true;
		}
		else
		{
			// Surviving fringe tuft: scale-taper smoothly (0.35x -> 1.0x) into the full meadow!
			const double ScaleTaper = FMath::Lerp(0.35, 1.0, T * 0.65 + KeepProb * 0.35);
			Clearing.Remember(Instances, Index, Was, bIsTreeLayer, bIsSolidOrTree);
			FTransform Tapered = Was;
			Tapered.SetScale3D(Was.GetScale3D() * ScaleTaper);
			Instances->UpdateInstanceTransform(Index, Tapered, false, false, true);
			bAny = true;
		}
	}
	if (bAny)
	{
		Instances->MarkRenderStateDirty();
	}
	return bAny;
}

int32 APlanetActor::AddClearing(const FTransform& FrameWorld, const FBox& BoxCm, const bool bTreesAndRocksOnly)
{
	return RegisterClearing(FrameWorld, BoxCm, bTreesAndRocksOnly, false);
}

int32 APlanetActor::AddLandingClearance(const FTransform& FrameWorld, const FBox& BoxCm)
{
	return RegisterClearing(FrameWorld, BoxCm, true, true);
}

int32 APlanetActor::RegisterClearing(const FTransform& FrameWorld, const FBox& BoxCm, bool bTreesAndRocksOnly, bool bLanding)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceAddClearing);
	const int32 Index = Clearings.Add(FClearing{});
	FClearing& Clearing = Clearings[Index];
	Clearing.Id = NextClearing++;
	ClearingById.Add(Clearing.Id, Index);
	Clearing.Frame = FrameWorld.GetRelativeTransform(GetActorTransform());
	Clearing.InvFrame = Clearing.Frame.Inverse();
	Clearing.Box = BoxCm;
	Clearing.CachedCenter = Clearing.Frame.TransformPosition(Clearing.Box.GetCenter());
	Clearing.CachedRadius = Clearing.Box.GetExtent().Size();
	Clearing.NoiseSeedA = planet::mix64(static_cast<uint64>(Clearing.Id) ^ 0xA24BAED4963EE407ull);
	Clearing.NoiseSeedB = planet::mix64(static_cast<uint64>(Clearing.Id) ^ 0x9FB21C651E98DF25ull);
	Clearing.bTreesAndRocksOnly = bTreesAndRocksOnly;
	Clearing.bLanding = bLanding;
	// Conservative planet-local AABB covering the clearing XY footprint (incl. 420 cm tree canopy pad)
	// and full +/-6000 cm vertical acceptance band used by HideIn/ApplyClearingsToTransforms.
	const double PadXY = bTreesAndRocksOnly && !bLanding ? 0.0 : 420.0;
	const FVector LocalMin(Clearing.Box.Min.X - PadXY, Clearing.Box.Min.Y - PadXY, -6000.0);
	const FVector LocalMax(Clearing.Box.Max.X + PadXY, Clearing.Box.Max.Y + PadXY, 6000.0);
	FBox Bounds(ForceInit);
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const FVector LocalPt(
			(Corner & 1) ? LocalMax.X : LocalMin.X,
			(Corner & 2) ? LocalMax.Y : LocalMin.Y,
			(Corner & 4) ? LocalMax.Z : LocalMin.Z);
		Bounds += Clearing.Frame.TransformPosition(LocalPt);
	}
	Clearing.WorldBounds = Bounds;
	IndexClearing(Index, true);
	if (Stream && Stream->bIslandCanopy) { Stream->bIslandCutsDirty = true; }
	if (!Clearing.bTreesAndRocksOnly) { InvalidateFieldCut(Clearing.WorldBounds); }

	const int32 NumLayers = Layers.Num();
	for (int32 LayerIdx = 0; LayerIdx < NumLayers; ++LayerIdx)
	{
		FLayer& Layer = Layers[LayerIdx];
		const bool bIsTreeLayer = (LayerIdx == 0) || (LayerIdx == NumLayers - 1);
		const bool bIsSolidOrTree = bIsTreeLayer
			|| (Stream.IsValid() && Stream->Kinds.IsValidIndex(LayerIdx - 1) && Stream->Kinds[LayerIdx - 1].bSolid);
		if (bTreesAndRocksOnly && !bIsSolidOrTree) { continue; }
		for (auto& Pair : Layer.Cells)
		{
			for (UHierarchicalInstancedStaticMeshComponent* Each : Pair.Value)
			{
				if (Each)
				{
					const bool bPrevRebuild = Each->bAutoRebuildTreeOnInstanceChanges;
					Each->bAutoRebuildTreeOnInstanceChanges = false;
					const bool bModified = HideIn(Clearing, Each, Layer.CellEdgeM, bIsTreeLayer, bIsSolidOrTree);
					Each->bAutoRebuildTreeOnInstanceChanges = bPrevRebuild;
					if (bModified)
					{
						Each->BuildTreeIfOutdated(true, false);
					}
				}
			}
		}
	}
	return Clearing.Id;
}

void APlanetActor::RemoveClearing(const int32 Id)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceRemoveClearing);
	int32 Found = INDEX_NONE;
	if (!ClearingById.RemoveAndCopyValue(Id, Found))
	{
		return;
	}
	// Unindex first. Where hull, ramp and a pad overlap, re-evaluate
	// solid obstacles against remaining footprints before restoring.
	IndexClearing(Found, false);
	if (Stream && Stream->bIslandCanopy) { Stream->bIslandCutsDirty = true; }
	TSet<UHierarchicalInstancedStaticMeshComponent*> Touched;
	TArray<FTransform> Restored;
	Restored.SetNum(1);
	for (const auto& Each : Clearings[Found].Hidden)
	{
		UHierarchicalInstancedStaticMeshComponent* Instances = Each.Mesh.Get();
		if (!Instances || Each.Index >= Instances->GetInstanceCount()) { continue; }
		Restored[0] = Each.Before;
		if (Each.bSolid && Clearings.Num() > 1)
		{
			ApplyClearingsToTransforms(Instances->GetRelativeLocation(),Restored,Instances,
				Each.bTree,true,nullptr,Each.Index);
			if (Restored[0].GetScale3D().X < .01) { continue; }
		}
		Instances->UpdateInstanceTransform(Each.Index, Restored[0], false, false, true);
		Touched.Add(Instances);
	}
	for (UHierarchicalInstancedStaticMeshComponent* Each : Touched)
	{
		Each->BuildTreeIfOutdated(true, false);
		Each->MarkRenderStateDirty();
	}
	if (!Clearings[Found].bTreesAndRocksOnly) { InvalidateFieldCut(Clearings[Found].WorldBounds); }
	Clearings.RemoveAt(Found);
}

void APlanetActor::RemoveCell(FLayer& Layer, const int32 LayerIndex, const uint64 Key)
{
	if (TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>>* Components = Layer.Cells.Find(Key))
	{
		for (UHierarchicalInstancedStaticMeshComponent* Component : *Components)
		{
			if (Component)
			{
				Component->DestroyComponent();
			}
		}
		Layer.Cells.Remove(Key);
	}
	if (LayerIndex == 0) { NetTrees.Remove(Key); if (Stream) { Stream->Seats.Remove(Key); } }
	int32 Count = 0;
	if (Layer.CellInstances.RemoveAndCopyValue(Key, Count))
	{
		if (Layer.MeadowTier != INDEX_NONE) { bDirtyMeadow = true; }
		(LayerIndex == 0 ? TreeCount : CoverCount) -= Count;
	}
}

void APlanetActor::UpdateLayers(const planet::Vec3d& CameraPlanetM, const double GroundHeightM)
{
	// (-NearWoods: who turns on the spot is given the woods they look at now, and what a ridge hides or lies behind one's back counts as three or four times as far away, no longer as last of all: a square of
	// wood 1.4 km off stayed bare paint for twenty seconds after the eye had turned to it, while others behind its back were planted. Seen on 29 December at Valehaven.)
	static const bool bNearWoods = PlanetUnreal::Bundled(TEXT("NearWoods"));
	const bool bTurned = bNearWoods && Model->nature() && !Layers.IsEmpty() && !Layers[0].LaunchQueue.IsEmpty() && FVector::DotProduct(StreamLook, LayerLook) < .80 && FPlatformTime::Seconds() - LayerAtS > .5;
	// (The small plants' own order follows the eye as well. Nothing is chosen anew.)
	if (Model->nature() && bHasCamera && FeetFirst() && FeetOrder(SeenFromM, EyeSpeedMps) && FVector::DotProduct(StreamLook, LayerLook) < .80 && FPlatformTime::Seconds() - LayerAtS > .5)
	{
		TArray<TPair<double, planet::NodeId>> Order;
		for (int32 Index = 1; Index < Layers.Num() - 1; ++Index)
		{
			if (Layers[Index].LaunchQueue.Num() < 2) { continue; }
			Order.Reset();
			for (const planet::NodeId& Node : Layers[Index].LaunchQueue)
			{
				const planet::Vec3d Off = planet::nodeCenterDirection(Node) * (Model->radiusM() + GroundHeightM) - CameraPlanetM;
				Order.Emplace(FeetTurn(Off, CameraPlanetM, EyeVelocityMps, StreamLook) + (planet::length(Off) < 60. + Layers[Index].CellEdgeM ? 0. : 1.e6 * SightRank(Node, CameraPlanetM, StreamLook)), Node);
			}
			Order.Sort([](const auto& A, const auto& B) { return A.Key > B.Key; }); // (the nearest is popped from the back)
			for (int32 K = 0; K < Order.Num(); ++K) { Layers[Index].LaunchQueue[K] = Order[K].Value; }
		}
		if (!bTurned) { LayerLook = StreamLook; LayerAtS = FPlatformTime::Seconds(); }
	}
	// (Above the trees at speed the choice of fifty kinds of cells was made anew for every picture, at fourteen milliseconds each.)
	if (bHasCamera && !bVistaLayerHintDirty && planet::length(CameraPlanetM - LayerCamera) < (FlightWoods() && SeenFromM > 60. ? FMath::Clamp(.15 * EyeSpeedMps, 1., 40.) : 1.0))
	{
		if (bTurned) // (only the order of the woods still missing: choosing all fifty kinds of cells anew costs fifty milliseconds)
		{
			LayerLook = StreamLook;
			LayerAtS = FPlatformTime::Seconds();
			const auto Turn = [&](const planet::NodeId& Node)
			{
				const double Away = planet::length(planet::nodeCenterDirection(Node) * (Model->radiusM() + GroundHeightM) - CameraPlanetM);
				const int32 Rank = Away < 60. + Layers[0].CellEdgeM ? 0 : SightRank(Node, CameraPlanetM, StreamLook);
				return Away * (Rank == 0 ? 1. : 2. + Rank);
			};
			TArray<TPair<double, planet::NodeId>> Order;
			for (const planet::NodeId& Node : Layers[0].LaunchQueue) { Order.Emplace(Turn(Node), Node); }
			Order.Sort([](const auto& A, const auto& B) { return A.Key > B.Key; }); // (the nearest is popped from the back)
			for (int32 K = 0; K < Order.Num(); ++K) { Layers[0].LaunchQueue[K] = Order[K].Value; }
		}
		return;
	}
	bVistaLayerHintDirty = false;
	LayerCamera = CameraPlanetM;
	LayerLook = StreamLook;
	LayerAtS = FPlatformTime::Seconds();

	const double Radius = Model->radiusM();
	const double GroundRadiusM = Radius + GroundHeightM;
	const double AltitudeM = planet::length(CameraPlanetM) - GroundRadiusM;
	const planet::Vec3d GroundDir = planet::normalized(CameraPlanetM);
	const double FrustumCosCut = bVistaFrustumActive
		? FMath::Cos(FMath::Min(VistaHalfFovRad + FMath::DegreesToRadians(24.0), planet::kPi))
		: -2.0;

	struct FLaunchCandidate
	{
		planet::NodeId Node;
		double DistanceM;
	};
	TArray<FLaunchCandidate> Candidates;
	for (int32 LayerIndex = 0; LayerIndex < Layers.Num(); ++LayerIndex)
	{
		FLayer& Layer = Layers[LayerIndex];
		const bool bTrunks = LayerIndex == Layers.Num() - 1;
		const double RangeM = bTrunks ? TrunkRangeM : LayerIndex == 0 ? TreeRangeM(AltitudeM) : Stream->Kinds[LayerIndex - 1].RangeM;
		const bool bHasMeshes = (bTrunks || LayerIndex == 0)
			? (bHasTrees && !TreeMeshes.IsEmpty())
			: !Stream->KindMeshes[LayerIndex - 1].IsEmpty();

		Swap(Layer.PreviousWanted, Layer.Wanted);
		Layer.Wanted.Reset();
		Candidates.Reset();
		// Use the same slant-distance bound in both tests. Crossing the
		// nominal range vertically used to evict every intersecting cell
		// at once, including the nearby cells on the opposite hillside.
		const bool bFieldCell = bFieldFrustum && GrassLens.IsSet() && Layer.GrassTier != INDEX_NONE;
		// A conservative bounding sphere includes leaning plants and whole
		// cells straddling the lens planes. Never crop a clump at the edge.
		const double BoundM = 1.1 * Layer.CellEdgeM + 3.;
		const double CellLimitM = RangeM + (bFieldCell ? BoundM : .75 * Layer.CellEdgeM);
		const double AltitudeLimitM = !bTrunks && OpenFieldDraw() ? CellLimitM : RangeM;
		if (!(FieldMode && Layer.GrassTier!=INDEX_NONE) && bHasMeshes && RangeM > 0.0 && AltitudeM < AltitudeLimitM)
		{
			const double FrustumMinDistM = FMath::Max(110.0, Layer.CellEdgeM * 1.45);
			for (const planet::NodeId& Node : NodesAround(GroundDir, Radius, Layer.CellLevel, RangeM + Layer.CellEdgeM))
			{
				// A cell is wanted while any of it could be within range. Its height is taken as the
				// ground's under the camera, which is close enough at these distances.
				const planet::Vec3d CentreDir = planet::nodeCenterDirection(Node);
				const planet::Vec3d Centre = CentreDir * (bFieldCell ? Radius+Model->heightAt(CentreDir) : GroundRadiusM);
				if (bFieldCell && !GrassLens->intersects(Centre, BoundM)) { continue; }
				const planet::Vec3d OffsetToCell = Centre - CameraPlanetM;
				const double DistToCellM = planet::length(OffsetToCell);
				const double Uneven = bTrunks || LayerIndex == 0 || Stream->Kinds[LayerIndex - 1].bEachEnds ? 0. : Stream->Kinds[LayerIndex - 1].Uneven;
				const double EndsAtM = Uneven > 0. ? CellLimitM - RangeM * Uneven * planet::hashToUnit(planet::mix64(planet::packNodeId(Node) ^ (uint64(LayerIndex) << 50))) : CellLimitM;
				if (DistToCellM < EndsAtM)
				{
					if (bVistaFrustumActive && DistToCellM > FrustumMinDistM)
					{
						const planet::Vec3d DirToCell = OffsetToCell * (1.0 / DistToCellM);
						if (planet::dot(DirToCell, VistaCamForward) < FrustumCosCut)
						{
							continue;
						}
					}
					const uint64 Key = planet::packNodeId(Node);
					Layer.Wanted.Add(Key);
					const bool bAgain = LayerIndex == 0 && DistToCellM < NetTreesFrom() + .6 * Layer.CellEdgeM && NetTrees.Contains(Key);
					if ((!Layer.Cells.Contains(Key) || bAgain) && !Layer.Pending.Contains(Key))
					{
						// (What grows behind a ridge or behind one's back is planted last. The nearest is felt and casts shadows from anywhere.)
						const int32 Rank = !Model->nature() || DistToCellM < 60. + Layer.CellEdgeM ? 0 : SightRank(Node, CameraPlanetM, StreamLook);
						double Turn = LayerIndex > 0 && !bTrunks && Model->nature() && FeetOrder(AltitudeM, EyeSpeedMps) ? FeetTurn(OffsetToCell, CameraPlanetM, EyeVelocityMps, StreamLook) : DistToCellM;
						if (LayerIndex == 0 && FlightWoods() && EyeSpeedMps > 30.)
						{
							// Whatever lies along the way of the next eight seconds comes before what is already falling behind.
							const planet::Vec3d Ahead = EyeVelocityMps * (1. / EyeSpeedMps);
							const double Along = FMath::Clamp(planet::dot(OffsetToCell, Ahead), 0., 8. * EyeSpeedMps);
							Turn = planet::length(OffsetToCell - Ahead * Along) + .5 * Along;
						}
						Candidates.Add(FLaunchCandidate{Node, bNearWoods && LayerIndex == 0 ? Turn * (Rank == 0 ? 1. : 2. + Rank) : Turn + 1.e6 * Rank});
					}
				}
			}
		}

		// The small kinds round the place where the ship will stand, from the moment that is sure: their own reach is shorter than the last seconds of the way down.
		if (FeetFirst() && TouchDown.IsSet() && LayerIndex > 0 && !bTrunks && bHasMeshes && RangeM > 0. && !(FieldMode && Layer.GrassTier != INDEX_NONE))
		{
			const double ReachM = FMath::Min(RangeM, FeetM) + .75 * Layer.CellEdgeM;
			for (const planet::NodeId& Node : NodesAround(*TouchDown, Radius, Layer.CellLevel, ReachM))
			{
				const double AwayM = planet::length(planet::nodeCenterDirection(Node) - *TouchDown) * Radius;
				const uint64 Key = planet::packNodeId(Node);
				if (AwayM > ReachM || Layer.Wanted.Contains(Key)) { continue; }
				Layer.Wanted.Add(Key);
				if (!Layer.Cells.Contains(Key) && !Layer.Pending.Contains(Key)) { Candidates.Add(FLaunchCandidate{Node, AwayM}); }
			}
		}

		// The wood round the landing place, from the moment -ForeseeLanding knows it: from high up its trees came into reach in the last seconds of a dive, and the ship stood on bare paint. (Not seen in the game yet.)
		static const bool bLandingWoods = PlanetUnreal::Bundled(TEXT("LandingWoods"));
		if (bLandingWoods && LayerIndex == 0 && Stream->Landing.IsSet() && bHasMeshes && RangeM > 0.)
		{
			const planet::Vec3d Place = planet::normalized(Stream->Landing->positionM);
			for (const planet::NodeId& Node : NodesAround(Place, Radius, Layer.CellLevel, 1500.))
			{
				const double AwayM = planet::length(planet::nodeCenterDirection(Node) - Place) * Radius;
				const uint64 Key = planet::packNodeId(Node);
				if (AwayM > 1500. || Layer.Wanted.Contains(Key)) { continue; }
				Layer.Wanted.Add(Key);
				if (!Layer.Cells.Contains(Key) && !Layer.Pending.Contains(Key)) { Candidates.Add(FLaunchCandidate{Node, AwayM}); }
			}
		}

		// Only inspect departures from the last selection. Unfinished jobs
		// are discarded in ShowFinishedWork unless the eye returns in time.
		for (const uint64 Key : Layer.PreviousWanted)
		{
			if (!Layer.Wanted.Contains(Key))
			{
				if (const auto* Components = Layer.Cells.Find(Key))
				{
					CellRetirements.enqueue(GFrameCounter, LayerIndex, Key, Components->Num());
				}
			}
		}

		// Sort only missing work and reuse the distances from selection.
		Candidates.Sort([](const FLaunchCandidate& A, const FLaunchCandidate& B)
		{
			return A.DistanceM > B.DistanceM; // the nearest is popped from the back
		});
		Layer.LaunchQueue.Reset(Candidates.Num());
		for (const FLaunchCandidate& Candidate : Candidates)
		{
			Layer.LaunchQueue.Add(Candidate.Node);
		}
	}
}
