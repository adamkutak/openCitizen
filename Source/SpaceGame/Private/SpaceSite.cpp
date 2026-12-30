#include "SpaceSite.h"
#include "Algo/AnyOf.h"
#include "SpaceDailyLife.h"
#include "SpaceFallComponent.h"
#include "SpaceFrontierWorks.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SpaceWalkNet.h"
#include "SpaceCarryYard.h"
#include "SpaceQuarterPatrons.h"
#include "SpaceTownsfolk.h"
#include "SpaceStreetFronts.h"
#include "SpacePlaceRoom.h"
#include "SpaceQuarterWalks.h"
#include "SpaceFootway.h"
#include "SpaceDaylight.h"
#include "SpaceRoomLights.h"

#include "Algo/Sort.h"
#include "Misc/Crc.h"
#include "Components/CapsuleComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/DirectionalLight.h"
#include "EngineUtils.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/BodySetup.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderTimer.h"
#include "RHI.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SpaceAnimInstance.h"
#include "SpaceBerthPose.h"
#include "SpaceCharacter.h"
#include "PlanetActor.h"
#include "PlanetUnreal.h"
#include "SpaceBattle.h"
#include "SpaceDiegeticScreen.h"
#include "SpaceGameMode.h"
#include "SpaceMetaHuman.h"
#include "SpaceStreetNames.h"
#include "SpaceMeridianTransit.h"
#include "SpaceWallWalk.h"
#include "SpaceConcord.h"
#include "SpaceCapitalQuay.h"
#include "SpaceShuttlePlan.h"
#include "SpaceSaffronMarket.h"
#include "SpaceWinterGarden.h"
#include "SpaceTernHouse.h"
#include "SpaceRainHouse.h"
#include "SpaceMedinaCraft.h"
#include "SpaceFacadeKit.h"
#include "SpaceSiteEnamels.h"
#include "SpaceKharisType.h"
#include "SpaceSettlementCraft.h"
#include "SpaceKharisSouk.h"
#include "SpaceCaravan.h"
#include "SpaceArcades.h"
#include "SpaceMeridianHomes.h"
#include "SpaceMeridianShops.h"
#include "SpaceMeridianWindward.h"
#include "SpaceMeridianQuarters.h"
#include "SpaceMeridianDistricts.h"
#include "SpaceMeridianWear.h"
#include "SpaceMeridianReadAhead.h"
#include "SpaceQuarterLights.h"
#include "SpaceMeridianDecks.h"
#include "SpaceMeridianBark.h"
#include "SpaceMeridianNursery.h"
#include "SpaceMeridianTopiary.h"
#include "SpaceFarCity.h"
#include "SpaceHallGlass.h"
#include "SpaceMedinaSteps.h"
#include "SpaceStationNight.h"
#include "SpaceStreetLife.h"
#include "SpaceMeridianSockets.h"
#include "SpaceStreetcar.h"
#include "SpaceSaffronRun.h"
#include "SpacePanelAim.h"
#include "SpaceOrbitalShuttle.h"
#include "SpaceShuttle.h"
#include "SpaceResidentRoster.h"
#include "SpaceChangeOver.h"
#include "SpaceNearPeople.h"
#include "SpaceResidentRange.h"
#include "SpacePadWalk.h"
#include "SpaceLocalCasting.h"
#include "SpaceShip.h"
#include "SpaceSystem.h"

static TAutoConsoleVariable<int32> CVarSpaceNoNpcs(
	TEXT("space.NoNpcs"),
	0,
	TEXT("When non-zero (or when -NoNpcs is passed on the command line), disables runtime world/interior/camp/crew NPC spawning for clean v0.1 exploration builds."),
	ECVF_Default);

bool ASpaceNpc::AreNpcsDisabled()
{
	return CVarSpaceNoNpcs.GetValueOnGameThread() != 0
		|| FParse::Param(FCommandLine::Get(), TEXT("NoNpcs"));
}

namespace
{
	// Sat in a ship's seat (cushion 49 cm off the floor), the hips are this much lower than standing.
	constexpr double SeatDropCm = 38.0;

	/** The limbs of someone sat in a flight seat, hands on its armrests (see FSpaceRidePose; the floor is SeatDropCm above the soles' own level). */
	FSpaceRidePose SeatedPose()
	{
		FSpaceRidePose Pose;
		Pose.LeanDeg = -5.f;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const double Left = Side == 0 ? 1.0 : -1.0;
			Pose.Knee[Side] = FVector(Left * 11.0, 41.0, SeatDropCm + 53.0);
			Pose.Ankle[Side] = FVector(Left * 11.0, 46.0, SeatDropCm + 10.0);
			Pose.Elbow[Side] = FVector(Left * 28.0, -4.0, SeatDropCm + 79.0);
			Pose.Wrist[Side] = FVector(Left * 31.0, 21.0, SeatDropCm + 77.0);
		}
		return Pose;
	}

	// Read-only block diagnostics. Body slots include holes and disabled
	// owners can retain a complete set of valid Chaos actors.
	void TraceSiteBlockBodies(const FString& Site, const TCHAR* Phase,
		const TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>>& Components, bool bDetails)
	{
		static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("TraceSiteBodies"));
		if (!bEnabled || Components.IsEmpty()) { return; }

		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceGame_TraceSiteBlockBodies);
		struct FCounts
		{
			int32 Instances = 0, Slots = 0, Bodies = 0, Query = 0, Simulation = 0;
			void Add(const FCounts& Count)
			{
				Instances += Count.Instances;
				Slots += Count.Slots;
				Bodies += Count.Bodies;
				Query += Count.Query;
				Simulation += Count.Simulation;
			}
		};
		FCounts Total;
		struct FMeshCounts : FCounts
		{
			const UBodySetup* Setup = nullptr;
		};
		TMap<const UStaticMesh*, FMeshCounts> ByMesh;
		for (const UHierarchicalInstancedStaticMeshComponent* Component : Components)
		{
			if (!IsValid(Component)) { continue; }
			const TArray<FBodyInstance*>& Slots = Component->GetInstanceBodies();
			FMeshCounts Count;
			Count.Instances = Component->GetInstanceCount();
			Count.Slots = Slots.Num();
			for (const FBodyInstance* Body : Slots)
			{
				if (!Body || !Body->IsValidBodyInstance()) { continue; }
				++Count.Bodies;
				const ECollisionEnabled::Type Mode = Body->GetCollisionEnabled();
				Count.Query += int32(CollisionEnabledHasQuery(Mode));
				Count.Simulation += int32(CollisionEnabledHasPhysics(Mode));
				if (bDetails && !Count.Setup) { Count.Setup = Body->GetBodySetup(); }
			}
			Total.Add(Count);
			if (bDetails && Component->GetStaticMesh() && Count.Bodies)
			{
				FMeshCounts& Sum = ByMesh.FindOrAdd(Component->GetStaticMesh());
				Sum.Add(Count);
				if (Count.Setup) { Sum.Setup = Count.Setup; }
			}
		}
		UE_LOG(LogTemp, Display, TEXT("[site-bodies] site=%s phase=%s instances=%d slots=%d valid=%d query=%d physics=%d"),
			*Site, Phase, Total.Instances, Total.Slots, Total.Bodies, Total.Query, Total.Simulation);
		ByMesh.ValueSort([](const FMeshCounts& A, const FMeshCounts& B) { return A.Bodies > B.Bodies; });
		for (const auto& Pair : ByMesh)
		{
			const FMeshCounts& Count = Pair.Value;
			if (Count.Bodies < 200) { break; }
			const UBodySetup* Setup = Count.Setup;
			UE_LOG(LogTemp, Display, TEXT("[site-body-mesh] site=%s valid=%d query=%d physics=%d simple_shapes=%d trimeshes=%d trace_flag=%d mesh=%s"),
				*Site, Count.Bodies, Count.Query, Count.Simulation,
				Setup ? Setup->AggGeom.GetElementCount() : -1, Setup ? Setup->TriMeshGeometries.Num() : -1,
				Setup ? int32(Setup->CollisionTraceFlag.GetValue()) : -1, *Pair.Key->GetPathName());
		}
	}

	FString ReportPath(const FString& Name)
	{
		return FPaths::ProjectContentDir() / TEXT("Places") / (Name + TEXT(".json"));
	}

	FString MeshPath(const FString& Name, const TCHAR* Suffix)
	{
		return FString::Printf(TEXT("/Game/Places/%s/SM_%s%s.SM_%s%s"), *Name, *Name, Suffix, *Name, Suffix);
	}

	// Normalizes a "/Game/Path/Asset" or "/Game/Path/Asset.Asset" string to an existing StaticMesh object path.
	// Also checks toggling an "SM_" asset prefix so both registry forms resolve cleanly.
	bool ResolveDirectMeshPath(const FString& RawPath, FString& OutObjectPath)
	{
		if (!RawPath.StartsWith(TEXT("/Game/")))
		{
			return false;
		}
		auto BuildObjPath = [](const FString& Path) -> FString
		{
			if (Path.Contains(TEXT(".")))
			{
				return Path;
			}
			const FString Asset = FPackageName::GetShortName(Path);
			return Path + TEXT(".") + Asset;
		};
		auto TryCandidate = [&OutObjectPath, &BuildObjPath](const FString& Candidate) -> bool
		{
			const FString ObjPath = BuildObjPath(Candidate);
			const FString PkgPath = FPackageName::ObjectPathToPackageName(ObjPath);
			if (FPackageName::DoesPackageExist(PkgPath))
			{
				OutObjectPath = ObjPath;
				return true;
			}
			return false;
		};

		auto TryWithSmToggle = [&TryCandidate](const FString& Path) -> bool
		{
			if (TryCandidate(Path))
			{
				return true;
			}
			const FString PkgOnly = FPackageName::ObjectPathToPackageName(Path);
			int32 SlashIdx = INDEX_NONE;
			if (PkgOnly.FindLastChar(TEXT('/'), SlashIdx))
			{
				const FString Dir = PkgOnly.Left(SlashIdx + 1);
				const FString Leaf = PkgOnly.Mid(SlashIdx + 1);
				const FString AltLeaf = Leaf.StartsWith(TEXT("SM_")) ? Leaf.Mid(3) : (TEXT("SM_") + Leaf);
				if (TryCandidate(Dir + AltLeaf))
				{
					return true;
				}
			}
			return false;
		};

		if (TryWithSmToggle(RawPath))
		{
			return true;
		}
		// Canonical modular folder aliases so Linux case-sensitive package lookups never fail on legacy kit folder names.
		static const TPair<const TCHAR*, const TCHAR*> FolderAliases[] = {
			{ TEXT("/Game/Art/Modular/UrbanStreetKit/"), TEXT("/Game/Art/Modular/urban_street_kit/") },
			{ TEXT("/Game/Art/Modular/KharisWallGate/"), TEXT("/Game/Art/Modular/kharis_wall_gate_kit/") },
			{ TEXT("/Game/Art/Modular/FrontierShanty/"), TEXT("/Game/Art/Modular/shanty_modular/") },
			{ TEXT("/Game/Art/Modular/shanty_modular/"), TEXT("/Game/Art/Modular/FrontierShanty/") },
			{ TEXT("/Game/Art/Modular/VesperGlacierCity/"), TEXT("/Game/Art/Modular/vesper_glacier_city_kit/") },
			{ TEXT("/Game/Art/Modular/JakkuVillageKit/"), TEXT("/Game/Art/Modular/jakku_village_kit/") },
			{ TEXT("/Game/Art/Modular/outpost_interior_military_kit/"), TEXT("/Game/Art/Modular/OutpostInteriorMilitaryKit/") },
			{ TEXT("/Game/Art/Modular/outpost_interior_industrial_kit/"), TEXT("/Game/Art/Modular/OutpostInteriorIndustrialKit/") },
			{ TEXT("/Game/Art/Modular/outpost_interior_frontier_kit/"), TEXT("/Game/Art/Modular/OutpostInteriorFrontierKit/") },
			{ TEXT("/Game/Art/Modular/micro_kit/"), TEXT("/Game/Art/Modular/MicroKit/") },
			{ TEXT("/Game/Art/Modular/micro_kit_hangar_armory/"), TEXT("/Game/Art/Modular/MicroKitHangarArmory/") },
			{ TEXT("/Game/Art/Modular/micro_kit_living_civic/"), TEXT("/Game/Art/Modular/MicroKitLivingCivic/") },
			{ TEXT("/Game/Art/Modular/micro_kit_transit_systems/"), TEXT("/Game/Art/Modular/MicroKitTransitSystems/") },
			{ TEXT("/Game/Art/Modular/micro_kit_high_society/"), TEXT("/Game/Art/Modular/MicroKitHighSociety/") },
			{ TEXT("/Game/Art/Modular/micro_kit_frontier/"), TEXT("/Game/Art/Modular/MicroKitFrontier/") },
			{ TEXT("/Game/Art/Modular/micro_kit_underworld_grunge/"), TEXT("/Game/Art/Modular/MicroKitUnderworldGrunge/") },
			{ TEXT("/Game/Art/Modular/micro_kit_urban_streetscape/"), TEXT("/Game/Art/Modular/MicroKitUrbanStreetscape/") },
			{ TEXT("/Game/Art/Modular/micro_kit_vertical_and_maritime/"), TEXT("/Game/Art/Modular/MicroKitVerticalityAlley/") },
			{ TEXT("/Game/Art/Modular/arch_interior_furniture/"), TEXT("/Game/Art/Modular/ArchInteriorFurniture/") },
		};
		for (const auto& Alias : FolderAliases)
		{
			if (RawPath.StartsWith(Alias.Key))
			{
				const FString Remapped = FString(Alias.Value) + RawPath.Mid(FCString::Strlen(Alias.Key));
				if (TryWithSmToggle(Remapped))
				{
					return true;
				}
			}
		}
		return false;
	}

	bool IsNativePalette(const FString& PaletteName)
	{
		return PaletteName.StartsWith(TEXT("native_"), ESearchCase::IgnoreCase)
			|| PaletteName.Equals(TEXT("keep"), ESearchCase::IgnoreCase);
	}

	// --- Live Runtime 4-Tier Procedural Weathering (PerInstanceCustomData[0..5]) ---
	// Drives M_SpaceGame_TieredMaster (0 extra texture samplers, 0 extra actors, 0 extra draw calls)
	// directly from Content/Data/World/weathering_profiles.json with exact C++ fallback parity.
	struct FSpaceWeatheringValues
	{
		float DirtGrime = 0.46f;
		float SandblastWear = 0.14f;
		float OilRustStreaks = 0.44f;
		float WetPuddleSheen = 0.48f;
		float FloorScuffDust = 0.45f;
	};

	struct FSpaceWeatheringBiomeCfg
	{
		float WetCap = 0.96f;
		float SandblastBias = 0.0f;
		float SandblastDerelictChip = 0.72f;
	};

	struct FSpaceWeatheringPreset
	{
		FString Biome = TEXT("temperate");
		bool bIsInterior = false;
		float DistrictWealth = 0.55f;
		float Seediness = 0.35f;
		float IndustrialDensity = 0.30f;
		FSpaceWeatheringValues Values;
	};

	struct FSpaceWeatheringProfileCache
	{
		bool bLoaded = false;
		TMap<FString, FSpaceWeatheringBiomeCfg> Biomes;
		TMap<FString, FSpaceWeatheringPreset> Presets;
		TMap<FString, FString> PaletteToPreset;
	};

	const FSpaceWeatheringProfileCache& GetWeatheringProfileCache()
	{
		static FSpaceWeatheringProfileCache Cache;
		if (Cache.bLoaded)
		{
			return Cache;
		}
		Cache.bLoaded = true;

		// Deterministic C++ fallback matching Content/Data/World/weathering_profiles.json v2.
		Cache.Biomes.Add(TEXT("temperate"), FSpaceWeatheringBiomeCfg{ 0.96f, 0.00f, 0.72f });
		Cache.Biomes.Add(TEXT("arid"),      FSpaceWeatheringBiomeCfg{ 0.00f, 1.00f, 0.98f });
		Cache.Biomes.Add(TEXT("volcanic"),  FSpaceWeatheringBiomeCfg{ 0.00f, 0.82f, 0.88f });
		Cache.Biomes.Add(TEXT("arctic"),    FSpaceWeatheringBiomeCfg{ 0.30f, 0.56f, 0.68f });
		Cache.Biomes.Add(TEXT("oceanic"),   FSpaceWeatheringBiomeCfg{ 0.96f, 0.28f, 0.52f });

		const FString ProfilePath = FPaths::ProjectContentDir() / TEXT("Data/World/weathering_profiles.json");
		FString ProfileJsonText;
		TSharedPtr<FJsonObject> ProfileRoot;
		if (FPaths::FileExists(ProfilePath)
			&& FFileHelper::LoadFileToString(ProfileJsonText, *ProfilePath)
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ProfileJsonText), ProfileRoot)
			&& ProfileRoot.IsValid())
		{
			const TSharedPtr<FJsonObject>* BiomesObj = nullptr;
			if (ProfileRoot->TryGetObjectField(TEXT("biomes"), BiomesObj) && BiomesObj && (*BiomesObj).IsValid())
			{
				for (const auto& BiomePair : (*BiomesObj)->Values)
				{
					const TSharedPtr<FJsonObject> BObj = BiomePair.Value.IsValid() ? BiomePair.Value->AsObject() : nullptr;
					if (!BObj.IsValid())
					{
						continue;
					}
					FSpaceWeatheringBiomeCfg Cfg;
					double WetCapD = 0.96, SandBiasD = 0.0, SandChipD = 0.72;
					if (BObj->TryGetNumberField(TEXT("wet_cap"), WetCapD)) { Cfg.WetCap = static_cast<float>(WetCapD); }
					if (BObj->TryGetNumberField(TEXT("sandblast_bias"), SandBiasD)) { Cfg.SandblastBias = static_cast<float>(SandBiasD); }
					if (BObj->TryGetNumberField(TEXT("sandblast_derelict_chip"), SandChipD)) { Cfg.SandblastDerelictChip = static_cast<float>(SandChipD); }
					Cache.Biomes.Add(FString(BiomePair.Key).ToLower(), Cfg);
				}
			}

			const TSharedPtr<FJsonObject>* PresetsObj = nullptr;
			if (ProfileRoot->TryGetObjectField(TEXT("presets"), PresetsObj) && PresetsObj && (*PresetsObj).IsValid())
			{
				for (const auto& PresetPair : (*PresetsObj)->Values)
				{
					const TSharedPtr<FJsonObject> PObj = PresetPair.Value.IsValid() ? PresetPair.Value->AsObject() : nullptr;
					if (!PObj.IsValid())
					{
						continue;
					}
					FSpaceWeatheringPreset Preset;
					PObj->TryGetStringField(TEXT("biome"), Preset.Biome);
					Preset.Biome = Preset.Biome.ToLower();
					PObj->TryGetBoolField(TEXT("is_interior"), Preset.bIsInterior);
					double NumVal = 0.0;
					if (PObj->TryGetNumberField(TEXT("district_wealth"), NumVal)) { Preset.DistrictWealth = static_cast<float>(NumVal); }
					if (PObj->TryGetNumberField(TEXT("seediness"), NumVal)) { Preset.Seediness = static_cast<float>(NumVal); }
					if (PObj->TryGetNumberField(TEXT("industrial_density"), NumVal)) { Preset.IndustrialDensity = static_cast<float>(NumVal); }
					if (PObj->TryGetNumberField(TEXT("DirtGrime"), NumVal)) { Preset.Values.DirtGrime = static_cast<float>(NumVal); }
					if (PObj->TryGetNumberField(TEXT("SandblastWear"), NumVal)) { Preset.Values.SandblastWear = static_cast<float>(NumVal); }
					if (PObj->TryGetNumberField(TEXT("OilRustStreaks"), NumVal)) { Preset.Values.OilRustStreaks = static_cast<float>(NumVal); }
					if (PObj->TryGetNumberField(TEXT("WetPuddleSheen"), NumVal)) { Preset.Values.WetPuddleSheen = static_cast<float>(NumVal); }
					if (PObj->TryGetNumberField(TEXT("FloorScuffDust"), NumVal)) { Preset.Values.FloorScuffDust = static_cast<float>(NumVal); }
					Cache.Presets.Add(FString(PresetPair.Key).ToLower(), Preset);
				}
			}

			const TSharedPtr<FJsonObject>* OverridesObj = nullptr;
			if (ProfileRoot->TryGetObjectField(TEXT("palette_overrides"), OverridesObj) && OverridesObj && (*OverridesObj).IsValid())
			{
				for (const auto& PalPair : (*OverridesObj)->Values)
				{
					const TSharedPtr<FJsonObject> PalObj = PalPair.Value.IsValid() ? PalPair.Value->AsObject() : nullptr;
					FString PresetName;
					if (PalObj.IsValid() && PalObj->TryGetStringField(TEXT("preset"), PresetName) && !PresetName.IsEmpty())
					{
						Cache.PaletteToPreset.Add(FString(PalPair.Key).ToLower(), PresetName.ToLower());
					}
				}
			}
		}
		return Cache;
	}

	FString CanonicalWeatheringBiome(const FString& Hint)
	{
		const FString Lower = Hint.ToLower();
		if (Lower == TEXT("arid") || Lower == TEXT("volcanic") || Lower == TEXT("arctic")
			|| Lower == TEXT("oceanic") || Lower == TEXT("temperate"))
		{
			return Lower;
		}
		if (Lower.Contains(TEXT("arid")) || Lower.Contains(TEXT("desert")) || Lower.Contains(TEXT("kharis"))
			|| Lower.Contains(TEXT("mos_karran")) || Lower.Contains(TEXT("dune")) || Lower.Contains(TEXT("sunreach"))
			|| Lower.Contains(TEXT("sand")))
		{
			return TEXT("arid");
		}
		if (Lower.Contains(TEXT("volcan")) || Lower.Contains(TEXT("cinder")) || Lower.Contains(TEXT("kiln"))
			|| Lower.Contains(TEXT("obsidian")) || Lower.Contains(TEXT("lava")) || Lower.Contains(TEXT("caldera"))
			|| Lower.Contains(TEXT("pyre")) || Lower.Contains(TEXT("ash")))
		{
			return TEXT("volcanic");
		}
		if (Lower.Contains(TEXT("arctic")) || Lower.Contains(TEXT("vesper")) || Lower.Contains(TEXT("frostveil"))
			|| Lower.Contains(TEXT("frosthold")) || Lower.Contains(TEXT("glacier")) || Lower.Contains(TEXT("ice"))
			|| Lower.Contains(TEXT("snow")) || Lower.Contains(TEXT("tundra")) || Lower.Contains(TEXT("hale")))
		{
			return TEXT("arctic");
		}
		if (Lower.Contains(TEXT("ocean")) || Lower.Contains(TEXT("pelagos")) || Lower.Contains(TEXT("tidewatch"))
			|| Lower.Contains(TEXT("marsh")))
		{
			return TEXT("oceanic");
		}
		return TEXT("temperate");
	}

	bool IsCleanLandingPadPiece(const FString& BlockName, const float Wealth, const float Seediness)
	{
		(void)Wealth;
		(void)Seediness;
		const FString BlkLow = BlockName.ToLower();
		// Keep ALL landing pads & starport aprons free of heavy mirror-puddle sheen so metallic
		// perimeter bezels (e.g. SM_rf3_cargo_pad_apron_36m at Valehaven) never reflect as dark trenches.
		return BlkLow.Contains(TEXT("pad"))
			|| BlkLow.Contains(TEXT("apron"))
			|| BlkLow.Contains(TEXT("landing"))
			|| BlkLow.Contains(TEXT("carrier_deck"));
	}

	void CalibrateExteriorCityWeathering(
		FSpaceWeatheringValues& InOutVals,
		const float DistrictWealth,
		const float Seediness,
		const float IndustrialDensity,
		const FString& BiomeKey,
		const bool bExcludeCleanLandingPad = false)
	{
		const float W = FMath::Clamp(DistrictWealth, 0.0f, 1.0f);
		const float S = FMath::Clamp(Seediness, 0.0f, 1.0f);
		const float Ind = FMath::Clamp(IndustrialDensity, 0.0f, 1.0f);
		const bool bDryBiome = (BiomeKey == TEXT("arid") || BiomeKey == TEXT("volcanic"));

		if (W >= 0.80f && S <= 0.18f)
		{
			// Civic / Luxury / Plaza -> Tier 1 clean architectural patina
			InOutVals.DirtGrime = FMath::Clamp(InOutVals.DirtGrime, 0.10f, 0.20f);
			InOutVals.OilRustStreaks = FMath::Clamp(InOutVals.OilRustStreaks, 0.05f, 0.14f);
			InOutVals.FloorScuffDust = FMath::Clamp(InOutVals.FloorScuffDust, 0.10f, 0.20f);
			if (!bDryBiome)
			{
				InOutVals.WetPuddleSheen = FMath::Clamp(InOutVals.WetPuddleSheen, 0.08f, 0.22f);
			}
		}
		else if (S >= 0.80f && W <= 0.22f)
		{
			// Underworld alleys -> Tier 3 atmospheric grime & streaks (~0.62 / ~0.58), never 0.98 camo!
			InOutVals.DirtGrime = FMath::Clamp(InOutVals.DirtGrime, 0.54f, 0.64f);
			InOutVals.OilRustStreaks = FMath::Clamp(InOutVals.OilRustStreaks, 0.50f, 0.60f);
			InOutVals.SandblastWear = FMath::Min(InOutVals.SandblastWear, bDryBiome ? 0.72f : 0.42f);
			InOutVals.FloorScuffDust = FMath::Clamp(InOutVals.FloorScuffDust, 0.48f, 0.68f);
			if (!bDryBiome)
			{
				// Decoupled 0.016 mirror puddles: keep wet puddle coverage lush (>= 0.80) on rain-slicked underworld streets!
				InOutVals.WetPuddleSheen = FMath::Clamp(FMath::Max(InOutVals.WetPuddleSheen, 0.84f), 0.78f, 0.92f);
			}
		}
		else
		{
			// Commercial / Residential / Foundry / Industrial -> refined Tier 2 (0.38..0.48 grime/rust)
			const float TargetDirt = FMath::Clamp(0.34f + 0.10f * (1.0f - W) + 0.08f * S + 0.06f * Ind, 0.36f, 0.48f);
			const float TargetRust = FMath::Clamp(0.28f + 0.14f * Ind + 0.08f * S + 0.06f * (1.0f - W), 0.35f, 0.48f);
			InOutVals.DirtGrime = FMath::Clamp(FMath::Min(InOutVals.DirtGrime, TargetDirt), 0.36f, 0.48f);
			InOutVals.OilRustStreaks = FMath::Clamp(FMath::Min(InOutVals.OilRustStreaks, TargetRust), 0.35f, 0.48f);
			InOutVals.SandblastWear = FMath::Min(InOutVals.SandblastWear, bDryBiome ? 0.56f : 0.28f);
			InOutVals.FloorScuffDust = FMath::Clamp(InOutVals.FloorScuffDust, 0.32f, 0.54f);
			if (!bDryBiome && !bExcludeCleanLandingPad)
			{
				const float TargetWet = (Ind >= 0.55f || S >= 0.45f) ? 0.82f : 0.58f;
				InOutVals.WetPuddleSheen = FMath::Clamp(FMath::Max(InOutVals.WetPuddleSheen, TargetWet), 0.48f, 0.90f);
			}
		}

		if (bDryBiome || bExcludeCleanLandingPad)
		{
			InOutVals.WetPuddleSheen = 0.0f;
		}
	}

	FSpaceWeatheringValues ComputeWeatheringProfileValues(
		const float DistrictWealth,
		const float Seediness,
		const float IndustrialDensity,
		const FString& BiomeHint,
		const bool bIsInterior)
	{
		const FSpaceWeatheringProfileCache& Cache = GetWeatheringProfileCache();
		const FString BiomeKey = CanonicalWeatheringBiome(BiomeHint);
		const FSpaceWeatheringBiomeCfg* FoundCfg = Cache.Biomes.Find(BiomeKey);
		const FSpaceWeatheringBiomeCfg Cfg = FoundCfg ? *FoundCfg : FSpaceWeatheringBiomeCfg{ 0.96f, 0.0f, 0.72f };

		const float W = FMath::Clamp(DistrictWealth, 0.0f, 1.0f);
		const float P = 1.0f - W;
		const float S = FMath::Clamp(Seediness, 0.0f, 1.0f);
		const float Ind = FMath::Clamp(IndustrialDensity, 0.0f, 1.0f);

		FSpaceWeatheringValues Out;
		if (bIsInterior)
		{
			// Legible Cycles Tier 2 interior patina driven through CustomPrimitiveData[0..5]:
			// clean luxury rooms stay crisp (~0.10-0.18), worn desert/underworld rooms break up flat plaster (~0.38-0.52).
			Out.DirtGrime = FMath::Clamp(0.08f + 0.24f * P + 0.16f * S + 0.10f * Ind, 0.0f, 0.52f);
		}
		else
		{
			Out.DirtGrime = FMath::Clamp(0.12f + 0.26f * P + 0.19f * S + 0.12f * Ind + 0.08f * P * S, 0.0f, 0.64f);
		}

		if (Cfg.SandblastBias > 0.0f)
		{
			float RawSb = Cfg.SandblastBias * (bIsInterior ? (0.10f + 0.24f * P + 0.14f * S) : (0.18f + 0.46f * P + 0.20f * S));
			Out.SandblastWear = FMath::Clamp(RawSb, 0.0f, FMath::Min(Cfg.SandblastDerelictChip, bIsInterior ? 0.46f : 0.72f));
		}
		else
		{
			const float RawSb = FMath::Max(0.0f, (P - 0.20f) * (bIsInterior ? 0.22f : 0.42f) + (S - 0.22f) * (bIsInterior ? 0.14f : 0.26f));
			Out.SandblastWear = FMath::Clamp(RawSb, 0.0f, FMath::Min(Cfg.SandblastDerelictChip, bIsInterior ? 0.34f : 0.42f));
		}

		if (bIsInterior)
		{
			Out.OilRustStreaks = FMath::Clamp(0.03f + 0.22f * Ind + 0.14f * S + 0.08f * P, 0.0f, 0.44f);
		}
		else
		{
			Out.OilRustStreaks = FMath::Clamp(0.05f + 0.28f * Ind + 0.20f * S + 0.16f * P, 0.0f, 0.60f);
		}

		// Strict dry-biome lock: WetPuddleSheen MUST be 0.0f on arid Kharis and volcanic Cinder!
		if (Cfg.WetCap <= 0.0f || BiomeKey == TEXT("arid") || BiomeKey == TEXT("volcanic"))
		{
			Out.WetPuddleSheen = 0.0f;
		}
		else if (bIsInterior)
		{
			Out.WetPuddleSheen = FMath::Clamp(FMath::Min(Cfg.WetCap, 0.12f * S * P), 0.0f, 0.12f);
		}
		else
		{
			// Keep flush road/sidewalk mirror puddles crisp (~0.76-0.90 on industrial/underworld streets)
			Out.WetPuddleSheen = FMath::Clamp(Cfg.WetCap * (0.20f + 0.46f * S + 0.30f * P + 0.24f * Ind), 0.0f, FMath::Min(Cfg.WetCap, 0.90f));
		}

		const float BaseFs = bIsInterior ? 0.08f : (0.12f + (Cfg.SandblastBias > 0.0f ? 0.06f * Cfg.SandblastBias : 0.0f));
		Out.FloorScuffDust = FMath::Clamp(
			BaseFs + (bIsInterior ? (0.22f * P + 0.16f * S + 0.10f * Ind) : (0.38f * P + 0.24f * S + 0.16f * Ind)),
			0.0f,
			bIsInterior ? 0.48f : 0.68f);

		if (!bIsInterior)
		{
			CalibrateExteriorCityWeathering(Out, W, S, Ind, BiomeKey);
		}
		return Out;
	}

	float ComputeDeterministicWeatheringSeed(const FString& SiteKey, const FVector& LocalPosCm, const int32 Salt)
	{
		const int64 Qx = static_cast<int64>(FMath::RoundToDouble(LocalPosCm.X * 0.05));
		const int64 Qy = static_cast<int64>(FMath::RoundToDouble(LocalPosCm.Y * 0.05));
		const int64 Qz = static_cast<int64>(FMath::RoundToDouble(LocalPosCm.Z * 0.05));
		uint64 State = 0x517CC1B727220A95ull
			^ (static_cast<uint64>(GetTypeHash(SiteKey)) * 0x9E3779B97F4A7C15ull)
			^ (static_cast<uint64>(Qx) * 0xBF58476D1CE4E5B9ull)
			^ (static_cast<uint64>(Qy) * 0x94D049BB133111EBull)
			^ (static_cast<uint64>(Qz) * 0xD6E8FEB86659FD93ull)
			^ (static_cast<uint64>(Salt) * 0x2545F4914F6CDD1Dull);
		State ^= State >> 30;
		State *= 0xBF58476D1CE4E5B9ull;
		State ^= State >> 27;
		State *= 0x94D049BB133111EBull;
		State ^= State >> 31;
		const double Unit = static_cast<double>(State >> 11) * (1.0 / 9007199254740992.0);
		return FMath::Clamp(static_cast<float>(0.001 + Unit * 0.998), 0.001f, 0.999f);
	}

	void ApplyHismInstanceWeathering(
		UHierarchicalInstancedStaticMeshComponent* Hism,
		const int32 InstIdx,
		const FSpaceWeatheringValues& W,
		const float Seed,
		const bool bWholeRow = false)
	{
		if (!Hism || InstIdx == INDEX_NONE || Hism->NumCustomDataFloats < 6)
		{
			return;
		}
		if (bWholeRow)
		{
			const float Values[] = { W.DirtGrime, W.SandblastWear, W.OilRustStreaks, W.WetPuddleSheen, W.FloorScuffDust, Seed };
			Hism->SetCustomData(InstIdx, MakeArrayView(Values), false);
			return;
		}
		Hism->SetCustomDataValue(InstIdx, 0, W.DirtGrime, false);
		Hism->SetCustomDataValue(InstIdx, 1, W.SandblastWear, false);
		Hism->SetCustomDataValue(InstIdx, 2, W.OilRustStreaks, false);
		Hism->SetCustomDataValue(InstIdx, 3, W.WetPuddleSheen, false);
		Hism->SetCustomDataValue(InstIdx, 4, W.FloorScuffDust, false);
		Hism->SetCustomDataValue(InstIdx, 5, Seed, false);
	}

	void ApplyStaticMeshWeatheringCustomPrimitiveData(
		UStaticMeshComponent* Comp,
		const FSpaceWeatheringValues& W,
		const float Seed)
	{
		if (!Comp)
		{
			return;
		}
		Comp->SetCustomPrimitiveDataFloat(0, W.DirtGrime);
		Comp->SetCustomPrimitiveDataFloat(1, W.SandblastWear);
		Comp->SetCustomPrimitiveDataFloat(2, W.OilRustStreaks);
		Comp->SetCustomPrimitiveDataFloat(3, W.WetPuddleSheen);
		Comp->SetCustomPrimitiveDataFloat(4, W.FloorScuffDust);
		Comp->SetCustomPrimitiveDataFloat(5, Seed);
	}

	struct FSiteWeatheringDistrict
	{
		FVector2D CentreM = FVector2D::ZeroVector;
		float Wealth = 0.55f;
		float Seediness = 0.35f;
		float IndustrialDensity = 0.30f;
	};

	void AdjustWeatheringFactorsFromTokens(
		const FString& TextHint,
		float& InOutWealth,
		float& InOutSeediness,
		float& InOutIndustrial)
	{
		const FString L = TextHint.ToLower();
		if (L.IsEmpty())
		{
			return;
		}
		if (L.Contains(TEXT("underworld")) || L.Contains(TEXT("slum")) || L.Contains(TEXT("jakku"))
			|| L.Contains(TEXT("shanty")) || L.Contains(TEXT("derelict")) || L.Contains(TEXT("warren"))
			|| L.Contains(TEXT("soot")) || L.Contains(TEXT("scavenger")) || L.Contains(TEXT("salvage")))
		{
			InOutWealth = FMath::Min(InOutWealth, 0.14f);
			InOutSeediness = FMath::Max(InOutSeediness, 0.86f);
			InOutIndustrial = FMath::Max(InOutIndustrial, 0.62f);
		}
		else if (L.Contains(TEXT("poor")) || L.Contains(TEXT("bazaar")) || L.Contains(TEXT("souk"))
			|| L.Contains(TEXT("homestead")) || L.Contains(TEXT("adobe")) || L.Contains(TEXT("rust")))
		{
			InOutWealth = FMath::Min(InOutWealth, 0.24f);
			InOutSeediness = FMath::Max(InOutSeediness, 0.64f);
			InOutIndustrial = FMath::Max(InOutIndustrial, 0.36f);
		}
		if (L.Contains(TEXT("industrial")) || L.Contains(TEXT("foundry")) || L.Contains(TEXT("smelter"))
			|| L.Contains(TEXT("slag")) || L.Contains(TEXT("refinery")) || L.Contains(TEXT("mine"))
			|| L.Contains(TEXT("quarry")) || L.Contains(TEXT("harbor")) || L.Contains(TEXT("dock"))
			|| L.Contains(TEXT("geothermal")) || L.Contains(TEXT("cargo")) || L.Contains(TEXT("works_")))
		{
			InOutWealth = FMath::Min(InOutWealth, 0.36f);
			InOutSeediness = FMath::Max(InOutSeediness, 0.48f);
			InOutIndustrial = FMath::Max(InOutIndustrial, 0.74f);
		}
		else if (L.Contains(TEXT("civic")) || L.Contains(TEXT("luxury")) || L.Contains(TEXT("embassy"))
			|| L.Contains(TEXT("capitol")) || L.Contains(TEXT("limestone")) || L.Contains(TEXT("observatory"))
			|| L.Contains(TEXT("citadel")) || L.Contains(TEXT("command")) || L.Contains(TEXT("research"))
			|| L.Contains(TEXT("pristine")) || L.Contains(TEXT("palace")) || L.Contains(TEXT("tower_ivory")))
		{
			InOutWealth = FMath::Max(InOutWealth, 0.88f);
			InOutSeediness = FMath::Min(InOutSeediness, 0.10f);
			InOutIndustrial = FMath::Min(InOutIndustrial, 0.12f);
		}
		else if (L.Contains(TEXT("military")) || L.Contains(TEXT("garrison")) || L.Contains(TEXT("fortress")))
		{
			InOutWealth = FMath::Clamp(InOutWealth, 0.66f, 0.78f);
			InOutSeediness = FMath::Min(InOutSeediness, 0.28f);
			InOutIndustrial = FMath::Max(InOutIndustrial, 0.36f);
		}
		else if (L.Contains(TEXT("merchant")) || L.Contains(TEXT("commercial")) || L.Contains(TEXT("arcade"))
			|| L.Contains(TEXT("market")) || L.Contains(TEXT("urban_street")) || L.Contains(TEXT("maritime"))
			|| L.Contains(TEXT("frontier")) || L.Contains(TEXT("plaza")))
		{
			InOutWealth = FMath::Clamp(InOutWealth, 0.48f, 0.68f);
			InOutSeediness = FMath::Clamp(InOutSeediness, 0.22f, 0.42f);
			InOutIndustrial = FMath::Clamp(InOutIndustrial, 0.18f, 0.38f);
		}
	}

	bool IsInteriorWeatheringContext(const FString& PaletteName, const FString& BlockName)
	{
		return PaletteName.Contains(TEXT("interior"), ESearchCase::IgnoreCase)
			|| BlockName.Contains(TEXT("OutpostInterior"), ESearchCase::IgnoreCase)
			|| BlockName.Contains(TEXT("outpost_interior"), ESearchCase::IgnoreCase)
			|| BlockName.Contains(TEXT("ArchInteriorFurniture"), ESearchCase::IgnoreCase)
			|| BlockName.Contains(TEXT("arch_interior_furniture"), ESearchCase::IgnoreCase)
			|| BlockName.Contains(TEXT("_interior_"), ESearchCase::IgnoreCase);
	}

	// Three numbers of a report, as a vector; false if the field is not there.
	bool Triple(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FVector& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Object.IsValid() || !Object->TryGetArrayField(Field, Values) || Values->Num() < 3)
		{
			return false;
		}
		Out = FVector((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber(), (*Values)[2]->AsNumber());
		return true;
	}

	// A strip of lights has a very different falloff and reflection from a
	// bulb at its centre. The generated coordinates use the same frame as the
	// carrier, including a rotating or rebased station. Validate the whole bank
	// before registering anything, so a bad row falls back to one point light.
	int32 InstallPanelBank(ASpaceSite& Site, USceneComponent* Parent, bool bV2,
		const TSharedPtr<FJsonObject>& Row, const FLinearColor& Colour)
	{
		static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorStationLighting"));
		const TArray<TSharedPtr<FJsonValue>>* Group = nullptr;
		if (bPrior || !Row->TryGetArrayField(TEXT("panels"), Group) || Group->IsEmpty() || Group->Num()>8)
		{
			return 0;
		}
		struct FPanel
		{
			FVector Point, Aim, Axis;
			double Width, Height, Lumens, Reach;
			bool bShadow = false;
		};
		TArray<FPanel,TInlineAllocator<8>> Bank;
		for (const auto& Part : *Group)
		{
			if (!Part.IsValid() || Part->Type!=EJson::Object) { return 0; }
			const auto Obj = Part->AsObject();
			auto& P = Bank.AddDefaulted_GetRef();
			if (!Triple(Obj,TEXT("point"),P.Point) || !Triple(Obj,TEXT("aim"),P.Aim) ||
				!Triple(Obj,TEXT("axis"),P.Axis) ||
				!Obj->TryGetNumberField(TEXT("width_m"),P.Width) || !Obj->TryGetNumberField(TEXT("height_m"),P.Height) ||
				!Obj->TryGetNumberField(TEXT("lumens"),P.Lumens) || !Obj->TryGetNumberField(TEXT("reach_m"),P.Reach) ||
				P.Width < .02 || P.Width > 11. || P.Height < .02 || P.Height > 3. || P.Lumens<=0. || P.Lumens>50000. ||
				P.Reach<.5 || P.Reach>16. || P.Aim.Cross(P.Axis).SizeSquared()<.001)
			{
				return 0;
			}
			Obj->TryGetBoolField(TEXT("shadow"),P.bShadow);
		}
		for (const auto& P : Bank)
		{
			auto* Bar = NewObject<URectLightComponent>(&Site);
			Bar->SetupAttachment(Parent);
			Bar->SetMobility(EComponentMobility::Movable);
			Bar->SetRelativeLocation(ASpaceSite::SiteLocalCm(P.Point,bV2));
			Bar->SetRelativeRotation(FRotationMatrix::MakeFromXY(
				ASpaceSite::SiteLocalDirection(P.Aim,bV2),ASpaceSite::SiteLocalDirection(P.Axis,bV2)).Rotator());
			Bar->SetIntensityUnits(ELightUnits::Lumens);
			Bar->SetIntensity(static_cast<float>(P.Lumens));
			Bar->SetLightColor(Colour);
			Bar->SetSourceWidth(static_cast<float>(100.*P.Width));
			Bar->SetSourceHeight(static_cast<float>(100.*P.Height));
			Bar->SetAttenuationRadius(static_cast<float>(100.*P.Reach));
			Bar->SetBarnDoorAngle(76.f);
			Bar->SetBarnDoorLength(8.f);
			Bar->SetCastShadows(P.bShadow);
			Bar->SetSpecularScale(.63f);
			Bar->SetVolumetricScatteringIntensity(0.f);
			Bar->bAffectTranslucentLighting = false;
			Bar->MaxDrawDistance = P.bShadow ? 3150.f : 6400.f;
			Bar->MaxDistanceFadeRange = P.bShadow ? 900.f : 1450.f;
			Bar->RegisterComponent();
		}
		return Bank.Num();
	}

	bool TripleOf(const TSharedPtr<FJsonValue>& Value, FVector& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Value.IsValid() || !Value->TryGetArray(Values) || Values->Num() < 3)
		{
			return false;
		}
		Out = FVector((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber(), (*Values)[2]->AsNumber());
		return true;
	}

	// How much brighter than the report asks the lamps are made. The camera is exposed for
	// daylight, in which a lamp of ordinary strength would leave deep hangars and vestibules pitch-black.
	constexpr float LampScale = 2.8f;

	struct FPerson
	{
		const TCHAR* Role;
		const TCHAR* Model;   // which of the people under /Game/Characters/People plays the part
		const TCHAR* Title;
		const TCHAR* Names[3];
		const TCHAR* Lines[3];
	};

	const FPerson Parts[] = {
		{TEXT("dock_master"), TEXT("dock_master"), TEXT("dock master"), {TEXT("Ines Marrow"), TEXT("Tobias Kell"), TEXT("Rana Osei")},
			{TEXT("Pad's yours as long as you need it. Fuel is on the house rate today."), TEXT("Keep the ramp clear of the hose line and we'll get along."),
			 TEXT("Traffic's thin this week. Brannoch run must be paying better.")}},
		{TEXT("trader"), TEXT("trader"), TEXT("trader"), {TEXT("Sol Abeni"), TEXT("Mirela Voss"), TEXT("Dano Achterberg")},
			{TEXT("Seed stock, filters, machine parts. If it fits in a crate, I have had it or I can get it."), TEXT("Prices follow the last ship in. You are the last ship in."),
			 TEXT("Fallow grows more than it eats now. Somebody ought to haul the rest up to Highport.")}},
		{TEXT("bartender"), TEXT("bartender"), TEXT("barkeep"), {TEXT("Hale Okonjo"), TEXT("Petra Lund"), TEXT("Ash Verran")},
			{TEXT("Sit anywhere. The stools all wobble the same."), TEXT("Pilots talk. Buy one a drink and you will hear where the work is."),
			 TEXT("You get used to the view. Then one morning you notice it again.")}},
		{TEXT("mechanic"), TEXT("mechanic"), TEXT("mechanic"), {TEXT("Juno Brask"), TEXT("Wim Dekker"), TEXT("Cali Arroyo")},
			{TEXT("Your starboard nacelle is running warm. Not today's problem. Next month's."), TEXT("Leave the bike with me sometime. Those hover pads want cleaning."),
			 TEXT("Wyvern class. Good bones. They don't build the frames like that any more.")}},
		{TEXT("guard"), TEXT("dock_master"), TEXT("watch"), {TEXT("Bram Tolliver"), TEXT("Suri Okafor"), TEXT("Len Hartog")},
			{TEXT("Quiet shift. I like a quiet shift."), TEXT("Mind how you go."), TEXT("Guns stay holstered here. That goes for everybody.")}},
		{TEXT("traveller"), TEXT("traveller"), TEXT("traveller"), {TEXT("Noor Halvard"), TEXT("Eamon Reyes"), TEXT("Tess Winterbourne")},
			{TEXT("I am waiting on a berth out to Brannoch. Three days now."), TEXT("Is that your courier on the pad? She is a pretty thing."),
			 TEXT("They say Pale is nothing but dust and old survey markers. I would still like to see it.")}},
		{TEXT("worker"), TEXT("mechanic"), TEXT("hand"), {TEXT("Odell Finch"), TEXT("Mara Quist"), TEXT("Jory Banner")},
			{TEXT("Mind the crates. Half of them are heavier than they look."), TEXT("Shift ends when the last pallet is stowed. Same as yesterday."),
			 TEXT("You fly that thing alone? Rather you than me.")}},
		{TEXT("farmer"), TEXT("trader"), TEXT("grower"), {TEXT("Agnes Rowe"), TEXT("Tam Ferreira"), TEXT("Kwame Linde")},
			{TEXT("Soil here wants for nothing but patience."), TEXT("The greenhouse is for what the frost would take. The rest grows where it likes."),
			 TEXT("If you are going up to Highport, they are always short of fresh greens.")}},
		{TEXT("leader"), TEXT("dock_master"), TEXT("in charge here"), {TEXT("Ines Marrow"), TEXT("Tobias Kell"), TEXT("Rana Osei")},
			{TEXT("If it happens here, I hear of it."), TEXT("You want something done in this place, you ask me. Or you ask nobody."),
			 TEXT("We keep our own peace here. See that you keep it too.")}},
		{TEXT("gate_guard"), TEXT("dock_master"), TEXT("gate watch"), {TEXT("Tariq Haddad"), TEXT("Kora Vess"), TEXT("Malik Osei")},
			{TEXT("Dust seals checked, weapons latched. You are clear through the arch."), TEXT("Sandstorm pushed three haulers off the beacon before dawn."),
			 TEXT("Keep your transponder lit inside the ring wall and we will get along.")}},
		{TEXT("scrapper"), TEXT("mechanic"), TEXT("salvager"), {TEXT("Rusk Alver"), TEXT("Nadia Krell"), TEXT("Dax Corwin")},
			{TEXT("Pulled two intact thruster manifolds out of the dry wash this week."), TEXT("Half the hulls on Kharis are stitched together from older wrecks."),
			 TEXT("If your cooler throws a bearing, bring me the housing before the grit eats it.")}},
		{TEXT("smuggler_lookout"), TEXT("dock_master"), TEXT("lookout"), {TEXT("Vex Marlow"), TEXT("Sable Orin"), TEXT("Cass Renard")},
			{TEXT("Keep walking, pilot. Nothing down this alley belongs on a port manifest."), TEXT("Concord patrol swept the high ridge an hour ago. Clear sky till dusk."),
			 TEXT("Quiet runners pay twice as much as loud ones, and last three times as long.")}},
		{TEXT("water_merchant"), TEXT("trader"), TEXT("water broker"), {TEXT("Farah Nouri"), TEXT("Idris Kael"), TEXT("Mina Solis")},
			{TEXT("Deep-well cisterns are holding steady. Clean condensate is worth more than ferrite out here."), TEXT("Fill your life-support tanks before you lift for the outer basin."),
			 TEXT("Every caravan from Sirocco trades ore for drums before the noon glare hits.")}},
		{TEXT("officer"), TEXT("dock_master"), TEXT("naval officer"), {TEXT("Cmdr. Helena Vance"), TEXT("Lt. Corvus Thorne"), TEXT("Capt. Mireia Sol")},
			{TEXT("Concord patrol lanes are green across Meridian approach."), TEXT("Keep your transponder squawking inside orbital airspace."),
			 TEXT("Inspection rotation starts at fourteen-hundred. Stay sharp.")}},
		{TEXT("smuggler"), TEXT("traveller"), TEXT("free captain"), {TEXT("Cassian Rook"), TEXT("Sera Vane"), TEXT("Jett Kalloway")},
			{TEXT("Fast hull, quiet baffles, no customs paperwork. That's how you stay flying."), TEXT("If Concord asks, this hold is full of hydroponic filter clay."),
			 TEXT("Heard there's a clean run out to Mos Karran if you beat the patrol sweep.")}},
		{TEXT("pilot"), TEXT("traveller"), TEXT("pilot"), {TEXT("Asha Lin"), TEXT("Devon Karr"), TEXT("Nadia Okafor")},
			{TEXT("Approach vector over Meridian is clear today — tailwind's barely six knots."), TEXT("Nothing beats a tuned Wyvern when the gravity well starts biting."),
			 TEXT("Refuelled, preflighted, waiting on tower clearance.")}},
		{TEXT("merchant"), TEXT("trader"), TEXT("merchant"), {TEXT("Sook-ja Park"), TEXT("Darius Orlov"), TEXT("Tala Benn")},
			{TEXT("Fresh off the freighter — precision optics, ration tins, and spiced tea."), TEXT("Come in out of the concourse and see what arrived on the morning shuttle."),
			 TEXT("Fair credit for honest salvage, any hour of the shift.")}},
		{TEXT("medbay_medic"), TEXT("trader"), TEXT("medic"), {TEXT("Dr. Grace Cho"), TEXT("Dr. Samuel Okeke"), TEXT("Dr. Linnea Holm")},
			{TEXT("Hydrate after high-G burns and keep your rad-badge clipped where I can see it."), TEXT("Clinic bays are stocked — stim-packs, trauma gel, and clean bandages."),
			 TEXT("If you pick up Kharis dust-cough, come straight here before it settles.")}},
		{TEXT("engineer"), TEXT("mechanic"), TEXT("engineer"), {TEXT("Kelvin Mercer"), TEXT("Rina Takagi"), TEXT("Bram Volkov")},
			{TEXT("Coolant pressure's holding at nominal across all three manifold banks."), TEXT("Half my shift is keeping dockside relays from arcing in the rain."),
			 TEXT("Bring me schematics and a torque driver and I'll keep anything flying.")}},
		{TEXT("meridian_citizen_a"), TEXT("traveller"), TEXT("citizen"), {TEXT("Lorenzo Bellini"), TEXT("Maren Lind"), TEXT("Kofi Mensah")},
			{TEXT("Noodle bar on the lower terrace is finally back to full broth pressure."), TEXT("Shuttle traffic over the civic plaza has been non-stop since dawn."),
			 TEXT("Good day for a walk along the promenade before the evening rain.")}},
		{TEXT("citizen"), TEXT("traveller"), TEXT("citizen"), {TEXT("Clara Novak"), TEXT("Tariq Salim"), TEXT("Hana Sato")},
			{TEXT("You from off-world? First time in Meridian always feels taller than the holos."), TEXT("Meet me by the plaza benches when the bell chimes the half-hour."),
			 TEXT("Heard a fleet tender is berthing on the high pads tonight.")}},
		{TEXT("patron"), TEXT("traveller"), TEXT("patron"), {TEXT("Owen Mercer"), TEXT("Yara Haddad"), TEXT("Soren Lindqvist")},
			{TEXT("Best spiced tea in the district — worth the stairs."), TEXT("Pull up a stool, there's plenty of room at the counter."),
			 TEXT("Everyone from dockhands to naval lieutenants ends up here after shift.")}},
	};

	const FPerson& Part(const FString& Role)
	{
		for (const FPerson& Person : Parts)
		{
			if (Role == Person.Role)
			{
				return Person;
			}
		}
		return Parts[5];
	}

	USkeletalMesh* PersonMesh(const FPerson& Person, const uint32 Seed, const bool bDistant)
	{
		// The distance mesh has the same skin weights and hierarchy, but one
		// vertex-painted draw in place of a section per garment and body part.
		static const bool bLegacy = FParse::Param(FCommandLine::Get(), TEXT("LegacyStreetBodies"));
		if (bDistant && !bLegacy)
		{
			const FString Street = FString::Printf(TEXT("/Game/Characters/People/Street/SK_Street_%s"), Person.Model);
			if (FPackageName::DoesPackageExist(Street))
			{
				const FString Object = Street + TEXT(".SK_Street_") + Person.Model;
				if (USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *Object)) { return Mesh; }
			}
		}
		// The people built for the game, when they are there; Epic's mannequins stand in until then.
		const FString Path = FString::Printf(TEXT("/Game/Characters/People/SK_%s.SK_%s"), Person.Model, Person.Model);
		if (FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(Path)))
		{
			if (USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *Path))
			{
				return Mesh;
			}
		}
		return LoadObject<USkeletalMesh>(nullptr, Seed % 2 == 0 ? TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple")
			: TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple"));
	}

	FString FormatElevatorHeightSuffix(const FString& Label, const double ZLocalM)
	{
		if (Label.Contains(TEXT("M)")) || Label.Contains(TEXT("m)")))
		{
			return FString();
		}
		const double Rounded = FMath::RoundToDouble(ZLocalM * 10.0) * 0.1;
		if (FMath::IsNearlyEqual(Rounded, FMath::RoundToDouble(Rounded), 0.05))
		{
			return FString::Printf(TEXT(" (%.0fm)"), Rounded);
		}
		return FString::Printf(TEXT(" (%.1fm)"), Rounded);
	}

	// Track A1-Site: Smooth C^2 quintic S-curve ease u^3 * (10 - 15u + 6u^2), zero velocity & accel at endpoints.
	double QuinticEase01(const double RawU)
	{
		const double U = FMath::Clamp(RawU, 0.0, 1.0);
		return U * U * U * (10.0 - 15.0 * U + 6.0 * U * U);
	}

	// Track A1-Site: Synchronized elevator & sliding door timing and spatial-grid constants.
	constexpr float ElevDoorsCloseSec = 0.65f;
	constexpr float ElevDepartLockSec = 0.15f;
	constexpr float ElevArriveSettleSec = 0.15f;
	constexpr float ElevDoorsOpenSec = 0.65f;
	constexpr float DoorPocketDurationSec = 0.65f;
	constexpr float DoorBlastDurationSec = 1.15f;
	constexpr float DoorCollisionOpenThreshold = 0.72f;
	constexpr float DoorAutoCloseDelaySec = 3.0f;
	constexpr double DoorProximityRadiusCm = 275.0;
	constexpr double DoorProximityMaxDzCm = 220.0;
	constexpr double DoorAntiPinchRadiusCm = 95.0;
	constexpr double DoorScanCullRadiusCm = 3500.0;
	constexpr double DoorGridCellCm = 1600.0;

	FIntPoint ToDoorGridCell(const FVector& LocalPosCm)
	{
		return FIntPoint(
			FMath::FloorToInt32(LocalPosCm.X / DoorGridCellCm),
			FMath::FloorToInt32(LocalPosCm.Y / DoorGridCellCm));
	}

	FTransform FitElevatorCabVisualTransform(
		const FTransform& RigidCabLocal,
		const UStaticMeshComponent* CabMeshComp,
		const FVector& CabSizeCm)
	{
		FTransform Out = RigidCabLocal;
		if (IsValid(CabMeshComp) && IsValid(CabMeshComp->GetStaticMesh())
			&& CabSizeCm.X > 80.0 && CabSizeCm.Y > 80.0 && CabSizeCm.Z > 150.0)
		{
			const FVector RawSize = CabMeshComp->GetStaticMesh()->GetBounds().GetBox().GetSize();
			if (RawSize.X > CabSizeCm.X * 1.15
				|| RawSize.Y > CabSizeCm.Y * 1.15
				|| RawSize.Z > CabSizeCm.Z * 1.15)
			{
				const FVector FitScale(
					FMath::Min(1.0, CabSizeCm.X / FMath::Max(RawSize.X, 1.0)),
					FMath::Min(1.0, CabSizeCm.Y / FMath::Max(RawSize.Y, 1.0)),
					FMath::Min(1.0, CabSizeCm.Z / FMath::Max(RawSize.Z, 1.0)));
				Out.SetScale3D(FitScale);
			}
		}
		return Out;
	}

	// Track A1-Site: Exact C^2 jerk-limited S-curve elevator motion profile (cubic-velocity ramps + cruise,
	// or pure quintic smoothstep for short single-deck hops). Strictly monotonic with zero start/end velocity & accel.
	void ComputeElevatorProfile(const double DistCm, const double SpeedCmPerSec, double& OutAccelCmPerSec2, double& OutDurationSec)
	{
		const double Vmax = FMath::Max(SpeedCmPerSec, 50.0);
		const double Amax = FMath::Max(Vmax * 1.25, 250.0);
		OutAccelCmPerSec2 = Amax;
		if (DistCm <= 1.0e-3)
		{
			OutDurationSec = 0.0;
			return;
		}
		const double RampTime = (1.5 * Vmax) / Amax;
		const double RampDist = 0.5 * Vmax * RampTime;
		if (2.0 * RampDist >= DistCm)
		{
			OutDurationSec = FMath::Sqrt((15.0 * DistCm) / (4.0 * Amax));
		}
		else
		{
			const double CruiseTime = (DistCm - 2.0 * RampDist) / Vmax;
			OutDurationSec = 2.0 * RampTime + CruiseTime;
		}
	}

	double EvaluateElevatorDistance(const double DistCm, const double SpeedCmPerSec, const double ElapsedSec)
	{
		if (DistCm <= 1.0e-3 || ElapsedSec <= 0.0)
		{
			return 0.0;
		}
		double Amax = 0.0;
		double TotalTime = 0.0;
		ComputeElevatorProfile(DistCm, SpeedCmPerSec, Amax, TotalTime);
		if (ElapsedSec >= TotalTime || TotalTime <= 1.0e-6)
		{
			return DistCm;
		}
		const double Vmax = FMath::Max(SpeedCmPerSec, 50.0);
		const double RampTime = (1.5 * Vmax) / Amax;
		const double RampDist = 0.5 * Vmax * RampTime;
		if (2.0 * RampDist >= DistCm)
		{
			return DistCm * QuinticEase01(ElapsedSec / TotalTime);
		}
		const double CruiseTime = TotalTime - 2.0 * RampTime;
		if (ElapsedSec <= RampTime)
		{
			const double Tau = FMath::Clamp(ElapsedSec / RampTime, 0.0, 1.0);
			const double Tau3 = Tau * Tau * Tau;
			return Vmax * RampTime * (Tau3 - 0.5 * Tau3 * Tau);
		}
		if (ElapsedSec <= RampTime + CruiseTime)
		{
			return RampDist + Vmax * (ElapsedSec - RampTime);
		}
		const double Sig = FMath::Clamp((TotalTime - ElapsedSec) / RampTime, 0.0, 1.0);
		const double Sig3 = Sig * Sig * Sig;
		return DistCm - Vmax * RampTime * (Sig3 - 0.5 * Sig3 * Sig);
	}
}

// --- the place ------------------------------------------------------------------------------

ASpaceSite::ASpaceSite()
{
	// Dynamic tick: stays completely disabled (0.00 ms CPU) unless an elevator cab is actively in motion.
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	SetRootComponent(Root);
	// The models' "forward" is their own +Y, as the ship's is; turned so it is the actor's +X.
	Look = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Look"));
	Look->SetupAttachment(Root);
	Look->SetMobility(EComponentMobility::Movable);
	Look->SetRelativeRotation(FRotator(0.0, -90.0, 0.0));
	Look->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Look->SetCanEverAffectNavigation(false);
	Solid = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Solid"));
	Solid->SetupAttachment(Root);
	Solid->SetMobility(EComponentMobility::Movable);
	Solid->SetRelativeRotation(FRotator(0.0, -90.0, 0.0));
	Solid->SetCollisionProfileName(TEXT("BlockAll"));
	Solid->SetHiddenInGame(true);
	Solid->SetVisibility(false);
	Solid->SetCastShadow(false);
	Solid->SetCanEverAffectNavigation(false);
}

void ASpaceSite::Tick(const float DeltaSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceSettlement);
	Super::Tick(DeltaSeconds);
	StepElevators(DeltaSeconds);
	if (GuestHouses) { GuestHouses->Tick(*this, SlidingDoorRuntimes); }
	StepSlidingDoors(DeltaSeconds);
	FSpaceStationNight::Tick(*this, DeltaSeconds);
	TickLivingWorldDirector(DeltaSeconds);
	if (OrbitalShuttle) { OrbitalShuttle->Tick(*this, DeltaSeconds); }
	if (MarketRun) { MarketRun->Tick(*this); }
	if (WaterGuild) { WaterGuild->Tick(*this); }
	if (ArcadeShops) { ArcadeShops->Tick(*this); }
	if (WorkingStreets) { WorkingStreets->Tick(*this,DeltaSeconds); }
	if (QuarterLighting) { QuarterLighting->Tick(*this, DeltaSeconds); }
	if (NextTransit)
	{
		NextTransit->Tick(*this, ClearedPlanet.Get(), DeltaSeconds);
	}

	// Track Q6: Near-field city interior streaming bubble (28 m load / 45 m unload, throttled every 0.15s).
	if (bHasCityInteriorManifest)
	{
		CityInteriorTickAccumSec += static_cast<double>(DeltaSeconds);
		if (CityInteriorTickAccumSec >= 0.15)
		{
			CityInteriorTickAccumSec = 0.0;
			if (UWorld* World = GetWorld())
			{
				if (APlayerController* PC = World->GetFirstPlayerController())
				{
					FVector ViewerCm = FVector::ZeroVector;
					bool bHasViewer = false;
					// Prefer active PlayerCameraManager view location so both gameplay and showcase/spectator cameras stream interiors around what is actually being viewed.
					if (PC->PlayerCameraManager)
					{
						ViewerCm = PC->PlayerCameraManager->GetCameraLocation();
						bHasViewer = true;
					}
					else if (const APawn* Pawn = PC->GetPawn())
					{
						ViewerCm = Pawn->GetActorLocation();
						bHasViewer = true;
					}
					if (bHasViewer && FVector::DistSquared(ViewerCm, LastInteriorStreamViewerCm) >= 10000.0)
					{
						UpdateCityInteriorStreaming(ViewerCm);
					}
				}
			}
		}
	}

	// Seam B: Refresh nearby interactive 3D world-space terminals only when the viewer is within 25 m
	// (or a terminal needs to release a previously leased RT back to Sleeping / 0 Hz).
	if (!DiegeticTerminals.IsEmpty())
	{
		if (UWorld* TermWorld = GetWorld())
		{
			if (APlayerController* TermPC = TermWorld->GetFirstPlayerController())
			{
				FVector TermViewerCm = FVector::ZeroVector;
				bool bHasTermViewer = false;
				if (TermPC->PlayerCameraManager)
				{
					TermViewerCm = TermPC->PlayerCameraManager->GetCameraLocation();
					bHasTermViewer = true;
				}
				else if (const APawn* TermPawn = TermPC->GetPawn())
				{
					TermViewerCm = TermPawn->GetActorLocation();
					bHasTermViewer = true;
				}
				if (bHasTermViewer)
				{
					constexpr double MaxTermWakeDistSqCm = 2500.0 * 2500.0; // 25 m
					bool bAnyTerminalNearOrLeased = false;
					for (const TObjectPtr<USpaceDiegeticScreenComponent>& TermComp : DiegeticTerminals)
					{
						if (IsValid(TermComp)
							&& (TermComp->HasLeasedRenderTarget()
								|| FVector::DistSquared(TermComp->GetComponentLocation(), TermViewerCm) <= MaxTermWakeDistSqCm))
						{
							bAnyTerminalNearOrLeased = true;
							break;
						}
					}
					if (bAnyTerminalNearOrLeased)
					{
						TickDiegeticTerminals(DeltaSeconds, TermViewerCm);
					}
				}
			}
		}
	}
}

void ASpaceSite::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (QuarterLighting) { QuarterLighting->Stop(); QuarterLighting.Reset(); }
	if (WorkingStreets) { WorkingStreets->Shutdown(); WorkingStreets.Reset(); }
	if (ArcadeShops) { ArcadeShops->Cancel(); ArcadeShops.Reset(); }
	if (WaterGuild) { WaterGuild->Cancel(); WaterGuild.Reset(); }
	if (MarketRun)
	{
		MarketRun->Shutdown();
		MarketRun.Reset();
	}
	if (OrbitalShuttle)
	{
		OrbitalShuttle->Shutdown();
		OrbitalShuttle.Reset();
	}
	if (NextTransit)
	{
		NextTransit->Shutdown();
		NextTransit.Reset();
	}
	ClearPlanetClearings();
	DestroyAdaptiveFoundations();
	SuppressedExteriorPieceIndices.Reset();
	SuppressedNeighborBuildings.Reset();
	OccupiedInteriorBuildingIdx = INDEX_NONE;
	PlacedModularPieces.Reset();
	ClearStreamedCityInteriors();
	DestroyDiegeticTerminals();
	DestroyPersistentSlidingDoors();
	for (UStaticMeshComponent* OldDoorMesh : ElevatorDoorMeshes)
	{
		if (IsValid(OldDoorMesh))
		{
			OldDoorMesh->DestroyComponent();
		}
	}
	ElevatorDoorMeshes.Reset();
	ElevatorRuntimes.Reset();
	ElevatorCabMeshes.Reset();
	SlidingDoorRuntimes.Reset();
	SlidingDoorGrid.Reset();
	SiteTerminalMounts.Reset();
	for (AActor* Person : People)
	{
		if (ASpaceNpc* NpcActor = Cast<ASpaceNpc>(Person))
		{
			NpcActor->ReleaseActiveSmartClaim();
		}
		if (IsValid(Person))
		{
			Person->Destroy();
		}
	}
	People.Reset();
	SmartObjectRegistry.UnregisterSite(ResolvedSiteKey());
	ConversationDirector.Reset();
	StreamedSmartObjectBuildings.Reset();
	ActiveNearFaceCount = 0;
	Super::EndPlay(EndPlayReason);
}

double ASpaceSite::ChamberDepthAt(const FVector& WorldEyeCm) const
{
	if (!WorkingStreets || !WorkingStreets->ChamberOriginM.IsSet()) { return 0.; }
	const FVector At = SiteMetersFromLocalCm(GetActorTransform().InverseTransformPositionNoScale(WorldEyeCm), bIsModularV2)
		- WorkingStreets->ChamberOriginM.GetValue();
	return SpaceDaylight::ChamberDepth(At.X, At.Y, At.Z);
}

FName ASpaceSite::ResolvedSiteKey() const
{
	return !SiteKeyName.IsEmpty() ? FName(*SiteKeyName) : GetFName();
}

namespace SpaceSitePropCalibration
{
	// Bounds used for renderer visibility can extend below the support
	// plane. Raising a chair by the overshoot also raises its seat, feet
	// targets and table alignment. The interaction export carries the
	// measured glTF vertex floor, in metres, for the exact mesh package.
	static double ContactZCm(const UStaticMesh& Mesh, const FSpaceSmartObjectRegistry& Registry,
		const FString& Id)
	{
		const double Bound = Mesh.GetBounds().GetBox().Min.Z;
		static const bool bMeasured = FParse::Param(FCommandLine::Get(), TEXT("SourceContacts"));
		if (!bMeasured) { return Bound; }
		const FSpacePropInteractionDef* Prop = Registry.FindPropDef(Id);
		if (!Prop || Prop->BoundsSource != TEXT("binary_glb_vertices")
			|| Prop->BoundsSizeM.GetMin() <= 0. || Prop->BoundsMinM.ContainsNaN()
			|| !(Prop->BoundsMaxM-Prop->BoundsMinM).Equals(Prop->BoundsSizeM,.0011)
			|| !Prop->UEStaticMeshPath.Equals(Mesh.GetPathName(),ESearchCase::IgnoreCase))
		{
			return Bound;
		}
		return 100.*Prop->BoundsMinM.Z;
	}

	/**
	 * Extracts the canonical lowercase modular part id from either a raw PartId, an SM_ asset name,
	 * a full /Game/.../SM_<part>.SM_<part> UE asset path, or a __<culture> variant name.
	 */
	FString NormalizePartKey(const FString& InPartId)
	{
		FString Key = InPartId.TrimStartAndEnd();
		if (Key.IsEmpty())
		{
			return Key;
		}
		int32 SlashIdx = INDEX_NONE;
		if (Key.FindLastChar(TEXT('/'), SlashIdx))
		{
			Key = Key.Mid(SlashIdx + 1);
		}
		int32 BackslashIdx = INDEX_NONE;
		if (Key.FindLastChar(TEXT('\\'), BackslashIdx))
		{
			Key = Key.Mid(BackslashIdx + 1);
		}
		int32 DotIdx = INDEX_NONE;
		if (Key.FindChar(TEXT('.'), DotIdx))
		{
			Key = Key.Left(DotIdx);
		}
		Key = Key.ToLower();
		if (Key.StartsWith(TEXT("sm_")))
		{
			Key.RightChopInline(3);
		}
		const int32 VariantIdx = Key.Find(TEXT("__"), ESearchCase::CaseSensitive);
		if (VariantIdx != INDEX_NONE)
		{
			Key = Key.Left(VariantIdx);
		}
		return Key;
	}
}

FVector ASpaceSite::GetHumanScalePropCalibration(const FString& PartId)
{
	// Deterministic Tier 2 human-scale (1.78 m MetaHuman) calibration table for freestanding
	// street/interior furniture, bollards, deck curbs, cover barricades, rails, kiosks, bins,
	// and crates. Structural walls, floors, stairs, doors, roofs, arches, columns, and exterior
	// building shells are strictly excluded and always evaluate to FVector::OneVector.
	static const TMap<FString, FVector> CalibrationTable = {
		// Street bollards, stanchions & deck curbs (bollards <= 0.96 m H, deck curbs <= 0.34 m H)
		{ TEXT("mk_deck_strobe_bollard"),                 FVector(0.76, 0.76, 0.82) },
		{ TEXT("mk_deck_curb_edge_4m"),                   FVector(1.00, 0.72, 0.58) },
		{ TEXT("mku_battered_concrete_bollard_row_4m"),   FVector(1.00, 0.72, 0.82) },
		{ TEXT("mkst_low_path_bollard_cluster_4m"),       FVector(1.00, 0.82, 0.78) },
		{ TEXT("mkl_parking_stanchion_bollard"),          FVector(0.88, 0.80, 0.82) },
		{ TEXT("mkhs_velvet_stanchion_barrier_3m"),       FVector(1.00, 0.88, 0.88) },
		{ TEXT("mkvm_quay_mooring_bollard_ropes_2m"),     FVector(0.85, 0.85, 0.78) },
		{ TEXT("mktr_charging_dock_bollard_2m"),          FVector(0.76, 0.72, 0.58) },

		// Tactical cover barricades (1.00-1.22 m H) & safety rails / balustrades (0.98-1.02 m H, 4 m span preserved)
		{ TEXT("mkh_deployable_cover_barricade"),         FVector(0.76, 0.72, 0.73) },
		{ TEXT("mk_safety_rail_4m"),                      FVector(1.00, 0.90, 0.86) },
		{ TEXT("mkf_glass_balustrade_4m"),                FVector(1.00, 0.90, 0.86) },
		{ TEXT("mkhs_curved_brass_glass_balustrade_4m"),  FVector(1.00, 0.90, 0.86) },

		// Ergonomic Smart-Object benches, chairs, tables & workstation desks: canonical 1.00 scale
		// (ZERO Z-squashing — physical contact heights live in the Blender builders & ergonomic_standards.json!)
		// Note: composite props like mkhs_executive_conference_table_5m (1.054 m chair backs, 0.78 m tabletop)
		// and mkl_personal_workstation_desk (1.341 m lamp/monitors, 0.78 m desktop) are verified by their
		// Smart-Object surface height rather than squashing overall bounding boxes.
		{ TEXT("mkl_atrium_planter_bench_4m"),            FVector(1.00, 1.00, 1.00) },
		{ TEXT("mk_int_ergo_chair"),                      FVector(1.00, 1.00, 1.00) },
		{ TEXT("mkhs_designer_accent_armchair_1m"),       FVector(1.00, 1.00, 1.00) },
		{ TEXT("orb_int_lounge_seating_4m"),              FVector(0.88, 0.84, 0.92) },

		// Coffee tables (0.48-0.55 m H), non-SO bare tables (0.72-0.84 m H), canonical SO table/desk & reception counters
		{ TEXT("mkhs_marble_brass_coffee_table_2m"),      FVector(0.84, 0.82, 0.64) },
		{ TEXT("mkl_holo_coffee_table"),                  FVector(0.86, 0.84, 0.74) },
		{ TEXT("mkhs_executive_conference_table_5m"),     FVector(1.00, 1.00, 1.00) },
		{ TEXT("hs2_int_colony_hub_table"),               FVector(0.86, 0.86, 0.84) },
		{ TEXT("mkvm_alley_folding_noodle_table_2m"),     FVector(0.88, 0.84, 0.75) },
		{ TEXT("mkl_personal_workstation_desk"),          FVector(1.00, 1.00, 1.00) },
		{ TEXT("mkl_curved_reception_counter_4m"),        FVector(0.92, 0.86, 0.84) },
		{ TEXT("mkhs_concierge_reception_desk_4m"),       FVector(0.92, 0.88, 0.90) },

		// Non-SO holo pedestals, bins, drinking fountains, crates & drums (SO console & kiosks stay un-squashed at 1.00!)
		{ TEXT("mk_int_holo_pedestal"),                   FVector(0.82, 0.82, 0.82) },
		{ TEXT("mkl_recycling_compactor_bin"),            FVector(0.84, 0.84, 0.84) },
		{ TEXT("mkst_smart_recycling_compactor_2m"),      FVector(0.80, 0.80, 0.76) },
		{ TEXT("mku_alley_dumpster_compactor_3m"),        FVector(0.84, 0.84, 0.76) },
		{ TEXT("mkst_civic_water_fountain_dispenser_2m"), FVector(0.76, 0.76, 0.74) },
		{ TEXT("mku_oil_drum_spill_cluster_2m"),          FVector(0.82, 0.82, 0.80) },
		{ TEXT("fs_crate_cluster_a"),                     FVector(0.86, 0.86, 0.84) },
		{ TEXT("mkf_strapped_cargo_cluster"),             FVector(0.86, 0.86, 0.86) },
		{ TEXT("mkh_ammo_magazine_crate_bank"),           FVector(0.88, 0.88, 0.86) },
		{ TEXT("mkvm_alley_crate_barrel_alcove_3m"),      FVector(0.88, 0.88, 0.84) },
		{ TEXT("sh2_scrap_cargo_stack"),                  FVector(0.85, 0.85, 0.82) },
	};

	const FString Key = SpaceSitePropCalibration::NormalizePartKey(PartId);
	if (const FVector* Found = CalibrationTable.Find(Key))
	{
		return *Found;
	}
	return FVector::OneVector;
}

FVector ASpaceSite::ComputeCalibratedPropScale(const FString& PartId, const double AuthoredScale)
{
	const FString Key = SpaceSitePropCalibration::NormalizePartKey(PartId);
	const FVector Calibration = GetHumanScalePropCalibration(Key);
	const bool bIsCalibratedProp = !Calibration.Equals(FVector::OneVector, 1e-4);
	const bool bIsBollardOrCurb = Key.Contains(TEXT("bollard")) || Key.Contains(TEXT("_curb_"));
	double NormalizedAuthored = FMath::Max(AuthoredScale, 0.01);
	if ((bIsCalibratedProp || bIsBollardOrCurb) && NormalizedAuthored > 1.05)
	{
		NormalizedAuthored = 1.0;
	}
	return Calibration * NormalizedAuthored;
}

bool ASpaceSite::EnsureSmartObjectDefinitionsLoaded()
{
	if (bSmartObjectDefsLoaded && SmartObjectRegistry.PropDefinitionCount() > 0)
	{
		return true;
	}
	const FString RegistryPath = FSpaceSmartObjectRegistry::ResolveDefaultRegistryPath();
	FString LoadErr;
	if (!SmartObjectRegistry.LoadFromFile(RegistryPath, &LoadErr))
	{
		UE_LOG(LogTemp, Warning, TEXT("[site] failed loading SmartObject registry '%s': %s"), *RegistryPath, *LoadErr);
		bSmartObjectDefsLoaded = false;
		return false;
	}
	// Phase B VS2: load additive 25-prop tactical cover classifier into the same 16 m spatial hash
	// (preserves civilian PropDefinitionCount == 49; zero extra actors; zero-leak UnregisterBuilding teardown).
	const FString CoverPropsPath = FSpaceSmartObjectRegistry::ResolveDefaultCoverPropsPath();
	FString CoverLoadErr;
	if (!SmartObjectRegistry.LoadCoverPropsFromFile(CoverPropsPath, &CoverLoadErr))
	{
		UE_LOG(LogTemp, Warning, TEXT("[site] failed loading VS2 tactical cover props '%s': %s"), *CoverPropsPath, *CoverLoadErr);
	}
	SmartObjectRegistry.SetRoom(SpacePlaceRoom::For(*this));
	bSmartObjectDefsLoaded = true;
	return true;
}

ESpaceNpcRegion ASpaceSite::SiteNpcRegion() const
{
	if (SiteKeyName.Contains(TEXT("mos_karran"), ESearchCase::IgnoreCase)
		|| CityInteriorManifest.PlanetTheme.Equals(TEXT("arid_frontier"), ESearchCase::IgnoreCase))
	{
		return ESpaceNpcRegion::MosKarran;
	}
	if (SiteKeyName.Contains(TEXT("meridian"), ESearchCase::IgnoreCase)
		|| SiteKeyName.Contains(TEXT("frostveil"), ESearchCase::IgnoreCase)
		|| SiteKeyName.Contains(TEXT("obsidian"), ESearchCase::IgnoreCase)
		|| bHasCityInteriorManifest)
	{
		return ESpaceNpcRegion::PortMeridian;
	}
	return ESpaceNpcRegion::Outpost;
}

FName ASpaceSite::SlotKindMaskToFName(const uint32 InSlotKindMask)
{
	if ((InSlotKindMask & ESpaceSmartSlotKind::SitDinerBooth) != 0u)        return SpaceNpcSlotIds::SitDinerBooth();
	if ((InSlotKindMask & ESpaceSmartSlotKind::SitBarStoolHigh) != 0u)      return SpaceNpcSlotIds::SitBarStoolHigh();
	if ((InSlotKindMask & ESpaceSmartSlotKind::SitPlazaBench) != 0u)        return SpaceNpcSlotIds::SitPlazaBench();
	if ((InSlotKindMask & ESpaceSmartSlotKind::SitTransitBench) != 0u)      return SpaceNpcSlotIds::SitTransitBench();
	if ((InSlotKindMask & ESpaceSmartSlotKind::SitOfficeChair) != 0u)       return SpaceNpcSlotIds::SitOfficeChair();
	if ((InSlotKindMask & ESpaceSmartSlotKind::SitLoungeLow) != 0u)         return SpaceNpcSlotIds::SitLoungeLow();
	if ((InSlotKindMask & ESpaceSmartSlotKind::SitFloorCushion) != 0u)      return SpaceNpcSlotIds::SitFloorCushion();
	if ((InSlotKindMask & ESpaceSmartSlotKind::LieBunkSleep) != 0u)         return SpaceNpcSlotIds::LieBunkSleep();
	if ((InSlotKindMask & ESpaceSmartSlotKind::StandVendorCounter) != 0u)   return SpaceNpcSlotIds::StandVendorCounter();
	if ((InSlotKindMask & ESpaceSmartSlotKind::StandKioskBrowse) != 0u)     return SpaceNpcSlotIds::StandKioskBrowse();
	if ((InSlotKindMask & ESpaceSmartSlotKind::StandConsoleOperate) != 0u)  return SpaceNpcSlotIds::StandConsoleOperate();
	if ((InSlotKindMask & ESpaceSmartSlotKind::StandWorkbenchRepair) != 0u) return SpaceNpcSlotIds::StandWorkbenchRepair();
	if ((InSlotKindMask & ESpaceSmartSlotKind::StandButtonPress) != 0u)     return SpaceNpcSlotIds::StandButtonPress();
	if ((InSlotKindMask & ESpaceSmartSlotKind::StandCratePickupDrop) != 0u) return SpaceNpcSlotIds::StandCratePickupDrop();
	if ((InSlotKindMask & ESpaceSmartSlotKind::StandElevatorRide) != 0u)    return SpaceNpcSlotIds::StandElevatorRide();
	if ((InSlotKindMask & ESpaceSmartSlotKind::SitPilotHelm) != 0u)         return SpaceNpcSlotIds::SitPilotHelm();
	if ((InSlotKindMask & ESpaceSmartSlotKind::SitEngineeringChair) != 0u)  return SpaceNpcSlotIds::SitEngineeringChair();
	if ((InSlotKindMask & ESpaceSmartSlotKind::CombatCoverLow) != 0u)       return FName(TEXT("combat_cover_low"));
	if ((InSlotKindMask & ESpaceSmartSlotKind::CombatCoverHigh) != 0u)      return FName(TEXT("combat_cover_high"));
	if ((InSlotKindMask & ESpaceSmartSlotKind::SitTurretGunner) != 0u)      return FName(TEXT("sit_turret_gunner"));
	return NAME_None;
}

void ASpaceSite::EvictSmartClaimsForBuilding(const int32 InBuildingIndex)
{
	for (AActor* Person : People)
	{
		if (ASpaceNpc* NpcActor = Cast<ASpaceNpc>(Person))
		{
			NpcActor->EvictSmartClaimForBuilding(InBuildingIndex);
		}
	}
	for (ASpaceNpc* InteriorNpc : StreamedInteriorNpcs)
	{
		if (IsValid(InteriorNpc))
		{
			InteriorNpc->EvictSmartClaimForBuilding(InBuildingIndex);
		}
	}
}

void ASpaceSite::RefreshNpcConversationClusters()
{
	FVector PlayerLocCm = FVector::ZeroVector;
	bool bHasPlayer = false;
	if (const UWorld* WorldPtr = GetWorld())
	{
		if (const ASpaceGameMode* GameModePtr = WorldPtr->GetAuthGameMode<ASpaceGameMode>())
		{
			if (const APawn* PlayerChar = GameModePtr->PlayerCharacter())
			{
				PlayerLocCm = PlayerChar->GetActorLocation();
				bHasPlayer = true;
			}
		}
		if (!bHasPlayer)
		{
			if (const APlayerController* FirstPC = WorldPtr->GetFirstPlayerController())
			{
				if (const APawn* ControlledPawn = FirstPC->GetPawn())
				{
					PlayerLocCm = ControlledPawn->GetActorLocation();
					bHasPlayer = true;
				}
			}
		}
	}

	// 1. Graceful player proximity yield (< 2.8 m) and resume (> 4.2 m) across active conversation clusters.
	TArray<int32> YieldGroupIds;
	TArray<int32> ResumeGroupIds;
	for (const FSpaceConversationGroup& Group : ConversationDirector.GetGroups())
	{
		if (Group.State == ESpaceConversationGroupState::Disbanded)
		{
			continue;
		}
		if (bHasPlayer)
		{
			const double DistToGroupCm = FVector::Dist(PlayerLocCm, Group.AnchorWorldCm);
			if (Group.State == ESpaceConversationGroupState::Active && DistToGroupCm < 280.0)
			{
				YieldGroupIds.Add(Group.GroupId);
			}
			else if (Group.State == ESpaceConversationGroupState::YieldingToPlayer && DistToGroupCm > 420.0)
			{
				ResumeGroupIds.Add(Group.GroupId);
			}
		}
		else if (Group.State == ESpaceConversationGroupState::YieldingToPlayer)
		{
			ResumeGroupIds.Add(Group.GroupId);
		}
	}
	for (const int32 YieldId : YieldGroupIds)
	{
		ConversationDirector.InterruptForPlayer(YieldId, PlayerLocCm);
	}
	for (const int32 ResumeId : ResumeGroupIds)
	{
		ConversationDirector.ResumeAfterPlayer(ResumeId);
	}

	// 2. Gather ungrouped arrived seated-social and calm standing NPCs (outdoor + streamed interiors) to form 2-3 NPC clusters.
	TArray<FSpaceConversationCandidate> Candidates;
	Candidates.Reserve(People.Num() + StreamedInteriorNpcs.Num());
	const auto CollectConversationCandidate = [&](ASpaceNpc* NpcActor)
	{
		if (!IsValid(NpcActor) || NpcActor->IsDead() || NpcActor->IsHostile() || NpcActor->IsFleeing())
		{
			return;
		}
		const int32 ClaimantId = NpcActor->GetSmartClaimantId();
		if (ClaimantId <= 0 || ConversationDirector.FindGroupForNpc(ClaimantId) != nullptr)
		{
			return;
		}

		if (NpcActor->IsArrivedAtSmartSlot())
		{
			const FSpaceSmartObjectClaim& Claim = NpcActor->GetActiveSmartClaim();
			if (Claim.bHasSeatHip && !Claim.PartnerSlotIds.IsEmpty())
			{
				const FName SlotKindFName = SlotKindMaskToFName(Claim.SlotKindMask);
				if (SpaceNpcSlotIds::IsPairedConversationAnchor(SlotKindFName))
				{
					// Compute canonical prop-instance anchor ID via 2-hop minimum over the prop's partner graph.
					int32 CanonicalAnchorId = Claim.SlotId;
					for (const int32 PartnerId : Claim.PartnerSlotIds)
					{
						CanonicalAnchorId = FMath::Min(CanonicalAnchorId, PartnerId);
						FSpaceSmartObjectClaim PartnerInfo;
						if (SmartObjectRegistry.GetSlotInfo(PartnerId, PartnerInfo))
						{
							for (const int32 SecondHopId : PartnerInfo.PartnerSlotIds)
							{
								CanonicalAnchorId = FMath::Min(CanonicalAnchorId, SecondHopId);
							}
						}
					}

					FSpaceConversationCandidate SeatedCand;
					SeatedCand.NpcId = ClaimantId;
					SeatedCand.bIsSeated = true;
					SeatedCand.AnchorPropInstanceId = CanonicalAnchorId;
					SeatedCand.SlotKindOrFamily = SlotKindFName;
					SeatedCand.WorldLocationCm = Claim.SeatHipWorldCm;
					SeatedCand.PreferredMood = NpcActor->GetRoutineProfile().Personality.BaselineMood;
					Candidates.Add(SeatedCand);
				}
			}
		}
		else if (NpcActor->IsCalmAndStationary())
		{
			FSpaceConversationCandidate StandingCand;
			StandingCand.NpcId = ClaimantId;
			StandingCand.bIsSeated = false;
			StandingCand.AnchorPropInstanceId = INDEX_NONE;
			StandingCand.SlotKindOrFamily = NAME_None;
			StandingCand.WorldLocationCm = NpcActor->GetActorLocation();
			StandingCand.PreferredMood = NpcActor->GetRoutineProfile().Personality.BaselineMood;
			Candidates.Add(StandingCand);
		}
	};
	for (AActor* Person : People)
	{
		CollectConversationCandidate(Cast<ASpaceNpc>(Person));
	}
	for (ASpaceNpc* InteriorNpc : StreamedInteriorNpcs)
	{
		CollectConversationCandidate(InteriorNpc);
	}

	if (Candidates.Num() >= FSpaceConversationDirector::MinGroupSize)
	{
		ConversationDirector.FormGroupsFromCandidates(
			Candidates,
			450.0f,
			PeopleSeed ^ static_cast<uint32>(GFrameCounter));
	}
}

void ASpaceSite::RefreshNearFaceLodBudget()
{
	FVector ViewerCm = FVector::ZeroVector;
	bool bHasViewer = false;
	if (const UWorld* WorldPtr = GetWorld())
	{
		if (const APlayerController* FirstPC = WorldPtr->GetFirstPlayerController())
		{
			if (FirstPC->PlayerCameraManager)
			{
				ViewerCm = FirstPC->PlayerCameraManager->GetCameraLocation();
				bHasViewer = true;
			}
			else if (const APawn* ControlledPawn = FirstPC->GetPawn())
			{
				ViewerCm = ControlledPawn->GetActorLocation();
				bHasViewer = true;
			}
		}
	}

	if (!bHasViewer)
	{
		ActiveNearFaceCount = 0;
		for (AActor* Person : People)
		{
			if (ASpaceNpc* NpcActor = Cast<ASpaceNpc>(Person))
			{
				NpcActor->SetNearFaceSlotIndex(INDEX_NONE);
			}
		}
		for (ASpaceNpc* InteriorNpc : StreamedInteriorNpcs)
		{
			if (IsValid(InteriorNpc))
			{
				InteriorNpc->SetNearFaceSlotIndex(INDEX_NONE);
			}
		}
		return;
	}

	constexpr double NearFaceMaxDistSqCm = 1800.0 * 1800.0; // 18 m hard Near Face LOD threshold
	constexpr int32 MaxActiveNearFaces = 16;

	TArray<TPair<double, ASpaceNpc*>> NearCandidates;
	NearCandidates.Reserve(48);
	const auto ConsiderNearFace = [&](ASpaceNpc* NpcActor)
	{
		if (!IsValid(NpcActor))
		{
			return;
		}
		if (NpcActor->IsDead())
		{
			NpcActor->SetNearFaceSlotIndex(INDEX_NONE);
			return;
		}
		const double DistSqCm = FVector::DistSquared(NpcActor->GetActorLocation(), ViewerCm);
		if (DistSqCm <= NearFaceMaxDistSqCm)
		{
			NearCandidates.Emplace(DistSqCm, NpcActor);
		}
		else
		{
			NpcActor->SetNearFaceSlotIndex(INDEX_NONE);
		}
	};
	for (AActor* Person : People)
	{
		ConsiderNearFace(Cast<ASpaceNpc>(Person));
	}
	for (ASpaceNpc* InteriorNpc : StreamedInteriorNpcs)
	{
		ConsiderNearFace(InteriorNpc);
	}

	Algo::Sort(NearCandidates, [](const TPair<double, ASpaceNpc*>& Left, const TPair<double, ASpaceNpc*>& Right)
	{
		return Left.Key < Right.Key;
	});

	ActiveNearFaceCount = FMath::Min(NearCandidates.Num(), MaxActiveNearFaces);
	for (int32 NearRank = 0; NearRank < NearCandidates.Num(); ++NearRank)
	{
		NearCandidates[NearRank].Value->SetNearFaceSlotIndex(NearRank < MaxActiveNearFaces ? NearRank : MaxActiveNearFaces);
	}
}

static bool ProfileResidentSpawns()
{
	static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("ResidentSpawnStats"));
	return bEnabled;
}

void ASpaceSite::UpdateResidentVisibility()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceVisiblePeople);
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC || !PC->PlayerCameraManager || IsHidden())
	{
		return;
	}
	const bool bProfile = ProfileResidentSpawns();
	const double Start = bProfile ? FPlatformTime::Seconds() : 0.;
	const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
	const FVector Forward = PC->PlayerCameraManager->GetCameraRotation().Vector();
	const double ConeDeg = FMath::Clamp(PC->PlayerCameraManager->GetFOVAngle() * .5 + 22., 70., 105.);
	const double EnterCosine = FMath::Cos(FMath::DegreesToRadians(ConeDeg));
	const double LeaveCosine = FMath::Cos(FMath::DegreesToRadians(ConeDeg + 16.));
	static const bool bAllDirections = FParse::Param(FCommandLine::Get(), TEXT("AllResidentViews"));
	static const bool bIndoorLOD = !FParse::Param(FCommandLine::Get(), TEXT("AllResidentRooms"));
	const double Now = GetWorld()->GetTimeSeconds();
	struct FNearby
	{
		ASpaceNpc* Person;
		double DistSq;
		double Priority;
		bool bBehindWall;
	};
	TArray<FNearby, TInlineAllocator<64>> Nearby;
	static const bool bRoomBudget = !FParse::Param(FCommandLine::Get(), TEXT("FullStreetPortraits"));
	// The same portrait budget applies along busy concourses and markets.
	// At a narrow camera angle preserve the facial detail of a longer lens.
	const int32 ResidentCount = People.Num() + StreamedInteriorNpcs.Num();
	const bool bSmallDock = SpaceResidentRange::IsSmallDock(bHasCityInteriorManifest, ResidentCount);
	const bool bStreet = bRoomBudget && !bSmallDock;
	// Up to 32 full bodies near the eye, chosen by their size in the picture, a long lens counted in. In the market the 16th person
	// is ten metres away: with fewer, painted faces stand right before one. -PriorPeople: five.
	static const bool bPriorChoice = FParse::Param(FCommandLine::Get(), TEXT("PriorPeople"));
	const double Lens = FMath::Clamp(1. / FMath::Tan(FMath::DegreesToRadians(
		FMath::Clamp(static_cast<double>(PC->PlayerCameraManager->GetFOVAngle()), 20., 100.) * .5)), 1., bPriorChoice ? 1.8 : 5.);
	static const int32 PortraitBudget = []()
	{
		int32 Count = bPriorChoice ? 5 : 32;
		FParse::Value(FCommandLine::Get(), TEXT("ResidentBudget="), Count);
		return FMath::Clamp(Count, 1, 64);
	}();
	static const bool bPrior=FParse::Param(FCommandLine::Get(),TEXT("PriorResidentRange"));
	const SpaceResidentRange::FPolicy PortraitRange{
		bSmallDock,
		bPrior,Lens,PortraitBudget,FMath::Max(1.,Lens/1.8)};
	const double PictureEdge = FMath::Min(PC->PlayerCameraManager->GetFOVAngle()*.5+6., 80.);
	auto Consider = [&](ASpaceNpc* Person, bool bInterior)
	{
		if (!IsValid(Person) || Person->OnDayTrip()) { return; }
		const FVector Gap = Person->GetActorLocation() - Eye;
		const double DistSq = Gap.SizeSquared();
		// The dead stay as they fell, whoever looks away: another body in their place would lie some other way.
		if (Person->IsDead() && Person->HasAppearance() && DistSq < FMath::Square(17500.0)) { return; }
		if (Person->IsAway() || DistSq > FMath::Square(17500.0))
		{
			Person->ReleaseAppearance();
		}
		else if (DistSq < FMath::Square(14500.0) || Person->HasAppearance())
		{
			// Use a wide prefetch cone outside the walkable close-up area.
			// Preserve a full circle for nearby shadows, conversations and
			// moving actors. The logical resident and capsule remain live.
			const bool bDetailed=Person->HasAppearance() && !Person->HasDistantBody();
			if (!bAllDirections && DistSq > FMath::Square(PortraitRange.KeepAround(bDetailed)) && !Person->InFocus()
				&& !Person->IsFighting() && !Person->IsFleeing())
			{
				const double Cosine = FVector::DotProduct(Gap, Forward) / FMath::Sqrt(DistSq);
				if (Cosine < (Person->HasAppearance() ? LeaveCosine : EnterCosine))
				{
					Person->ReleaseAppearance(true);
					Person->DropCloseupRequest();
					return;
				}
			}
			// Give a resident who already has a detailed rig some hysteresis.
			// Crossing trajectories must not swap meshes every other frame.
			const double Hold = bDetailed ? 0.69 : 1.0;
			// In the medina one storey can be less than four metres tall.
			// The see-through test still requires three opaque hits and
			// keeps a recently visible resident detailed for another second.
			const double RoomRadius = bStreet ? (bInterior ? 265. : 345.) : 525.;
			const bool bScreened = bIndoorLOD && DistSq < FMath::Square(4200.) && DistSq > FMath::Square(RoomRadius)
				&& !Person->InFocus() && !Person->IsFighting() && Person->BehindBuilding(Eye, Now);
			double Priority = bScreened ? DistSq + FMath::Square(18500.) : DistSq * Hold;
			if (!bPriorChoice && bStreet && !bScreened && DistSq > FMath::Square(565.) && !Person->IsFighting())
			{
				// By the size in the picture. Whoever is outside it counts as if they stood 1.7 times as far off, or as far as the
				// lens makes them seem near, with a soft edge so that a turning head does not swap people at its border.
				const double Aside = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Gap, Forward)/FMath::Sqrt(DistSq), -1., 1.)));
				Priority *= FMath::Lerp(1., 3.*FMath::Square(Lens), FMath::SmoothStep(0., 24., Aside-PictureEdge));
			}
			else if (bStreet && !bScreened && DistSq > FMath::Square(565.) && !Person->IsFighting())
			{
				// Break ties in favour of faces in the frame. A full turn
				// must not replace a nearby person or block a conversation.
				const double FacingEye = FVector::DotProduct(Gap, Forward) / FMath::Sqrt(DistSq);
				Priority *= 1. + 1.4 * FMath::Clamp(.34 - FacingEye, 0., 1.);
			}
			// Whoever is shooting is looked at from further off than whoever is buying noodles. (Only the full bodies can use cover well.)
			static const bool bPriorFightRigs = FParse::Param(FCommandLine::Get(), TEXT("PriorFightRigs"));
			if (!bPriorFightRigs && Person->IsFighting() && !Person->IsDead()) { Priority *= .30; }
			Nearby.Add({Person, DistSq, Person->InFocus() ? -1.0 : Priority, bScreened});
		}
	};
	for (AActor* Actor : People) { Consider(Cast<ASpaceNpc>(Actor), false); }
	for (ASpaceNpc* Resident : StreamedInteriorNpcs) { Consider(Resident, true); }
	Nearby.Sort([](const FNearby& A, const FNearby& B) { return A.Priority < B.Priority; });

	// Keep close faces and hands at full detail. At street scale an animated
	// single-skinned figure carries the same role without running a separate
	// rig, hair, cloth and shadow pipeline for each person in a distant crowd.
	int32 Changes = 0;
	int32 Pending = 0;
	static const bool bPriorBehindEye = FParse::Param(FCommandLine::Get(), TEXT("PriorBehindEye"));
	int32 Unseen = 0, UnseenFull = 0, Shown = 0, ShownFull = 0;
	// In the picture or near its edge: they themself, or the shadow they throw into it.
	static TWeakObjectPtr<ADirectionalLight> SunLight;
	static double SunLooked = -10.;
	if (!SunLight.IsValid() && FMath::Abs(Now-SunLooked) > 2.) { SunLooked = Now; if (TActorIterator<ADirectionalLight> It(GetWorld()); It) { SunLight = *It; } }
	const FVector ToSun = SunLight.IsValid() ? -SunLight->GetActorForwardVector() : FVector::ZeroVector;
	const double EdgeRad = FMath::DegreesToRadians(FMath::Min(PC->PlayerCameraManager->GetFOVAngle()*.5+16., 88.));
	const auto InPicture = [&](const ASpaceNpc& Who)
	{
		const FVector Feet = Who.FloorPoint(), Up = Who.GetActorUpVector();
		const auto Shows = [&](const FVector& At, const double Wide)
		{
			const FVector Ray = At-Eye;
			const double Far = Ray.Size();
			return Far < Wide*1.2 || FMath::Acos(FMath::Clamp(Ray.Dot(Forward)/Far, -1., 1.)) < EdgeRad+FMath::Asin(FMath::Min(1., Wide/Far));
		};
		if (Shows(Feet+Up*90., 105.)) { return true; }
		const double High = ToSun.Dot(Up);
		if (High < .06) { return false; }
		const FVector Along = (Up*High-ToSun)*(1./High); // (how far a shadow reaches for each centimetre of height)
		return Shows(Feet+Along*60., 60.) || Shows(Feet+Along*130., 60.) || Shows(Feet+Along*180., 60.);
	};
	static double PeopleTold = 0.;
	const bool bTell = SpaceNearPeople::Wanted() && FMath::Abs(Now-PeopleTold) > 1.;
	if (bTell) { PeopleTold = Now; }
	for (int32 Rank = 0; Rank < Nearby.Num(); ++Rank)
	{
		ASpaceNpc* Person = Nearby[Rank].Person;
		if (bTell && Nearby[Rank].DistSq < FMath::Square(3000.*Lens)) { SpaceNearPeople::Log(*Person, FMath::Sqrt(Nearby[Rank].DistSq), Rank, InPicture(*Person), PC->PlayerCameraManager->GetFOVAngle()); }
		const double Distance = FMath::Sqrt(Nearby[Rank].DistSq);
		const bool bPortrait = Person->HasAppearance() && !Person->HasDistantBody();
		const bool bSocial = Person->InStreetTalk() && !Nearby[Rank].bBehindWall;
		const double KeepRadius = bStreet && !Person->IsFighting() && !bSocial
			? (bPortrait ? 765. : 620.) * FMath::Min(Lens, 1.8) : 1250.;
		bool bDistant = Nearby[Rank].Priority > FMath::Square(PortraitRange.FullRadius(Rank))
			|| (Rank >= PortraitBudget && Distance > KeepRadius && !Person->InFocus());
		// Stage near rigs in the background. While packages are in flight,
		// preserve the same moving resident, route, collision and dialogue.
		// A promotion only happens when the new components can be installed.
		if (!Person->HasAppearance() || Person->HasDistantBody())
		{
			if (!bDistant || (Distance < PortraitRange.PrepareRadius() && Rank < PortraitBudget + 2))
			{
				const bool bReady = Person->ReadyForCloseup(Pending < 5 || Person->InFocus());
				if (!bReady) { ++Pending; bDistant = true; }
			}
			else if (Distance > PortraitRange.PrepareRadius()+700. || Rank >= PortraitBudget + 6) { Person->DropCloseupRequest(); }
		}
		if (!bDistant && !bPortrait && !PortraitRange.SlotFree(GFrameCounter,LastResidentRigFrame,Distance,Person->InFocus(),Changes))
		{
			bDistant=true;
		}
		// (In the picture it takes a moment: SpaceChangeOver.h.)
		if (Changes < 4 && (!Person->HasAppearance() || Person->HasDistantBody() != bDistant)
			&& (!bDistant || !bPortrait || !InPicture(*Person) || SpaceChangeOver::Covered(*Person, Person->WardrobeRegion())))
		{
			const double Before = bProfile ? FPlatformTime::Seconds() : 0.;
			const auto Kept = !bDistant && Person->HasAppearance() && InPicture(*Person) ? SpaceChangeOver::Keep(*Person) : SpaceChangeOver::FKept();
			if (Person->HasAppearance()) { Person->ReleaseAppearance(true); }
			const double Released = bProfile ? FPlatformTime::Seconds() : 0.;
			Person->BuildAppearance(bDistant);
			SpaceChangeOver::Dissolve(*Person, Kept);
			if (!bDistant) { LastResidentRigFrame = GFrameCounter; }
			if (bProfile && !bDistant)
			{
				UE_LOG(LogTemp, Display, TEXT("[resident-spawn] %s %s %.1fm rank=%d release=%.2f build=%.2fms ring=%.1fm people=%d"),
					*SiteKeyName, *Person->Trade(), Distance * .01, Rank, (Released - Before) * 1000.,
					(FPlatformTime::Seconds() - Released) * 1000., PortraitRange.FullRadius(Rank)*.01, ResidentCount);
			}
			Changes += bDistant ? 1 : 4;
		}
		if (Person->HasAppearance())
		{
			// (Those behind the eye used to be posed in full in every frame, clothes and skin and all.)
			const bool bUnseen = !bPriorBehindEye && Distance > 170. && !Person->InFocus() && !Person->IsFighting() && !Person->IsFleeing()
				&& (Nearby[Rank].bBehindWall || !InPicture(*Person));
			Person->SetAppearanceDetail(Distance, Nearby[Rank].bBehindWall, bUnseen);
			Unseen += bUnseen; UnseenFull += bUnseen && !Person->HasDistantBody(); Shown += !bUnseen; ShownFull += !bUnseen && !Person->HasDistantBody();
		}
	}
	if (SpaceNearPeople::Parts() && ShownFull > 0)
	{
		TArray<ASpaceNpc*> Full;
		for (const FNearby& Each : Nearby) { if (Each.Person->HasAppearance() && !Each.Person->HasDistantBody()) { Full.Add(Each.Person); } }
		SpaceNearPeople::Weigh(Full, Now);
	}
	static const bool bCounts = FParse::Param(FCommandLine::Get(), TEXT("CarryDay"));
	static double Counted = 0.;
	if (bCounts && Nearby.Num() > 4 && FMath::Abs(Now-Counted) > 10.) { Counted = Now; UE_LOG(LogTemp, Display, TEXT("[posed] in the picture %d (%d in full), out of it %d (%d in full)"), Shown, ShownFull, Unseen, UnseenFull); }
	// Keep the delayed render/RHI cost separate from game-thread assembly.
	if (bProfile && GFrameCounter >= LastResidentRigFrame && GFrameCounter - LastResidentRigFrame <= 8)
	{
		UE_LOG(LogTemp, Display, TEXT("[resident-spawn] %s +%d changes=%d pending=%d visibility=%.2f dt=%.2f game=%.2f render=%.2f rhi=%.2f gpu=%.2f"),
			*SiteKeyName, int32(GFrameCounter - LastResidentRigFrame), Changes, Pending,
			(FPlatformTime::Seconds() - Start) * 1000., GetWorld()->GetDeltaSeconds() * 1000.,
			FPlatformTime::ToMilliseconds(GGameThreadTime), FPlatformTime::ToMilliseconds(GRenderThreadTime),
			FPlatformTime::ToMilliseconds(GRHIThreadTime), FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
	}
}

void ASpaceSite::TickLivingWorldDirector(const float DeltaSeconds)
{
	UpdateResidentVisibility();
	if (!bManualTimeOfDayOverride)
	{
		if (const UWorld* WorldPtr = GetWorld())
		{
			if (const ASpaceGameMode* GameModePtr = WorldPtr->GetAuthGameMode<ASpaceGameMode>())
			{
				const double GameHour = 8.0 + GameModePtr->Books().Now() / FSpaceEconomy::DaySeconds * 24.0;
				SiteTimeOfDayHours = FSpaceNpcDailySchedule::NormalizeTimeOfDayHours(GameHour);
			}
		}
	}

	ConversationDirector.Tick(DeltaSeconds);
	ConversationRefreshAccum += DeltaSeconds;
	if (ConversationRefreshAccum >= 0.5f)
	{
		ConversationRefreshAccum = 0.0f;
		if (QuarterWalks) { QuarterWalks->UpdateVisitors(*this); }
		if (QuarterPatrons) { QuarterPatrons->Update(*this); }
		if (!LandingPads.IsEmpty() || QuarterPatrons) { if (!CarryYards) { CarryYards = MakeShared<FSpaceCarryYards>(); } CarryYards->Update(*this); }
		if (PeopleSeed != 0u || QuarterPatrons) { if (!Townsfolk) { Townsfolk = MakeShared<FSpaceTownsfolk>(); } Townsfolk->Update(*this); }
		RefreshNpcConversationClusters();
		RefreshNearFaceLodBudget();
	}
}

void ASpaceSite::RegisterPlanetClearings(APlanetActor* InPlanet)
{
	ClearPlanetClearings();
	if (!InPlanet || (ClearFootprints.IsEmpty() && !bHasCityInteriorManifest))
	{
		return;
	}
	ClearedPlanet = InPlanet;
	const FTransform SiteWorld = GetActorTransform();
	PlanetClearingIds.Reserve(ClearFootprints.Num() + (bHasCityInteriorManifest ? CityInteriorManifest.FullShellCount + 1 : 1));
	double MinClearingZCm = 0.0;
	for (const FFootprintClearing& Entry : ClearFootprints)
	{
		FTransform RelFrame = Entry.RelTransform;
		FBox RelBoxCm = Entry.BoxCm;
		// PlanetActor::HideIn tests |In.Z| < 6000 cm around Clearing.Frame's origin Z.
		// Tall city clear_boxes (e.g. Meridian cb[0] maxZ=640m -> centerZ=+310m, cb[98] centerZ=+142m)
		// would otherwise sit >60 m above the ground surface and fail to clear ground grass!
		// Anchor the clearing frame Z to the actual terrace/ground elevation while preserving BoxCm bounds.
		const FVector OrigLocCm = RelFrame.GetLocation();
		double TargetGroundZCm = OrigLocCm.Z;
		if (bHasTerraceField)
		{
			double TerraceHM = 0.0;
			double TerraceMaskW = 0.0;
			if (SampleTerraceLocalZM(OrigLocCm, TerraceHM, TerraceMaskW) && TerraceMaskW > 0.05)
			{
				TargetGroundZCm = TerraceHM * 100.0;
			}
		}
		else if (FMath::Abs(OrigLocCm.Z) > 3500.0)
		{
			const double BoxMinWorldZCm = OrigLocCm.Z + RelBoxCm.Min.Z;
			const double BoxMaxWorldZCm = OrigLocCm.Z + RelBoxCm.Max.Z;
			TargetGroundZCm = (BoxMinWorldZCm <= 0.0 && BoxMaxWorldZCm >= 0.0)
				? 0.0
				: FMath::Clamp(BoxMinWorldZCm + 600.0, BoxMinWorldZCm, BoxMaxWorldZCm);
		}
		if (FMath::Abs(TargetGroundZCm - OrigLocCm.Z) > 1.0)
		{
			const double ShiftZCm = OrigLocCm.Z - TargetGroundZCm;
			RelFrame.SetLocation(FVector(OrigLocCm.X, OrigLocCm.Y, TargetGroundZCm));
			RelBoxCm.Min.Z += ShiftZCm;
			RelBoxCm.Max.Z += ShiftZCm;
		}
		const FTransform WorldFrame = RelFrame * SiteWorld;
		PlanetClearingIds.Add(InPlanet->AddClearing(WorldFrame, RelBoxCm, Entry.bTreesAndRocksOnly));
		MinClearingZCm = FMath::Min(MinClearingZCm, RelFrame.GetLocation().Z + RelBoxCm.Min.Z);
	}
	// Guarantee EVERY enterable full-shell city building has an oriented foliage clearing with a clean +2.0 m
	// exclusion margin around its room envelope (plus PlanetActor's +4.2 m tree canopy buffer) so outdoor trees
	// and branches NEVER clip through Port Meridian / Mos Karran interior walls or ceilings!
	int32 InteriorBuildingClearings = 0;
	if (bHasCityInteriorManifest)
	{
		constexpr double BuildingPadCm = 200.0;
		for (const FSpaceCityBuildingInterior& Bldg : CityInteriorManifest.Buildings)
		{
			if (!Bldg.bFullShell && Bldg.Rooms.IsEmpty())
			{
				continue;
			}
			FBox LocalUnionM(ForceInit);
			for (const FSpaceCityInteriorRoom& Rm : Bldg.Rooms)
			{
				if (Rm.LocalBoundsM.IsValid)
				{
					LocalUnionM += Rm.LocalBoundsM;
				}
			}
			FVector CenterSiteM = Bldg.WorldCenterM;
			FVector HalfCm(600.0, 600.0, 900.0);
			if (LocalUnionM.IsValid)
			{
				CenterSiteM = Bldg.BuildingLocalToSiteM(LocalUnionM.GetCenter());
				const FVector ExtentM = LocalUnionM.GetExtent();
				HalfCm = FVector(
					ExtentM.X * 100.0 + BuildingPadCm,
					ExtentM.Y * 100.0 + BuildingPadCm,
					FMath::Max(ExtentM.Z * 100.0 + 600.0, 1200.0));
			}
			else if (Bldg.FootprintM.X > 0.5 && Bldg.FootprintM.Y > 0.5)
			{
				HalfCm = FVector(
					0.5 * Bldg.FootprintM.X * 100.0 + BuildingPadCm,
					0.5 * Bldg.FootprintM.Y * 100.0 + BuildingPadCm,
					FMath::Max(0.5 * Bldg.FootprintM.Z * 100.0 + 600.0, 1200.0));
			}
			const double BldgYawRad = FMath::DegreesToRadians(Bldg.YawDeg);
			const FVector AxisXLocal = SiteLocalDirection(FVector(FMath::Cos(BldgYawRad), FMath::Sin(BldgYawRad), 0.0), bIsModularV2);
			const double BoxYawDeg = FMath::RadiansToDegrees(FMath::Atan2(AxisXLocal.Y, AxisXLocal.X));
			const FVector CenterCm = SiteLocalCm(CenterSiteM, bIsModularV2);
			const FTransform BldgRelFrame(FRotator(0.0, BoxYawDeg, 0.0), CenterCm, FVector::OneVector);
			const FTransform WorldFrame = BldgRelFrame * SiteWorld;
			PlanetClearingIds.Add(InPlanet->AddClearing(WorldFrame, FBox(-HalfCm, HalfCm), false));
			++InteriorBuildingClearings;
		}
	}
	// Open-pit excavation mines descend tens to hundreds of metres below the rim; keep ONLY actual
	// carved quarry/mine bowls free of trees, boulders, and grass — NEVER wipe a giant square over
	// highland military citadels whose viaduct piers extend deep underground!
	if (bIsOpenPitMine && MinClearingZCm < -3000.0)
	{
		const double PitHalfCm = MinClearingZCm < -8000.0 ? 14800.0 : 6200.0;
		const FBox PitBox(FVector(-PitHalfCm, -PitHalfCm, MinClearingZCm - 3000.0), FVector(PitHalfCm, PitHalfCm, 1200.0));
		PlanetClearingIds.Add(InPlanet->AddClearing(SiteWorld, PitBox, false));
	}
	UE_LOG(LogTemp, Display, TEXT("[site] registered %d per-footprint foliage clearings on planet (%d enterable city shells +2.0m)"),
		PlanetClearingIds.Num(), InteriorBuildingClearings);

	if (bHasTerraceField)
	{
		ApplyTerraceFieldToPlanet(InPlanet);
		// NEXT tiles already carry retaining skirts, pad trusses and bridge piers.
		if (!bBuiltAdaptiveFoundations && SiteKeyName != TEXT("meridian_next_v2"))
		{
			bBuiltAdaptiveFoundations = true;
			BuildTerrainAdaptiveFoundations(InPlanet);
			BuildAdaptiveRampAndPadSupports(InPlanet);
			UE_LOG(LogTemp, Display,
				TEXT("[site] terraced city foundations: %d skirts, %d ramp/pad support pylons"),
				AutoFoundationSkirtsSpawned, AutoSupportPylonsSpawned);
		}
	}
}

void ASpaceSite::ClearPlanetClearings()
{
	if (APlanetActor* Planet = ClearedPlanet.Get())
	{
		for (const int32 Id : PlanetClearingIds)
		{
			Planet->RemoveClearing(Id);
		}
	}
	PlanetClearingIds.Reset();
	ClearedPlanet.Reset();
}

namespace SpaceSiteAdaptiveDetail
{
	bool IsExistingFoundationOrSupportPiece(const FString& Name)
	{
		return Name.Contains(TEXT("foundation_skirt"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("battered_plinth_skirt"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("truss_support_pylon"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("ramp_support_bent"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("viaduct_pier"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("pier_bent_tie"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("retaining_embankment"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("cliff_retaining"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("terrace_foundation"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("pit_retaining"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("warren_truss"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("diag_blast_brace"), ESearchCase::IgnoreCase);
	}

	bool IsAdaptiveRampOrStairPiece(const FString& Name)
	{
		if (Name.Contains(TEXT("interior_"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("_int_"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("stairwell"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("ladder"), ESearchCase::IgnoreCase))
		{
			return false;
		}
		return Name.Contains(TEXT("gw_access_ramp"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("ramp"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("grand_stairs"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("onramp"), ESearchCase::IgnoreCase);
	}

	bool IsAdaptivePadOrCarrierPiece(const FString& Name)
	{
		if (Name.Contains(TEXT("blast_wall"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("barricade"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("terminal"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("bollard"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("strobe"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("light"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("lamp"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("sign"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("cart"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("gantry"), ESearchCase::IgnoreCase))
		{
			return false;
		}
		return Name.Contains(TEXT("carrier_arm"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("carrier_deck"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("carrier_prow"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("starport_pad"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("capital_pad"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("quarry_cantilever_pad"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("cargo_pad_apron"), ESearchCase::IgnoreCase);
	}

	bool IsAdaptiveWalkwayOrBridgePiece(const FString& Name)
	{
		if (Name.Contains(TEXT("railing"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("bollard"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("lamp"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("light"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("sign"), ESearchCase::IgnoreCase))
		{
			return false;
		}
		return Name.Contains(TEXT("gw_metal_walkway"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("gw_industrial_deckway"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("gw_frontier_boardwalk"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("footbridge"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("skybridge"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("skyvault_bridge"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("conveyor_bridge"), ESearchCase::IgnoreCase);
	}

	bool IsNonGroundOrPropSkipForSkirt(const FString& Name)
	{
		return Name.Contains(TEXT("roof"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("dome"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("awning"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("canopy"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("tarp"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("parapet"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("balcony"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("railing"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("sign"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("banner"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("flag"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("antenna"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("dish"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("mast"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("radar"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("lamp"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("light"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("bollard"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("crate"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("barrel"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("drum"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("chair"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("table"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("bench"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("sofa"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("desk"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("console"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("screen"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("terminal"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("pipe"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("cable"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("hose"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("vent"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("duct"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("planter"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("tree"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("bush"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("rock"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("rubble"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("debris"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("cart"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("pallet"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("strobe"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("chimney"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("smokestack"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("flare"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("turret"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("railgun"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("barbette"), ESearchCase::IgnoreCase)
			|| Name.Contains(TEXT("catwalk"), ESearchCase::IgnoreCase);
	}

	planet::TerrainModel::SitePadPatch MakePatchFromLocalBox(
		const FVector& LocalCenterCm,
		const double LocalYawDeg,
		const double HalfXM,
		const double HalfYM,
		const double FloorRelM,
		const double BlendM,
		const bool bCutGuard)
	{
		// Exact mapping between UE site-actor local (X=north, Y=east, Z=up) and TerrainModel (east, north):
		// Patch local +X rotated by LocalYawDeg in Actor XY is (cos, sin) -> (dirE = sin, dirN = cos) in (east, north).
		const double YawRad = FMath::DegreesToRadians(LocalYawDeg);
		planet::TerrainModel::SitePadPatch Patch;
		Patch.centerEastM = LocalCenterCm.Y * 0.01;
		Patch.centerNorthM = LocalCenterCm.X * 0.01;
		Patch.halfX = FMath::Max(HalfXM, 1.0);
		Patch.halfY = FMath::Max(HalfYM, 1.0);
		Patch.cosYaw = FMath::Sin(YawRad);
		Patch.sinYaw = FMath::Cos(YawRad);
		Patch.floorRelM = FloorRelM;
		Patch.blendM = FMath::Max(BlendM, 2.0);
		Patch.bInteriorCutGuard = bCutGuard;
		return Patch;
	}

	double EvaluateAmphitheaterCurveYM(const double JsonXM, const bool bIsGlacial)
	{
		if (bIsGlacial)
		{
			// Mirrors Tools/sites/city_gen/build_vesper_frostveil_city.py::fjord_curve_y(x)
			const double U = JsonXM / 240.0;
			const double U2 = U * U;
			const double Bowl = (51.98 * U2) / (1.0 + 0.13 * U2);
			return Bowl + 12.0 * FMath::Sin(JsonXM / 55.0);
		}
		// Mirrors Tools/sites/city_gen/build_cinder_obsidian_city.py::caldera_curve_y(x)
		const double U = JsonXM / 235.0;
		const double U2 = U * U;
		const double Bowl = (58.0 * U2) / (1.0 + 0.14 * U2);
		return Bowl - 14.0 * FMath::Sin(JsonXM / 62.0);
	}

	double EvaluateAmphitheaterCurveYawDeg(const double JsonXM, const bool bIsGlacial)
	{
		double DyDx = 0.0;
		if (bIsGlacial)
		{
			const double U = JsonXM / 240.0;
			const double U2 = U * U;
			const double Denom = 1.0 + 0.13 * U2;
			DyDx = (51.98 * 2.0 * U / 240.0) / (Denom * Denom) + (12.0 / 55.0) * FMath::Cos(JsonXM / 55.0);
		}
		else
		{
			const double U = JsonXM / 235.0;
			const double U2 = U * U;
			const double Denom = 1.0 + 0.14 * U2;
			DyDx = (58.0 * 2.0 * U / 235.0) / (Denom * Denom) - (14.0 / 62.0) * FMath::Cos(JsonXM / 62.0);
		}
		return FMath::RadiansToDegrees(FMath::Atan(DyDx));
	}

	bool SynthesizeAmphitheaterTerraceField(
		const TSharedPtr<FJsonObject>& Report,
		const bool bModularV2,
		planet::TerrainModel::SiteTerraceField& OutField,
		TArray<planet::TerrainModel::SitePadPatch>& OutPadPatches)
	{
		if (!Report.IsValid())
		{
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* TiersArr = nullptr;
		bool bIsGlacial = false;
		if (Report->TryGetArrayField(TEXT("volcanic_terraces"), TiersArr) && TiersArr && !TiersArr->IsEmpty())
		{
			bIsGlacial = false;
		}
		else if (Report->TryGetArrayField(TEXT("glacial_terraces"), TiersArr) && TiersArr && !TiersArr->IsEmpty())
		{
			bIsGlacial = true;
		}
		else
		{
			return false;
		}

		double Tier1Z = 0.0;
		double Tier2Z = bIsGlacial ? 18.0 : 16.0;
		double Tier3Z = bIsGlacial ? 38.0 : 34.0;
		double Scarp1Y0 = bIsGlacial ? -46.0 : -44.0;
		double Scarp1Y1 = bIsGlacial ? -20.0 : -22.0;
		double Scarp2Y0 = bIsGlacial ? 186.0 : 188.0;
		double Scarp2Y1 = bIsGlacial ? 214.0 : 212.0;
		double Tier3BackY = 468.0;

		for (const TSharedPtr<FJsonValue>& TierVal : *TiersArr)
		{
			const TSharedPtr<FJsonObject> TObj = TierVal.IsValid() ? TierVal->AsObject() : nullptr;
			if (!TObj.IsValid())
			{
				continue;
			}
			int32 TierIdx = 0;
			double TierZ = 0.0;
			if (!TObj->TryGetNumberField(TEXT("tier"), TierIdx) || !TObj->TryGetNumberField(TEXT("z_m"), TierZ))
			{
				continue;
			}
			const TArray<TSharedPtr<FJsonValue>>* YRange = nullptr;
			const bool bHasYRange = TObj->TryGetArrayField(TEXT("y_range_m"), YRange) && YRange && YRange->Num() >= 2;
			if (TierIdx == 1)
			{
				Tier1Z = TierZ;
				if (bHasYRange) { Scarp1Y0 = (*YRange)[1]->AsNumber(); }
			}
			else if (TierIdx == 2)
			{
				Tier2Z = TierZ;
				if (bHasYRange)
				{
					Scarp1Y1 = (*YRange)[0]->AsNumber();
					Scarp2Y0 = (*YRange)[1]->AsNumber();
				}
			}
			else if (TierIdx == 3)
			{
				Tier3Z = TierZ;
				if (bHasYRange)
				{
					Scarp2Y1 = (*YRange)[0]->AsNumber();
					Tier3BackY = FMath::Max((*YRange)[1]->AsNumber() + 26.0, 468.0);
				}
			}
		}

		auto SmoothStep = [](const double E0, const double E1, const double V) -> double
		{
			const double T = FMath::Clamp((V - E0) / FMath::Max(1.0e-6, E1 - E0), 0.0, 1.0);
			return T * T * (3.0 - 2.0 * T);
		};

		constexpr double GridResM = 16.0;
		constexpr double HalfExtentM = 768.0;
		constexpr int32 JsonGridW = 97;
		constexpr int32 JsonGridH = 97;
		constexpr double OriginXM = -HalfExtentM;
		constexpr double OriginYM = -HalfExtentM;

		OutField.gridW = JsonGridH;
		OutField.gridH = JsonGridW;
		OutField.gridResM = GridResM;
		OutField.originEastM = bModularV2
			? -(OriginYM + static_cast<double>(JsonGridH - 1) * GridResM)
			: OriginYM;
		OutField.originNorthM = OriginXM;
		OutField.innerRadiusM = 620.0;
		OutField.blendM = 240.0;
		OutField.datumZM = Tier1Z;
		OutField.heightsM.assign(static_cast<size_t>(JsonGridW * JsonGridH), static_cast<float>(Tier1Z));
		OutField.weights.assign(static_cast<size_t>(JsonGridW * JsonGridH), static_cast<uint8_t>(255u));

		for (int32 iy = 0; iy < JsonGridH; ++iy)
		{
			const double JsonYM = OriginYM + static_cast<double>(iy) * GridResM;
			const int32 ColE = bModularV2 ? (JsonGridH - 1 - iy) : iy;
			for (int32 ix = 0; ix < JsonGridW; ++ix)
			{
				const double JsonXM = OriginXM + static_cast<double>(ix) * GridResM;
				const int32 RowN = ix;
				const double YRel = JsonYM - EvaluateAmphitheaterCurveYM(JsonXM, bIsGlacial);

				double H = Tier1Z;
				if (YRel <= Scarp1Y0)
				{
					H = Tier1Z;
				}
				else if (YRel < Scarp1Y1)
				{
					H = Tier1Z + (Tier2Z - Tier1Z) * SmoothStep(Scarp1Y0, Scarp1Y1, YRel);
				}
				else if (YRel <= Scarp2Y0)
				{
					H = Tier2Z;
				}
				else if (YRel < Scarp2Y1)
				{
					H = Tier2Z + (Tier3Z - Tier2Z) * SmoothStep(Scarp2Y0, Scarp2Y1, YRel);
				}
				else if (YRel <= Tier3BackY)
				{
					H = Tier3Z;
				}
				else
				{
					// Gently ease down behind the Tier-3 back heat/windbreak wall toward natural planetary rim.
					H = Tier3Z * (1.0 - SmoothStep(Tier3BackY, Tier3BackY + 180.0, YRel));
				}

				// Smooth radial mask fading out beyond the 580 m amphitheater core so terrain blends cleanly.
				const double RadialM = FMath::Sqrt(JsonXM * JsonXM + (JsonYM - 120.0) * (JsonYM - 120.0));
				const double Mask01 = 1.0 - SmoothStep(580.0, 740.0, RadialM);
				const size_t Idx = static_cast<size_t>(RowN * OutField.gridW + ColE);
				OutField.heightsM[Idx] = static_cast<float>(H);
				OutField.weights[Idx] = static_cast<uint8_t>(FMath::Clamp(FMath::RoundToInt(Mask01 * 255.0), 0, 255));
			}
		}

		// Overlay flat starport pad plateaus on Tier 3 so every pad sits dead-level.
		const TArray<TSharedPtr<FJsonValue>>* PadsArr = nullptr;
		if (Report->TryGetArrayField(TEXT("pads"), PadsArr) && PadsArr)
		{
			for (const TSharedPtr<FJsonValue>& PVal : *PadsArr)
			{
				const TSharedPtr<FJsonObject> PObj = PVal.IsValid() ? PVal->AsObject() : nullptr;
				const TArray<TSharedPtr<FJsonValue>>* CentreArr = nullptr;
				if (!PObj.IsValid() || !PObj->TryGetArrayField(TEXT("centre"), CentreArr) || !CentreArr || CentreArr->Num() < 3)
				{
					continue;
				}
				const double Px = (*CentreArr)[0]->AsNumber();
				const double Py = (*CentreArr)[1]->AsNumber();
				const double Pz = (*CentreArr)[2]->AsNumber();
				double HalfM = 24.0;
				const TArray<TSharedPtr<FJsonValue>>* SzArr = nullptr;
				if (PObj->TryGetArrayField(TEXT("size_m"), SzArr) && SzArr && !SzArr->IsEmpty())
				{
					HalfM = FMath::Max((*SzArr)[0]->AsNumber() * 0.5, 12.0);
				}
				const FVector LocalCm = ASpaceSite::SiteLocalCm(FVector(Px, Py, Pz), bModularV2);
				OutPadPatches.Add(MakePatchFromLocalBox(LocalCm, 0.0, HalfM + 3.0, HalfM + 3.0, Pz - Tier1Z, 20.0, true));
			}
		}
		return true;
	}

	bool ParseTerraceFieldObject(
		const TSharedPtr<FJsonObject>& Report,
		const bool bModularV2,
		planet::TerrainModel::SiteTerraceField& OutField,
		TArray<planet::TerrainModel::SitePadPatch>& OutPadPatches,
		planet::TerrainModel::SiteTerraceField* OutInteriorDeltaZField = nullptr,
		bool* OutHasInteriorDeltaZ = nullptr)
	{
		OutField = planet::TerrainModel::SiteTerraceField{};
		OutPadPatches.Reset();
		if (OutInteriorDeltaZField)
		{
			*OutInteriorDeltaZField = planet::TerrainModel::SiteTerraceField{};
		}
		if (OutHasInteriorDeltaZ)
		{
			*OutHasInteriorDeltaZ = false;
		}
		if (!Report.IsValid())
		{
			return false;
		}

		const TSharedPtr<FJsonObject>* TfObjPtr = nullptr;
		if (!Report->TryGetObjectField(TEXT("terrace_field"), TfObjPtr) || !TfObjPtr || !TfObjPtr->IsValid())
		{
			return SynthesizeAmphitheaterTerraceField(Report, bModularV2, OutField, OutPadPatches);
		}
		const TSharedPtr<FJsonObject>& TfObj = *TfObjPtr;

		double GridResM = 20.0;
		TfObj->TryGetNumberField(TEXT("grid_res_m"), GridResM);
		if (GridResM <= 0.1)
		{
			return false;
		}

		double HalfExtentM = 500.0;
		TfObj->TryGetNumberField(TEXT("half_extent_m"), HalfExtentM);
		double HalfExtentXM = HalfExtentM;
		double HalfExtentYM = HalfExtentM;
		TfObj->TryGetNumberField(TEXT("half_extent_x_m"), HalfExtentXM);
		TfObj->TryGetNumberField(TEXT("half_extent_y_m"), HalfExtentYM);

		double OriginXM = -HalfExtentXM;
		double OriginYM = -HalfExtentYM;
		TfObj->TryGetNumberField(TEXT("origin_x_m"), OriginXM);
		TfObj->TryGetNumberField(TEXT("origin_y_m"), OriginYM);

		int32 JsonGridW = 0;
		int32 JsonGridH = 0;
		if (!TfObj->TryGetNumberField(TEXT("grid_w"), JsonGridW))
		{
			JsonGridW = FMath::RoundToInt((2.0 * HalfExtentXM) / GridResM) + 1;
		}
		if (!TfObj->TryGetNumberField(TEXT("grid_h"), JsonGridH))
		{
			JsonGridH = FMath::RoundToInt((2.0 * HalfExtentYM) / GridResM) + 1;
		}
		if (JsonGridW < 2 || JsonGridH < 2)
		{
			return false;
		}

		const TArray<TSharedPtr<FJsonValue>>* HeightsArr = nullptr;
		if (!TfObj->TryGetArrayField(TEXT("heights_m"), HeightsArr) || !HeightsArr)
		{
			return false;
		}
		const int32 ExpectedCount = JsonGridW * JsonGridH;
		if (HeightsArr->Num() < ExpectedCount)
		{
			return false;
		}

		double InnerRadiusM = FMath::Max(HalfExtentXM, HalfExtentYM);
		TfObj->TryGetNumberField(TEXT("inner_radius_m"), InnerRadiusM);
		double BlendM = 320.0;
		TfObj->TryGetNumberField(TEXT("blend_m"), BlendM);
		double DatumZM = 0.0;
		TfObj->TryGetNumberField(TEXT("datum_z_m"), DatumZM);

		// Convert JSON (ix along jsonX, iy along jsonY) to PlanetTerrain tangent (colE along east, rowN along north):
		// For modular v2: north = +jsonX, east = -jsonY. For legacy: north = +jsonX, east = +jsonY.
		OutField.gridW = JsonGridH;
		OutField.gridH = JsonGridW;
		OutField.gridResM = GridResM;
		OutField.originEastM = bModularV2
			? -(OriginYM + static_cast<double>(JsonGridH - 1) * GridResM)
			: OriginYM;
		OutField.originNorthM = OriginXM;
		OutField.innerRadiusM = InnerRadiusM;
		OutField.blendM = FMath::Max(BlendM, 10.0);
		OutField.datumZM = DatumZM;
		OutField.heightsM.assign(static_cast<size_t>(ExpectedCount), 0.0f);

		for (int32 iy = 0; iy < JsonGridH; ++iy)
		{
			const int32 ColE = bModularV2 ? (JsonGridH - 1 - iy) : iy;
			const int32 SrcRow = iy * JsonGridW;
			for (int32 ix = 0; ix < JsonGridW; ++ix)
			{
				const int32 RowN = ix;
				const double Val = (*HeightsArr)[SrcRow + ix].IsValid() ? (*HeightsArr)[SrcRow + ix]->AsNumber() : 0.0;
				OutField.heightsM[static_cast<size_t>(RowN * OutField.gridW + ColE)] = static_cast<float>(Val);
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* WeightsArr = nullptr;
		if (TfObj->TryGetArrayField(TEXT("weights"), WeightsArr) && WeightsArr && WeightsArr->Num() >= ExpectedCount)
		{
			double MaxW = 0.0;
			for (int32 i = 0; i < ExpectedCount; ++i)
			{
				if ((*WeightsArr)[i].IsValid())
				{
					MaxW = FMath::Max(MaxW, (*WeightsArr)[i]->AsNumber());
				}
			}
			const double ScaleToByte = (MaxW <= 1.001) ? 255.0 : 1.0;
			OutField.weights.assign(static_cast<size_t>(ExpectedCount), static_cast<uint8_t>(255u));
			for (int32 iy = 0; iy < JsonGridH; ++iy)
			{
				const int32 ColE = bModularV2 ? (JsonGridH - 1 - iy) : iy;
				const int32 SrcRow = iy * JsonGridW;
				for (int32 ix = 0; ix < JsonGridW; ++ix)
				{
					const int32 RowN = ix;
					const double RawW = (*WeightsArr)[SrcRow + ix].IsValid() ? (*WeightsArr)[SrcRow + ix]->AsNumber() : 0.0;
					const int32 ByteW = FMath::Clamp(FMath::RoundToInt(RawW * ScaleToByte), 0, 255);
					OutField.weights[static_cast<size_t>(RowN * OutField.gridW + ColE)] = static_cast<uint8_t>(ByteW);
				}
			}
		}

		// Optional per-cell interior delta-Z grid (in JSON X/Y space) for 100% sidecar interior Z alignment.
		if (OutInteriorDeltaZField && OutHasInteriorDeltaZ)
		{
			const TArray<TSharedPtr<FJsonValue>>* DeltaArr = nullptr;
			if (TfObj->TryGetArrayField(TEXT("interior_delta_z_m"), DeltaArr) && DeltaArr && DeltaArr->Num() >= ExpectedCount)
			{
				bool bAnyNonZero = false;
				OutInteriorDeltaZField->gridW = JsonGridW;
				OutInteriorDeltaZField->gridH = JsonGridH;
				OutInteriorDeltaZField->originEastM = OriginXM;
				OutInteriorDeltaZField->originNorthM = OriginYM;
				OutInteriorDeltaZField->gridResM = GridResM;
				OutInteriorDeltaZField->innerRadiusM = 1.0e9;
				OutInteriorDeltaZField->blendM = 1.0e6;
				OutInteriorDeltaZField->datumZM = 0.0;
				OutInteriorDeltaZField->heightsM.assign(static_cast<size_t>(ExpectedCount), 0.0f);
				for (int32 i = 0; i < ExpectedCount; ++i)
				{
					const double DzVal = (*DeltaArr)[i].IsValid() ? (*DeltaArr)[i]->AsNumber() : 0.0;
					if (FMath::Abs(DzVal) > 1.0e-3)
					{
						bAnyNonZero = true;
					}
					OutInteriorDeltaZField->heightsM[static_cast<size_t>(i)] = static_cast<float>(DzVal);
				}
				*OutHasInteriorDeltaZ = bAnyNonZero;
			}
		}

		// Flat landing-pad plateaus overlaid onto the terraced city field for <= 0.01 m pad flatness & cut-guard.
		const TArray<TSharedPtr<FJsonValue>>* PlateausArr = nullptr;
		if (TfObj->TryGetArrayField(TEXT("pad_plateaus"), PlateausArr) && PlateausArr)
		{
			for (const TSharedPtr<FJsonValue>& PVal : *PlateausArr)
			{
				const TSharedPtr<FJsonObject> PObj = PVal.IsValid() ? PVal->AsObject() : nullptr;
				if (!PObj.IsValid())
				{
					continue;
				}
				double Px = 0.0;
				double Py = 0.0;
				double Pz = 0.0;
				double PadR = 18.0;
				double PadBlend = 24.0;
				double PadYawDeg = 0.0;
				if (!PObj->TryGetNumberField(TEXT("x"), Px)
					|| !PObj->TryGetNumberField(TEXT("y"), Py)
					|| !PObj->TryGetNumberField(TEXT("z_m"), Pz))
				{
					continue;
				}
				PObj->TryGetNumberField(TEXT("radius_m"), PadR);
				PObj->TryGetNumberField(TEXT("blend_m"), PadBlend);
				PObj->TryGetNumberField(TEXT("yaw_deg"), PadYawDeg);
				const FVector LocalCm = ASpaceSite::SiteLocalCm(FVector(Px, Py, Pz), bModularV2);
				const double LocalYawDeg = bModularV2 ? -PadYawDeg : PadYawDeg;
				const double HalfPad = FMath::Max(PadR + 1.5, 6.0);
				OutPadPatches.Add(MakePatchFromLocalBox(
					LocalCm, LocalYawDeg, HalfPad, HalfPad, Pz - DatumZM, FMath::Max(PadBlend, 8.0), true));
			}
		}

		// Hillside plaza cut-guard patches: a coarse 80 m TerraceField bilinear grid can bulge
		// 0.3..5.3 m above authored hillside plaza courtyard decks (e.g. #12 Meridian terrace slope
		// at (-1245, 245, Z=15.48 m) where the coarse grid evaluates to 16.49 m, burying the deck
		// and causing -98.2 cm FootErr). Cluster any buried gw_plaza_courtyard_tile_16m decks into
		// tight oriented cut-guarded SitePadPatches so terrain stays 18 cm below every plaza slab!
		const TArray<TSharedPtr<FJsonValue>>* BlockNamesArr = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* InstArr = nullptr;
		if (Report->TryGetArrayField(TEXT("blocks"), BlockNamesArr) && BlockNamesArr
			&& Report->TryGetArrayField(TEXT("instances"), InstArr) && InstArr)
		{
			TSet<int32> PlazaTileBlockIndices;
			for (int32 Bi = 0; Bi < BlockNamesArr->Num(); ++Bi)
			{
				if ((*BlockNamesArr)[Bi].IsValid()
					&& (*BlockNamesArr)[Bi]->AsString().Contains(TEXT("gw_plaza_courtyard_tile_16m"), ESearchCase::IgnoreCase))
				{
					PlazaTileBlockIndices.Add(Bi);
				}
			}

			if (!PlazaTileBlockIndices.IsEmpty())
			{
				struct FBuriedPlazaTile
				{
					double X = 0.0;
					double Y = 0.0;
					double Z = 0.0;
					double YawDeg = 0.0;
					double HalfM = 8.0;
				};
				struct FBuriedPlazaCluster
				{
					double CenterX = 0.0;
					double CenterY = 0.0;
					double MinZ = 0.0;
					double RefYawDeg = 0.0;
					TArray<FBuriedPlazaTile> Tiles;
				};

				TArray<FBuriedPlazaCluster> Clusters;
				for (const TSharedPtr<FJsonValue>& InstVal : *InstArr)
				{
					const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
					if (!InstVal.IsValid() || !InstVal->TryGetArray(Row) || !Row || Row->Num() < 6)
					{
						continue;
					}
					const int32 BlockIdx = static_cast<int32>((*Row)[0]->AsNumber());
					if (!PlazaTileBlockIndices.Contains(BlockIdx))
					{
						continue;
					}
					const double Tx = (*Row)[2]->AsNumber();
					const double Ty = (*Row)[3]->AsNumber();
					const double Tz = (*Row)[4]->AsNumber();
					const double TYaw = (*Row)[5]->AsNumber();
					const double TScale = Row->Num() >= 9 ? FMath::Max((*Row)[8]->AsNumber(), 0.25) : 1.0;

					const FVector TileLocalCm = ASpaceSite::SiteLocalCm(FVector(Tx, Ty, Tz), bModularV2);
					double GridH = 0.0;
					double MaskW = 0.0;
					if (!planet::TerrainModel::sampleTerraceFieldAt(OutField, TileLocalCm.Y * 0.01, TileLocalCm.X * 0.01, GridH, MaskW)
						|| MaskW <= 0.05
						|| GridH <= Tz + 0.12)
					{
						continue;
					}

					FBuriedPlazaTile Tile;
					Tile.X = Tx;
					Tile.Y = Ty;
					Tile.Z = Tz;
					Tile.YawDeg = TYaw;
					Tile.HalfM = 8.0 * TScale;

					bool bMerged = false;
					for (FBuriedPlazaCluster& Cl : Clusters)
					{
						if (FMath::Abs(Cl.MinZ - Tz) < 0.50
							&& FMath::Square(Cl.CenterX - Tx) + FMath::Square(Cl.CenterY - Ty) < 40.0 * 40.0)
						{
							Cl.Tiles.Add(Tile);
							Cl.MinZ = FMath::Min(Cl.MinZ, Tz);
							double SumX = 0.0;
							double SumY = 0.0;
							for (const FBuriedPlazaTile& T : Cl.Tiles)
							{
								SumX += T.X;
								SumY += T.Y;
							}
							Cl.CenterX = SumX / static_cast<double>(Cl.Tiles.Num());
							Cl.CenterY = SumY / static_cast<double>(Cl.Tiles.Num());
							bMerged = true;
							break;
						}
					}
					if (!bMerged)
					{
						FBuriedPlazaCluster NewCl;
						NewCl.CenterX = Tx;
						NewCl.CenterY = Ty;
						NewCl.MinZ = Tz;
						NewCl.RefYawDeg = TYaw;
						NewCl.Tiles.Add(Tile);
						Clusters.Add(MoveTemp(NewCl));
					}
				}

				for (const FBuriedPlazaCluster& Cl : Clusters)
				{
					const double Rad = FMath::DegreesToRadians(Cl.RefYawDeg);
					const double CosY = FMath::Cos(Rad);
					const double SinY = FMath::Sin(Rad);
					double MinU = TNumericLimits<double>::Max();
					double MaxU = -TNumericLimits<double>::Max();
					double MinV = TNumericLimits<double>::Max();
					double MaxV = -TNumericLimits<double>::Max();
					for (const FBuriedPlazaTile& T : Cl.Tiles)
					{
						const double Dx = T.X - Cl.CenterX;
						const double Dy = T.Y - Cl.CenterY;
						const double U = Dx * CosY + Dy * SinY;
						const double V = -Dx * SinY + Dy * CosY;
						MinU = FMath::Min(MinU, U - T.HalfM);
						MaxU = FMath::Max(MaxU, U + T.HalfM);
						MinV = FMath::Min(MinV, V - T.HalfM);
						MaxV = FMath::Max(MaxV, V + T.HalfM);
					}
					const double MidU = 0.5 * (MinU + MaxU);
					const double MidV = 0.5 * (MinV + MaxV);
					const double PatchX = Cl.CenterX + MidU * CosY - MidV * SinY;
					const double PatchY = Cl.CenterY + MidU * SinY + MidV * CosY;
					const double HalfXM = FMath::Max(0.5 * (MaxU - MinU) + 1.5, 6.0);
					const double HalfYM = FMath::Max(0.5 * (MaxV - MinV) + 1.5, 6.0);
					const FVector LocalCm = ASpaceSite::SiteLocalCm(FVector(PatchX, PatchY, Cl.MinZ), bModularV2);
					const double LocalYawDeg = bModularV2 ? -Cl.RefYawDeg : Cl.RefYawDeg;
					OutPadPatches.Add(MakePatchFromLocalBox(
						LocalCm, LocalYawDeg, HalfXM, HalfYM, Cl.MinZ - DatumZM, 10.0, true));
				}
			}
		}

		return true;
	}
}

void ASpaceSite::DestroyAdaptiveFoundations()
{
	for (UHierarchicalInstancedStaticMeshComponent* Comp : AdaptiveFoundationComps)
	{
		if (IsValid(Comp))
		{
			Comp->DestroyComponent();
		}
	}
	AdaptiveFoundationComps.Reset();
	bBuiltAdaptiveFoundations = false;
	AutoFoundationSkirtsSpawned = 0;
	AutoSupportPylonsSpawned = 0;
}

ASpaceSite::FAdaptiveSupportDropResult ASpaceSite::ComputeAdaptiveSupportDrop(
	const double DeckUndersideLocalZM,
	const double TerrainLocalZM,
	const double MeshNominalSpanM,
	const double MinGapThresholdM,
	const double EmbedDepthM,
	const double TopOverlapM,
	const double BraceThresholdM)
{
	FAdaptiveSupportDropResult Out;
	Out.DropM = DeckUndersideLocalZM - TerrainLocalZM;
	if (Out.DropM <= MinGapThresholdM)
	{
		return Out;
	}
	Out.bNeedsSupport = true;
	Out.PlungeDepthM = Out.DropM + FMath::Max(EmbedDepthM, 0.0);
	const double SafeSpan = FMath::Max(MeshNominalSpanM, 0.5);
	Out.ScaleZ = FMath::Clamp(Out.PlungeDepthM / SafeSpan, 0.015, 4.0);
	Out.AnchorTopLocalZM = DeckUndersideLocalZM + TopOverlapM;
	Out.bAddCrossBracing = (Out.DropM > BraceThresholdM);
	return Out;
}

bool ASpaceSite::BuildMicroGradePatchesFromReport(
	const FString& Name,
	TArray<planet::TerrainModel::SitePadPatch>& OutPatches,
	double& OutOuterBoundRadiusM,
	const double DefaultBlendM)
{
	OutPatches.Reset();
	OutOuterBoundRadiusM = 48.0;

	FString Text;
	TSharedPtr<FJsonObject> Report;
	if (!FFileHelper::LoadFileToString(Text, *ReportPath(Name))
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Report)
		|| !Report.IsValid())
	{
		return false;
	}

	FString Schema;
	const bool bModularV2 = Report->TryGetStringField(TEXT("schema"), Schema) && Schema == TEXT("spacegame_modular_site_v2");

	double MaxReachM = 48.0;
	auto AccumPatch = [&](const planet::TerrainModel::SitePadPatch& Patch)
	{
		const double CenterR = FVector2D(Patch.centerEastM, Patch.centerNorthM).Size();
		const double CornerR = FVector2D(Patch.halfX, Patch.halfY).Size();
		MaxReachM = FMath::Max(MaxReachM, CenterR + CornerR);
		OutPatches.Add(Patch);
	};

	// 1. Landing pads: always micro-grade with generous perimeter blend and strict interior cut-guard.
	const TArray<TSharedPtr<FJsonValue>>* PadsArr = nullptr;
	if (Report->TryGetArrayField(TEXT("pads"), PadsArr) && PadsArr)
	{
		for (const TSharedPtr<FJsonValue>& PadVal : *PadsArr)
		{
			const TSharedPtr<FJsonObject> PadObj = PadVal.IsValid() ? PadVal->AsObject() : nullptr;
			FVector CentreM = FVector::ZeroVector;
			if (!PadObj.IsValid() || !Triple(PadObj, TEXT("centre"), CentreM))
			{
				continue;
			}
			double HalfXM = 12.0;
			double HalfYM = 12.0;
			double ScalarSize = 0.0;
			const TArray<TSharedPtr<FJsonValue>>* Sides = nullptr;
			if (PadObj->TryGetNumberField(TEXT("size_m"), ScalarSize) && ScalarSize > 1.0)
			{
				HalfXM = ScalarSize * 0.5;
				HalfYM = ScalarSize * 0.5;
			}
			else if (PadObj->TryGetArrayField(TEXT("size_m"), Sides) && Sides && !Sides->IsEmpty())
			{
				HalfXM = FMath::Max((*Sides)[0]->AsNumber() * 0.5, 4.0);
				HalfYM = Sides->Num() >= 2 ? FMath::Max((*Sides)[1]->AsNumber() * 0.5, 4.0) : HalfXM;
			}
			double PadYawDeg = 0.0;
			PadObj->TryGetNumberField(TEXT("yaw_deg"), PadYawDeg);
			const double LocalYawDeg = bModularV2 ? -PadYawDeg : PadYawDeg;
			const FVector LocalCm = SiteLocalCm(CentreM, bModularV2);
			const double FloorRelM = FMath::Clamp(CentreM.Z, -0.5, 5.0);
			AccumPatch(SpaceSiteAdaptiveDetail::MakePatchFromLocalBox(
				LocalCm, LocalYawDeg, HalfXM + 1.5, HalfYM + 1.5, FloorRelM, DefaultBlendM, true));
		}
	}

	// 2. Authored footprint clear_boxes: grade each ground-contacting building, courtyard, terrace, and ramp base.
	const TArray<TSharedPtr<FJsonValue>>* ClearBoxesArr = nullptr;
	if (Report->TryGetArrayField(TEXT("clear_boxes"), ClearBoxesArr) && ClearBoxesArr)
	{
		for (const TSharedPtr<FJsonValue>& BoxVal : *ClearBoxesArr)
		{
			if (!BoxVal.IsValid())
			{
				continue;
			}
			FVector CenterM = FVector::ZeroVector;
			FVector HalfM = FVector::ZeroVector;
			double BoxYawDeg = 0.0;
			const TArray<TSharedPtr<FJsonValue>>* B = nullptr;
			const TSharedPtr<FJsonObject>* BObj = nullptr;
			if (BoxVal->TryGetArray(B) && B->Num() >= 6)
			{
				CenterM = FVector((*B)[0]->AsNumber(), (*B)[1]->AsNumber(), (*B)[2]->AsNumber());
				HalfM = FVector((*B)[3]->AsNumber(), (*B)[4]->AsNumber(), (*B)[5]->AsNumber()).GetAbs();
				BoxYawDeg = B->Num() >= 7 ? (*B)[6]->AsNumber() : 0.0;
			}
			else if (BoxVal->TryGetObject(BObj) && BObj && BObj->IsValid())
			{
				FVector MinM = FVector::ZeroVector;
				FVector MaxM = FVector::ZeroVector;
				if (Triple(*BObj, TEXT("min"), MinM) && Triple(*BObj, TEXT("max"), MaxM))
				{
					CenterM = (MinM + MaxM) * 0.5;
					HalfM = (MaxM - MinM).GetAbs() * 0.5;
				}
				else if (Triple(*BObj, TEXT("centre"), CenterM) && Triple(*BObj, TEXT("extent"), HalfM))
				{
					HalfM = HalfM.GetAbs();
				}
				else
				{
					continue;
				}
				(*BObj)->TryGetNumberField(TEXT("yaw_deg"), BoxYawDeg);
			}
			else
			{
				continue;
			}

			// Skip tiny props and elevated aerial towers/bridges (> 5 m off the ground datum).
			const double BottomZM = CenterM.Z - HalfM.Z;
			const double TopZM = CenterM.Z + HalfM.Z;
			if (BottomZM > 5.0 || TopZM < -4.0 || (HalfM.X < 1.2 && HalfM.Y < 1.2))
			{
				continue;
			}

			// Ground-straddling footprints grade at 0.0 m; raised terrace slabs grade safely below their floor datum.
			const double FloorRelM = (BottomZM <= 0.35) ? 0.0 : FMath::Clamp(BottomZM, 0.0, 4.0);
			const double LocalYawDeg = bModularV2 ? -BoxYawDeg : BoxYawDeg;
			const FVector LocalCm = SiteLocalCm(CenterM, bModularV2);
			const double PatchBlendM = FMath::Clamp(DefaultBlendM, 6.0, 18.0);
			AccumPatch(SpaceSiteAdaptiveDetail::MakePatchFromLocalBox(
				LocalCm, LocalYawDeg, HalfM.X + 0.5, HalfM.Y + 0.5, FloorRelM, PatchBlendM, true));
		}
	}

	OutOuterBoundRadiusM = MaxReachM;
	return !OutPatches.IsEmpty();
}

void ASpaceSite::BuildMicroGradePatches(
	TArray<planet::TerrainModel::SitePadPatch>& OutPatches,
	double& OutOuterBoundRadiusM,
	const double DefaultBlendM) const
{
	OutPatches.Reset();
	OutOuterBoundRadiusM = 48.0;

	double MaxReachM = 48.0;
	auto AccumPatch = [&](const planet::TerrainModel::SitePadPatch& Patch)
	{
		const double CenterR = FVector2D(Patch.centerEastM, Patch.centerNorthM).Size();
		const double CornerR = FVector2D(Patch.halfX, Patch.halfY).Size();
		MaxReachM = FMath::Max(MaxReachM, CenterR + CornerR);
		OutPatches.Add(Patch);
	};

	const FTransform SiteWorldXf = GetActorTransform();
	for (const ASpaceShip::FPad& Pad : LandingPads)
	{
		const FVector LocalCm = SiteWorldXf.InverseTransformPositionNoScale(Pad.CentreCm);
		const FVector NoseLocal = SiteWorldXf.InverseTransformVectorNoScale(Pad.Nose).GetSafeNormal();
		const double LocalYawDeg = FMath::RadiansToDegrees(FMath::Atan2(NoseLocal.Y, NoseLocal.X));
		const double HalfM = FMath::Max(Pad.SizeM * 0.5, 8.0) + 1.5;
		const double FloorRelM = FMath::Clamp(LocalCm.Z * 0.01, -0.5, 5.0);
		AccumPatch(SpaceSiteAdaptiveDetail::MakePatchFromLocalBox(
			LocalCm, LocalYawDeg, HalfM, HalfM, FloorRelM, DefaultBlendM, true));
	}

	for (const FFootprintClearing& Entry : ClearFootprints)
	{
		if (Entry.bTreesAndRocksOnly)
		{
			continue;
		}
		const FVector LocCm = Entry.RelTransform.GetLocation();
		const FVector ExtentCm = Entry.BoxCm.GetExtent();
		const double HalfXM = ExtentCm.X * 0.01;
		const double HalfYM = ExtentCm.Y * 0.01;
		const double BottomZM = (LocCm.Z + Entry.BoxCm.Min.Z) * 0.01;
		if (BottomZM > 5.0 || (HalfXM < 1.2 && HalfYM < 1.2))
		{
			continue;
		}
		const double FloorRelM = (BottomZM <= 0.35) ? 0.0 : FMath::Clamp(BottomZM, 0.0, 4.0);
		const double LocalYawDeg = Entry.RelTransform.Rotator().Yaw;
		AccumPatch(SpaceSiteAdaptiveDetail::MakePatchFromLocalBox(
			LocCm, LocalYawDeg, HalfXM, HalfYM, FloorRelM, DefaultBlendM, true));
	}

	OutOuterBoundRadiusM = MaxReachM;
}

namespace SpaceSiteMedina
{
	static constexpr const TCHAR* LiftPackage = TEXT("/Game/Art/Modular/PublicPlaces/SM_pp01_salvage_car");
	static constexpr const TCHAR* ReservoirPackage = TEXT("/Game/Art/Modular/PublicPlaces/SM_pp01_wellhouse");

	static bool FittedLiftAvailable()
	{
		return FPackageName::DoesPackageExist(LiftPackage)
			&& FPackageName::DoesPackageExist(FString(LiftPackage) + TEXT("_c"));
	}

	// The planet's height field, visible instances, collision and walk-ins
	// must all reference the same grade. Validate every sparse change before
	// swapping any arrays. A changed V4 recipe falls back to the V4 manifest.
	static bool ApplyApproaches(const FString& Name, const TSharedPtr<FJsonObject>& Report)
	{
		if (Name != TEXT("mos_karran_v2"))
		{
			return true;
		}
		const FString ManifestPath = FSpaceCityInteriorManifest::ResolveSidecarPath(Name);
		if (!ManifestPath.EndsWith(TEXT("mos_karran_medina_v1_interior_manifest_v2.json")))
		{
			return true;
		}
		const FString File = FPaths::GetPath(ManifestPath) / TEXT("mos_karran_medina_v1_approaches.json");
		FString Data, Version, Base;
		TSharedPtr<FJsonObject> Delta;
		using FRows = TArray<TSharedPtr<FJsonValue>>;
		const FRows* Original = nullptr;
		const FRows* Edits = nullptr;
		int32 Seed = 0, BaseSeed = 0, Expected = 0;
		if (!FFileHelper::LoadFileToString(Data, *File)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Data), Delta) || !Delta.IsValid()
			|| !Delta->TryGetStringField(TEXT("base_version"), Base) || Base != TEXT("mos_karran_v4")
			|| !Report->TryGetStringField(TEXT("version"), Version) || Base != Version
			|| !Report->TryGetNumberField(TEXT("seed"), Seed)
			|| !Delta->TryGetNumberField(TEXT("base_seed"), BaseSeed) || Seed != BaseSeed
			|| !Report->TryGetArrayField(TEXT("instances"), Original)
			|| !Delta->TryGetNumberField(TEXT("expected_instances"), Expected) || Original->Num() != Expected
			|| !Delta->TryGetArrayField(TEXT("instance_edits"), Edits)
			|| !Delta->HasTypedField<EJson::Object>(TEXT("terrace_field"))
			|| !Delta->HasTypedField<EJson::Object>(TEXT("player_spots"))
			|| !Delta->HasTypedField<EJson::Array>(TEXT("npc_spots"))
			|| !Delta->HasTypedField<EJson::Array>(TEXT("walk_paths")))
		{
			return false;
		}
		const FRows* Parts = nullptr;
		const FRows* Blocks = nullptr;
		const FRows* Palettes = nullptr;
		if (!Report->TryGetArrayField(TEXT("block_part_ids"), Parts)
			|| !Report->TryGetArrayField(TEXT("blocks"), Blocks) || Blocks->Num() != Parts->Num()
			|| !Report->TryGetArrayField(TEXT("palette_names"), Palettes))
		{
			return false;
		}
		// Old approach files contain only position edits. An upper street
		// extends the kit by one known handrail and must supply all four
		// arrays, or the caller will use the original V4 scene and manifest.
		const FRows Empty;
		const FRows *Stairs = &Empty, *Roofs = &Empty, *Added = &Empty, *ExtraParts = &Empty;
		const bool bGallery = Delta->HasField(TEXT("stair_substitutions")) || Delta->HasField(TEXT("roof_substitutions"))
			|| Delta->HasField(TEXT("additional_parts")) || Delta->HasField(TEXT("additional_instances"));
		if (bGallery && (!Delta->TryGetArrayField(TEXT("stair_substitutions"), Stairs) || Stairs->Num() != 6
			|| !Delta->TryGetArrayField(TEXT("roof_substitutions"), Roofs)
			|| !Delta->TryGetArrayField(TEXT("additional_instances"), Added)
			|| !Delta->TryGetArrayField(TEXT("additional_parts"), ExtraParts)
			|| ExtraParts->Num() != 1 || (*ExtraParts)[0]->AsString() != TEXT("mk_safety_rail_4m")))
		{
			return false;
		}
		auto ValidInstance = [Palettes](const FRows& Row, int32 PartCount, int32& Part)
		{
			int32 Palette = INDEX_NONE;
			if ((Row.Num() != 6 && Row.Num() != 9) || !Row[0]->TryGetNumber(Part) || Part < 0 || Part >= PartCount
				|| !Row[1]->TryGetNumber(Palette) || !Palettes->IsValidIndex(Palette))
			{
				return false;
			}
			for (int32 K = 2; K < Row.Num(); ++K)
			{
				double Value = 0.;
				if (!Row[K]->TryGetNumber(Value) || !FMath::IsFinite(Value) || (K == 8 && Value <= 0.)) { return false; }
			}
			return true;
		};
		FRows Replacement = *Original;
		// The drydock was separated from its shops by an uninterrupted
		// run of sheet metal. Keep both arched replacements paired with
		// the new walking links, including in the pre-spawn terrain pass.
		const FRows *Arches = &Empty, *Foundry = &Empty;
		if (Delta->HasField(TEXT("foundry_arch_substitutions")) || Delta->HasField(TEXT("foundry_passages")))
		{
			if (!Delta->TryGetArrayField(TEXT("foundry_arch_substitutions"), Arches) || Arches->Num()!=2 ||
				!Delta->TryGetArrayField(TEXT("foundry_passages"), Foundry) || Foundry->IsEmpty()) { return false; }
			for (const auto& Edge : *Foundry)
			{
				const FRows* Segment = nullptr;
				if (!Edge->TryGetArray(Segment) || Segment->Num()!=2) { return false; }
				for (const auto& End : *Segment)
				{
					FVector P;
					if (!TripleOf(End,P) || P.ContainsNaN()) { return false; }
				}
			}
		}
		for (const FRows* Group : {Edits, Stairs, Roofs, Arches})
		{
			for (const auto& Item : *Group)
			{
				const FRows *Entry = nullptr, *Before = nullptr, *After = nullptr;
				int32 Index = INDEX_NONE, OldPart = INDEX_NONE, NewPart = INDEX_NONE;
				if (!Item->TryGetArray(Entry) || Entry->Num() != 5 || !(*Entry)[0]->TryGetNumber(Index)
					|| !Original->IsValidIndex(Index) || Replacement[Index] != (*Original)[Index]
					|| !(*Original)[Index]->TryGetArray(Before) || !ValidInstance(*Before, Parts->Num(), OldPart)
					|| !(*Entry)[4]->TryGetArray(After) || !ValidInstance(*After, Parts->Num(), NewPart))
				{
					return false;
				}
				if (Group == Edits)
				{
					if (OldPart != NewPart || Before->Num() != After->Num()) { return false; }
				}
				else if (Group == Arches)
				{
					if ((*Parts)[OldPart]->AsString()!=TEXT("fs_wall_corrugated_4m") ||
						(*Parts)[NewPart]->AsString()!=TEXT("fs_wall_arch_door_4m") ||
						Before->Num()!=6 || After->Num()!=6 ||
						(*Before)[1]->AsNumber()!=(*After)[1]->AsNumber() ||
						(*Before)[5]->AsNumber()!=(*After)[5]->AsNumber()) { return false; }
				}
				else
				{
					const FString OldId = (*Parts)[OldPart]->AsString();
					const FString NewId = (*Parts)[NewPart]->AsString();
					if (After->Num() != 9) { return false; }
					if (Group == Stairs)
					{
						if (OldId != TEXT("sh2_stair_terrace_flight_4m") || NewId != TEXT("fs_int_stair_flight_4m")
							|| Before->Num() != 6 || (*After)[8]->AsNumber() < .88 || (*After)[8]->AsNumber() > 1.12)
						{
							return false;
						}
					}
					else if (OldId != TEXT("fs_roof_dome_4m") || Before->Num() != 9 || (*After)[8]->AsNumber() != 1.
						|| (NewId != TEXT("fs_roof_terrace_4m") && NewId != TEXT("sh2_salvage_dome_roof_4m")))
					{
						return false;
					}
				}
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					double Position = 0.;
					if (!(*Entry)[1 + Axis]->TryGetNumber(Position) || !FMath::IsFinite(Position)
						|| FMath::Abs(Position - (*Before)[2 + Axis]->AsNumber()) > .002
						|| ((Group == Roofs || Group == Arches) && FMath::Abs(Position - (*After)[2 + Axis]->AsNumber()) > .002))
					{
						return false;
					}
				}
				Replacement[Index] = (*Entry)[4];
			}
		}
		if (bGallery)
		{
			Replacement.Reserve(Replacement.Num() + Added->Num());
			for (const auto& Item : *Added)
			{
				const FRows* Row = nullptr;
				int32 Part = INDEX_NONE;
				if (!Item->TryGetArray(Row) || !ValidInstance(*Row, Parts->Num() + 1, Part)) { return false; }
				Replacement.Add(Item);
			}
			FRows NewBlocks = *Blocks, NewParts = *Parts;
			NewParts.Add((*ExtraParts)[0]);
			NewBlocks.Add(MakeShared<FJsonValueString>(TEXT("/Game/Art/Modular/MicroKit/SM_mk_safety_rail_4m.SM_mk_safety_rail_4m")));
			// One of the four water silos has a four-level lift address. Match
			// the original row and its replacement floor before substituting it.
			const TSharedPtr<FJsonObject>* Plan = nullptr;
			if (Delta->TryGetObjectField(TEXT("wellhouse_v1"), Plan) && FittedLiftAvailable()
				&& FPackageName::DoesPackageExist(ReservoirPackage)
				&& FPackageName::DoesPackageExist(FString(ReservoirPackage) + TEXT("_c")))
			{
				const TSharedPtr<FJsonObject>* Unit = nullptr;
				const FRows *Stock = nullptr, *Real = nullptr, *Origin = nullptr;
				int32 Index = INDEX_NONE, Part = INDEX_NONE;
				FString Address, Shell;
				if (!(*Plan)->TryGetNumberField(TEXT("instance"), Index) || !Original->IsValidIndex(Index)
					|| !(*Original)[Index]->TryGetArray(Real) || Real->Num() != 6 || !ValidInstance(*Real, Parts->Num(), Part)
					|| (*Parts)[Part]->AsString() != TEXT("sh3_water_cistern_silo_14m")
					|| !(*Plan)->TryGetArrayField(TEXT("base"), Stock) || Stock->Num() != Real->Num()
					|| !(*Plan)->TryGetObjectField(TEXT("unit"), Unit)
					|| !(*Unit)->TryGetStringField(TEXT("unit_id"), Address) || Address != TEXT("bldg_00272")
					|| !(*Unit)->TryGetStringField(TEXT("parent_part_id"), Shell) || Shell != TEXT("pp01_wellhouse")
					|| !(*Unit)->TryGetArrayField(TEXT("origin"), Origin) || Origin->Num() != 3)
				{
					return false;
				}
				FRows NewRow = *Real;
				for (int32 K = 0; K < Stock->Num(); ++K)
				{
					if (FMath::Abs((*Stock)[K]->AsNumber() - (*Real)[K]->AsNumber()) > .002) { return false; }
				}
				for (int32 K = 0; K < 3; ++K)
				{
					const double Rise = K == 2 ? .178 : 0.;
					if (FMath::Abs((*Origin)[K]->AsNumber()-(*Real)[2+K]->AsNumber()-Rise) > .002) { return false; }
					NewRow[2+K] = (*Origin)[K];
				}
				NewRow[0] = MakeShared<FJsonValueNumber>(NewParts.Num());
				NewParts.Add(MakeShared<FJsonValueString>(Shell));
				NewBlocks.Add(MakeShared<FJsonValueString>(ReservoirPackage));
				Replacement[Index] = MakeShared<FJsonValueArray>(MoveTemp(NewRow));
				FRows Fitted;
				Fitted.Add(MakeShared<FJsonValueObject>(*Unit));
				SpaceWallWalk::Apply(FPaths::GetPath(ManifestPath), Seed, NewParts, NewBlocks, Replacement, Fitted);
				Report->SetArrayField(TEXT("medina_fitted_towers"), MoveTemp(Fitted));
			}
			Report->SetArrayField(TEXT("blocks"), MoveTemp(NewBlocks));
			Report->SetArrayField(TEXT("block_part_ids"), MoveTemp(NewParts));
		}
		Report->SetArrayField(TEXT("instances"), MoveTemp(Replacement));
		Report->SetBoolField(TEXT("medina_stalls"), true);
		if (Delta->HasTypedField<EJson::Number>(TEXT("seeded_staff_count")))
		{
			Report->SetField(TEXT("seeded_staff_count"), Delta->TryGetField(TEXT("seeded_staff_count")));
		}
		for (const TCHAR* Key : {TEXT("terrace_field"), TEXT("player_spots"), TEXT("npc_spots"), TEXT("walk_paths")})
		{
			Report->SetField(Key, Delta->TryGetField(Key));
		}
		if (!Foundry->IsEmpty())
		{
			FRows Ways = Report->GetArrayField(TEXT("walk_paths"));
			Ways.Append(*Foundry);
			Report->SetArrayField(TEXT("walk_paths"), MoveTemp(Ways));
		}
		UE_LOG(LogTemp, Display, TEXT("[site] Mos Karran Medina live, %d transforms, %d flights, %d roofs, %d new instances"),
			Edits->Num(), Stairs->Num(), Roofs->Num(), Added->Num());
		return true;
	}
}

bool ASpaceSite::BuildTerraceFieldFromReport(
	const FString& Name,
	planet::TerrainModel::SiteTerraceField& OutField,
	TArray<planet::TerrainModel::SitePadPatch>& OutPadPatches)
{
	FString Text;
	TSharedPtr<FJsonObject> Report;
	if (!FFileHelper::LoadFileToString(Text, *ReportPath(Name))
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Report)
		|| !Report.IsValid())
	{
		return false;
	}
	SpaceSiteMedina::ApplyApproaches(Name, Report);
	FString Schema;
	const bool bModularV2 = Report->TryGetStringField(TEXT("schema"), Schema) && Schema == TEXT("spacegame_modular_site_v2");
	return SpaceSiteAdaptiveDetail::ParseTerraceFieldObject(Report, bModularV2, OutField, OutPadPatches);
}

void ASpaceSite::ApplyTerraceFieldToPlanet(APlanetActor* InPlanet)
{
	if (!InPlanet || !bHasTerraceField || bAppliedTerraceFieldToPlanet)
	{
		return;
	}
	const planet::Vec3d SiteDir = planet::normalized(InPlanet->ToPlanetM(GetActorLocation()));
	const planet::Vec3d SiteNorth = planet::normalized(PlanetUnreal::ToPlanetPosition(GetActorForwardVector() * 100.0));
	const bool bTracks = SiteKeyName == TEXT("mos_karran_v2")
		&& !FParse::Param(FCommandLine::Get(),TEXT("PriorCaravans"));
	if (bTracks) { InPlanet->SetCaravanFrame(GetActorTransform(), MedinaCraft && MedinaCraft->bFringe); }
	InPlanet->AddTerracedCitySite(SiteDir, SiteNorth, ParsedTerraceField, ParsedTerracePadPatches);
	if (bTracks && !FParse::Param(FCommandLine::Get(),TEXT("NoCaravanYards")))
	{
		ParsedTerraceField.yards=SpaceCaravan::AddYards(*this,*InPlanet,
			!FParse::Param(FCommandLine::Get(),TEXT("PriorYardGround")));
		if (ParsedTerraceField.yards)
		{
			InPlanet->AddTerracedCitySite(SiteDir, SiteNorth, ParsedTerraceField, ParsedTerracePadPatches);
		}
	}
	bAppliedTerraceFieldToPlanet = true;
	UE_LOG(LogTemp, Display,
		TEXT("[site] applied TerracedCityField (%dx%d @ %.0f m, %d flat pad plateaus) on planet for '%s'"),
		ParsedTerraceField.gridW,
		ParsedTerraceField.gridH,
		ParsedTerraceField.gridResM,
		ParsedTerracePadPatches.Num(),
		*SiteKeyName);
}

bool ASpaceSite::SampleTerraceLocalZM(
	const FVector& SiteLocalPosCm,
	double& OutHeightM,
	double& OutMaskWeight) const
{
	if (!bHasTerraceField)
	{
		OutHeightM = 0.0;
		OutMaskWeight = 0.0;
		return false;
	}
	const double EastM = SiteLocalPosCm.Y * 0.01;
	const double NorthM = SiteLocalPosCm.X * 0.01;
	double RawGridH = 0.0;
	if (!planet::TerrainModel::sampleTerraceFieldAt(ParsedTerraceField, EastM, NorthM, RawGridH, OutMaskWeight))
	{
		OutHeightM = 0.0;
		OutMaskWeight = 0.0;
		return false;
	}
	OutHeightM = RawGridH - ParsedTerraceField.datumZM;
	return true;
}

void ASpaceSite::ApplyTerraceDeltaToInteriorManifest()
{
	// The Medina is surveyed directly from the finished V4 site, including
	// the heights of the actual stone streets at each entrance.
	if (!bHasInteriorDeltaZField || CityInteriorManifest.CityId == TEXT("mos_karran_medina_v1"))
	{
		return;
	}
	auto SampleDeltaZ = [&](const double JsonX, const double JsonY) -> double
	{
		double DeltaZM = 0.0;
		double UnusedMask = 0.0;
		if (planet::TerrainModel::sampleTerraceFieldAt(InteriorDeltaZField, JsonX, JsonY, DeltaZM, UnusedMask))
		{
			return DeltaZM;
		}
		return 0.0;
	};

	// Guard against double-shifting manifests that were ALREADY generated against the terraced city JSON
	// (e.g. mos_karran_v4_interior_manifest_v2.json has origin Z = 14.50m matching exterior SM_cdi_* = 14.50m;
	// blindly adding interior_delta_z_m = +6.94m again would launch the cantina floor up into the rooftop domes at 21.70m!).
	if (!PlacedModularPieces.IsEmpty())
	{
		int32 MatchedShells = 0;
		double SumErrRawM = 0.0;
		double SumErrShiftedM = 0.0;
		for (const FSpaceCityBuildingInterior& CheckBldg : CityInteriorManifest.Buildings)
		{
			if (!CheckBldg.bHasLocalOrigin || CheckBldg.ShellPartId.IsEmpty())
			{
				continue;
			}
			const double RefX = CheckBldg.LocalOriginM.X;
			const double RefY = CheckBldg.LocalOriginM.Y;
			const double Dz = SampleDeltaZ(RefX, RefY);
			if (FMath::Abs(Dz) < 0.25)
			{
				continue;
			}
			double BestDistSq = 4.0; // within 2.0 m XY
			double BestExtZM = 0.0;
			bool bFoundExt = false;
			for (const FPlacedModularPiece& Piece : PlacedModularPieces)
			{
				if (!Piece.BlockName.Contains(CheckBldg.ShellPartId, ESearchCase::IgnoreCase))
				{
					continue;
				}
				const FVector PieceLocCm = Piece.LocalTransform.GetLocation();
				const double PieceJsonX = PieceLocCm.X * 0.01;
				const double PieceJsonY = bIsModularV2 ? (-PieceLocCm.Y * 0.01) : (PieceLocCm.Y * 0.01);
				const double Dx = PieceJsonX - RefX;
				const double Dy = PieceJsonY - RefY;
				const double DistSq = Dx * Dx + Dy * Dy;
				if (DistSq < BestDistSq)
				{
					BestDistSq = DistSq;
					BestExtZM = PieceLocCm.Z * 0.01;
					bFoundExt = true;
				}
			}
			if (bFoundExt)
			{
				SumErrRawM += FMath::Abs(CheckBldg.LocalOriginM.Z - BestExtZM);
				SumErrShiftedM += FMath::Abs((CheckBldg.LocalOriginM.Z + Dz) - BestExtZM);
				++MatchedShells;
				if (MatchedShells >= 24)
				{
					break;
				}
			}
		}
		if (MatchedShells > 0 && SumErrRawM <= SumErrShiftedM)
		{
			UE_LOG(LogTemp, Display,
				TEXT("[site] interior manifest already aligned to terraced exterior shells (%d matched: mean err %.2fm raw vs %.2fm if shifted) — skipping duplicate terrace delta"),
				MatchedShells,
				SumErrRawM / static_cast<double>(MatchedShells),
				SumErrShiftedM / static_cast<double>(MatchedShells));
			return;
		}
	}

	int32 ShiftedBuildings = 0;
	for (FSpaceCityBuildingInterior& Bldg : CityInteriorManifest.Buildings)
	{
		const double RefX = Bldg.bHasLocalOrigin ? Bldg.LocalOriginM.X : Bldg.WorldCenterM.X;
		const double RefY = Bldg.bHasLocalOrigin ? Bldg.LocalOriginM.Y : Bldg.WorldCenterM.Y;
		const double Dz = SampleDeltaZ(RefX, RefY);
		if (FMath::Abs(Dz) < 1.0e-4)
		{
			continue;
		}
		Bldg.WorldCenterM.Z += Dz;
		if (Bldg.bHasLocalOrigin)
		{
			Bldg.LocalOriginM.Z += Dz;
		}
		Bldg.StreetDoorway.WorldPosM.Z += Dz;
		for (FSpaceCityInteriorWall& Wall : Bldg.InteriorWalls)
		{
			Wall.WorldStartM.Z += Dz;
			Wall.WorldEndM.Z += Dz;
		}
		for (FSpaceCityInteriorDoor& Door : Bldg.InteriorDoors)
		{
			Door.WorldPosM.Z += Dz;
		}
		for (FSpaceCityInteriorProp& Prop : Bldg.Props)
		{
			Prop.WorldPosM.Z += Dz;
		}
		for (FSpaceCityInteriorArchDetail& Detail : Bldg.ArchDetails)
		{
			Detail.WorldCenterM.Z += Dz;
		}
		for (FSpaceCityInteriorElevatorRef& Elev : Bldg.Elevators)
		{
			Elev.CabPosM.Z += Dz;
			for (double& StopZ : Elev.StopsZM)
			{
				StopZ += Dz;
			}
		}
		++ShiftedBuildings;
	}
	for (FSpaceCityInteriorElevatorRef& Elev : CityInteriorManifest.CanonicalElevators)
	{
		const double Dz = SampleDeltaZ(Elev.CabPosM.X, Elev.CabPosM.Y);
		if (FMath::Abs(Dz) < 1.0e-4)
		{
			continue;
		}
		Elev.CabPosM.Z += Dz;
		for (double& StopZ : Elev.StopsZM)
		{
			StopZ += Dz;
		}
	}
	if (ShiftedBuildings > 0)
	{
		CityInteriorManifest.BuildSpatialGrid();
		UE_LOG(LogTemp, Display,
			TEXT("[site] shifted %d streamed city interior shells to match TerracedCityField elevation"),
			ShiftedBuildings);
	}
}

void ASpaceSite::BindToPlanet(APlanetActor* InPlanet)
{
	if (!InPlanet)
	{
		return;
	}
	RegisterPlanetClearings(InPlanet);
	if (bBuiltAdaptiveFoundations)
	{
		return;
	}
	bBuiltAdaptiveFoundations = true;
	BuildTerrainAdaptiveFoundations(InPlanet);
	BuildAdaptiveRampAndPadSupports(InPlanet);
	UE_LOG(LogTemp, Display,
		TEXT("[site] adaptive terrain foundations: %d skirts, %d ramp/pad support pylons"),
		AutoFoundationSkirtsSpawned, AutoSupportPylonsSpawned);
}

double ASpaceSite::SamplePlanetTerrainLocalZM(
	APlanetActor* HostPlanet,
	const FTransform& SiteWorldXf,
	const FVector& SiteLocalPosCm) const
{
	const FVector WorldPtCm = SiteWorldXf.TransformPositionNoScale(FVector(SiteLocalPosCm.X, SiteLocalPosCm.Y, 0.0));
	const planet::Vec3d PlanetPosM = HostPlanet->ToPlanetM(WorldPtCm);
	const planet::Vec3d Dir = planet::normalized(PlanetPosM);
	const double HeightM = HostPlanet->Terrain().heightAt(Dir);
	const planet::Vec3d SurfacePlanetM = Dir * (HostPlanet->Terrain().radiusM() + HeightM);
	const FVector SurfaceWorldCm = HostPlanet->FromPlanetM(SurfacePlanetM);
	const FVector SurfaceLocalCm = SiteWorldXf.InverseTransformPositionNoScale(SurfaceWorldCm);
	return SurfaceLocalCm.Z * 0.01;
}

UHierarchicalInstancedStaticMeshComponent* ASpaceSite::FindOrCreateAdaptiveMeshHism(
	TMap<FString, UHierarchicalInstancedStaticMeshComponent*>& Cache,
	const FString& MeshAssetPath)
{
	if (UHierarchicalInstancedStaticMeshComponent** Existing = Cache.Find(MeshAssetPath))
	{
		return *Existing;
	}
	FString ResolvedObjPath;
	UStaticMesh* Mesh = nullptr;
	if (ResolveDirectMeshPath(MeshAssetPath, ResolvedObjPath))
	{
		Mesh = LoadObject<UStaticMesh>(nullptr, *ResolvedObjPath);
	}
	if (!Mesh)
	{
		Cache.Add(MeshAssetPath, nullptr);
		return nullptr;
	}
	UHierarchicalInstancedStaticMeshComponent* Comp = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
	Comp->SetupAttachment(Root);
	Comp->SetMobility(EComponentMobility::Movable);
	Comp->SetStaticMesh(Mesh);
	Comp->SetNumCustomDataFloats(6);
	Comp->SetCollisionProfileName(TEXT("BlockAll"));
	Comp->SetCanEverAffectNavigation(false);
	const double Radius = Mesh->GetBounds().SphereRadius;
	if (Radius > 800.0)
	{
		Comp->SetCullDistances(1500000, 1800000);
	}
	else
	{
		// Foundation plinth skirts (9k-12k+ instances in Port Meridian & Mos Karran): tucked flush
		// beneath building bases, so cull cleanly beyond 120-180 m and skip VSM shadow/Lumen card
		// emission to save ~2-3 ms GPU in city aerial views (#18 Mos Karran, #14 Port Meridian).
		Comp->SetCullDistances(12000, 18000);
		Comp->bAffectDistanceFieldLighting = false;
		Comp->bCastFarShadow = false;
		Comp->SetCastShadow(false);
	}
	Comp->RegisterComponent();
	AdaptiveFoundationComps.Add(Comp);
	Cache.Add(MeshAssetPath, Comp);
	return Comp;
}

void ASpaceSite::BuildTerrainAdaptiveFoundations(APlanetActor* HostPlanet)
{
	if (!HostPlanet || PlacedModularPieces.IsEmpty())
	{
		return;
	}

	const FTransform SiteWorldXf = GetActorTransform();
	const bool bFrontierSite = (SitePlace == FSpaceSystem::Kharis)
		|| SiteKeyName.Contains(TEXT("kharis"), ESearchCase::IgnoreCase)
		|| SiteKeyName.Contains(TEXT("mos_karran"), ESearchCase::IgnoreCase)
		|| SiteKeyName.Contains(TEXT("frontier"), ESearchCase::IgnoreCase);

	// The Medina has stacked 3.60 m bays. Only the street level meets the
	// terrain. A skirt on the next wall would seal an arch or descend into
	// the furnished room below an upper-storey setback. The measured base
	// offsets stay under 1.5 m, with the first suspended bays above 3 m.
	const bool bMedina = CityInteriorManifest.CityId == TEXT("mos_karran_medina_v1");
	const double MaxFoundationRiseM = bMedina ? 2.4 : 6.0;
	int32 SkippedUpperBays = 0;
	const FString BatteredPlinthPath = TEXT("/Game/Art/Modular/groundworks_kit/SM_gw_battered_plinth_skirt_8m");
	const FString FrontierSkirtPath = TEXT("/Game/Art/Modular/FrontierShanty/SM_fs_foundation_skirt_4m");
	const FString RetainingWallPath = TEXT("/Game/Art/Modular/groundworks_kit/SM_gw_retaining_embankment_wall_16m");
	const FString ViaductPierPath = TEXT("/Game/Art/Modular/military_v4_5/SM_m45_viaduct_pier_64m");
	TMap<FString, UHierarchicalInstancedStaticMeshComponent*> HismCache;
	const FSpaceWeatheringValues FoundationWeather = {
		SiteWeatheringValues[0], SiteWeatheringValues[1], SiteWeatheringValues[2],
		SiteWeatheringValues[3], SiteWeatheringValues[4]
	};

	auto ResolvePlinthHism = [&](const bool bPreferFrontier, const bool bHeavyIndustrial) -> UHierarchicalInstancedStaticMeshComponent*
	{
		if (bPreferFrontier)
		{
			if (UHierarchicalInstancedStaticMeshComponent* C = FindOrCreateAdaptiveMeshHism(HismCache, FrontierSkirtPath))
			{
				return C;
			}
		}
		else if (bHeavyIndustrial)
		{
			if (UHierarchicalInstancedStaticMeshComponent* C = FindOrCreateAdaptiveMeshHism(HismCache, BatteredPlinthPath))
			{
				return C;
			}
			if (UHierarchicalInstancedStaticMeshComponent* C = FindOrCreateAdaptiveMeshHism(HismCache, ViaductPierPath))
			{
				return C;
			}
		}
		if (UHierarchicalInstancedStaticMeshComponent* C = FindOrCreateAdaptiveMeshHism(HismCache, BatteredPlinthPath))
		{
			return C;
		}
		if (UHierarchicalInstancedStaticMeshComponent* C = FindOrCreateAdaptiveMeshHism(HismCache, FrontierSkirtPath))
		{
			return C;
		}
		if (UHierarchicalInstancedStaticMeshComponent* C = FindOrCreateAdaptiveMeshHism(HismCache, RetainingWallPath))
		{
			return C;
		}
		return FindOrCreateAdaptiveMeshHism(HismCache, ViaductPierPath);
	};

	auto SampleGroundFastZM = [&](const FVector& SiteProbeCm) -> double
	{
		if (bHasTerraceField)
		{
			double TerraceH = 0.0;
			double TerraceW = 0.0;
			if (SampleTerraceLocalZM(SiteProbeCm, TerraceH, TerraceW) && TerraceW >= 0.985)
			{
				return TerraceH;
			}
		}
		return SamplePlanetTerrainLocalZM(HostPlanet, SiteWorldXf, SiteProbeCm);
	};

	for (const FPlacedModularPiece& Piece : PlacedModularPieces)
	{
		if (SpaceSiteAdaptiveDetail::IsExistingFoundationOrSupportPiece(Piece.BlockName)
			|| SpaceSiteAdaptiveDetail::IsNonGroundOrPropSkipForSkirt(Piece.BlockName)
			|| SpaceSiteAdaptiveDetail::IsAdaptiveRampOrStairPiece(Piece.BlockName)
			|| SpaceSiteAdaptiveDetail::IsAdaptiveWalkwayOrBridgePiece(Piece.BlockName))
		{
			continue;
		}
		// Leave cantilevered carrier arms/decks/prows open underneath for structural girder pylons.
		if (Piece.BlockName.Contains(TEXT("carrier_arm"), ESearchCase::IgnoreCase)
			|| Piece.BlockName.Contains(TEXT("carrier_deck"), ESearchCase::IgnoreCase)
			|| Piece.BlockName.Contains(TEXT("carrier_prow"), ESearchCase::IgnoreCase))
		{
			continue;
		}

		const FBox& Box = Piece.LocalScaledBoxCm;
		const FVector SizeCm = Box.GetSize();
		const double MaxHorizM = FMath::Max(SizeCm.X, SizeCm.Y) * 0.01;
		const double MinHorizM = FMath::Min(SizeCm.X, SizeCm.Y) * 0.01;
		if (MaxHorizM < 1.8 || MinHorizM < 0.45)
		{
			continue;
		}

		const FVector PieceLocCm = Piece.LocalTransform.GetLocation();
		const double FloorZM = PieceLocCm.Z * 0.01;
		const double MeshBottomZM = (PieceLocCm.Z + Box.Min.Z) * 0.01;
		double GroundDatumZM = 0.0;
		if (bHasTerraceField)
		{
			double TerraceW = 0.0;
			if (!SampleTerraceLocalZM(PieceLocCm, GroundDatumZM, TerraceW) || TerraceW < 0.5)
			{
				GroundDatumZM = SamplePlanetTerrainLocalZM(HostPlanet, SiteWorldXf, PieceLocCm);
			}
		}
		if ((FloorZM - GroundDatumZM) > MaxFoundationRiseM || (MeshBottomZM - GroundDatumZM) > MaxFoundationRiseM)
		{
			++SkippedUpperBays;
			continue;
		}

		const double Cx = Box.GetCenter().X;
		const double Cy = Box.GetCenter().Y;
		const double MinX = FMath::Lerp(Cx, Box.Min.X, 0.92);
		const double MaxX = FMath::Lerp(Cx, Box.Max.X, 0.92);
		const double MinY = FMath::Lerp(Cy, Box.Min.Y, 0.92);
		const double MaxY = FMath::Lerp(Cy, Box.Max.Y, 0.92);

		const FVector LocalProbes[5] = {
			FVector(Cx, Cy, 0.0),
			FVector(MinX, MinY, 0.0),
			FVector(MaxX, MinY, 0.0),
			FVector(MaxX, MaxY, 0.0),
			FVector(MinX, MaxY, 0.0),
		};

		double H[5];
		double HMin = 1.0e18;
		double HMax = -1.0e18;
		for (int32 i = 0; i < 5; ++i)
		{
			const FVector SiteProbeCm = Piece.LocalTransform.TransformPositionNoScale(LocalProbes[i]);
			H[i] = SampleGroundFastZM(SiteProbeCm);
			HMin = FMath::Min(HMin, H[i]);
			HMax = FMath::Max(HMax, H[i]);
		}

		// 1. Floating gap (> 0.15 m): instance a deep battered foundation skirt plunging to HMin - 1.50 m.
		if (MeshBottomZM - HMin > 0.15)
		{
			const bool bPieceFrontier = bFrontierSite
				|| Piece.BlockName.Contains(TEXT("fs_"), ESearchCase::IgnoreCase)
				|| Piece.BlockName.Contains(TEXT("sh2_"), ESearchCase::IgnoreCase)
				|| Piece.BlockName.Contains(TEXT("sh3_"), ESearchCase::IgnoreCase)
				|| Piece.BlockName.Contains(TEXT("oif_"), ESearchCase::IgnoreCase);
			UHierarchicalInstancedStaticMeshComponent* SkirtHism = ResolvePlinthHism(bPieceFrontier, MaxHorizM >= 14.0);
			if (SkirtHism && SkirtHism->GetStaticMesh())
			{
				const FBox SkirtBox = SkirtHism->GetStaticMesh()->GetBounds().GetBox();
				const double AnchorTopZM = (MeshBottomZM < FloorZM - 0.12)
					? FMath::Min(FloorZM - 0.10, MeshBottomZM + 0.18)
					: (FloorZM - 0.10 < MeshBottomZM ? MeshBottomZM + 0.02 : FloorZM - 0.10);
				const double TargetBotZM = HMin - 1.50;
				const double SpanHeightCm = FMath::Max((AnchorTopZM - TargetBotZM) * 100.0, 60.0);

				const double ScaleX = FMath::Clamp((SizeCm.X * 0.96) / FMath::Max(SkirtBox.GetSize().X, 10.0), 0.25, 16.0);
				const double ScaleY = FMath::Clamp((SizeCm.Y * 0.96) / FMath::Max(SkirtBox.GetSize().Y, 10.0), 0.25, 16.0);
				const double ScaleZ = FMath::Clamp(SpanHeightCm / FMath::Max(SkirtBox.GetSize().Z, 10.0), 0.10, 12.0);

				FVector SkirtPosCm = Piece.LocalTransform.TransformPositionNoScale(FVector(Cx, Cy, 0.0));
				SkirtPosCm.Z = AnchorTopZM * 100.0 - SkirtBox.Max.Z * ScaleZ;

				const FRotator FlatRot(0.0, Piece.LocalTransform.Rotator().Yaw, 0.0);
				const int32 SkirtInstIdx = SkirtHism->AddInstance(FTransform(FlatRot, SkirtPosCm, FVector(ScaleX, ScaleY, ScaleZ)), false);
				ApplyHismInstanceWeathering(
					SkirtHism,
					SkirtInstIdx,
					FoundationWeather,
					ComputeDeterministicWeatheringSeed(SiteKeyName, SkirtPosCm, SkirtInstIdx));
				++AutoFoundationSkirtsSpawned;
			}
		}

		// 2. Uphill terrain encroachment (> FloorZ + 0.25 m on an edge): emit an uphill retaining embankment curb.
		if (HMax > FloorZM + 0.25 && MaxHorizM >= 3.5 && MinHorizM >= 2.0)
		{
			struct FEdgeSpec
			{
				int32 CornerA;
				int32 CornerB;
				double EdgeLenCm;
				FVector MidLocalCm;
				double LocalEdgeYawDeg;
			};
			const FEdgeSpec Edges[4] = {
				{ 1, 2, SizeCm.X, FVector(Cx, Box.Min.Y - 65.0, 0.0), 0.0 },
				{ 2, 3, SizeCm.Y, FVector(Box.Max.X + 65.0, Cy, 0.0), 90.0 },
				{ 3, 4, SizeCm.X, FVector(Cx, Box.Max.Y + 65.0, 0.0), 180.0 },
				{ 4, 1, SizeCm.Y, FVector(Box.Min.X - 65.0, Cy, 0.0), 270.0 },
			};
			for (const FEdgeSpec& Edge : Edges)
			{
				if (Edge.EdgeLenCm < 350.0)
				{
					continue;
				}
				const double EdgeMaxH = FMath::Max(H[Edge.CornerA], H[Edge.CornerB]);
				if (EdgeMaxH <= FloorZM + 0.25)
				{
					continue;
				}
				const bool bUseWall16m = !bFrontierSite && Edge.EdgeLenCm >= 1000.0;
				UHierarchicalInstancedStaticMeshComponent* CurbHism = bUseWall16m
					? FindOrCreateAdaptiveMeshHism(HismCache, RetainingWallPath)
					: ResolvePlinthHism(true, false);
				if (!CurbHism)
				{
					CurbHism = ResolvePlinthHism(true, false);
				}
				if (CurbHism && CurbHism->GetStaticMesh())
				{
					const FBox CurbBox = CurbHism->GetStaticMesh()->GetBounds().GetBox();
					const double CurbTopZM = EdgeMaxH + 0.35;
					const double CurbBotZM = FloorZM - 1.50;
					const double CurbSpanCm = FMath::Max((CurbTopZM - CurbBotZM) * 100.0, 80.0);

					const double ScaleX = FMath::Clamp(Edge.EdgeLenCm / FMath::Max(CurbBox.GetSize().X, 50.0), 0.25, 10.0);
					const double ScaleY = bUseWall16m
						? 0.55
						: FMath::Clamp(140.0 / FMath::Max(CurbBox.GetSize().Y, 50.0), 0.25, 2.0);
					const double ScaleZ = FMath::Clamp(CurbSpanCm / FMath::Max(CurbBox.GetSize().Z, 50.0), 0.15, 6.0);

					FVector CurbPosCm = Piece.LocalTransform.TransformPositionNoScale(Edge.MidLocalCm);
					CurbPosCm.Z = CurbTopZM * 100.0 - CurbBox.Max.Z * ScaleZ;

					const FRotator CurbRot(0.0, Piece.LocalTransform.Rotator().Yaw + Edge.LocalEdgeYawDeg, 0.0);
					const int32 CurbInstIdx = CurbHism->AddInstance(FTransform(CurbRot, CurbPosCm, FVector(ScaleX, ScaleY, ScaleZ)), false);
					ApplyHismInstanceWeathering(
						CurbHism,
						CurbInstIdx,
						FoundationWeather,
						ComputeDeterministicWeatheringSeed(SiteKeyName, CurbPosCm, CurbInstIdx));
					++AutoFoundationSkirtsSpawned;
				}
			}
		}
	}
	if (bMedina)
	{
		UE_LOG(LogTemp, Display, TEXT("[site] Medina kept %d suspended bays clear of foundation skirts"), SkippedUpperBays);
	}
	for (const auto& CachePair : HismCache)
	{
		if (CachePair.Value)
		{
			CachePair.Value->MarkRenderStateDirty();
		}
	}
}

void ASpaceSite::BuildAdaptiveRampAndPadSupports(APlanetActor* HostPlanet)
{
	if (!HostPlanet || (PlacedModularPieces.IsEmpty() && ManualSupportPylons.IsEmpty()))
	{
		return;
	}

	const FTransform SiteWorldXf = GetActorTransform();
	const FString PylonPath = TEXT("/Game/Art/Modular/military_v4_5/SM_m45_viaduct_pier_64m");
	const FString TrussPath = TEXT("/Game/Art/Modular/MicroKit/SM_mk_warren_truss_4m");
	const FString BracePath = TEXT("/Game/Art/Modular/MicroKit/SM_mk_diag_blast_brace_4m");

	TMap<FString, UHierarchicalInstancedStaticMeshComponent*> HismCache;
	const FSpaceWeatheringValues SupportWeather = {
		SiteWeatheringValues[0], SiteWeatheringValues[1], SiteWeatheringValues[2],
		SiteWeatheringValues[3], SiteWeatheringValues[4]
	};

	// Collect already-authored viaduct piers so we never double-stack a pylon on top of an authored pier.
	TArray<FVector2D> ExistingPiersCm;
	for (const FPlacedModularPiece& Piece : PlacedModularPieces)
	{
		if (Piece.BlockName.Contains(TEXT("viaduct_pier"), ESearchCase::IgnoreCase))
		{
			const FVector Loc = Piece.LocalTransform.GetLocation();
			ExistingPiersCm.Add(FVector2D(Loc.X, Loc.Y));
		}
	}
	TArray<FVector2D> PlacedAutoPylonsCm;

	// 1. Spawn every explicitly authored manual support pylon from its deck_z down to TerrainLocalZM - 1.50 m.
	for (const FManualSupportPylon& ManualSpec : ManualSupportPylons)
	{
		const double ManualDeckZM = ManualSpec.SiteLocalTopCm.Z * 0.01;
		double ManualTerrainZM = 0.0;
		double ManualTerraceMaskW = 0.0;
		if (!bHasTerraceField || !SampleTerraceLocalZM(ManualSpec.SiteLocalTopCm, ManualTerrainZM, ManualTerraceMaskW) || ManualTerraceMaskW < 0.985)
		{
			ManualTerrainZM = SamplePlanetTerrainLocalZM(HostPlanet, SiteWorldXf, ManualSpec.SiteLocalTopCm);
		}
		const FAdaptiveSupportDropResult ManualDropRes = ComputeAdaptiveSupportDrop(
			ManualDeckZM, ManualTerrainZM, 64.0, 0.25, 1.50, 0.15, 1.80);
		if (!ManualDropRes.bNeedsSupport)
		{
			continue;
		}
		UHierarchicalInstancedStaticMeshComponent* ManualPylonHism = FindOrCreateAdaptiveMeshHism(HismCache, PylonPath);
		if (!ManualPylonHism || !ManualPylonHism->GetStaticMesh())
		{
			continue;
		}
		const FBox ManualPierBox = ManualPylonHism->GetStaticMesh()->GetBounds().GetBox();
		const double ManualPierHeightM = FMath::Max(ManualPierBox.GetSize().Z * 0.01, 1.0);
		const double ManualPierWidthCm = FMath::Max(FMath::Max(ManualPierBox.GetSize().X, ManualPierBox.GetSize().Y), 100.0);
		const double ManualScaleXY = FMath::Clamp((ManualSpec.WidthM * 100.0) / ManualPierWidthCm, 0.06, 1.0);
		const double ManualRequiredSpanM = ManualDropRes.DropM + 1.50 + 0.15;
		const double ManualScaleZ = FMath::Clamp(ManualRequiredSpanM / ManualPierHeightM, 0.025, 2.5);

		const FVector ManualPylonPosCm(
			ManualSpec.SiteLocalTopCm.X,
			ManualSpec.SiteLocalTopCm.Y,
			ManualDropRes.AnchorTopLocalZM * 100.0 - ManualPierBox.Max.Z * ManualScaleZ);
		const FRotator ManualPylonRot(0.0, ManualSpec.LocalYawDeg, 0.0);
		const int32 ManualPylonIdx = ManualPylonHism->AddInstance(FTransform(ManualPylonRot, ManualPylonPosCm, FVector(ManualScaleXY, ManualScaleXY, ManualScaleZ)), false);
		ApplyHismInstanceWeathering(
			ManualPylonHism,
			ManualPylonIdx,
			SupportWeather,
			ComputeDeterministicWeatheringSeed(SiteKeyName, ManualPylonPosCm, ManualPylonIdx));
		PlacedAutoPylonsCm.Add(FVector2D(ManualSpec.SiteLocalTopCm.X, ManualSpec.SiteLocalTopCm.Y));
		++AutoSupportPylonsSpawned;
	}

	// Manually authored hero bases (e.g. Cloudspire Garrison) can disable automatic scatter completely.
	if (!bAutoSupportPylons)
	{
		for (const auto& CachePair : HismCache)
		{
			if (CachePair.Value)
			{
				CachePair.Value->MarkRenderStateDirty();
			}
		}
		return;
	}

	auto HasNearbyPier = [&](const FVector2D& PtCm) -> bool
	{
		for (const FVector2D& Existing : ExistingPiersCm)
		{
			if (FVector2D::DistSquared(Existing, PtCm) < (450.0 * 450.0))
			{
				return true;
			}
		}
		for (const FVector2D& AutoP : PlacedAutoPylonsCm)
		{
			if (FVector2D::DistSquared(AutoP, PtCm) < (240.0 * 240.0))
			{
				return true;
			}
		}
		return false;
	};

	const UWorld* WorldPtr = GetWorld();

	for (const FPlacedModularPiece& Piece : PlacedModularPieces)
	{
		const bool bIsRamp = SpaceSiteAdaptiveDetail::IsAdaptiveRampOrStairPiece(Piece.BlockName);
		const bool bIsPad = SpaceSiteAdaptiveDetail::IsAdaptivePadOrCarrierPiece(Piece.BlockName);
		const bool bIsWalkway = SpaceSiteAdaptiveDetail::IsAdaptiveWalkwayOrBridgePiece(Piece.BlockName);
		if (!(bIsRamp || bIsPad || bIsWalkway))
		{
			continue;
		}
		if (bHasTerraceField
			&& (Piece.BlockName.Contains(TEXT("skybridge"), ESearchCase::IgnoreCase)
				|| Piece.BlockName.Contains(TEXT("skyvault"), ESearchCase::IgnoreCase)))
		{
			continue;
		}

		const FBox& Box = Piece.LocalScaledBoxCm;
		const FVector SizeCm = Box.GetSize();
		const bool bSpanAlongX = (SizeCm.X >= SizeCm.Y);
		const double SpanCm = bSpanAlongX ? SizeCm.X : SizeCm.Y;
		const double WidthCm = bSpanAlongX ? SizeCm.Y : SizeCm.X;
		if (SpanCm < 200.0)
		{
			continue;
		}

		const FVector CenterCm = Box.GetCenter();
		const double SpanCenter = bSpanAlongX ? CenterCm.X : CenterCm.Y;
		const double WidthCenter = bSpanAlongX ? CenterCm.Y : CenterCm.X;

		TArray<double> StationFracs;
		if (bIsRamp)
		{
			// Inset downhill/uphill ends + midpoint for ramps & grand stairs (never past tapered corners).
			StationFracs.Add(-0.34);
			StationFracs.Add(0.0);
			StationFracs.Add(0.34);
		}
		else
		{
			// Inset longitudinally to [-0.34..+0.34] so pylons never sit near tapered prow/deck corners.
			const int32 NumIntervals = FMath::Max(1, FMath::RoundToInt((SpanCm * 0.68) / 1400.0));
			StationFracs.Reserve(NumIntervals + 1);
			for (int32 s = 0; s <= NumIntervals; ++s)
			{
				const double Alpha = static_cast<double>(s) / static_cast<double>(NumIntervals);
				StationFracs.Add(FMath::Lerp(-0.34, 0.34, Alpha));
			}
		}

		const bool bIsSingleCarrierArm = Piece.BlockName.Contains(TEXT("single_wide_carrier_arm"), ESearchCase::IgnoreCase);
		TArray<double> LatOffsetsCm;
		if (bIsRamp || bIsSingleCarrierArm || WidthCm < 1600.0)
		{
			// Center pylons strictly on the centerline for ramps, single launch arms, and narrower decks.
			LatOffsetsCm.Add(0.0);
		}
		else
		{
			// Wide pads/decks (>= 16 m): inset laterally to +-0.26 * WidthCm (safely inside tapered edges).
			LatOffsetsCm.Add(-WidthCm * 0.26);
			LatOffsetsCm.Add(WidthCm * 0.26);
		}

		const double TargetPylonWidthCm = (bIsPad && LatOffsetsCm.Num() == 1)
			? FMath::Clamp(WidthCm * 0.24, 240.0, 620.0)
			: (bIsPad
				? FMath::Clamp(WidthCm * 0.16, 220.0, 520.0)
				: FMath::Clamp(WidthCm * 0.24, 110.0, 260.0));
		const FRotator FlatPieceRot(0.0, Piece.LocalTransform.Rotator().Yaw, 0.0);

		for (const double Frac : StationFracs)
		{
			const double LocalU = SpanCenter + Frac * SpanCm;
			struct FSpawnedLeg
			{
				bool bSpawned = false;
				FVector SitePosCm = FVector::ZeroVector;
				double DeckZM = 0.0;
				double DropM = 0.0;
			};
			FSpawnedLeg Legs[2];

			for (int32 LatIdx = 0; LatIdx < LatOffsetsCm.Num() && LatIdx < 2; ++LatIdx)
			{
				const double LocalV = WidthCenter + LatOffsetsCm[LatIdx];
				const FVector LocalUndersideCm = bSpanAlongX
					? FVector(LocalU, LocalV, Box.Min.Z)
					: FVector(LocalV, LocalU, Box.Min.Z);
				const FVector StationSiteLocalCm = Piece.LocalTransform.TransformPositionNoScale(LocalUndersideCm);
				const FVector2D StationXY(StationSiteLocalCm.X, StationSiteLocalCm.Y);
				if (HasNearbyPier(StationXY))
				{
					continue;
				}

				const double DeckUndersideZM = StationSiteLocalCm.Z * 0.01;
				double TerrainLocalZM = 0.0;
				double TerraceMaskW = 0.0;
				if (!bHasTerraceField || !SampleTerraceLocalZM(StationSiteLocalCm, TerrainLocalZM, TerraceMaskW) || TerraceMaskW < 0.985)
				{
					TerrainLocalZM = SamplePlanetTerrainLocalZM(HostPlanet, SiteWorldXf, StationSiteLocalCm);
				}

				// Mandatory overhead solid-structure check: trace upward from 50 cm below DeckUndersideZM
				// up to >= 240 cm above DeckUndersideZM against this site's own static meshes (ignoring
				// terrain/planet, NPCs, and adaptive foundations). If nothing belonging to this ASpaceSite
				// is hit directly overhead, skip the pylon so zero pylons can ever hold up empty air.
				double EffectiveDeckUndersideZM = DeckUndersideZM;
				if (WorldPtr)
				{
					FCollisionQueryParams OverheadQuery(FName(TEXT("SitePylonOverhead")), true);
					OverheadQuery.AddIgnoredActor(HostPlanet);
					for (AActor* Person : People)
					{
						if (IsValid(Person))
						{
							OverheadQuery.AddIgnoredActor(Person);
						}
					}
					for (UHierarchicalInstancedStaticMeshComponent* AdaptiveComp : AdaptiveFoundationComps)
					{
						if (IsValid(AdaptiveComp))
						{
							OverheadQuery.AddIgnoredComponent(AdaptiveComp);
						}
					}
					const double OverheadReachCm = FMath::Clamp(SizeCm.Z + 40.0, 240.0, 520.0);
					const FVector TraceStartLocalCm(StationSiteLocalCm.X, StationSiteLocalCm.Y, StationSiteLocalCm.Z - 50.0);
					const FVector TraceEndLocalCm(StationSiteLocalCm.X, StationSiteLocalCm.Y, StationSiteLocalCm.Z + OverheadReachCm);
					const FVector TraceStartWorldCm = SiteWorldXf.TransformPositionNoScale(TraceStartLocalCm);
					const FVector TraceEndWorldCm = SiteWorldXf.TransformPositionNoScale(TraceEndLocalCm);
					FHitResult OverheadHit;
					const bool bHitOwnStructure = WorldPtr->LineTraceSingleByChannel(
						OverheadHit, TraceStartWorldCm, TraceEndWorldCm, ECC_Visibility, OverheadQuery)
						&& OverheadHit.GetActor() == this;
					if (!bHitOwnStructure)
					{
						continue;
					}
					if (!OverheadHit.bStartPenetrating)
					{
						const FVector HitLocalCm = SiteWorldXf.InverseTransformPositionNoScale(OverheadHit.ImpactPoint);
						EffectiveDeckUndersideZM = FMath::Clamp(
							HitLocalCm.Z * 0.01,
							DeckUndersideZM,
							DeckUndersideZM + OverheadReachCm * 0.01);
					}
				}

				const FAdaptiveSupportDropResult DropRes = ComputeAdaptiveSupportDrop(
					EffectiveDeckUndersideZM, TerrainLocalZM, 64.0, 0.25, 1.50, 0.15, 1.80);
				if (!DropRes.bNeedsSupport)
				{
					continue;
				}

				UHierarchicalInstancedStaticMeshComponent* PylonHism = FindOrCreateAdaptiveMeshHism(HismCache, PylonPath);
				if (!PylonHism || !PylonHism->GetStaticMesh())
				{
					continue;
				}
				const FBox PierBox = PylonHism->GetStaticMesh()->GetBounds().GetBox();
				const double PierHeightM = FMath::Max(PierBox.GetSize().Z * 0.01, 1.0);
				const double PierWidthCm = FMath::Max(FMath::Max(PierBox.GetSize().X, PierBox.GetSize().Y), 100.0);
				const double ScaleXY = FMath::Clamp(TargetPylonWidthCm / PierWidthCm, 0.06, 0.55);
				const double RequiredSpanM = DropRes.DropM + 1.50 + 0.15;
				const double ScaleZ = FMath::Clamp(RequiredSpanM / PierHeightM, 0.025, 2.5);

				const FVector PylonPosCm(
					StationSiteLocalCm.X,
					StationSiteLocalCm.Y,
					DropRes.AnchorTopLocalZM * 100.0 - PierBox.Max.Z * ScaleZ);
				const int32 PylonInstIdx = PylonHism->AddInstance(FTransform(FlatPieceRot, PylonPosCm, FVector(ScaleXY, ScaleXY, ScaleZ)), false);
				ApplyHismInstanceWeathering(
					PylonHism,
					PylonInstIdx,
					SupportWeather,
					ComputeDeterministicWeatheringSeed(SiteKeyName, PylonPosCm, PylonInstIdx));
				PlacedAutoPylonsCm.Add(StationXY);
				++AutoSupportPylonsSpawned;

				Legs[LatIdx].bSpawned = true;
				Legs[LatIdx].SitePosCm = StationSiteLocalCm;
				Legs[LatIdx].DeckZM = EffectiveDeckUndersideZM;
				Legs[LatIdx].DropM = DropRes.DropM;
			}

			// Deep drops (> 1.8 m) with paired port/starboard pylons get transverse Warren truss cross-bracing
			// plus inward diagonal knee braces locked into the deck underside!
			if (LatOffsetsCm.Num() == 2 && Legs[0].bSpawned && Legs[1].bSpawned
				&& FMath::Min(Legs[0].DropM, Legs[1].DropM) > 1.80)
			{
				const FVector DeltaPortToStbd = Legs[1].SitePosCm - Legs[0].SitePosCm;
				const double HorizSpanCm = FVector2D(DeltaPortToStbd.X, DeltaPortToStbd.Y).Size();
				if (HorizSpanCm > 120.0)
				{
					if (UHierarchicalInstancedStaticMeshComponent* TrussHism = FindOrCreateAdaptiveMeshHism(HismCache, TrussPath))
					{
						if (UStaticMesh* TrussMesh = TrussHism->GetStaticMesh())
						{
							const FBox TrussBox = TrussMesh->GetBounds().GetBox();
							const double TrussLenCm = FMath::Max(TrussBox.GetSize().X, 100.0);
							const double ScaleX = FMath::Clamp(HorizSpanCm / TrussLenCm, 0.30, 12.0);
							const double ScaleYZ = FMath::Clamp(TargetPylonWidthCm / 180.0, 0.45, 1.80);
							const double MinDeckZM = FMath::Min(Legs[0].DeckZM, Legs[1].DeckZM);
							const double MinDropM = FMath::Min(Legs[0].DropM, Legs[1].DropM);
							const double MidZCm = (MinDeckZM - MinDropM * 0.45) * 100.0;
							const FVector MidPosCm(
								(Legs[0].SitePosCm.X + Legs[1].SitePosCm.X) * 0.5,
								(Legs[0].SitePosCm.Y + Legs[1].SitePosCm.Y) * 0.5,
								MidZCm);
							const double TrussYawDeg = FMath::RadiansToDegrees(FMath::Atan2(DeltaPortToStbd.Y, DeltaPortToStbd.X));
							const int32 TrussInstIdx = TrussHism->AddInstance(
								FTransform(FRotator(0.0, TrussYawDeg, 0.0), MidPosCm, FVector(ScaleX, ScaleYZ, ScaleYZ)),
								false);
							ApplyHismInstanceWeathering(
								TrussHism,
								TrussInstIdx,
								SupportWeather,
								ComputeDeterministicWeatheringSeed(SiteKeyName, MidPosCm, TrussInstIdx));
						}
					}

					if (UHierarchicalInstancedStaticMeshComponent* BraceHism = FindOrCreateAdaptiveMeshHism(HismCache, BracePath))
					{
						if (UStaticMesh* BraceMesh = BraceHism->GetStaticMesh())
						{
							const FBox BraceBox = BraceMesh->GetBounds().GetBox();
							const double BraceNomHM = FMath::Max(BraceBox.GetSize().Z * 0.01, 1.0);
							const FVector2D PortToStbdDir = FVector2D(DeltaPortToStbd.X, DeltaPortToStbd.Y) / HorizSpanCm;

							for (int32 Side = 0; Side < 2; ++Side)
							{
								const FVector2D InwardDir = (Side == 0) ? PortToStbdDir : -PortToStbdDir;
								const double BraceHeightM = FMath::Clamp(Legs[Side].DropM * 0.55, 1.2, 4.0);
								const double BraceScale = FMath::Clamp(BraceHeightM / BraceNomHM, 0.40, 1.60);
								// SM_mk_diag_blast_brace_4m climbs along local -Y in UE; align -Y' with InwardDir.
								const double BraceYawDeg = FMath::RadiansToDegrees(FMath::Atan2(InwardDir.X, -InwardDir.Y));
								const FVector BracePosCm(
									Legs[Side].SitePosCm.X,
									Legs[Side].SitePosCm.Y,
									(Legs[Side].DeckZM + 0.10) * 100.0 - BraceBox.Max.Z * BraceScale);
								const int32 BraceInstIdx = BraceHism->AddInstance(
									FTransform(FRotator(0.0, BraceYawDeg, 0.0), BracePosCm, FVector(BraceScale)),
									false);
								ApplyHismInstanceWeathering(
									BraceHism,
									BraceInstIdx,
									SupportWeather,
									ComputeDeterministicWeatheringSeed(SiteKeyName, BracePosCm, BraceInstIdx));
							}
						}
					}
				}
			}
		}
	}
	for (const auto& CachePair : HismCache)
	{
		if (CachePair.Value)
		{
			CachePair.Value->MarkRenderStateDirty();
		}
	}
}

bool ASpaceSite::Exists(const FString& Name)
{
	const FString Path = ReportPath(Name);
	if (!FPaths::FileExists(Path))
	{
		return false;
	}
	// Legacy monolithic site model or legacy building blocks.
	if (FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(MeshPath(Name, TEXT(""))))
		|| FPackageName::DoesPackageExist(TEXT("/Game/Blocks/SM_slab_tile")))
	{
		return true;
	}
	// Native UE 5.8 Nanite modular site v2: check schema and at least one referenced StaticMesh (or engine fallback).
	FString Text;
	TSharedPtr<FJsonObject> Report;
	if (!FFileHelper::LoadFileToString(Text, *Path)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Report)
		|| !Report.IsValid())
	{
		return false;
	}
	FString Schema;
	if (!Report->TryGetStringField(TEXT("schema"), Schema) || Schema != TEXT("spacegame_modular_site_v2"))
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* BlockNames = nullptr;
	if (Report->TryGetArrayField(TEXT("blocks"), BlockNames))
	{
		FString Resolved;
		for (const TSharedPtr<FJsonValue>& Val : *BlockNames)
		{
			if (Val.IsValid() && ResolveDirectMeshPath(Val->AsString(), Resolved))
			{
				return true;
			}
		}
	}
	return FPackageName::DoesPackageExist(TEXT("/Engine/BasicShapes/Cube"));
}

bool ASpaceSite::BuildBlocks(const TSharedPtr<FJsonObject>& Report)
{
	const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* PaletteNames = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Laid = nullptr;
	if (!Report->TryGetArrayField(TEXT("blocks"), Names)
		|| !Report->TryGetArrayField(TEXT("palette_names"), PaletteNames)
		|| !Report->TryGetArrayField(TEXT("instances"), Laid))
	{
		UE_LOG(LogTemp, Warning, TEXT("Site: report is missing blocks, palette_names, or instances"));
		return false;
	}

	FString Schema;
	const bool bModularV2 = Report->TryGetStringField(TEXT("schema"), Schema) && Schema == TEXT("spacegame_modular_site_v2");
	bIsModularV2 = bModularV2;
	bIsOpenPitMine = false;
	{
		const TSharedPtr<FJsonObject>* CountsObj = nullptr;
		double MinePitCount = 0.0;
		if (Report->TryGetObjectField(TEXT("counts"), CountsObj) && CountsObj && (*CountsObj).IsValid()
			&& (*CountsObj)->TryGetNumberField(TEXT("mine_pit_instances"), MinePitCount) && MinePitCount >= 16.0)
		{
			bIsOpenPitMine = true;
		}
		else
		{
			for (const TCHAR* Key : {TEXT("archetype"), TEXT("kind"), TEXT("town_kind"), TEXT("title")})
			{
				FString Val;
				if (Report->TryGetStringField(Key, Val))
				{
					const FString L = Val.ToLower();
					if (L.Contains(TEXT("mine")) || L.Contains(TEXT("quarry")) || L.Contains(TEXT("pit")) || L.Contains(TEXT("excavation")))
					{
						bIsOpenPitMine = true;
						break;
					}
				}
			}
		}
	}
	bool bNeedsLegacyPalettes = false;
	for (const TSharedPtr<FJsonValue>& PalVal : *PaletteNames)
	{
		if (PalVal.IsValid() && !IsNativePalette(PalVal->AsString()))
		{
			bNeedsLegacyPalettes = true;
			break;
		}
	}

	// What each role is made of when a legacy palette does not say: the blocks' own catalogue.
	FString Text;
	TSharedPtr<FJsonObject> Catalogue;
	const TSharedPtr<FJsonObject>* Roles = nullptr;
	const TSharedPtr<FJsonObject>* Palettes = nullptr;
	Report->TryGetObjectField(TEXT("palettes"), Palettes);
	UMaterialInterface* Parent = bNeedsLegacyPalettes
		? LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Blocks/M_Block.M_Block"))
		: nullptr;
	const bool bHasCatalogue = Parent != nullptr
		&& FFileHelper::LoadFileToString(Text, *(FPaths::ProjectContentDir() / TEXT("Blocks/blocks.json")))
		&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Catalogue)
		&& Catalogue.IsValid()
		&& Catalogue->TryGetObjectField(TEXT("roles"), Roles);

	if (bNeedsLegacyPalettes && (!bHasCatalogue || !Palettes))
	{
		UE_LOG(LogTemp, Warning, TEXT("Site: the building blocks have not been built; run Tools/ue.py content"));
		return false;
	}

	// Resolve live 4-tier procedural weathering context for this site (biome + wealth/seediness/industrial + districts).
	const FSpaceWeatheringProfileCache& WeatherCache = GetWeatheringProfileCache();
	FString ResolvedSiteBiome = TEXT("temperate");
	{
		FString BiomeHint;
		if (SitePlace == FSpaceSystem::Kharis)
		{
			BiomeHint = TEXT("arid");
		}
		else if (SitePlace == FSpaceSystem::Cinder || SitePlace == FSpaceSystem::Kiln)
		{
			BiomeHint = TEXT("volcanic");
		}
		else if (SitePlace == FSpaceSystem::Vesper || SitePlace == FSpaceSystem::Hale)
		{
			BiomeHint = TEXT("arctic");
		}
		else if (SitePlace == FSpaceSystem::Pelagos)
		{
			BiomeHint = TEXT("oceanic");
		}
		if (BiomeHint.IsEmpty())
		{
			FString FieldStr;
			if (Report->TryGetStringField(TEXT("climate"), FieldStr) && !FieldStr.IsEmpty())
			{
				BiomeHint = FieldStr;
			}
			else if (Report->TryGetStringField(TEXT("planet"), FieldStr) && !FieldStr.IsEmpty())
			{
				BiomeHint = FieldStr;
			}
			else if (Report->TryGetStringField(TEXT("biome_target"), FieldStr) && !FieldStr.IsEmpty())
			{
				BiomeHint = FieldStr;
			}
			else
			{
				BiomeHint = SiteKeyName;
			}
		}
		ResolvedSiteBiome = CanonicalWeatheringBiome(BiomeHint);
	}
	SiteWeatheringBiome = ResolvedSiteBiome;

	// Map every legacy /Game/Blocks palette + role directly to verified cooked PBR Material Instances
	// (/Game/Materials/PBR/Instances/MI_*) so Frosthold, Tidewatch, and all legacy block sites render
	// with crisp multi-material PBR instead of flat M_Block MIDs (eliminating all 300 legacy surfaces).
	auto ResolveLegacyPbrMaterial = [&](const FString& Palette, const FString& Role) -> UMaterialInterface*
	{
		const FString PalLow = Palette.ToLower();
		const FString RoleLow = Role.ToLower();
		const bool bArctic = (ResolvedSiteBiome == TEXT("arctic"));
		const bool bArid = (ResolvedSiteBiome == TEXT("arid"));
		const bool bVolcanic = (ResolvedSiteBiome == TEXT("volcanic"));
		const bool bWorn = PalLow.Contains(TEXT("worn")) || PalLow.Contains(TEXT("rust")) || PalLow.Contains(TEXT("dust"));

		const TCHAR* AssetPath = nullptr;
		if (RoleLow == TEXT("k_lamp"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_WarmLantern.MI_Emissive_WarmLantern");
		}
		else if (RoleLow == TEXT("k_panel"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_CyanHolo.MI_Emissive_CyanHolo");
		}
		else if (RoleLow == TEXT("k_window"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_WarmWindow.MI_Emissive_WarmWindow");
		}
		else if (RoleLow == TEXT("k_sign"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Cyan.MI_Emissive_Cyan");
		}
		else if (RoleLow == TEXT("k_beacon"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_RedAlert.MI_Emissive_RedAlert");
		}
		else if (RoleLow == TEXT("k_flame"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Amber.MI_Emissive_Amber");
		}
		else if (RoleLow == TEXT("k_plasma"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_BioTeal.MI_Emissive_BioTeal");
		}
		else if (RoleLow == TEXT("k_wall"))
		{
			if (PalLow.Contains(TEXT("white")) || PalLow.Contains(TEXT("ivory")))
			{
				AssetPath = bArctic
					? TEXT("/Game/Materials/PBR/Instances/MI_CivicTitanium_Arctic_Pristine.MI_CivicTitanium_Arctic_Pristine")
					: TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCHull_ChalkLight.MI_PBR_SCHull_ChalkLight");
			}
			else if (PalLow.Contains(TEXT("teal")) || PalLow.Contains(TEXT("cobalt")))
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCHull_PolarisBlue.MI_PBR_SCHull_PolarisBlue");
			}
			else if (PalLow.Contains(TEXT("olive")) || PalLow.Contains(TEXT("green")))
			{
				AssetPath = bArctic
					? TEXT("/Game/Materials/PBR/Instances/MI_MilitaryArmor_Arctic_Frontier.MI_MilitaryArmor_Arctic_Frontier")
					: TEXT("/Game/Materials/PBR/Instances/MI_PBR_OliveArmor.MI_PBR_OliveArmor");
			}
			else if (PalLow.Contains(TEXT("rust")))
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_CorrugatedRust.MI_PBR_CorrugatedRust");
			}
			else if (PalLow.Contains(TEXT("sand")) || PalLow.Contains(TEXT("dust")) || PalLow.Contains(TEXT("ochre")))
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmSandstone.MI_PBR_WarmSandstone");
			}
			else if (PalLow.Contains(TEXT("bronze")))
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_CopperBrass.MI_PBR_CopperBrass");
			}
			else if (PalLow.Contains(TEXT("obsidian")) || PalLow.Contains(TEXT("slate")))
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_DarkSlateMetal.MI_PBR_DarkSlateMetal");
			}
			else if (PalLow.Contains(TEXT("station")))
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_BrushedTitanium.MI_PBR_BrushedTitanium");
			}
			else
			{
				AssetPath = bArctic
					? TEXT("/Game/Materials/PBR/Instances/MI_CivicTitanium_Arctic_Frontier.MI_CivicTitanium_Arctic_Frontier")
					: TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCHull_TitaniumSlate.MI_PBR_SCHull_TitaniumSlate");
			}
		}
		else if (RoleLow == TEXT("k_wall2"))
		{
			AssetPath = bArctic
				? TEXT("/Game/Materials/PBR/Instances/MI_IndustrialSteel_Arctic_Frontier.MI_IndustrialSteel_Arctic_Frontier")
				: (bWorn
					? TEXT("/Game/Materials/PBR/Instances/MI_PBR_CorrugatedRust.MI_PBR_CorrugatedRust")
					: TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCHull_GunshipDark.MI_PBR_SCHull_GunshipDark"));
		}
		else if (RoleLow == TEXT("k_inner"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_WallMatteLight.MI_PBR_SCInt_WallMatteLight");
		}
		else if (RoleLow == TEXT("k_frame"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_ForgedGunmetal.MI_PBR_ForgedGunmetal");
		}
		else if (RoleLow == TEXT("k_trim"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCGreeble_Trim.MI_PBR_SCGreeble_Trim");
		}
		else if (RoleLow == TEXT("k_roof"))
		{
			AssetPath = bArctic
				? TEXT("/Game/Materials/PBR/Instances/MI_IndustrialSteel_Arctic_Frontier.MI_IndustrialSteel_Arctic_Frontier")
				: TEXT("/Game/Materials/PBR/Instances/MI_PBR_AerospacePanel.MI_PBR_AerospacePanel");
		}
		else if (RoleLow == TEXT("k_floor"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_FloorDeckMatte.MI_PBR_SCInt_FloorDeckMatte");
		}
		else if (RoleLow == TEXT("k_base"))
		{
			if (PalLow.Contains(TEXT("sand")) || PalLow.Contains(TEXT("white")) || PalLow.Contains(TEXT("fine")))
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_LimestoneClad.MI_PBR_LimestoneClad");
			}
			else if (bArctic)
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_BrutalistConcrete_Arctic_Frontier.MI_BrutalistConcrete_Arctic_Frontier");
			}
			else if (bArid)
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmSandstone.MI_PBR_WarmSandstone");
			}
			else
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_ConcreteBrutalist.MI_PBR_ConcreteBrutalist");
			}
		}
		else if (RoleLow == TEXT("k_base2"))
		{
			AssetPath = PalLow.Contains(TEXT("fine"))
				? TEXT("/Game/Materials/PBR/Instances/MI_PBR_PadTarmac.MI_PBR_PadTarmac")
				: TEXT("/Game/Materials/PBR/Instances/MI_PBR_AsphaltPad.MI_PBR_AsphaltPad");
		}
		else if (RoleLow == TEXT("k_accent"))
		{
			if (PalLow.Contains(TEXT("teal")) || PalLow.Contains(TEXT("cobalt")))
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_AccentTeal.MI_PBR_AccentTeal");
			}
			else if (PalLow.Contains(TEXT("rust")) || bVolcanic)
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_AccentRed.MI_PBR_AccentRed");
			}
			else
			{
				AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_IndustrialAmber.MI_PBR_IndustrialAmber");
			}
		}
		else if (RoleLow == TEXT("k_metal"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_BrushedTitanium.MI_PBR_BrushedTitanium");
		}
		else if (RoleLow == TEXT("k_dark"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_DarkRecess.MI_PBR_DarkRecess");
		}
		else if (RoleLow == TEXT("k_tank"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCHull_AurelianChalk.MI_PBR_SCHull_AurelianChalk");
		}
		else if (RoleLow == TEXT("k_pipe"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_CopperBrass.MI_PBR_CopperBrass");
		}
		else if (RoleLow == TEXT("k_fabric"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_CanvasTarp.MI_PBR_CanvasTarp");
		}
		else if (RoleLow == TEXT("k_wood"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmWood.MI_PBR_WarmWood");
		}
		else if (RoleLow == TEXT("k_paint"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCHull_ChalkLight.MI_PBR_SCHull_ChalkLight");
		}
		else if (RoleLow == TEXT("k_hazard"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_HazardYellow.MI_PBR_HazardYellow");
		}
		else if (RoleLow == TEXT("k_plant"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_FoliageGreen.MI_PBR_FoliageGreen");
		}
		else if (RoleLow == TEXT("k_soil"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_DesertDirt.MI_PBR_DesertDirt");
		}
		else if (RoleLow == TEXT("k_stock"))
		{
			AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_PBR_WeatheredWood.MI_PBR_WeatheredWood");
		}
		else
		{
			AssetPath = bArctic
				? TEXT("/Game/Materials/PBR/Instances/MI_CivicTitanium_Arctic_Frontier.MI_CivicTitanium_Arctic_Frontier")
				: TEXT("/Game/Materials/PBR/Instances/MI_PBR_PaintedSteel.MI_PBR_PaintedSteel");
		}

		return AssetPath ? ResolveStreamedInteriorMaterial(AssetPath) : nullptr;
	};

	TMap<FString, UMaterialInterface*> ArchParents;
	const auto ParentForRole = [&](const FString& Role, const double Metallic) -> UMaterialInterface*
	{
		FString Arch = TEXT("armor_plate");
		if (Role == TEXT("k_base") || Role == TEXT("k_soil"))
		{
			Arch = TEXT("concrete_slab");
		}
		else if (Role == TEXT("k_base2"))
		{
			Arch = TEXT("tarmac_deck");
		}
		else if (Role == TEXT("k_floor"))
		{
			Arch = TEXT("deck_grate");
		}
		else if (Role == TEXT("k_inner") || Role == TEXT("k_wood"))
		{
			Arch = TEXT("interior_panel");
		}
		else if (Role == TEXT("k_fabric"))
		{
			Arch = TEXT("fabric_weave");
		}
		else if (Role == TEXT("k_wall2") || Role == TEXT("k_roof") || Role == TEXT("k_tank"))
		{
			Arch = TEXT("corrugated_clad");
		}
		else if (Role == TEXT("k_metal") || Role == TEXT("k_pipe") || Role == TEXT("k_frame") || Metallic >= 0.72)
		{
			Arch = TEXT("brushed_metal");
		}
		if (UMaterialInterface** Cached = ArchParents.Find(Arch))
		{
			return *Cached;
		}
		UMaterialInterface* Loaded = LoadObject<UMaterialInterface>(nullptr, *FString::Printf(TEXT("/Game/Blocks/M_Block_%s.M_Block_%s"), *Arch, *Arch));
		UMaterialInterface* Chosen = Loaded ? Loaded : Parent;
		ArchParents.Add(Arch, Chosen);
		return Chosen;
	};
	TMap<FString, UMaterialInstanceDynamic*> Looks;
	const auto LookFor = [&](const FString& Palette, const FString& Role, bool& bOutUsedPbr) -> UMaterialInterface*
	{
		if (UMaterialInterface* PbrMat = ResolveLegacyPbrMaterial(Palette, Role))
		{
			bOutUsedPbr = true;
			return PbrMat;
		}
		bOutUsedPbr = false;
		if (!bHasCatalogue || !Roles || !Palettes)
		{
			return nullptr;
		}
		const FString Key = Palette + TEXT(":") + Role;
		if (UMaterialInstanceDynamic** Found = Looks.Find(Key))
		{
			return *Found;
		}
		// Emergency fallback if cooked PBR MI assets are unavailable.
		FVector Base(0.3, 0.3, 0.3), Glow = FVector::ZeroVector;
		double Metallic = 0.0, Roughness = 0.5, Paint = 0.0;
		bool bGlows = false;
		const TSharedPtr<FJsonObject>* Own = nullptr;
		const TSharedPtr<FJsonObject>* Of = nullptr;
		for (const TSharedPtr<FJsonObject>* From : {(*Roles)->TryGetObjectField(Role, Own) ? Own : nullptr,
			(*Palettes)->TryGetObjectField(Palette, Of) && (*Of)->TryGetObjectField(Role, Own) ? Own : nullptr})
		{
			if (!From)
			{
				continue;
			}
			Triple(*From, TEXT("base_color"), Base);
			(*From)->TryGetNumberField(TEXT("metallic"), Metallic);
			(*From)->TryGetNumberField(TEXT("roughness"), Roughness);
			(*From)->TryGetNumberField(TEXT("paint"), Paint);
			bGlows = Triple(*From, TEXT("glow_nits"), Glow) || bGlows;
		}
		const double Top = Base.GetMax();
		if (!bGlows && Metallic < 0.5 && Top > 0.16)
		{
			Base *= (0.16 + (Top - 0.16) * 0.3) / Top;
		}
		UMaterialInstanceDynamic* Made = UMaterialInstanceDynamic::Create(ParentForRole(Role, Metallic), this);
		Made->SetVectorParameterValue(TEXT("Base"), FLinearColor(Base));
		Made->SetVectorParameterValue(TEXT("MetalRough"), FLinearColor(static_cast<float>(Metallic), static_cast<float>(Roughness), 0.f));
		Made->SetScalarParameterValue(TEXT("Paint"), static_cast<float>(Paint));
		Made->SetVectorParameterValue(TEXT("Glow"), bGlows ? FLinearColor(Glow) : FLinearColor::Black);
		BlockLooks.Add(Made);
		Looks.Add(Key, Made);
		return Made;
	};

	float SiteBaseWealth = 0.56f;
	float SiteBaseSeediness = 0.32f;
	float SiteBaseIndustrial = 0.28f;
	{
		double WealthNum = 0.0;
		FString WealthStr;
		if (Report->TryGetNumberField(TEXT("wealth"), WealthNum))
		{
			if (WealthNum <= 1.0)
			{
				SiteBaseWealth = FMath::Clamp(static_cast<float>(WealthNum), 0.0f, 1.0f);
			}
			else if (WealthNum <= 1.5)
			{
				SiteBaseWealth = 0.22f;
			}
			else if (WealthNum <= 2.5)
			{
				SiteBaseWealth = 0.56f;
			}
			else
			{
				SiteBaseWealth = 0.82f;
			}
		}
		else if (Report->TryGetStringField(TEXT("wealth"), WealthStr))
		{
			const FString Wl = WealthStr.ToLower();
			if (Wl.Contains(TEXT("pristine")) || Wl.Contains(TEXT("luxury")) || Wl.Contains(TEXT("high")))
			{
				SiteBaseWealth = 0.92f;
			}
			else if (Wl.Contains(TEXT("prosper")) || Wl.Contains(TEXT("wealth")))
			{
				SiteBaseWealth = 0.78f;
			}
			else if (Wl.Contains(TEXT("poor")) || Wl.Contains(TEXT("slum")))
			{
				SiteBaseWealth = 0.20f;
			}
			else if (Wl.Contains(TEXT("derelict")) || Wl.Contains(TEXT("ruin")))
			{
				SiteBaseWealth = 0.10f;
			}
			else
			{
				SiteBaseWealth = 0.52f;
			}
		}
		SiteBaseSeediness = FMath::Clamp((1.0f - SiteBaseWealth) * 0.78f, 0.04f, 0.92f);
		double SeedinessNum = 0.0;
		if (Report->TryGetNumberField(TEXT("seediness"), SeedinessNum))
		{
			SiteBaseSeediness = FMath::Clamp(static_cast<float>(SeedinessNum), 0.0f, 1.0f);
		}
		double IndNum = 0.0;
		if (Report->TryGetNumberField(TEXT("industrial_density"), IndNum))
		{
			SiteBaseIndustrial = FMath::Clamp(static_cast<float>(IndNum), 0.0f, 1.0f);
		}
		FString WearStr;
		if (Report->TryGetStringField(TEXT("wear"), WearStr))
		{
			const FString WearLow = WearStr.ToLower();
			if (WearLow.Contains(TEXT("extreme")) || WearLow.Contains(TEXT("derelict")))
			{
				SiteBaseSeediness = FMath::Max(SiteBaseSeediness, 0.86f);
			}
			else if (WearLow.Contains(TEXT("heavy")))
			{
				SiteBaseSeediness = FMath::Max(SiteBaseSeediness, 0.64f);
			}
			else if (WearLow.Contains(TEXT("low")) || WearLow.Contains(TEXT("clean")))
			{
				SiteBaseSeediness = FMath::Min(SiteBaseSeediness, 0.14f);
			}
		}
		for (const TCHAR* HintKey : { TEXT("archetype"), TEXT("kind"), TEXT("town_kind"), TEXT("visual_theme") })
		{
			FString HintVal;
			if (Report->TryGetStringField(HintKey, HintVal) && !HintVal.IsEmpty())
			{
				AdjustWeatheringFactorsFromTokens(HintVal, SiteBaseWealth, SiteBaseSeediness, SiteBaseIndustrial);
			}
		}
	}

	const FSpaceWeatheringValues SiteDefaultWeathering = ComputeWeatheringProfileValues(
		SiteBaseWealth, SiteBaseSeediness, SiteBaseIndustrial, ResolvedSiteBiome, false);
	SiteWeatheringValues[0] = SiteDefaultWeathering.DirtGrime;
	SiteWeatheringValues[1] = SiteDefaultWeathering.SandblastWear;
	SiteWeatheringValues[2] = SiteDefaultWeathering.OilRustStreaks;
	SiteWeatheringValues[3] = SiteDefaultWeathering.WetPuddleSheen;
	SiteWeatheringValues[4] = SiteDefaultWeathering.FloorScuffDust;

	FSpaceMeridianDistricts MeridianDistricts;
	const bool bDistrictFinish = SiteKeyName == TEXT("meridian_next_v2")
		&& !FParse::Param(FCommandLine::Get(),TEXT("NoMeridianWear")) && MeridianDistricts.Build(Report);
	const bool bWardMaterials = bDistrictFinish && SpaceMeridianQuarters::FullDistricts()
		&& !FParse::Param(FCommandLine::Get(), TEXT("PriorMeridianWear"));
	const bool bStreetFinish = bWardMaterials && !FParse::Param(FCommandLine::Get(), TEXT("PriorMeridianPatina"));
	const auto* StreetBiome = WeatherCache.Biomes.Find(ResolvedSiteBiome);
	const float StreetWetLimit = (ResolvedSiteBiome == TEXT("arid") || ResolvedSiteBiome == TEXT("volcanic"))
		? 0.f : (StreetBiome ? StreetBiome->WetCap : .96f);
	int32 DistrictSamples=0, ShelteredSamples=0, CleanSamples=0, PavementSamples=0;
	TArray<FSiteWeatheringDistrict> WeatherDistricts;
	{
		const TArray<TSharedPtr<FJsonValue>>* DistrictsArr = nullptr;
		if (Report->TryGetArrayField(TEXT("districts"), DistrictsArr) && DistrictsArr)
		{
			for (const TSharedPtr<FJsonValue>& DistVal : *DistrictsArr)
			{
				const TSharedPtr<FJsonObject> DObj = DistVal.IsValid() ? DistVal->AsObject() : nullptr;
				FVector DistCentreM;
				if (!DObj.IsValid()) { continue; }
				if (!Triple(DObj, TEXT("centre"), DistCentreM))
				{
					const TArray<TSharedPtr<FJsonValue>>* XY=nullptr;
					if (!DObj->TryGetArrayField(TEXT("center"),XY) || XY->Num()<2
						|| !(*XY)[0]->TryGetNumber(DistCentreM.X) || !(*XY)[1]->TryGetNumber(DistCentreM.Y))
					{
						continue;
					}
					DistCentreM.Z=0.;
				}
				FSiteWeatheringDistrict Dist;
				Dist.CentreM = FVector2D(DistCentreM.X, DistCentreM.Y);
				Dist.Wealth = SiteBaseWealth;
				Dist.Seediness = SiteBaseSeediness;
				Dist.IndustrialDensity = SiteBaseIndustrial;
				double DistNum = 0.0;
				if (DObj->TryGetNumberField(TEXT("wealth"), DistNum)) { Dist.Wealth = FMath::Clamp(static_cast<float>(DistNum), 0.0f, 1.0f); }
				if (DObj->TryGetNumberField(TEXT("seediness"), DistNum)) { Dist.Seediness = FMath::Clamp(static_cast<float>(DistNum), 0.0f, 1.0f); }
				if (DObj->TryGetNumberField(TEXT("industrial_density"), DistNum)) { Dist.IndustrialDensity = FMath::Clamp(static_cast<float>(DistNum), 0.0f, 1.0f); }
				FString DistTag;
				if (DObj->TryGetStringField(TEXT("id"), DistTag)) { AdjustWeatheringFactorsFromTokens(DistTag, Dist.Wealth, Dist.Seediness, Dist.IndustrialDensity); }
				if (DObj->TryGetStringField(TEXT("name"), DistTag)) { AdjustWeatheringFactorsFromTokens(DistTag, Dist.Wealth, Dist.Seediness, Dist.IndustrialDensity); }
				if (DObj->TryGetStringField(TEXT("kind"), DistTag)) { AdjustWeatheringFactorsFromTokens(DistTag, Dist.Wealth, Dist.Seediness, Dist.IndustrialDensity); }
				WeatherDistricts.Add(Dist);
			}
		}
	}

	auto ResolveInstanceWeathering = [&](const FString& PaletteName, const FString& BlockName, const FVector& JsonPosM) -> FSpaceWeatheringValues
	{
		const bool bInstInterior = IsInteriorWeatheringContext(PaletteName, BlockName);
		if (bDistrictFinish)
		{
			// The palette key batches native meshes. It cannot describe
			// the age or water retention of each occurrence of a shared tile.
			const bool bPavement=BlockName.StartsWith(TEXT("/Game/Art/Modular/MeridianPaving/"));
			const auto* Lot = bPavement ? MeridianDistricts.Surface(BlockName) : MeridianDistricts.At(JsonPosM);
			if (Lot)
			{
				++DistrictSamples;
				if (Lot->Wear>.72f) { ++ShelteredSamples; }
				if (Lot->Wealth>.8f && Lot->Wear<.18f) { ++CleanSamples; }
				if (bPavement) { ++PavementSamples; }
				// Long wavelengths are mould and runoff on the same street.
				// A short, deterministic perturbation distinguishes repairs
				// between two otherwise identical properties next door.
				const float Stain=static_cast<float>(.039*FMath::Sin(JsonPosM.X*.051+JsonPosM.Y*.014)
					+.033*FMath::Sin(JsonPosM.Y*.068-JsonPosM.X*.038)
					+.027*FMath::Cos(JsonPosM.X*.498+JsonPosM.Y*.762));
				const float Wealth=FMath::Clamp(Lot->Wealth-.43f*Stain,0.f,1.f);
				const float Wear=FMath::Clamp(Lot->Wear+Stain,0.f,1.f);
				const bool bPad=!bInstInterior && IsCleanLandingPadPiece(BlockName,Wealth,Wear);
				if (bStreetFinish && !bInstInterior)
				{
					const auto Film = SpaceMeridianWear::Deposits(Wealth, Wear, Lot->Industry,
						Lot->Drainage, bPad ? 0.f : StreetWetLimit);
					return { Film.Soot, Film.Abrasion, Film.Runoff, Film.Water, Film.Scuffs };
				}
				FSpaceWeatheringValues W=ComputeWeatheringProfileValues(
					Wealth,Wear,Lot->Industry,ResolvedSiteBiome,bInstInterior);
				const float Exposure=FMath::Clamp(.62f+.58f*Wear+.225f*Lot->Industry, .62f,1.28f);
				W.DirtGrime=FMath::Clamp(W.DirtGrime*Exposure,.035f,.77f);
				W.OilRustStreaks=FMath::Clamp(W.OilRustStreaks*(.61f+.56f*Lot->Industry+.16f*Wear),.031f,.72f);
				W.FloorScuffDust=FMath::Clamp(W.FloorScuffDust*Exposure,.037f,.765f);
				W.WetPuddleSheen=bPad ? 0.f : FMath::Min(bInstInterior?.12f:.929f,W.WetPuddleSheen*Lot->Drainage);
				return W;
			}
		}
		const FString PalLower = PaletteName.ToLower();
		if (const FString* PresetKey = WeatherCache.PaletteToPreset.Find(PalLower))
		{
			if (const FSpaceWeatheringPreset* FoundPreset = WeatherCache.Presets.Find(*PresetKey))
			{
				if (bInstInterior && !FoundPreset->bIsInterior)
				{
					return ComputeWeatheringProfileValues(
						FoundPreset->DistrictWealth,
						FoundPreset->Seediness,
						FoundPreset->IndustrialDensity,
						ResolvedSiteBiome,
						true);
				}
				FSpaceWeatheringValues OutVals = FoundPreset->Values;
				const bool bCleanPad = !bInstInterior && IsCleanLandingPadPiece(
					BlockName, FoundPreset->DistrictWealth, FoundPreset->Seediness);
				if (!bInstInterior)
				{
					CalibrateExteriorCityWeathering(
						OutVals,
						FoundPreset->DistrictWealth,
						FoundPreset->Seediness,
						FoundPreset->IndustrialDensity,
						ResolvedSiteBiome,
						bCleanPad);
				}
				if (ResolvedSiteBiome == TEXT("arid") || ResolvedSiteBiome == TEXT("volcanic") || bCleanPad)
				{
					OutVals.WetPuddleSheen = 0.0f;
				}
				return OutVals;
			}
		}

		float InstWealth = SiteBaseWealth;
		float InstSeediness = SiteBaseSeediness;
		float InstIndustrial = SiteBaseIndustrial;
		if (!WeatherDistricts.IsEmpty())
		{
			const FVector2D Pos2D(JsonPosM.X, JsonPosM.Y);
			double BestDistSq = 280.0 * 280.0;
			int32 BestIdx = INDEX_NONE;
			for (int32 DIdx = 0; DIdx < WeatherDistricts.Num(); ++DIdx)
			{
				const double D2 = FVector2D::DistSquared(Pos2D, WeatherDistricts[DIdx].CentreM);
				if (D2 < BestDistSq)
				{
					BestDistSq = D2;
					BestIdx = DIdx;
				}
			}
			if (BestIdx != INDEX_NONE)
			{
				InstWealth = WeatherDistricts[BestIdx].Wealth;
				InstSeediness = WeatherDistricts[BestIdx].Seediness;
				InstIndustrial = WeatherDistricts[BestIdx].IndustrialDensity;
			}
		}
		if (!IsNativePalette(PaletteName))
		{
			AdjustWeatheringFactorsFromTokens(PaletteName, InstWealth, InstSeediness, InstIndustrial);
		}
		FSpaceWeatheringValues OutVals = ComputeWeatheringProfileValues(InstWealth, InstSeediness, InstIndustrial, ResolvedSiteBiome, bInstInterior);
		const bool bCleanPad = !bInstInterior && IsCleanLandingPadPiece(BlockName, InstWealth, InstSeediness);
		if (bCleanPad)
		{
			// Keep clean Tier-1 military/civic landing pads & aprons dry and crisp (e.g. Fort Halcyon).
			OutVals.WetPuddleSheen = 0.0f;
		}
		else if (!bInstInterior && ResolvedSiteBiome != TEXT("arid") && ResolvedSiteBiome != TEXT("volcanic"))
		{
			// Ensure rain-slicked temperate street, alley, plaza courtyard & dock ground tiles always receive
			// WetPuddleSheen >= 0.78..0.86 so decoupled 0.016 mirror puddles reflect dusk neon signage cleanly!
			const FString BlkLow = BlockName.ToLower();
			if (BlkLow.Contains(TEXT("plaza_courtyard_tile")) || BlkLow.Contains(TEXT("city_block_plinth"))
				|| BlkLow.Contains(TEXT("road")) || BlkLow.Contains(TEXT("street"))
				|| BlkLow.Contains(TEXT("alley")) || BlkLow.Contains(TEXT("sidewalk"))
				|| BlkLow.Contains(TEXT("asphalt")) || BlkLow.Contains(TEXT("pave"))
				|| BlkLow.Contains(TEXT("curb")))
			{
				const float StreetWetMin = (InstIndustrial >= 0.50f || InstSeediness >= 0.42f) ? 0.85f : 0.76f;
				OutVals.WetPuddleSheen = FMath::Max(OutVals.WetPuddleSheen, StreetWetMin);
			}
		}
		return OutVals;
	};

	// The stock cart carries an out-of-region café atlas on two sides.
	// Use its final instance transform (including human-scale calibration)
	// for the local brand, menu and trim. Keep the original cart's collision,
	// smart slots and weathering. The panels are purely decorative.
	bool bLocalStalls = false;
	Report->TryGetBoolField(TEXT("medina_stalls"), bLocalStalls);
	KharisType = FSpaceKharisType::Select(SiteKeyName, bLocalStalls, *Names);
	UHierarchicalInstancedStaticMeshComponent* MarketSigns[3] = {};
	int32 NextMarketSign = 0;
	if (bLocalStalls)
	{
		for (int32 Style = 0; Style < UE_ARRAY_COUNT(MarketSigns); ++Style)
		{
			UStaticMesh* Panel = KharisType ? KharisType->Get(FString::FromInt(Style)) : nullptr;
			if (!Panel)
			{
				FString Path;
				if (!ResolveDirectMeshPath(FString::Printf(TEXT("/Game/Art/Modular/PublicPlaces/SM_pp01_cart_%d"), Style), Path)) { continue; }
				Panel = LoadObject<UStaticMesh>(nullptr, *Path);
			}
			if (!Panel) { continue; }
			auto* Signs = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
			Signs->SetupAttachment(Root);
			Signs->SetMobility(EComponentMobility::Movable);
			Signs->SetStaticMesh(Panel);
			Signs->SetCollisionProfileName(TEXT("NoCollision"));
			Signs->SetCanEverAffectNavigation(false);
			Signs->SetCastShadow(KharisType.IsValid());
			if (KharisType && CraftFinishes) { CraftFinishes->Fit(*Signs); }
			Signs->bAffectDistanceFieldLighting = false;
			Signs->SetCullDistances(8200, 10300);
			Signs->RegisterComponent();
			Blocks.Add(Signs);
			MarketSigns[Style] = Signs;
		}
	}
	// Resolve the active fare readers before ambient furniture claims.
	if (SiteKeyName == TEXT("meridian_next_v2"))
	{
		NextTransit = FSpaceMeridianTransit::Build(*this, Report);
	}
	// Keep native block IDs, palettes, transforms and collision policy.
	// The alternate surfaces reuse the original collision assets.
	SpaceMeridianDecks::FVisuals Quays;
	if (SiteKeyName == TEXT("meridian_next_v2") && SpaceMeridianDecks::Requested())
	{
		Quays.Prepare(GuestHouses.IsValid());
	}
	TMap<FString, UStaticMesh*> CanopyVisuals;
	const bool bCityGardens = SiteKeyName == TEXT("meridian_next_v2")
		&& SpaceMeridianQuarters::FullDistricts()
		&& !FParse::Param(FCommandLine::Get(), TEXT("PriorMeridianGardens"));
	SpaceMeridianNursery::FCollection Nursery;
	if (SiteKeyName == TEXT("meridian_next_v2")) { Nursery.Prepare(CanopyVisuals,bCityGardens); }
	SpaceMeridianBark::FPair FittedBark;
	if (bCityGardens || (SiteKeyName == TEXT("meridian_next_v2") && FParse::Param(FCommandLine::Get(), TEXT("MeridianCanopy"))))
	{
		auto Canopy = [](const TCHAR* Package) -> UStaticMesh*
		{
			FString Visual;
			return ResolveDirectMeshPath(Package, Visual) ? LoadObject<UStaticMesh>(nullptr, *Visual) : nullptr;
		};
		UStaticMesh* Olive = Canopy(TEXT("/Game/Art/Modular/MeridianCanopy/SM_cy01_olive"));
		UStaticMesh* Linden = nullptr;
		if (Olive && (bCityGardens || FParse::Param(FCommandLine::Get(), TEXT("MeridianBark"))))
		{
			if (FittedBark.Prepare(Olive, Canopy(TEXT("/Game/Art/Modular/MeridianBark/SM_cy02_linden"))))
			{
				Linden = FittedBark.Linden.Get();
				UE_LOG(LogTemp, Display, TEXT("[meridian-bark] linden ready, olive twig slot %d"), FittedBark.TwigSlot);
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("[meridian-bark] incomplete pair, keeping both canopy originals"));
			}
		}
		if (!Linden) { Linden = Canopy(TEXT("/Game/Art/Modular/MeridianCanopy/SM_cy01_linden")); }
		if (Olive && Linden)
		{
			CanopyVisuals.Add(TEXT("/Game/Art/Modular/meridian_next_ground_kit/SM_meridian_next_olive_crown.SM_meridian_next_olive_crown"), Olive);
			CanopyVisuals.Add(TEXT("/Game/Art/Modular/meridian_next_ground_kit/SM_meridian_next_linden.SM_meridian_next_linden"), Linden);
			UE_LOG(LogTemp, Display, TEXT("[meridian-canopy] olive and linden visuals ready"));
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("[meridian-canopy] pair incomplete, keeping both original trees"));
		}
	}
	TMap<int32, UHierarchicalInstancedStaticMeshComponent*> ByKind;
	TSet<int32> MissingKinds;
	TArray<FFootprintClearing> TerraceWalkwayClearings;
	const bool bIsOpenRuralTown = SiteKeyName.StartsWith(TEXT("arden_town_"), ESearchCase::IgnoreCase);
	FSpaceStreetFronts Fronts;
	if (FSpaceStreetFronts::In(SiteKeyName)) { Fronts.Learn(SiteKeyName, *Report, [bModularV2](const FVector& Point) { return SiteLocalCm(Point, bModularV2); }); }
	// The seam offsets and hand-built Capitol apron belong to the original plan.
	const bool bIsMeridianCity = SiteKeyName.Contains(TEXT("meridian"), ESearchCase::IgnoreCase)
		&& SiteKeyName != TEXT("meridian_next_v2");
	const bool bReportHasTerraceField = Report->HasField(TEXT("terrace_field"));
	int32 Count = 0;
	int32 NativePbrKinds = 0;
	int32 RegisteredSmartSlots = 0;
	const FName SiteRegKey = ResolvedSiteKey();
	const FTransform SiteWorldXf = GetActorTransform();

	// A movable HISM inserts a Chaos body at AddInstance time. Keep exactly that
	// order, the source indices and each registered component. Only its render
	// hierarchy can wait until the last transform and custom data have arrived.
	const bool bNextBlocks = SiteKeyName == TEXT("meridian_next_v2");
	const bool bFillOnce = bNextBlocks && !FParse::Param(FCommandLine::Get(), TEXT("PriorMeridianHISM"));
	// NEXT does not hide the outer walls on entering a room. The other
	// consumers of these duplicate transforms are adaptive supports, the
	// optional terrace correction and the cargo apron height lookup.
	const TSharedPtr<FJsonObject>* Terrace = nullptr;
	const bool bKeepArchive = !bFillOnce || !bBuiltAdaptiveFoundations
		|| !Report->TryGetObjectField(TEXT("terrace_field"), Terrace) || !Terrace || !Terrace->IsValid()
		|| (*Terrace)->HasField(TEXT("interior_delta_z_m"));
	const TArray<TSharedPtr<FJsonValue>>* ClearBoxesArr = nullptr;
	const bool bAuthoredClearings = Report->TryGetArrayField(TEXT("clear_boxes"), ClearBoxesArr) && !ClearBoxesArr->IsEmpty();
	SpaceMeridianTopiary::FCollection Topiary;
	if (bNextBlocks && SpaceMeridianTopiary::Requested(SpaceMeridianQuarters::FullDistricts()))
	{
		Topiary.Prepare(*Names);
	}
	SpaceMeridianWear::FCollection SurfaceWear;
	if (bWardMaterials)
	{
		SurfaceWear.Prepare(*Names, Topiary.Growth.Num(), MeridianDistricts, bStreetFinish);
	}
	auto BatchFor = [&](int32 B, int32 P, const SpaceMeridianWear::FCollection::FRow& Placement)
	{
		return SurfaceWear.Group(Topiary.Kind(B, P, Placement), B, Placement);
	};
	const bool bTimeFill = bNextBlocks && FParse::Param(FCommandLine::Get(), TEXT("TraceMeridianHISM"));
	struct FFillTimes
	{
		double Reserve = 0., Mesh = 0., Setup = 0., Register = 0., Add = 0., Weather = 0.;
		double Custom = 0., Smart = 0., Trees = 0., Other = 0.;
		double WithPhysics = 0.;
		int32 PhysicsCount = 0;
	} FillTimes;
	const double FillStarted = bTimeFill ? FPlatformTime::Seconds() : 0.;
	double FillLast = FillStarted;
	auto Charge = [&](double& Bucket)
	{
		if (!bTimeFill) { return; }
		const double Now = FPlatformTime::Seconds();
		Bucket += (Now - FillLast) * 1000.;
		FillLast = Now;
	};
	struct FMeridianFill
	{
		int32 Remaining = 0;
		UHierarchicalInstancedStaticMeshComponent* Pending = nullptr;
	};
	TMap<int32, FMeridianFill> Fills;
	// Paths, authored unit scales and the two immutable prop catalogues
	// are keyed by source block, not by paint batch or instance. Keep
	// registration, weather and transform order in the original loop.
	struct FMeridianPart
	{
		FString Path;
		FVector UnitScale = FVector::OneVector;
		int32 FinishSalt = 0;
		bool bHasDefinitions = false;
		bool bRecordPiece = true;
	};
	TArray<FMeridianPart> Parts;
	TArray<FString> Labels;
	SpaceMeridianReadAhead::FWindow ReadAhead(bFillOnce, bTimeFill);
	if (bFillOnce)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceMeridianCountInstances);
		Parts.Reserve(Names->Num());
		for (const auto& Value : *Names)
		{
			FMeridianPart& Part = Parts.AddDefaulted_GetRef();
			Part.Path = Value->AsString();
			Part.UnitScale = ComputeCalibratedPropScale(Part.Path, 1.);
			Part.FinishSalt = static_cast<int32>(GetTypeHash(Part.Path));
			Part.bRecordPiece = bKeepArchive || Part.Path.Contains(TEXT("rf3_cargo_pad_apron_36m"), ESearchCase::IgnoreCase);
			Part.bHasDefinitions = !bSmartObjectDefsLoaded || SmartObjectRegistry.FindPropDef(Part.Path)
				|| SmartObjectRegistry.FindCoverPropDef(Part.Path);
		}
		Labels.Reserve(PaletteNames->Num());
		for (const auto& Value : *PaletteNames) { Labels.Add(Value->AsString()); }
		// Upper bounds only. Do not repeat asset resolution or placement filters.
		Fills.Reserve(Names->Num());
		if (bKeepArchive) { PlacedModularPieces.Reserve(PlacedModularPieces.Num() + Laid->Num()); }
		else { PlacedModularPieces.Empty(); }
		for (const auto& Item : *Laid)
		{
			const TArray<TSharedPtr<FJsonValue>>* SourceRow = nullptr;
			if (!Item->TryGetArray(SourceRow) || SourceRow->Num() < 6) { continue; }
			const int32 B = static_cast<int32>((*SourceRow)[0]->AsNumber());
			const int32 P = static_cast<int32>((*SourceRow)[1]->AsNumber());
			if (Names->IsValidIndex(B) && PaletteNames->IsValidIndex(P))
			{
				auto& Counted = Fills.FindOrAdd(BatchFor(B, P, *SourceRow).Key);
				if (Counted.Remaining == 0 && ReadAhead.Enabled())
				{
					ReadAhead.Observe(B, Parts[B].Path);
				}
				++Counted.Remaining;
			}
		}
		ReadAhead.Prime();
	}
	Charge(FillTimes.Reserve);
	auto FinishFill = [&](FMeridianFill& Fill)
	{
		if (!Fill.Pending) { return; }
		Charge(FillTimes.Other);
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceMeridianFinishTree);
		Fill.Pending->bAutoRebuildTreeOnInstanceChanges = true;
		Fill.Pending->BuildTreeIfOutdated(true, false);
		Fill.Pending = nullptr;
		Charge(FillTimes.Trees);
	};
	for (const TSharedPtr<FJsonValue>& Entry : *Laid)
	{
		const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
		if (!Entry->TryGetArray(Row) || Row->Num() < 6)
		{
			continue;
		}
		const int32 Block = static_cast<int32>((*Row)[0]->AsNumber());
		const int32 Palette = static_cast<int32>((*Row)[1]->AsNumber());
		if (!Names->IsValidIndex(Block) || !PaletteNames->IsValidIndex(Palette))
		{
			continue;
		}
		const auto SurfaceBatch = BatchFor(Block, Palette, *Row);
		const int32 KindKey = SurfaceBatch.Key;
		if (MissingKinds.Contains(KindKey))
		{
			continue;
		}
		const FMeridianPart* Part = bFillOnce ? &Parts[Block] : nullptr;
		FString UncachedPath, UncachedLabel;
		if (!Part)
		{
			UncachedPath = (*Names)[Block]->AsString();
			UncachedLabel = (*PaletteNames)[Palette]->AsString();
		}
		const FString& BlockNameStr = Part ? Part->Path : UncachedPath;
		const FString& InstPaletteName = Part ? Labels[Palette] : UncachedLabel;
		if (WorkingStreets && SpaceMeridianSockets::IsBuried(SiteKeyName, BlockNameStr, *Row, Report)) { continue; }
		// Never spawn legacy hardcoded fake conifer clusters — Arden's own native regional trees
		// grow organically right up to and around every location!
		if (BlockNameStr.Contains(TEXT("ard_forest_conifer_hero_cluster"), ESearchCase::IgnoreCase))
		{
			MissingKinds.Add(KindKey);
			continue;
		}
		// Skip narrow-canyon wall sconces & overhead alley lantern spans on wide-open rural towns
		// (e.g. Valehaven) where no opposite canyon walls exist and they float unsupported in mid-air.
		if (bIsOpenRuralTown && (
			BlockNameStr.Contains(TEXT("mkst_wall_alley_sconce_pair"), ESearchCase::IgnoreCase)
			|| BlockNameStr.Contains(TEXT("mkvm_alley_overhead_lantern_span"), ESearchCase::IgnoreCase)))
		{
			MissingKinds.Add(KindKey);
			continue;
		}
		FMeridianFill* Fill = bFillOnce ? &Fills.FindChecked(KindKey) : nullptr;
		UHierarchicalInstancedStaticMeshComponent*& Shapes = ByKind.FindOrAdd(KindKey);
		if (!Shapes)
		{
			const FString& Name = BlockNameStr;
			ReadAhead.Before(Block);
			Charge(FillTimes.Other);
			const FString& PaletteName = InstPaletteName;
			UStaticMesh* Mesh = nullptr;
			if (Name.StartsWith(TEXT("/Game/")))
			{
				FString ResolvedObjPath;
				Mesh = CanopyVisuals.FindRef(Name);
				if (Mesh)
				{
					UE_LOG(LogTemp, Display, TEXT("[meridian-canopy] selected %s"), *Mesh->GetName());
				}
				else if (UStaticMesh* Planted = Topiary.Get(KindKey))
				{
					Mesh = Planted;
				}
				else if (UStaticMesh* Fitted = Quays.Get(Name))
				{
					Mesh = Fitted;
					UE_LOG(LogTemp,Display,TEXT("[meridian-decks] selected %s"),*Mesh->GetPathName());
				}
				else if (UStaticMesh* CastType = KharisType ? KharisType->Get(Name) : nullptr)
				{
					Mesh = CastType;
				}
				else if (ResolveDirectMeshPath(Name, ResolvedObjPath))
				{
					Mesh = LoadObject<UStaticMesh>(nullptr, *ResolvedObjPath);
				}
			}
			else
			{
				Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Blocks/SM_%s.SM_%s"), *Name, *Name));
			}
			Mesh = SpaceHallGlass::Room(Mesh);
			Charge(FillTimes.Mesh);
			ReadAhead.After(Mesh != nullptr);
			if (!Mesh)
			{
				if (bModularV2)
				{
					UE_LOG(LogTemp, Display, TEXT("[site] modular v2 mesh not yet imported in editor: %s"), *Name);
				}
				else
				{
					UE_LOG(LogTemp, Warning, TEXT("Site: there is no block called %s; run Tools/ue.py content"), *Name);
				}
				ByKind.Remove(KindKey);
				MissingKinds.Add(KindKey);
				continue;
			}
			Shapes = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
			Shapes->SetupAttachment(Root);
			Shapes->SetMobility(EComponentMobility::Movable);
			Shapes->SetStaticMesh(Mesh);
			Shapes->SetNumCustomDataFloats(6);
			Shapes->SetCollisionProfileName(TEXT("BlockAll"));
			Shapes->SetCanEverAffectNavigation(false);
			// Smart semantic + size HISM cull distances (zero missing city ground/streets/plazas/buildings
			// in aerials, while trimming small bazaar/market clutter & street furniture to 180-360 m for
			// smooth >= 32 FPS in high aerial shots #18 Mos Karran & #14 Port Meridian):
			//   - City ground/road/plaza/sidewalk/quay/seam-chunk/stair/transit/monument OR > 10 m radius: 15-18 km
			//   - Modular building shells (4m adobe/shanty walls, domes, roofs, buttresses, bays) or 5.5-10 m: 1.5-2.0 km
			//   - Small bazaar/market/street clutter (stalls, awnings, lamps, planters, benches, kiosks, crates): 180-360 m
			//   - Foundation skirts & interior floor slabs: 200-300 m (no shadow emission)
			//   - < 1.2 m micro-clutter (bollards, bins, chairs, crates, sconces, grates): 110-160 m (no shadow emission)
			const double Size = Mesh->GetBounds().SphereRadius;
			const FString NameLow = Name.ToLower();
			const bool bIsLargeLandmark =
				NameLow.Contains(TEXT("hangar"))
				|| NameLow.Contains(TEXT("terminal"))
				|| NameLow.Contains(TEXT("tower"))
				|| NameLow.Contains(TEXT("guildhall"))
				|| NameLow.Contains(TEXT("capitol"))
				|| NameLow.Contains(TEXT("station"))
				|| NameLow.Contains(TEXT("building"))
				|| NameLow.Contains(TEXT("palace"))
				|| NameLow.Contains(TEXT("citadel"))
				|| NameLow.Contains(TEXT("monument"))
				|| NameLow.Contains(TEXT("statue"))
				|| NameLow.Contains(TEXT("fountain"));
			const bool bIsFoundationOrIntFloor =
				NameLow.Contains(TEXT("foundation_skirt"))
				|| NameLow.Contains(TEXT("plinth_skirt"))
				|| NameLow.Contains(TEXT("int_floor"));
			// A fitted cabinet contains "bin", the turbine workstation contains
			// "bench", and a roof lantern can span 14 m. Use the same bounds
			// rules as their shelf, compressor and collector counterparts.
			const bool bUseWorksBounds =
				// ("Cabins" does too: the blocks of flats on Highport's ring were gone from 220 m on.)
				NameLow.StartsWith(TEXT("/game/art/modular/orbitaldecks/sm_od01_cabins."))
				|| NameLow.StartsWith(TEXT("/game/art/modular/meridianworks/sm_ub49_vault_cabinet_"))
				|| NameLow.StartsWith(TEXT("/game/art/modular/meridianworks/sm_ub49_drydock_vanebench."))
				|| NameLow.StartsWith(TEXT("/game/art/modular/meridianworks/sm_ub49_roof_lantern"))
				|| NameLow.StartsWith(TEXT("/game/art/modular/meridianworks/sm_ub49_lantern_"))
				// Crowns and upper floors can be named "lantern" or "condenser".
				// Preserve their distance-field contribution before fitting the bays.
				|| NameLow.StartsWith(TEXT("/game/art/modular/meridianworks/sm_ub49_crown_"))
				|| NameLow.StartsWith(TEXT("/game/art/modular/meridianworks/sm_ub49_upper_"))
				|| NameLow.StartsWith(TEXT("/game/art/modular/meridianworks/sm_ub49_awning_arbour."))
				|| NameLow.StartsWith(TEXT("/game/art/modular/meridianworks/sm_ub49_apron_hall_lamps"));
			const bool bIsSmallStreetProp = !bUseWorksBounds && !bIsLargeLandmark && !bIsFoundationOrIntFloor && (
				NameLow.Contains(TEXT("lamp"))
				|| NameLow.Contains(TEXT("lantern"))
				|| NameLow.Contains(TEXT("sconce"))
				|| NameLow.Contains(TEXT("floodlight"))
				|| NameLow.Contains(TEXT("planter"))
				|| NameLow.Contains(TEXT("bench"))
				|| NameLow.Contains(TEXT("kiosk"))
				|| NameLow.Contains(TEXT("stall"))
				|| NameLow.Contains(TEXT("awning"))
				|| NameLow.Contains(TEXT("canopy"))
				|| NameLow.Contains(TEXT("pergola"))
				|| NameLow.Contains(TEXT("bollard"))
				|| NameLow.Contains(TEXT("crate"))
				|| NameLow.Contains(TEXT("drum"))
				|| NameLow.Contains(TEXT("cushion"))
				|| NameLow.Contains(TEXT("table"))
				|| NameLow.Contains(TEXT("chair"))
				|| NameLow.Contains(TEXT("stool"))
				|| NameLow.Contains(TEXT("bin"))
				|| NameLow.Contains(TEXT("trash"))
				|| NameLow.Contains(TEXT("menu_board"))
				|| NameLow.Contains(TEXT("blade_sign"))
				|| NameLow.Contains(TEXT("drain_grate"))
				|| NameLow.Contains(TEXT("vent_grate"))
				|| NameLow.Contains(TEXT("condenser"))
				|| NameLow.Contains(TEXT("pipe_manifold"))
				|| NameLow.Contains(TEXT("cable_festoon"))
				|| NameLow.Contains(TEXT("cistern_pod"))
				|| NameLow.Contains(TEXT("cargo_cluster"))
				|| NameLow.Contains(TEXT("cargo_stack"))
				|| NameLow.Contains(TEXT("dish_scrap"))
				|| NameLow.Contains(TEXT("vaporator"))
				|| NameLow.Contains(TEXT("bistro"))
				|| NameLow.Contains(TEXT("patio"))
				|| NameLow.Contains(TEXT("food_synth"))
				|| NameLow.Contains(TEXT("cart"))
				|| NameLow.Contains(TEXT("pipe_gantry"))
				|| NameLow.Contains(TEXT("shelter"))
				|| NameLow.Contains(TEXT("banner"))
				|| NameLow.Contains(TEXT("balustrade")));
			const bool bIsCityGroundOrInfra = !bIsSmallStreetProp && !bIsFoundationOrIntFloor && (
				NameLow.Contains(TEXT("seam_chunk"))
				|| NameLow.Contains(TEXT("road"))
				|| NameLow.Contains(TEXT("street"))
				|| NameLow.Contains(TEXT("boulevard"))
				|| NameLow.Contains(TEXT("alley"))
				|| NameLow.Contains(TEXT("promenade"))
				|| NameLow.Contains(TEXT("quay"))
				|| NameLow.Contains(TEXT("intersection"))
				|| NameLow.Contains(TEXT("crosswalk"))
				|| NameLow.Contains(TEXT("sidewalk"))
				|| NameLow.Contains(TEXT("curb"))
				|| NameLow.Contains(TEXT("plaza"))
				|| NameLow.Contains(TEXT("courtyard"))
				|| NameLow.Contains(TEXT("terrace"))
				|| NameLow.Contains(TEXT("apron"))
				|| NameLow.Contains(TEXT("pad_"))
				|| NameLow.Contains(TEXT("deckway"))
				|| NameLow.Contains(TEXT("boardwalk"))
				|| NameLow.Contains(TEXT("viaduct"))
				|| NameLow.Contains(TEXT("bridge"))
				|| NameLow.Contains(TEXT("stair"))
				|| NameLow.Contains(TEXT("ramp"))
				|| NameLow.Contains(TEXT("escalator"))
				|| NameLow.Contains(TEXT("track"))
				|| NameLow.Contains(TEXT("tram"))
				|| NameLow.Contains(TEXT("subway"))
				|| NameLow.Contains(TEXT("retaining"))
				|| NameLow.Contains(TEXT("fountain"))
				|| NameLow.Contains(TEXT("monument"))
				|| NameLow.Contains(TEXT("statue"))
				|| NameLow.Contains(TEXT("glacis")));
			const bool bIsModularBuildingShell = !bIsSmallStreetProp && !bIsFoundationOrIntFloor && !bIsCityGroundOrInfra && (
				NameLow.Contains(TEXT("wall_adobe"))
				|| NameLow.Contains(TEXT("roof_dome"))
				|| NameLow.Contains(TEXT("/kharisroofs/"))
				|| NameLow.Contains(TEXT("/khariseaves/"))
				|| NameLow.Contains(TEXT("dome")));
			const bool bIsSecondaryShantyShell = !bIsSmallStreetProp && !bIsFoundationOrIntFloor && !bIsCityGroundOrInfra && !bIsModularBuildingShell && (
				NameLow.Contains(TEXT("wall_corrugated"))
				|| NameLow.Contains(TEXT("roof_corrugated"))
				|| NameLow.Contains(TEXT("roof_")));
			const bool bIsWallTrimDetail = !bIsSmallStreetProp && !bIsFoundationOrIntFloor && !bIsCityGroundOrInfra && !bIsModularBuildingShell && (
				NameLow.Contains(TEXT("corner_buttress"))
				|| NameLow.Contains(TEXT("window_shutter"))
				|| NameLow.Contains(TEXT("arch_door"))
				|| NameLow.Contains(TEXT("curved_bay")));
			const bool bIsFlatGroundPaver =
				NameLow.Contains(TEXT("plaza_tile"))
				|| NameLow.Contains(TEXT("plaza_courtyard_tile"))
				|| NameLow.Contains(TEXT("paved_road"))
				|| NameLow.Contains(TEXT("sidewalk"))
				|| NameLow.Contains(TEXT("crosswalk"))
				|| NameLow.Contains(TEXT("curb"))
				|| NameLow.Contains(TEXT("roof_terrace"));
			const bool bIsNoShadowMicroProp =
				NameLow.Contains(TEXT("drain_grate"))
				|| NameLow.Contains(TEXT("vent_grate"))
				|| NameLow.Contains(TEXT("sconce"))
				|| NameLow.Contains(TEXT("floodlight"))
				|| NameLow.Contains(TEXT("bollard"))
				|| NameLow.Contains(TEXT("crate"))
				|| NameLow.Contains(TEXT("drum"))
				|| NameLow.Contains(TEXT("cushion"))
				|| NameLow.Contains(TEXT("bin"))
				|| NameLow.Contains(TEXT("trash"))
				|| NameLow.Contains(TEXT("menu_board"))
				|| NameLow.Contains(TEXT("blade_sign"))
				|| NameLow.Contains(TEXT("condenser"))
				|| NameLow.Contains(TEXT("cable_festoon"))
				|| NameLow.Contains(TEXT("chair"))
				|| NameLow.Contains(TEXT("stool"))
				|| NameLow.Contains(TEXT("planter"))
				|| NameLow.Contains(TEXT("bench"))
				|| NameLow.Contains(TEXT("kiosk"));

			if (NameLow.Contains(TEXT("/meridianworks/sm_ub49_streetgoods_")) ||
				NameLow.Contains(TEXT("/meridianworks/sm_ub49_streetlife_")))
			{
				// The word "street" also occurs on the road network. These are
				// 0.4–4 m furnishings. Keep their contact shadows and full seating
				// groups intact well beyond the pedestrian and tram approaches.
				Shapes->SetCullDistances(90000,120000);
				Shapes->SetCastShadow(true);
				Shapes->bCastFarShadow = false;
			}
			else if (NameLow.Contains(TEXT("/starlingpost/")))
			{
				if (NameLow.EndsWith(TEXT("_glass"))) { Shapes->SetCullDistances(15600,23200); }
				else if (NameLow.EndsWith(TEXT("_office")) || NameLow.EndsWith(TEXT("_deck")) ||
					NameLow.EndsWith(TEXT("_press")) || NameLow.EndsWith(TEXT("_loft")) ||
					NameLow.EndsWith(TEXT("_planet")) || NameLow.EndsWith(TEXT("_mural")))
				{
					Shapes->SetCullDistances(8300,13500);
					Shapes->bAffectDistanceFieldLighting = false;
					Shapes->bCastFarShadow = false;
				}
			}
			else if (KharisSouk && NameLow.Contains(TEXT("/kharissouk/")))
			{
				// The cut panel is the only wall here. Keep it to the same
				// distance as the surrounding adobe, with its paired hull.
				const bool bInside = NameLow.EndsWith(TEXT("_beam")) || NameLow.EndsWith(TEXT("_bins"))
					|| NameLow.EndsWith(TEXT("_linen")) || NameLow.EndsWith(TEXT("_separator"))
					|| NameLow.EndsWith(TEXT("_vault")) || NameLow.EndsWith(TEXT("_bellows"));
				Shapes->SetCullDistances(bInside ? 8500 : 75000, bInside ? 14200 : 95000);
				Shapes->bCastFarShadow = false;
				if (bInside) { Shapes->bAffectDistanceFieldLighting = false; }
			}
			else if (MedinaCraft && MedinaCraft->bFringe && NameLow.Contains(TEXT("/kharisfringe/")))
			{
				// Keep the yards and their loads together on the way in,
				// with the paired solids and the same reach as the bastions.
				Shapes->SetCullDistances(1500000, 1800000);
				Shapes->SetCastShadow(true);
			}
			else if (MedinaCraft && MedinaCraft->bSkyline && (NameLow.Contains(TEXT("/kharisskyline/"))
				|| NameLow.Contains(TEXT("sh2_atmo_condenser_spire_32m"))
				|| NameLow.Contains(TEXT("sh3_windcatcher_adobe_tower_16m"))
				|| NameLow.Contains(TEXT("kwg_wall_corner_bastion_16m"))))
			{
				// The old condenser is a multistorey building. The small
				// equipment cutoff would leave the harbour tower in midair.
				Shapes->SetCullDistances(1500000, 1800000);
				Shapes->SetCastShadow(true);
			}
			else if (MedinaCraft && MedinaCraft->bLongShells && (bIsModularBuildingShell || bIsSecondaryShantyShell
				|| bIsWallTrimDetail || NameLow.Contains(TEXT("fs_foundation_skirt_4m"))))
			{
				// The shutter and arch modules include the wall. Keep the
				// complete shell together on approach and over the city.
				Shapes->SetCullDistances(1500000, 1800000);
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
				if (bIsFoundationOrIntFloor) { Shapes->SetCastShadow(false); }
			}
			else if (MedinaCraft && NameLow.Contains(TEXT("/kharisfacades/")))
			{
				// Keep the additions with the corresponding furnished hall.
				// Only the 25 substantial projections use paired collision.
				if (!SpaceFacadeKit::HasBody(NameLow)) { Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
				Shapes->SetCullDistances(1500000, 1800000);
				Shapes->SetCastShadow(true);
				Shapes->bCastFarShadow = false;
				Shapes->bAffectDistanceFieldLighting = false;
			}
			else if (MedinaCraft && (NameLow.Contains(TEXT("/khariswindworks/")) || NameLow.Contains(TEXT("/kharisstreet/"))))
			{
				// Surface fittings share the existing shell collision and
				// navigation. Keep local cast shadows on the projecting work.
				Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Shapes->SetCanEverAffectNavigation(false);
				Shapes->SetCastShadow(true);
				Shapes->bCastFarShadow = false;
				Shapes->bAffectDistanceFieldLighting = false;
			}
			else if (MedinaCraft && NameLow.Contains(TEXT("/khariscraft/")))
			{
				// Only projecting shades contribute to street shadows. All
				// traffic surfaces and the underlying arch remain unchanged.
				const bool bEave = NameLow.EndsWith(TEXT("_reeds")) || NameLow.EndsWith(TEXT("_cloth"))
					|| NameLow.EndsWith(TEXT("_sail")) || NameLow.EndsWith(TEXT("_alloy"));
				Shapes->SetCullDistances(bEave ? 10700 : 7500, bEave ? 14200 : 10300);
				Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Shapes->SetCanEverAffectNavigation(false);
				Shapes->SetCastShadow(bEave);
				Shapes->bCastFarShadow = false;
				Shapes->bAffectDistanceFieldLighting = false;
			}
			else if (WorkingStreets && NameLow.Contains(TEXT("/meridianreliefs/")))
			{
				// Wall-mounted castings on the solid Capitol. Let Nanite cast
				// the local shadows and retain the original collision exactly.
				Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Shapes->bCastFarShadow = false;
				Shapes->bAffectDistanceFieldLighting = false;
			}
			else if (WorkingStreets && NameLow.Contains(TEXT("/meridianfinishes/")))
			{
				// All relief sits on existing collision. Avoid physics proxies,
				// far shadows, and shadowing from thin, flush street inlays.
				const bool bPane = NameLow.EndsWith(TEXT("_glass"));
				const bool bLeaf = NameLow.EndsWith(TEXT("_bay")) || NameLow.EndsWith(TEXT("_olive"))
					|| NameLow.EndsWith(TEXT("_palm"));
				const bool bPaving = NameLow.EndsWith(TEXT("_deck")) || NameLow.EndsWith(TEXT("_archive"))
					|| NameLow.EndsWith(TEXT("_courts")) || NameLow.EndsWith(TEXT("_market"))
					|| NameLow.EndsWith(TEXT("_civic"));
				if (bLeaf) { Shapes->SetCullDistances(8500,11800); }
				else if (bPane) { Shapes->SetCullDistances(9800,13500); }
				else if (NameLow.EndsWith(TEXT("_arrival"))) { Shapes->SetCullDistances(23500,31200); }
				else { Shapes->SetCullDistances(15500,21700); }
				if (bPane || bLeaf || bPaving) { Shapes->SetCastShadow(false); }
				Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
			}
			else if (WorkingStreets && NameLow.Contains(TEXT("/meridianstreets/")))
			{
				if (NameLow.EndsWith(TEXT("_glass"))) { Shapes->SetCullDistances(8800,13500); }
				else if (!NameLow.EndsWith(TEXT("_pavilion")) && !NameLow.EndsWith(TEXT("_exchange"))
					&& !NameLow.EndsWith(TEXT("_letter")))
				{
					Shapes->SetCullDistances(14600,21900);
					Shapes->bAffectDistanceFieldLighting=false;
				}
				Shapes->bCastFarShadow=false;
			}
			else if (NameLow.Contains(TEXT("/meridianshops/sm_ms01_")) && !NameLow.EndsWith(TEXT("_arcade")))
			{
				SpaceMeridianShops::ConfigureFitting(NameLow,*Shapes);
			}
			else if (FittedHomes && NameLow.Contains(TEXT("/meridianhomes/sm_mh01_")))
			{
				// Keep the enclosing frame at architectural distance. Retire
				// the contents separately behind its opaque sills and lintels.
				const bool bEndWall=NameLow.EndsWith(TEXT("_step")) || NameLow.EndsWith(TEXT("_block"))
					|| NameLow.EndsWith(TEXT("_deco"));
				if (NameLow.EndsWith(TEXT("_glass"))) { Shapes->SetCullDistances(13100,19700); }
				else if (!bEndWall)
				{
					Shapes->SetCullDistances(8650,12900);
					Shapes->bAffectDistanceFieldLighting=false;
				}
				Shapes->bCastFarShadow=false;
			}
			else if (ArcadeShops && NameLow.Contains(TEXT("/meridianarcades/")))
			{
				const bool bGlass=NameLow.EndsWith(TEXT("_glass"));
				if (bGlass) { Shapes->SetCullDistances(10400,16000); }
				else if (NameLow.Contains(TEXT("ap01_route_")) || NameLow.Contains(TEXT("ap01_name_")))
				{
					Shapes->SetCullDistances(14500,20000);
				}
				else if (NameLow.EndsWith(TEXT("_tempo")) || NameLow.EndsWith(TEXT("_selvedge"))
					|| NameLow.EndsWith(TEXT("_clement")) || NameLow.EndsWith(TEXT("_orchid"))
					|| NameLow.EndsWith(TEXT("_lucent")) || NameLow.EndsWith(TEXT("_trundle")))
				{
					// The shopfront and atelier share the same wall finish.
					// Do not spend distant shadow pages on individual goods.
					Shapes->SetCullDistances(8800,12900);
					Shapes->bAffectDistanceFieldLighting=false;
				}
				Shapes->bCastFarShadow=false;
			}
			else if (WaterGuild && NameLow.Contains(TEXT("/rainhouse/")))
			{
				// Only the arches, stairwell and roof contribute to the
				// distant silhouette. Keep the tools at room scale.
				if (NameLow.EndsWith(TEXT("_glass"))) { Shapes->SetCullDistances(8400,13100); }
				else if (NameLow.EndsWith(TEXT("_desk")) || NameLow.EndsWith(TEXT("_press")) ||
					NameLow.EndsWith(TEXT("_taps")) || NameLow.EndsWith(TEXT("_loom")) ||
					NameLow.EndsWith(TEXT("_diverter")) || NameLow.EndsWith(TEXT("_clay")) ||
					NameLow.EndsWith(TEXT("_sherbet")))
				{
					Shapes->SetCullDistances(6400,9400);
					Shapes->bAffectDistanceFieldLighting=false;
					Shapes->bCastFarShadow=false;
				}
			}
			else if (GuestHouses && NameLow.Contains(TEXT("/ternhouse/")) && NameLow.EndsWith(TEXT("_glass")))
			{
				// Keep distant translucent window sheets out of the harbour pass.
				// Frames and the opaque pane collision are on the main shell.
				Shapes->SetCullDistances(14400,22700);
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
			}
			else if (GuestHouses && FSpaceTernHouse::IsInteriorMesh(NameLow))
			{
				Shapes->SetCullDistances(8750,12900);
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
			}
			else if (bIsFoundationOrIntFloor)
			{
				Shapes->SetCullDistances(12000, 18000);
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
				Shapes->SetCastShadow(false);
			}
			else if (bIsSmallStreetProp)
			{
				if (Size >= 240.0)
				{
					Shapes->SetCullDistances(16000, 22000);
				}
				else if (Size >= 120.0)
				{
					Shapes->SetCullDistances(13000, 19000);
				}
				else
				{
					Shapes->SetCullDistances(9000, 14000);
					Shapes->SetCastShadow(false);
				}
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
				if (bIsNoShadowMicroProp)
				{
					Shapes->SetCastShadow(false);
				}
			}
			else if (Size > 1000.0 || bIsCityGroundOrInfra)
			{
				Shapes->SetCullDistances(1500000, 1800000);
				if (Size < 550.0 || bIsFlatGroundPaver)
				{
					Shapes->bAffectDistanceFieldLighting = false;
					Shapes->bCastFarShadow = false;
				}
				if (bIsFlatGroundPaver)
				{
					Shapes->SetCastShadow(false);
				}
			}
			else if (Size >= 550.0)
			{
				Shapes->SetCullDistances(150000, 200000);
			}
			else if (bIsModularBuildingShell)
			{
				// Keep Mos Karran's adobe skyline & domes 100% solid across the entire 950 m city aerial.
				Shapes->SetCullDistances(75000, 95000);
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
			}
			else if (bIsSecondaryShantyShell)
			{
				// Secondary corrugated shanty roofs/walls: visible up to 480 m across street/mid-aerial views.
				Shapes->SetCullDistances(34000, 48000);
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
			}
			else if (bIsWallTrimDetail)
			{
				// Flush 4m facade trim (buttresses, shutters, bays): visible up to 210 m, no redundant VSM shadows on trim.
				Shapes->SetCullDistances(14000, 21000);
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
				if (NameLow.Contains(TEXT("corner_buttress")) || NameLow.Contains(TEXT("window_shutter")))
				{
					Shapes->SetCastShadow(false);
				}
			}
			else if (Size >= 120.0)
			{
				Shapes->SetCullDistances(22000, 32000);
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
			}
			else
			{
				Shapes->SetCullDistances(11000, 16000);
				Shapes->bAffectDistanceFieldLighting = false;
				Shapes->bCastFarShadow = false;
				Shapes->SetCastShadow(false);
			}
			// Skip VSM non-Nanite shadow marking on non-Nanite modular/legacy props so nothing floods the VSM non-Nanite queue.
			if (!Shapes->HasValidNaniteData())
			{
				Shapes->SetCastShadow(false);
				Shapes->bCastFarShadow = false;
			}
			// Preserve imported scanned PBR / tiered_materials.py materials on all /Game/Art/* meshes
			// (including /Game/Art/Modular/ and /Game/Art/Cities/ hero landmarks like Capitol & Spire)
			// instead of clobbering rich multi-slot PBR with flat clay!
			const bool bKeepNativePbr = IsNativePalette(PaletteName)
				|| (bModularV2 && Name.StartsWith(TEXT("/Game/Art/")));
			if (bKeepNativePbr)
			{
				++NativePbrKinds;
				// Port Meridian seam plaza chunks (`SM_meridian_seam_chunk_00..26`): enforce crisp cool-slate
				// architectural granite/concrete (`MI_PBR_ConcreteBrutalist`) & honed civic limestone
				// (`MI_PBR_LimestoneClad`) pavers at runtime so city plazas read unmistakably as paved
				// urban stonework rather than warm yellow-tan planet terrain under midday sun.
				if (bIsMeridianCity && NameLow.Contains(TEXT("meridian_seam_chunk_")))
				{
					UMaterialInterface* PlazaGraniteMi = LoadObject<UMaterialInterface>(
						nullptr, TEXT("/Game/Materials/PBR/Instances/MI_PBR_ConcreteBrutalist.MI_PBR_ConcreteBrutalist"));
					UMaterialInterface* PlazaTravertineMi = LoadObject<UMaterialInterface>(
						nullptr, TEXT("/Game/Materials/PBR/Instances/MI_PBR_LimestoneClad.MI_PBR_LimestoneClad"));
					UMaterialInterface* BasaltRoadMi = LoadObject<UMaterialInterface>(
						nullptr, TEXT("/Game/Materials/PBR/Instances/MI_PBR_AsphaltPad.MI_PBR_AsphaltPad"));
					UMaterialInterface* RetainingMi = LoadObject<UMaterialInterface>(
						nullptr, TEXT("/Game/Materials/PBR/Instances/MI_BrutalistConcrete_Temperate_Frontier.MI_BrutalistConcrete_Temperate_Frontier"));
					const TArray<FStaticMaterial>& SeamSlots = Mesh->GetStaticMaterials();
					for (int32 Slot = 0; Slot < SeamSlots.Num(); ++Slot)
					{
						const FString SlotLow = SeamSlots[Slot].MaterialSlotName.ToString().ToLower();
						if (PlazaGraniteMi && SlotLow.Contains(TEXT("mer_plaza_granite")))
						{
							Shapes->SetMaterial(Slot, PlazaGraniteMi);
						}
						else if (PlazaTravertineMi && SlotLow.Contains(TEXT("mer_plaza_travertine")))
						{
							Shapes->SetMaterial(Slot, PlazaTravertineMi);
						}
						else if (BasaltRoadMi && SlotLow.Contains(TEXT("mer_basalt_road")))
						{
							Shapes->SetMaterial(Slot, BasaltRoadMi);
						}
						else if (RetainingMi && (SlotLow.Contains(TEXT("mer_concrete_retaining")) || SlotLow.Contains(TEXT("mer_retaining_concrete"))))
						{
							Shapes->SetMaterial(Slot, RetainingMi);
						}
					}
				}
			}
			else
			{
				bool bAllSlotsPbr = true;
				const TArray<FStaticMaterial>& Slots = Mesh->GetStaticMaterials();
				for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
				{
					const FString Role = Slots[Slot].MaterialSlotName.ToString();
					if (Role != TEXT("glass"))
					{
						bool bSlotUsedPbr = false;
						if (UMaterialInterface* Mat = LookFor(PaletteName, Role, bSlotUsedPbr))
						{
							Shapes->SetMaterial(Slot, Mat);
							bAllSlotsPbr = bAllSlotsPbr && bSlotUsedPbr;
						}
					}
				}
				if (bAllSlotsPbr)
				{
					++NativePbrKinds;
				}
			}
			// The opaque orbital hull carries the exact pane collision.
			// Decorative glass and lettering must not add a second obstacle.
			if (FSpaceOrbitalShuttle::IsDisplayOnly(BlockNameStr) ||
				(BlockNameStr.Contains(TEXT("/StarlingPost/")) && BlockNameStr.EndsWith(TEXT("_glass"))) ||
				(WorkingStreets && BlockNameStr.Contains(TEXT("/MeridianStreets/")) && BlockNameStr.EndsWith(TEXT("_glass"))) ||
				(FittedHomes && BlockNameStr.Contains(TEXT("/MeridianHomes/SM_mh01_"))
					&& (BlockNameStr.EndsWith(TEXT("_glass")) || BlockNameStr.Contains(TEXT("mh01_number_")))) ||
				(ArcadeShops && BlockNameStr.Contains(TEXT("/MeridianArcades/")) && BlockNameStr.EndsWith(TEXT("_glass"))) ||
				(WaterGuild && BlockNameStr.Contains(TEXT("/RainHouse/")) && BlockNameStr.EndsWith(TEXT("_glass"))) ||
				(GuestHouses && BlockNameStr.Contains(TEXT("/TernHouse/")) && BlockNameStr.EndsWith(TEXT("_glass"))) ||
				BlockNameStr.EndsWith(TEXT("sm01_fronds")) ||
				BlockNameStr.EndsWith(TEXT("sm01_triage")))
			{
				Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Shapes->SetCastShadow(false);
				Shapes->bAffectDistanceFieldLighting = false;
			}
			// Only the embossed skins and low growth are visual. The eight
			// solid modules retain the new, fitted walkable collision.
			if (WorkingStreets && BlockNameStr.StartsWith(TEXT("/Game/Art/Modular/MeridianGalleries/SM_mg39_v_")))
			{
				Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
			// The optional maglev skin and braces follow the existing swept
			// rail. Keep the original track and piers as the only colliders.
			if (WorkingStreets && BlockNameStr.StartsWith(TEXT("/Game/Art/Modular/MeridianViaduct/SM_hv37_")))
			{
				Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
			if (BlockNameStr.StartsWith(TEXT("/Game/Art/Modular/MeridianWindward/SM_mw37_")))
			{
				SpaceMeridianWindward::Configure(*Shapes);
			}
			SpaceMeridianQuarters::Configure(BlockNameStr, *Shapes);
			// A bed's coping and the tree trunks keep their physical proxies.
			// Only the four low-growth meshes are permeable to the player.
			if (WorkingStreets && BlockNameStr.StartsWith(TEXT("/Game/Art/Modular/MeridianCivic/SM_cp36_plant_"))
				&& (BlockNameStr.EndsWith(TEXT(".SM_cp36_plant_iris")) || BlockNameStr.EndsWith(TEXT(".SM_cp36_plant_bay"))
					|| BlockNameStr.EndsWith(TEXT(".SM_cp36_plant_rush")) || BlockNameStr.EndsWith(TEXT(".SM_cp36_plant_cascade"))))
			{
				Shapes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
			if (SiteEnamels) { SiteEnamels->Fit(*Shapes); }
			if (CraftFinishes) { CraftFinishes->Fit(*Shapes); }
			Nursery.Apply(BlockNameStr,*Shapes);
			if (UMaterialInterface* TwigFinish = FittedBark.FinishFor(Mesh))
			{
				Shapes->SetMaterial(FittedBark.TwigSlot, TwigFinish);
			}
			SurfaceWear.Apply(*Shapes, SurfaceBatch);
			if (bTimeFill && Topiary.Get(KindKey))
			{
				Topiary.Inspect(KindKey,*Shapes,ComputeCalibratedPropScale(BlockNameStr,1.));
			}
			Charge(FillTimes.Setup);
			Shapes->RegisterComponent();
			Charge(FillTimes.Register);
			if (Fill)
			{
				Shapes->PreAllocateInstancesMemory(Fill->Remaining);
				if (Shapes->bAutoRebuildTreeOnInstanceChanges)
				{
					Fill->Pending = Shapes;
					Shapes->bAutoRebuildTreeOnInstanceChanges = false;
				}
				Charge(FillTimes.Reserve);
			}
			Blocks.Add(Shapes);
		}
		// Extended instance tuples: 6 elems [block, pal, x, y, z, yaw] or 9 elems [..., pitch, roll, scale].
		// Modular v2 sites use exact M_y-conjugated Blender Euler -> UE FTransform (no legacy -90 deg offset);
		// legacy /Game/Blocks sites keep their historic -90 deg offset because their meshes were built with +Y forward.
		const double Yaw = (*Row)[5]->AsNumber();
		const double Pitch = Row->Num() >= 7 ? (*Row)[6]->AsNumber() : 0.0;
		const double Roll = Row->Num() >= 8 ? (*Row)[7]->AsNumber() : 0.0;
		const double Scale = Row->Num() >= 9 ? FMath::Max((*Row)[8]->AsNumber(), 0.01) : 1.0;
		FVector CalibratedScale = Part && Scale == 1. ? Part->UnitScale
			: ComputeCalibratedPropScale(BlockNameStr, Scale);
		if (!bModularV2 && BlockNameStr.Equals(TEXT("slab_tile"), ESearchCase::IgnoreCase))
		{
			// Two 4 m paving bays share an edge along the centre of the walk.
			// Overlap the backing and collision by 2 mm across the join.
			// This leaves the recessed 24 mm plate joints and top height intact
			// while floor, foot and placement rays stop on the same slab.
			CalibratedScale.X *= 1.0005;
			CalibratedScale.Y *= 1.0005;
		}
		FTransform InstTransform = InstanceLocalTransform(
			FVector((*Row)[2]->AsNumber(), (*Row)[3]->AsNumber(), (*Row)[4]->AsNumber()),
			Yaw, Pitch, Roll, CalibratedScale, bModularV2);
		Fronts.Face(BlockNameStr, InstTransform);
		FVector LocCm = InstTransform.GetLocation();
		UStaticMesh* PlacedMesh = Shapes->GetStaticMesh();
		// Preserve bottom-Z ground contact when human-scale calibration adjusts a prop whose local pivot Min.Z != 0.
		if (PlacedMesh && !CalibratedScale.Equals(FVector(Scale), 1e-4))
		{
			const double MeshMinZCm = SpaceSitePropCalibration::ContactZCm(*PlacedMesh, SmartObjectRegistry, BlockNameStr);
			if (FMath::Abs(MeshMinZCm) > 0.5)
			{
				const double BaseContactScale = (Scale > 1.05) ? 1.0 : Scale;
				LocCm.Z += MeshMinZCm * (BaseContactScale - CalibratedScale.Z);
				InstTransform.SetLocation(LocCm);
			}
		}
		// Lift flush groundworks roads/plazas/boardwalks & carrier flight-deck slabs slightly above local ground
		// datum so curved-sphere & LOD terrain chords never poke grass through paved decks (all carry deep skirts/piers).
		if (FMath::Abs(LocCm.Z) < 25.0 && (
			BlockNameStr.Contains(TEXT("gw_paved_road"), ESearchCase::IgnoreCase)
			|| BlockNameStr.Contains(TEXT("gw_industrial_deckway"), ESearchCase::IgnoreCase)
			|| BlockNameStr.Contains(TEXT("gw_industrial_junction"), ESearchCase::IgnoreCase)
			|| BlockNameStr.Contains(TEXT("gw_gravel_dirt_track"), ESearchCase::IgnoreCase)
			|| BlockNameStr.Contains(TEXT("gw_plaza_courtyard"), ESearchCase::IgnoreCase)
			|| BlockNameStr.Contains(TEXT("gw_frontier_boardwalk"), ESearchCase::IgnoreCase)))
		{
			// Valehaven is graded flat. The 16 m road mesh has a 4 cm
			// crown and a 14 cm kerb. Align the kerb (not the crown) to
			// the 18 cm street furniture footings. The plaza has a 3 cm lip.
			const bool bGraded = SiteKeyName == TEXT("arden_town_valehaven");
			double Lift = 38.;
			if (bGraded && BlockNameStr.Contains(TEXT("gw_paved_road"), ESearchCase::IgnoreCase)) { Lift = 4.; }
			if (bGraded && BlockNameStr.Contains(TEXT("gw_plaza_courtyard"), ESearchCase::IgnoreCase)) { Lift = 15.; }
			// Sirocco's caravan lanes lie on the level sand apron. The
			// 3 cm gravel crown and -18 cm shoulders already cross grade.
			if (SiteKeyName == TEXT("kharis_loc_06")
				&& BlockNameStr.Contains(TEXT("gw_gravel_dirt_track_16m"), ESearchCase::IgnoreCase))
			{
				Lift = 0.;
			}
			LocCm.Z += Lift;
			InstTransform.SetLocation(LocCm);
		}
		else if (FMath::Abs(LocCm.Z) < 25.0 && (
			BlockNameStr.Contains(TEXT("m45_single_wide_carrier_arm"), ESearchCase::IgnoreCase)
			|| BlockNameStr.Contains(TEXT("m45_double_wide_carrier_arm"), ESearchCase::IgnoreCase)
			|| BlockNameStr.Contains(TEXT("m4_carrier_deck"), ESearchCase::IgnoreCase)
			|| BlockNameStr.Contains(TEXT("m4_carrier_prow"), ESearchCase::IgnoreCase)
			|| BlockNameStr.Contains(TEXT("mc3_capital_pad"), ESearchCase::IgnoreCase)))
		{
			LocCm.Z += 68.0;
			InstTransform.SetLocation(LocCm);
		}
		else if (FMath::Abs(LocCm.Z) < 25.0
			&& BlockNameStr.Contains(TEXT("rf3_cargo_pad_apron_36m"), ESearchCase::IgnoreCase))
		{
			// Raise flush rf3 cargo pad aprons +12 cm so their -9 cm outer metallic perimeter rim
			// sits cleanly above flat terrain (+3 cm, eliminating the Pad 04 sub-grade edge trench)
			// while their -4.56 m foundation skirt remains deeply embedded.
			LocCm.Z += 12.0;
			InstTransform.SetLocation(LocCm);
		}
		else if (bIsMeridianCity
			&& BlockNameStr.Contains(TEXT("meridian_seam_chunk_"), ESearchCase::IgnoreCase))
		{
			// Calibrate Port Meridian seam plaza chunks -18 cm (3.53 m -> 3.35 m) so they sit flush
			// with Meridian's 3.22..3.42 m streets, subway entrance portals, Capitol Plaza planters,
			// and player spawn spots (eliminating the single-sided deck fall-through at Subway #11).
			LocCm.Z -= 18.0;
			InstTransform.SetLocation(LocCm);
		}
		else if (bIsMeridianCity
			&& BlockNameStr.Contains(TEXT("gw_plaza_courtyard_tile_16m"), ESearchCase::IgnoreCase)
			&& LocCm.Z >= 315.0 && LocCm.Z <= 330.0
			&& (*Row)[2]->AsNumber() >= -60.0 && (*Row)[2]->AsNumber() <= 80.0
			&& (*Row)[3]->AsNumber() >= 295.0 && (*Row)[3]->AsNumber() <= 385.0)
		{
			// Bring Capitol Plaza courtyard tiles from 3.22 m up to 3.32 m (+10 cm) flush beneath the
			// -18 cm calibrated seam chunks (3.33 m), eliminating sunken cutout pits AND raised tile lips.
			LocCm.Z += 10.0;
			InstTransform.SetLocation(LocCm);
		}
		const FRotator Rot = InstTransform.Rotator();
		Charge(FillTimes.Other);
		const double PriorAdd = FillTimes.Add;
		const int32 AddedInstIdx = Shapes->AddInstance(InstTransform, false);
		Charge(FillTimes.Add);
		// A registered movable ISM creates its per-instance body here.
		// Attribute the whole AddInstance call, not just the physics work.
		if (bTimeFill && Shapes->IsPhysicsStateCreated())
		{
			++FillTimes.PhysicsCount;
			FillTimes.WithPhysics += FillTimes.Add - PriorAdd;
		}
		if (bLocalStalls && BlockNameStr.Contains(TEXT("mkst_street_food_synth_cart_3m")))
		{
			if (auto* Signs = MarketSigns[(NextMarketSign++) % UE_ARRAY_COUNT(MarketSigns)])
			{
				Signs->AddInstance(InstTransform, false);
			}
		}
		const FVector JsonPosM((*Row)[2]->AsNumber(), (*Row)[3]->AsNumber(), (*Row)[4]->AsNumber());
		FSpaceWeatheringValues InstWeather = ResolveInstanceWeathering(InstPaletteName, BlockNameStr, JsonPosM);
		if (bIsMeridianCity && BlockNameStr.Contains(TEXT("meridian_seam_chunk_"), ESearchCase::IgnoreCase))
		{
			// Keep Port Meridian civic seam plazas crisp & architectural (avoid heavy brown dirt wash).
			InstWeather.DirtGrime = FMath::Min(InstWeather.DirtGrime, 0.16f);
			InstWeather.FloorScuffDust = FMath::Min(InstWeather.FloorScuffDust, 0.14f);
			InstWeather.OilRustStreaks = FMath::Min(InstWeather.OilRustStreaks, 0.10f);
		}
		const int32 FinishSalt = bDistrictFinish ? (Part ? Part->FinishSalt : static_cast<int32>(GetTypeHash(BlockNameStr)))
			: (AddedInstIdx ^ KindKey);
		const float InstWeatherSeed = ComputeDeterministicWeatheringSeed(SiteKeyName, LocCm, FinishSalt);
		Charge(FillTimes.Weather);
		ApplyHismInstanceWeathering(Shapes, AddedInstIdx, InstWeather, InstWeatherSeed, bFillOnce);
		Charge(FillTimes.Custom);
		if (Fill && --Fill->Remaining == 0) { FinishFill(*Fill); }
		++Count;
		const bool bTransitMachine = NextTransit && BlockNameStr.Contains(TEXT("mktr_ticket_holo_kiosk_2m"))
			&& NextTransit->UsesTicketKioskAt(JsonPosM);
		if (bSmartObjectDefsLoaded && !bTransitMachine)
		{
			const bool bShelf = BlockNameStr.Contains(TEXT("sm01_handoff"))
				|| (WaterGuild && BlockNameStr.Contains(TEXT("rh01_sherbet")));
			if (bShelf || BlockNameStr.Contains(TEXT("sm01_counter")) || BlockNameStr.Contains(TEXT("sm01_marketbar")))
			{
				const FTransform InstWorldCm = InstTransform * SiteWorldXf;
				// Fitted bakery and soup shelves are just the work surface.
				// Full counters keep the two outer seats and leave the centre
				// pickup area open, even when a customer wants to sit.
				auto Register = [&](const TCHAR* Slot)
				{
					RegisteredSmartSlots += SmartObjectRegistry.RegisterSitePropSlot(SiteRegKey, INDEX_NONE,
						TEXT("mkhs_upscale_cocktail_bar_4m"), Slot, InstWorldCm, bModularV2);
				};
				Register(TEXT("bartender_station"));
				if (!bShelf)
				{
					Register(TEXT("bar_stool_0"));
					Register(TEXT("bar_stool_2"));
				}
			}
			else if (!Part || Part->bHasDefinitions)
			{
				const FTransform InstWorldCm = InstTransform * SiteWorldXf;
				RegisteredSmartSlots += SmartObjectRegistry.RegisterSitePropInstance(
					SiteRegKey, INDEX_NONE, BlockNameStr, InstWorldCm, bModularV2);
			}
		}

		Charge(FillTimes.Smart);
		// Record tight per-footprint clearing around every physical ground-contacting building,
		// landing pad, paved road, plaza slab, monument, and walkway (used automatically when the
		// site JSON does not already provide explicit authored clear_boxes).
		if (PlacedMesh)
		{
			const FBox RawBox = PlacedMesh->GetBounds().GetBox();
			const FBox ScaledBox(RawBox.Min * CalibratedScale, RawBox.Max * CalibratedScale);

			if (!Part || Part->bRecordPiece)
			{
				FPlacedModularPiece PlacedPiece;
				PlacedPiece.BlockName = BlockNameStr;
				PlacedPiece.LocalTransform = FTransform(Rot, LocCm, FVector::OneVector);
				PlacedPiece.LocalScaledBoxCm = ScaledBox;
				PlacedPiece.CalibratedScale = CalibratedScale;
				PlacedPiece.HismComp = Shapes;
				PlacedPiece.InstanceIndex = AddedInstIdx;
				PlacedPiece.OriginalInstanceTransform = InstTransform;
				PlacedModularPieces.Add(MoveTemp(PlacedPiece));
			}

			const double BottomZCm = LocCm.Z + ScaledBox.Min.Z;
			const double MaxHorizHalfCm = FMath::Max(ScaledBox.GetExtent().X, ScaledBox.GetExtent().Y);
			const bool bSkipTreeProp = BlockNameStr.Contains(TEXT("planter_tree"), ESearchCase::IgnoreCase)
				&& MaxHorizHalfCm < 160.0;
			if (!bAuthoredClearings && BottomZCm <= 260.0 && MaxHorizHalfCm >= 90.0 && !bSkipTreeProp)
			{
				FFootprintClearing Footprint;
				Footprint.RelTransform = FTransform(Rot, LocCm, FVector::OneVector);
				Footprint.BoxCm = ScaledBox.ExpandBy(FVector(120.0, 120.0, 500.0));
				Footprint.bTreesAndRocksOnly = false;
				ClearFootprints.Add(MoveTemp(Footprint));
			}
			// The authored boxes are drawn in for the grass further down, so between two slabs of one street a strip stayed open and
			// grass stood in it from kerb to kerb. Every paved piece therefore keeps its own floor clear, by its mesh.
			// (Tools/qa/check_paving_clear.py walks the paving of every settlement with the same names and the same rule.)
			static const TCHAR* const Paving[] = {TEXT("gw_paved_road"), TEXT("gw_plaza"), TEXT("gw_frontier_boardwalk"), TEXT("gw_industrial_deckway"), TEXT("gw_metal_walkway"),
				TEXT("gw_concrete_"), TEXT("gw_access_ramp"), TEXT("gw_culvert_footbridge"), TEXT("urb_side_street"), TEXT("urb_intersection"), TEXT("urb_transit_hub_plaza"),
				TEXT("plaza_tile"), TEXT("pad_apron"), TEXT("starport_pad"), TEXT("starport_apron"), TEXT("skyport_apron"), TEXT("cargo_deck"), TEXT("capital_pad"),
				TEXT("city_block_plinth"), TEXT("maglock_deck")};
			if (bAuthoredClearings && !bReportHasTerraceField && BottomZCm <= 260.0
				&& Algo::AnyOf(Paving, [&](const TCHAR* Kind) { return BlockNameStr.Contains(Kind, ESearchCase::IgnoreCase); }))
			{
				FFootprintClearing Floor;
				Floor.RelTransform = FTransform(Rot, LocCm, FVector::OneVector);
				Floor.BoxCm = ScaledBox.ExpandBy(FVector(-10.0, -10.0, 500.0));
				Floor.bTreesAndRocksOnly = false;
				TerraceWalkwayClearings.Add(MoveTemp(Floor));
			}
			// On terraced cities (e.g. Port Meridian), also record tight ground-anchored grass clearings
			// for hillside stairs, terrace pads, ramps, plazas, and sidewalks so grass never pokes
			// through elevated terrace walkways even if a district clear_box leaves a gap.
			if (bReportHasTerraceField && MaxHorizHalfCm >= 250.0 && (
				BlockNameStr.Contains(TEXT("grand_stairs"), ESearchCase::IgnoreCase)
				|| BlockNameStr.Contains(TEXT("terrace_pad"), ESearchCase::IgnoreCase)
				|| BlockNameStr.Contains(TEXT("plaza_courtyard"), ESearchCase::IgnoreCase)
				|| BlockNameStr.Contains(TEXT("access_ramp"), ESearchCase::IgnoreCase)
				|| BlockNameStr.Contains(TEXT("urb_grand_civic_stairs"), ESearchCase::IgnoreCase)))
			{
				FFootprintClearing WalkClearing;
				WalkClearing.RelTransform = FTransform(Rot, LocCm, FVector::OneVector);
				WalkClearing.BoxCm = ScaledBox.ExpandBy(FVector(150.0, 150.0, 450.0));
				WalkClearing.bTreesAndRocksOnly = false;
				TerraceWalkwayClearings.Add(MoveTemp(WalkClearing));
			}
			// Auto-illuminate large hollowed ship hangars & Track M4 architectural interiors so deep bays,
			// 360-deg Control Tower HQ Bridges, 2F Control Galleries, Cargo Docks & Monumental Smelter Halls
			// stay crisply legible even under bright midday planetary daylight auto-exposure!
			auto SpawnInteriorLight = [&](const FVector& RelLocalCm, float Lumens, FLinearColor Color, float RadiusCm, float SrcRadCm)
			{
				UPointLightComponent* Light = NewObject<UPointLightComponent>(this);
				Light->SetupAttachment(Root);
				Light->SetMobility(EComponentMobility::Movable);
				Light->SetRelativeLocation(RelLocalCm);
				Light->SetIntensityUnits(ELightUnits::Lumens);
				Light->SetIntensity(Lumens * LampScale);
				Light->SetLightColor(Color);
				Light->SetAttenuationRadius(RadiusCm);
				Light->SetSourceRadius(SrcRadCm);
				Light->SetCastShadows(false);
				Light->MaxDrawDistance = 16000.f;
				Light->MaxDistanceFadeRange = 3500.f;
				Light->RegisterComponent();
			};
			if (BlockNameStr.Contains(TEXT("m45_garrison_hangar_monolith"), ESearchCase::IgnoreCase))
			{
				// Garrison Hangar Monolith has a -6 m foundation skirt below Z=0 AND its hollowed ship bay sits on
				// the local +X side (X = +3..+22 m, Y = -14..+14 m, ceiling Z = +9 m). Place two bright overhead
				// industrial ceiling fixtures cleanly at local Z = +6.8 m above the floor datum!
				SpawnInteriorLight(
					LocCm + Rot.RotateVector(FVector(1050.0, -350.0, 680.0)),
					1600000.f, FLinearColor(0.95f, 0.97f, 1.0f), 3800.f, 220.f);
				SpawnInteriorLight(
					LocCm + Rot.RotateVector(FVector(1050.0, 850.0, 680.0)),
					1400000.f, FLinearColor(0.92f, 0.96f, 1.0f), 3600.f, 200.f);
			}
			else if (BlockNameStr.Contains(TEXT("hangar"), ESearchCase::IgnoreCase)
				&& !BlockNameStr.Contains(TEXT("oim_"), ESearchCase::IgnoreCase)
				&& MaxHorizHalfCm >= 900.0)
			{
				// Place ceiling lights at +6.6 m above local Z=0 floor datum (NOT ScaledBox.Min.Z which includes foundation skirts!).
				SpawnInteriorLight(
					LocCm + Rot.RotateVector(FVector(ScaledBox.GetCenter().X, ScaledBox.GetCenter().Y, 660.0)),
					1200000.f, FLinearColor(0.92f, 0.96f, 1.0f),
					static_cast<float>(FMath::Clamp(MaxHorizHalfCm * 1.5, 2400.0, 4800.0)), 220.f);
				SpawnInteriorLight(
					LocCm + Rot.RotateVector(FVector(ScaledBox.GetCenter().X, ScaledBox.Min.Y + ScaledBox.GetSize().Y * 0.25, 660.0)),
					900000.f, FLinearColor(0.95f, 0.97f, 1.0f),
					static_cast<float>(FMath::Clamp(MaxHorizHalfCm * 1.2, 2000.0, 3800.0)), 180.f);
			}
			else if (BlockNameStr.Contains(TEXT("oim_control_tower_hq_bridge"), ESearchCase::IgnoreCase))
			{
				SpawnInteriorLight(
					LocCm + Rot.RotateVector(FVector(ScaledBox.GetCenter().X, ScaledBox.GetCenter().Y, ScaledBox.Min.Z + 330.0)),
					380000.f, FLinearColor(0.86f, 0.94f, 1.0f), 1800.f, 120.f);
			}
			else if (BlockNameStr.Contains(TEXT("oim_hangar_control_gallery"), ESearchCase::IgnoreCase)
				|| BlockNameStr.Contains(TEXT("oim_airlock_blast_vestibule"), ESearchCase::IgnoreCase))
			{
				SpawnInteriorLight(
					LocCm + Rot.RotateVector(FVector(ScaledBox.GetCenter().X, ScaledBox.GetCenter().Y, ScaledBox.Min.Z + 290.0)),
					260000.f, FLinearColor(0.92f, 0.96f, 1.0f), 1400.f, 90.f);
			}
			else if (BlockNameStr.Contains(TEXT("oii_monumental_smelter_hall"), ESearchCase::IgnoreCase))
			{
				// Twin warm molten-crucible glow lights + cool overhead industrial catwalk fill
				SpawnInteriorLight(
					LocCm + Rot.RotateVector(FVector(ScaledBox.GetCenter().X - 700.0, ScaledBox.GetCenter().Y, ScaledBox.Min.Z + 850.0)),
					1100000.f, FLinearColor(1.0f, 0.68f, 0.34f), 3600.f, 260.f);
				SpawnInteriorLight(
					LocCm + Rot.RotateVector(FVector(ScaledBox.GetCenter().X + 700.0, ScaledBox.GetCenter().Y, ScaledBox.Min.Z + 850.0)),
					1100000.f, FLinearColor(1.0f, 0.68f, 0.34f), 3600.f, 260.f);
				SpawnInteriorLight(
					LocCm + Rot.RotateVector(FVector(ScaledBox.GetCenter().X, ScaledBox.GetCenter().Y, ScaledBox.Min.Z + 1280.0)),
					650000.f, FLinearColor(0.86f, 0.93f, 1.0f), 4200.f, 280.f);
			}
			else if (BlockNameStr.Contains(TEXT("oii_cargo_loading_bay"), ESearchCase::IgnoreCase))
			{
				SpawnInteriorLight(
					LocCm + Rot.RotateVector(FVector(ScaledBox.GetCenter().X, ScaledBox.GetCenter().Y, ScaledBox.Min.Z + 580.0)),
					720000.f, FLinearColor(0.96f, 0.94f, 0.88f), 2800.f, 200.f);
			}
		}

		// Track A1-Site: Auto-wire persistent physicalized sci-fi blast/airlock sliding doors into
		// modular outpost airlock and blast-gate kit pieces (zero JSON rewrite required).
		auto SpawnOutpostDoor = [&](const TCHAR* Suffix, const ESiteDoorStyle DoorStyle,
			const FVector& MeshLocalOffsetCm, const FVector& MeshLocalNormal,
			const double BaseWidthCm, const double BaseHeightCm, const double BaseThickCm)
		{
			const FVector DoorOriginCm = InstTransform.TransformPosition(MeshLocalOffsetCm);
			const FVector DoorNormal = InstTransform.TransformVectorNoScale(MeshLocalNormal).GetSafeNormal();
			const FVector DoorTangent = InstTransform.TransformVectorNoScale(FVector(1.0, 0.0, 0.0)).GetSafeNormal();
			UMaterialInterface* BlastMat = ResolveStreamedInteriorMaterial(
				DoorStyle == ESiteDoorStyle::HeavyBlastChevron
					? TEXT("/Game/Materials/PBR/Instances/MI_PBR_ForgedGunmetal.MI_PBR_ForgedGunmetal")
					: TEXT("/Game/Materials/PBR/Instances/MI_PBR_DarkSlateMetal.MI_PBR_DarkSlateMetal"));
			const FString OutpostDoorId = FString::Printf(TEXT("outpost_door_%d_%s"), Count, Suffix);
			SpawnSlidingDoorRuntime(
				OutpostDoorId,
				INDEX_NONE,
				DoorStyle,
				DoorOriginCm,
				DoorNormal,
				DoorTangent,
				BaseWidthCm * Scale,
				BaseHeightCm * Scale,
				BaseThickCm,
				1.0,
				false,
				BlastMat,
				nullptr);
		};
		if (BlockNameStr.Contains(TEXT("oim_airlock_blast_vestibule_8m"), ESearchCase::IgnoreCase))
		{
			// Blender front (-Y=-3.85 m -> UE +Y=+385 cm) 4.4x3.4 m outer blast mouth & rear (+Y -> UE -385 cm) 2.8x2.9 m inner portal.
			SpawnOutpostDoor(TEXT("outer"), ESiteDoorStyle::HeavyBlastChevron, FVector(0.0, 385.0, 0.0), FVector(0.0, 1.0, 0.0), 440.0, 340.0, 16.0);
			SpawnOutpostDoor(TEXT("inner"), ESiteDoorStyle::HeavyBlastChevron, FVector(0.0, -385.0, 0.0), FVector(0.0, -1.0, 0.0), 280.0, 290.0, 12.0);
		}
		else if (BlockNameStr.Contains(TEXT("oim_hangar_access_airlock_12m"), ESearchCase::IgnoreCase))
		{
			SpawnOutpostDoor(TEXT("hangar"), ESiteDoorStyle::HeavyBlastChevron, FVector(0.0, 385.0, 0.0), FVector(0.0, 1.0, 0.0), 580.0, 345.0, 18.0);
			SpawnOutpostDoor(TEXT("base"), ESiteDoorStyle::HeavyBlastChevron, FVector(0.0, -385.0, 0.0), FVector(0.0, -1.0, 0.0), 280.0, 290.0, 12.0);
		}
		else if (BlockNameStr.Contains(TEXT("fs_int_blast_door_frame_4m"), ESearchCase::IgnoreCase))
		{
			SpawnOutpostDoor(TEXT("blast"), ESiteDoorStyle::HeavyBlastChevron, FVector::ZeroVector, FVector(0.0, 1.0, 0.0), 220.0, 250.0, 14.0);
		}
		else if (BlockNameStr.Contains(TEXT("mc3_int_blast_gate_16m"), ESearchCase::IgnoreCase))
		{
			SpawnOutpostDoor(TEXT("gate16"), ESiteDoorStyle::HeavyBlastChevron, FVector::ZeroVector, FVector(0.0, 1.0, 0.0), 520.0, 420.0, 20.0);
		}
		else if (BlockNameStr.Contains(TEXT("rf2_int_blast_gate_8m"), ESearchCase::IgnoreCase))
		{
			SpawnOutpostDoor(TEXT("gate8"), ESiteDoorStyle::HeavyBlastChevron, FVector::ZeroVector, FVector(0.0, 1.0, 0.0), 360.0, 320.0, 16.0);
		}
		else if (BlockNameStr.Contains(TEXT("oif_frontier_doorway_connector_4m"), ESearchCase::IgnoreCase))
		{
			SpawnOutpostDoor(TEXT("conn"), ESiteDoorStyle::SplitLeafPocket, FVector::ZeroVector, FVector(0.0, 1.0, 0.0), 220.0, 250.0, 10.0);
		}
	}
	// Filtered entries (e.g. replaced lamps) consume no index. Close any
	// associated partial groups before post-layout work needs their bounds.
	for (auto& Pair : Fills) { FinishFill(Pair.Value); }
	SpaceHallGlass::Fit(*this, Blocks);
	if (Fronts.Known) { UE_LOG(LogTemp, Display, TEXT("[town] %s: turned %d of %d stalls, tables, booths and benches to face their street, %d left as planned for want of room"), *SiteKeyName, Fronts.Turned, Fronts.Known, Fronts.Stayed); }
	Charge(FillTimes.Other);
	// Synthesize permanent walkable civic plaza & landing-pad decks where needed:
	// 1. 3-tier volcanic/glacial amphitheater cities (Obsidian Forge on Cinder, Frostveil Spire on Vesper)
	//    lack baked Tier-2/Tier-3 floor meshes in their JSONs -> lay crisp SM_gw_plaza_courtyard_tile_16m
	//    decks across Command Crown / Observatory Plaza, Tier-2 central bazaar, and all 3 starport pads
	//    so players and landed ships have immediate frame-0 solid complex collision alongside the 3-tier terrain.
	// 2. Port Meridian Capitol Plaza (#10): bridge the missing cutout row & bare-terrain waterfront transition
	//    wedge between Capitol Plaza (Y=300..376) and the curved Harbor Promenade Quay (Y=238..274) at Z=3.36 m.
	{
		const TArray<TSharedPtr<FJsonValue>>* VolcTiers = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* GlacTiers = nullptr;
		const bool bHasVolc = Report->TryGetArrayField(TEXT("volcanic_terraces"), VolcTiers) && VolcTiers && !VolcTiers->IsEmpty();
		const bool bHasGlac = !bHasVolc && Report->TryGetArrayField(TEXT("glacial_terraces"), GlacTiers) && GlacTiers && !GlacTiers->IsEmpty();
		const bool bNeedCapitolApron = bIsMeridianCity && bModularV2;

		if (bHasVolc || bHasGlac || bNeedCapitolApron)
		{
			FString ResolvedPlazaTilePath;
			UStaticMesh* PlazaTileMesh = nullptr;
			if (ResolveDirectMeshPath(TEXT("/Game/Art/Modular/groundworks_kit/SM_gw_plaza_courtyard_tile_16m"), ResolvedPlazaTilePath))
			{
				PlazaTileMesh = LoadObject<UStaticMesh>(nullptr, *ResolvedPlazaTilePath);
			}
			if (PlazaTileMesh)
			{
				UHierarchicalInstancedStaticMeshComponent* DeckHism = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
				DeckHism->SetupAttachment(Root);
				DeckHism->SetMobility(EComponentMobility::Movable);
				DeckHism->SetStaticMesh(PlazaTileMesh);
				DeckHism->SetNumCustomDataFloats(6);
				DeckHism->SetCollisionProfileName(TEXT("BlockAll"));
				DeckHism->SetCanEverAffectNavigation(false);
				DeckHism->SetCullDistances(1500000, 1800000);
				if (!DeckHism->HasValidNaniteData())
				{
					DeckHism->SetCastShadow(false);
					DeckHism->bCastFarShadow = false;
				}
				DeckHism->RegisterComponent();

				int32 AddedDeckTiles = 0;
				auto AddDeckTile = [&](const double Jx, const double Jy, const double Jz, const double YawDeg, const double TileScale = 1.0)
				{
					const FTransform TileXf = InstanceLocalTransform(
						FVector(Jx, Jy, Jz), YawDeg, 0.0, 0.0, TileScale, bModularV2);
					const int32 InstIdx = DeckHism->AddInstance(TileXf, false);
					const FSpaceWeatheringValues TileWeather = ResolveInstanceWeathering(
						TEXT("native_pbr"), TEXT("gw_plaza_courtyard_tile_16m"), FVector(Jx, Jy, Jz));
					ApplyHismInstanceWeathering(
						DeckHism,
						InstIdx,
						TileWeather,
						ComputeDeterministicWeatheringSeed(SiteKeyName, TileXf.GetLocation(), InstIdx ^ 0x5A17));
					++AddedDeckTiles;
					++Count;
				};

				if (bHasVolc || bHasGlac)
				{
					const TArray<TSharedPtr<FJsonValue>>* ActiveTiers = bHasVolc ? VolcTiers : GlacTiers;
					double Tier2ZM = bHasGlac ? 18.0 : 16.0;
					double Tier3ZM = bHasGlac ? 38.0 : 34.0;
					for (const TSharedPtr<FJsonValue>& TVal : *ActiveTiers)
					{
						const TSharedPtr<FJsonObject> TObj = TVal.IsValid() ? TVal->AsObject() : nullptr;
						int32 TIdx = 0;
						double TZM = 0.0;
						if (TObj.IsValid() && TObj->TryGetNumberField(TEXT("tier"), TIdx) && TObj->TryGetNumberField(TEXT("z_m"), TZM))
						{
							if (TIdx == 2) { Tier2ZM = TZM; }
							else if (TIdx == 3) { Tier3ZM = TZM; }
						}
					}

					// Tier-3 Command Crown / Aurora Observatory Plaza walkable stone deck (128 m x 96 m).
					for (int32 gx = -4; gx <= 4; ++gx)
					{
						const double Jx = static_cast<double>(gx) * 16.0;
						const double CurveY = SpaceSiteAdaptiveDetail::EvaluateAmphitheaterCurveYM(Jx, bHasGlac);
						const double CurveYaw = SpaceSiteAdaptiveDetail::EvaluateAmphitheaterCurveYawDeg(Jx, bHasGlac);
						for (int32 gy = 0; gy < 6; ++gy)
						{
							const double YRel = 266.0 + static_cast<double>(gy) * 16.0;
							AddDeckTile(Jx, CurveY + YRel, Tier3ZM, CurveYaw);
						}
					}
					// Tier-2 Central Market / Thermal Arcade walkable deck (96 m x 64 m).
					for (int32 gx = -3; gx <= 3; ++gx)
					{
						const double Jx = static_cast<double>(gx) * 16.0;
						const double CurveY = SpaceSiteAdaptiveDetail::EvaluateAmphitheaterCurveYM(Jx, bHasGlac);
						const double CurveYaw = SpaceSiteAdaptiveDetail::EvaluateAmphitheaterCurveYawDeg(Jx, bHasGlac);
						for (int32 gy = 0; gy < 4; ++gy)
						{
							const double YRel = 64.0 + static_cast<double>(gy) * 16.0;
							AddDeckTile(Jx, CurveY + YRel, Tier2ZM, CurveYaw);
						}
					}
					// Tier-3 Starport Landing Pad decks (48 m x 48 m flush deck under each pad).
					const TArray<TSharedPtr<FJsonValue>>* SynthPads = nullptr;
					if (Report->TryGetArrayField(TEXT("pads"), SynthPads) && SynthPads)
					{
						for (const TSharedPtr<FJsonValue>& PVal : *SynthPads)
						{
							const TSharedPtr<FJsonObject> PObj = PVal.IsValid() ? PVal->AsObject() : nullptr;
							FVector PadC;
							if (!PObj.IsValid() || !Triple(PObj, TEXT("centre"), PadC))
							{
								continue;
							}
							for (int32 dx = -1; dx <= 1; ++dx)
							{
								for (int32 dy = -1; dy <= 1; ++dy)
								{
									AddDeckTile(PadC.X + dx * 16.0, PadC.Y + dy * 16.0, PadC.Z, 0.0);
								}
							}
						}
					}
				}
				else if (bNeedCapitolApron)
				{
					// 1. Fill ONLY the missing row (row == 2) in the 21-tile Capitol Plaza ceremonial grid
					//    at Z=3.32 m (flush beneath 3.33 m seam chunks, zero raised step lip or protruding bollards).
					const double Cos6 = FMath::Cos(FMath::DegreesToRadians(6.0));
					const double Sin6 = FMath::Sin(FMath::DegreesToRadians(6.0));
					constexpr double AnchorX = -2.57;
					constexpr double AnchorY = 311.50;
					for (int32 col = -2; col <= 4; ++col)
					{
						const double LocalU = static_cast<double>(col) * 16.0;
						const double LocalV = 2.0 * 16.0;
						const double Jx = AnchorX + LocalU * Cos6 - LocalV * Sin6;
						const double Jy = AnchorY + LocalU * Sin6 + LocalV * Cos6;
						AddDeckTile(Jx, Jy, 3.32, 6.0);
					}

					// 2. Continuous Bollard-Free Architectural Granite Sub-Deck across the ENTIRE Port Meridian
					//    Waterfront Civic Core (X in [-400..+200], from the curved Harbor Promenade Quay up to
					//    Y=500): seals EVERY bare-terrain hole in SM_meridian_seam_chunk_10/14 around Capitol
					//    Plaza, Western Capitol Forecourt, Diplomatic Starport Pads, Customs Hall, and Waterfront
					//    Quay using Nanite Complex-As-Simple SM_InteriorUnitCube + MI_PBR_ConcreteBrutalist
					//    (exact 1:1 stone match to mer_plaza_granite, 0 protruding corner bollards, 0 Z-fighting!).
					UStaticMesh* SubDeckCube = FPackageName::DoesPackageExist(TEXT("/Game/Art/Modular/SM_InteriorUnitCube"))
						? LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Art/Modular/SM_InteriorUnitCube.SM_InteriorUnitCube"))
						: nullptr;
					if (!SubDeckCube)
					{
						SubDeckCube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
					}
					if (SubDeckCube)
					{
						UHierarchicalInstancedStaticMeshComponent* SubDeckHism = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
						SubDeckHism->SetupAttachment(Root);
						SubDeckHism->SetMobility(EComponentMobility::Movable);
						SubDeckHism->SetStaticMesh(SubDeckCube);
						SubDeckHism->SetNumCustomDataFloats(6);
						SubDeckHism->SetCollisionProfileName(TEXT("BlockAll"));
						SubDeckHism->SetCanEverAffectNavigation(false);
						SubDeckHism->SetCullDistances(1500000, 1800000);
						if (!SubDeckHism->HasValidNaniteData())
						{
							SubDeckHism->SetCastShadow(false);
							SubDeckHism->bCastFarShadow = false;
						}
						if (UMaterialInterface* GraniteMat = LoadObject<UMaterialInterface>(
							nullptr, TEXT("/Game/Materials/PBR/Instances/MI_PBR_ConcreteBrutalist.MI_PBR_ConcreteBrutalist")))
						{
							SubDeckHism->SetMaterial(0, GraniteMat);
						}
						SubDeckHism->RegisterComponent();

						int32 AddedSubSlabs = 0;
						for (int32 col = -25; col <= 14; ++col)
						{
							for (int32 row = -15; row <= 15; ++row)
							{
								const double LocalU = static_cast<double>(col) * 16.0;
								const double LocalV = static_cast<double>(row) * 16.0;
								const double Jx = AnchorX + LocalU * Cos6 - LocalV * Sin6;
								const double Jy = AnchorY + LocalU * Sin6 + LocalV * Cos6;
								const double MaxY = (Jx < -62.0) ? 500.0 : 460.0;
								if (Jx < -400.0 || Jx > 200.0 || Jy > MaxY)
								{
									continue;
								}
								// Exact curved Harbor Promenade Quay back-curb line across [-440..+220].
								const double YQuay = 249.972 + 0.24474 * Jx - 0.0003471 * Jx * Jx;
								if (Jy < YQuay + 8.0)
								{
									continue;
								}
								// Step cleanly to Z=3.16 m beneath the 3.20 m Diplomatic Starport aprons so
								// landing-pad markings win cleanly while eliminating the bare planet-grass ring!
								const bool bNearDiplomaticSkyport = (FMath::Abs(Jx - (-250.7)) < 98.0 && FMath::Abs(Jy - 261.3) < 64.0);
								const bool bNearTwinStarport = (FMath::Abs(Jx - (-139.1)) < 44.0 && FMath::Abs(Jy - 309.2) < 44.0);
								const double TopZM = (bNearDiplomaticSkyport || bNearTwinStarport) ? 3.16 : 3.31;
								// Unit cube is 1 m^3 centered at origin: scale (16.4, 16.4, 4.0) centered at TopZM - 2.0 m
								// puts exact top face at TopZM with a 4.0 m deep concrete skirt!
								const FTransform SlabXf = InstanceLocalTransform(
									FVector(Jx, Jy, TopZM - 2.0), 6.0, 0.0, 0.0, FVector(16.4, 16.4, 4.0), bModularV2);
								const int32 SlabIdx = SubDeckHism->AddInstance(SlabXf, false);
								FSpaceWeatheringValues SlabWeather = ResolveInstanceWeathering(
									TEXT("native_pbr"), TEXT("meridian_seam_chunk_10"), FVector(Jx, Jy, TopZM));
								SlabWeather.DirtGrime = FMath::Min(SlabWeather.DirtGrime, 0.16f);
								SlabWeather.FloorScuffDust = FMath::Min(SlabWeather.FloorScuffDust, 0.14f);
								SlabWeather.OilRustStreaks = FMath::Min(SlabWeather.OilRustStreaks, 0.10f);
								ApplyHismInstanceWeathering(
									SubDeckHism,
									SlabIdx,
									SlabWeather,
									ComputeDeterministicWeatheringSeed(SiteKeyName, SlabXf.GetLocation(), SlabIdx ^ 0x6B29));

								FFootprintClearing PlazaClearing;
								PlazaClearing.RelTransform = InstanceLocalTransform(FVector(Jx, Jy, TopZM), 6.0, 0.0, 0.0, 1.0, bModularV2);
								PlazaClearing.BoxCm = FBox(FVector(-920.0, -920.0, -450.0), FVector(920.0, 920.0, 450.0));
								PlazaClearing.bTreesAndRocksOnly = false;
								TerraceWalkwayClearings.Add(MoveTemp(PlazaClearing));
								++AddedSubSlabs;
								++Count;
							}
						}
						if (AddedSubSlabs > 0)
						{
							SubDeckHism->MarkRenderStateDirty();
							Blocks.Add(SubDeckHism);
							UE_LOG(LogTemp, Display,
								TEXT("[site] %s: synthesized %d bollard-free architectural granite sub-deck slabs across waterfront civic core"),
								*SiteKeyName, AddedSubSlabs);
						}
						else
						{
							SubDeckHism->DestroyComponent();
						}
					}
				}

				if (AddedDeckTiles > 0)
				{
					DeckHism->MarkRenderStateDirty();
					Blocks.Add(DeckHism);
					UE_LOG(LogTemp, Display, TEXT("[site] %s: synthesized %d walkable civic plaza/pad deck tiles"), *SiteKeyName, AddedDeckTiles);
				}
				else
				{
					DeckHism->DestroyComponent();
				}
			}
		}
	}

	// Explicit site JSON clear_boxes: [[x, y, z, hx, hy, hz, yaw], ...] or [{"min":[...],"max":[...],"yaw_deg":...}] in metres.
	// When present, these authored footprints replace the fallback auto-mesh boxes so every
	// building/pad/road/walkway gets one exact tight clearing without duplicate boxes.
	struct FReportPadFootprint
	{
		FVector2D CenterM = FVector2D::ZeroVector;
		double HalfXM = 17.0;
		double HalfYM = 17.0;
	};
	TArray<FReportPadFootprint> ReportPadFootprints;
	{
		const TArray<TSharedPtr<FJsonValue>>* PadFootprintArr = nullptr;
		if (Report->TryGetArrayField(TEXT("pads"), PadFootprintArr) && PadFootprintArr)
		{
			for (const TSharedPtr<FJsonValue>& PVal : *PadFootprintArr)
			{
				const TSharedPtr<FJsonObject> PObj = PVal.IsValid() ? PVal->AsObject() : nullptr;
				FVector PCentre;
				if (!PObj.IsValid() || !Triple(PObj, TEXT("centre"), PCentre))
				{
					continue;
				}
				FReportPadFootprint Fp;
				Fp.CenterM = FVector2D(PCentre.X, PCentre.Y);
				double ScalarSz = 0.0;
				const TArray<TSharedPtr<FJsonValue>>* SzArr = nullptr;
				if (PObj->TryGetNumberField(TEXT("size_m"), ScalarSz) && ScalarSz > 1.0)
				{
					Fp.HalfXM = ScalarSz * 0.5;
					Fp.HalfYM = ScalarSz * 0.5;
				}
				else if (PObj->TryGetArrayField(TEXT("size_m"), SzArr) && SzArr && !SzArr->IsEmpty())
				{
					Fp.HalfXM = FMath::Max((*SzArr)[0]->AsNumber() * 0.5, 4.0);
					Fp.HalfYM = SzArr->Num() >= 2 ? FMath::Max((*SzArr)[1]->AsNumber() * 0.5, 4.0) : Fp.HalfXM;
				}
				ReportPadFootprints.Add(Fp);
			}
		}
	}

	if (bAuthoredClearings)
	{
		ClearFootprints.Reset();
		ClearFootprints.Reserve(ClearBoxesArr->Num() * 2 + TerraceWalkwayClearings.Num() + 32);
		for (const TSharedPtr<FJsonValue>& BoxVal : *ClearBoxesArr)
		{
			if (!BoxVal.IsValid())
			{
				continue;
			}
			FVector CenterM = FVector::ZeroVector;
			FVector HalfM = FVector::ZeroVector;
			double BoxYaw = 0.0;
			const TArray<TSharedPtr<FJsonValue>>* B = nullptr;
			const TSharedPtr<FJsonObject>* BObj = nullptr;
			if (BoxVal->TryGetArray(B) && B->Num() >= 6)
			{
				CenterM = FVector((*B)[0]->AsNumber(), (*B)[1]->AsNumber(), (*B)[2]->AsNumber());
				HalfM = FVector((*B)[3]->AsNumber(), (*B)[4]->AsNumber(), (*B)[5]->AsNumber());
				BoxYaw = B->Num() >= 7 ? (*B)[6]->AsNumber() : 0.0;
			}
			else if (BoxVal->TryGetObject(BObj) && BObj && BObj->IsValid())
			{
				FVector MinM, MaxM;
				if (Triple(*BObj, TEXT("min"), MinM) && Triple(*BObj, TEXT("max"), MaxM))
				{
					CenterM = (MinM + MaxM) * 0.5;
					HalfM = (MaxM - MinM).GetAbs() * 0.5;
				}
				else if (Triple(*BObj, TEXT("centre"), CenterM) && Triple(*BObj, TEXT("extent"), HalfM))
				{
					HalfM = HalfM.GetAbs();
				}
				else
				{
					continue;
				}
				(*BObj)->TryGetNumberField(TEXT("yaw_deg"), BoxYaw);
			}
			else
			{
				continue;
			}

			// Tighten grass-clearing half-extents against baked JSON padding (e.g. Valehaven's +5.0 m pad
			// boxes & +1.8..2.0 m building/road boxes) while keeping full un-inset margins for trees/rocks!
			double GrassHalfXM = HalfM.X;
			double GrassHalfYM = HalfM.Y;
			bool bMatchedPad = false;
			for (const FReportPadFootprint& PadFp : ReportPadFootprints)
			{
				if (FVector2D::DistSquared(FVector2D(CenterM.X, CenterM.Y), PadFp.CenterM) <= 16.0)
				{
					GrassHalfXM = FMath::Min(HalfM.X, PadFp.HalfXM + 0.35);
					GrassHalfYM = FMath::Min(HalfM.Y, PadFp.HalfYM + 0.35);
					bMatchedPad = true;
					break;
				}
			}
			if (!bMatchedPad && !bReportHasTerraceField && HalfM.X < 28.0 && HalfM.Y < 28.0)
			{
				GrassHalfXM = FMath::Max(HalfM.X - 1.4, FMath::Min(HalfM.X, 2.0));
				GrassHalfYM = FMath::Max(HalfM.Y - 1.4, FMath::Min(HalfM.Y, 2.0));
			}

			const FVector CenterCm = SiteLocalCm(CenterM, bModularV2);
			const double BoxHalfZCm = FMath::Max(HalfM.Z * 100.0 + 400.0, 650.0);
			const FVector GrassHalfCm(GrassHalfXM * 100.0, GrassHalfYM * 100.0, BoxHalfZCm);
			const FVector FullHalfCm(HalfM.X * 100.0, HalfM.Y * 100.0, BoxHalfZCm);
			const double LocalYaw = bModularV2 ? -BoxYaw : BoxYaw;
			FFootprintClearing Footprint;
			Footprint.RelTransform = FTransform(FRotator(0.0, LocalYaw, 0.0), CenterCm, FVector::OneVector);
			Footprint.BoxCm = FBox(-GrassHalfCm, GrassHalfCm);
			Footprint.bTreesAndRocksOnly = false;
			ClearFootprints.Add(MoveTemp(Footprint));

			// Tight +2.2 m trunk-only clearance right around each building/pad footprint so towering redwood trunks
			// and outer branches never clip through walls while wild grass, ferns & nearby trees hug right up to the outpost.
			const FVector TrunkHalfCm(FullHalfCm.X + 220.0, FullHalfCm.Y + 220.0, FMath::Max(FullHalfCm.Z, 1800.0));
			FFootprintClearing TrunkMargin;
			TrunkMargin.RelTransform = FTransform(FRotator(0.0, LocalYaw, 0.0), CenterCm, FVector::OneVector);
			TrunkMargin.BoxCm = FBox(-TrunkHalfCm, TrunkHalfCm);
			TrunkMargin.bTreesAndRocksOnly = true;
			ClearFootprints.Add(MoveTemp(TrunkMargin));
		}
		for (FFootprintClearing& WalkClearing : TerraceWalkwayClearings)
		{
			ClearFootprints.Add(MoveTemp(WalkClearing));
		}
	}
	else if (!bModularV2 && ClearFootprints.Num() > 250)
	{
		// Legacy micro-block sitegen towns (2 m wall tiles, 1k-4k instances) lack authored clear_boxes;
		// use a clean bounding-box footprint instead of thousands of redundant 2 m boxes.
		const TSharedPtr<FJsonObject>* BoundsObj = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* BX = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* BY = nullptr;
		if (Report->TryGetObjectField(TEXT("bounds"), BoundsObj)
			&& (*BoundsObj)->TryGetArrayField(TEXT("x"), BX) && BX->Num() >= 2
			&& (*BoundsObj)->TryGetArrayField(TEXT("y"), BY) && BY->Num() >= 2)
		{
			const FVector MinCm((*BX)[0]->AsNumber() * 100.0 - 200.0, (*BY)[0]->AsNumber() * 100.0 - 200.0, -800.0);
			const FVector MaxCm((*BX)[1]->AsNumber() * 100.0 + 200.0, (*BY)[1]->AsNumber() * 100.0 + 200.0, 2000.0);
			ClearFootprints.Reset();
			FFootprintClearing Footprint;
			Footprint.RelTransform = FTransform::Identity;
			Footprint.BoxCm = FBox(MinCm, MaxCm);
			Footprint.bTreesAndRocksOnly = false;
			ClearFootprints.Add(MoveTemp(Footprint));
		}
	}
	// Graceful proxy pad anchor when running a modular_v2 site on a dev machine before /Game/Art/Modular is imported.
	if (Count == 0 && bModularV2)
	{
		UStaticMesh* FallbackPad = FPackageName::DoesPackageExist(TEXT("/Game/Blocks/SM_slab_tile"))
			? LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Blocks/SM_slab_tile.SM_slab_tile"))
			: nullptr;
		if (!FallbackPad)
		{
			UE_LOG(LogTemp, Error, TEXT("[site] %s has 0 modular meshes and SM_slab_tile is missing — refusing to spawn BasicShapes/Cube fallback!"), *SiteKeyName);
		}
		const TArray<TSharedPtr<FJsonValue>>* PadsArr = nullptr;
		if (FallbackPad && Report->TryGetArrayField(TEXT("pads"), PadsArr) && !PadsArr->IsEmpty())
		{
			UHierarchicalInstancedStaticMeshComponent* Proxy = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
			Proxy->SetupAttachment(Root);
			Proxy->SetMobility(EComponentMobility::Movable);
			Proxy->SetStaticMesh(FallbackPad);
			Proxy->SetCollisionProfileName(TEXT("BlockAll"));
			Proxy->SetCanEverAffectNavigation(false);
			Proxy->SetCullDistances(1500000, 1800000);
			Proxy->RegisterComponent();
			for (const TSharedPtr<FJsonValue>& PadVal : *PadsArr)
			{
				FVector PadCentre;
				if (Triple(PadVal->AsObject(), TEXT("centre"), PadCentre))
				{
					Proxy->AddInstance(FTransform(FRotator::ZeroRotator, SiteLocalCm(PadCentre, bModularV2), FVector(4.0, 4.0, 0.25)), false);
					++Count;
				}
			}
			Blocks.Add(Proxy);
			UE_LOG(LogTemp, Display, TEXT("[site] modular v2 running with %d landing-pad proxy anchors (import /Game/Art/Modular for full Nanite meshes)"), Count);
		}
	}
	const bool bFitMedinaSteps = SiteKeyName == TEXT("mos_karran_v2")
		&& FParse::Param(FCommandLine::Get(), TEXT("MedinaStairs"));
	for (const auto& KindPair : ByKind)
	{
		if (KindPair.Value)
		{
			if (bFitMedinaSteps) { SpaceMedinaSteps::Fit(*KindPair.Value); }
			KindPair.Value->MarkRenderStateDirty();
		}
	}
	if (bTimeFill)
	{
		// Snapshot the completed source-order arrays outside the timed interval.
		const double End = FPlatformTime::Seconds();
		uint32 PoseCRC = 0, FinishCRC = 0;
		int32 WithoutNanite = 0;
		for (const auto& Pair : ByKind)
		{
			const UHierarchicalInstancedStaticMeshComponent* Group = Pair.Value;
			if (!Group) { continue; }
			if (!Group->HasValidNaniteData()) { WithoutNanite += Group->GetInstanceCount(); }
			PoseCRC = FCrc::MemCrc32(&Pair.Key, sizeof(Pair.Key), PoseCRC);
			PoseCRC = FCrc::MemCrc32(Group->PerInstanceSMData.GetData(),
				Group->GetInstanceCount() * sizeof(FInstancedStaticMeshInstanceData), PoseCRC);
			FinishCRC = FCrc::MemCrc32(Group->PerInstanceSMCustomData.GetData(),
				Group->PerInstanceSMCustomData.Num() * sizeof(float), FinishCRC);
		}
		UE_LOG(LogTemp, Display, TEXT("[meridian-add] physics_state=%d state_ms=%.2f no_state=%d no_state_ms=%.2f"),
			FillTimes.PhysicsCount, FillTimes.WithPhysics, Count - FillTimes.PhysicsCount, FillTimes.Add - FillTimes.WithPhysics);
		UE_LOG(LogTemp, Display, TEXT("[meridian-hism] fast=%d instances=%d groups=%d no_nanite_data=%d poses=%08x finishes=%08x total_ms=%.2f reserve=%.2f mesh=%.2f setup=%.2f register=%.2f add=%.2f weather=%.2f custom=%.2f smart=%.2f tree_submit=%.2f other=%.2f tail=%.2f"),
			int32(bFillOnce), Count, ByKind.Num(), WithoutNanite, PoseCRC, FinishCRC, (End-FillStarted)*1000.,
			FillTimes.Reserve, FillTimes.Mesh, FillTimes.Setup, FillTimes.Register, FillTimes.Add,
			FillTimes.Weather, FillTimes.Custom, FillTimes.Smart, FillTimes.Trees, FillTimes.Other, (End-FillLast)*1000.);
		ReadAhead.Report();
		UE_LOG(LogTemp, Display, TEXT("[meridian-archive] full=%d retained=%d array_bytes=%llu clearings=%d"),
			int32(bKeepArchive), PlacedModularPieces.Num(), static_cast<uint64>(PlacedModularPieces.GetAllocatedSize()), ClearFootprints.Num());
	}
	UE_LOG(LogTemp, Display, TEXT("[site] laid out from blocks: %d instances, %d kinds (%d native PBR), %d legacy surfaces, %d smart-object slots, weathering=%s (0 extra actors)"),
		Count, Blocks.Num(), NativePbrKinds, BlockLooks.Num(), RegisteredSmartSlots, *ResolvedSiteBiome);
	if (bDistrictFinish)
	{
		UE_LOG(LogTemp,Display,TEXT("[district-finish] anchors=%d samples=%d clean=%d worn=%d pavement=%d"),
			WeatherDistricts.Num(),DistrictSamples,CleanSamples,ShelteredSamples,PavementSamples);
	}
	SurfaceWear.Report();
	if (SiteEnamels) { SiteEnamels->Describe(SiteKeyName); }
	if (CraftFinishes)
	{
		UE_LOG(LogTemp, Display, TEXT("[craft-finish] %s metals=%d ceramics=%d static component slots"),
			*SiteKeyName, CraftFinishes->Metals, CraftFinishes->Ceramics);
	}
	TraceSiteBlockBodies(SiteKeyName, TEXT("built"), Blocks, true);
	return Count > 0;
}

bool ASpaceSite::Trace(FHitResult& Hit, const FVector& A, const FVector& B) const
{
	FCollisionQueryParams Query(FName(TEXT("SiteNet")), true);
	if (Blocks.IsEmpty())
	{
		return Solid->LineTraceComponent(Hit, A, B, Query);
	}
	// (Against the world, and only what is this place's own counts: its blocks are too many to ask one by one.)
	for (AActor* Person : People)
	{
		Query.AddIgnoredActor(Person);
	}
	return GetWorld()->LineTraceSingleByChannel(Hit, A, B, ECC_Visibility, Query) && Hit.GetActor() == this;
}

bool ASpaceSite::Build(const FString& Name, const int32 Place, const FString& Title, bool bUseAuthoredSupports)
{
	FString Text;
	TSharedPtr<FJsonObject> Report;
	if (!Exists(Name) || !FFileHelper::LoadFileToString(Text, *ReportPath(Name))
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Report) || !Report.IsValid())
	{
		UE_LOG(LogTemp, Warning, TEXT("Site '%s' has not been built; run Tools/ue.py content"), *Name);
		return false;
	}
	ConcordResidentCount = SpaceConcord::Apply(Name, FPaths::GetPath(ReportPath(Name)), Report);
	SpaceCapitalQuay::Apply(Name, FPaths::GetPath(ReportPath(Name)), Report, ConcordResidentCount);
	SaffronResidentCount = SpaceSaffronMarket::Apply(Name, FPaths::GetPath(ReportPath(Name)), Report, ConcordResidentCount);
	SpaceSaffronMarket::OpenCounters(Name, Report);
	GardenResidentCount = SpaceWinterGarden::Apply(Name, FPaths::GetPath(ReportPath(Name)), Report, ConcordResidentCount);
	GuestHouses = FSpaceTernHouse::Apply(Name, FPaths::GetPath(ReportPath(Name)), Report, ConcordResidentCount);
	ShuttleResidentCount = SpaceShuttlePlan::Apply(Name, FPaths::GetPath(ReportPath(Name)), Report, ConcordResidentCount);
	const bool bApproachesMatched = SpaceSiteMedina::ApplyApproaches(Name, Report);
	if (WorkingStreets) { WorkingStreets->Shutdown(); WorkingStreets.Reset(); }
	if (ArcadeShops) { ArcadeShops->Cancel(); ArcadeShops.Reset(); }
	if (WaterGuild) { WaterGuild->Cancel(); WaterGuild.Reset(); }
	if (bApproachesMatched) { WaterGuild=FSpaceRainHouse::Apply(Name,Report); }
	MedinaCraft.Reset();
	if (bApproachesMatched) { MedinaCraft = FSpaceMedinaCraft::Apply(Name, Report); }
	KharisSouk.Reset();
	if (bApproachesMatched) { KharisSouk = FSpaceKharisSouk::Apply(Name, Report); }
	for (auto& Hand : UptownClock) { if (IsValid(Hand)) { Hand->DestroyComponent(); } }
	UptownClock.Reset();
	ArcadeShops=FSpaceArcades::Apply(Name,FPaths::GetPath(ReportPath(Name)),Report,
		ConcordResidentCount,ShuttleResidentCount,GuestHouses.IsValid());
	WorkingStreets=FSpaceStreetLife::Apply(Name,FPaths::GetPath(ReportPath(Name)),Report,
		ConcordResidentCount+ShuttleResidentCount+(ArcadeShops ? ArcadeShops->AddedResidents : 0));
	FittedHomes=FSpaceMeridianHomes::Apply(Name,FPaths::GetPath(ReportPath(Name)),Report);
	SpaceMeridianShops::Apply(Name,FPaths::GetPath(ReportPath(Name)),Report);
	SpaceMeridianWindward::Apply(Name,Report);
	if (QuarterLighting) { QuarterLighting->Stop(); QuarterLighting.Reset(); }
	QuarterLighting = SpaceMeridianQuarters::Apply(Name, FPaths::GetPath(ReportPath(Name)), Text, Report, QuarterWalks);
	SeededStaffCount = INDEX_NONE;
	Report->TryGetNumberField(TEXT("seeded_staff_count"), SeededStaffCount);
	if (!bApproachesMatched)
	{
		UE_LOG(LogTemp, Warning, TEXT("[site] stale Mos Karran approaches. Using V4 streets and interiors."));
	}
	if (!SiteKeyName.IsEmpty())
	{
		SmartObjectRegistry.UnregisterSite(FName(*SiteKeyName));
	}
	ConversationDirector.Reset();
	StreamedSmartObjectBuildings.Reset();
	ActiveNearFaceCount = 0;
	if (MarketRun)
	{
		MarketRun->Shutdown();
		MarketRun.Reset();
	}
	if (OrbitalShuttle)
	{
		OrbitalShuttle->Shutdown();
		OrbitalShuttle.Reset();
	}
	if (NextTransit)
	{
		NextTransit->Shutdown();
		NextTransit.Reset();
	}
	SiteKeyName = Name;
	SitePlace = Place;
	SiteTitle = Title;
	bIsModularV2 = false;
	EnsureSmartObjectDefinitionsLoaded();
	ClearFootprints.Reset();
	SuppressedExteriorPieceIndices.Reset();
	SuppressedNeighborBuildings.Reset();
	OccupiedInteriorBuildingIdx = INDEX_NONE;
	PlacedModularPieces.Reset();
	bAutoSupportPylons = true;
	ManualSupportPylons.Reset();
	bHasTerraceField = false;
	bAppliedTerraceFieldToPlanet = false;
	ParsedTerraceField = planet::TerrainModel::SiteTerraceField{};
	ParsedTerracePadPatches.Reset();
	bHasInteriorDeltaZField = false;
	InteriorDeltaZField = planet::TerrainModel::SiteTerraceField{};
	DestroyAdaptiveFoundations();
	// Only the NEXT city placement in GameMode opts into finished piers
	// and skirts. Other sites and direct Build/Bind callers stay adaptive.
	bBuiltAdaptiveFoundations = bUseAuthoredSupports && Name == TEXT("meridian_next_v2")
		&& !FParse::Param(FCommandLine::Get(), TEXT("PriorMeridianArchive"));
	DestroyDiegeticTerminals();
	DestroyPersistentSlidingDoors();
	SiteTerminalMounts.Reset();
	SpaceFrontierWorks::Fit(*this, Name, Report);
	SiteEnamels = FSpaceSiteEnamels::Select(Name, Report);
	CraftFinishes = FSpaceSettlementCraft::For(Name);
	if (Report->HasField(TEXT("instances")))
	{
		if (!BuildBlocks(Report))
		{
			return false;
		}
	}
	else
	{
		UStaticMesh* LookMesh = LoadObject<UStaticMesh>(nullptr, *MeshPath(Name, TEXT("")));
		Look->SetStaticMesh(LookMesh);
		Solid->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, *MeshPath(Name, TEXT("_collision"))));
		if (LookMesh)
		{
			FFootprintClearing MonoFootprint;
			MonoFootprint.RelTransform = FTransform(FRotator(0.0, -90.0, 0.0), FVector::ZeroVector, FVector::OneVector);
			MonoFootprint.BoxCm = LookMesh->GetBounds().GetBox().ExpandBy(FVector(150.0, 150.0, 250.0));
			MonoFootprint.bTreesAndRocksOnly = false;
			ClearFootprints.Add(MoveTemp(MonoFootprint));
		}
	}

	// Landing pads.
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (Report->TryGetArrayField(TEXT("pads"), Entries))
	{
		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			const TSharedPtr<FJsonObject> Object = Entry->AsObject();
			FVector Centre, Nose(1.0, 0.0, 0.0);
			if (!Triple(Object, TEXT("centre"), Centre))
			{
				continue;
			}
			// Match the +12 cm lift applied to flush Z~0 SM_rf3_cargo_pad_apron_36m decks so parked ships sit flush.
			if (FMath::Abs(Centre.Z) < 0.25)
			{
				const FVector ExpectedLocalCm = SiteLocalCm(Centre, bIsModularV2);
				for (const FPlacedModularPiece& Piece : PlacedModularPieces)
				{
					if (Piece.BlockName.Contains(TEXT("rf3_cargo_pad_apron_36m"), ESearchCase::IgnoreCase))
					{
						const FVector PLoc = Piece.LocalTransform.GetLocation();
						if (FVector2D::DistSquared(FVector2D(PLoc.X, PLoc.Y), FVector2D(ExpectedLocalCm.X, ExpectedLocalCm.Y)) < 360000.0
							&& PLoc.Z > ExpectedLocalCm.Z + 5.0)
						{
							Centre.Z = PLoc.Z * 0.01;
							break;
						}
					}
				}
			}
			Triple(Object, TEXT("nose"), Nose);
			ASpaceShip::FPad Pad;
			Pad.Place = Place;
			FString PadName;
			Object->TryGetStringField(TEXT("name"), PadName);
			Pad.Name = Title + TEXT("  ") + PadName.ToUpper().Replace(TEXT("_"), TEXT(" "));
			Pad.CentreCm = ToWorld(Centre);
			Pad.Up = GetActorUpVector();
			const FVector NoseWorld = ToWorldDirection(Nose);
			Pad.Nose = (NoseWorld - Pad.Up * FVector::DotProduct(NoseWorld, Pad.Up)).GetSafeNormal();
			const TArray<TSharedPtr<FJsonValue>>* Sides = nullptr;
			if (!Object->TryGetNumberField(TEXT("size_m"), Pad.SizeM) && Object->TryGetArrayField(TEXT("size_m"), Sides) && Sides->Num() > 0)
			{
				// (Some reports give a pad's two sides: the lesser is the room a ship has.)
				Pad.SizeM = (*Sides)[0]->AsNumber();
				for (const TSharedPtr<FJsonValue>& Side : *Sides)
				{
					Pad.SizeM = FMath::Min(Pad.SizeM, Side->AsNumber());
				}
			}
			Object->TryGetNumberField(TEXT("clear_height_m"), Pad.ClearM);
			LandingPads.Add(Pad);

			// Emit a diegetic pad-side terminal mount descriptor for Lane 1 interactive screens.
			{
				const FVector PadOriginLocalCm = SiteLocalCm(Centre, bIsModularV2);
				FVector PadNoseLocal = SiteLocalDirection(Nose, bIsModularV2);
				if (PadNoseLocal.IsNearlyZero())
				{
					PadNoseLocal = FVector::ForwardVector;
				}
				const FVector PadRightLocal = FVector(-PadNoseLocal.Y, PadNoseLocal.X, 0.0).GetSafeNormal();
				const double TerminalOffsetCm = FMath::Max(Pad.SizeM * 50.0 - 120.0, 350.0);
				// The Capital Quay decks have a fitted screen at the boarding
				// desk, safely outside the entire open landing volume.
				FVector ScreenPoint;
				const FVector TermPosCm = Triple(Object, TEXT("terminal_centre"), ScreenPoint)
					? SiteLocalCm(ScreenPoint, bIsModularV2)
					: PadOriginLocalCm + PadRightLocal * TerminalOffsetCm + FVector(0.0, 0.0, 145.0);
				const double TermYawDeg = FMath::RadiansToDegrees(FMath::Atan2(-PadRightLocal.Y, -PadRightLocal.X));
				FSiteTerminalMount PadMount;
				PadMount.Kind = FSiteTerminalMount::EKind::PadTerminal;
				PadMount.TargetIndex = LandingPads.Num() - 1;
				PadMount.StopIndex = INDEX_NONE;
				PadMount.OwnerBuildingIdx = INDEX_NONE;
				PadMount.LocalTransformCm = FTransform(FRotator(0.0, TermYawDeg, 0.0), TermPosCm, FVector::OneVector);
				PadMount.SizeCm = FVector2D(68.0, 92.0);
				PadMount.Label = Pad.Name;
				PadMount.bOwnStand = !Object->HasField(TEXT("terminal_centre"));
				SiteTerminalMounts.Add(MoveTemp(PadMount));
			}

			// Keep landing pads 100% spotless of grass, shrubs, rocks, and trees while letting grass hug the curb,
			// plus a tight +5.5 m trunk/boulder margin so branches don't clip landed ship wingtips while trees still frame the pad naturally.
			const double PadHalfCm = FMath::Max(Pad.SizeM * 50.0, 800.0) + 35.0;
			FFootprintClearing PadFootprint;
			PadFootprint.RelTransform = FTransform(FRotator::ZeroRotator, SiteLocalCm(Centre, bIsModularV2), FVector::OneVector);
			PadFootprint.BoxCm = FBox(FVector(-PadHalfCm, -PadHalfCm, -400.0), FVector(PadHalfCm, PadHalfCm, 600.0));
			PadFootprint.bTreesAndRocksOnly = false;
			ClearFootprints.Add(MoveTemp(PadFootprint));

			const double SafetyHalfCm = PadHalfCm + 550.0;
			FFootprintClearing PadFlightSafety;
			PadFlightSafety.RelTransform = FTransform(FRotator::ZeroRotator, SiteLocalCm(Centre, bIsModularV2), FVector::OneVector);
			PadFlightSafety.BoxCm = FBox(FVector(-SafetyHalfCm, -SafetyHalfCm, -500.0), FVector(SafetyHalfCm, SafetyHalfCm, 2200.0));
			PadFlightSafety.bTreesAndRocksOnly = true;
			ClearFootprints.Add(MoveTemp(PadFlightSafety));
		}
	}

	const TSharedPtr<FJsonObject>* Way = nullptr;
	FVector Point, Along;
	if (Report->TryGetObjectField(TEXT("approach"), Way) && Triple(*Way, TEXT("point"), Point) && Triple(*Way, TEXT("facing"), Along))
	{
		bHasApproach = true;
		ApproachAtCm = ToWorld(Point);
		ApproachFaceCm = ApproachAtCm + ToWorldDirection(Along) * 100000.0;
	}

	// Lamps: one light for each the report lists.
	int32 Lamps = 0;
	if (Report->TryGetArrayField(TEXT("lights"), Entries) || Report->TryGetArrayField(TEXT("lamps"), Entries))
	{
		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			const TSharedPtr<FJsonObject> Object = Entry->AsObject();
			FVector Colour(1.0, 0.93, 0.82);
			if (!Triple(Object, TEXT("point"), Point))
			{
				continue;
			}
			Triple(Object, TEXT("colour"), Colour);
			const int32 Panels = InstallPanelBank(*this,Root,bIsModularV2,Object,FLinearColor(Colour));
			if (Panels > 0)
			{
				Lamps += Panels;
				continue;
			}
			double Lumens = 60000.0;
			double RadiusM = 14.0;
			Object->TryGetNumberField(TEXT("lumens_suggested"), Lumens);
			Object->TryGetNumberField(TEXT("radius_m"), RadiusM);
			UPointLightComponent* Lamp = NewObject<UPointLightComponent>(this);
			Lamp->SetupAttachment(Root);
			Lamp->SetMobility(EComponentMobility::Movable);
			Lamp->SetRelativeLocation(SiteLocalCm(Point, bIsModularV2));
			Lamp->SetIntensityUnits(ELightUnits::Lumens);
			// (The refinery's hall is dark iron, which swallows light: its lamps are turned well up.)
			Lamp->SetIntensity(static_cast<float>(Lumens) * LampScale * (Name == TEXT("anchorage") ? 3.2f : 1.f));
			Lamp->SetLightColor(FLinearColor(Colour));
			// Small practical sources need a short falloff so a counter or
			// maintenance lamp does not also light the pavement across a wall.
			double EmitterM = .75;
			const bool bFittedSource = Object->TryGetNumberField(TEXT("source_radius_m"), EmitterM);
			// (The floodlights on a station's hull: seen from a ship that is still a kilometre away.)
			bool bWorkLight = false;
			Object->TryGetBoolField(TEXT("work_light"), bWorkLight);
			Lamp->SetAttenuationRadius(static_cast<float>(FMath::Clamp(RadiusM * 100.0, bFittedSource ? 100.0 : 1400.0, bWorkLight ? 9000.0 : 2200.0)));
			Lamp->SetSourceRadius(static_cast<float>(FMath::Clamp(EmitterM * 100., 3., 90.)));
			Lamp->SetCastShadows(false);
			// A lamp lights its local street block (~120 m draw distance, smooth 30 m fade) so dense
			// megacities (1,343 lamps in Port Meridian) don't flood Clustered Light Grid while distant
			// city glow shines via Emissive meshes + Lumen GI.
			bool bInOrbit = Name == TEXT("station") || Name == TEXT("anchorage");
			bool bJsonOrbit = false;
			if (Report->TryGetBoolField(TEXT("in_orbit"), bJsonOrbit) && bJsonOrbit)
			{
				bInOrbit = true;
			}
			FString SiteKind;
			if (Report->TryGetStringField(TEXT("kind"), SiteKind) && SiteKind == TEXT("station"))
			{
				bInOrbit = true;
			}
			Lamp->MaxDrawDistance = bWorkLight ? 250000.f : bInOrbit ? 42000.f : 12000.f;
			Lamp->MaxDistanceFadeRange = bWorkLight ? 60000.f : bInOrbit ? 8000.f : 3000.f;
			Lamp->RegisterComponent();
			++Lamps;
		}
	}

	// Where people stand, and the rounds they stroll.
	if (Report->TryGetArrayField(TEXT("npc_spots"), Entries) || Report->TryGetArrayField(TEXT("spots"), Entries))
	{
		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			const TSharedPtr<FJsonObject> Object = Entry->AsObject();
			FSpot Spot;
			FVector Way3(1.0, 0.0, 0.0);
			if (!Triple(Object, TEXT("point"), Point))
			{
				continue;
			}
			Triple(Object, TEXT("facing"), Way3);
			Object->TryGetStringField(TEXT("role"), Spot.Role);
			Object->TryGetStringField(TEXT("pose"), Spot.Pose);
			Object->TryGetBoolField(TEXT("social"), Spot.bSocial);
			Object->TryGetBoolField(TEXT("waiting_for_car"), Spot.bWaitingForCar);
			Spot.AtCm = ToWorld(Point);
			Spot.Facing = ToWorldDirection(Way3);
			// Short shop visits with baked sightlines. Each entry stores
			// a foot point and which stall, clock or window to look towards.
			const TArray<TSharedPtr<FJsonValue>>* Windows = nullptr;
			if (Object->TryGetArrayField(TEXT("windows"), Windows) && Windows->Num() >= 2 && Windows->Num() <= 14)
			{
				Spot.Windows.Add({Spot.AtCm, Spot.Facing, 6.});
				for (const auto& EntryPoint : *Windows)
				{
					const TSharedPtr<FJsonObject>* Window = nullptr;
					FVector Where, View;
					double Hold = 0.;
					if (!EntryPoint->TryGetObject(Window) || !Triple(*Window, TEXT("point"), Where)
						|| !Triple(*Window, TEXT("facing"), View) || View.IsNearlyZero()
						|| !(*Window)->TryGetNumberField(TEXT("seconds"), Hold) || !FMath::IsFinite(Hold)
						|| Where.ContainsNaN() || View.ContainsNaN())
					{
						Spot.Windows.Reset();
						break;
					}
					Spot.Windows.Add({ToWorld(Where), ToWorldDirection(View), FMath::Clamp(Hold, 0., 30.)});
				}
			}
			Spots.Add(MoveTemp(Spot));

			// Keep NPC standing spots free of tree trunks and solid boulders while letting grass continue nearby.
			FFootprintClearing SpotClear;
			SpotClear.RelTransform = FTransform(FRotator::ZeroRotator, SiteLocalCm(Point, bIsModularV2), FVector::OneVector);
			SpotClear.BoxCm = FBox(FVector(-320.0, -320.0, -300.0), FVector(320.0, 320.0, 500.0));
			SpotClear.bTreesAndRocksOnly = true;
			ClearFootprints.Add(MoveTemp(SpotClear));
		}
	}
	if (Report->TryGetArrayField(TEXT("walk_paths"), Entries) || Report->TryGetArrayField(TEXT("walks"), Entries))
	{
		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			// Raw paths are legacy loops. An authored open street has a
			// final endpoint and no implied chord back to its start.
			bool bClosed = true;
			const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
			if (!Entry->TryGetArray(Points))
			{
				const TSharedPtr<FJsonObject> Object = Entry->AsObject();
				if (!Object.IsValid() || !(Object->TryGetArrayField(TEXT("points"), Points) || Object->TryGetArrayField(TEXT("waypoints"), Points)))
				{
					continue;
				}
				Object->TryGetBoolField(TEXT("closed"), bClosed);
			}
			TArray<FVector> Loop;
			TArray<FVector> LocalPtsCm;
			for (const TSharedPtr<FJsonValue>& Each : *Points)
			{
				if (TripleOf(Each, Point))
				{
					Loop.Add(ToWorld(Point));
					LocalPtsCm.Add(SiteLocalCm(Point, bIsModularV2));
				}
			}
			if (Loop.Num() == 2 && !Loop[0].Equals(Loop[1], 1.))
			{
				if (QuarterWalks) { QuarterWalks->Bind(*this,Entry,bClosed,Loop,Passages.Num(),true); }
				Passages.Add(MoveTemp(Loop));
			}
			else if (Loop.Num() >= 3)
			{
				if (QuarterWalks) { QuarterWalks->Bind(*this,Entry,bClosed,Loop,Paths.Num(),false); }
				if (!bClosed) { OpenWalks.Add(Paths.Num()); }
				Paths.Add(MoveTemp(Loop));
			}
			// Keep pedestrian walk corridors free of tree trunks & solid boulders while letting lush grass & wildflowers edge them.
			for (int32 Seg = 0; Seg + 1 < LocalPtsCm.Num(); ++Seg)
			{
				const FVector A = LocalPtsCm[Seg];
				const FVector B = LocalPtsCm[Seg + 1];
				const FVector Delta = B - A;
				const double SegLen = FVector2D(Delta.X, Delta.Y).Size();
				if (SegLen < 50.0)
				{
					continue;
				}
				const double SegYaw = FMath::RadiansToDegrees(FMath::Atan2(Delta.Y, Delta.X));
				FFootprintClearing WalkClear;
				WalkClear.RelTransform = FTransform(FRotator(0.0, SegYaw, 0.0), (A + B) * 0.5, FVector::OneVector);
				WalkClear.BoxCm = FBox(FVector(-SegLen * 0.5 - 260.0, -280.0, -300.0), FVector(SegLen * 0.5 + 260.0, 280.0, 500.0));
				WalkClear.bTreesAndRocksOnly = true;
				ClearFootprints.Add(MoveTemp(WalkClear));
			}
		}
	}
	const TSharedPtr<FJsonObject>* Named = nullptr;
	if (Report->TryGetObjectField(TEXT("player_spots"), Named))
	{
		for (const auto& Pair : (*Named)->Values)
		{
			FSpot Spot;
			FVector Way3(1.0, 0.0, 0.0);
			const TSharedPtr<FJsonObject>* SpotObjPtr = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* SpotArrPtr = nullptr;
			if (Pair.Value.IsValid() && Pair.Value->TryGetObject(SpotObjPtr) && SpotObjPtr && SpotObjPtr->IsValid())
			{
				if (Triple(*SpotObjPtr, TEXT("point"), Point))
				{
					// The smaller ports encode a heading in degrees, like array-form spots.
					double Heading = 0.0;
					if (!Triple(*SpotObjPtr, TEXT("facing"), Way3) && (*SpotObjPtr)->TryGetNumberField(TEXT("yaw"), Heading))
					{
						const double Angle = FMath::DegreesToRadians(Heading);
						Way3 = FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
					}
					Spot.AtCm = ToWorld(Point);
					Spot.Facing = ToWorldDirection(Way3);
					PlayerSpots.Add(FString(*Pair.Key), Spot);
				}
			}
			else if (Pair.Value.IsValid() && Pair.Value->TryGetArray(SpotArrPtr) && SpotArrPtr && SpotArrPtr->Num() >= 3)
			{
				Point = FVector((*SpotArrPtr)[0]->AsNumber(), (*SpotArrPtr)[1]->AsNumber(), (*SpotArrPtr)[2]->AsNumber());
				const double YawDeg = SpotArrPtr->Num() >= 4 ? (*SpotArrPtr)[3]->AsNumber() : 0.0;
				const double YawRad = FMath::DegreesToRadians(YawDeg);
				Way3 = FVector(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.0);
				Spot.AtCm = ToWorld(Point);
				Spot.Facing = ToWorldDirection(Way3);
				PlayerSpots.Add(FString(*Pair.Key), Spot);
			}
		}
	}
	// Optional explicit support-pylon controls: allows manually placed hero bases (e.g. Cloudspire Garrison)
	// to disable automatic pylon scatter ("auto_support_pylons": false) and author centered "support_pylons".
	{
		bool bJsonAutoSupportPylons = true;
		if (Report->TryGetBoolField(TEXT("auto_support_pylons"), bJsonAutoSupportPylons))
		{
			bAutoSupportPylons = bJsonAutoSupportPylons;
		}
		const TArray<TSharedPtr<FJsonValue>>* SupportPylonsArr = nullptr;
		if (Report->TryGetArrayField(TEXT("support_pylons"), SupportPylonsArr) && SupportPylonsArr)
		{
			ManualSupportPylons.Reserve(SupportPylonsArr->Num());
			for (const TSharedPtr<FJsonValue>& PylonVal : *SupportPylonsArr)
			{
				const TSharedPtr<FJsonObject> PylonObj = PylonVal.IsValid() ? PylonVal->AsObject() : nullptr;
				if (!PylonObj.IsValid())
				{
					continue;
				}
				double PylonX = 0.0;
				double PylonY = 0.0;
				if (!PylonObj->TryGetNumberField(TEXT("x"), PylonX)
					|| !PylonObj->TryGetNumberField(TEXT("y"), PylonY))
				{
					continue;
				}
				double PylonDeckZM = -3.2;
				PylonObj->TryGetNumberField(TEXT("deck_z"), PylonDeckZM);
				double PylonWidthM = 10.0;
				PylonObj->TryGetNumberField(TEXT("width_m"), PylonWidthM);
				double PylonYawDeg = 0.0;
				PylonObj->TryGetNumberField(TEXT("yaw_deg"), PylonYawDeg);

				FManualSupportPylon ManualPylonSpec;
				ManualPylonSpec.SiteLocalTopCm = SiteLocalCm(FVector(PylonX, PylonY, PylonDeckZM), bIsModularV2);
				ManualPylonSpec.WidthM = FMath::Clamp(PylonWidthM, 1.0, 24.0);
				ManualPylonSpec.LocalYawDeg = bIsModularV2 ? -PylonYawDeg : PylonYawDeg;
				ManualSupportPylons.Add(ManualPylonSpec);
			}
		}
	}

	bHasTerraceField = SpaceSiteAdaptiveDetail::ParseTerraceFieldObject(
		Report,
		bIsModularV2,
		ParsedTerraceField,
		ParsedTerracePadPatches,
		&InteriorDeltaZField,
		&bHasInteriorDeltaZField);
	BuildElevators(Report);
	const TArray<TSharedPtr<FJsonValue>>* Fitted = nullptr;
	Report->TryGetArrayField(TEXT("medina_fitted_towers"), Fitted);
	if (!Fitted) { BuildDiegeticTerminals(); }
	if (Name == TEXT("orbit_highport") || Name == TEXT("orbit_anchorage"))
	{
		OrbitalShuttle = FSpaceOrbitalShuttle::Build(*this, Report);
		if (OrbitalShuttle) { SetActorTickEnabled(true); }
	}
	// Track Q6: Automatically arm near-field (28 m load / 45 m unload) multi-room city interior streaming
	// whenever a deterministic V2 sidecar manifest exists for this city (Port Meridian, Mos Karran, etc.).
	if (SaffronResidentCount > 0)
	{
		MarketRun = FSpaceSaffronRun::Open(*this);
		SetActorTickEnabled(true);
	}
	if (WorkingStreets) { WorkingStreets->Start(*this); SetActorTickEnabled(true); }
	if (QuarterLighting) { SetActorTickEnabled(true); }
	const FString InteriorSlug = bApproachesMatched ? Name : FString(TEXT("mos_karran_v4"));
	if (!FSpaceCityInteriorManifest::ResolveSidecarPath(InteriorSlug).IsEmpty())
	{
		LoadCityInteriorManifest(InteriorSlug, bIsModularV2, Fitted);
	}
	if (Fitted) { BuildDiegeticTerminals(); }
	UE_LOG(LogTemp, Display, TEXT("[site] %s: %d pads, %d lamps, %d places for people, %d paths, %d elevators, %d diegetic terminals"),
		*Title, LandingPads.Num(), Lamps, Spots.Num(), Paths.Num(), ElevatorRuntimes.Num(), DiegeticTerminals.Num());
	if (QuarterLighting) { SpaceFarCity::Raise(*this); }
	return true;
}

bool ASpaceSite::LoadCityInteriorManifest(const FString& InCitySlug, const bool bUseModularV2Frame,
	const TArray<TSharedPtr<FJsonValue>>* FittedTowers)
{
	ClearStreamedCityInteriors();
	CityInteriorManifest.Reset();
	CityInteriorStreamer.Reset();
	bHasCityInteriorManifest = false;
	LastInteriorStreamViewerCm = FVector(1.0e12, 1.0e12, 1.0e12);
	bIsModularV2 = bUseModularV2Frame;

	const FString SidecarPath = FSpaceCityInteriorManifest::ResolveSidecarPath(InCitySlug);
	if (SidecarPath.IsEmpty())
	{
		return false;
	}
	FString Err;
	if (!CityInteriorManifest.LoadFromFile(SidecarPath, &Err, FittedTowers))
	{
		UE_LOG(LogTemp, Warning, TEXT("[site] failed loading city interior manifest '%s': %s"), *SidecarPath, *Err);
		return false;
	}
	if (WaterGuild && InCitySlug==TEXT("mos_karran_v2")) { WaterGuild->Furnish(CityInteriorManifest); }
	if (KharisSouk && InCitySlug == TEXT("mos_karran_v2")) { KharisSouk->Furnish(CityInteriorManifest); }
	if (GuestHouses && InCitySlug == TEXT("meridian_next_v2")) { GuestHouses->Furnish(CityInteriorManifest); }
	if (FittedHomes && InCitySlug == TEXT("meridian_next_v2")) { FittedHomes->Furnish(CityInteriorManifest); }
	if (ArcadeShops && InCitySlug==TEXT("meridian_next_v2"))
	{
		ArcadeShops->Furnish(CityInteriorManifest);
		ArcadeShops->Clock(*this,UptownClock);
	}
	if (bHasInteriorDeltaZField)
	{
		ApplyTerraceDeltaToInteriorManifest();
	}
	if (SiteKeyName.IsEmpty())
	{
		SiteKeyName = InCitySlug;
	}
	EnsureSmartObjectDefinitionsLoaded();

	// Hydrate canonical sidecar building elevators into ElevatorRuntimes when exterior JSON lacked top-level elevators[].
	if (ElevatorRuntimes.IsEmpty() && !CityInteriorManifest.CanonicalElevators.IsEmpty())
	{
		UStaticMesh* CompactCar = nullptr;
		if (CityInteriorManifest.CityId == TEXT("mos_karran_medina_v1") && SpaceSiteMedina::FittedLiftAvailable())
		{
			FString Path;
			if (ResolveDirectMeshPath(SpaceSiteMedina::LiftPackage, Path))
			{
				CompactCar = LoadObject<UStaticMesh>(nullptr, *Path);
			}
		}
		TMap<FString, UStaticMesh*> CabMeshCache;
		ElevatorRuntimes.Reserve(CityInteriorManifest.CanonicalElevators.Num());
		ElevatorCabMeshes.Reserve(CityInteriorManifest.CanonicalElevators.Num());

		for (const FSpaceCityInteriorElevatorRef& Ref : CityInteriorManifest.CanonicalElevators)
		{
			if (Ref.ShaftId.IsEmpty() || Ref.StopsZM.Num() < 2)
			{
				continue;
			}
			FElevatorRuntime Elev;
			Elev.ShaftId = Ref.ShaftId;
			Elev.Domain = Ref.Domain;
			Elev.Style = Ref.Style;
			Elev.SpeedCmPerSec = FMath::Max(Ref.SpeedMps, 0.5) * 100.0;
			const bool bCompact = CompactCar && Ref.Style == TEXT("frontier_salvage_hoist");
			Elev.CabSizeCm = FVector(265.0, bCompact ? 265.0 : 290.0, 310.0);
			Elev.CabYawDeg = bCompact ? Ref.CabYawDeg : 0.0;
			Elev.bFittedSalvageCar = bCompact;
			Elev.CabOriginLocalCm = SiteLocalCm(Ref.CabPosM, bIsModularV2);

			Elev.Stops.Reserve(Ref.StopsZM.Num());
			for (int32 StopIdx = 0; StopIdx < Ref.StopsZM.Num(); ++StopIdx)
			{
				FElevatorStop Stop;
				Stop.FloorIdx = StopIdx;
				Stop.Label = bCompact && Ref.StopLabels.IsValidIndex(StopIdx) && !Ref.StopLabels[StopIdx].IsEmpty()
					? Ref.StopLabels[StopIdx] : FString::Printf(TEXT("L%d"), StopIdx + 1);
				Stop.ZLocalM = Ref.StopsZM[StopIdx];
				Stop.PortalLocalCm = FVector(Elev.CabOriginLocalCm.X, Elev.CabOriginLocalCm.Y, Stop.ZLocalM * 100.0);
				if (bCompact)
				{
					Stop.PortalLocalCm += FRotator(0., -Elev.CabYawDeg, 0.).RotateVector(FVector(0., 143.9, 0.));
				}
				Elev.Stops.Add(MoveTemp(Stop));
			}

			int32 StartIdx = 0;
			double BestZDiff = TNumericLimits<double>::Max();
			for (int32 StopIdx = 0; StopIdx < Elev.Stops.Num(); ++StopIdx)
			{
				const double Diff = FMath::Abs(Elev.Stops[StopIdx].ZLocalM - Ref.CabPosM.Z);
				if (Diff < BestZDiff)
				{
					BestZDiff = Diff;
					StartIdx = StopIdx;
				}
			}
			Elev.CurrentStopIdx = StartIdx;
			Elev.TargetStopIdx = StartIdx;
			Elev.CurrentZLocalCm = Elev.Stops[StartIdx].ZLocalM * 100.0;
			Elev.StartZLocalCm = Elev.CurrentZLocalCm;
			Elev.CabOriginLocalCm.Z = Elev.CurrentZLocalCm;
			Elev.CurrentYawDeg = Elev.CabYawDeg;
			Elev.StartYawDeg = Elev.CurrentYawDeg;
			Elev.TargetYawDeg = Elev.CurrentYawDeg;
			Elev.bMoving = false;

			Elev.CallPanelLocalCm.Reserve(Elev.Stops.Num());
			Elev.CallPanelFloorIdx.Reserve(Elev.Stops.Num());
			for (int32 StopIdx = 0; StopIdx < Elev.Stops.Num(); ++StopIdx)
			{
				const FVector Offset = bCompact
					? FRotator(0., -Elev.CabYawDeg, 0.).RotateVector(FVector(136.65, 6., 138.))
					: FVector(0., 0., 138.);
				Elev.CallPanelLocalCm.Add(Elev.Stops[StopIdx].PortalLocalCm + Offset);
				Elev.CallPanelFloorIdx.Add(StopIdx);
			}

			UStaticMesh* LoadedCabMesh = bCompact ? CompactCar : nullptr;
			if (!LoadedCabMesh && !Ref.CabStaticMeshPath.IsEmpty())
			{
				if (UStaticMesh** Cached = CabMeshCache.Find(Ref.CabStaticMeshPath))
				{
					LoadedCabMesh = *Cached;
				}
				else
				{
					FString ResolvedCabPath;
					if (ResolveDirectMeshPath(Ref.CabStaticMeshPath, ResolvedCabPath))
					{
						LoadedCabMesh = LoadObject<UStaticMesh>(nullptr, *ResolvedCabPath);
					}
					CabMeshCache.Add(Ref.CabStaticMeshPath, LoadedCabMesh);
				}
			}

			UStaticMeshComponent* CabComp = NewObject<UStaticMeshComponent>(this);
			CabComp->SetupAttachment(Root);
			CabComp->SetMobility(EComponentMobility::Movable);
			if (LoadedCabMesh)
			{
				CabComp->SetStaticMesh(LoadedCabMesh);
			}
			CabComp->SetCollisionProfileName(TEXT("BlockAll"));
			CabComp->SetCanEverAffectNavigation(false);
			CabComp->SetCullDistance(18000.f);
			Elev.CabMesh = CabComp;
			CabComp->SetRelativeTransform(FitElevatorCabVisualTransform(ElevatorCabLocalTransform(Elev), CabComp, Elev.CabSizeCm));
			if (GetWorld())
			{
				CabComp->RegisterComponent();
			}
			ElevatorCabMeshes.Add(CabComp);
			ElevatorRuntimes.Add(MoveTemp(Elev));
			BuildElevatorDoorsAndMounts(ElevatorRuntimes.Num() - 1);
		}
	}

	// Near-field bubble aligned with user spec (~20-28 m load, 45 m unload hysteresis -> instant zero-pop-in streaming!).
	CityInteriorStreamer.LoadRadiusM = 28.0;
	CityInteriorStreamer.UnloadRadiusM = 45.0;
	CityInteriorStreamer.MaxActiveBuildings = 10;
	bHasCityInteriorManifest = true;
	SetActorTickEnabled(true);
	if (APlanetActor* BoundPlanet = ClearedPlanet.Get())
	{
		RegisterPlanetClearings(BoundPlanet);
	}

	UE_LOG(LogTemp, Display,
		TEXT("[site] city interiors ready (%s): %d matched units, %d full shells (%d walls, %d doors, %d props, %d arch_details, %d elevators), stream bubble %.0fm/%.0fm"),
		*CityInteriorManifest.CityId,
		CityInteriorManifest.TotalUnits,
		CityInteriorManifest.FullShellCount,
		CityInteriorManifest.TotalInteriorWalls,
		CityInteriorManifest.TotalInteriorDoors,
		CityInteriorManifest.TotalFurnitureProps,
		CityInteriorManifest.TotalArchDetails,
		ElevatorRuntimes.Num(),
		CityInteriorStreamer.LoadRadiusM,
		CityInteriorStreamer.UnloadRadiusM);
	return true;
}

void ASpaceSite::ConfigureCityInteriorStreaming(
	const double InLoadRadiusM,
	const double InUnloadRadiusM,
	const int32 InMaxActiveBuildings)
{
	CityInteriorStreamer.LoadRadiusM = FMath::Max(4.0, InLoadRadiusM);
	CityInteriorStreamer.UnloadRadiusM = FMath::Max(CityInteriorStreamer.LoadRadiusM + 4.0, InUnloadRadiusM);
	CityInteriorStreamer.MaxActiveBuildings = FMath::Max(1, InMaxActiveBuildings);
}

void ASpaceSite::ClearStreamedCityInteriors()
{
	RestoreSuppressedExteriorPieces();
	OccupiedInteriorBuildingIdx = INDEX_NONE;
	TSet<int32> BuildingsToEvict = StreamedSmartObjectBuildings;
	for (const TPair<int32, TArray<TWeakObjectPtr<USceneComponent>>>& StreamPair : StreamedInteriorByBuilding)
	{
		BuildingsToEvict.Add(StreamPair.Key);
	}
	const FName SiteRegKey = ResolvedSiteKey();
	for (const int32 EvictBldgIdx : BuildingsToEvict)
	{
		DespawnStreamedBuildingOccupants(EvictBldgIdx);
		EvictSmartClaimsForBuilding(EvictBldgIdx);
		SmartObjectRegistry.UnregisterBuilding(SiteRegKey, EvictBldgIdx);
	}
	StreamedSmartObjectBuildings.Reset();

	for (ASpaceNpc* InteriorNpc : StreamedInteriorNpcs)
	{
		if (IsValid(InteriorNpc))
		{
			InteriorNpc->ReleaseActiveSmartClaim();
			InteriorNpc->Destroy();
		}
	}
	StreamedInteriorNpcs.Reset();
	StreamedInteriorNpcsByBuilding.Reset();

	for (USceneComponent* Comp : StreamedInteriorComponents)
	{
		if (IsValid(Comp))
		{
			Comp->DestroyComponent();
		}
	}
	StreamedInteriorComponents.Reset();
	StreamedInteriorByBuilding.Reset();
	BastionLamps.Reset();
	CityInteriorStreamer.Reset();
	LastInteriorStreamViewerCm = FVector(1.0e12, 1.0e12, 1.0e12);

	// Prune streamed building doors & terminal mounts while preserving persistent outpost/site doors (OwnerBuildingIdx == INDEX_NONE).
	if (!SlidingDoorRuntimes.IsEmpty() || !SiteTerminalMounts.IsEmpty())
	{
		TArray<int32> OldToNewIdx;
		OldToNewIdx.Init(INDEX_NONE, SlidingDoorRuntimes.Num());
		TArray<FSiteSlidingDoorRuntime> KeptDoors;
		KeptDoors.Reserve(SlidingDoorRuntimes.Num());
		for (int32 OldIdx = 0; OldIdx < SlidingDoorRuntimes.Num(); ++OldIdx)
		{
			if (SlidingDoorRuntimes[OldIdx].OwnerBuildingIdx == INDEX_NONE)
			{
				OldToNewIdx[OldIdx] = KeptDoors.Num();
				KeptDoors.Add(MoveTemp(SlidingDoorRuntimes[OldIdx]));
			}
		}
		SlidingDoorRuntimes = MoveTemp(KeptDoors);
		SiteTerminalMounts.RemoveAll([](const FSiteTerminalMount& Mount)
		{
			return Mount.OwnerBuildingIdx != INDEX_NONE;
		});
		for (FSiteTerminalMount& Mount : SiteTerminalMounts)
		{
			if (Mount.Kind == FSiteTerminalMount::EKind::SlidingDoor && OldToNewIdx.IsValidIndex(Mount.TargetIndex))
			{
				Mount.TargetIndex = OldToNewIdx[Mount.TargetIndex];
			}
		}
		RebuildSlidingDoorGrid();
	}
}

UMaterialInterface* ASpaceSite::ResolveStreamedInteriorMaterial(const FString& AssetPath)
{
	if (AssetPath.IsEmpty())
	{
		return nullptr;
	}
	if (const TWeakObjectPtr<UMaterialInterface>* Found = StreamedInteriorMatCache.Find(AssetPath))
	{
		if (Found->IsValid())
		{
			return Found->Get();
		}
	}
	UMaterialInterface* Mat = LoadObject<UMaterialInterface>(nullptr, *AssetPath);
	StreamedInteriorMatCache.Add(AssetPath, Mat);
	return Mat;
}

UStaticMesh* ASpaceSite::ResolveStreamedPropMesh(const FSpaceCityInteriorProp& Prop)
{
	const FString& PartId = Prop.PartId;
	if (PartId.IsEmpty())
	{
		return nullptr;
	}
	// Only the Medina uses the local trade fittings. Leave the shared
	// streamed prop cache intact for every other site and on fallback.
	if (KharisType && CityInteriorManifest.CityId == TEXT("mos_karran_medina_v1"))
	{
		if (UStaticMesh* Local = KharisType->Interior(PartId)) { return Local; }
	}
	if (const TWeakObjectPtr<UStaticMesh>* Found = StreamedPropMeshCache.Find(PartId))
	{
		if (UStaticMesh* CachedMesh = Found->Get())
		{
			return CachedMesh;
		}
		// Previously cached mesh was garbage-collected after streaming out an earlier building; reload below!
	}

	TArray<FString> Candidates;
	if (PartId.StartsWith(TEXT("arch_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/ArchInteriorFurniture/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("mkhs_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/MicroKitHighSociety/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("mkl_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/MicroKitLivingCivic/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("mkf_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/MicroKitFrontier/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("mkh_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/MicroKitHangarArmory/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("mku_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/MicroKitUnderworldGrunge/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("mkst_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/MicroKitUrbanStreetscape/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("mktr_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/MicroKitTransitSystems/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("mkvm_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/MicroKitVerticalityAlley/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("mk_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/MicroKit/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("fs_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/FrontierShanty/SM_%s"), *PartId));
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/shanty_modular/SM_%s"), *PartId));
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/shanty_v3/SM_%s"), *PartId));
		Candidates.Add(FString::Printf(TEXT("/Game/Blocks/SM_%s"), *PartId));
	}
	else if (PartId.StartsWith(TEXT("jv_")))
	{
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/jakku_village_kit/SM_%s"), *PartId));
		Candidates.Add(FString::Printf(TEXT("/Game/Art/Modular/JakkuVillageKit/SM_%s"), *PartId));
	}

	UStaticMesh* Loaded = nullptr;
	for (const FString& RawPath : Candidates)
	{
		FString ObjPath;
		if (ResolveDirectMeshPath(RawPath, ObjPath))
		{
			Loaded = LoadObject<UStaticMesh>(nullptr, *ObjPath);
			if (Loaded)
			{
				break;
			}
		}
	}
	StreamedPropMeshCache.Add(PartId, Loaded);
	return Loaded;
}

void ASpaceSite::DespawnStreamedBuildingOccupants(const int32 BuildingIndex)
{
	TArray<TWeakObjectPtr<ASpaceNpc>> BldgNpcs;
	if (!StreamedInteriorNpcsByBuilding.RemoveAndCopyValue(BuildingIndex, BldgNpcs))
	{
		return;
	}
	TSet<ASpaceNpc*> RemovedNpcSet;
	RemovedNpcSet.Reserve(BldgNpcs.Num());
	for (const TWeakObjectPtr<ASpaceNpc>& NpcWeak : BldgNpcs)
	{
		if (ASpaceNpc* Npc = NpcWeak.Get())
		{
			RemovedNpcSet.Add(Npc);
			Npc->ReleaseActiveSmartClaim();
			Npc->Destroy();
		}
	}
	StreamedInteriorNpcs.RemoveAllSwap([&RemovedNpcSet](const TObjectPtr<ASpaceNpc>& Entry)
	{
		return !IsValid(Entry) || RemovedNpcSet.Contains(Entry.Get());
	});
}

namespace SpaceSiteMedina
{
	bool UsesExistingWalls(const FSpaceCityInteriorManifest& Manifest, const FSpaceCityBuildingInterior& Unit)
	{
		return Manifest.CityId == TEXT("mos_karran_medina_v1")
			&& (Unit.BuildingId.StartsWith(TEXT("medina_")) || Unit.ShellPartId == TEXT("pp01_wellhouse")
				|| Unit.ShellPartId.StartsWith(TEXT("ww01_")));
	}
}

namespace SpaceSiteWalkIns
{
	constexpr double NearbyRoomM = 18.0;
	constexpr double ReplacementMarginM = 7.0;

	bool HasResidentPriority(const FSpaceCityInteriorManifest& Manifest)
	{
		return Manifest.CityId == TEXT("mos_karran_medina_v1") || Manifest.CityId == TEXT("meridian_next_v2");
	}
}

void ASpaceSite::PopulateStreamedBuildingOccupants(const int32 BuildingIndex)
{
	if (ASpaceNpc::AreNpcsDisabled() || !bSpawnStreamedInteriorNpcs || !GetWorld() || !CityInteriorManifest.Buildings.IsValidIndex(BuildingIndex))
	{
		return;
	}
	if (StreamedInteriorNpcsByBuilding.Contains(BuildingIndex))
	{
		return;
	}

	constexpr int32 MaxOccupantsPerBuilding = 4;
	constexpr int32 MaxTotalStreamedInteriorNpcs = 16;
	StreamedInteriorNpcs.RemoveAllSwap([](const TObjectPtr<ASpaceNpc>& Entry) { return !IsValid(Entry); });
	int32 RemainingSiteBudget = MaxTotalStreamedInteriorNpcs - StreamedInteriorNpcs.Num();
	if (RemainingSiteBudget <= 0 && !SpaceSiteWalkIns::HasResidentPriority(CityInteriorManifest))
	{
		return;
	}

	const FSpaceCityBuildingInterior& Bldg = CityInteriorManifest.Buildings[BuildingIndex];
	// Guest houses have authored workers and private rooms. Do not create
	// a second staff member or a stranger in the player's leased suite.
	if (GuestHouses && FSpaceTernHouse::IsFitted(Bldg)) { return; }
	if (WaterGuild && FSpaceRainHouse::Fitted(Bldg)) { return; }
	const bool bArcade=ArcadeShops && FSpaceArcades::Fitted(Bldg);
	const FName SiteRegKey = ResolvedSiteKey();
	TArray<int32> BldgSlotIds;
	SmartObjectRegistry.GetBuildingSlotIds(SiteRegKey, BuildingIndex, BldgSlotIds);
	if (BldgSlotIds.IsEmpty())
	{
		return;
	}

	const bool bIsKharis = Bldg.PlanetTheme.Equals(TEXT("arid_frontier"), ESearchCase::IgnoreCase)
		|| SitePlace == FSpaceSystem::Kharis;
	const FString ArchLower = Bldg.Archetype.ToLower();
	// In Mos Karran, match the full word to exclude "domed" and "medina".
	const bool bIsClinic = ArchLower.Contains(TEXT("clinic"))
		|| ArchLower.Contains(CityInteriorManifest.CityId == TEXT("mos_karran_medina_v1") ? TEXT("medbay") : TEXT("med"));
	const bool bIsWorkshop = ArchLower.Contains(TEXT("workshop")) || ArchLower.Contains(TEXT("foundry"))
		|| ArchLower.Contains(TEXT("repair")) || ArchLower.Contains(TEXT("garage"));
	const bool bIsCantinaOrDiner = ArchLower.Contains(TEXT("cantina")) || ArchLower.Contains(TEXT("diner"))
		|| ArchLower.Contains(TEXT("bar")) || ArchLower.Contains(TEXT("cafe")) || ArchLower.Contains(TEXT("noodle"));
	const bool bIsShop = ArchLower.Contains(TEXT("shop")) || ArchLower.Contains(TEXT("bazaar"))
		|| ArchLower.Contains(TEXT("market")) || ArchLower.Contains(TEXT("trade"));
	const bool bNext = SiteKeyName == TEXT("meridian_next_v2");
	const bool bMedina = SpaceSiteMedina::UsesExistingWalls(CityInteriorManifest, Bldg);

	struct FCandidateSlot
	{
		int32 SlotId = INDEX_NONE;
		FSpaceSmartObjectClaim Info;
		int32 Priority = 0;
	};
	TArray<FCandidateSlot> Candidates;
	Candidates.Reserve(BldgSlotIds.Num());
	for (const int32 SlotId : BldgSlotIds)
	{
		FSpaceSmartObjectClaim Info;
		if (!SmartObjectRegistry.GetSlotInfo(SlotId, Info) || Info.ClaimHandle != INDEX_NONE)
		{
			continue;
		}
		int32 Prio = 10;
		const uint32 Mask = Info.SlotKindMask;
		if (bArcade && (Mask & ESpaceSmartSlotKind::StandKioskBrowse)!=0u) { continue; }
		if ((Mask & (ESpaceSmartSlotKind::StandVendorCounter | ESpaceSmartSlotKind::StandWorkbenchRepair)) != 0u)
		{
			Prio = 100; // Staff behind counter / mechanic at workbench first
		}
		else if ((bNext || bMedina) && (Mask & ESpaceSmartSlotKind::StandConsoleOperate) != 0u)
		{
			Prio = 95; // Built-in reception desks and café worktops.
		}
		else if ((Mask & (ESpaceSmartSlotKind::SitDinerBooth | ESpaceSmartSlotKind::SitFloorCushion
			| ESpaceSmartSlotKind::SitBarStoolHigh | ESpaceSmartSlotKind::SitLoungeLow)) != 0u)
		{
			Prio = Info.PartnerSlotId != INDEX_NONE ? 85 : 70; // Paired patrons eating/drinking
		}
		else if ((Mask & (ESpaceSmartSlotKind::SitOfficeChair | ESpaceSmartSlotKind::StandConsoleOperate)) != 0u)
		{
			Prio = 55;
		}
		else if ((Mask & ESpaceSmartSlotKind::StandKioskBrowse) != 0u)
		{
			Prio = 40;
		}
		Candidates.Add({SlotId, MoveTemp(Info), Prio});
	}
	Candidates.Sort([](const FCandidateSlot& A, const FCandidateSlot& B)
	{
		return (A.Priority != B.Priority) ? (A.Priority > B.Priority) : (A.SlotId < B.SlotId);
	});

	// Leave a public interaction available at check-in. In the smaller
	// arcades a single freestanding directory is the only usable station.
	int32 Capacity = Candidates.Num();
	if ((bNext || bMedina) && (Capacity > 1 || (Capacity == 1 && (Candidates[0].Info.SlotKindMask
		& (ESpaceSmartSlotKind::StandKioskBrowse | ESpaceSmartSlotKind::SitAny)) != 0u)))
	{
		--Capacity;
	}
	if (Capacity <= 0)
	{
		return;
	}
	// A pair of staffed arcade counters must load together. Otherwise an
	// incidental passerby can leave one counter vacant for the entire visit.
	const int32 MinimumPosts=bArcade ? 2 : 1;
	while (RemainingSiteBudget < MinimumPosts)
	{
		// Ten loaded rooms can share a sixteen-person budget. Fill the room
		// being approached before holding distant patrons behind the player.
		// Compare room centers for stability, and retain any person who has
		// walked into close view or is actively involved in an encounter.
		const auto DistanceM = [&](const FSpaceCityBuildingInterior& Room)
		{
			return FVector::Dist(LastInteriorStreamViewerCm, ToWorld(Room.WorldCenterM)) * .01;
		};
		const double ArrivalM = DistanceM(Bldg);
		if (ArrivalM > SpaceSiteWalkIns::NearbyRoomM) { return; }
		double FarthestM = ArrivalM + SpaceSiteWalkIns::ReplacementMarginM;
		int32 ReleaseIndex = INDEX_NONE;
		for (const auto& Group : StreamedInteriorNpcsByBuilding)
		{
			if (!CityInteriorManifest.Buildings.IsValidIndex(Group.Key)) { continue; }
			const double OtherM = DistanceM(CityInteriorManifest.Buildings[Group.Key]);
			if (OtherM <= FarthestM) { continue; }
			const bool bKeep = Group.Value.ContainsByPredicate([this](const TWeakObjectPtr<ASpaceNpc>& Weak)
			{
				const ASpaceNpc* Person = Weak.Get();
				return Person && (Person->InFocus() || Person->IsFighting() || Person->IsFleeing()
					|| FVector::DistSquared(Person->GetActorLocation(), LastInteriorStreamViewerCm) < FMath::Square(1500.0));
			});
			if (!bKeep)
			{
				ReleaseIndex = Group.Key;
				FarthestM = OtherM;
			}
		}
		if (ReleaseIndex == INDEX_NONE) { return; }
		DespawnStreamedBuildingOccupants(ReleaseIndex);
		RemainingSiteBudget = MaxTotalStreamedInteriorNpcs - StreamedInteriorNpcs.Num();
	}
	const int32 TargetCount = FMath::Min3(bMedina ? 2 : MaxOccupantsPerBuilding, RemainingSiteBudget, Capacity);
	TArray<int32> ChosenSlots;
	ChosenSlots.Reserve(TargetCount);
	TSet<int32> ChosenSlotSet;

	for (const FCandidateSlot& Cand : Candidates)
	{
		if (ChosenSlots.Num() >= TargetCount)
		{
			break;
		}
		if (ChosenSlotSet.Contains(Cand.SlotId))
		{
			continue;
		}
		ChosenSlots.Add(Cand.SlotId);
		ChosenSlotSet.Add(Cand.SlotId);

		// When picking a paired booth/cushion/barstool seat, also claim its partner seat so patrons converse in pairs!
		if (ChosenSlots.Num() < TargetCount
			&& Cand.Info.bHasSeatHip
			&& Cand.Info.PartnerSlotId != INDEX_NONE
			&& !ChosenSlotSet.Contains(Cand.Info.PartnerSlotId))
		{
			FSpaceSmartObjectClaim PartnerInfo;
			if (SmartObjectRegistry.GetSlotInfo(Cand.Info.PartnerSlotId, PartnerInfo) && PartnerInfo.ClaimHandle == INDEX_NONE)
			{
				ChosenSlots.Add(Cand.Info.PartnerSlotId);
				ChosenSlotSet.Add(Cand.Info.PartnerSlotId);
			}
		}
	}

	static const TCHAR* MeridianPatronRoles[] = {
		TEXT("meridian_citizen_a"), TEXT("patron"), TEXT("smuggler"), TEXT("officer"),
		TEXT("pilot"), TEXT("traveller"), TEXT("merchant"), TEXT("engineer")
	};
	static const TCHAR* KharisPatronRoles[] = {
		TEXT("trader"), TEXT("water_merchant"), TEXT("smuggler"), TEXT("scrapper"),
		TEXT("colonist"), TEXT("traveller"), TEXT("merchant"), TEXT("patron")
	};

	const FVector SiteUp = GetActorUpVector().GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	const uint32 BaseSeed = PeopleSeed ^ static_cast<uint32>(BuildingIndex * 2654435761u) ^ Bldg.StreamingSeed;
	TArray<TWeakObjectPtr<ASpaceNpc>> SpawnedForBldg;
	SpawnedForBldg.Reserve(ChosenSlots.Num());

	for (int32 OccIdx = 0; OccIdx < ChosenSlots.Num(); ++OccIdx)
	{
		const int32 SlotId = ChosenSlots[OccIdx];
		FSpaceSmartObjectClaim SlotInfo;
		if (!SmartObjectRegistry.GetSlotInfo(SlotId, SlotInfo) || SlotInfo.ClaimHandle != INDEX_NONE)
		{
			continue;
		}

		FString RoleKey;
		const uint32 Mask = SlotInfo.SlotKindMask;
		if (bMedina && OccIdx == 0 && Bldg.ShellPartId.StartsWith(TEXT("ww01_"))
			&& (Mask & ESpaceSmartSlotKind::StandVendorCounter) != 0u)
		{
			// The Wall Walk traders sell spices and cloth or check in
			// travellers. Water is sold at the old cistern square.
			RoleKey = Bldg.ShellPartId == TEXT("ww01_weavers") ? TEXT("merchant") : TEXT("trader");
		}
		else if (bMedina && OccIdx == 0 && ArchLower == TEXT("kharis_domed_tea_house"))
		{
			// The public bar already has a permanent host. These are guests.
			RoleKey = TEXT("patron");
		}
		else if (bMedina && OccIdx == 0 && ArchLower.Contains(TEXT("water_trade")))
		{
			RoleKey = TEXT("water_merchant");
		}
		else if (bMedina && OccIdx == 0 && ArchLower.Contains(TEXT("salvage")))
		{
			RoleKey = TEXT("scrapper");
		}
		else if (bMedina && OccIdx == 0 && (ArchLower.Contains(TEXT("courier")) || ArchLower.Contains(TEXT("dispatch"))))
		{
			RoleKey = TEXT("pilot");
		}
		else if ((bNext && bIsCantinaOrDiner && OccIdx == 0)
			|| (bMedina && OccIdx == 0 && (bIsCantinaOrDiner || ArchLower.Contains(TEXT("tea_room")))))
		{
			RoleKey = TEXT("bartender");
		}
		else if (bNext && OccIdx == 0 && (ArchLower.Contains(TEXT("security")) || ArchLower.Contains(TEXT("customs"))))
		{
			RoleKey = TEXT("officer");
		}
		else if (bNext && OccIdx == 0 && ArchLower.Contains(TEXT("smuggler")))
		{
			RoleKey = TEXT("smuggler");
		}
		else if (bNext && OccIdx == 0 && (ArchLower.Contains(TEXT("archive")) || ArchLower.Contains(TEXT("library"))))
		{
			RoleKey = TEXT("engineer");
		}
		else if ((Mask & ESpaceSmartSlotKind::StandVendorCounter) != 0u)
		{
			RoleKey = bIsClinic ? TEXT("medbay_medic")
				: (bIsCantinaOrDiner ? TEXT("bartender")
					: (bIsKharis && (OccIdx % 2 == 0) ? TEXT("water_merchant") : TEXT("merchant")));
		}
		else if ((Mask & ESpaceSmartSlotKind::StandWorkbenchRepair) != 0u)
		{
			RoleKey = (OccIdx % 2 == 0) ? TEXT("mechanic") : TEXT("engineer");
		}
		else if (bIsClinic && OccIdx == 0)
		{
			RoleKey = TEXT("medbay_medic");
		}
		else if (bIsWorkshop && OccIdx == 0)
		{
			RoleKey = TEXT("mechanic");
		}
		else if (bIsShop && OccIdx == 0)
		{
			RoleKey = TEXT("trader");
		}
		else
		{
			const uint32 RolePick = (BaseSeed + static_cast<uint32>(OccIdx * 7 + 3)) % 8u;
			RoleKey = bIsKharis ? KharisPatronRoles[RolePick] : MeridianPatronRoles[RolePick];
		}

		const uint32 NpcSeed = BaseSeed + static_cast<uint32>((OccIdx + 1) * 97u);
		ASpaceNpc* InteriorNpc = GetWorld()->SpawnActor<ASpaceNpc>();
		if (!InteriorNpc)
		{
			continue;
		}
		const int32 EffectivePlace = bIsKharis ? FSpaceSystem::Kharis : SitePlace;
		InteriorNpc->Stand(RoleKey, NpcSeed, SlotInfo.EntryStandWorldCm, SlotInfo.FacingWorld, SiteUp, EffectivePlace, /*bDeferAppearance=*/true);
		// Keep a room's residents and their personal histories across
		// unloading and re-entry. Street spots occupy the low ID range.
		if (ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>())
		{
			const int32 BasePost = bNext ? 30000000 : (CityInteriorManifest.CityId == TEXT("mos_karran_medina_v1") ? 20000000 : 10000000);
			const int32 Post = BasePost + BuildingIndex * 64 + OccIdx;
			FSpacePerson& Member = Game->Politics().Staff(EffectivePlace, Post, RoleKey, NpcSeed);
			if (!Member.bAlive) { InteriorNpc->Destroy(); continue; }
			InteriorNpc->Bind(Member.Id, Member.Name, Member.Faction < ESpaceFaction::Count ? Game->Politics().RankName(Member) : FString());
		}
		InteriorNpc->Settle(this, -1, false);
		if (!InteriorNpc->OccupySmartSlotImmediate(SlotId, 240.0))
		{
			InteriorNpc->Destroy();
			continue;
		}
		if (IsHidden())
		{
			InteriorNpc->SetActorHiddenInGame(true);
			InteriorNpc->SetActorEnableCollision(false);
			InteriorNpc->SetActorTickEnabled(false);
		}
		StreamedInteriorNpcs.Add(InteriorNpc);
		SpawnedForBldg.Add(InteriorNpc);
	}

	if (!SpawnedForBldg.IsEmpty())
	{
		StreamedInteriorNpcsByBuilding.Add(BuildingIndex, MoveTemp(SpawnedForBldg));
	}
}

void ASpaceSite::DespawnStreamedBuildingInterior(const int32 BuildingIndex)
{
	if (BuildingIndex == OccupiedInteriorBuildingIdx)
	{
		RestoreSuppressedExteriorPieces();
		OccupiedInteriorBuildingIdx = INDEX_NONE;
	}
	DespawnStreamedBuildingOccupants(BuildingIndex);
	BastionLamps.RemoveAllSwap([BuildingIndex](const FBastionLamp& Lamp) { return Lamp.BuildingIndex==BuildingIndex; });
	EvictSmartClaimsForBuilding(BuildingIndex);
	SmartObjectRegistry.UnregisterBuilding(ResolvedSiteKey(), BuildingIndex);
	StreamedSmartObjectBuildings.Remove(BuildingIndex);

	TArray<TWeakObjectPtr<USceneComponent>> Comps;
	if (!StreamedInteriorByBuilding.RemoveAndCopyValue(BuildingIndex, Comps))
	{
		return;
	}
	TSet<USceneComponent*> RemovedSet;
	RemovedSet.Reserve(Comps.Num());
	for (const TWeakObjectPtr<USceneComponent>& CompWeak : Comps)
	{
		if (USceneComponent* Comp = CompWeak.Get())
		{
			RemovedSet.Add(Comp);
			Comp->DestroyComponent();
		}
	}
	StreamedInteriorComponents.RemoveAllSwap([&RemovedSet](const TObjectPtr<USceneComponent>& Entry)
	{
		return !IsValid(Entry) || RemovedSet.Contains(Entry.Get());
	});

	// Prune sliding door runtimes & terminal mounts owned by this unloaded building and remap surviving indices.
	if (!SlidingDoorRuntimes.IsEmpty() || !SiteTerminalMounts.IsEmpty())
	{
		TArray<int32> OldToNewIdx;
		OldToNewIdx.Init(INDEX_NONE, SlidingDoorRuntimes.Num());
		TArray<FSiteSlidingDoorRuntime> KeptDoors;
		KeptDoors.Reserve(SlidingDoorRuntimes.Num());
		for (int32 OldIdx = 0; OldIdx < SlidingDoorRuntimes.Num(); ++OldIdx)
		{
			if (SlidingDoorRuntimes[OldIdx].OwnerBuildingIdx != BuildingIndex)
			{
				OldToNewIdx[OldIdx] = KeptDoors.Num();
				KeptDoors.Add(MoveTemp(SlidingDoorRuntimes[OldIdx]));
			}
		}
		SlidingDoorRuntimes = MoveTemp(KeptDoors);
		SiteTerminalMounts.RemoveAll([BuildingIndex](const FSiteTerminalMount& Mount)
		{
			return Mount.OwnerBuildingIdx == BuildingIndex;
		});
		for (FSiteTerminalMount& Mount : SiteTerminalMounts)
		{
			if (Mount.Kind == FSiteTerminalMount::EKind::SlidingDoor && OldToNewIdx.IsValidIndex(Mount.TargetIndex))
			{
				Mount.TargetIndex = OldToNewIdx[Mount.TargetIndex];
			}
		}
		RebuildSlidingDoorGrid();
	}
}

namespace SpaceSiteInteriorDetail
{
	/** Maps every procedural arch_details / structural_details material token across Port Meridian V11
	 *  and Mos Karran V4 (plus forward-compatible trim tokens) to a verified opaque UE 5.8 PBR / Emissive /
	 *  UI Screen material instance under /Game/Materials/PBR/Instances/ (ZERO missing, ZERO translucent!). */
	const TCHAR* ResolveArchDetailMaterialPath(
		const FString& InMaterialKey,
		const FString& InKind,
		const bool bEmissive,
		const bool bIsKharis,
		const bool bIsUnderworld,
		const bool bIsIndustrial)
	{
		const FString Key = InMaterialKey.ToLower();

		// 1. Ceiling beams, wall shelves, baseboards & wainscoting (wood / adobe / steel)
		if (Key == TEXT("desert_cedar_beam") || Key == TEXT("cedar_beam") || Key == TEXT("cedar_wall_shelf"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_WeatheredWood.MI_PBR_WeatheredWood");
		}
		if (Key == TEXT("walnut_coffer_beam") || Key == TEXT("oak_wall_shelf")
			|| Key == TEXT("walnut_baseboard") || Key == TEXT("oak_baseboard")
			|| Key == TEXT("baseboard_wood") || Key == TEXT("wainscot_walnut"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmWood.MI_PBR_WarmWood");
		}
		if (Key == TEXT("walnut_wall_shelf"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_TableWarm.MI_PBR_SCInt_TableWarm");
		}
		if (Key == TEXT("steel_wall_shelf") || Key == TEXT("wainscot_steel") || Key == TEXT("conduit_pipe_steel"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_ForgedGunmetal.MI_PBR_ForgedGunmetal");
		}
		if (Key == TEXT("adobe_plinth_trim"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_FrontierAdobe_Arid_Derelict.MI_FrontierAdobe_Arid_Derelict");
		}
		if (Key == TEXT("wainscot_adobe_plaster"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_FrontierAdobe_Arid_Frontier.MI_FrontierAdobe_Arid_Frontier");
		}
		if (Key == TEXT("wainscot_slate"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_WallSlate.MI_PBR_SCInt_WallSlate");
		}
		if (Key == TEXT("steel_kickplate") || Key == TEXT("slate_art_frame"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_DarkSlateMetal.MI_PBR_DarkSlateMetal");
		}

		// 2. Structural columns & piers
		if (Key == TEXT("plastered_adobe_pier"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_AdobePlaster.MI_PBR_AdobePlaster");
		}
		if (Key == TEXT("travertine_column"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_LimestoneClad.MI_PBR_LimestoneClad");
		}
		if (Key == TEXT("plaster_pilaster"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmPlaster.MI_PBR_WarmPlaster");
		}
		if (Key == TEXT("painted_steel_ibeam"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_PaintedSteel.MI_PBR_PaintedSteel");
		}

		// 3. Ceiling ducts & copper/steel conduit pipes
		if (Key == TEXT("rusted_steel_duct"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_CorrugatedRust.MI_PBR_CorrugatedRust");
		}
		if (Key == TEXT("galvanized_duct"))
		{
			if (FPackageName::DoesPackageExist(TEXT("/Game/Materials/PBR/Instances/MI_PBR_GalvanizedDuct")))
			{
				return TEXT("/Game/Materials/PBR/Instances/MI_PBR_GalvanizedDuct.MI_PBR_GalvanizedDuct");
			}
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_BrushedTitanium.MI_PBR_BrushedTitanium");
		}
		if (Key == TEXT("conduit_pipe_copper") || Key == TEXT("brass_art_frame") || Key == TEXT("clutter_brass_tray"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_CopperBrass.MI_PBR_CopperBrass");
		}

		// 4. Floor rugs & tile zone inlays
		if (Key == TEXT("terracotta_kilim_rug") || Key == TEXT("wall_tapestry_kilim"))
		{
			if (FPackageName::DoesPackageExist(TEXT("/Game/Materials/PBR/Instances/MI_PBR_KilimRug")))
			{
				return TEXT("/Game/Materials/PBR/Instances/MI_PBR_KilimRug.MI_PBR_KilimRug");
			}
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_AccentRed.MI_PBR_AccentRed");
		}
		if (Key == TEXT("emerald_gold_rug"))
		{
			if (FPackageName::DoesPackageExist(TEXT("/Game/Materials/PBR/Instances/MI_PBR_EmeraldGoldRug")))
			{
				return TEXT("/Game/Materials/PBR/Instances/MI_PBR_EmeraldGoldRug.MI_PBR_EmeraldGoldRug");
			}
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_AccentTeal.MI_PBR_AccentTeal");
		}
		if (Key == TEXT("woven_wool_rug") || Key.StartsWith(TEXT("wool_rug")))
		{
			if (FPackageName::DoesPackageExist(TEXT("/Game/Materials/PBR/Instances/MI_PBR_WovenWoolRug")))
			{
				return TEXT("/Game/Materials/PBR/Instances/MI_PBR_WovenWoolRug.MI_PBR_WovenWoolRug");
			}
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_CanvasTarp.MI_PBR_CanvasTarp");
		}
		if (Key == TEXT("grime_corridor_mat"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_AsphaltPad.MI_PBR_AsphaltPad");
		}
		if (Key == TEXT("hazard_stripe_lane"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_HazardYellow.MI_PBR_HazardYellow");
		}
		if (Key == TEXT("tile_runner_inlay"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_FloorDeckMatte.MI_PBR_SCInt_FloorDeckMatte");
		}

		// 5. Emissive luminaires: hanging brass lanterns, warm/cage/clinic pendants, coves, sconces
		if (Key == TEXT("hanging_brass_lantern_2400k"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_Emissive_WarmLantern.MI_Emissive_WarmLantern");
		}
		if (Key == TEXT("pendant_brass_warm") || Key == TEXT("pendant_clinic_white")
			|| Key == TEXT("warm_linear_cove") || Key == TEXT("industrial_highbay_led"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_Emissive_WarmWindow.MI_Emissive_WarmWindow");
		}
		if (Key == TEXT("pendant_cage_amber") || Key == TEXT("sodium_highbay_2600k")
			|| Key == TEXT("sodium_cage_tube") || Key == TEXT("amber_2600k_task_pool")
			|| Key == TEXT("wall_neon_sign_amber"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Amber.MI_Emissive_Amber");
		}
		if (Key == TEXT("fluorescent_5200k_tube"))
		{
			if (FPackageName::DoesPackageExist(TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Fluorescent5200K")))
			{
				return TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Fluorescent5200K.MI_Emissive_Fluorescent5200K");
			}
			return TEXT("/Game/Materials/PBR/Instances/MI_Emissive_WarmWindow.MI_Emissive_WarmWindow");
		}
		if (Key == TEXT("clutter_datapad_screen"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Cyan.MI_Emissive_Cyan");
		}
		if (Key == TEXT("wall_neon_sign_magenta"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Magenta.MI_Emissive_Magenta");
		}

		// 6. Wall dressing: framed artwork, posters, glowing UI monitors, clerestory trim
		if (Key == TEXT("wall_monitor_cyan"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_UIScreen_Comms.MI_UIScreen_Comms");
		}
		if (Key == TEXT("wall_monitor_amber"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_UIScreen_CargoManifest.MI_UIScreen_CargoManifest");
		}
		if (Key == TEXT("art_canvas_crimson") || Key == TEXT("clutter_spice_bowl") || Key == TEXT("clutter_toolbox_red"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_AccentRed.MI_PBR_AccentRed");
		}
		if (Key == TEXT("art_canvas_teal"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_AccentTeal.MI_PBR_AccentTeal");
		}
		if (Key == TEXT("art_canvas_ochre") || Key == TEXT("clutter_bottle_amber"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_IndustrialAmber.MI_PBR_IndustrialAmber");
		}
		if (Key == TEXT("wall_poster_civic"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_UrbanSignagePlate.MI_PBR_UrbanSignagePlate");
		}
		if (Key == TEXT("wall_poster_grunge"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_SignagePlate.MI_PBR_SignagePlate");
		}
		if (Key == TEXT("clerestory_window"))
		{
			return bIsKharis
				? TEXT("/Game/Materials/PBR/Instances/MI_PBR_WeatheredWood.MI_PBR_WeatheredWood")
				: TEXT("/Game/Materials/PBR/Instances/MI_Emissive_WarmWindow.MI_Emissive_WarmWindow");
		}

		// 7. Tabletop clutter tokens
		if (Key == TEXT("clutter_ceramic_mug"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmPlaster.MI_PBR_WarmPlaster");
		}
		if (Key == TEXT("clutter_bottle_green"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_OliveArmor.MI_PBR_OliveArmor");
		}
		if (Key == TEXT("clutter_med_kit"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_WallMatteLight.MI_PBR_SCInt_WallMatteLight");
		}

		// 8. Pattern fallbacks for any future / alias tokens (guaranteed non-null opaque material!)
		if (bEmissive || Key.Contains(TEXT("neon")) || Key.Contains(TEXT("lantern"))
			|| Key.Contains(TEXT("pendant")) || Key.Contains(TEXT("cove"))
			|| Key.Contains(TEXT("tube")) || Key.Contains(TEXT("strip_light"))
			|| InKind.Equals(TEXT("strip_light"), ESearchCase::IgnoreCase)
			|| InKind.Equals(TEXT("neon_tube"), ESearchCase::IgnoreCase))
		{
			if (Key.Contains(TEXT("magenta")))
			{
				return TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Magenta.MI_Emissive_Magenta");
			}
			if (Key.Contains(TEXT("cyan")) || Key.Contains(TEXT("fluor")))
			{
				return TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Cyan.MI_Emissive_Cyan");
			}
			if (Key.Contains(TEXT("amber")) || Key.Contains(TEXT("sodium")) || Key.Contains(TEXT("lantern")))
			{
				return bIsKharis
					? TEXT("/Game/Materials/PBR/Instances/MI_Emissive_WarmLantern.MI_Emissive_WarmLantern")
					: TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Amber.MI_Emissive_Amber");
			}
			return TEXT("/Game/Materials/PBR/Instances/MI_Emissive_WarmWindow.MI_Emissive_WarmWindow");
		}
		if (Key.Contains(TEXT("wood")) || Key.Contains(TEXT("cedar")) || Key.Contains(TEXT("walnut")) || Key.Contains(TEXT("oak")))
		{
			return bIsKharis
				? TEXT("/Game/Materials/PBR/Instances/MI_PBR_WeatheredWood.MI_PBR_WeatheredWood")
				: TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmWood.MI_PBR_WarmWood");
		}
		if (Key.Contains(TEXT("brass")) || Key.Contains(TEXT("copper")))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_CopperBrass.MI_PBR_CopperBrass");
		}
		if (Key.Contains(TEXT("rust")) || Key.Contains(TEXT("shanty")))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_CorrugatedRust.MI_PBR_CorrugatedRust");
		}
		if (Key.Contains(TEXT("steel")) || Key.Contains(TEXT("metal")) || Key.Contains(TEXT("pipe")) || Key.Contains(TEXT("duct")) || Key.Contains(TEXT("conduit")))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_ForgedGunmetal.MI_PBR_ForgedGunmetal");
		}
		if (Key.Contains(TEXT("rug")) || Key.Contains(TEXT("kilim")) || Key.Contains(TEXT("tapestry")) || Key.Contains(TEXT("cloth")))
		{
			return bIsKharis
				? TEXT("/Game/Materials/PBR/Instances/MI_PBR_AccentRed.MI_PBR_AccentRed")
				: TEXT("/Game/Materials/PBR/Instances/MI_PBR_CanvasTarp.MI_PBR_CanvasTarp");
		}
		if (Key.Contains(TEXT("adobe")) || Key.Contains(TEXT("sandstone")))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_AdobePlaster.MI_PBR_AdobePlaster");
		}
		return bIsKharis
			? TEXT("/Game/Materials/PBR/Instances/MI_PBR_AdobePlaster.MI_PBR_AdobePlaster")
			: ((bIsUnderworld || bIsIndustrial)
				? TEXT("/Game/Materials/PBR/Instances/MI_BrutalistConcrete_Temperate_Derelict.MI_BrutalistConcrete_Temperate_Derelict")
				: TEXT("/Game/Materials/PBR/Instances/MI_PBR_LimestoneClad.MI_PBR_LimestoneClad"));
	}

	/** Maps per-room `floor_material` tokens from V2 city interior manifests to verified opaque PBR MIs. */
	const TCHAR* ResolveRoomFloorMaterialPath(
		const FString& InFloorMaterial,
		const bool bIsKharis,
		const bool bIsUnderworld,
		const bool bIsIndustrial,
		const bool bIsLuxury)
	{
		const FString Key = InFloorMaterial.ToLower();
		auto PreferMI = [](const TCHAR* PreferredPkg, const TCHAR* PreferredObj, const TCHAR* FallbackObj) -> const TCHAR*
		{
			return FPackageName::DoesPackageExist(PreferredPkg) ? PreferredObj : FallbackObj;
		};

		if (Key == TEXT("kharis_sandstone_flag"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_KharisSandstoneFlag"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_KharisSandstoneFlag.MI_PBR_KharisSandstoneFlag"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmSandstone.MI_PBR_WarmSandstone"));
		}
		if (Key == TEXT("kharis_damp_flagstone"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_KharisDampFlagstone"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_KharisDampFlagstone.MI_PBR_KharisDampFlagstone"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmSandstone.MI_PBR_WarmSandstone"));
		}
		if (Key == TEXT("travertine_marble"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_TravertineMarble"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_TravertineMarble.MI_PBR_TravertineMarble"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_LimestoneClad.MI_PBR_LimestoneClad"));
		}
		if (Key == TEXT("terrazzo_shop_tile") || Key == TEXT("checker_kitchen_tile"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_TerrazzoTile"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_TerrazzoTile.MI_PBR_TerrazzoTile"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_FloorDeckMatte.MI_PBR_SCInt_FloorDeckMatte"));
		}
		if (Key == TEXT("ceramic_slate_tile") || Key == TEXT("corridor_slate_tile"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_CeramicSlateTile"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_CeramicSlateTile.MI_PBR_CeramicSlateTile"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_FloorDeckMatte.MI_PBR_SCInt_FloorDeckMatte"));
		}
		if (Key == TEXT("ceramic_bath_tile"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_CeramicBathTile"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_CeramicBathTile.MI_PBR_CeramicBathTile"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_LimestoneClad.MI_PBR_LimestoneClad"));
		}
		if (Key == TEXT("walnut_herringbone"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_WalnutPolished"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_WalnutPolished.MI_PBR_WalnutPolished"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmWood.MI_PBR_WarmWood"));
		}
		if (Key == TEXT("warm_oak_plank"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_OakPlank"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_OakPlank.MI_PBR_OakPlank"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmWood.MI_PBR_WarmWood"));
		}
		if (Key == TEXT("woven_office_carpet"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_OfficeCarpet"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_OfficeCarpet.MI_PBR_OfficeCarpet"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_FloorDeckMatte.MI_PBR_SCInt_FloorDeckMatte"));
		}
		if (Key == TEXT("stained_grime_concrete"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_StainedConcrete"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_StainedConcrete.MI_PBR_StainedConcrete"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_AsphaltPad.MI_PBR_AsphaltPad"));
		}
		if (Key == TEXT("sealed_concrete") || Key == TEXT("industrial_concrete_plate"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_SealedConcrete"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_SealedConcrete.MI_PBR_SealedConcrete"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_AsphaltPad.MI_PBR_AsphaltPad"));
		}
		if (Key == TEXT("worn_linoleum_tile"))
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_WornLinoleum"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_WornLinoleum.MI_PBR_WornLinoleum"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_FloorDeckMatte.MI_PBR_SCInt_FloorDeckMatte"));
		}
		if (Key == TEXT("sealed_epoxy_grey"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_FloorDeckMatte.MI_PBR_SCInt_FloorDeckMatte");
		}
		if (Key == TEXT("ribbed_steel_grate"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_ForgedGunmetal.MI_PBR_ForgedGunmetal");
		}
		if (Key == TEXT("elevator_shaft_steel"))
		{
			return TEXT("/Game/Materials/PBR/Instances/MI_PBR_DarkSlateMetal.MI_PBR_DarkSlateMetal");
		}

		if (bIsKharis)
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_KharisSandstoneFlag"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_KharisSandstoneFlag.MI_PBR_KharisSandstoneFlag"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmSandstone.MI_PBR_WarmSandstone"));
		}
		if (bIsUnderworld || bIsIndustrial)
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_StainedConcrete"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_StainedConcrete.MI_PBR_StainedConcrete"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_AsphaltPad.MI_PBR_AsphaltPad"));
		}
		if (bIsLuxury)
		{
			return PreferMI(
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_TravertineMarble"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_TravertineMarble.MI_PBR_TravertineMarble"),
				TEXT("/Game/Materials/PBR/Instances/MI_PBR_LimestoneClad.MI_PBR_LimestoneClad"));
		}
		return TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_FloorDeckMatte.MI_PBR_SCInt_FloorDeckMatte");
	}
}

namespace SpaceSiteRoomLights
{
	static bool City(const FString& Slug)
	{
		return Slug==TEXT("mos_karran_v2") || Slug==TEXT("mos_karran_v4") || Slug==TEXT("meridian_v2")
			|| Slug==TEXT("meridian_next_v2");
	}

	static bool Enabled(const FString& Slug)
	{
		static const bool bLongRange = FParse::Param(FCommandLine::Get(),TEXT("LongRoomLights"));
		return !bLongRange && City(Slug);
	}

	static double Quality()
	{
		static IConsoleVariable* Scale = IConsoleManager::Get().FindConsoleVariable(TEXT("r.LightMaxDrawDistanceScale"));
		return Scale ? Scale->GetFloat() : 1.;
	}
}

void ASpaceSite::SpawnStreamedBuildingInterior(const int32 BuildingIndex)
{
	if (!CityInteriorManifest.Buildings.IsValidIndex(BuildingIndex) || StreamedInteriorByBuilding.Contains(BuildingIndex))
	{
		return;
	}
	const FSpaceCityBuildingInterior& Bldg = CityInteriorManifest.Buildings[BuildingIndex];
	if (!Bldg.bFullShell && Bldg.InteriorWalls.IsEmpty() && Bldg.Props.IsEmpty() && Bldg.ArchDetails.IsEmpty())
	{
		return;
	}

	// Prefer our Nanite-enabled, Complex-As-Simple 100 cm unit cube so streamed interior walls & slabs
	// (1) have identical Simple vs Complex collision even when a vertical trace starts inside an upper-story
	// partition wall (#17 Mos Karran 330.4 cm fix), and (2) cast crisp Nanite VSM shadows with 0 VSM warnings,
	// making roofs & walls 100% light-tight against exterior sun bleed (#13 Meridian wall shadow fix).
	UStaticMesh* FallbackBasicCubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* CubeMesh = FPackageName::DoesPackageExist(TEXT("/Game/Art/Modular/SM_InteriorUnitCube"))
		? LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Art/Modular/SM_InteriorUnitCube.SM_InteriorUnitCube"))
		: nullptr;
	if (!CubeMesh)
	{
		CubeMesh = FallbackBasicCubeMesh;
	}
	if (!CubeMesh)
	{
		return;
	}
	// Non-Nanite, Complex-As-Simple unit cube for translucent interior glass panes (zero InvalidNaniteMaterials).
	UStaticMesh* GlassCubeMesh = FPackageName::DoesPackageExist(TEXT("/Game/Art/Modular/SM_InteriorGlassCube"))
		? LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Art/Modular/SM_InteriorGlassCube.SM_InteriorGlassCube"))
		: FallbackBasicCubeMesh;
	if (!GlassCubeMesh)
	{
		GlassCubeMesh = CubeMesh;
	}
	UStaticMesh* CylinderMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (!CylinderMesh)
	{
		CylinderMesh = CubeMesh;
	}

	const bool bIsKharis = Bldg.PlanetTheme.Equals(TEXT("arid_frontier"), ESearchCase::IgnoreCase);
	const bool bIsUnderworld = Bldg.Theme.Equals(TEXT("underworld_grunge"), ESearchCase::IgnoreCase)
		|| Bldg.MaterialPalette.Contains(TEXT("shanty"), ESearchCase::IgnoreCase)
		|| Bldg.Seediness >= 0.62;
	const bool bIsIndustrial = Bldg.Theme.Equals(TEXT("foundry_industrial"), ESearchCase::IgnoreCase)
		|| Bldg.MaterialPalette.Contains(TEXT("industrial"), ESearchCase::IgnoreCase);
	const bool bIsLuxury = !bIsKharis && !bIsUnderworld && !bIsIndustrial
		&& (Bldg.Theme.Equals(TEXT("concord_pristine"), ESearchCase::IgnoreCase)
			|| Bldg.MaterialPalette.Contains(TEXT("limestone"), ESearchCase::IgnoreCase)
			|| Bldg.Wealth >= 0.70);
	const bool bIsKharisPoor = bIsKharis
		&& (Bldg.MaterialPalette.Contains(TEXT("slum"), ESearchCase::IgnoreCase)
			|| Bldg.MaterialPalette.Contains(TEXT("rust"), ESearchCase::IgnoreCase)
			|| Bldg.MaterialPalette.Contains(TEXT("poor"), ESearchCase::IgnoreCase)
			|| Bldg.Seediness >= 0.55);

	// Theme-contrasted architectural wall/ceiling/floor/wainscot/trim materials matching the 24-Interior Showcase:
	// - Kharis: warm adobe plaster + darker adobe vault ceiling + sandstone floor + dark weathered cedar trim
	// - Meridian Luxury: architectural limestone walls/floors + warm plaster ceiling + walnut wainscot + brass trim
	// - Meridian Underworld/Industrial: dark derelict brutalist concrete + dark slate ceiling + grime asphalt floor + rusted/steel wainscot
	// - Meridian Market/Midtown: crisp plaster walls + warm plaster ceiling + matte slate deck + warm wood doors
	UMaterialInterface* WallSolidMat = ResolveStreamedInteriorMaterial(
		bIsKharis
			? (bIsKharisPoor
				? TEXT("/Game/Materials/PBR/Instances/MI_FrontierAdobe_Arid_Frontier.MI_FrontierAdobe_Arid_Frontier")
				: TEXT("/Game/Materials/PBR/Instances/MI_PBR_AdobePlaster.MI_PBR_AdobePlaster"))
			: (bIsUnderworld || bIsIndustrial
				? TEXT("/Game/Materials/PBR/Instances/MI_BrutalistConcrete_Temperate_Derelict.MI_BrutalistConcrete_Temperate_Derelict")
				: (bIsLuxury
					? TEXT("/Game/Materials/PBR/Instances/MI_PBR_LimestoneClad.MI_PBR_LimestoneClad")
					: TEXT("/Game/Materials/PBR/Instances/MI_PBR_InteriorPlaster.MI_PBR_InteriorPlaster"))));
	UMaterialInterface* CeilMat = ResolveStreamedInteriorMaterial(
		bIsKharis
			? TEXT("/Game/Materials/PBR/Instances/MI_FrontierAdobe_Arid_Derelict.MI_FrontierAdobe_Arid_Derelict")
			: (bIsUnderworld || bIsIndustrial
				? TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_WallSlate.MI_PBR_SCInt_WallSlate")
				: TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmPlaster.MI_PBR_WarmPlaster")));
	UMaterialInterface* WallGlassMat = bIsKharis
		? WallSolidMat
		: ResolveStreamedInteriorMaterial(TEXT("/Game/Materials/PBR/Instances/MI_PBR_Glass_Tinted.MI_PBR_Glass_Tinted"));
	UMaterialInterface* FrameMat = ResolveStreamedInteriorMaterial(
		bIsKharis
			? TEXT("/Game/Materials/PBR/Instances/MI_PBR_WeatheredWood.MI_PBR_WeatheredWood")
			: (bIsUnderworld || bIsIndustrial
				? TEXT("/Game/Materials/PBR/Instances/MI_PBR_ForgedGunmetal.MI_PBR_ForgedGunmetal")
				: (bIsLuxury
					? TEXT("/Game/Materials/PBR/Instances/MI_PBR_CopperBrass.MI_PBR_CopperBrass")
					: TEXT("/Game/Materials/PBR/Instances/MI_PBR_DarkSlateMetal.MI_PBR_DarkSlateMetal"))));
	UMaterialInterface* WainscotMat = ResolveStreamedInteriorMaterial(
		bIsKharis
			? TEXT("/Game/Materials/PBR/Instances/MI_FrontierAdobe_Arid_Derelict.MI_FrontierAdobe_Arid_Derelict")
			: (bIsIndustrial
				? TEXT("/Game/Materials/PBR/Instances/MI_IndustrialSteel_Temperate_Derelict.MI_IndustrialSteel_Temperate_Derelict")
				: (bIsUnderworld
					? TEXT("/Game/Materials/PBR/Instances/MI_PBR_CorrugatedRust.MI_PBR_CorrugatedRust")
					: (bIsLuxury
						? TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmWood.MI_PBR_WarmWood")
						: TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_WallSlate.MI_PBR_SCInt_WallSlate")))));
	UMaterialInterface* DoorLeafMat = ResolveStreamedInteriorMaterial(
		bIsKharis
			? TEXT("/Game/Materials/PBR/Instances/MI_PBR_WeatheredWood.MI_PBR_WeatheredWood")
			: (bIsUnderworld || bIsIndustrial
				? TEXT("/Game/Materials/PBR/Instances/MI_PBR_DarkSlateMetal.MI_PBR_DarkSlateMetal")
				: TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmWood.MI_PBR_WarmWood")));
	UMaterialInterface* FloorMat = ResolveStreamedInteriorMaterial(
		bIsKharis
			? TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmSandstone.MI_PBR_WarmSandstone")
			: (bIsUnderworld || bIsIndustrial
				? TEXT("/Game/Materials/PBR/Instances/MI_PBR_AsphaltPad.MI_PBR_AsphaltPad")
				: (bIsLuxury
					? TEXT("/Game/Materials/PBR/Instances/MI_PBR_LimestoneClad.MI_PBR_LimestoneClad")
					: TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_FloorDeckMatte.MI_PBR_SCInt_FloorDeckMatte"))));
	UMaterialInterface* LightEmissiveMat = ResolveStreamedInteriorMaterial(
		bIsKharis
			? TEXT("/Game/Materials/PBR/Instances/MI_Emissive_WarmLantern.MI_Emissive_WarmLantern")
			: (bIsUnderworld
				? TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Cyan.MI_Emissive_Cyan")
				: TEXT("/Game/Materials/PBR/Instances/MI_Emissive_WarmWindow.MI_Emissive_WarmWindow")));

	const double BldgYawRad = FMath::DegreesToRadians(Bldg.YawDeg);
	const double BldgCosY = FMath::Cos(BldgYawRad);
	const double BldgSinY = FMath::Sin(BldgYawRad);
	auto BldgLocalToSiteM = [&](const FVector& LocalM) -> FVector
	{
		return Bldg.BuildingLocalToSiteM(LocalM);
	};
	const FVector BldgAxisXLocal = SiteLocalDirection(FVector(BldgCosY, BldgSinY, 0.0), bIsModularV2);
	const double BldgBoxYawDeg = FMath::RadiansToDegrees(FMath::Atan2(BldgAxisXLocal.Y, BldgAxisXLocal.X));
	const FRotator BldgBoxRot(0.0, BldgBoxYawDeg, 0.0);

	TArray<TWeakObjectPtr<USceneComponent>> Spawned;
	Spawned.Reserve(Bldg.InteriorWalls.Num() * 4 + Bldg.InteriorDoors.Num() * 3 + Bldg.Props.Num() + Bldg.ArchDetails.Num() * 3 + Bldg.FloorCount * 8 + 16);

	const FString InteriorWeatherBiome = bIsKharis ? FString(TEXT("arid")) : SiteWeatheringBiome;
	const float InteriorWeatherIndustrial = bIsIndustrial ? 0.86f : (bIsUnderworld ? 0.68f : 0.22f);
	const FSpaceWeatheringValues BldgInteriorWeather = ComputeWeatheringProfileValues(
		static_cast<float>(Bldg.Wealth),
		static_cast<float>(Bldg.Seediness),
		InteriorWeatherIndustrial,
		InteriorWeatherBiome,
		true);

	auto AddMeshPiece = [&](UStaticMesh* Mesh, const FVector& CenterCm, const FQuat& RotQuat, const FVector& SizeCm,
		UMaterialInterface* Mat, const bool bCollide, const float CullDistCm, const bool bForceNoShadow = false)
	{
		if (!Mesh || SizeCm.X < 0.3 || SizeCm.Y < 0.3 || SizeCm.Z < 0.3)
		{
			return;
		}
		// Never assign a translucent material to a Nanite StaticMesh (avoids InvalidNaniteMaterials warnings).
		UStaticMesh* UseMesh = Mesh;
		if (Mat && UseMesh == CubeMesh && UseMesh->HasValidNaniteData())
		{
			const EBlendMode BlendMode = Mat->GetBlendMode();
			if (BlendMode != BLEND_Opaque && BlendMode != BLEND_Masked)
			{
				UseMesh = GlassCubeMesh;
			}
		}
		UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this);
		Comp->SetupAttachment(Root);
		Comp->SetMobility(EComponentMobility::Movable);
		Comp->SetStaticMesh(UseMesh);
		if (Mat)
		{
			Comp->SetMaterial(0, Mat);
		}
		Comp->SetRelativeLocation(CenterCm);
		Comp->SetRelativeRotation(RotQuat);
		Comp->SetRelativeScale3D(SizeCm / 100.0);
		Comp->SetCollisionProfileName(bCollide ? TEXT("BlockAll") : TEXT("NoCollision"));
		const bool bAllowInteriorShadow = !bForceNoShadow && SizeCm.Z > 4.0 && UseMesh && UseMesh->HasValidNaniteData();
		Comp->SetCastShadow(bAllowInteriorShadow);
		Comp->SetCullDistance(CullDistCm);
		ApplyStaticMeshWeatheringCustomPrimitiveData(
			Comp,
			BldgInteriorWeather,
			ComputeDeterministicWeatheringSeed(SiteKeyName, CenterCm, BuildingIndex));
		if (SiteEnamels) { SiteEnamels->Fit(*Comp); }
		if (CraftFinishes) { CraftFinishes->Fit(*Comp); }
		Comp->RegisterComponent();
		StreamedInteriorComponents.Add(Comp);
		Spawned.Add(Comp);
	};

	auto AddBoxPiece = [&](const FVector& CenterCm, const FRotator& Rot, const FVector& SizeCm, UMaterialInterface* Mat, const bool bCollide)
	{
		// Solid structural colliding walls, floors & ceilings cast Nanite shadows so interiors stay
		// light-tight against exterior sunlight; non-colliding trim strips/mullions stay shadowless.
		AddMeshPiece(CubeMesh, CenterCm, Rot.Quaternion(), SizeCm, Mat, bCollide, 9500.f, /*bForceNoShadow=*/!bCollide);
	};

	auto AddDetailBox = [&](const FVector& CenterCm, const FRotator& Rot, const FVector& SizeCm, UMaterialInterface* Mat)
	{
		AddMeshPiece(CubeMesh, CenterCm, Rot.Quaternion(), SizeCm, Mat, false, 8500.f, /*bForceNoShadow=*/true);
	};

	auto AddDetailCylinder = [&](const FVector& CenterCm, const FQuat& RotQuat, const FVector& SizeCm, UMaterialInterface* Mat)
	{
		AddMeshPiece(CylinderMesh, CenterCm, RotQuat, SizeCm, Mat, false, 8500.f, /*bForceNoShadow=*/true);
	};

	// Modular architectural wall run subdivided into <= 3.2 m panels (prevents Cube UV stretching!)
	// plus crisp baseboard trim, dado wainscot paneling, chair rail, and pilaster mullions between modular bays.
	auto AddTiledWallRun = [&](const FVector& RunStartCm, const FVector& Dir, const double RunLenCm,
		const double BaseZCm, const double WallHCm, const double ThickCm, UMaterialInterface* Mat,
		const bool bAddTrim, const bool bCollide)
	{
		if (RunLenCm < 8.0 || WallHCm < 8.0)
		{
			return;
		}
		const FRotator WRot(0.0, FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X)), 0.0);
		const int32 Bays = FMath::Clamp(FMath::CeilToInt(RunLenCm / 320.0), 1, 16);
		const double BayLen = RunLenCm / static_cast<double>(Bays);
		for (int32 b = 0; b < Bays; ++b)
		{
			const double Mid = (static_cast<double>(b) + 0.5) * BayLen;
			const FVector Pos(RunStartCm.X + Dir.X * Mid, RunStartCm.Y + Dir.Y * Mid, BaseZCm + 0.5 * WallHCm);
			AddBoxPiece(Pos, WRot, FVector(BayLen + 0.5, ThickCm, WallHCm), Mat, bCollide);
			if (bAddTrim && b > 0 && WallHCm >= 180.0 && FrameMat)
			{
				const double Seam = static_cast<double>(b) * BayLen;
				const FVector PilPos(RunStartCm.X + Dir.X * Seam, RunStartCm.Y + Dir.Y * Seam, BaseZCm + 0.5 * WallHCm);
				AddBoxPiece(PilPos, WRot, FVector(8.5, ThickCm + 3.0, WallHCm), FrameMat, false);
			}
		}
		if (bAddTrim && WallHCm >= 180.0 && FrameMat)
		{
			const FVector MidXY(RunStartCm.X + Dir.X * (0.5 * RunLenCm), RunStartCm.Y + Dir.Y * (0.5 * RunLenCm), BaseZCm);
			const double WainHCm = bIsKharis ? 70.0 : 92.0;
			if (WainscotMat && RunLenCm >= 40.0)
			{
				AddDetailBox(
					FVector(MidXY.X, MidXY.Y, BaseZCm + 14.0 + 0.5 * (WainHCm - 14.0)),
					WRot,
					FVector(RunLenCm - 4.0, ThickCm + 2.6, WainHCm - 14.0),
					WainscotMat);
				AddDetailBox(
					FVector(MidXY.X, MidXY.Y, BaseZCm + WainHCm + 2.4),
					WRot,
					FVector(RunLenCm - 2.0, ThickCm + 4.8, 4.8),
					FrameMat);
			}
			AddDetailBox(FVector(MidXY.X, MidXY.Y, BaseZCm + 7.5), WRot, FVector(RunLenCm, ThickCm + 3.8, 15.0), FrameMat);
		}
	};

	// Modular tiled floor/ceiling deck slab (<= 4.2 m tiles to eliminate stretched floor textures).
	auto AddSlabPanels = [&](const FBox& FBoxM, const double SlabZM, const double ThickCm, const double ZSign, UMaterialInterface* Mat)
	{
		const FVector SizeM = FBoxM.GetSize();
		const int32 Nx = FMath::Clamp(FMath::CeilToInt(SizeM.X / 4.2), 1, 10);
		const int32 Ny = FMath::Clamp(FMath::CeilToInt(SizeM.Y / 4.2), 1, 10);
		const double StepXM = (SizeM.X + 0.36) / static_cast<double>(Nx);
		const double StepYM = (SizeM.Y + 0.36) / static_cast<double>(Ny);
		for (int32 ix = 0; ix < Nx; ++ix)
		{
			const double Cx = (FBoxM.Min.X - 0.18) + (static_cast<double>(ix) + 0.5) * StepXM;
			for (int32 iy = 0; iy < Ny; ++iy)
			{
				const double Cy = (FBoxM.Min.Y - 0.18) + (static_cast<double>(iy) + 0.5) * StepYM;
				const FVector TileCm = SiteLocalCm(BldgLocalToSiteM(FVector(Cx, Cy, SlabZM)), bIsModularV2)
					+ FVector(0.0, 0.0, ZSign * 0.5 * ThickCm);
				AddBoxPiece(TileCm, BldgBoxRot, FVector(StepXM * 100.0 + 1.0, StepYM * 100.0 + 1.0, ThickCm), Mat, true);
			}
		}
	};

	// A room union covers the missing corner of an L-shaped plan. Where the
	// measured 2.65 m car is active, split every inter-floor slab around
	// the shaft. Keep the cap and the foundation intact. The fitted towers
	// have openings in the load-bearing exterior mesh already.
	const FSpaceCityEnvelopeElevatorShaft& Shaft = Bldg.Envelope.ElevatorShaftXY;
	const bool bCompactLift = Bldg.bHasElevator && Shaft.bPresent && !Bldg.Elevators.IsEmpty()
		&& CityInteriorManifest.CityId == TEXT("mos_karran_medina_v1")
		&& ElevatorRuntimes.ContainsByPredicate([&Bldg](const FElevatorRuntime& Car)
		{
			return Car.bFittedSalvageCar && Car.ShaftId == Bldg.Elevators[0].ShaftId;
		});
	auto AddTiledDeckSlab = [&](const FBox& Area, const double ZM, const double ThickCm, const double Sign, UMaterialInterface* Mat)
	{
		if (!bCompactLift || ZM < Shaft.BottomZM+.12 || ZM > Shaft.RoofZM-1.)
		{
			AddSlabPanels(Area, ZM, ThickCm, Sign, Mat);
			return;
		}
		const double X = Shaft.CenterXYM.X, Y = Shaft.CenterXYM.Y;
		// Each panel overdraws its box by 18.5 cm. Reserve 5.3 cm
		// between the 1.317 m car edge and the stationary landing.
		const double A = Area.Min.X-.18, B = Area.Min.Y-.18;
		const double C = Area.Max.X+.18, D = Area.Max.Y+.18;
		auto Rect = [&](double X0, double Y0, double X1, double Y1)
		{
			X0 = FMath::Max(A,X0); X1 = FMath::Min(C,X1);
			Y0 = FMath::Max(B,Y0); Y1 = FMath::Min(D,Y1);
			if (X1-X0 < .014 || Y1-Y0 < .014) { return; }
			const int32 CountX = FMath::CeilToInt((X1-X0)/4.2), CountY = FMath::CeilToInt((Y1-Y0)/4.2);
			const double W = (X1-X0)/CountX, H = (Y1-Y0)/CountY;
			for (int32 IX = 0; IX < CountX; ++IX)
			{
				for (int32 IY = 0; IY < CountY; ++IY)
				{
					const FVector TileM(X0+(IX+.5)*W, Y0+(IY+.5)*H, ZM+Sign*ThickCm*.005);
					AddBoxPiece(SiteLocalCm(BldgLocalToSiteM(TileM), bIsModularV2), BldgBoxRot,
						FVector(W*100.+.4, H*100.+.4, ThickCm), Mat, true);
				}
			}
		};
		Rect(A,B,C,Y-1.37); Rect(A,Y+1.37,C,D);
		Rect(A,Y-1.37,X-1.37,Y+1.37); Rect(X+1.37,Y-1.37,C,Y+1.37);
	};
	// 0. Spawn architectural floor slabs (>= 20 cm Lumen-safe thickness driven by Bldg.Envelope.SlabThicknessM),
	//    per-room FloorMaterial finishes, roof-clamped top ceilings, inter-floor soffits strictly below upper slabs,
	//    and envelope-aligned perimeter walls (Bldg.Envelope.StreetDoors[0] & WindowBays skipping PartyWallSides).
	TMap<int32, double> FloorSoffitBottomZCm;
	// NEXT uses walk-through CDI meshes. Keep their pierced facade, real stairs,
	// floor finishes and lights in place as the room's occupants stream in.
	const bool bMedina = SpaceSiteMedina::UsesExistingWalls(CityInteriorManifest, Bldg);
	const bool bBakedWalkIn = SiteKeyName == TEXT("meridian_next_v2") || bMedina;
	if (!bBakedWalkIn)
	{
		TMap<int32, FBox> FloorUnionBoxes;
		TMap<int32, TArray<const FSpaceCityInteriorRoom*>> RoomsByFloor;
		for (const FSpaceCityInteriorRoom& Rm : Bldg.Rooms)
		{
			if (!Rm.LocalBoundsM.IsValid || Rm.Role == TEXT("elevator_shaft"))
			{
				continue;
			}
			FBox& Box = FloorUnionBoxes.FindOrAdd(Rm.FloorIndex, FBox(ForceInit));
			Box += Rm.LocalBoundsM;
			RoomsByFloor.FindOrAdd(Rm.FloorIndex).Add(&Rm);
		}

		const double SlabThickCm = FMath::Max(
			20.0,
			(Bldg.Envelope.bValid && Bldg.Envelope.SlabThicknessM > 0.05)
				? (Bldg.Envelope.SlabThicknessM * 100.0)
				: 20.0);
		auto IsSideInList = [](const TArray<FString>& SideList, const TCHAR* SideName) -> bool
		{
			for (const FString& S : SideList)
			{
				if (S.Equals(SideName, ESearchCase::IgnoreCase))
				{
					return true;
				}
			}
			return false;
		};

		for (const auto& Pair : FloorUnionBoxes)
		{
			const int32 FloorIdx = Pair.Key;
			const FBox& FBoxM = Pair.Value;
			if (!FBoxM.IsValid)
			{
				continue;
			}
			const FVector SizeM = FBoxM.GetSize();
			if (SizeM.X < 1.0 || SizeM.Y < 1.0 || SizeM.Z < 1.8)
			{
				continue;
			}
			const double LinerThickCm = 24.0;
			const double WallHCm = SizeM.Z * 100.0;
			const bool bHasFloorAbove = FloorUnionBoxes.Contains(FloorIdx + 1);
			const bool bIsSubterraneanFloor = (FloorIdx < 0) || (FBoxM.Min.Z < -0.5);
			if (bCompactLift && !bIsSubterraneanFloor)
			{
				// Line the shaft on three sides. The remaining gap is exactly
				// the width of the synchronized outer doors at this landing.
				auto Liner = [&](double X, double Y, double Z, double Width, double Depth, double Height)
				{
					if (Height < .01) { return; }
					const FVector PtM(Shaft.CenterXYM.X+X, Shaft.CenterXYM.Y+Y, FBoxM.Min.Z+Z);
					AddBoxPiece(SiteLocalCm(BldgLocalToSiteM(PtM), bIsModularV2), BldgBoxRot,
						FVector(Width,Depth,Height)*100., WallSolidMat, true);
				};
				for (double Hand : {-1.,1.})
				{
					Liner(Hand*1.431, .0, SizeM.Z*.5, .122, 2.978, SizeM.Z);
					Liner(Hand*1.278, -1.442, SizeM.Z*.5, .398, .114, SizeM.Z);
				}
				Liner(.0, 1.431, SizeM.Z*.5, 2.741, .122, SizeM.Z);
				Liner(.0, -1.442, (SizeM.Z+2.632)*.5, 2.212, .114, SizeM.Z-2.632);
			}

			// Resolve per-room FloorMaterial across all rooms on this floor.
			const TArray<const FSpaceCityInteriorRoom*>* FloorRooms = RoomsByFloor.Find(FloorIdx);
			UMaterialInterface* DominantFloorMat = FloorMat;
			bool bMixedRoomFloors = false;
			if (FloorRooms && !FloorRooms->IsEmpty())
			{
				double BestArea = -1.0;
				const TCHAR* FirstMatPath = nullptr;
				for (const FSpaceCityInteriorRoom* RmPtr : *FloorRooms)
				{
					const TCHAR* RmMatPath = SpaceSiteInteriorDetail::ResolveRoomFloorMaterialPath(
						RmPtr->FloorMaterial, bIsKharis, bIsUnderworld, bIsIndustrial, bIsLuxury);
					if (!FirstMatPath)
					{
						FirstMatPath = RmMatPath;
					}
					else if (FCString::Strcmp(FirstMatPath, RmMatPath) != 0)
					{
						bMixedRoomFloors = true;
					}
					const FVector RSize = RmPtr->LocalBoundsM.GetSize();
					const double Area = RSize.X * RSize.Y;
					if (Area > BestArea)
					{
						BestArea = Area;
						if (UMaterialInterface* ResolvedMat = ResolveStreamedInteriorMaterial(RmMatPath))
						{
							DominantFloorMat = ResolvedMat;
						}
					}
				}
			}

			// Floor slab strictly BELOW FBoxM.Min.Z ([Min.Z - SlabThickCm .. Min.Z]) so NOTHING ever pokes above floor datum!
			if (!bMixedRoomFloors || !FloorRooms)
			{
				AddTiledDeckSlab(FBoxM, FBoxM.Min.Z, SlabThickCm, -1.0, DominantFloorMat ? DominantFloorMat : FloorMat);
			}
			else
			{
				// Structural >= 19.4 cm Lumen blocker below -0.6 cm + crisp 0.6 cm per-room floor finish tiles flush at Min.Z!
				AddTiledDeckSlab(FBoxM, FBoxM.Min.Z - 0.006, FMath::Max(19.4, SlabThickCm - 0.6), -1.0, DominantFloorMat ? DominantFloorMat : FloorMat);
				for (const FSpaceCityInteriorRoom* RmPtr : *FloorRooms)
				{
					const FVector RSize = RmPtr->LocalBoundsM.GetSize();
					if (RSize.X < 0.3 || RSize.Y < 0.3)
					{
						continue;
					}
					const TCHAR* RmMatPath = SpaceSiteInteriorDetail::ResolveRoomFloorMaterialPath(
						RmPtr->FloorMaterial, bIsKharis, bIsUnderworld, bIsIndustrial, bIsLuxury);
					UMaterialInterface* RmFloorMat = ResolveStreamedInteriorMaterial(RmMatPath);
					const double InsetM = 0.02;
					const FBox TileBoxM(
						FVector(RmPtr->LocalBoundsM.Min.X + InsetM, RmPtr->LocalBoundsM.Min.Y + InsetM, RmPtr->LocalBoundsM.Min.Z),
						FVector(RmPtr->LocalBoundsM.Max.X - InsetM, RmPtr->LocalBoundsM.Max.Y - InsetM, RmPtr->LocalBoundsM.Max.Z));
					if (TileBoxM.Max.X > TileBoxM.Min.X + 0.1 && TileBoxM.Max.Y > TileBoxM.Min.Y + 0.1)
					{
						const FVector TileSizeM = TileBoxM.GetSize();
						const int32 TNx = FMath::Clamp(FMath::CeilToInt(TileSizeM.X / 4.2), 1, 8);
						const int32 TNy = FMath::Clamp(FMath::CeilToInt(TileSizeM.Y / 4.2), 1, 8);
						const double TStepXM = TileSizeM.X / static_cast<double>(TNx);
						const double TStepYM = TileSizeM.Y / static_cast<double>(TNy);
						for (int32 ix = 0; ix < TNx; ++ix)
						{
							const double Cx = TileBoxM.Min.X + (static_cast<double>(ix) + 0.5) * TStepXM;
							for (int32 iy = 0; iy < TNy; ++iy)
							{
								const double Cy = TileBoxM.Min.Y + (static_cast<double>(iy) + 0.5) * TStepYM;
								const FVector TileCm = SiteLocalCm(BldgLocalToSiteM(FVector(Cx, Cy, RmPtr->LocalBoundsM.Min.Z)), bIsModularV2)
									- FVector(0.0, 0.0, 0.3);
								AddBoxPiece(TileCm, BldgBoxRot, FVector(TStepXM * 100.0 + 0.4, TStepYM * 100.0 + 0.4, 0.6), RmFloorMat ? RmFloorMat : DominantFloorMat, false);
							}
						}
					}
				}
			}

			double SoffitBottomZM = FBoxM.Max.Z;
			if (bHasFloorAbove)
			{
				// Inter-floor soffit sits strictly UNDERNEATH the upper floor's 20 cm Lumen slab so lower-floor
				// ceilings NEVER poke up through upper-floor carpets or furniture!
				const double UpperMinZM = FloorUnionBoxes[FloorIdx + 1].Min.Z;
				const double UpperSlabBottomZM = UpperMinZM - (SlabThickCm * 0.01);
				if (UpperSlabBottomZM >= FBoxM.Max.Z + 0.12)
				{
					const double AvailCeilCm = FMath::Min(SlabThickCm, (UpperSlabBottomZM - FBoxM.Max.Z) * 100.0);
					AddTiledDeckSlab(FBoxM, FBoxM.Max.Z, AvailCeilCm, +1.0, CeilMat ? CeilMat : WallSolidMat);
					SoffitBottomZM = FBoxM.Max.Z;
				}
				else
				{
					AddTiledDeckSlab(FBoxM, UpperSlabBottomZM, 2.0, -1.0, CeilMat ? CeilMat : WallSolidMat);
					SoffitBottomZM = UpperSlabBottomZM - 0.02;
				}
			}
			else
			{
				// Top-floor 20 cm Lumen ceiling clamped strictly inside Bldg.Envelope.RoofZM (zero roof poke-through!).
				const double TopAvailCm = (Bldg.Envelope.bValid && Bldg.Envelope.RoofZM > FBoxM.Max.Z + 0.05)
					? ((Bldg.Envelope.RoofZM - FBoxM.Max.Z) * 100.0)
					: SlabThickCm;
				const double TopCeilThickCm = FMath::Clamp(TopAvailCm, 12.0, SlabThickCm);
				AddSlabPanels(FBoxM, FBoxM.Max.Z, TopCeilThickCm, +1.0, CeilMat ? CeilMat : WallSolidMat);
				SoffitBottomZM = FBoxM.Max.Z;
			}
			FloorSoffitBottomZCm.Add(
				FloorIdx,
				SiteLocalCm(BldgLocalToSiteM(FVector(FBoxM.GetCenter().X, FBoxM.GetCenter().Y, SoffitBottomZM)), bIsModularV2).Z);

			// Helper: spawns either a solid wall run or a Blender-parity windowed exterior wall run
			// (Kharis recessed adobe clerestory slits + cedar lintels + 4 wooden shutter slats;
			// Meridian Underworld concrete sill + steel mullions + non-shadow-casting glass;
			// Meridian Luxury/Market tall glazed mullioned windows).
			auto AddWallSpanWithOptionalWindows = [&](const FVector& SpanStartCm, const FVector& Dir, const double SpanLenCm,
				const bool bAllowWindows, const double OptSillCm, const double OptHeadCm)
			{
				if (SpanLenCm < 12.0)
				{
					return;
				}
				const double BaseZ = SpanStartCm.Z;
				const FRotator WRot(0.0, FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X)), 0.0);
				if (!bAllowWindows || SpanLenCm < 260.0)
				{
					AddTiledWallRun(SpanStartCm, Dir, SpanLenCm, BaseZ, WallHCm, LinerThickCm, WallSolidMat, true, true);
					return;
				}

				if (bIsKharis)
				{
					// Exact Cycles parity (render_interior_24_showcase.py lines 385-404):
					// Thick adobe sill + header + cedar lintel + piers every 2.4m + 4 horizontal wooden shutter slats!
					const double DefaultSill = FMath::Min(185.0, WallHCm * 0.54);
					const double DefaultHead = FMath::Min(55.0, WallHCm * 0.16);
					const double SillHCm = (OptSillCm > 40.0) ? FMath::Clamp(OptSillCm, 90.0, WallHCm * 0.62) : DefaultSill;
					const double HeadHCm = (OptHeadCm > 20.0) ? FMath::Clamp(OptHeadCm, 30.0, WallHCm * 0.25) : DefaultHead;
					const double WinHCm = FMath::Max(WallHCm - SillHCm - HeadHCm, 20.0);
					AddTiledWallRun(SpanStartCm, Dir, SpanLenCm, BaseZ, SillHCm, LinerThickCm, WallSolidMat, true, true);
					AddTiledWallRun(SpanStartCm, Dir, SpanLenCm, BaseZ + WallHCm - HeadHCm, HeadHCm, LinerThickCm, WallSolidMat, false, true);
					if (FrameMat)
					{
						const FVector LintelMid(
							SpanStartCm.X + Dir.X * (0.5 * SpanLenCm),
							SpanStartCm.Y + Dir.Y * (0.5 * SpanLenCm),
							BaseZ + WallHCm - HeadHCm - 5.0);
						AddBoxPiece(LintelMid, WRot, FVector(SpanLenCm, LinerThickCm + 5.0, 10.0), FrameMat, false);
					}
					const int32 NumBays = FMath::Max(2, FMath::FloorToInt32(SpanLenCm / 240.0));
					for (int32 Bi = 0; Bi <= NumBays; ++Bi)
					{
						const double PxCm = (static_cast<double>(Bi) / static_cast<double>(NumBays)) * SpanLenCm;
						const double PierWCm = (Bi > 0 && Bi < NumBays) ? 65.0 : 45.0;
						const double P0 = FMath::Max(0.0, PxCm - 0.5 * PierWCm);
						const double P1 = FMath::Min(SpanLenCm, PxCm + 0.5 * PierWCm);
						if (P1 - P0 > 6.0)
						{
							const FVector PierMid(
								SpanStartCm.X + Dir.X * (0.5 * (P0 + P1)),
								SpanStartCm.Y + Dir.Y * (0.5 * (P0 + P1)),
								BaseZ + SillHCm + 0.5 * WinHCm);
							AddBoxPiece(PierMid, WRot, FVector(P1 - P0, LinerThickCm, WinHCm), WallSolidMat, true);
						}
						if (Bi < NumBays && FrameMat)
						{
							const double B0 = (static_cast<double>(Bi) / static_cast<double>(NumBays)) * SpanLenCm + 34.0;
							const double B1 = (static_cast<double>(Bi + 1) / static_cast<double>(NumBays)) * SpanLenCm - 34.0;
							if (B1 - B0 > 35.0)
							{
								for (int32 Si = 0; Si < 4; ++Si)
								{
									const double SlatZ = BaseZ + SillHCm + (static_cast<double>(Si) + 0.5) * (WinHCm / 4.0);
									const FVector SlatMid(
										SpanStartCm.X + Dir.X * (0.5 * (B0 + B1)),
										SpanStartCm.Y + Dir.Y * (0.5 * (B0 + B1)),
										SlatZ);
									AddBoxPiece(SlatMid, WRot, FVector(B1 - B0, 8.0, 10.0), FrameMat, false);
								}
							}
						}
					}
				}
				else
				{
					// Meridian Underworld high clerestory windows OR Luxury/Market tall glazed windows
					const bool bUnderworldWin = bIsUnderworld || bIsIndustrial;
					const double DefaultSill = bUnderworldWin
						? FMath::Min(155.0, WallHCm * 0.42)
						: (bIsLuxury ? 72.0 : 92.0);
					const double DefaultHead = bUnderworldWin
						? FMath::Min(45.0, WallHCm * 0.12)
						: 42.0;
					const double SillHCm = (OptSillCm > 40.0) ? FMath::Clamp(OptSillCm, 65.0, WallHCm * 0.50) : DefaultSill;
					const double HeadHCm = (OptHeadCm > 20.0) ? FMath::Clamp(OptHeadCm, 30.0, WallHCm * 0.22) : DefaultHead;
					const double WinHCm = FMath::Max(WallHCm - SillHCm - HeadHCm, 30.0);
					AddTiledWallRun(SpanStartCm, Dir, SpanLenCm, BaseZ, SillHCm, LinerThickCm, WallSolidMat, true, true);
					AddTiledWallRun(SpanStartCm, Dir, SpanLenCm, BaseZ + WallHCm - HeadHCm, HeadHCm, LinerThickCm, WallSolidMat, false, true);
					if (WallGlassMat)
					{
						const FVector GlassMid(
							SpanStartCm.X + Dir.X * (0.5 * SpanLenCm),
							SpanStartCm.Y + Dir.Y * (0.5 * SpanLenCm),
							BaseZ + SillHCm + 0.5 * WinHCm);
						AddMeshPiece(CubeMesh, GlassMid, WRot.Quaternion(), FVector(SpanLenCm, 4.0, WinHCm), WallGlassMat, false, 9500.f, /*bForceNoShadow=*/true);
					}
					if (FrameMat)
					{
						const FVector SillTrimMid(
							SpanStartCm.X + Dir.X * (0.5 * SpanLenCm),
							SpanStartCm.Y + Dir.Y * (0.5 * SpanLenCm),
							BaseZ + SillHCm);
						AddBoxPiece(SillTrimMid, WRot, FVector(SpanLenCm, LinerThickCm + 8.0, 9.0), FrameMat, false);
						const double BayTargetCm = bUnderworldWin ? 220.0 : 200.0;
						const int32 NumBays = FMath::Max(2, FMath::FloorToInt32(SpanLenCm / BayTargetCm));
						for (int32 Bi = 0; Bi <= NumBays; ++Bi)
						{
							const double MxCm = (static_cast<double>(Bi) / static_cast<double>(NumBays)) * SpanLenCm;
							const double MullWCm = (!bUnderworldWin && (Bi == 0 || Bi == NumBays)) ? 16.0 : (bUnderworldWin ? 16.0 : 10.0);
							const double M0 = FMath::Max(0.0, MxCm - 0.5 * MullWCm);
							const double M1 = FMath::Min(SpanLenCm, MxCm + 0.5 * MullWCm);
							const FVector MullMid(
								SpanStartCm.X + Dir.X * (0.5 * (M0 + M1)),
								SpanStartCm.Y + Dir.Y * (0.5 * (M0 + M1)),
								BaseZ + SillHCm + 0.5 * WinHCm);
							AddBoxPiece(MullMid, WRot, FVector(M1 - M0, LinerThickCm + 4.0, WinHCm), FrameMat, false);
						}
					}
				}
			};

			// 4 perimeter interior liner walls (verified open facades from Bldg.Envelope.WindowBays skipping PartyWallSides,
			// plus clean 2.6 m entrance cutout on Floor 0 at Bldg.Envelope.StreetDoors[0] / StreetDoorway).
			auto AddPerimeterWall = [&](const FVector& LocalStartM, const FVector& LocalEndM, bool bHasDoorCut, double DoorSpanAlpha,
				bool bAllowWindows, double OptSillCm, double OptHeadCm)
			{
				const FVector StartCm = SiteLocalCm(BldgLocalToSiteM(LocalStartM), bIsModularV2);
				const FVector EndCm = SiteLocalCm(BldgLocalToSiteM(LocalEndM), bIsModularV2);
				const FVector Delta(EndCm.X - StartCm.X, EndCm.Y - StartCm.Y, 0.0);
				const double LenCm = Delta.Size();
				if (LenCm < 40.0)
				{
					return;
				}
				const FVector Dir = Delta / LenCm;
				const double BaseZ = StartCm.Z;
				if (!bHasDoorCut || LenCm < 320.0)
				{
					AddWallSpanWithOptionalWindows(StartCm, Dir, LenCm + 18.0, bAllowWindows, OptSillCm, OptHeadCm);
					return;
				}
				const double DoorCenterCm = FMath::Clamp(DoorSpanAlpha * LenCm, 145.0, LenCm - 145.0);
				const double HalfDoorW = 130.0;
				const double DoorHCm = FMath::Min(260.0, WallHCm - 20.0);
				const double LeftLen = DoorCenterCm - HalfDoorW;
				const double RightStart = DoorCenterCm + HalfDoorW;
				const double RightLen = LenCm - RightStart;
				if (LeftLen > 12.0)
				{
					AddWallSpanWithOptionalWindows(StartCm, Dir, LeftLen, bAllowWindows, OptSillCm, OptHeadCm);
				}
				if (RightLen > 12.0)
				{
					const FVector RightBase(StartCm.X + Dir.X * RightStart, StartCm.Y + Dir.Y * RightStart, BaseZ);
					AddWallSpanWithOptionalWindows(RightBase, Dir, RightLen, bAllowWindows, OptSillCm, OptHeadCm);
				}
				const double TransomH = WallHCm - DoorHCm;
				if (TransomH > 12.0)
				{
					const FVector TransBase(StartCm.X + Dir.X * (DoorCenterCm - HalfDoorW), StartCm.Y + Dir.Y * (DoorCenterCm - HalfDoorW), BaseZ);
					AddTiledWallRun(TransBase, Dir, HalfDoorW * 2.0, BaseZ + DoorHCm, TransomH, LinerThickCm, WallSolidMat, false, true);
				}

				// Track A1-Site: Populate Floor-0 street entrance cutout with a real physicalized sliding sci-fi door!
				const FVector StreetDoorOriginCm(StartCm.X + Dir.X * DoorCenterCm, StartCm.Y + Dir.Y * DoorCenterCm, BaseZ);
				const FVector StreetDoorNormal(-Dir.Y, Dir.X, 0.0);
				const ESiteDoorStyle StreetDoorStyle = (bIsIndustrial || bIsUnderworld)
					? ESiteDoorStyle::HeavyBlastChevron
					: ESiteDoorStyle::SplitLeafPocket;
				const FString StreetDoorId = FString::Printf(TEXT("%s_street_entry"), *Bldg.BuildingId);
				SpawnSlidingDoorRuntime(
					StreetDoorId,
					BuildingIndex,
					StreetDoorStyle,
					StreetDoorOriginCm,
					StreetDoorNormal,
					Dir,
					HalfDoorW * 2.0,
					DoorHCm,
					10.0,
					1.0,
					false,
					DoorLeafMat,
					&Spawned);
			};

			int32 DoorSide = -1;
			double DoorAlpha = 0.5;
			if (FloorIdx == 0)
			{
				if (Bldg.Envelope.bValid && !Bldg.Envelope.StreetDoors.IsEmpty())
				{
					const FSpaceCityEnvelopeStreetDoor& EnvDoor = Bldg.Envelope.StreetDoors[0];
					const FString SideLow = EnvDoor.WallSide.ToLower();
					if (SideLow == TEXT("south"))
					{
						DoorSide = 0;
						DoorAlpha = (EnvDoor.LocalPosM.X - FBoxM.Min.X) / FMath::Max(0.1, SizeM.X);
					}
					else if (SideLow == TEXT("north"))
					{
						DoorSide = 1;
						DoorAlpha = (EnvDoor.LocalPosM.X - FBoxM.Min.X) / FMath::Max(0.1, SizeM.X);
					}
					else if (SideLow == TEXT("west"))
					{
						DoorSide = 2;
						DoorAlpha = (EnvDoor.LocalPosM.Y - FBoxM.Min.Y) / FMath::Max(0.1, SizeM.Y);
					}
					else if (SideLow == TEXT("east"))
					{
						DoorSide = 3;
						DoorAlpha = (EnvDoor.LocalPosM.Y - FBoxM.Min.Y) / FMath::Max(0.1, SizeM.Y);
					}
				}
				if (DoorSide < 0)
				{
					const FVector DoorL = Bldg.StreetDoorway.LocalPosM;
					const double DMinY = FMath::Abs(DoorL.Y - FBoxM.Min.Y);
					const double DMaxY = FMath::Abs(DoorL.Y - FBoxM.Max.Y);
					const double DMinX = FMath::Abs(DoorL.X - FBoxM.Min.X);
					const double DMaxX = FMath::Abs(DoorL.X - FBoxM.Max.X);
					const double BestD = FMath::Min(FMath::Min(DMinY, DMaxY), FMath::Min(DMinX, DMaxX));
					if (BestD == DMinY)
					{
						DoorSide = 0;
						DoorAlpha = (DoorL.X - FBoxM.Min.X) / FMath::Max(0.1, SizeM.X);
					}
					else if (BestD == DMaxY)
					{
						DoorSide = 1;
						DoorAlpha = (DoorL.X - FBoxM.Min.X) / FMath::Max(0.1, SizeM.X);
					}
					else if (BestD == DMinX)
					{
						DoorSide = 2;
						DoorAlpha = (DoorL.Y - FBoxM.Min.Y) / FMath::Max(0.1, SizeM.Y);
					}
					else
					{
						DoorSide = 3;
						DoorAlpha = (DoorL.Y - FBoxM.Min.Y) / FMath::Max(0.1, SizeM.Y);
					}
				}
			}

			// Evaluate envelope-aligned exterior window sides & sill/head elevations (strictly skipping PartyWallSides!).
			bool bFloorHasEnvWinBays = false;
			if (Bldg.Envelope.bValid)
			{
				for (const FSpaceCityEnvelopeWindowBay& Bay : Bldg.Envelope.WindowBays)
				{
					if (Bay.FloorIndex == FloorIdx)
					{
						bFloorHasEnvWinBays = true;
						break;
					}
				}
			}
			auto ResolveSideWindowSpec = [&](const int32 SideIdx, const TCHAR* SideName, double& OutSillCm, double& OutHeadCm) -> bool
			{
				OutSillCm = -1.0;
				OutHeadCm = -1.0;
				if (bIsSubterraneanFloor)
				{
					return false;
				}
				if (!Bldg.Envelope.bValid)
				{
					return SideIdx != 1;
				}
				if (IsSideInList(Bldg.Envelope.PartyWallSides, SideName))
				{
					return false;
				}
				for (const FSpaceCityEnvelopeWindowBay& Bay : Bldg.Envelope.WindowBays)
				{
					if (Bay.FloorIndex == FloorIdx && Bay.WallSide.Equals(SideName, ESearchCase::IgnoreCase))
					{
						OutSillCm = (Bay.SillZM - FBoxM.Min.Z) * 100.0;
						OutHeadCm = (FBoxM.Max.Z - Bay.HeadZM) * 100.0;
						return true;
					}
				}
				if (bFloorHasEnvWinBays)
				{
					return false;
				}
				if (!Bldg.Envelope.OpenFacadeSides.IsEmpty())
				{
					return IsSideInList(Bldg.Envelope.OpenFacadeSides, SideName);
				}
				return SideIdx != 1;
			};

			double SillS = -1.0, HeadS = -1.0;
			double SillN = -1.0, HeadN = -1.0;
			double SillW = -1.0, HeadW = -1.0;
			double SillE = -1.0, HeadE = -1.0;
			const bool bWinS = ResolveSideWindowSpec(0, TEXT("south"), SillS, HeadS);
			const bool bWinN = ResolveSideWindowSpec(1, TEXT("north"), SillN, HeadN);
			const bool bWinW = ResolveSideWindowSpec(2, TEXT("west"), SillW, HeadW);
			const bool bWinE = ResolveSideWindowSpec(3, TEXT("east"), SillE, HeadE);

			const double Pad = 0.12;
			AddPerimeterWall(FVector(FBoxM.Min.X - Pad, FBoxM.Min.Y - Pad, FBoxM.Min.Z), FVector(FBoxM.Max.X + Pad, FBoxM.Min.Y - Pad, FBoxM.Min.Z), DoorSide == 0, DoorAlpha, bWinS, SillS, HeadS);
			AddPerimeterWall(FVector(FBoxM.Min.X - Pad, FBoxM.Max.Y + Pad, FBoxM.Min.Z), FVector(FBoxM.Max.X + Pad, FBoxM.Max.Y + Pad, FBoxM.Min.Z), DoorSide == 1, DoorAlpha, bWinN, SillN, HeadN);
			AddPerimeterWall(FVector(FBoxM.Min.X - Pad, FBoxM.Min.Y - Pad, FBoxM.Min.Z), FVector(FBoxM.Min.X - Pad, FBoxM.Max.Y + Pad, FBoxM.Min.Z), DoorSide == 2, DoorAlpha, bWinW, SillW, HeadW);
			AddPerimeterWall(FVector(FBoxM.Max.X + Pad, FBoxM.Min.Y - Pad, FBoxM.Min.Z), FVector(FBoxM.Max.X + Pad, FBoxM.Max.Y + Pad, FBoxM.Min.Z), DoorSide == 3, DoorAlpha, bWinE, SillE, HeadE);
		}
	}

	// 1. Spawn pierced architectural partition walls (clean doorway openings, overhead transoms,
	//    and upgraded framed_glass_partition with 30 cm knee wall + header + 1.4 m mullions + 4 cm non-shadow glass!).
	auto AddGlassPartitionSegment = [&](const FVector& SegStartCm, const FVector& Dir, const double SegLenCm,
		const double BaseZCm, const double SegWallHCm, const double SegThickCm)
	{
		if (SegLenCm < 12.0 || SegWallHCm < 60.0)
		{
			return;
		}
		const FRotator WRot(0.0, FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X)), 0.0);
		const double KneeHCm = FMath::Min(30.0, SegWallHCm * 0.25);
		const double HeaderHCm = FMath::Min(28.0, SegWallHCm * 0.20);
		const double GlassHCm = FMath::Max(20.0, SegWallHCm - KneeHCm - HeaderHCm);
		// 30 cm opaque knee wall + 28 cm header
		AddTiledWallRun(SegStartCm, Dir, SegLenCm, BaseZCm, KneeHCm, SegThickCm, WallSolidMat, false, true);
		AddTiledWallRun(SegStartCm, Dir, SegLenCm, BaseZCm + SegWallHCm - HeaderHCm, HeaderHCm, SegThickCm, WallSolidMat, false, true);
		// 4 cm non-shadow-casting glass pane
		const FVector GlassMid(
			SegStartCm.X + Dir.X * (0.5 * SegLenCm),
			SegStartCm.Y + Dir.Y * (0.5 * SegLenCm),
			BaseZCm + KneeHCm + 0.5 * GlassHCm);
		AddMeshPiece(CubeMesh, GlassMid, WRot.Quaternion(), FVector(SegLenCm, 4.0, GlassHCm), WallGlassMat ? WallGlassMat : WallSolidMat, true, 9500.f, /*bForceNoShadow=*/true);
		// Horizontal sill/head rails + vertical mullions every 1.4 m
		if (FrameMat)
		{
			AddBoxPiece(FVector(GlassMid.X, GlassMid.Y, BaseZCm + KneeHCm + 2.5), WRot, FVector(SegLenCm, SegThickCm + 2.0, 5.0), FrameMat, false);
			AddBoxPiece(FVector(GlassMid.X, GlassMid.Y, BaseZCm + SegWallHCm - HeaderHCm - 2.5), WRot, FVector(SegLenCm, SegThickCm + 2.0, 5.0), FrameMat, false);
			const int32 MullBays = FMath::Max(1, FMath::RoundToInt32(SegLenCm / 140.0));
			for (int32 Mi = 0; Mi <= MullBays; ++Mi)
			{
				const double DistAlong = (static_cast<double>(Mi) / static_cast<double>(MullBays)) * SegLenCm;
				const FVector MullPos(SegStartCm.X + Dir.X * DistAlong, SegStartCm.Y + Dir.Y * DistAlong, BaseZCm + KneeHCm + 0.5 * GlassHCm);
				AddBoxPiece(MullPos, WRot, FVector(7.0, SegThickCm + 2.5, GlassHCm), FrameMat, false);
			}
		}
	};

	for (const FSpaceCityInteriorWall& Wall : Bldg.InteriorWalls)
	{
		const FVector StartCm = SiteLocalCm(Wall.WorldStartM, bIsModularV2);
		const FVector EndCm = SiteLocalCm(Wall.WorldEndM, bIsModularV2);
		const FVector Delta2D(EndCm.X - StartCm.X, EndCm.Y - StartCm.Y, 0.0);
		const double WallLenCm = Delta2D.Size();
		const double SpanRangeM = FMath::Abs(Wall.SpanMaxM - Wall.SpanMinM);
		const double WallH = FMath::Max(0.2, Wall.Z1M - Wall.Z0M) * 100.0;
		const double ThickCm = FMath::Clamp(Wall.ThicknessM * 100.0, 10.0, 45.0);
		if (WallLenCm < 15.0 || SpanRangeM < 0.05)
		{
			continue;
		}
		const FVector Dir = Delta2D / WallLenCm;
		const bool bIsGlass = !bIsKharis && Wall.WallType.Contains(TEXT("glass"), ESearchCase::IgnoreCase);
		UMaterialInterface* UseMat = WallSolidMat;

		// Build sorted doorway openings in cm along [0, WallLenCm].
		struct FOpeningCm
		{
			double StartCm = 0.0;
			double EndCm = 0.0;
			double HeightCm = 230.0;
		};
		TArray<FOpeningCm> Openings;
		Openings.Reserve(Wall.Doorways.Num());
		for (const FSpaceCityInteriorWallDoorway& Dw : Wall.Doorways)
		{
			const double Alpha = FMath::Clamp((Dw.CenterM - Wall.SpanMinM) / SpanRangeM, 0.0, 1.0);
			const double CenterAlongCm = Alpha * WallLenCm;
			const double HalfW = FMath::Clamp(Dw.WidthM * 50.0, 35.0, WallLenCm * 0.48);
			FOpeningCm Op;
			Op.StartCm = FMath::Clamp(CenterAlongCm - HalfW, 0.0, WallLenCm);
			Op.EndCm = FMath::Clamp(CenterAlongCm + HalfW, Op.StartCm, WallLenCm);
			Op.HeightCm = FMath::Clamp(Dw.HeightM * 100.0, 180.0, WallH);
			Openings.Add(Op);
		}
		Openings.Sort([](const FOpeningCm& A, const FOpeningCm& B) { return A.StartCm < B.StartCm; });

		const double BaseZCm = StartCm.Z;
		double CursorCm = 0.0;
		for (const FOpeningCm& Op : Openings)
		{
			if (Op.StartCm - CursorCm >= 8.0)
			{
				const double SegLen = Op.StartCm - CursorCm;
				const FVector SegStart(StartCm.X + Dir.X * CursorCm, StartCm.Y + Dir.Y * CursorCm, BaseZCm);
				if (bIsGlass)
				{
					AddGlassPartitionSegment(SegStart, Dir, SegLen, BaseZCm, WallH, ThickCm);
				}
				else
				{
					AddTiledWallRun(SegStart, Dir, SegLen, BaseZCm, WallH, ThickCm, UseMat, true, true);
				}
			}
			// Overhead lintel transom above doorway opening
			const double TransomH = WallH - Op.HeightCm;
			const double OpW = Op.EndCm - Op.StartCm;
			if (TransomH >= 8.0 && OpW >= 10.0)
			{
				const FVector TransStart(StartCm.X + Dir.X * Op.StartCm, StartCm.Y + Dir.Y * Op.StartCm, BaseZCm);
				AddTiledWallRun(TransStart, Dir, OpW, BaseZCm + Op.HeightCm, TransomH, ThickCm, UseMat, false, true);
			}
			CursorCm = FMath::Max(CursorCm, Op.EndCm);
		}
		if (WallLenCm - CursorCm >= 8.0)
		{
			const double SegLen = WallLenCm - CursorCm;
			const FVector SegStart(StartCm.X + Dir.X * CursorCm, StartCm.Y + Dir.Y * CursorCm, BaseZCm);
			if (bIsGlass)
			{
				AddGlassPartitionSegment(SegStart, Dir, SegLen, BaseZCm, WallH, ThickCm);
			}
			else
			{
				AddTiledWallRun(SegStart, Dir, SegLen, BaseZCm, WallH, ThickCm, UseMat, true, true);
			}
		}
	}

	// 2. Spawn framed interior doorways (left/right jambs, lintel, corbelled arched_adobe haunches,
	//    and Track A1-Site sliding sci-fi pocket doors).
	int32 DoorSeqIdx = 0;
	for (const FSpaceCityInteriorDoor& Door : Bldg.InteriorDoors)
	{
		const int32 ThisDoorSeq = DoorSeqIdx++;
		const FVector DoorPosCm = SiteLocalCm(Door.WorldPosM, bIsModularV2);
		const FVector NormalLocal = SiteLocalDirection(Door.WorldNormal, bIsModularV2);
		const FVector TangentLocal = FVector(-NormalLocal.Y, NormalLocal.X, 0.0).GetSafeNormal();
		const double DoorYawDeg = FMath::RadiansToDegrees(FMath::Atan2(TangentLocal.Y, TangentLocal.X));
		const FRotator DoorRot(0.0, DoorYawDeg, 0.0);
		const double HalfW = FMath::Clamp(Door.WidthM * 50.0, 45.0, 220.0);
		const double HeightCm = FMath::Clamp(Door.HeightM * 100.0, 190.0, 320.0);
		const bool bIsArchedAdobe = bIsKharis
			&& (Door.bIsOpenArch
				|| Door.FrameStyle.Contains(TEXT("adobe"), ESearchCase::IgnoreCase)
				|| Door.FrameStyle.Contains(TEXT("arch"), ESearchCase::IgnoreCase));

		const bool bBuiltInPocket = Door.FrameStyle == TEXT("tern_pocket")
			|| (FittedHomes && Door.FrameStyle == TEXT("home_pocket"));
		if (bIsArchedAdobe)
		{
			// Sculpted corbelled desert adobe arch haunches + heavy weathered cedar lintel beam
			AddBoxPiece(DoorPosCm - TangentLocal * HalfW + FVector(0.0, 0.0, 0.5 * HeightCm), DoorRot, FVector(12.0, 26.0, HeightCm), WallSolidMat, false);
			AddBoxPiece(DoorPosCm + TangentLocal * HalfW + FVector(0.0, 0.0, 0.5 * HeightCm), DoorRot, FVector(12.0, 26.0, HeightCm), WallSolidMat, false);
			// Stepped corbel spandrel haunches in both upper corners
			const double HaunchW1 = FMath::Min(24.0, HalfW * 0.34);
			const double HaunchW2 = FMath::Min(14.0, HalfW * 0.22);
			for (const double SideSign : { -1.0, 1.0 })
			{
				AddBoxPiece(
					DoorPosCm + TangentLocal * (SideSign * (HalfW - 0.5 * HaunchW1)) + FVector(0.0, 0.0, HeightCm - 12.0),
					DoorRot,
					FVector(HaunchW1, 26.0, 24.0),
					WallSolidMat,
					false);
				AddBoxPiece(
					DoorPosCm + TangentLocal * (SideSign * (HalfW - HaunchW1 - 0.5 * HaunchW2)) + FVector(0.0, 0.0, HeightCm - 6.0),
					DoorRot,
					FVector(HaunchW2, 26.0, 12.0),
					WallSolidMat,
					false);
			}
			// Heavy weathered cedar lintel beam crowning the adobe arch
			AddBoxPiece(DoorPosCm + FVector(0.0, 0.0, HeightCm + 7.0), DoorRot, FVector(HalfW * 2.0 + 36.0, 30.0, 14.0), FrameMat, false);
		}
		else if (!bBuiltInPocket) // The partition already has brass jambs and a load-bearing lintel.
		{
			// Left & right jambs + top lintel
			AddBoxPiece(DoorPosCm - TangentLocal * HalfW + FVector(0.0, 0.0, 0.5 * HeightCm), DoorRot, FVector(9.0, 22.0, HeightCm), FrameMat, false);
			AddBoxPiece(DoorPosCm + TangentLocal * HalfW + FVector(0.0, 0.0, 0.5 * HeightCm), DoorRot, FVector(9.0, 22.0, HeightCm), FrameMat, false);
			AddBoxPiece(DoorPosCm + FVector(0.0, 0.0, HeightCm + 5.0), DoorRot, FVector(HalfW * 2.0 + 14.0, 24.0, 10.0), FrameMat, false);
		}

		// Replace static ajar leaf with animated sci-fi pocket door for every non-arch interior doorway.
		if (!Door.bIsOpenArch && !Door.LeafState.Equals(TEXT("arch_open"), ESearchCase::IgnoreCase))
		{
			double SingleSlideSign = (Door.SwingSign >= 0.0) ? 1.0 : -1.0;
			double PosPierM = Door.WidthM;
			double NegPierM = Door.WidthM;
			bool bFoundHostPier = false;

			// Compute exact solid pier depth on both sides of the doorway in its host wall so single-leaf
			// pocket doors ALWAYS slide into the wider wall pier (zero corner/exterior wall protrusion!).
			if (!Door.WallId.IsEmpty())
			{
				for (const FSpaceCityInteriorWall& HostWall : Bldg.InteriorWalls)
				{
					if (HostWall.WallId != Door.WallId)
					{
						continue;
					}
					const FSpaceCityInteriorWallDoorway* MatchedDw = nullptr;
					for (const FSpaceCityInteriorWallDoorway& CandidateDw : HostWall.Doorways)
					{
						if (!Door.DoorId.IsEmpty() && CandidateDw.DoorId == Door.DoorId)
						{
							MatchedDw = &CandidateDw;
							break;
						}
					}
					if (!MatchedDw && !HostWall.Doorways.IsEmpty())
					{
						MatchedDw = &HostWall.Doorways[0];
					}
					if (MatchedDw)
					{
						const double LeftPierM = FMath::Max(0.0, (MatchedDw->CenterM - 0.5 * MatchedDw->WidthM) - HostWall.SpanMinM);
						const double RightPierM = FMath::Max(0.0, HostWall.SpanMaxM - (MatchedDw->CenterM + 0.5 * MatchedDw->WidthM));
						const FVector HostStartCm = SiteLocalCm(HostWall.WorldStartM, bIsModularV2);
						const FVector HostEndCm = SiteLocalCm(HostWall.WorldEndM, bIsModularV2);
						const FVector HostDir2D = FVector(HostEndCm.X - HostStartCm.X, HostEndCm.Y - HostStartCm.Y, 0.0).GetSafeNormal();
						const double WallDot = FVector::DotProduct(TangentLocal, HostDir2D);
						PosPierM = (WallDot >= 0.0) ? RightPierM : LeftPierM;
						NegPierM = (WallDot >= 0.0) ? LeftPierM : RightPierM;
						SingleSlideSign = (PosPierM >= NegPierM) ? 1.0 : -1.0;
						bFoundHostPier = true;
					}
					break;
				}
			}

			ESiteDoorStyle DoorStyle = ESiteDoorStyle::SplitLeafPocket;
			if (Door.WidthM > 2.20
				|| Door.FrameStyle.Contains(TEXT("blast"), ESearchCase::IgnoreCase)
				|| Door.FrameStyle.Contains(TEXT("airlock"), ESearchCase::IgnoreCase)
				|| Door.FrameStyle.Contains(TEXT("heavy"), ESearchCase::IgnoreCase))
			{
				DoorStyle = ESiteDoorStyle::HeavyBlastChevron;
			}
			else if (Door.WidthM <= 1.45
				|| (bFoundHostPier && FMath::Min(PosPierM, NegPierM) < 0.50 * Door.WidthM && FMath::Max(PosPierM, NegPierM) >= 0.80 * Door.WidthM))
			{
				DoorStyle = ESiteDoorStyle::SinglePocket;
			}

			if (bBuiltInPocket)
			{
				DoorStyle = ESiteDoorStyle::SinglePocket;
				// The specified pocket is relative to the authored wall tangent.
				// SiteLocalDirection mirrors Y before we rotate the normal.
				if (bIsModularV2) { SingleSlideSign = -SingleSlideSign; }
			}
			const bool bStartLocked = Door.LeafState.Equals(TEXT("locked"), ESearchCase::IgnoreCase);
			const FString DoorRuntimeId = Door.DoorId.IsEmpty()
				? FString::Printf(TEXT("%s_door_%d"), *Bldg.BuildingId, ThisDoorSeq)
				: Door.DoorId;
			SpawnSlidingDoorRuntime(
				DoorRuntimeId,
				BuildingIndex,
				DoorStyle,
				DoorPosCm,
				NormalLocal,
				TangentLocal,
				HalfW * 2.0,
				HeightCm,
				8.5,
				SingleSlideSign,
				bStartLocked,
				DoorLeafMat,
				&Spawned);
		}
	}

	// 3. Spawn real UE StaticMesh furniture props (with zero-fallback-cube policy, guaranteed floor-flush Z,
	//    on-rug lift so cushions/tables sit cleanly above carpets, and Smart-Object slot registration).
	TArray<FBox> FloorRugBoxesLocalM;
	for (const FSpaceCityInteriorArchDetail& Det : Bldg.ArchDetails)
	{
		if (Det.Kind.Equals(TEXT("floor_rug"), ESearchCase::IgnoreCase)
			|| Det.Kind.Equals(TEXT("tile_zone_inlay"), ESearchCase::IgnoreCase))
		{
			const FVector HalfM(Det.SizeM.X * 0.5, Det.SizeM.Y * 0.5, 0.25);
			FloorRugBoxesLocalM.Add(FBox(Det.LocalCenterM - HalfM, Det.LocalCenterM + HalfM));
		}
	}
	EnsureSmartObjectDefinitionsLoaded();
	// A wall fitting is a single authored mesh. Reuse the same no-shadow,
	// streamed component path for the contact pads mounted to a checkout.
	auto AddFitting = [this, &Spawned](const FString& Part, const FTransform& LocalCm)
	{
		FString Path;
		const TCHAR* Prefix = Part.StartsWith(TEXT("kh01_"))
			? TEXT("/Game/Art/Modular/KharisCraft/SM_") : TEXT("/Game/Art/Modular/PublicPlaces/SM_");
		if (!ResolveDirectMeshPath(Prefix + Part, Path)) { return; }
		UStaticMesh* Item = LoadObject<UStaticMesh>(nullptr, *Path);
		if (!Item) { return; }
		auto* Comp = NewObject<UStaticMeshComponent>(this);
		Comp->SetupAttachment(Root);
		Comp->SetMobility(EComponentMobility::Movable);
		Comp->SetStaticMesh(Item);
		Comp->SetRelativeTransform(LocalCm);
		Comp->SetCollisionProfileName(TEXT("NoCollision"));
		Comp->SetCanEverAffectNavigation(false);
		Comp->SetCastShadow(false);
		Comp->bAffectDistanceFieldLighting = false;
		Comp->SetCullDistance(5600.f);
		if (SiteEnamels) { SiteEnamels->Fit(*Comp); }
		if (CraftFinishes) { CraftFinishes->Fit(*Comp); }
		Comp->RegisterComponent();
		StreamedInteriorComponents.Add(Comp);
		Spawned.Add(Comp);
	};
	const FSpaceMedinaCraft::FRoom* Craft = MedinaCraft ? MedinaCraft->Match(Bldg) : nullptr;
	if (Craft)
	{
		for (const auto& Trim : Craft->Fixed)
		{
			AddFitting(Trim.Part, InstanceLocalTransform(BldgLocalToSiteM(Trim.CentreM), Bldg.YawDeg + Trim.Yaw,
				0., 0., FVector(Trim.WidthScale, 1., 1.), bIsModularV2));
		}
	}
	const FName StreamSiteKey = ResolvedSiteKey();
	const FTransform StreamSiteWorldXf = GetActorTransform();
	for (const FSpaceCityInteriorProp& Prop : Bldg.Props)
	{
		const double RawPropScale = FMath::Max(Prop.Scale, 0.01);
		// Furniture modelled into the walk-in mesh only needs its interaction
		// slots. Instantiating a second visual mesh would double the collision.
		const bool bEmbedded = bBakedWalkIn && Prop.Category == TEXT("embedded");
		const FVector PropCalibratedScale = bEmbedded ? FVector(RawPropScale) : ComputeCalibratedPropScale(Prop.PartId, RawPropScale);
		FTransform PropLocalCm = InstanceLocalTransform(Prop.WorldPosM, Prop.YawDeg, 0.0, 0.0, PropCalibratedScale, bIsModularV2);
		UStaticMesh* PropMesh = bEmbedded ? nullptr : ResolveStreamedPropMesh(Prop);
		// Guarantee zero floor sinking for ALL interior props (both calibrated and scale-1.0 meshes whose Min.Z < 0).
		if (PropMesh)
		{
			const double PropMinZCm = SpaceSitePropCalibration::ContactZCm(*PropMesh, SmartObjectRegistry, Prop.PartId);
			FVector AdjustedPropLocCm = PropLocalCm.GetLocation();
			bool bLocChanged = false;
			if (PropMinZCm * PropCalibratedScale.Z < -0.5)
			{
				AdjustedPropLocCm.Z -= PropMinZCm * PropCalibratedScale.Z;
				bLocChanged = true;
			}
			else if (!PropCalibratedScale.Equals(FVector(RawPropScale), 1e-4) && FMath::Abs(PropMinZCm) > 0.5)
			{
				const double BaseContactScale = (RawPropScale > 1.05) ? 1.0 : RawPropScale;
				AdjustedPropLocCm.Z += PropMinZCm * (BaseContactScale - PropCalibratedScale.Z);
				bLocChanged = true;
			}
			// Lift floor-standing props sitting on top of a floor_rug so cushions/table legs rest cleanly on the carpet!
			for (const FBox& RugBoxM : FloorRugBoxesLocalM)
			{
				if (RugBoxM.IsInsideOrOn(Prop.LocalPosM))
				{
					AdjustedPropLocCm.Z += 1.0;
					bLocChanged = true;
					break;
				}
			}
			if (bLocChanged)
			{
				PropLocalCm.SetLocation(AdjustedPropLocCm);
			}
		}
		const bool bSuite = GuestHouses && FSpaceTernHouse::IsFitted(Bldg) && Prop.RoomId.StartsWith(TEXT("salon_"));
		const bool bOffered = !bSuite || Prop.RoomId == TEXT("salon_201") || Prop.RoomId == TEXT("salon_302");
		if (bSmartObjectDefsLoaded && !Prop.PartId.IsEmpty() && bOffered)
		{
			const FTransform PropWorldCm = PropLocalCm * StreamSiteWorldXf;
			if (SmartObjectRegistry.RegisterSitePropInstance(
				StreamSiteKey,
				BuildingIndex,
				Prop.PartId,
				PropWorldCm,
				bIsModularV2,
				bSuite) > 0)
			{
				StreamedSmartObjectBuildings.Add(BuildingIndex);
			}
		}
		if (PropMesh)
		{
			UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this);
			Comp->SetupAttachment(Root);
			Comp->SetMobility(EComponentMobility::Movable);
			Comp->SetStaticMesh(PropMesh);
			Comp->SetRelativeTransform(PropLocalCm);
			Comp->SetCollisionProfileName(TEXT("BlockAll"));
			// Prevent the player capsule from perching on top of low interior furniture (benches, chairs,
			// coffee tables, planters) when standing near them (e.g. #13 +32.3 cm floating foot error).
			const FString PropIdLow = Prop.PartId.ToLower();
			const bool bWalkableStructure = PropIdLow.Contains(TEXT("stair"))
				|| PropIdLow.Contains(TEXT("ramp"))
				|| PropIdLow.Contains(TEXT("floor"))
				|| PropIdLow.Contains(TEXT("deck"))
				|| PropIdLow.Contains(TEXT("platform"))
				|| PropIdLow.Contains(TEXT("elevator"));
			if (!bWalkableStructure)
			{
				Comp->SetWalkableSlopeOverride(FWalkableSlopeOverride(WalkableSlope_Unwalkable, 0.f));
				// Keep dense lobbies & cantinas cleanly navigable so the 68 cm player capsule never wedges
				// at +12 cm between closely spaced benches, chairs, cushions & coffee tables (#13 Meridian
				// reception lobby), while preserving ECC_Visibility blocking for interaction/LOS/bullets.
				const double PropHeightCm = PropMesh->GetBounds().GetBox().GetSize().Z * PropCalibratedScale.Z;
				const bool bLowSeatingOrTable = PropHeightCm <= 135.0
					&& (PropIdLow.Contains(TEXT("bench"))
						|| PropIdLow.Contains(TEXT("chair"))
						|| PropIdLow.Contains(TEXT("stool"))
						|| PropIdLow.Contains(TEXT("sofa"))
						|| PropIdLow.Contains(TEXT("cushion"))
						|| PropIdLow.Contains(TEXT("table"))
						|| PropIdLow.Contains(TEXT("booth"))
						|| PropIdLow.Contains(TEXT("seating"))
						|| PropIdLow.Contains(TEXT("lounge")));
				if (bLowSeatingOrTable)
				{
					Comp->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
				}
			}
			Comp->SetCastShadow(PropMesh->HasValidNaniteData());
			Comp->SetCullDistance(8500.f);
			ApplyStaticMeshWeatheringCustomPrimitiveData(
				Comp,
				BldgInteriorWeather,
				ComputeDeterministicWeatheringSeed(SiteKeyName, PropLocalCm.GetLocation(), BuildingIndex));
			if (SiteEnamels) { SiteEnamels->Fit(*Comp); }
			if (CraftFinishes) { CraftFinishes->Fit(*Comp); }
			Comp->RegisterComponent();
			StreamedInteriorComponents.Add(Comp);
			Spawned.Add(Comp);
			if (bBakedWalkIn && Prop.PartId == TEXT("arch_checkout_pos_counter"))
			{
				AddFitting(bMedina ? TEXT("pp01_till") : TEXT("pp01_harbour_till"), PropLocalCm);
			}
			else if (Craft && Prop.PartId == TEXT("arch_credenza_low"))
			{
				// Inherit the actual corrected top including any floor-rug offset.
				const int32 PropIndex = static_cast<int32>(&Prop - Bldg.Props.GetData());
				if (const FString* OnTop = Craft->Tabletop(PropIndex, Prop.PartId)) { AddFitting(*OnTop, PropLocalCm); }
			}
		}
		else if (!bEmbedded)
		{
			// Hard zero-fallback-cube policy: NEVER replace a missing Tier-3 furniture prop with a primitive Cube!
			UE_LOG(LogTemp, Error, TEXT("[site] MISSING streamed interior prop mesh '%s' in building '%s' — refusing to spawn Cube fallback!"),
				*Prop.PartId, *Bldg.BuildingId);
		}
	}

	// 3B. Spawn 100% of architectural finish & lived-in structural details (arch_details / structural_details):
	//     ceiling cedar/walnut beams, industrial ducts, copper/steel conduit pipes, hanging brass lanterns &
	//     warm pendants, bordered terracotta kilim & wool rugs, tile zone inlays, structural columns/piers,
	//     wall shelves with clutter, framed art, tapestries, glowing UI monitors, neon signs, sconces, and
	//     tabletop clutter — ALL non-colliding (bCollide = false), zero-shadow, 85 m culled!
	TSet<FString> RoomsWithArchLuminaires;
	if (!Bldg.ArchDetails.IsEmpty())
	{
		TMap<FString, const FSpaceCityInteriorRoom*> RoomById;
		RoomById.Reserve(Bldg.Rooms.Num());
		for (const FSpaceCityInteriorRoom& Rm : Bldg.Rooms)
		{
			if (!Rm.RoomId.IsEmpty())
			{
				RoomById.Add(Rm.RoomId, &Rm);
			}
		}

		UMaterialInterface* BrassHardwareMat = ResolveStreamedInteriorMaterial(TEXT("/Game/Materials/PBR/Instances/MI_PBR_CopperBrass.MI_PBR_CopperBrass"));
		UMaterialInterface* SteelHardwareMat = ResolveStreamedInteriorMaterial(TEXT("/Game/Materials/PBR/Instances/MI_PBR_ForgedGunmetal.MI_PBR_ForgedGunmetal"));
		UMaterialInterface* SlateFrameMat = ResolveStreamedInteriorMaterial(TEXT("/Game/Materials/PBR/Instances/MI_PBR_DarkSlateMetal.MI_PBR_DarkSlateMetal"));
		UMaterialInterface* CedarRodMat = ResolveStreamedInteriorMaterial(TEXT("/Game/Materials/PBR/Instances/MI_PBR_WeatheredWood.MI_PBR_WeatheredWood"));
		UMaterialInterface* AmberTrimMat = ResolveStreamedInteriorMaterial(TEXT("/Game/Materials/PBR/Instances/MI_PBR_IndustrialAmber.MI_PBR_IndustrialAmber"));
		UMaterialInterface* MugMat = ResolveStreamedInteriorMaterial(TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmPlaster.MI_PBR_WarmPlaster"));
		UMaterialInterface* BottleGreenMat = ResolveStreamedInteriorMaterial(TEXT("/Game/Materials/PBR/Instances/MI_PBR_OliveArmor.MI_PBR_OliveArmor"));
		UMaterialInterface* SpiceBowlMat = ResolveStreamedInteriorMaterial(TEXT("/Game/Materials/PBR/Instances/MI_PBR_AccentRed.MI_PBR_AccentRed"));
		UMaterialInterface* MedKitMat = ResolveStreamedInteriorMaterial(TEXT("/Game/Materials/PBR/Instances/MI_PBR_SCInt_WallMatteLight.MI_PBR_SCInt_WallMatteLight"));

		for (int32 DetailIdx = 0; DetailIdx < Bldg.ArchDetails.Num(); ++DetailIdx)
		{
			const FSpaceCityInteriorArchDetail& Detail = Bldg.ArchDetails[DetailIdx];
			const FString KindLower = Detail.Kind.ToLower();
			const FString MatKeyLower = Detail.MaterialKey.ToLower();

			const FVector DetailSiteM = BldgLocalToSiteM(Detail.LocalCenterM);
			const FVector CenterCm = SiteLocalCm(DetailSiteM, bIsModularV2);
			const FVector SizeCm(
				FMath::Max(Detail.SizeM.X * 100.0, 2.0),
				FMath::Max(Detail.SizeM.Y * 100.0, 2.0),
				FMath::Max(Detail.SizeM.Z * 100.0, 2.0));

			const double TotalYawRad = FMath::DegreesToRadians(Bldg.YawDeg + Detail.LocalYawDeg);
			const FVector AxisXLocal = SiteLocalDirection(FVector(FMath::Cos(TotalYawRad), FMath::Sin(TotalYawRad), 0.0), bIsModularV2).GetSafeNormal();
			const FVector AxisYLocal = SiteLocalDirection(FVector(-FMath::Sin(TotalYawRad), FMath::Cos(TotalYawRad), 0.0), bIsModularV2).GetSafeNormal();
			const double DetailYawDeg = FMath::RadiansToDegrees(FMath::Atan2(AxisXLocal.Y, AxisXLocal.X));
			const FRotator DetailRot(0.0, DetailYawDeg, 0.0);

			if (bMedina && KindLower == TEXT("medina_mount") && MatKeyLower.StartsWith(TEXT("pp01_")))
			{
				const FString* Panel = Craft ? Craft->Picture(DetailIdx, MatKeyLower) : nullptr;
				AddFitting(Panel ? *Panel : MatKeyLower, FTransform(DetailRot, CenterCm));
				continue;
			}
			// Only these measured pieces carry weight. In particular, never
			// cap the 16-tread stairwell in the two-storey native cantinas.
			if (bMedina && (KindLower == TEXT("medina_floor") || KindLower == TEXT("medina_step")
				|| KindLower == TEXT("medina_soffit") || KindLower == TEXT("medina_parapet")))
			{
				const bool bStone = KindLower == TEXT("medina_floor") || KindLower == TEXT("medina_step");
				AddBoxPiece(CenterCm, DetailRot, SizeCm, bStone ? FloorMat : WallSolidMat, true);
				continue;
			}

			const FSpaceCityInteriorRoom* HostRoom = nullptr;
			if (!Detail.RoomId.IsEmpty())
			{
				if (const FSpaceCityInteriorRoom* const* FoundRoom = RoomById.Find(Detail.RoomId))
				{
					HostRoom = *FoundRoom;
				}
			}
			const double RoomFloorZCm = (HostRoom && HostRoom->LocalBoundsM.IsValid)
				? SiteLocalCm(BldgLocalToSiteM(FVector(Detail.LocalCenterM.X, Detail.LocalCenterM.Y, HostRoom->LocalBoundsM.Min.Z)), bIsModularV2).Z
				: (CenterCm.Z - 0.5 * SizeCm.Z);
			const double RawRoomCeilZCm = (HostRoom && HostRoom->LocalBoundsM.IsValid)
				? SiteLocalCm(BldgLocalToSiteM(FVector(Detail.LocalCenterM.X, Detail.LocalCenterM.Y, HostRoom->LocalBoundsM.Max.Z)), bIsModularV2).Z
				: (CenterCm.Z + 65.0);
			const double* FoundSoffitZ = FloorSoffitBottomZCm.Find(HostRoom ? HostRoom->FloorIndex : Detail.FloorIndex);
			const double RoomCeilZCm = FoundSoffitZ ? FMath::Min(RawRoomCeilZCm, *FoundSoffitZ) : RawRoomCeilZCm;

			const TCHAR* DetailMatPath = SpaceSiteInteriorDetail::ResolveArchDetailMaterialPath(
				Detail.MaterialKey,
				Detail.Kind,
				Detail.bEmissive,
				bIsKharis,
				bIsUnderworld,
				bIsIndustrial);
			UMaterialInterface* DetailMat = ResolveStreamedInteriorMaterial(DetailMatPath);
			if (!DetailMat)
			{
				DetailMat = WallSolidMat;
			}

			if (KindLower == TEXT("hanging_lantern") || KindLower == TEXT("hanging_pendant"))
			{
				if (!Detail.RoomId.IsEmpty())
				{
					RoomsWithArchLuminaires.Add(Detail.RoomId);
				}
				const bool bLantern = (KindLower == TEXT("hanging_lantern")) || bIsKharis || MatKeyLower.Contains(TEXT("lantern"));
				UMaterialInterface* HardwareMat = (bLantern || bIsLuxury || MatKeyLower.Contains(TEXT("brass")))
					? BrassHardwareMat
					: SteelHardwareMat;
				UMaterialInterface* ShadeMat = bLantern ? BrassHardwareMat : (bIsLuxury ? BrassHardwareMat : SlateFrameMat);

				// Prefer real sculpted Blender-exported luminaire StaticMeshes over primitive stacked cylinders!
				const TCHAR* SculptedLumPath = bLantern
					? TEXT("/Game/Art/Modular/ArchInteriorFurniture/SM_arch_hanging_lantern_kharis")
					: TEXT("/Game/Art/Modular/ArchInteriorFurniture/SM_arch_pendant_dome_industrial");
				UStaticMesh* SculptedLumMesh = nullptr;
				FString ResolvedLumObj;
				if (ResolveDirectMeshPath(SculptedLumPath, ResolvedLumObj))
				{
					SculptedLumMesh = LoadObject<UStaticMesh>(nullptr, *ResolvedLumObj);
				}

				const double RodTopZ = FMath::Max(RoomCeilZCm - 8.0, CenterCm.Z + 22.0);
				if (SculptedLumMesh)
				{
					UStaticMeshComponent* LumComp = NewObject<UStaticMeshComponent>(this);
					LumComp->SetupAttachment(Root);
					LumComp->SetMobility(EComponentMobility::Movable);
					LumComp->SetStaticMesh(SculptedLumMesh);
					LumComp->SetRelativeLocation(CenterCm);
					LumComp->SetRelativeRotation(DetailRot);
					LumComp->SetCollisionProfileName(TEXT("NoCollision"));
					LumComp->SetCastShadow(false);
					LumComp->SetCullDistance(8500.f);
					LumComp->RegisterComponent();
					StreamedInteriorComponents.Add(LumComp);
					Spawned.Add(LumComp);

					const double MeshTopZ = CenterCm.Z + SculptedLumMesh->GetBounds().GetBox().Max.Z;
					const double ExtraRodH = RodTopZ - MeshTopZ;
					if (ExtraRodH > 3.0)
					{
						AddDetailCylinder(
							FVector(CenterCm.X, CenterCm.Y, MeshTopZ + 0.5 * ExtraRodH),
							FQuat::Identity,
							FVector(2.2, 2.2, ExtraRodH + 4.0),
							HardwareMat);
					}
				}
				else
				{
					const double RodBottomZ = CenterCm.Z + 14.0;
					const double RodH = FMath::Clamp(RodTopZ - RodBottomZ, 10.0, 140.0);
					AddDetailCylinder(
						FVector(CenterCm.X, CenterCm.Y, RodBottomZ + 0.5 * RodH),
						FQuat::Identity,
						FVector(2.6, 2.6, RodH),
						HardwareMat);
					AddDetailCylinder(
						FVector(CenterCm.X, CenterCm.Y, CenterCm.Z + 10.0),
						FQuat::Identity,
						FVector(bLantern ? 28.0 : 48.0, bLantern ? 28.0 : 48.0, bLantern ? 9.0 : 12.0),
						ShadeMat);
					AddDetailCylinder(
						FVector(CenterCm.X, CenterCm.Y, CenterCm.Z - 4.0),
						FQuat::Identity,
						FVector(bLantern ? 20.0 : 18.0, bLantern ? 20.0 : 18.0, bLantern ? 24.0 : 14.0),
						DetailMat);
					if (bLantern)
					{
						AddDetailCylinder(
							FVector(CenterCm.X, CenterCm.Y, CenterCm.Z - 18.0),
							FQuat::Identity,
							FVector(22.0, 22.0, 4.5),
							BrassHardwareMat);
					}
				}
			}
			else if (KindLower == TEXT("ceiling_conduit_pipe") || KindLower == TEXT("ceiling_pipe_duct"))
			{
				const bool bAlongX = SizeCm.X >= SizeCm.Y;
				const double PipeLenCm = FMath::Max(SizeCm.X, SizeCm.Y);
				const double PipeDiamCm = FMath::Clamp(FMath::Min(FMath::Min(SizeCm.X, SizeCm.Y), SizeCm.Z), 8.0, 28.0);
				const FVector PipeDir = bAlongX ? AxisXLocal : AxisYLocal;
				const FQuat PipeQuat = FRotationMatrix::MakeFromZ(PipeDir).ToQuat();
				const double FlushZCm = (HostRoom && HostRoom->LocalBoundsM.IsValid)
					? FMath::Min(CenterCm.Z + 12.0, RoomCeilZCm - 0.5 * PipeDiamCm + 2.0)
					: (CenterCm.Z + 12.0);
				AddDetailCylinder(
					FVector(CenterCm.X, CenterCm.Y, FlushZCm),
					PipeQuat,
					FVector(PipeDiamCm, PipeDiamCm, PipeLenCm),
					DetailMat);
			}
			else if (KindLower == TEXT("ceiling_vault_beam") || KindLower == TEXT("ceiling_coffer_beam"))
			{
				// Anchor ceiling cedar vault beams & walnut coffer beams flush into the UE ceiling soffit (zero air gap).
				const double FlushZCm = (HostRoom && HostRoom->LocalBoundsM.IsValid)
					? (RoomCeilZCm - 0.5 * SizeCm.Z + 2.0)
					: (CenterCm.Z + 12.0);
				AddDetailBox(FVector(CenterCm.X, CenterCm.Y, FlushZCm), DetailRot, SizeCm, DetailMat);
			}
			else if (KindLower == TEXT("ceiling_light_cove") || KindLower == TEXT("strip_light") || KindLower == TEXT("neon_tube"))
			{
				if (!Detail.RoomId.IsEmpty())
				{
					RoomsWithArchLuminaires.Add(Detail.RoomId);
				}
				const double CoveHCm = FMath::Clamp(SizeCm.Z, 5.5, 11.0);
				// Mount cleanly below the actual ceiling soffit (accounting for 20 cm Lumen inter-floor slabs) so fluorescent bars always show!
				const double FlushZCm = (HostRoom && HostRoom->LocalBoundsM.IsValid)
					? (RoomCeilZCm - 4.0 - 0.5 * CoveHCm)
					: (CenterCm.Z + 8.0);
				const double CoveXCm = FMath::Max(SizeCm.X, 18.0);
				const double CoveYCm = FMath::Max(SizeCm.Y, 18.0);
				// Slim dark housing + crisp glowing linear diffuser bar underneath
				AddDetailBox(
					FVector(CenterCm.X, CenterCm.Y, FlushZCm + 3.0),
					DetailRot,
					FVector(CoveXCm + 10.0, CoveYCm + 8.0, 4.5),
					FrameMat);
				AddDetailBox(
					FVector(CenterCm.X, CenterCm.Y, FlushZCm - 1.5),
					DetailRot,
					FVector(CoveXCm, CoveYCm, CoveHCm),
					DetailMat);
			}
			else if (KindLower == TEXT("task_pool_sconce"))
			{
				// Dark metal wall sconce bracket + warm glowing amber diffuser
				AddDetailBox(
					CenterCm,
					DetailRot,
					FVector(FMath::Max(14.0, SizeCm.X), FMath::Max(14.0, SizeCm.Y), FMath::Max(24.0, SizeCm.Z)),
					SteelHardwareMat);
				AddDetailBox(
					CenterCm - FVector(0.0, 0.0, 4.0),
					DetailRot,
					FVector(FMath::Max(10.0, SizeCm.X * 0.82), FMath::Max(10.0, SizeCm.Y * 0.82), 16.0),
					DetailMat);
			}
			else if (KindLower == TEXT("floor_rug") || KindLower == TEXT("tile_zone_inlay"))
			{
				// Crisp 0.8cm thin woven carpet flush on RoomFloorZCm (never thick enough to sink cushions!)
				const double RugThickCm = 0.8;
				const double RugZCm = (HostRoom && HostRoom->LocalBoundsM.IsValid)
					? (RoomFloorZCm + 0.5 * RugThickCm + 0.15)
					: (CenterCm.Z + 0.4);
				const bool bBorderedRug = (MatKeyLower == TEXT("terracotta_kilim_rug") || MatKeyLower == TEXT("emerald_gold_rug"));
				if (bBorderedRug && SizeCm.X >= 80.0 && SizeCm.Y >= 80.0)
				{
					UMaterialInterface* BorderMat = (MatKeyLower == TEXT("terracotta_kilim_rug")) ? FrameMat : BrassHardwareMat;
					AddDetailBox(FVector(CenterCm.X, CenterCm.Y, RugZCm - 0.05), DetailRot, FVector(SizeCm.X, SizeCm.Y, 0.7), BorderMat);
					AddDetailBox(
						FVector(CenterCm.X, CenterCm.Y, RugZCm + 0.10),
						DetailRot,
						FVector(SizeCm.X - 18.0, SizeCm.Y - 18.0, RugThickCm),
						DetailMat);
				}
				else
				{
					AddDetailBox(FVector(CenterCm.X, CenterCm.Y, RugZCm), DetailRot, FVector(SizeCm.X, SizeCm.Y, RugThickCm), DetailMat);
				}
			}
			else if (KindLower == TEXT("wall_shelf"))
			{
				const double BoardHCm = FMath::Max(4.5, SizeCm.Z);
				AddDetailBox(CenterCm, DetailRot, FVector(SizeCm.X, SizeCm.Y, BoardHCm), DetailMat);
				const bool bAlongX = SizeCm.X >= SizeCm.Y;
				const double SpanCm = FMath::Max(SizeCm.X, SizeCm.Y);
				const double DepthCm = FMath::Min(SizeCm.X, SizeCm.Y);
				const FVector SpanAxis = bAlongX ? AxisXLocal : AxisYLocal;
				// Twin slim steel brackets under shelf
				const FVector BracketSize = bAlongX
					? FVector(4.0, FMath::Max(12.0, DepthCm * 0.85), 14.0)
					: FVector(FMath::Max(12.0, DepthCm * 0.85), 4.0, 14.0);
				AddDetailBox(CenterCm - SpanAxis * (0.36 * SpanCm) - FVector(0.0, 0.0, 9.0), DetailRot, BracketSize, SteelHardwareMat);
				AddDetailBox(CenterCm + SpanAxis * (0.36 * SpanCm) - FVector(0.0, 0.0, 9.0), DetailRot, BracketSize, SteelHardwareMat);
				// Small varied lived-in shelf clutter perched on top of shelf board
				UMaterialInterface* ClutterPalette[4] = {
					AmberTrimMat,
					MugMat,
					BottleGreenMat,
					bIsKharis ? SpiceBowlMat : MedKitMat
				};
				const int32 NumItems = FMath::Clamp(FMath::FloorToInt32(SpanCm / 36.0), 2, 4);
				for (int32 ItemIdx = 0; ItemIdx < NumItems; ++ItemIdx)
				{
					const double Frac = ((static_cast<double>(ItemIdx) + 0.5) / static_cast<double>(NumItems)) - 0.5;
					const double AlongOff = Frac * FMath::Max(20.0, SpanCm - 24.0);
					const double ItemHCm = 14.0 + static_cast<double>((DetailIdx + ItemIdx * 5) % 4) * 3.5;
					const double ItemWCm = 8.5 + static_cast<double>((DetailIdx + ItemIdx * 3) % 3) * 2.5;
					UMaterialInterface* ItemMat = ClutterPalette[(DetailIdx + ItemIdx) % 4];
					const FVector ItemBase = CenterCm + SpanAxis * AlongOff + FVector(0.0, 0.0, 0.5 * BoardHCm + 0.5 * ItemHCm);
					if (((DetailIdx + ItemIdx) % 2) == 0)
					{
						AddDetailCylinder(ItemBase, FQuat::Identity, FVector(ItemWCm, ItemWCm, ItemHCm), ItemMat);
					}
					else
					{
						const FVector BookSize = bAlongX
							? FVector(ItemWCm, FMath::Min(DepthCm * 0.72, 15.0), ItemHCm)
							: FVector(FMath::Min(DepthCm * 0.72, 15.0), ItemWCm, ItemHCm);
						AddDetailBox(ItemBase, DetailRot, BookSize, ItemMat);
					}
				}
			}
			else if (KindLower == TEXT("wall_tapestry"))
			{
				// Woven desert tapestry cloth + cedar top hanging rod
				AddDetailBox(CenterCm, DetailRot, SizeCm, DetailMat);
				const FVector RodSize(
					(SizeCm.X >= SizeCm.Y) ? (SizeCm.X + 14.0) : (SizeCm.X + 4.0),
					(SizeCm.Y > SizeCm.X) ? (SizeCm.Y + 14.0) : (SizeCm.Y + 4.0),
					5.5);
				AddDetailBox(CenterCm + FVector(0.0, 0.0, 0.5 * SizeCm.Z + 3.0), DetailRot, RodSize, CedarRodMat);
			}
			else if (KindLower == TEXT("framed_artwork") || KindLower == TEXT("wall_monitor")
				|| KindLower == TEXT("wall_poster") || KindLower == TEXT("wall_neon_sign"))
			{
				UMaterialInterface* OuterFrameMat = (bIsLuxury || (KindLower == TEXT("framed_artwork") && bIsKharis))
					? BrassHardwareMat
					: SlateFrameMat;
				AddDetailBox(CenterCm, DetailRot, SizeCm, OuterFrameMat);
				// Slightly proud inset canvas / glowing UI monitor / emissive neon face
				const FVector FaceSize(
					(SizeCm.X >= SizeCm.Y) ? FMath::Max(8.0, SizeCm.X - 10.0) : (SizeCm.X + 2.0),
					(SizeCm.Y > SizeCm.X) ? FMath::Max(8.0, SizeCm.Y - 10.0) : (SizeCm.Y + 2.0),
					FMath::Max(8.0, SizeCm.Z - 10.0));
				AddDetailBox(CenterCm, DetailRot, FaceSize, DetailMat);
			}
			else if (KindLower == TEXT("tabletop_clutter"))
			{
				// Lived-in tabletop ensemble (tray + ceramic mug/spice bowl + bottle/datapad)
				UMaterialInterface* TrayMat = (bIsKharis || bIsLuxury) ? BrassHardwareMat : SteelHardwareMat;
				AddDetailBox(CenterCm + FVector(0.0, 0.0, 1.2), DetailRot, FVector(34.0, 22.0, 2.2), TrayMat);
				AddDetailCylinder(
					CenterCm - AxisXLocal * 8.5 - AxisYLocal * 3.5 + FVector(0.0, 0.0, 6.5),
					FQuat::Identity,
					FVector(8.0, 8.0, 9.5),
					bIsKharis ? SpiceBowlMat : MugMat);
				if (MatKeyLower == TEXT("clutter_datapad_screen"))
				{
					AddDetailBox(
						CenterCm + AxisXLocal * 6.0 + AxisYLocal * 3.0 + FVector(0.0, 0.0, 3.4),
						FRotator(0.0, DetailYawDeg + 18.0, 0.0),
						FVector(18.0, 12.0, 2.0),
						DetailMat);
				}
				else
				{
					AddDetailCylinder(
						CenterCm + AxisXLocal * 7.5 + AxisYLocal * 2.5 + FVector(0.0, 0.0, 11.5),
						FQuat::Identity,
						FVector(7.5, 7.5, 19.0),
						DetailMat);
				}
			}
			else if (KindLower == TEXT("structural_column"))
			{
				// Full-height architectural column/pilaster + plinth & capital trim collars
				AddDetailBox(CenterCm, DetailRot, SizeCm, DetailMat);
				const FVector CollarSize(SizeCm.X + 7.0, SizeCm.Y + 7.0, 14.0);
				AddDetailBox(CenterCm - FVector(0.0, 0.0, 0.5 * SizeCm.Z - 7.0), DetailRot, CollarSize, FrameMat);
				AddDetailBox(CenterCm + FVector(0.0, 0.0, 0.5 * SizeCm.Z - 7.0), DetailRot, CollarSize, FrameMat);
			}
			else
			{
				// Forward-compatible architectural finish pieces (baseboard_trim, wall_wainscot, clerestory_window, recessed_arch)
				AddDetailBox(CenterCm, DetailRot, SizeCm, DetailMat);
			}
		}
	}

	// 4. Spawn warm calibrated ceiling luminaires centered in every major walkable room
	//    (up to 18 rooms/building, Floor 0 & 1 prioritized, zero shadows, calibrated with LampScale to UE 5.8 daytime exposure!).
	TArray<int32> RoomOrder;
	if (KharisSouk && FSpaceKharisSouk::Fitted(Bldg))
	{
		const int32 First = Spawned.Num();
		FSpaceKharisSouk::Stream(*this, Bldg, LampScale, Spawned);
		for (int32 I = First; I < Spawned.Num(); ++I) { StreamedInteriorComponents.Add(Spawned[I].Get()); }
	}
	else if (WaterGuild && FSpaceRainHouse::Fitted(Bldg))
	{
		const int32 First=Spawned.Num();
		WaterGuild->Stream(*this,Bldg,LampScale,Spawned);
		for (int32 I=First;I<Spawned.Num();++I) { StreamedInteriorComponents.Add(Spawned[I].Get()); }
	}
	else if (FittedHomes && FSpaceMeridianHomes::Fitted(Bldg))
	{
		const int32 First=Spawned.Num();
		FSpaceMeridianHomes::Stream(*this,Bldg,LampScale,Spawned);
		for (int32 I=First;I<Spawned.Num();++I) { StreamedInteriorComponents.Add(Spawned[I].Get()); }
	}
	else if (ArcadeShops && FSpaceArcades::Fitted(Bldg))
	{
		const int32 First=Spawned.Num();
		ArcadeShops->Stream(*this,Bldg,LampScale,Spawned);
		for (int32 I=First;I<Spawned.Num();++I) { StreamedInteriorComponents.Add(Spawned[I].Get()); }
	}
	else if (GuestHouses && FSpaceTernHouse::IsFitted(Bldg))
	{
		const int32 First = Spawned.Num();
		GuestHouses->Stream(*this,Bldg,LampScale,Spawned);
		for (int32 I=First; I<Spawned.Num(); ++I) { StreamedInteriorComponents.Add(Spawned[I].Get()); }
	}
	else
	{
		RoomOrder.Reserve(Bldg.Rooms.Num());
		for (int32 i = 0; i < Bldg.Rooms.Num(); ++i) { RoomOrder.Add(i); }
	}
	RoomOrder.Sort([&](int32 A, int32 B)
	{
		if (Bldg.Rooms[A].FloorIndex != Bldg.Rooms[B].FloorIndex)
		{
			return Bldg.Rooms[A].FloorIndex < Bldg.Rooms[B].FloorIndex;
		}
		const FVector SA = Bldg.Rooms[A].LocalBoundsM.GetSize();
		const FVector SB = Bldg.Rooms[B].LocalBoundsM.GetSize();
		return (SA.X * SA.Y) > (SB.X * SB.Y);
	});
	const bool bBastion=Bldg.ShellPartId==TEXT("kwg_wall_corner_bastion_16m")
		&& CityInteriorManifest.CityId==TEXT("mos_karran_medina_v1");
	const bool bLocalRoomLights = SpaceSiteRoomLights::Enabled(SiteKeyName);
	const double RoomLightScale = bLocalRoomLights ? SpaceSiteRoomLights::Quality() : 1.;
	int32 SpawnedLights = 0;
	for (const int32 RmIdx : RoomOrder)
	{
		const FSpaceCityInteriorRoom& Rm = Bldg.Rooms[RmIdx];
		if (SpawnedLights >= 18 || !Rm.LocalBoundsM.IsValid || Rm.Role == TEXT("elevator_shaft"))
		{
			continue;
		}
		const FVector RmSize = Rm.LocalBoundsM.GetSize();
		if (RmSize.X * RmSize.Y < 3.5)
		{
			continue;
		}
		++SpawnedLights;
		const FVector RmCenter = Rm.LocalBoundsM.GetCenter();
		auto FitRoomLight = [&](ULocalLightComponent* Lamp)
		{
			if (!bLocalRoomLights) { return; }
			const FVector RoomCm = SiteLocalCm(BldgLocalToSiteM(RmCenter), bIsModularV2);
			const FVector Offset = BldgBoxRot.UnrotateVector(Lamp->GetRelativeLocation()-RoomCm);
			const FVector FarCorner = RmSize*50. + Offset.GetAbs();
			const auto Limit = SpaceRoomLights::ForRoom(FarCorner.Size(),Lamp->AttenuationRadius,Lamp->CastShadows,
				{Lamp->MaxDrawDistance,Lamp->MaxDistanceFadeRange},RoomLightScale);
			Lamp->MaxDrawDistance = static_cast<float>(Limit.End);
			Lamp->MaxDistanceFadeRange = static_cast<float>(Limit.Fade);
			Lamp->SetAffectTranslucentLighting(false);
			Lamp->SetVolumetricScatteringIntensity(0.f);
		};
		const double* FoundRoomSoffitZ = FloorSoffitBottomZCm.Find(Rm.FloorIndex);
		const double RawCeilZCm = SiteLocalCm(BldgLocalToSiteM(FVector(RmCenter.X, RmCenter.Y, Rm.LocalBoundsM.Max.Z)), bIsModularV2).Z;
		const double SoffitZCm = FoundRoomSoffitZ ? FMath::Min(RawCeilZCm, *FoundRoomSoffitZ) : RawCeilZCm;
		// Only spawn the generic fallback ceiling light strip when this room doesn't already have
		// explicit sculpted hanging lanterns/pendants or linear ceiling light coves in ArchDetails.
		if (!bBakedWalkIn && !RoomsWithArchLuminaires.Contains(Rm.RoomId))
		{
			FVector FixtureCm = SiteLocalCm(BldgLocalToSiteM(FVector(RmCenter.X, RmCenter.Y, Rm.LocalBoundsM.Max.Z)), bIsModularV2);
			FixtureCm.Z = SoffitZCm - 5.0;
			const double StripLenCm = FMath::Clamp(FMath::Max(RmSize.X, RmSize.Y) * 32.0, 90.0, 220.0);
			AddBoxPiece(FixtureCm, BldgBoxRot, FVector(StripLenCm + 12.0, 34.0, 7.0), FrameMat, false);
			if (LightEmissiveMat)
			{
				AddBoxPiece(FixtureCm - FVector(0.0, 0.0, 3.0), BldgBoxRot, FVector(StripLenCm, 22.0, 4.0), LightEmissiveMat, false);
			}
		}

		// The room report supplies colour and rated flux. Low ceilings
		// and food or clinical counters use a lower operating level.
		const FString RmIdLower = Rm.RoomId.ToLower();
		const FString RmRoleLower = Rm.Role.ToLower();
		const bool bIsShopOrCellar = RmIdLower.Contains(TEXT("cellar")) || RmIdLower.Contains(TEXT("workshop"))
			|| RmRoleLower.Contains(TEXT("workshop")) || RmRoleLower.Contains(TEXT("storage"))
			|| RmRoleLower.Contains(TEXT("garage"));
		FLinearColor PrimaryLightColor = bIsKharis
			? FLinearColor(1.0f, 0.74f, 0.38f)
			: (bIsUnderworld
				? (bIsShopOrCellar ? FLinearColor(0.92f, 0.96f, 1.0f) : FLinearColor(1.0f, 0.86f, 0.68f))
				: FLinearColor(1.0f, 0.93f, 0.82f));
		if (Rm.bHasLighting)
		{
			const float MaxC = FMath::Max3(Rm.LightColorRgb.R, Rm.LightColorRgb.G, Rm.LightColorRgb.B);
			if (MaxC > 0.05f)
			{
				PrimaryLightColor = Rm.LightColorRgb;
			}
		}

		// The Wall Walk houses use small adjacent rooms and open terraces.
		// A 15 klm floor on every room overexposes the woven shop and casts
		// six overlapping point shadows through its timber openings.
		const bool bWallArcade = bMedina && Bldg.ShellPartId.StartsWith(TEXT("ww01_"));
		const bool bOpenDeck = bWallArcade && (Rm.FloorIndex == 2 || RmRoleLower == TEXT("balcony"));
		float PrimaryBaseLumens = bIsUnderworld ? 36000.f : (bIsKharis ? 16000.f : 32000.f);
		if (Rm.bHasLighting && Rm.LightLumens > 100.0)
		{
			if (bWallArcade)
			{
				const double Scale = bOpenDeck ? 5.55 : Rm.FloorIndex == 0 ? 1.31 : 1.91;
				PrimaryBaseLumens = static_cast<float>(FMath::Clamp(Rm.LightLumens * Scale, 2600., 8700.));
			}
			else if (bIsKharis)
			{
				PrimaryBaseLumens = static_cast<float>(FMath::Clamp(Rm.LightLumens * 2.1, 15000.0, 22000.0));
			}
			else if (bIsUnderworld || bIsIndustrial)
			{
				PrimaryBaseLumens = static_cast<float>(FMath::Clamp(Rm.LightLumens * 6.4, 34000.0, 44000.0));
			}
			else
			{
				PrimaryBaseLumens = static_cast<float>(FMath::Clamp(Rm.LightLumens * 5.0, 28000.0, 40000.0));
			}
		}

		const float RoomRadiusCm = static_cast<float>(FMath::Clamp(FMath::Max(RmSize.X, RmSize.Y) * 145.0, 900.0, 2000.0));
		if (bIsKharis)
		{
			// Kharis domed rooms: warm 2400K hanging brass lantern PointLight at hanging lantern height.
			const bool bRoofTable = bOpenDeck && (RmRoleLower == TEXT("tea_room") || RmRoleLower == TEXT("diner"));
			const FVector LightSiteM = BldgLocalToSiteM(bRoofTable
				? FVector(-.114, 4.829, Rm.LocalBoundsM.Min.Z + 2.24)
				: FVector(RmCenter.X, RmCenter.Y, Rm.LocalBoundsM.Max.Z - 0.85));
			FVector LightLocCm = SiteLocalCm(LightSiteM, bIsModularV2);
			LightLocCm.Z = FMath::Min(LightLocCm.Z, SoffitZCm - 45.0);
			UPointLightComponent* Light = NewObject<UPointLightComponent>(this);
			Light->SetupAttachment(Root);
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetRelativeLocation(LightLocCm);
			Light->SetIntensityUnits(ELightUnits::Lumens);
			Light->SetIntensity(PrimaryBaseLumens * LampScale);
			Light->SetLightColor(PrimaryLightColor);
			float RadiusCm = bWallArcade ? (bOpenDeck ? 439.f : 637.f) : RoomRadiusCm;
			const bool bCourt = bMedina && Bldg.ShellPartId == TEXT("fs_wall_arch_door_4m");
			if (bCourt)
			{
				// In a typically streamed group of ten small houses, the old
				// 11 m spheres crossed several neighbours. Keep each shadowed
				// lantern beyond its farthest floor corner, including the loft.
				const double Drop = LightLocCm.Z - SiteLocalCm(BldgLocalToSiteM(Rm.LocalBoundsM.Min), bIsModularV2).Z;
				const double Reach = FVector(RmSize.X*50., RmSize.Y*50., Drop).Size();
				RadiusCm = static_cast<float>(FMath::Clamp(1.35*Reach, 505., 1200.));
			}
			Light->SetAttenuationRadius(RadiusCm);
			Light->SetSourceRadius(bWallArcade ? 47.f : 34.f);
			Light->SetCastShadows(bWallArcade ? !bOpenDeck && RmRoleLower != TEXT("foyer") : SpawnedLights <= 6);
			Light->MaxDrawDistance = bCourt ? 2900.f : 9000.f;
			if (bCourt) { Light->MaxDistanceFadeRange = 700.f; }
			FitRoomLight(Light);
			if (bBastion)
			{
				BastionLamps.Add({Light,BuildingIndex,BldgLocalToSiteM(Rm.LocalBoundsM.Min).Z,
					BldgLocalToSiteM(Rm.LocalBoundsM.Max).Z});
			}
			Light->RegisterComponent();
			StreamedInteriorComponents.Add(Light);
			Spawned.Add(Light);
		}
		else
		{
			// Meridian linear/office/luxury/underworld ceiling bays: downward RectLightComponent area bay
			// mounted cleanly below the ceiling soffit (local +X pointing straight down -Z, broad 88 deg barn door)
			// for soft realistic area shadows, zero ceiling hotspot glare, and crisp Cycles-matched illumination!
			FVector RectLocCm = SiteLocalCm(BldgLocalToSiteM(FVector(RmCenter.X, RmCenter.Y, Rm.LocalBoundsM.Max.Z)), bIsModularV2);
			RectLocCm.Z = SoffitZCm - 18.0;
			URectLightComponent* RectLight = NewObject<URectLightComponent>(this);
			RectLight->SetupAttachment(Root);
			RectLight->SetMobility(EComponentMobility::Movable);
			RectLight->SetRelativeLocation(RectLocCm);
			RectLight->SetRelativeRotation(FRotator(-90.0, BldgBoxYawDeg, 0.0));
			RectLight->SetIntensityUnits(ELightUnits::Lumens);
			const bool bQuay = SiteKeyName == TEXT("meridian_next_v2");
			const bool bServiceBay = RmRoleLower == TEXT("clinic") || RmRoleLower == TEXT("bakery") ||
				RmRoleLower == TEXT("noodles") || RmRoleLower == TEXT("diner") || RmRoleLower == TEXT("cantina");
			const double BayHeight = (RectLocCm.Z - SiteLocalCm(BldgLocalToSiteM(Rm.LocalBoundsM.Min), bIsModularV2).Z) * .01;
			const double RatedLm = PrimaryBaseLumens * LampScale;
			const double Flux = bQuay ? SpaceDaylight::CeilingFlux(RatedLm, BayHeight,
				RmSize.X * RmSize.Y, Rm.bHasTaskLighting, bServiceBay) : RatedLm;
			RectLight->SetIntensity(static_cast<float>(Flux));
			RectLight->SetLightColor(PrimaryLightColor);
			RectLight->SetSourceWidth(static_cast<float>(FMath::Clamp(RmSize.Y * 42.0, 55.0, 170.0)));
			RectLight->SetSourceHeight(static_cast<float>(FMath::Clamp(RmSize.X * 42.0, 80.0, 230.0)));
			RectLight->SetBarnDoorAngle(88.f);
			RectLight->SetBarnDoorLength(10.f);
			RectLight->SetAttenuationRadius(RoomRadiusCm);
			RectLight->SetCastShadows(SpawnedLights <= 6);
			RectLight->MaxDrawDistance = 9000.f;
			FitRoomLight(RectLight);
			RectLight->RegisterComponent();
			StreamedInteriorComponents.Add(RectLight);
			Spawned.Add(RectLight);
		}

		const bool bSpawnTaskLight = ((Rm.bHasTaskLighting && Rm.LightTaskLumens > 100.0) || bIsUnderworld) && SpawnedLights <= 8;
		if (bSpawnTaskLight)
		{
			// Localized warm 2600K-2700K tungsten/sodium task accent pool for noir warm/cool contrast on counters & benches.
			const FVector TaskSiteM = BldgLocalToSiteM(FVector(
				RmCenter.X + RmSize.X * 0.24,
				RmCenter.Y - RmSize.Y * 0.22,
				Rm.LocalBoundsM.Min.Z + FMath::Min(2.25, RmSize.Z * 0.68)));
			UPointLightComponent* TaskLight = NewObject<UPointLightComponent>(this);
			TaskLight->SetupAttachment(Root);
			TaskLight->SetMobility(EComponentMobility::Movable);
			TaskLight->SetRelativeLocation(SiteLocalCm(TaskSiteM, bIsModularV2));
			TaskLight->SetIntensityUnits(ELightUnits::Lumens);
			const float TaskBaseLumens = (Rm.bHasTaskLighting && Rm.LightTaskLumens > 100.0)
				? static_cast<float>(FMath::Clamp(Rm.LightTaskLumens * 4.7, 13000.0, 18000.0))
				: 14000.f;
			const bool bTaskBay = SiteKeyName == TEXT("meridian_next_v2");
			TaskLight->SetIntensity(bTaskBay ? FMath::Clamp(TaskBaseLumens*.34f, 2200.f, 5100.f) : TaskBaseLumens * LampScale);
			const FLinearColor TaskColor = (Rm.bHasTaskLighting && FMath::Max3(Rm.LightTaskRgb.R, Rm.LightTaskRgb.G, Rm.LightTaskRgb.B) > 0.05f)
				? Rm.LightTaskRgb
				: FLinearColor(1.0f, 0.70f, 0.34f);
			TaskLight->SetLightColor(TaskColor);
			TaskLight->SetAttenuationRadius(1100.f);
			TaskLight->SetSourceRadius(26.f);
			TaskLight->SetCastShadows(SpawnedLights <= 4);
			TaskLight->MaxDrawDistance = 7500.f;
			FitRoomLight(TaskLight);
			TaskLight->RegisterComponent();
			StreamedInteriorComponents.Add(TaskLight);
			Spawned.Add(TaskLight);
		}
	}

	if (!Spawned.IsEmpty())
	{
		StreamedInteriorByBuilding.Add(BuildingIndex, MoveTemp(Spawned));
		PopulateStreamedBuildingOccupants(BuildingIndex);
	}
}

void ASpaceSite::RestoreSuppressedExteriorPieces()
{
	if (!SuppressedExteriorPieceIndices.IsEmpty())
	{
		TSet<UHierarchicalInstancedStaticMeshComponent*> DirtyHisms;
		for (const int32 PieceIdx : SuppressedExteriorPieceIndices)
		{
			if (!PlacedModularPieces.IsValidIndex(PieceIdx))
			{
				continue;
			}
			const FPlacedModularPiece& Piece = PlacedModularPieces[PieceIdx];
			UHierarchicalInstancedStaticMeshComponent* Hism = Piece.HismComp.Get();
			if (Hism && Piece.InstanceIndex >= 0 && Piece.InstanceIndex < Hism->GetInstanceCount())
			{
				Hism->UpdateInstanceTransform(
					Piece.InstanceIndex,
					Piece.OriginalInstanceTransform,
					/*bWorldSpace=*/false,
					/*bMarkRenderStateDirty=*/false,
					/*bTeleport=*/true);
				DirtyHisms.Add(Hism);
			}
		}
		for (UHierarchicalInstancedStaticMeshComponent* Hism : DirtyHisms)
		{
			Hism->MarkRenderStateDirty();
		}
		SuppressedExteriorPieceIndices.Reset();
	}

	if (!SuppressedNeighborBuildings.IsEmpty())
	{
		for (const int32 NeighborIdx : SuppressedNeighborBuildings)
		{
			if (TArray<TWeakObjectPtr<USceneComponent>>* Comps = StreamedInteriorByBuilding.Find(NeighborIdx))
			{
				for (const TWeakObjectPtr<USceneComponent>& CompWeak : *Comps)
				{
					if (USceneComponent* Comp = CompWeak.Get())
					{
						Comp->SetVisibility(true, true);
					}
				}
			}
		}
		SuppressedNeighborBuildings.Reset();
	}
}

void ASpaceSite::UpdateInteriorExteriorOcclusion(const FVector& ViewerSiteM)
{
	int32 NewOccupiedIdx = INDEX_NONE;
	double BestDistSqM = TNumericLimits<double>::Max();

	for (const TPair<int32, TArray<TWeakObjectPtr<USceneComponent>>>& ActivePair : StreamedInteriorByBuilding)
	{
		const int32 CandBldgIdx = ActivePair.Key;
		if (!CityInteriorManifest.Buildings.IsValidIndex(CandBldgIdx))
		{
			continue;
		}
		const FSpaceCityBuildingInterior& CandBldg = CityInteriorManifest.Buildings[CandBldgIdx];
		if (CandBldg.Rooms.IsEmpty())
		{
			continue;
		}
		const FVector CandOriginM = CandBldg.BuildingLocalToSiteM(FVector::ZeroVector);
		const double CandYawRad = FMath::DegreesToRadians(CandBldg.YawDeg);
		const double CandCos = FMath::Cos(CandYawRad);
		const double CandSin = FMath::Sin(CandYawRad);
		const double Vdx = ViewerSiteM.X - CandOriginM.X;
		const double Vdy = ViewerSiteM.Y - CandOriginM.Y;
		const FVector ViewerLocalM(
			Vdx * CandCos + Vdy * CandSin,
			-Vdx * CandSin + Vdy * CandCos,
			ViewerSiteM.Z - CandOriginM.Z);

		for (const FSpaceCityInteriorRoom& Rm : CandBldg.Rooms)
		{
			if (!Rm.LocalBoundsM.IsValid)
			{
				continue;
			}
			const FBox PaddedRm = Rm.LocalBoundsM.ExpandBy(FVector(0.35, 0.35, 0.25));
			if (PaddedRm.IsInsideOrOn(ViewerLocalM))
			{
				const double DistSqM = FVector::DistSquared(ViewerLocalM, Rm.LocalBoundsM.GetCenter());
				if (DistSqM < BestDistSqM)
				{
					BestDistSqM = DistSqM;
					NewOccupiedIdx = CandBldgIdx;
				}
			}
		}
	}

	if (NewOccupiedIdx == OccupiedInteriorBuildingIdx)
	{
		return;
	}

	RestoreSuppressedExteriorPieces();
	OccupiedInteriorBuildingIdx = NewOccupiedIdx;

	// The surveyed shells retain the physical site walls and supporting
	// ground. Track occupancy for exposure and audio without hiding either.
	if (SiteKeyName == TEXT("meridian_next_v2")
		|| NewOccupiedIdx == INDEX_NONE || !CityInteriorManifest.Buildings.IsValidIndex(NewOccupiedIdx)
		|| SpaceSiteMedina::UsesExistingWalls(CityInteriorManifest, CityInteriorManifest.Buildings[NewOccupiedIdx]))
	{
		return;
	}

	const FSpaceCityBuildingInterior& OccBldg = CityInteriorManifest.Buildings[NewOccupiedIdx];
	const FVector OccOriginM = OccBldg.BuildingLocalToSiteM(FVector::ZeroVector);
	const double OccYawRad = FMath::DegreesToRadians(OccBldg.YawDeg);
	const double OccCos = FMath::Cos(OccYawRad);
	const double OccSin = FMath::Sin(OccYawRad);

	auto SiteMToOccLocal = [&](const FVector& SitePtM) -> FVector
	{
		const double Dx = SitePtM.X - OccOriginM.X;
		const double Dy = SitePtM.Y - OccOriginM.Y;
		return FVector(
			Dx * OccCos + Dy * OccSin,
			-Dx * OccSin + Dy * OccCos,
			SitePtM.Z - OccOriginM.Z);
	};

	// Build inset room interior boxes (shrunk by 22cm XY / 12cm Z) + quick-reject site-cm sphere.
	TArray<FBox> InnerRoomBoxesM;
	InnerRoomBoxesM.Reserve(OccBldg.Rooms.Num());
	FBox OccUnionSiteCm(ForceInit);
	for (const FSpaceCityInteriorRoom& Rm : OccBldg.Rooms)
	{
		if (!Rm.LocalBoundsM.IsValid)
		{
			continue;
		}
		const FVector RmSize = Rm.LocalBoundsM.GetSize();
		const double InsetX = FMath::Min(0.22, RmSize.X * 0.25);
		const double InsetY = FMath::Min(0.22, RmSize.Y * 0.25);
		const double InsetZ = FMath::Min(0.12, RmSize.Z * 0.20);
		InnerRoomBoxesM.Add(FBox(
			Rm.LocalBoundsM.Min + FVector(InsetX, InsetY, InsetZ),
			Rm.LocalBoundsM.Max - FVector(InsetX, InsetY, InsetZ)));

		const double Rxs[2] = { Rm.LocalBoundsM.Min.X, Rm.LocalBoundsM.Max.X };
		const double Rys[2] = { Rm.LocalBoundsM.Min.Y, Rm.LocalBoundsM.Max.Y };
		const double Rzs[2] = { Rm.LocalBoundsM.Min.Z, Rm.LocalBoundsM.Max.Z };
		for (int32 Xi = 0; Xi < 2; ++Xi)
		{
			for (int32 Yi = 0; Yi < 2; ++Yi)
			{
				for (int32 Zi = 0; Zi < 2; ++Zi)
				{
					OccUnionSiteCm += SiteLocalCm(OccBldg.BuildingLocalToSiteM(FVector(Rxs[Xi], Rys[Yi], Rzs[Zi])), bIsModularV2);
				}
			}
		}
	}
	if (InnerRoomBoxesM.IsEmpty() || !OccUnionSiteCm.IsValid)
	{
		return;
	}

	const FVector OccCenterSiteCm = OccUnionSiteCm.GetCenter();
	const double OccRadiusCm = OccUnionSiteCm.GetExtent().Size();
	TSet<UHierarchicalInstancedStaticMeshComponent*> DirtyHisms;

	for (int32 PieceIdx = 0; PieceIdx < PlacedModularPieces.Num(); ++PieceIdx)
	{
		const FPlacedModularPiece& Piece = PlacedModularPieces[PieceIdx];
		UHierarchicalInstancedStaticMeshComponent* Hism = Piece.HismComp.Get();
		if (!Hism || Piece.InstanceIndex < 0 || Piece.InstanceIndex >= Hism->GetInstanceCount())
		{
			continue;
		}
		if (!Piece.LocalScaledBoxCm.IsValid)
		{
			continue;
		}
		const double PieceRadiusCm = Piece.LocalScaledBoxCm.GetExtent().Size()
			+ Piece.LocalScaledBoxCm.GetCenter().Size();
		const double MaxDistCm = OccRadiusCm + PieceRadiusCm + 250.0;
		if (FVector::DistSquared(Piece.LocalTransform.GetLocation(), OccCenterSiteCm) > MaxDistCm * MaxDistCm)
		{
			continue;
		}

		// Transform all 8 corners of Piece.LocalScaledBoxCm into the occupied building's local meters.
		const double Pxs[2] = { Piece.LocalScaledBoxCm.Min.X, Piece.LocalScaledBoxCm.Max.X };
		const double Pys[2] = { Piece.LocalScaledBoxCm.Min.Y, Piece.LocalScaledBoxCm.Max.Y };
		const double Pzs[2] = { Piece.LocalScaledBoxCm.Min.Z, Piece.LocalScaledBoxCm.Max.Z };
		FBox PieceBldgBoxM(ForceInit);
		for (int32 Xi = 0; Xi < 2; ++Xi)
		{
			for (int32 Yi = 0; Yi < 2; ++Yi)
			{
				for (int32 Zi = 0; Zi < 2; ++Zi)
				{
					const FVector CornerSiteCm = Piece.LocalTransform.TransformPositionNoScale(FVector(Pxs[Xi], Pys[Yi], Pzs[Zi]));
					const FVector CornerSiteM = bIsModularV2
						? FVector(CornerSiteCm.X * 0.01, -CornerSiteCm.Y * 0.01, CornerSiteCm.Z * 0.01)
						: (CornerSiteCm * 0.01);
					PieceBldgBoxM += SiteMToOccLocal(CornerSiteM);
				}
			}
		}

		bool bIntrudesRoom = false;
		for (const FBox& InnerRoomM : InnerRoomBoxesM)
		{
			if (PieceBldgBoxM.Intersect(InnerRoomM))
			{
				bIntrudesRoom = true;
				break;
			}
		}
		if (!bIntrudesRoom)
		{
			continue;
		}

		FTransform Gone = Piece.OriginalInstanceTransform;
		Gone.SetScale3D(FVector(0.001));
		Gone.AddToTranslation(FVector(0.0, 0.0, -30000.0));
		Hism->UpdateInstanceTransform(
			Piece.InstanceIndex,
			Gone,
			/*bWorldSpace=*/false,
			/*bMarkRenderStateDirty=*/false,
			/*bTeleport=*/true);
		SuppressedExteriorPieceIndices.Add(PieceIdx);
		DirtyHisms.Add(Hism);
	}

	for (UHierarchicalInstancedStaticMeshComponent* Hism : DirtyHisms)
	{
		Hism->MarkRenderStateDirty();
	}

	// Also suppress any OTHER streamed neighboring building whose room volume overlaps the occupied building
	// (e.g. dense Mos Karran blocks where an adjacent building's shell intersects the current room!).
	for (const TPair<int32, TArray<TWeakObjectPtr<USceneComponent>>>& OtherPair : StreamedInteriorByBuilding)
	{
		const int32 OtherIdx = OtherPair.Key;
		if (OtherIdx == NewOccupiedIdx || !CityInteriorManifest.Buildings.IsValidIndex(OtherIdx))
		{
			continue;
		}
		const FSpaceCityBuildingInterior& OtherBldg = CityInteriorManifest.Buildings[OtherIdx];
		bool bNeighborOverlaps = false;
		for (const FSpaceCityInteriorRoom& OtherRm : OtherBldg.Rooms)
		{
			if (!OtherRm.LocalBoundsM.IsValid || OtherRm.Role == TEXT("elevator_shaft"))
			{
				continue;
			}
			const double Oxs[2] = { OtherRm.LocalBoundsM.Min.X, OtherRm.LocalBoundsM.Max.X };
			const double Oys[2] = { OtherRm.LocalBoundsM.Min.Y, OtherRm.LocalBoundsM.Max.Y };
			const double Ozs[2] = { OtherRm.LocalBoundsM.Min.Z, OtherRm.LocalBoundsM.Max.Z };
			FBox OtherInOccM(ForceInit);
			for (int32 Xi = 0; Xi < 2; ++Xi)
			{
				for (int32 Yi = 0; Yi < 2; ++Yi)
				{
					for (int32 Zi = 0; Zi < 2; ++Zi)
					{
						const FVector PtSiteM = OtherBldg.BuildingLocalToSiteM(FVector(Oxs[Xi], Oys[Yi], Ozs[Zi]));
						OtherInOccM += SiteMToOccLocal(PtSiteM);
					}
				}
			}
			for (const FBox& InnerRoomM : InnerRoomBoxesM)
			{
				if (OtherInOccM.Intersect(InnerRoomM))
				{
					bNeighborOverlaps = true;
					break;
				}
			}
			if (bNeighborOverlaps)
			{
				break;
			}
		}
		if (bNeighborOverlaps)
		{
			for (const TWeakObjectPtr<USceneComponent>& CompWeak : OtherPair.Value)
			{
				if (USceneComponent* Comp = CompWeak.Get())
				{
					Comp->SetVisibility(false, true);
				}
			}
			SuppressedNeighborBuildings.Add(OtherIdx);
		}
	}

	if (!SuppressedExteriorPieceIndices.IsEmpty() || !SuppressedNeighborBuildings.IsEmpty())
	{
		UE_LOG(LogTemp, Display,
			TEXT("[site] interior occlusion: suppressed %d exterior HISM pieces and %d overlapping neighbor interiors for occupied building '%s'"),
			SuppressedExteriorPieceIndices.Num(), SuppressedNeighborBuildings.Num(), *OccBldg.BuildingId);
	}
}

// Suppressed adjacent shells own their own visibility. Once a neighbour
// is restored, re-evaluate its lamps from the viewer's new floor. The
// fittings, occupants and collision are never hidden with the light.
void ASpaceSite::UpdateBastionLamps(double EyeZ,bool bLog)
{
	static const bool bAllBastionLights=FParse::Param(FCommandLine::Get(),TEXT("AllBastionLights"));
	int32 Kept=0, Shadowed=0, Masked=0;
	for (const FBastionLamp& Entry:BastionLamps)
	{
		auto* Lamp=Cast<ULocalLightComponent>(Entry.Light.Get());
		if (!Lamp || SuppressedNeighborBuildings.Contains(Entry.BuildingIndex)) { continue; }
		const bool bInside=Entry.BuildingIndex==OccupiedInteriorBuildingIdx;
		const bool bHide=!bAllBastionLights && SpaceRoomLights::BehindSlab(bInside,EyeZ,Entry.BottomM,Entry.TopM);
		if (Lamp->IsVisible()==bHide) { Lamp->SetVisibility(!bHide); }
		if (!bInside) { continue; }
		Kept+=int32(!bHide);
		Shadowed+=int32(!bHide && Lamp->CastShadows);
		Masked+=int32(bHide);
	}
	if (bLog && Kept+Masked>0)
	{
		UE_LOG(LogTemp,Display,TEXT("[bastion] floor lighting at %.2fm, visible=%d shadow=%d behind_slab=%d"),
			EyeZ,Kept,Shadowed,Masked);
	}
}

FSpaceCityInteriorStreamer::FStreamDelta ASpaceSite::UpdateCityInteriorStreaming(const FVector& InViewerWorldCm)
{
	FSpaceCityInteriorStreamer::FStreamDelta Delta;
	if (!bHasCityInteriorManifest)
	{
		return Delta;
	}
	LastInteriorStreamViewerCm = InViewerWorldCm;
	const FVector LocalCm = GetActorTransform().InverseTransformPositionNoScale(InViewerWorldCm);
	const FVector ViewerSiteM = SiteMetersFromLocalCm(LocalCm, bIsModularV2);

	Delta = CityInteriorStreamer.UpdatePlayerPosition(CityInteriorManifest, ViewerSiteM);
	for (const int32 UnloadIdx : Delta.UnloadIndices)
	{
		DespawnStreamedBuildingInterior(UnloadIdx);
	}
	for (const int32 LoadIdx : Delta.LoadIndices)
	{
		SpawnStreamedBuildingInterior(LoadIdx);
	}
	// Count distance eligibility at the same position that triggered the
	// stream. Frustum rejection and shadow caching happen later in the renderer.
	static const bool bAuditRooms = FParse::Param(FCommandLine::Get(),TEXT("AutoQA"))
		|| FParse::Param(FCommandLine::Get(),TEXT("RoomLightStats"));
	if (bAuditRooms && !Delta.LoadIndices.IsEmpty() && SpaceSiteRoomLights::City(SiteKeyName))
	{
		int32 Fixtures=0, Shadowed=0, InRange=0, CastInRange=0, Rectangles=0;
		const double Quality = SpaceSiteRoomLights::Quality();
		for (const auto& Group : StreamedInteriorByBuilding)
		{
			for (const auto& Piece : Group.Value)
			{
				const auto* Lamp = Cast<ULocalLightComponent>(Piece.Get());
				if (!IsValid(Lamp) || !Lamp->IsRegistered()) { continue; }
				++Fixtures;
				Shadowed += int32(Lamp->CastShadows);
				Rectangles += int32(Lamp->IsA<URectLightComponent>());
				if (Lamp->MaxDrawDistance<=0.f || FVector::DistSquared(LocalCm,Lamp->GetRelativeLocation())
					< FMath::Square(Lamp->MaxDrawDistance*Quality))
				{
					++InRange;
					CastInRange += int32(Lamp->CastShadows);
				}
			}
		}
		UE_LOG(LogTemp,Display,TEXT("[room-lights] %s local=%d at=%.1f/%.1f/%.1fm buildings=%d registered=%d shadow=%d rect=%d in_range=%d shadow_in_range=%d quality=%.2f"),
			*SiteKeyName,SpaceSiteRoomLights::Enabled(SiteKeyName),ViewerSiteM.X,ViewerSiteM.Y,ViewerSiteM.Z,
			StreamedInteriorByBuilding.Num(),Fixtures,Shadowed,Rectangles,InRange,CastInRange,Quality);
	}
	// Furniture loads at 28 m and stays to 45 m. A room passed over when
	// the resident budget was full must get another chance as we walk in.
	if (bSpawnStreamedInteriorNpcs && SpaceSiteWalkIns::HasResidentPriority(CityInteriorManifest) && !ASpaceNpc::AreNpcsDisabled())
	{
		for (const int32 Index : CityInteriorStreamer.ActiveIndices())
		{
			if (StreamedSmartObjectBuildings.Contains(Index) && !StreamedInteriorNpcsByBuilding.Contains(Index)
				&& !Delta.LoadIndices.Contains(Index)
				&& FVector::DistSquared(ViewerSiteM, CityInteriorManifest.Buildings[Index].WorldCenterM)
					<= FMath::Square(SpaceSiteWalkIns::NearbyRoomM))
			{
				PopulateStreamedBuildingOccupants(Index);
			}
		}
	}
	UpdateInteriorExteriorOcclusion(ViewerSiteM);
	if (!BastionLamps.IsEmpty())
	{
		UpdateBastionLamps(ViewerSiteM.Z,bAuditRooms && !Delta.LoadIndices.IsEmpty());
	}
	return Delta;
}

// --- sliding sci-fi building & outpost doors (Track A1-Site) --------------------------------

void ASpaceSite::ApplyDoorLedMaterial(
	UStaticMeshComponent* LedComp,
	ESiteDoorLedState& InOutCachedState,
	const ESiteDoorLedState NewState)
{
	if (!IsValid(LedComp) || InOutCachedState == NewState)
	{
		return;
	}
	const TCHAR* AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Cyan.MI_Emissive_Cyan");
	switch (NewState)
	{
	case ESiteDoorLedState::Moving:
		AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Amber.MI_Emissive_Amber");
		break;
	case ESiteDoorLedState::Locked:
		AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_RedAlert.MI_Emissive_RedAlert");
		break;
	case ESiteDoorLedState::OpenUnlocked:
	case ESiteDoorLedState::None:
	default:
		AssetPath = TEXT("/Game/Materials/PBR/Instances/MI_Emissive_Cyan.MI_Emissive_Cyan");
		break;
	}
	if (UMaterialInterface* LedMat = ResolveStreamedInteriorMaterial(AssetPath))
	{
		LedComp->SetMaterial(0, LedMat);
	}
	InOutCachedState = NewState;
}

int32 ASpaceSite::SpawnSlidingDoorRuntime(
	const FString& InDoorId,
	const int32 InOwnerBuildingIdx,
	const ESiteDoorStyle InStyle,
	const FVector& InOriginLocalCm,
	const FVector& InNormalLocal,
	const FVector& InTangentLocal,
	const double InWidthCm,
	const double InHeightCm,
	const double InThicknessCm,
	const double InSingleSlideSign,
	const bool bInLocked,
	UMaterialInterface* InLeafMat,
	TArray<TWeakObjectPtr<USceneComponent>>* OutBuildingComponents)
{
	FVector Norm = FVector(InNormalLocal.X, InNormalLocal.Y, 0.0).GetSafeNormal();
	if (Norm.IsNearlyZero())
	{
		Norm = FVector::ForwardVector;
	}
	FVector Tang = FVector(InTangentLocal.X, InTangentLocal.Y, 0.0).GetSafeNormal();
	if (Tang.IsNearlyZero())
	{
		Tang = FVector(-Norm.Y, Norm.X, 0.0).GetSafeNormal();
	}

	FSiteSlidingDoorRuntime Door;
	Door.DoorId = InDoorId;
	Door.OwnerBuildingIdx = InOwnerBuildingIdx;
	Door.Style = InStyle;
	Door.bLocked = bInLocked;
	Door.OriginLocalCm = InOriginLocalCm;
	Door.NormalLocal = Norm;
	Door.TangentLocal = Tang;
	Door.WidthCm = FMath::Clamp(InWidthCm, 80.0, 640.0);
	Door.HeightCm = FMath::Clamp(InHeightCm, 185.0, 460.0);
	Door.ThicknessCm = FMath::Clamp(InThicknessCm, 6.0, 22.0);
	Door.SingleSlideSign = (InSingleSlideSign >= 0.0) ? 1.0 : -1.0;
	Door.DurationSec = (InStyle == ESiteDoorStyle::HeavyBlastChevron) ? DoorBlastDurationSec : DoorPocketDurationSec;
	Door.SlideDistCm = (InStyle == ESiteDoorStyle::SinglePocket) ? (Door.WidthCm * 0.92) : (Door.WidthCm * 0.47);
	Door.OpenAlpha = 0.0f;
	Door.VisualAlpha = 0.0f;
	Door.TargetAlpha = 0.0f;
	Door.HoldOpenSec = 0.0f;
	Door.TriggerRadiusCm = static_cast<float>(DoorProximityRadiusCm);
	Door.TriggerMaxDzCm = static_cast<float>(DoorProximityMaxDzCm);
	Door.bLeavesBlocking = true;
	Door.LedState = ESiteDoorLedState::None;

	const FString SiteKeyLow = ResolvedSiteKey().ToString().ToLower();
	const bool bIsKharisDoor = SiteKeyLow.Contains(TEXT("kharis")) || SiteKeyLow.Contains(TEXT("mos_karran"))
		|| SiteKeyLow.Contains(TEXT("sunreach")) || SiteKeyLow.Contains(TEXT("dune"));
	const TCHAR* Tier3DoorPath = bIsKharisDoor
		? TEXT("/Game/Art/Modular/ArchInteriorFurniture/SM_arch_door_kharis_cantina_sliding.SM_arch_door_kharis_cantina_sliding")
		: TEXT("/Game/Art/Modular/ArchInteriorFurniture/SM_arch_door_meridian_scifi_sliding.SM_arch_door_meridian_scifi_sliding");
	if (GuestHouses && InDoorId.StartsWith(TEXT("tern_")))
	{
		GuestHouses->Assign(Door);
		Tier3DoorPath = TEXT("/Game/Art/Modular/TernHouse/SM_th01_door.SM_th01_door");
	}
	else if (FittedHomes && InDoorId.StartsWith(TEXT("home_mn_")))
	{
		Tier3DoorPath = TEXT("/Game/Art/Modular/MeridianHomes/SM_mh01_leaf.SM_mh01_leaf");
	}
	UStaticMesh* Tier3DoorMesh = LoadObject<UStaticMesh>(nullptr, Tier3DoorPath);
	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Door.bUsesTier3DoorMesh = (Tier3DoorMesh != nullptr);

	auto MakeDoorComp = [&](UStaticMesh* InMesh, UMaterialInterface* Mat, const bool bCollide) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this);
		Comp->SetupAttachment(Root);
		Comp->SetMobility(EComponentMobility::Movable);
		if (InMesh)
		{
			Comp->SetStaticMesh(InMesh);
		}
		if (Mat && !Door.bUsesTier3DoorMesh)
		{
			Comp->SetMaterial(0, Mat);
		}
		Comp->SetCollisionProfileName(bCollide ? TEXT("BlockAll") : TEXT("NoCollision"));
		Comp->SetCanEverAffectNavigation(false);
		Comp->SetCastShadow(Door.bUsesTier3DoorMesh);
		Comp->SetCullDistance(9500.f);
		if (GetWorld())
		{
			Comp->RegisterComponent();
		}
		if (InOwnerBuildingIdx != INDEX_NONE)
		{
			StreamedInteriorComponents.Add(Comp);
			if (OutBuildingComponents)
			{
				OutBuildingComponents->Add(Comp);
			}
		}
		else
		{
			PersistentSlidingDoorMeshes.Add(Comp);
		}
		return Comp;
	};

	if (Door.bUsesTier3DoorMesh)
	{
		Door.LeafA = MakeDoorComp(Tier3DoorMesh, nullptr, true);
	}
	else
	{
		Door.LeafA = MakeDoorComp(CubeMesh, InLeafMat, true);
		if (InStyle != ESiteDoorStyle::SinglePocket)
		{
			Door.LeafB = MakeDoorComp(CubeMesh, InLeafMat, true);
		}
		Door.LedStrip = MakeDoorComp(CubeMesh, nullptr, false);
	}

	const int32 NewDoorIdx = SlidingDoorRuntimes.Add(MoveTemp(Door));
	FSiteSlidingDoorRuntime& AddedDoor = SlidingDoorRuntimes[NewDoorIdx];
	ApplySlidingDoorVisual(AddedDoor);

	SlidingDoorGrid.FindOrAdd(ToDoorGridCell(AddedDoor.OriginLocalCm)).Add(NewDoorIdx);

	// Emit a diegetic door-side keypad/status screen mount descriptor for Lane 1 screens.
	FSiteTerminalMount DoorMount;
	DoorMount.Kind = FSiteTerminalMount::EKind::SlidingDoor;
	DoorMount.TargetIndex = NewDoorIdx;
	DoorMount.StopIndex = INDEX_NONE;
	DoorMount.OwnerBuildingIdx = InOwnerBuildingIdx;
	const FVector MountPosCm = AddedDoor.OriginLocalCm
		+ AddedDoor.TangentLocal * (AddedDoor.WidthCm * 0.5 + 24.0)
		+ AddedDoor.NormalLocal * 12.0
		+ FVector(0.0, 0.0, 138.0);
	const double MountYawDeg = FMath::RadiansToDegrees(FMath::Atan2(AddedDoor.NormalLocal.Y, AddedDoor.NormalLocal.X));
	DoorMount.LocalTransformCm = FTransform(FRotator(0.0, MountYawDeg, 0.0), MountPosCm, FVector::OneVector);
	DoorMount.SizeCm = FVector2D(26.0, 38.0);
	DoorMount.Label = AddedDoor.DoorId;
	SiteTerminalMounts.Add(MoveTemp(DoorMount));

	return NewDoorIdx;
}

void ASpaceSite::ApplySlidingDoorVisual(FSiteSlidingDoorRuntime& Door)
{
	const double ClampedOpen = FMath::Clamp(static_cast<double>(Door.OpenAlpha), 0.0, 1.0);
	if (Door.Style == ESiteDoorStyle::HeavyBlastChevron)
	{
		// Two-stage armored interlock: [0.00..0.18] deadbolt disengage, [0.18..1.00] C^2 quintic parting.
		Door.VisualAlpha = (ClampedOpen <= 0.18)
			? 0.0f
			: static_cast<float>(QuinticEase01((ClampedOpen - 0.18) / 0.82));
	}
	else
	{
		Door.VisualAlpha = static_cast<float>(QuinticEase01(ClampedOpen));
	}

	const double DoorYawDeg = FMath::RadiansToDegrees(FMath::Atan2(Door.TangentLocal.Y, Door.TangentLocal.X));
	const FRotator DoorRot(0.0, DoorYawDeg, 0.0);
	const double LeafHeightCm = FMath::Max(160.0, Door.HeightCm - 4.0);
	const double LeafMidZ = Door.OriginLocalCm.Z + 0.5 * LeafHeightCm;

	if (Door.bUsesTier3DoorMesh)
	{
		// Tier-3 sculpted sliding door native footprint: 160 cm W (X) x 24 cm D (Y) x 240 cm H (Z, z_min=0).
		const double SlideOffset = Door.SingleSlideSign * Door.SlideDistCm * static_cast<double>(Door.VisualAlpha);
		const FVector DoorPos(
			Door.OriginLocalCm.X + Door.TangentLocal.X * SlideOffset,
			Door.OriginLocalCm.Y + Door.TangentLocal.Y * SlideOffset,
			Door.OriginLocalCm.Z);
		if (IsValid(Door.LeafA))
		{
			Door.LeafA->SetRelativeLocationAndRotation(DoorPos, DoorRot);
			Door.LeafA->SetRelativeScale3D(FVector(
				FMath::Clamp(Door.WidthCm / 160.0, 0.55, 2.20),
				1.0,
				FMath::Clamp(Door.HeightCm / 240.0, 0.70, 1.50)));
		}
	}
	else if (Door.Style == ESiteDoorStyle::SinglePocket)
	{
		const double LeafW = FMath::Max(40.0, Door.WidthCm - 4.0);
		const double SlideOffset = Door.SingleSlideSign * Door.SlideDistCm * static_cast<double>(Door.VisualAlpha);
		const FVector LeafAPos(
			Door.OriginLocalCm.X + Door.TangentLocal.X * SlideOffset,
			Door.OriginLocalCm.Y + Door.TangentLocal.Y * SlideOffset,
			LeafMidZ);
		if (IsValid(Door.LeafA))
		{
			Door.LeafA->SetRelativeLocationAndRotation(LeafAPos, DoorRot);
			Door.LeafA->SetRelativeScale3D(FVector(LeafW * 0.01, Door.ThicknessCm * 0.01, LeafHeightCm * 0.01));
		}
	}
	else
	{
		const double HalfLeafW = FMath::Max(32.0, Door.WidthCm * 0.5 - 1.5);
		const double CenterOffset = HalfLeafW * 0.5 + Door.SlideDistCm * static_cast<double>(Door.VisualAlpha);
		const FVector LeafAPos(
			Door.OriginLocalCm.X - Door.TangentLocal.X * CenterOffset,
			Door.OriginLocalCm.Y - Door.TangentLocal.Y * CenterOffset,
			LeafMidZ);
		const FVector LeafBPos(
			Door.OriginLocalCm.X + Door.TangentLocal.X * CenterOffset,
			Door.OriginLocalCm.Y + Door.TangentLocal.Y * CenterOffset,
			LeafMidZ);
		const FVector LeafScale(HalfLeafW * 0.01, Door.ThicknessCm * 0.01, LeafHeightCm * 0.01);
		if (IsValid(Door.LeafA))
		{
			Door.LeafA->SetRelativeLocationAndRotation(LeafAPos, DoorRot);
			Door.LeafA->SetRelativeScale3D(LeafScale);
		}
		if (IsValid(Door.LeafB))
		{
			Door.LeafB->SetRelativeLocationAndRotation(LeafBPos, DoorRot);
			Door.LeafB->SetRelativeScale3D(LeafScale);
		}
	}

	if (IsValid(Door.LedStrip))
	{
		const double LedWidthCm = FMath::Clamp(Door.WidthCm * 0.68, 55.0, 180.0);
		const FVector LedPos(Door.OriginLocalCm.X, Door.OriginLocalCm.Y, Door.OriginLocalCm.Z + Door.HeightCm + 7.5);
		Door.LedStrip->SetRelativeLocationAndRotation(LedPos, DoorRot);
		Door.LedStrip->SetRelativeScale3D(FVector(LedWidthCm * 0.01, 0.08, 0.06));
	}

	const bool bWantBlocking = (Door.OpenAlpha < DoorCollisionOpenThreshold)
		&& !(Door.bAntiPinchTriggered && Door.TargetAlpha >= 0.99f);
	if (Door.bLeavesBlocking != bWantBlocking)
	{
		Door.bLeavesBlocking = bWantBlocking;
		const FName ProfileName = bWantBlocking ? FName(TEXT("BlockAll")) : FName(TEXT("NoCollision"));
		if (IsValid(Door.LeafA))
		{
			Door.LeafA->SetCollisionProfileName(ProfileName);
		}
		if (IsValid(Door.LeafB))
		{
			Door.LeafB->SetCollisionProfileName(ProfileName);
		}
	}

	ESiteDoorLedState DesiredLed = ESiteDoorLedState::OpenUnlocked;
	if (Door.bLocked)
	{
		DesiredLed = ESiteDoorLedState::Locked;
	}
	else if (FMath::Abs(Door.TargetAlpha - Door.OpenAlpha) > 0.005f)
	{
		DesiredLed = ESiteDoorLedState::Moving;
	}
	ApplyDoorLedMaterial(Door.LedStrip.Get(), Door.LedState, DesiredLed);
}

void ASpaceSite::RebuildSlidingDoorGrid()
{
	SlidingDoorGrid.Reset();
	for (int32 DoorIdx = 0; DoorIdx < SlidingDoorRuntimes.Num(); ++DoorIdx)
	{
		SlidingDoorGrid.FindOrAdd(ToDoorGridCell(SlidingDoorRuntimes[DoorIdx].OriginLocalCm)).Add(DoorIdx);
	}
}

void ASpaceSite::DestroyPersistentSlidingDoors()
{
	for (UStaticMeshComponent* Comp : PersistentSlidingDoorMeshes)
	{
		if (IsValid(Comp))
		{
			Comp->DestroyComponent();
		}
	}
	PersistentSlidingDoorMeshes.Reset();

	if (!SlidingDoorRuntimes.IsEmpty() || !SiteTerminalMounts.IsEmpty())
	{
		TArray<int32> OldToNewIdx;
		OldToNewIdx.Init(INDEX_NONE, SlidingDoorRuntimes.Num());
		TArray<FSiteSlidingDoorRuntime> KeptDoors;
		KeptDoors.Reserve(SlidingDoorRuntimes.Num());
		for (int32 OldIdx = 0; OldIdx < SlidingDoorRuntimes.Num(); ++OldIdx)
		{
			if (SlidingDoorRuntimes[OldIdx].OwnerBuildingIdx != INDEX_NONE)
			{
				OldToNewIdx[OldIdx] = KeptDoors.Num();
				KeptDoors.Add(MoveTemp(SlidingDoorRuntimes[OldIdx]));
			}
		}
		SlidingDoorRuntimes = MoveTemp(KeptDoors);
		SiteTerminalMounts.RemoveAll([](const FSiteTerminalMount& Mount)
		{
			return Mount.Kind == FSiteTerminalMount::EKind::SlidingDoor && Mount.OwnerBuildingIdx == INDEX_NONE;
		});
		for (FSiteTerminalMount& Mount : SiteTerminalMounts)
		{
			if (Mount.Kind == FSiteTerminalMount::EKind::SlidingDoor && OldToNewIdx.IsValidIndex(Mount.TargetIndex))
			{
				Mount.TargetIndex = OldToNewIdx[Mount.TargetIndex];
			}
		}
		RebuildSlidingDoorGrid();
	}
}

bool ASpaceSite::HasMovingSlidingDoor() const
{
	for (const FSiteSlidingDoorRuntime& Door : SlidingDoorRuntimes)
	{
		if (FMath::Abs(Door.TargetAlpha - Door.OpenAlpha) > 1.0e-4f || Door.HoldOpenSec > 0.0f)
		{
			return true;
		}
	}
	return false;
}

bool ASpaceSite::CommandSlidingDoor(const int32 DoorIdx, const bool bWantOpen, const bool bLocked)
{
	if (!SlidingDoorRuntimes.IsValidIndex(DoorIdx))
	{
		return false;
	}
	FSiteSlidingDoorRuntime& Door = SlidingDoorRuntimes[DoorIdx];
	// A door terminal can operate an authorised leaf. It cannot grant
	// a guest key or lock the emergency exit from the corridor.
	if (Door.GuestRoom && (Door.bLocked || bLocked)) { return false; }
	Door.bLocked = bLocked;
	Door.bAntiPinchTriggered = false;
	Door.HoldOpenSec = 0.0f;
	if (bLocked)
	{
		Door.TargetAlpha = 0.0f;
		Door.bManualHoldOpen = false;
	}
	else
	{
		Door.TargetAlpha = bWantOpen ? 1.0f : 0.0f;
		Door.bManualHoldOpen = bWantOpen;
	}
	ApplySlidingDoorVisual(Door);
	if (HasMovingSlidingDoor())
	{
		SetActorTickEnabled(true);
	}
	return true;
}

bool ASpaceSite::ToggleSlidingDoor(const int32 DoorIdx)
{
	if (!SlidingDoorRuntimes.IsValidIndex(DoorIdx))
	{
		return false;
	}
	FSiteSlidingDoorRuntime& Door = SlidingDoorRuntimes[DoorIdx];
	if (Door.bLocked)
	{
		ApplySlidingDoorVisual(Door);
		return false;
	}
	const bool bWantOpen = Door.TargetAlpha < 0.5f;
	return CommandSlidingDoor(DoorIdx, bWantOpen, false);
}

namespace SiteInteraction
{
	// Position-only searches still serve AI, automatic doors and the site
	// shortlist. Only the player's final prompt and action depend on aim.
	static bool Visible(const ASpaceSite& Site, const ASpaceCharacter* Observer, const FVector& LocalTarget)
	{
		if (!Observer) { return true; }
		const FVector Eye = Observer->InteractionHeadCm();
		const FVector End = Site.GetActorTransform().TransformPositionNoScale(LocalTarget);
		const FVector Delta = End-Eye;
		const double Distance = Delta.Size();
		if (!SpacePanelAim::Facing(Distance, FVector::DotProduct(Delta, Observer->InteractionAim().GetSafeNormal())))
		{
			return false;
		}
		const UWorld* World = Site.GetWorld();
		if (!World || Distance < 38.) { return true; }
		FHitResult Hit;
		FCollisionQueryParams Query(FName(TEXT("UsePanel")), false, Observer);
		// A backplate, door leaf or handle can stand out from the nominal
		// plane. Geometry between the room and the switch blocks the prompt.
		return !World->LineTraceSingleByChannel(Hit, Eye, End, ECC_Visibility, Query)
			|| (Hit.GetActor() == &Site && Hit.Distance + 36. >= Distance);
	}
}

bool ASpaceSite::FindNearbyManualSlidingDoor(const FVector& WorldPosCm, int32& OutDoorIdx, FString& OutPrompt,
	const ASpaceCharacter* Observer) const
{
	OutDoorIdx = INDEX_NONE;
	OutPrompt.Reset();
	if (SlidingDoorRuntimes.IsEmpty())
	{
		return false;
	}
	const FVector LocalPosCm = GetActorTransform().InverseTransformPositionNoScale(WorldPosCm);
	const FIntPoint BaseCell = ToDoorGridCell(LocalPosCm);
	constexpr double ReachCm = 230.0;
	double BestDistSq = FMath::Square(ReachCm);

	for (int32 Dx = -1; Dx <= 1; ++Dx)
	{
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			const TArray<int32>* Bucket = SlidingDoorGrid.Find(FIntPoint(BaseCell.X + Dx, BaseCell.Y + Dy));
			if (!Bucket)
			{
				continue;
			}
			for (const int32 DoorIdx : *Bucket)
			{
				if (!SlidingDoorRuntimes.IsValidIndex(DoorIdx))
				{
					continue;
				}
				const FSiteSlidingDoorRuntime& Door = SlidingDoorRuntimes[DoorIdx];
				const double Dz = LocalPosCm.Z - Door.OriginLocalCm.Z;
				if (Dz < -60.0 || Dz > Door.TriggerMaxDzCm)
				{
					continue;
				}
				const double DistSq = FVector::DistSquared2D(LocalPosCm, Door.OriginLocalCm);
				if (DistSq < BestDistSq && SiteInteraction::Visible(*this, Observer,
					Door.OriginLocalCm + FVector(0., 0., FMath::Min(151., Door.HeightCm * .74))))
				{
					BestDistSq = DistSq;
					OutDoorIdx = DoorIdx;
				}
			}
		}
	}
	if (OutDoorIdx == INDEX_NONE)
	{
		return false;
	}
	const FSiteSlidingDoorRuntime& BestDoor = SlidingDoorRuntimes[OutDoorIdx];
	if (BestDoor.bLocked && BestDoor.GuestRoom)
	{
		OutPrompt = FString::Printf(TEXT("Room %d    %s"), BestDoor.GuestRoom,
			FSpaceGuestStay::Offered(BestDoor.GuestRoom) ? TEXT("Key at reception") : TEXT("Occupied"));
	}
	else if (BestDoor.bLocked)
	{
		OutPrompt = TEXT("DOOR LOCKED");
	}
	else
	{
		OutPrompt = (BestDoor.TargetAlpha >= 0.5f) ? TEXT("CLOSE DOOR") : TEXT("OPEN DOOR");
	}
	return true;
}

void ASpaceSite::StepSlidingDoors(const float DeltaSeconds, const TArray<FVector>* ExtraOccupantsWorldCm)
{
	if (DeltaSeconds <= 0.0f || SlidingDoorRuntimes.IsEmpty())
	{
		return;
	}
	const float Dt = FMath::Min(DeltaSeconds, 0.25f);
	const FTransform SiteTransform = GetActorTransform();

	// Collect active occupants in site-local cm (extra test positions + live characters/NPCs).
	TArray<FVector> OccupantsLocalCm;
	if (ExtraOccupantsWorldCm)
	{
		OccupantsLocalCm.Reserve(ExtraOccupantsWorldCm->Num() + 4);
		for (const FVector& WorldPt : *ExtraOccupantsWorldCm)
		{
			OccupantsLocalCm.Add(SiteTransform.InverseTransformPositionNoScale(WorldPt));
		}
	}
	if (UWorld* World = GetWorld())
	{
		APawn* PlayerPawn = nullptr;
		if (const APlayerController* PC = World->GetFirstPlayerController())
		{
			PlayerPawn = PC->GetPawn();
			if (IsValid(PlayerPawn) && !PlayerPawn->IsA<ASpaceCharacter>())
			{
				OccupantsLocalCm.Add(SiteTransform.InverseTransformPositionNoScale(PlayerPawn->GetActorLocation()));
			}
		}
		for (TActorIterator<ASpaceCharacter> CharIt(World); CharIt; ++CharIt)
		{
			if (IsValid(*CharIt) && !CharIt->IsRiding())
			{
				OccupantsLocalCm.Add(SiteTransform.InverseTransformPositionNoScale(CharIt->GetActorLocation()));
			}
		}
		for (TActorIterator<ASpaceNpc> NpcIt(World); NpcIt; ++NpcIt)
		{
			if (IsValid(*NpcIt))
			{
				OccupantsLocalCm.Add(SiteTransform.InverseTransformPositionNoScale(NpcIt->GetActorLocation()));
			}
		}
	}

	// Throttled 12.5 Hz spatial-hash proximity scan (runs immediately when ExtraOccupantsWorldCm is provided).
	const bool bRunProximityScan = (ExtraOccupantsWorldCm != nullptr) || ((DoorProximityAccumSec += static_cast<double>(Dt)) >= 0.08);
	if (bRunProximityScan)
	{
		if (ExtraOccupantsWorldCm == nullptr)
		{
			DoorProximityAccumSec = 0.0;
		}
		if (!OccupantsLocalCm.IsEmpty())
		{
			TSet<int32> CandidateDoors;
			CandidateDoors.Reserve(32);
			for (const FVector& OccLocal : OccupantsLocalCm)
			{
				const FIntPoint BaseCell = ToDoorGridCell(OccLocal);
				for (int32 Dx = -1; Dx <= 1; ++Dx)
				{
					for (int32 Dy = -1; Dy <= 1; ++Dy)
					{
						if (const TArray<int32>* Bucket = SlidingDoorGrid.Find(FIntPoint(BaseCell.X + Dx, BaseCell.Y + Dy)))
						{
							for (const int32 CandidateIdx : *Bucket)
							{
								if (SlidingDoorRuntimes.IsValidIndex(CandidateIdx))
								{
									const double CullDistSq = FVector::DistSquared2D(OccLocal, SlidingDoorRuntimes[CandidateIdx].OriginLocalCm);
									if (CullDistSq <= FMath::Square(DoorScanCullRadiusCm))
									{
										CandidateDoors.Add(CandidateIdx);
									}
								}
							}
						}
					}
				}
			}

			for (const int32 CandidateIdx : CandidateDoors)
			{
				FSiteSlidingDoorRuntime& Door = SlidingDoorRuntimes[CandidateIdx];
				if (Door.bLocked)
				{
					continue;
				}
				const double TriggerRadSq = FMath::Square(static_cast<double>(Door.TriggerRadiusCm));
				const double PinchRadSq = FMath::Square(DoorAntiPinchRadiusCm);
				bool bInsideTrigger = false;
				bool bInsidePinch = false;
				for (const FVector& OccLocal : OccupantsLocalCm)
				{
					const double Dz = OccLocal.Z - Door.OriginLocalCm.Z;
					const double DistSq2D = FVector::DistSquared2D(OccLocal, Door.OriginLocalCm);
					if (Dz >= -60.0 && Dz <= Door.HeightCm && DistSq2D < PinchRadSq)
					{
						bInsidePinch = true;
						bInsideTrigger = true;
						break;
					}
					if (Dz >= -60.0 && Dz <= static_cast<double>(Door.TriggerMaxDzCm) && DistSq2D < TriggerRadSq)
					{
						bInsideTrigger = true;
					}
				}
				if (bInsidePinch && Door.TargetAlpha < Door.OpenAlpha - 1.0e-3f)
				{
					// Anti-pinch safety reversal: immediately reverse open & clear blocking collision.
					Door.TargetAlpha = 1.0f;
					Door.HoldOpenSec = DoorAutoCloseDelaySec;
					Door.bAntiPinchTriggered = true;
					Door.bManualHoldOpen = false;
					ApplySlidingDoorVisual(Door);
				}
				else if (bInsideTrigger)
				{
					Door.TargetAlpha = 1.0f;
					Door.HoldOpenSec = DoorAutoCloseDelaySec;
					Door.bManualHoldOpen = false;
				}
			}
		}
	}

	// Per-frame anti-pinch safeguard on actively closing doors + smooth linear alpha stepping & auto-close timer.
	const double PinchRadSqFrame = FMath::Square(DoorAntiPinchRadiusCm);
	for (FSiteSlidingDoorRuntime& Door : SlidingDoorRuntimes)
	{
		bool bDirty = false;
		if (!Door.bLocked && Door.TargetAlpha < Door.OpenAlpha - 1.0e-3f && !OccupantsLocalCm.IsEmpty())
		{
			for (const FVector& OccLocal : OccupantsLocalCm)
			{
				const double Dz = OccLocal.Z - Door.OriginLocalCm.Z;
				if (Dz >= -60.0 && Dz <= Door.HeightCm && FVector::DistSquared2D(OccLocal, Door.OriginLocalCm) < PinchRadSqFrame)
				{
					Door.TargetAlpha = 1.0f;
					Door.HoldOpenSec = DoorAutoCloseDelaySec;
					Door.bAntiPinchTriggered = true;
					Door.bManualHoldOpen = false;
					bDirty = true;
					break;
				}
			}
		}

		if (!Door.bLocked && !Door.bManualHoldOpen && Door.OpenAlpha >= 0.999f && Door.TargetAlpha >= 0.999f)
		{
			if (Door.HoldOpenSec > 0.0f)
			{
				Door.HoldOpenSec = FMath::Max(0.0f, Door.HoldOpenSec - Dt);
				if (Door.HoldOpenSec <= 0.0f)
				{
					Door.TargetAlpha = 0.0f;
					Door.bAntiPinchTriggered = false;
					bDirty = true;
				}
			}
		}

		if (FMath::Abs(Door.TargetAlpha - Door.OpenAlpha) > 1.0e-4f)
		{
			const float StepRate = 1.0f / FMath::Max(Door.DurationSec, 0.1f);
			if (Door.TargetAlpha > Door.OpenAlpha)
			{
				Door.OpenAlpha = FMath::Min(Door.TargetAlpha, Door.OpenAlpha + StepRate * Dt);
			}
			else
			{
				Door.OpenAlpha = FMath::Max(Door.TargetAlpha, Door.OpenAlpha - StepRate * Dt);
			}
			bDirty = true;
		}

		if (bDirty)
		{
			ApplySlidingDoorVisual(Door);
		}
	}

	if (!HasMovingElevator() && !HasMovingSlidingDoor() && !bHasCityInteriorManifest && !OrbitalShuttle && People.IsEmpty())
	{
		SetActorTickEnabled(false);
	}
}

// --- physicalized elevators (Track M4 + Track A1-Site 6-phase synchronized doors) -----------

FTransform ASpaceSite::ElevatorCabLocalTransform(const FElevatorRuntime& Elev) const
{
	const FVector PosM(
		Elev.CabOriginLocalCm.X * 0.01,
		(bIsModularV2 ? -Elev.CabOriginLocalCm.Y : Elev.CabOriginLocalCm.Y) * 0.01,
		Elev.CurrentZLocalCm * 0.01);
	return InstanceLocalTransform(PosM, Elev.CurrentYawDeg, 0.0, 0.0, 1.0, bIsModularV2);
}

bool ASpaceSite::IsPointInsideElevatorCab(const FElevatorRuntime& Elev, const FVector& LocalPosCm) const
{
	const FVector CabLocal = ElevatorCabLocalTransform(Elev).InverseTransformPositionNoScale(LocalPosCm);
	const double HalfX = Elev.CabSizeCm.X * 0.5;
	const double HalfY = Elev.CabSizeCm.Y * 0.5;
	return FMath::Abs(CabLocal.X) <= HalfX
		&& FMath::Abs(CabLocal.Y) <= HalfY
		&& CabLocal.Z >= -45.0
		&& CabLocal.Z <= Elev.CabSizeCm.Z;
}

void ASpaceSite::BuildElevatorDoorsAndMounts(const int32 ElevIdx)
{
	if (!ElevatorRuntimes.IsValidIndex(ElevIdx))
	{
		return;
	}
	FElevatorRuntime& Elev = ElevatorRuntimes[ElevIdx];

	// Select cab-family doorway envelope & PBR leaf material matching the 3 live cab StaticMesh kits.
	// Note: Blender cab front (-Y) maps through glTF Y-mirror to UE cab-local +Y!
	const bool bIsKharisSite = CityInteriorManifest.PlanetTheme.Equals(TEXT("arid_frontier"), ESearchCase::IgnoreCase)
		|| CityInteriorManifest.CityId.Contains(TEXT("mos_karran"), ESearchCase::IgnoreCase)
		|| CityInteriorManifest.CityId.Contains(TEXT("kharis"), ESearchCase::IgnoreCase);
	FString MeshTag = Elev.Style;
	if (IsValid(Elev.CabMesh) && IsValid(Elev.CabMesh->GetStaticMesh()))
	{
		MeshTag += TEXT(" ");
		MeshTag += Elev.CabMesh->GetStaticMesh()->GetName();
	}
	const bool bIsMineCage = MeshTag.Contains(TEXT("mine"), ESearchCase::IgnoreCase)
		|| MeshTag.Contains(TEXT("cage"), ESearchCase::IgnoreCase)
		|| MeshTag.Contains(TEXT("oii_"), ESearchCase::IgnoreCase)
		|| Elev.CabSizeCm.X >= 420.0;
	const bool bIsGlassCar = !bIsKharisSite && !bIsMineCage
		&& (MeshTag.Contains(TEXT("glass"), ESearchCase::IgnoreCase)
			|| MeshTag.Contains(TEXT("mkl_"), ESearchCase::IgnoreCase));

	if (Elev.bFittedSalvageCar)
	{
		Elev.CabDoorWidthCm = 220.;
		Elev.CabDoorHeightCm = 268.;
		Elev.CabDoorFrontOffsetYCm = 121.9;
	}
	else if (bIsMineCage)
	{
		Elev.CabDoorWidthCm = 320.0;
		Elev.CabDoorHeightCm = 294.0;
		Elev.CabDoorFrontOffsetYCm = 262.0;
	}
	else if (bIsGlassCar)
	{
		Elev.CabDoorWidthCm = 160.0;
		Elev.CabDoorHeightCm = 244.0;
		Elev.CabDoorFrontOffsetYCm = 104.0;
	}
	else
	{
		Elev.CabDoorWidthCm = 204.0;
		Elev.CabDoorHeightCm = 250.0;
		Elev.CabDoorFrontOffsetYCm = 134.0;
	}
	// Clamp door envelope to the authored shaft/cab footprint so compact interior shafts
	// (e.g. 2.65m x 2.9m salvage hoists using a 6m cage mesh) never push landing doors into lobbies!
	if (Elev.CabSizeCm.X > 80.0 && Elev.CabSizeCm.Y > 80.0 && Elev.CabSizeCm.Z > 150.0)
	{
		Elev.CabDoorWidthCm = FMath::Min(Elev.CabDoorWidthCm, Elev.CabSizeCm.X * 0.82);
		Elev.CabDoorHeightCm = FMath::Min(Elev.CabDoorHeightCm, Elev.CabSizeCm.Z * 0.90);
		Elev.CabDoorFrontOffsetYCm = FMath::Min(Elev.CabDoorFrontOffsetYCm, Elev.CabSizeCm.Y * 0.46);
	}

	UMaterialInterface* InnerDoorMat = ResolveStreamedInteriorMaterial(
		bIsGlassCar ? TEXT("/Game/Materials/PBR/Instances/MI_PBR_Glass_Tinted.MI_PBR_Glass_Tinted")
		: (bIsKharisSite
			? TEXT("/Game/Materials/PBR/Instances/MI_PBR_WarmWood.MI_PBR_WarmWood")
			: (bIsMineCage
				? TEXT("/Game/Materials/PBR/Instances/MI_PBR_ForgedGunmetal.MI_PBR_ForgedGunmetal")
				: TEXT("/Game/Materials/PBR/Instances/MI_PBR_DarkSlateMetal.MI_PBR_DarkSlateMetal"))));
	UMaterialInterface* OuterDoorMat = ResolveStreamedInteriorMaterial(
		bIsGlassCar ? TEXT("/Game/Materials/PBR/Instances/MI_PBR_Glass_Tinted.MI_PBR_Glass_Tinted")
		: TEXT("/Game/Materials/PBR/Instances/MI_PBR_ForgedGunmetal.MI_PBR_ForgedGunmetal"));
	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));

	UStaticMesh* Roller = nullptr;
	if (Elev.bFittedSalvageCar)
	{
		FString Object;
		if (ResolveDirectMeshPath(TEXT("/Game/Art/Modular/PublicPlaces/SM_pp01_roller"), Object))
		{
			Roller = LoadObject<UStaticMesh>(nullptr, *Object);
		}
	}
	auto MakeElevDoorComp = [&](USceneComponent* ParentComp, UMaterialInterface* Mat, const bool bCollide) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this);
		Comp->SetupAttachment(ParentComp ? ParentComp : Root.Get());
		Comp->SetMobility(EComponentMobility::Movable);
		const bool bShutter = Roller && Mat;
		Comp->SetStaticMesh(bShutter ? Roller : CubeMesh);
		if (Mat && !bShutter)
		{
			Comp->SetMaterial(0, Mat);
		}
		Comp->SetCollisionProfileName(bCollide ? TEXT("BlockAll") : TEXT("NoCollision"));
		Comp->SetCanEverAffectNavigation(false);
		Comp->SetCastShadow(false);
		Comp->SetCullDistance(9500.f);
		if (GetWorld())
		{
			Comp->RegisterComponent();
		}
		ElevatorDoorMeshes.Add(Comp);
		return Comp;
	};

	// Inner bi-parting cab doors ride attached directly to CabMesh.
	Elev.CabDoorL = MakeElevDoorComp(Elev.CabMesh.Get(), InnerDoorMat, false);
	Elev.CabDoorR = MakeElevDoorComp(Elev.CabMesh.Get(), InnerDoorMat, false);

	// Per-stop bi-parting outer shaft landing doors (offset 22 cm outward from cab face -> zero Z-fighting)
	// plus illuminated overhead transom status strip and diegetic call-panel mount descriptor.
	for (int32 StopIdx = 0; StopIdx < Elev.Stops.Num(); ++StopIdx)
	{
		FElevatorStop& Stop = Elev.Stops[StopIdx];
		const double StopYawDeg = Stop.bHasDoorFacing ? Stop.DoorFacingYawDeg : Elev.CabYawDeg;
		const FRotator StopRot(0.0, bIsModularV2 ? -StopYawDeg : (StopYawDeg - 90.0), 0.0);
		const FVector OutwardLocal = StopRot.RotateVector(FVector(0.0, 1.0, 0.0)).GetSafeNormal();
		const FVector TangentLocal = StopRot.RotateVector(FVector(1.0, 0.0, 0.0)).GetSafeNormal();
		const FVector ShaftBaseCm(Elev.CabOriginLocalCm.X, Elev.CabOriginLocalCm.Y, Stop.ZLocalM * 100.0);

		Stop.OuterPortalCenterLocalCm = ShaftBaseCm + OutwardLocal * (Elev.CabDoorFrontOffsetYCm + 22.0);
		Stop.OuterTangentLocal = TangentLocal;
		Stop.OuterDoorWidthCm = Elev.CabDoorWidthCm;
		Stop.OuterDoorHeightCm = Elev.CabDoorHeightCm;
		Stop.TransomLedState = ESiteDoorLedState::None;

		const bool bStartsDockedHere = (StopIdx == Elev.CurrentStopIdx);
		Stop.OuterDoorL = MakeElevDoorComp(Root.Get(), OuterDoorMat, !bStartsDockedHere);
		Stop.OuterDoorR = MakeElevDoorComp(Root.Get(), OuterDoorMat, !bStartsDockedHere);
		Stop.TransomLed = MakeElevDoorComp(Root.Get(), nullptr, false);

		FSiteTerminalMount CallMount;
		CallMount.Kind = FSiteTerminalMount::EKind::ElevatorCall;
		CallMount.TargetIndex = ElevIdx;
		CallMount.StopIndex = StopIdx;
		CallMount.OwnerBuildingIdx = INDEX_NONE;
		FVector CallPosCm = Stop.OuterPortalCenterLocalCm
			+ TangentLocal * (Stop.OuterDoorWidthCm * 0.5 + 28.0)
			+ OutwardLocal * 6.0
			+ FVector(0.0, 0.0, 138.0);
		if (Elev.bMountAtPanel)
		{
			const int32 Panel = Elev.CallPanelFloorIdx.IndexOfByKey(StopIdx);
			if (Elev.CallPanelLocalCm.IsValidIndex(Panel)) { CallPosCm = Elev.CallPanelLocalCm[Panel]; }
		}
		const bool bWellhouse = Elev.bFittedSalvageCar && !Elev.bMountAtPanel &&
			Elev.ShaftId == TEXT("bldg_00272_elev_0");
		using FPlate = SpacePanelAim::FWellhouseLanding;
		if (bWellhouse)
		{
			CallPosCm = ShaftBaseCm + TangentLocal*FPlate::Across + OutwardLocal*FPlate::Out
				+ FVector(0.,0.,FPlate::Height);
			const int32 Panel = Elev.CallPanelFloorIdx.IndexOfByKey(StopIdx);
			if (Elev.CallPanelLocalCm.IsValidIndex(Panel)) { Elev.CallPanelLocalCm[Panel] = CallPosCm; }
			// Share the door components' lifetime. This is trim on the
			// wooden jamb, without a second collision surface at the key.
			UStaticMeshComponent* Rim = MakeElevDoorComp(Root.Get(),nullptr,false);
			if (OuterDoorMat) { Rim->SetMaterial(0,OuterDoorMat); }
			Rim->SetRelativeTransform(FTransform(StopRot,
				CallPosCm - OutwardLocal*(FPlate::Lip + .5*FPlate::Depth),
				FVector(FPlate::Width + 2.*FPlate::Border,FPlate::Depth,FPlate::Tall + 2.*FPlate::Border)*.01));
		}
		const double CallYawDeg = FMath::RadiansToDegrees(FMath::Atan2(OutwardLocal.Y, OutwardLocal.X));
		CallMount.LocalTransformCm = FTransform(FRotator(0.0, CallYawDeg, 0.0), CallPosCm, FVector::OneVector);
		CallMount.SizeCm = bWellhouse ? FVector2D(FPlate::Width,FPlate::Tall) : FVector2D(32.0, 46.0);
		CallMount.Label = Stop.Label;
		SiteTerminalMounts.Add(MoveTemp(CallMount));
	}

	// Emit in-cab floor-selector screen mount descriptor on right interior cab wall.
	{
		const FTransform CabXform = ElevatorCabLocalTransform(Elev);
		const FVector CabPanelLocal = !Elev.ScreenInCabCm.IsNearlyZero() ? Elev.ScreenInCabCm
			: Elev.bFittedSalvageCar ? FVector(101., 68.9, 138.)
			: FVector(Elev.CabSizeCm.X * 0.42, Elev.CabDoorFrontOffsetYCm * 0.55, 138.0);
		const FTransform CabPanelInCab(FRotator(0.0, 180.0, 0.0), CabPanelLocal, FVector::OneVector);
		FSiteTerminalMount CabMount;
		CabMount.Kind = FSiteTerminalMount::EKind::ElevatorCab;
		CabMount.TargetIndex = ElevIdx;
		CabMount.StopIndex = Elev.CurrentStopIdx;
		CabMount.OwnerBuildingIdx = INDEX_NONE;
		CabMount.LocalTransformCm = CabPanelInCab * CabXform;
		CabMount.SizeCm = FVector2D(40.0, 62.0);
		CabMount.Label = Elev.ShaftId.IsEmpty() ? FString::Printf(TEXT("ELEVATOR %d"), ElevIdx + 1) : Elev.ShaftId;
		SiteTerminalMounts.Add(MoveTemp(CabMount));
	}

	Elev.Phase = EElevatorPhase::IdleOpen;
	Elev.PhaseElapsedSec = 0.0f;
	Elev.CabDoorOpenAlpha = 1.0f;
	Elev.bCabDoorsBlocking = false;
	UpdateElevatorDoorsVisual(Elev, Elev.CurrentStopIdx, 1.0f, 1.0f);
}

void ASpaceSite::UpdateElevatorDoorsVisual(
	FElevatorRuntime& Elev,
	const int32 ActiveStopIdx,
	const float InnerAlpha,
	const float OuterAlpha)
{
	const float ClampedInner = FMath::Clamp(InnerAlpha, 0.0f, 1.0f);
	const float ClampedOuter = FMath::Clamp(OuterAlpha, 0.0f, 1.0f);
	Elev.CabDoorOpenAlpha = ClampedInner;
	Elev.bCabDoorsBlocking = (ClampedInner < DoorCollisionOpenThreshold);

	const double InnerVis = QuinticEase01(static_cast<double>(ClampedInner));
	const double HalfInnerW = FMath::Max(36.0, Elev.CabDoorWidthCm * 0.5 - 1.5);
	const double InnerSlide = Elev.CabDoorWidthCm * 0.47;
	// The compact tower has a 26 cm door pocket. Retract the panels into
	// the jambs rather than driving a metre of steel through the next room.
	const double InnerWidth = HalfInnerW * (Elev.bFittedSalvageCar ? 1.-.89*InnerVis : 1.);
	const double InnerCenterX = HalfInnerW - InnerWidth*.5
		+ (Elev.bFittedSalvageCar ? 8.*InnerVis : InnerSlide * InnerVis);
	const double InnerLeafH = FMath::Max(180.0, Elev.CabDoorHeightCm - 4.0);
	const FVector InnerScale(InnerWidth * 0.01, 0.07, InnerLeafH * 0.01);
	const FName InnerProfile = Elev.bCabDoorsBlocking ? FName(TEXT("BlockAll")) : FName(TEXT("NoCollision"));

	if (IsValid(Elev.CabDoorL))
	{
		Elev.CabDoorL->SetRelativeLocationAndRotation(
			FVector(-InnerCenterX, Elev.CabDoorFrontOffsetYCm, 0.5 * InnerLeafH),
			FRotator::ZeroRotator);
		Elev.CabDoorL->SetRelativeScale3D(InnerScale);
		Elev.CabDoorL->SetCollisionProfileName(InnerProfile);
	}
	if (IsValid(Elev.CabDoorR))
	{
		Elev.CabDoorR->SetRelativeLocationAndRotation(
			FVector(InnerCenterX, Elev.CabDoorFrontOffsetYCm, 0.5 * InnerLeafH),
			FRotator::ZeroRotator);
		Elev.CabDoorR->SetRelativeScale3D(InnerScale);
		Elev.CabDoorR->SetCollisionProfileName(InnerProfile);
	}

	for (int32 StopIdx = 0; StopIdx < Elev.Stops.Num(); ++StopIdx)
	{
		FElevatorStop& Stop = Elev.Stops[StopIdx];
		const bool bIsActiveStop = (StopIdx == ActiveStopIdx);
		const float TargetOuter = bIsActiveStop ? ClampedOuter : 0.0f;
		Stop.OuterDoorOpenAlpha = TargetOuter;
		Stop.bOuterDoorsBlocking = (TargetOuter < DoorCollisionOpenThreshold);

		const double OuterVis = QuinticEase01(static_cast<double>(TargetOuter));
		const double HalfOuterW = FMath::Max(36.0, Stop.OuterDoorWidthCm * 0.5 - 1.5);
		const double OuterSlide = Stop.OuterDoorWidthCm * 0.47;
		const double OuterWidth = HalfOuterW * (Elev.bFittedSalvageCar ? 1.-.89*OuterVis : 1.);
		const double OuterCenter = HalfOuterW - OuterWidth*.5
			+ (Elev.bFittedSalvageCar ? 8.*OuterVis : OuterSlide * OuterVis);
		const double OuterLeafH = FMath::Max(180.0, Stop.OuterDoorHeightCm - 4.0);
		const double OuterYaw = FMath::RadiansToDegrees(FMath::Atan2(Stop.OuterTangentLocal.Y, Stop.OuterTangentLocal.X));
		const FRotator OuterRot(0.0, OuterYaw, 0.0);
		const FVector OuterScale(OuterWidth * 0.01, 0.09, OuterLeafH * 0.01);
		const FName OuterProfile = Stop.bOuterDoorsBlocking ? FName(TEXT("BlockAll")) : FName(TEXT("NoCollision"));

		const FVector OuterLPos(
			Stop.OuterPortalCenterLocalCm.X - Stop.OuterTangentLocal.X * OuterCenter,
			Stop.OuterPortalCenterLocalCm.Y - Stop.OuterTangentLocal.Y * OuterCenter,
			Stop.OuterPortalCenterLocalCm.Z + 0.5 * OuterLeafH);
		const FVector OuterRPos(
			Stop.OuterPortalCenterLocalCm.X + Stop.OuterTangentLocal.X * OuterCenter,
			Stop.OuterPortalCenterLocalCm.Y + Stop.OuterTangentLocal.Y * OuterCenter,
			Stop.OuterPortalCenterLocalCm.Z + 0.5 * OuterLeafH);

		if (IsValid(Stop.OuterDoorL))
		{
			Stop.OuterDoorL->SetRelativeLocationAndRotation(OuterLPos, OuterRot);
			Stop.OuterDoorL->SetRelativeScale3D(OuterScale);
			Stop.OuterDoorL->SetCollisionProfileName(OuterProfile);
		}
		if (IsValid(Stop.OuterDoorR))
		{
			Stop.OuterDoorR->SetRelativeLocationAndRotation(OuterRPos, OuterRot);
			Stop.OuterDoorR->SetRelativeScale3D(OuterScale);
			Stop.OuterDoorR->SetCollisionProfileName(OuterProfile);
		}
		if (IsValid(Stop.TransomLed))
		{
			const double TransomW = FMath::Clamp(Stop.OuterDoorWidthCm * 0.84, 90.0, 240.0);
			const FVector TransomPos(
				Stop.OuterPortalCenterLocalCm.X,
				Stop.OuterPortalCenterLocalCm.Y,
				Stop.OuterPortalCenterLocalCm.Z + Stop.OuterDoorHeightCm + 9.0);
			Stop.TransomLed->SetRelativeLocationAndRotation(TransomPos, OuterRot);
			Stop.TransomLed->SetRelativeScale3D(FVector(TransomW * 0.01, 0.08, 0.07));
		}

		ESiteDoorLedState DesiredLed = ESiteDoorLedState::Locked;
		if (bIsActiveStop && Elev.Phase == EElevatorPhase::IdleOpen)
		{
			DesiredLed = ESiteDoorLedState::OpenUnlocked;
		}
		else if (bIsActiveStop || (Elev.bMoving && StopIdx == Elev.TargetStopIdx))
		{
			DesiredLed = ESiteDoorLedState::Moving;
		}
		ApplyDoorLedMaterial(Stop.TransomLed.Get(), Stop.TransomLedState, DesiredLed);
	}
}

void ASpaceSite::BuildElevators(const TSharedPtr<FJsonObject>& Report)
{
	for (UStaticMeshComponent* OldDoor : ElevatorDoorMeshes)
	{
		if (IsValid(OldDoor))
		{
			OldDoor->DestroyComponent();
		}
	}
	ElevatorDoorMeshes.Reset();
	for (UStaticMeshComponent* OldCab : ElevatorCabMeshes)
	{
		if (IsValid(OldCab))
		{
			OldCab->DestroyComponent();
		}
	}
	ElevatorCabMeshes.Reset();
	ElevatorRuntimes.Reset();
	SiteTerminalMounts.RemoveAll([](const FSiteTerminalMount& Mount)
	{
		return Mount.Kind == FSiteTerminalMount::EKind::ElevatorCab
			|| Mount.Kind == FSiteTerminalMount::EKind::ElevatorCall;
	});
	SetActorTickEnabled(HasMovingSlidingDoor() || bHasCityInteriorManifest || OrbitalShuttle.IsValid() || !People.IsEmpty());

	const TArray<TSharedPtr<FJsonValue>>* ElevEntries = nullptr;
	if (!Report.IsValid() || !Report->TryGetArrayField(TEXT("elevators"), ElevEntries) || ElevEntries->IsEmpty())
	{
		return;
	}

	for (const TSharedPtr<FJsonValue>& Entry : *ElevEntries)
	{
		const TSharedPtr<FJsonObject> Obj = Entry.IsValid() ? Entry->AsObject() : nullptr;
		if (!Obj.IsValid())
		{
			continue;
		}
		FElevatorRuntime Elev;
		Obj->TryGetStringField(TEXT("shaft_id"), Elev.ShaftId);
		Obj->TryGetStringField(TEXT("domain"), Elev.Domain);
		Obj->TryGetStringField(TEXT("style"), Elev.Style);

		double SpeedMps = 4.5;
		if (Obj->TryGetNumberField(TEXT("speed_mps"), SpeedMps))
		{
			Elev.SpeedCmPerSec = FMath::Max(SpeedMps, 0.5) * 100.0;
		}

		FVector CabSizeM(2.9, 2.9, 3.1);
		if (Triple(Obj, TEXT("cab_size_m"), CabSizeM))
		{
			Elev.CabSizeCm = FVector(
				FMath::Max(CabSizeM.X, 1.0),
				FMath::Max(CabSizeM.Y, 1.0),
				FMath::Max(CabSizeM.Z, 2.0)) * 100.0;
		}

		Obj->TryGetNumberField(TEXT("cab_yaw_deg"), Elev.CabYawDeg);
		Obj->TryGetBoolField(TEXT("mount_call_panels"), Elev.bMountAtPanel);
		FVector Screen;
		if (Triple(Obj, TEXT("cab_panel_m"), Screen))
		{
			Elev.ScreenInCabCm = SiteLocalCm(Screen, bIsModularV2);
		}

		FVector CabPosM = FVector::ZeroVector;
		const bool bHasCabPos = Triple(Obj, TEXT("cab_pos"), CabPosM);
		Elev.CabOriginLocalCm = SiteLocalCm(CabPosM, bIsModularV2);

		const TArray<TSharedPtr<FJsonValue>>* StopArr = nullptr;
		if (Obj->TryGetArrayField(TEXT("stops"), StopArr))
		{
			for (int32 i = 0; i < StopArr->Num(); ++i)
			{
				const TSharedPtr<FJsonObject> StopObj = (*StopArr)[i].IsValid() ? (*StopArr)[i]->AsObject() : nullptr;
				if (!StopObj.IsValid())
				{
					continue;
				}
				FElevatorStop Stop;
				double FloorNum = static_cast<double>(i);
				StopObj->TryGetNumberField(TEXT("floor_idx"), FloorNum);
				Stop.FloorIdx = FMath::RoundToInt32(FloorNum);
				if (!StopObj->TryGetStringField(TEXT("label"), Stop.Label) || Stop.Label.IsEmpty())
				{
					Stop.Label = FString::Printf(TEXT("L%d"), Stop.FloorIdx);
				}
				StopObj->TryGetNumberField(TEXT("z_m"), Stop.ZLocalM);
				FVector PortalM;
				if (Triple(StopObj, TEXT("portal_pos"), PortalM))
				{
					Stop.PortalLocalCm = SiteLocalCm(PortalM, bIsModularV2);
				}
				else
				{
					Stop.PortalLocalCm = FVector(Elev.CabOriginLocalCm.X, Elev.CabOriginLocalCm.Y, Stop.ZLocalM * 100.0);
				}
				FVector DoorFacing;
				if (Triple(StopObj, TEXT("door_facing"), DoorFacing)
					&& FVector2D(DoorFacing.X, DoorFacing.Y).SizeSquared() > 1.0e-6)
				{
					double Yaw = FMath::RadiansToDegrees(FMath::Atan2(DoorFacing.X, -DoorFacing.Y));
					Yaw = FMath::Fmod(Yaw, 360.0);
					if (Yaw < 0.0)
					{
						Yaw += 360.0;
					}
					Stop.DoorFacingYawDeg = Yaw;
					Stop.bHasDoorFacing = true;
				}
				Elev.Stops.Add(MoveTemp(Stop));
			}
		}

		// Fallback if only compact stops_z_m was authored.
		if (Elev.Stops.IsEmpty())
		{
			const TArray<TSharedPtr<FJsonValue>>* StopsZArr = nullptr;
			if (Obj->TryGetArrayField(TEXT("stops_z_m"), StopsZArr))
			{
				for (int32 i = 0; i < StopsZArr->Num(); ++i)
				{
					if (!(*StopsZArr)[i].IsValid())
					{
						continue;
					}
					FElevatorStop Stop;
					Stop.FloorIdx = i;
					Stop.Label = FString::Printf(TEXT("L%d"), i + 1);
					Stop.ZLocalM = (*StopsZArr)[i]->AsNumber();
					Stop.PortalLocalCm = FVector(Elev.CabOriginLocalCm.X, Elev.CabOriginLocalCm.Y, Stop.ZLocalM * 100.0);
					Elev.Stops.Add(MoveTemp(Stop));
				}
			}
		}

		if (Elev.Stops.IsEmpty())
		{
			continue;
		}

		// Start cab at the stop matching cab_pos.Z (defaults to Stops[0]).
		int32 StartIdx = 0;
		if (bHasCabPos)
		{
			double BestZDiff = TNumericLimits<double>::Max();
			for (int32 i = 0; i < Elev.Stops.Num(); ++i)
			{
				const double Diff = FMath::Abs(Elev.Stops[i].ZLocalM - CabPosM.Z);
				if (Diff < BestZDiff)
				{
					BestZDiff = Diff;
					StartIdx = i;
				}
			}
		}
		Elev.CurrentStopIdx = StartIdx;
		Elev.TargetStopIdx = StartIdx;
		Elev.CurrentZLocalCm = Elev.Stops[StartIdx].ZLocalM * 100.0;
		Elev.StartZLocalCm = Elev.CurrentZLocalCm;
		Elev.CabOriginLocalCm.Z = Elev.CurrentZLocalCm;
		Elev.CurrentYawDeg = Elev.Stops[StartIdx].bHasDoorFacing ? Elev.Stops[StartIdx].DoorFacingYawDeg : Elev.CabYawDeg;
		Elev.StartYawDeg = Elev.CurrentYawDeg;
		Elev.TargetYawDeg = Elev.CurrentYawDeg;
		Elev.bMoving = false;

		const TArray<TSharedPtr<FJsonValue>>* PanelArr = nullptr;
		if (Obj->TryGetArrayField(TEXT("call_panels"), PanelArr))
		{
			for (const TSharedPtr<FJsonValue>& PanelVal : *PanelArr)
			{
				const TSharedPtr<FJsonObject> PanelObj = PanelVal.IsValid() ? PanelVal->AsObject() : nullptr;
				FVector PanelPosM;
				if (!PanelObj.IsValid() || !Triple(PanelObj, TEXT("pos"), PanelPosM))
				{
					continue;
				}
				const FVector PanelLocalCm = SiteLocalCm(PanelPosM, bIsModularV2);
				int32 MatchedStopIdx = INDEX_NONE;
				double FloorNum = 0.0;
				if (PanelObj->TryGetNumberField(TEXT("floor_idx"), FloorNum))
				{
					const int32 FloorIdx = FMath::RoundToInt32(FloorNum);
					for (int32 i = 0; i < Elev.Stops.Num(); ++i)
					{
						if (Elev.Stops[i].FloorIdx == FloorIdx)
						{
							MatchedStopIdx = i;
							break;
						}
					}
				}
				if (MatchedStopIdx == INDEX_NONE)
				{
					double BestDiff = TNumericLimits<double>::Max();
					for (int32 i = 0; i < Elev.Stops.Num(); ++i)
					{
						const double Diff = FMath::Abs((PanelPosM.Z - 1.38) - Elev.Stops[i].ZLocalM);
						if (Diff < BestDiff)
						{
							BestDiff = Diff;
							MatchedStopIdx = i;
						}
					}
				}
				Elev.CallPanelLocalCm.Add(PanelLocalCm);
				Elev.CallPanelFloorIdx.Add(FMath::Max(MatchedStopIdx, 0));
			}
		}
		if (Elev.CallPanelLocalCm.IsEmpty())
		{
			for (int32 i = 0; i < Elev.Stops.Num(); ++i)
			{
				Elev.CallPanelLocalCm.Add(Elev.Stops[i].PortalLocalCm + FVector(0.0, 0.0, 138.0));
				Elev.CallPanelFloorIdx.Add(i);
			}
		}

		// Load cab StaticMesh if imported; gracefully proceed headless/mesh-less if not yet imported on a dev box.
		UStaticMesh* LoadedCabMesh = nullptr;
		FString CabMeshRaw;
		FString ResolvedCabPath;
		if (Obj->TryGetStringField(TEXT("cab_ue_static_mesh"), CabMeshRaw)
			&& ResolveDirectMeshPath(CabMeshRaw, ResolvedCabPath))
		{
			LoadedCabMesh = LoadObject<UStaticMesh>(nullptr, *ResolvedCabPath);
		}
		else if (!CabMeshRaw.IsEmpty())
		{
			UE_LOG(LogTemp, Display, TEXT("[site:elev] cab mesh not yet imported (%s); tracking physicalized cab state for '%s'"),
				*CabMeshRaw, *Elev.ShaftId);
		}

		UStaticMeshComponent* CabComp = NewObject<UStaticMeshComponent>(this);
		CabComp->SetupAttachment(Root);
		CabComp->SetMobility(EComponentMobility::Movable);
		if (LoadedCabMesh)
		{
			CabComp->SetStaticMesh(LoadedCabMesh);
		}
		CabComp->SetCollisionProfileName(TEXT("BlockAll"));
		CabComp->SetCanEverAffectNavigation(false);
		Elev.CabMesh = CabComp;
		CabComp->SetRelativeTransform(FitElevatorCabVisualTransform(ElevatorCabLocalTransform(Elev), CabComp, Elev.CabSizeCm));
		if (GetWorld())
		{
			CabComp->RegisterComponent();
		}
		ElevatorCabMeshes.Add(CabComp);
		ElevatorRuntimes.Add(MoveTemp(Elev));
		BuildElevatorDoorsAndMounts(ElevatorRuntimes.Num() - 1);
	}
}

bool ASpaceSite::HasMovingElevator() const
{
	for (const FElevatorRuntime& Elev : ElevatorRuntimes)
	{
		if (Elev.bMoving)
		{
			return true;
		}
	}
	return false;
}

bool ASpaceSite::IsInsideElevator(const FVector& WorldPosCm) const
{
	if (ElevatorRuntimes.IsEmpty())
	{
		return false;
	}
	const FVector LocalPosCm = GetActorTransform().InverseTransformPositionNoScale(WorldPosCm);
	for (const FElevatorRuntime& Elev : ElevatorRuntimes)
	{
		if (IsPointInsideElevatorCab(Elev, LocalPosCm))
		{
			return true;
		}
	}
	return false;
}

bool ASpaceSite::FindNearbyElevator(const FVector& WorldPosCm, int32& OutElevIdx, int32& OutNextStopIdx, FString& OutPrompt,
	const ASpaceCharacter* Observer) const
{
	OutElevIdx = INDEX_NONE;
	OutNextStopIdx = INDEX_NONE;
	OutPrompt.Reset();
	if (ElevatorRuntimes.IsEmpty())
	{
		return false;
	}

	const FVector LocalPosCm = GetActorTransform().InverseTransformPositionNoScale(WorldPosCm);

	// Priority 1: Standing inside an elevator cab -> cycle to the next floor stop.
	for (int32 ElevIdx = 0; ElevIdx < ElevatorRuntimes.Num(); ++ElevIdx)
	{
		const FElevatorRuntime& Elev = ElevatorRuntimes[ElevIdx];
		if (Elev.Stops.Num() < 2)
		{
			continue;
		}
		if (IsPointInsideElevatorCab(Elev, LocalPosCm))
		{
			if (Elev.bMoving)
			{
				return false;
			}
			const int32 CurIdx = FMath::Clamp(Elev.CurrentStopIdx, 0, Elev.Stops.Num() - 1);
			const int32 NextIdx = (CurIdx + 1) % Elev.Stops.Num();
			const FElevatorStop& NextStop = Elev.Stops[NextIdx];
			OutElevIdx = ElevIdx;
			OutNextStopIdx = NextIdx;
			OutPrompt = FString::Printf(TEXT("ELEVATOR -> %s%s"),
				*NextStop.Label, *FormatElevatorHeightSuffix(NextStop.Label, NextStop.ZLocalM));
			return true;
		}
	}

	// Priority 2: Standing near any floor call panel or landing portal -> summon cab to this floor
	// if elsewhere, or send/ride to the next stop if the cab is already waiting at this floor.
	constexpr double CallReachCm = 260.0;
	double BestDistSq = FMath::Square(CallReachCm);
	for (int32 ElevIdx = 0; ElevIdx < ElevatorRuntimes.Num(); ++ElevIdx)
	{
		const FElevatorRuntime& Elev = ElevatorRuntimes[ElevIdx];
		if (Elev.Stops.Num() < 2 || Elev.bMoving)
		{
			continue;
		}
		const int32 PanelCount = FMath::Min(Elev.CallPanelLocalCm.Num(), Elev.CallPanelFloorIdx.Num());
		for (int32 PanelIdx = 0; PanelIdx < PanelCount; ++PanelIdx)
		{
			const int32 StopIdx = Elev.CallPanelFloorIdx[PanelIdx];
			if (!Elev.Stops.IsValidIndex(StopIdx))
			{
				continue;
			}
			const FElevatorStop& Stop = Elev.Stops[StopIdx];
			// An exterior call plate is never a destination selector. Step
			// into a waiting cab to choose a floor from its interior.
			if (Elev.bMountAtPanel && Elev.CurrentStopIdx==StopIdx) { continue; }
			const double FloorZCm = Stop.ZLocalM * 100.0;
			const double DzFromFloor = LocalPosCm.Z - FloorZCm;
			if (DzFromFloor < -60.0 || DzFromFloor > 260.0)
			{
				continue;
			}
			const double PanelDistSq = FVector::DistSquared2D(LocalPosCm, Elev.CallPanelLocalCm[PanelIdx]);
			const double PortalDistSq = FVector::DistSquared2D(LocalPosCm, Stop.PortalLocalCm);
			const double DistSq = FMath::Min(PanelDistSq, PortalDistSq);
			if (Observer && DistSq < BestDistSq)
			{
				const FVector Outward = FVector::CrossProduct(FVector::UpVector, Stop.OuterTangentLocal);
				const FVector Button = Stop.OuterPortalCenterLocalCm + Stop.OuterTangentLocal * (Stop.OuterDoorWidthCm * .5 + 28.)
					+ Outward * 6. + FVector(0., 0., 138.);
				if (FVector::DotProduct(LocalPosCm-Stop.OuterPortalCenterLocalCm, Outward) < -18.
					|| (!SiteInteraction::Visible(*this, Observer, Elev.CallPanelLocalCm[PanelIdx])
						&& !SiteInteraction::Visible(*this, Observer, Stop.OuterPortalCenterLocalCm + FVector(0., 0., 149.))
						&& !SiteInteraction::Visible(*this, Observer, Button)))
				{
					continue;
				}
			}
			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				OutElevIdx = ElevIdx;
				if (Elev.CurrentStopIdx != StopIdx)
				{
					OutNextStopIdx = StopIdx;
					OutPrompt = FString::Printf(TEXT("CALL ELEVATOR -> %s%s"),
						*Stop.Label, *FormatElevatorHeightSuffix(Stop.Label, Stop.ZLocalM));
				}
				else
				{
					const int32 NextIdx = (StopIdx + 1) % Elev.Stops.Num();
					const FElevatorStop& NextStop = Elev.Stops[NextIdx];
					OutNextStopIdx = NextIdx;
					OutPrompt = FString::Printf(TEXT("ELEVATOR -> %s%s"),
						*NextStop.Label, *FormatElevatorHeightSuffix(NextStop.Label, NextStop.ZLocalM));
				}
			}
		}
	}
	return OutElevIdx != INDEX_NONE;
}

bool ASpaceSite::ActivateElevator(const int32 ElevIdx, const int32 TargetStopIdx)
{
	if (!ElevatorRuntimes.IsValidIndex(ElevIdx))
	{
		return false;
	}
	FElevatorRuntime& Elev = ElevatorRuntimes[ElevIdx];
	if (!Elev.Stops.IsValidIndex(TargetStopIdx))
	{
		return false;
	}
	const double GoalZCm = Elev.Stops[TargetStopIdx].ZLocalM * 100.0;
	const double GoalYawDeg = Elev.Stops[TargetStopIdx].bHasDoorFacing
		? Elev.Stops[TargetStopIdx].DoorFacingYawDeg
		: Elev.CabYawDeg;
	const double DistCm = FMath::Abs(GoalZCm - Elev.CurrentZLocalCm);

	if (!Elev.bMoving && Elev.CurrentStopIdx == TargetStopIdx && DistCm < 0.5)
	{
		Elev.CurrentZLocalCm = GoalZCm;
		Elev.CurrentYawDeg = GoalYawDeg;
		if (Elev.CabMesh)
		{
			Elev.CabMesh->SetRelativeTransform(
				FitElevatorCabVisualTransform(ElevatorCabLocalTransform(Elev), Elev.CabMesh.Get(), Elev.CabSizeCm),
				false, nullptr, ETeleportType::TeleportPhysics);
		}
		return false;
	}

	double UnusedAccel = 0.0;
	Elev.StartZLocalCm = Elev.CurrentZLocalCm;
	Elev.TargetStopIdx = TargetStopIdx;
	Elev.StartYawDeg = Elev.CurrentYawDeg;
	Elev.TargetYawDeg = GoalYawDeg;
	Elev.TravelElapsedSec = 0.0;
	ComputeElevatorProfile(DistCm, Elev.SpeedCmPerSec, UnusedAccel, Elev.TravelDurationSec);
	if (Elev.Phase == EElevatorPhase::IdleOpen || Elev.CabDoorOpenAlpha > 0.01f)
	{
		Elev.Phase = EElevatorPhase::DoorsClosing;
		Elev.PhaseElapsedSec = 0.0f;
	}
	else
	{
		Elev.Phase = EElevatorPhase::Moving;
		Elev.PhaseElapsedSec = 0.0f;
	}
	Elev.bMoving = true;
	SetActorTickEnabled(true);

	UE_LOG(LogTemp, Display, TEXT("[site:elev] %s -> stop %d (%s, %.1fm -> %.1fm, %.2fs)"),
		*Elev.ShaftId, TargetStopIdx, *Elev.Stops[TargetStopIdx].Label,
		Elev.StartZLocalCm * 0.01, GoalZCm * 0.01, Elev.TravelDurationSec);
	return true;
}

bool ASpaceSite::CommandElevatorToStop(const int32 ElevIdx, const int32 StopIdx)
{
	return ActivateElevator(ElevIdx, StopIdx);
}

bool ASpaceSite::GetElevatorTelemetry(
	const int32 ElevIdx,
	FString& OutTitle,
	int32& OutCurrentStop,
	int32& OutTargetStop,
	int32& OutPhase,
	float& OutDoorOpenAlpha,
	float& OutProgress01,
	TArray<FString>& OutStopLabels,
	TArray<double>& OutStopElevationsM) const
{
	if (!ElevatorRuntimes.IsValidIndex(ElevIdx))
	{
		return false;
	}
	const FElevatorRuntime& Elev = ElevatorRuntimes[ElevIdx];
	OutTitle = Elev.ShaftId.IsEmpty() ? FString::Printf(TEXT("ELEVATOR %d"), ElevIdx + 1) : Elev.ShaftId;
	OutCurrentStop = Elev.CurrentStopIdx;
	OutTargetStop = Elev.TargetStopIdx;
	OutPhase = static_cast<int32>(Elev.Phase);
	OutDoorOpenAlpha = Elev.CabDoorOpenAlpha;

	if (Elev.Phase == EElevatorPhase::DoorsClosing || Elev.Phase == EElevatorPhase::DepartLock)
	{
		OutProgress01 = 0.0f;
	}
	else if (Elev.Phase == EElevatorPhase::Moving && Elev.Stops.IsValidIndex(Elev.TargetStopIdx))
	{
		const double GoalZCm = Elev.Stops[Elev.TargetStopIdx].ZLocalM * 100.0;
		const double TotalDistCm = FMath::Abs(GoalZCm - Elev.StartZLocalCm);
		OutProgress01 = (TotalDistCm > 1.0e-3)
			? static_cast<float>(FMath::Clamp(FMath::Abs(Elev.CurrentZLocalCm - Elev.StartZLocalCm) / TotalDistCm, 0.0, 1.0))
			: 1.0f;
	}
	else
	{
		OutProgress01 = 1.0f;
	}

	OutStopLabels.Reset(Elev.Stops.Num());
	OutStopElevationsM.Reset(Elev.Stops.Num());
	for (const FElevatorStop& Stop : Elev.Stops)
	{
		OutStopLabels.Add(Stop.Label);
		OutStopElevationsM.Add(Stop.ZLocalM);
	}
	return true;
}

void ASpaceSite::StepElevators(const float DeltaSeconds)
{
	if (DeltaSeconds <= 0.f || ElevatorRuntimes.IsEmpty())
	{
		return;
	}
	const double Dt = FMath::Min(static_cast<double>(DeltaSeconds), 1.0);
	const float DtF = static_cast<float>(Dt);
	const FTransform SiteTransform = GetActorTransform();
	const FVector SiteUp = GetActorUpVector();

	for (FElevatorRuntime& Elev : ElevatorRuntimes)
	{
		if (!Elev.bMoving)
		{
			continue;
		}
		if (!Elev.Stops.IsValidIndex(Elev.TargetStopIdx))
		{
			Elev.bMoving = false;
			Elev.Phase = EElevatorPhase::IdleOpen;
			continue;
		}

		// Track A1-Site 6-phase door-interlocked elevator FSM:
		// DoorsClosing (0.65s) -> DepartLock (0.15s) -> Moving (C^2 S-curve) -> ArriveSettle (0.15s) -> DoorsOpening (0.65s) -> IdleOpen.
		// Cab Z NEVER changes unless all inner cab & outer shaft doors are 100% sealed (alpha == 0.0, BlockAll).
		if (Elev.Phase == EElevatorPhase::DoorsClosing)
		{
			Elev.PhaseElapsedSec += DtF;
			constexpr float CloseLeadSec = 0.06f;
			const float SpanSec = FMath::Max(ElevDoorsCloseSec - CloseLeadSec, 0.05f);
			const float OuterAlpha = 1.0f - FMath::Clamp(Elev.PhaseElapsedSec / SpanSec, 0.0f, 1.0f);
			const float InnerAlpha = 1.0f - FMath::Clamp((Elev.PhaseElapsedSec - CloseLeadSec) / SpanSec, 0.0f, 1.0f);
			if (Elev.PhaseElapsedSec >= ElevDoorsCloseSec)
			{
				UpdateElevatorDoorsVisual(Elev, INDEX_NONE, 0.0f, 0.0f);
				Elev.Phase = EElevatorPhase::DepartLock;
				Elev.PhaseElapsedSec = 0.0f;
			}
			else
			{
				UpdateElevatorDoorsVisual(Elev, Elev.CurrentStopIdx, InnerAlpha, OuterAlpha);
			}
			continue;
		}

		if (Elev.Phase == EElevatorPhase::DepartLock)
		{
			Elev.PhaseElapsedSec += DtF;
			UpdateElevatorDoorsVisual(Elev, INDEX_NONE, 0.0f, 0.0f);
			if (Elev.PhaseElapsedSec >= ElevDepartLockSec)
			{
				Elev.Phase = EElevatorPhase::Moving;
				Elev.PhaseElapsedSec = 0.0f;
				Elev.TravelElapsedSec = 0.0;
			}
			continue;
		}

		if (Elev.Phase == EElevatorPhase::ArriveSettle)
		{
			Elev.PhaseElapsedSec += DtF;
			UpdateElevatorDoorsVisual(Elev, INDEX_NONE, 0.0f, 0.0f);
			if (Elev.PhaseElapsedSec >= ElevArriveSettleSec)
			{
				Elev.Phase = EElevatorPhase::DoorsOpening;
				Elev.PhaseElapsedSec = 0.0f;
			}
			continue;
		}

		if (Elev.Phase == EElevatorPhase::DoorsOpening)
		{
			Elev.PhaseElapsedSec += DtF;
			constexpr float OpenLeadSec = 0.06f;
			const float SpanSec = FMath::Max(ElevDoorsOpenSec - OpenLeadSec, 0.05f);
			const float InnerAlpha = FMath::Clamp(Elev.PhaseElapsedSec / SpanSec, 0.0f, 1.0f);
			const float OuterAlpha = FMath::Clamp((Elev.PhaseElapsedSec - OpenLeadSec) / SpanSec, 0.0f, 1.0f);
			if (Elev.PhaseElapsedSec >= ElevDoorsOpenSec)
			{
				Elev.Phase = EElevatorPhase::IdleOpen;
				Elev.PhaseElapsedSec = 0.0f;
				Elev.bMoving = false;
				UpdateElevatorDoorsVisual(Elev, Elev.CurrentStopIdx, 1.0f, 1.0f);
			}
			else
			{
				UpdateElevatorDoorsVisual(Elev, Elev.CurrentStopIdx, InnerAlpha, OuterAlpha);
			}
			continue;
		}

		if (Elev.Phase != EElevatorPhase::Moving)
		{
			Elev.bMoving = false;
			continue;
		}

		// Active vertical transit (strictly sealed doors across all stops).
		const double PrevZCm = Elev.CurrentZLocalCm;
		const FTransform PrevCabLocal = ElevatorCabLocalTransform(Elev);
		const double GoalZCm = Elev.Stops[Elev.TargetStopIdx].ZLocalM * 100.0;
		const double TotalDistCm = FMath::Abs(GoalZCm - Elev.StartZLocalCm);
		const double Dir = GoalZCm >= Elev.StartZLocalCm ? 1.0 : -1.0;

		Elev.TravelElapsedSec += Dt;
		const double TraveledCm = EvaluateElevatorDistance(TotalDistCm, Elev.SpeedCmPerSec, Elev.TravelElapsedSec);
		const bool bArrived = Elev.TravelElapsedSec >= Elev.TravelDurationSec
			|| FMath::Abs(TotalDistCm - TraveledCm) < 0.05;

		if (bArrived)
		{
			Elev.CurrentZLocalCm = GoalZCm;
			Elev.CurrentYawDeg = Elev.TargetYawDeg;
			Elev.CurrentStopIdx = Elev.TargetStopIdx;
			Elev.Phase = EElevatorPhase::ArriveSettle;
			Elev.PhaseElapsedSec = 0.0f;
		}
		else
		{
			Elev.CurrentZLocalCm = Elev.StartZLocalCm + Dir * TraveledCm;
			const double Alpha = TotalDistCm > 1.0e-3 ? FMath::Clamp(TraveledCm / TotalDistCm, 0.0, 1.0) : 1.0;
			const double YawAlpha = QuinticEase01(Alpha);
			const double DeltaYaw = FMath::FindDeltaAngleDegrees(Elev.StartYawDeg, Elev.TargetYawDeg);
			Elev.CurrentYawDeg = Elev.StartYawDeg + DeltaYaw * YawAlpha;
		}

		const double DeltaZCm = Elev.CurrentZLocalCm - PrevZCm;
		const FTransform NewCabLocal = ElevatorCabLocalTransform(Elev);

		// Collect any characters / NPCs standing inside the cab before moving it so we carry them smoothly.
		TArray<AActor*> Riders;
		if (UWorld* World = GetWorld(); World && FMath::Abs(DeltaZCm) > 1.0e-4)
		{
			const FTransform PrevCabWorld = PrevCabLocal * SiteTransform;
			const double HalfX = Elev.CabSizeCm.X * 0.5;
			const double HalfY = Elev.CabSizeCm.Y * 0.5;
			auto CollectIfInside = [&](AActor* Actor)
			{
				if (!IsValid(Actor))
				{
					return;
				}
				const FVector CabLocal = PrevCabWorld.InverseTransformPositionNoScale(Actor->GetActorLocation());
				if (FMath::Abs(CabLocal.X) <= HalfX
					&& FMath::Abs(CabLocal.Y) <= HalfY
					&& CabLocal.Z >= -20.0
					&& CabLocal.Z <= Elev.CabSizeCm.Z - 10.0)
				{
					Riders.Add(Actor);
				}
			};
			for (TActorIterator<ASpaceCharacter> It(World); It; ++It)
			{
				if (!It->IsRiding())
				{
					CollectIfInside(*It);
				}
			}
			for (TActorIterator<ASpaceNpc> It(World); It; ++It)
			{
				CollectIfInside(*It);
			}
		}

		const FVector WorldDelta = SiteUp * DeltaZCm;
		auto CarryRiders = [&Riders, &WorldDelta]()
		{
			for (AActor* Rider : Riders)
			{
				if (IsValid(Rider))
				{
					Rider->SetActorLocation(Rider->GetActorLocation() + WorldDelta, false, nullptr, ETeleportType::TeleportPhysics);
				}
			}
		};

		const FTransform NewCabVisual = FitElevatorCabVisualTransform(NewCabLocal, Elev.CabMesh.Get(), Elev.CabSizeCm);
		if (DeltaZCm > 0.0)
		{
			// Ascending: lift riders first so the rising cab floor never clips their capsule.
			CarryRiders();
			if (Elev.CabMesh)
			{
				Elev.CabMesh->SetRelativeTransform(NewCabVisual, false, nullptr, ETeleportType::TeleportPhysics);
			}
		}
		else
		{
			// Descending: lower cab floor first, then carry riders cleanly downward with zero drop jitter.
			if (Elev.CabMesh)
			{
				Elev.CabMesh->SetRelativeTransform(NewCabVisual, false, nullptr, ETeleportType::TeleportPhysics);
			}
			CarryRiders();
		}

		// Sync CharacterMovement's cached base location so UpdateBasedMovement() never double-applies cab delta.
		for (AActor* Rider : Riders)
		{
			if (ASpaceCharacter* Char = Cast<ASpaceCharacter>(Rider))
			{
				if (Elev.CabMesh && Char->GetMovementBaseObject() == Elev.CabMesh.Get())
				{
					if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
					{
						Move->SaveBaseLocation();
					}
				}
			}
		}
	}

	if (!HasMovingElevator() && !HasMovingSlidingDoor() && !bHasCityInteriorManifest && !OrbitalShuttle && People.IsEmpty())
	{
		SetActorTickEnabled(false);
	}
}

bool ASpaceSite::HasRainPost(int32 Index) const
{
	return WaterGuild && WaterGuild->AtPost(Index) && Spots.IsValidIndex(Index);
}

FString ASpaceSite::InteractPrompt(const ASpaceCharacter& By) const
{
	if (By.IsCarrying())
	{
		return FString();
	}
	if (OrbitalShuttle)
	{
		const FString Service = OrbitalShuttle->Prompt(*this, By);
		if (!Service.IsEmpty()) { return Service; }
	}
	if (GuestHouses)
	{
		const FString Visit = GuestHouses->Prompt(*this, By);
		if (!Visit.IsEmpty()) { return Visit; }
	}
	if (WorkingStreets)
	{
		const FString Offer=WorkingStreets->Prompt(*this,By);
		if (!Offer.IsEmpty()) { return Offer; }
	}
	if (ArcadeShops)
	{
		const FString Sale=ArcadeShops->Prompt(*this,By);
		if (!Sale.IsEmpty()) { return Sale; }
	}
	if (WaterGuild)
	{
		const FString Job=WaterGuild->Prompt(*this,By);
		if (!Job.IsEmpty()) { return Job; }
	}
	if (MarketRun)
	{
		const FString Card = MarketRun->Prompt(*this, By);
		if (!Card.IsEmpty()) { return Card; }
	}
	if (NextTransit && ClearedPlanet.IsValid())
	{
		const FString Ticket = NextTransit->Prompt(*this, By);
		if (!Ticket.IsEmpty()) { return Ticket; }
	}
	int32 ElevIdx = INDEX_NONE;
	int32 NextStopIdx = INDEX_NONE;
	FString Prompt;
	if (FindNearbyElevator(By.GetActorLocation(), ElevIdx, NextStopIdx, Prompt, &By))
	{
		return Prompt;
	}
	int32 DoorIdx = INDEX_NONE;
	if (FindNearbyManualSlidingDoor(By.GetActorLocation(), DoorIdx, Prompt, &By))
	{
		return Prompt;
	}
	return FString();
}

void ASpaceSite::Interact(ASpaceCharacter& By)
{
	if (By.IsCarrying())
	{
		return;
	}
	if (HasShuttleGate())
	{
		if (auto* Line=FSpaceShuttle::For(By); Line && Line->Use(*this,By)) { return; }
	}
	if (OrbitalShuttle && OrbitalShuttle->Request(*this, By)) { return; }
	if (GuestHouses && GuestHouses->Request(*this, By)) { return; }
	if (WaterGuild && WaterGuild->Request(*this,By)) { return; }
	if (WorkingStreets && WorkingStreets->Request(*this,By)) { return; }
	if (ArcadeShops && ArcadeShops->Request(*this,By)) { return; }
	if (MarketRun && MarketRun->Request(*this, By)) { return; }
	if (NextTransit && ClearedPlanet.IsValid() && NextTransit->Depart(*this, By))
	{
		return;
	}
	int32 ElevIdx = INDEX_NONE;
	int32 NextStopIdx = INDEX_NONE;
	FString Prompt;
	if (FindNearbyElevator(By.GetActorLocation(), ElevIdx, NextStopIdx, Prompt, &By))
	{
		ActivateElevator(ElevIdx, NextStopIdx);
		return;
	}
	int32 DoorIdx = INDEX_NONE;
	if (FindNearbyManualSlidingDoor(By.GetActorLocation(), DoorIdx, Prompt, &By))
	{
		ToggleSlidingDoor(DoorIdx);
	}
}

bool ASpaceSite::Approach(FVector& OutAtCm, FVector& OutFaceCm) const
{
	OutAtCm = ApproachAtCm;
	OutFaceCm = ApproachFaceCm;
	return bHasApproach;
}

bool ASpaceSite::PlayerSpot(const FString& Key, FVector& OutAtCm, FVector& OutFacing) const
{
	if (const FSpot* Spot = PlayerSpots.Find(Key))
	{
		OutAtCm = Spot->AtCm;
		OutFacing = Spot->Facing;
		return true;
	}
	return false;
}

void ASpaceSite::Repopulate(FSpaceFactions* Factions)
{
	for (AActor* Each : People)
	{
		if (IsValid(Each))
		{
			Each->Destroy();
		}
	}
	People.Reset();
	Populate(PeopleSeed, Factions);
}

bool ASpaceSite::ValidateAndSnapSpawnFloor(const FVector& RawAtCm, FVector& OutSafeCm, const bool bIsSitSpot,
	const bool bExact) const
{
	const FVector SiteUp = GetActorUpVector().GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	FVector TanA = FVector::CrossProduct(SiteUp, FVector::ForwardVector);
	if (TanA.SizeSquared() < 0.01)
	{
		TanA = FVector::CrossProduct(SiteUp, FVector::RightVector);
	}
	TanA.Normalize();
	const FVector TanB = FVector::CrossProduct(SiteUp, TanA).GetSafeNormal();
	const FQuat StandQuat = FRotationMatrix::MakeFromZ(SiteUp).ToQuat();
	const FCollisionShape SpawnCapsule = FCollisionShape::MakeCapsule(20.f, 60.f);

	OutSafeCm = RawAtCm;
	if (!GetWorld())
	{
		return !bExact;
	}
	FCollisionQueryParams Query(FName(TEXT("SiteSpawnValidate")), false);
	for (AActor* Existing : People)
	{
		if (IsValid(Existing))
		{
			Query.AddIgnoredActor(Existing);
		}
	}

	auto TryColumn = [&](const FVector& ColCm, FVector& OutFloor, const bool bCheckCapsule) -> bool
	{
		TArray<FHitResult> Hits;
		if (!GetWorld()->LineTraceMultiByChannel(Hits, ColCm + SiteUp * 115.0, ColCm - SiteUp * 220.0, ECC_Visibility, Query))
		{
			return false;
		}
		double BestScore = 1.0e30;
		bool bHitValid = false;
		for (const FHitResult& Hit : Hits)
		{
			if (!Hit.bBlockingHit || FVector::DotProduct(Hit.ImpactNormal, SiteUp) < 0.72)
			{
				continue;
			}
			const double DeltaZ = FVector::DotProduct(Hit.ImpactPoint - ColCm, SiteUp);
			if (DeltaZ > 60.0 || DeltaZ < -200.0)
			{
				continue;
			}
			// Anti-railing / anti-bollard 4-point foot support check
			static const double Offs[4][2] = {{16.0, 0.0}, {-16.0, 0.0}, {0.0, 16.0}, {0.0, -16.0}};
			int32 Supported = 0;
			for (int32 i = 0; i < 4; ++i)
			{
				const FVector ProbeBase = Hit.ImpactPoint + TanA * Offs[i][0] + TanB * Offs[i][1];
				FHitResult FHit;
				if (GetWorld()->LineTraceSingleByChannel(FHit, ProbeBase + SiteUp * 26.0, ProbeBase - SiteUp * 28.0, ECC_Visibility, Query)
					&& FMath::Abs(FVector::DotProduct(FHit.ImpactPoint - Hit.ImpactPoint, SiteUp)) <= 16.0
					&& FVector::DotProduct(FHit.ImpactNormal, SiteUp) >= 0.65)
				{
					++Supported;
				}
			}
			if (Supported < 3)
			{
				continue;
			}
			if (bCheckCapsule && GetWorld()->OverlapBlockingTestByChannel(
				Hit.ImpactPoint + SiteUp * 94.0, StandQuat, ECC_Visibility, SpawnCapsule, Query))
			{
				continue;
			}
			const double Score = FMath::Abs(DeltaZ) + (DeltaZ > 30.0 ? (DeltaZ - 30.0) * 3.0 : 0.0);
			if (Score < BestScore)
			{
				BestScore = Score;
				OutFloor = Hit.ImpactPoint;
				bHitValid = true;
			}
		}
		return bHitValid;
	};

	if (bIsSitSpot)
	{
		// Preserve bench/seat XY alignment; only snap vertical floor Z gently if within +-50 cm.
		FVector Grounded;
		if (TryColumn(RawAtCm, Grounded, false) && FMath::Abs(FVector::DotProduct(Grounded - RawAtCm, SiteUp)) <= 50.0)
		{
			OutSafeCm = Grounded;
		}
		return true;
	}

	if (TryColumn(RawAtCm, OutSafeCm, true))
	{
		return true;
	}
	if (bExact) { return false; }
	// Radial nudge off bollards, planters, columns, or walls (45..120 cm)
	static const double Radii[] = {45.0, 85.0, 125.0};
	for (const double Radius : Radii)
	{
		for (int32 DirIdx = 0; DirIdx < 8; ++DirIdx)
		{
			const double Ang = (UE_TWO_PI * DirIdx) / 8.0;
			const FVector Cand = RawAtCm + (TanA * FMath::Cos(Ang) + TanB * FMath::Sin(Ang)) * Radius;
			if (TryColumn(Cand, OutSafeCm, true))
			{
				return true;
			}
		}
	}
	// Reject spawns completely buried inside solid walls/buildings (unless site collision isn't built yet)
	return !GetWorld()->OverlapBlockingTestByChannel(
		RawAtCm + SiteUp * 94.0, StandQuat, ECC_Visibility, SpawnCapsule, Query);
}

void ASpaceSite::Populate(const uint32 Seed, FSpaceFactions* Factions)
{
	PeopleSeed = Seed;
	FSpaceTownsfolk::Keepers(*this);
	BuildNav();
	if (ASpaceNpc::AreNpcsDisabled())
	{
		return;
	}


	if (QuarterWalks)
	{
		QuarterWalks->Open(Seed);
		if (!QuarterPatrons) { QuarterPatrons = MakeShared<FSpaceQuarterPatrons>(); }
		QuarterPatrons->Open(*this);
	}
	// Both Meridian plans share a world destination. Keep saved staff keys
	// and character seeds distinct across that switch. Indoor keys start at 30M.
	const int32 StaffOffset = SiteKeyName == TEXT("meridian_next_v2") ? 29000000 : 0;
	const uint32 CrowdSeed = Seed + static_cast<uint32>(StaffOffset);
	const SpaceResidentRoster::FIndices Roster(Spots.Num(), ConcordResidentCount, SeededStaffCount, SaffronResidentCount,
		GardenResidentCount, GuestHouses ? GuestHouses->AddedResidents : 0, ShuttleResidentCount,
		ArcadeShops ? ArcadeShops->AddedResidents : 0, WorkingStreets ? WorkingStreets->AddedResidents : 0);
	SpacePortraits::FRoster Casting;
	auto ChooseHead = [&Casting](const FString& Part, const uint32 Looks, const FVector& Where)
	{
		static const bool bIndependent = FParse::Param(FCommandLine::Get(), TEXT("IndependentPortraits"));
		if (bIndependent || SpaceMetaHuman::IsSingleArchetypeNpcModeEnabled()) { return Looks; }
		return Casting.Select({Where.X,Where.Y,Where.Z}, Looks,
			[&Part](const uint32 Candidate){ return SpacePortraits::Lookup(Part, Candidate); });
	};
	auto ChooseVoice = [&Casting](const FString& Part, const uint32 Looks, const uint32 Head, const FVector& Where, const FSpacePerson* Who)
	{
		const uint32 Known = Who && Who->CallDay >= 0 ? Who->CallSeed : 0;
		if (FParse::Param(FCommandLine::Get(), TEXT("IndependentVoices"))) { return Known ? Known : Looks; }
		const bool Upper = SpaceMetaHuman::UseUpperVoiceSet(Part, static_cast<int32>(Head));
		return Casting.Voice({Where.X, Where.Y, Where.Z}, Looks, Upper, Known);
	};
	uint32 Count = CrowdSeed;
	for (int32 Index = 0; Index < Spots.Num(); ++Index)
	{
		const FSpot& Spot = Spots[Index];
		const int32 ResidentId = Roster.Persistent(Index);
		const uint32 Looks = Index >= Roster.Original ?
			CrowdSeed + 100000u + static_cast<uint32>(ResidentId) : Count++;
		FSpacePerson* Who = Factions ? &Factions->Staff(SitePlace, StaffOffset + ResidentId, Spot.Role, Looks) : nullptr;
		const uint32 HeadSeed = ChooseHead(Who ? Who->Role : Spot.Role, Looks, Spot.AtCm);
		const uint32 VoiceSeed = ChooseVoice(Who ? Who->Role : Spot.Role, Looks, HeadSeed, Spot.AtCm, Who);
		if (Who && !Who->bAlive)
		{
			continue; // nobody has taken their place yet
		}
		const bool bDriver = Spot.Pose.StartsWith(TEXT("q1_driver_"));
		FSpaceStreetcar* Line = bDriver && NextTransit ? NextTransit->Streetcars() : nullptr;
		const int32 Car = bDriver ? FCString::Atoi(*Spot.Pose.RightChop(10)) : INDEX_NONE;
		if (bDriver && (!Line || Car < 0 || Car >= SpaceStreetMotion::FleetSize)) { continue; }
		const bool bIsSitSpot = Spot.Pose.Equals(TEXT("sit"), ESearchCase::IgnoreCase);
		const FVector StartCm = bDriver ? Line->Frame(Car).TransformPositionNoScale(FVector(269.3,0.,34.6)) : Spot.AtCm;
		FVector SafeSpotCm = StartCm;
		if (!ValidateAndSnapSpawnFloor(StartCm, SafeSpotCm, bIsSitSpot))
		{
			continue; // Skip obstructed spot so ZERO NPCs spawn inside solid walls/pillars
		}
		ASpaceNpc* Person = GetWorld()->SpawnActor<ASpaceNpc>();
		Person->Stand(Who ? Who->Role : Spot.Role, Looks, SafeSpotCm, Spot.Facing, GetActorUpVector(), SitePlace, /*bDeferAppearance=*/true, HeadSeed, VoiceSeed);
		if (Who)
		{
			Person->Bind(Who->Id, Who->Name, Who->Faction < ESpaceFaction::Count ? Factions->RankName(*Who) : FString());
		}
		Person->Settle(this, Index, false);
		if (bDriver) { Line->SetDriver(Car, Person); }
		People.Add(Person);
	}
	// Strollers along walk paths: evenly strided and capped at 28 on megacities so 1,700-path cities never spawn thousands of NPCs.
	// Diversify roles across the universe MetaHuman cast (Naval Officers, Smugglers, Pilots, Mechanics, Merchants, Citizens, Desert Locals).
	static const TCHAR* MeridianStrollerRoles[] = {
		TEXT("meridian_citizen_a"), TEXT("traveller"), TEXT("officer"), TEXT("merchant"),
		TEXT("smuggler"), TEXT("pilot"), TEXT("worker"), TEXT("mechanic")
	};
	static const TCHAR* KharisStrollerRoles[] = {
		TEXT("traveller"), TEXT("trader"), TEXT("water_merchant"), TEXT("smuggler"),
		TEXT("scrapper"), TEXT("colonist"), TEXT("merchant"), TEXT("worker")
	};
	static const TCHAR* OutpostStrollerRoles[] = {
		TEXT("worker"), TEXT("mechanic"), TEXT("engineer"), TEXT("pilot"),
		TEXT("traveller"), TEXT("guard"), TEXT("officer"), TEXT("smuggler")
	};
	const bool bIsKharisSite = (SitePlace == FSpaceSystem::Kharis)
		|| SiteKeyName.Contains(TEXT("mos_karran"), ESearchCase::IgnoreCase)
		|| SiteKeyName.Contains(TEXT("kharis"), ESearchCase::IgnoreCase);
	const bool bIsCivicCitySite = (SitePlace == FSpaceSystem::Meridian)
		|| SiteKeyName.Contains(TEXT("meridian"), ESearchCase::IgnoreCase)
		|| bHasCityInteriorManifest;

	constexpr int32 MaxStrollerPaths = 14;
	const auto OnLandingStand = [this](const FVector& At)
	{
		for (const ASpaceShip::FPad& Pad : LandingPads)
		{
			const FVector GapM = (At - Pad.CentreCm) * .01;
			const double Height = FVector::DotProduct(GapM, Pad.Up);
			if (SpacePadWalk::Reserved(GapM.SizeSquared() - Height*Height, Height, Pad.SizeM)) { return true; }
		}
		return false;
	};
	// The orbital reports put the fourteen initial pedestrian routes
	// first. Later additions are the connections to services and stairs.
	const int32 PathStride = !OrbitalShuttle && Paths.Num() > MaxStrollerPaths ? FMath::Max(1, Paths.Num() / MaxStrollerPaths) : 1;
	int32 StrollerPathsSpawned = 0;
	for (int32 PathIdx = 0; PathIdx < Paths.Num() && StrollerPathsSpawned < MaxStrollerPaths; PathIdx += PathStride)
	{
		const TArray<FVector>& Path = Paths[PathIdx];
		if (Path.Num() < 2)
		{
			continue;
		}
		++StrollerPathsSpawned;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const uint32 Looks = Count++;
			const uint32 RoleSlot = static_cast<uint32>((StrollerPathsSpawned * 2 + Index + static_cast<int32>(Seed)) % 8);
			const TCHAR* Part = bIsKharisSite
				? KharisStrollerRoles[RoleSlot]
				: (bIsCivicCitySite ? MeridianStrollerRoles[RoleSlot] : OutpostStrollerRoles[RoleSlot]);
			FSpacePerson* Who = Factions ? &Factions->Staff(SitePlace, StaffOffset + 1000 + static_cast<int32>(Looks - CrowdSeed), Part, Looks) : nullptr;
			const int32 StartIndex = (Index * (Path.Num() / 2) + Count % 2) % Path.Num();
			const FVector RawStart = Path[StartIndex];
			const uint32 HeadSeed = ChooseHead(Part, Looks, RawStart);
			const uint32 VoiceSeed = ChooseVoice(Part, Looks, HeadSeed, RawStart, Who);
			if (Who && !Who->bAlive)
			{
				continue;
			}
			// (A stroller is never the one in charge: whoever that is has a place to stand.)
			FVector SafeStart = RawStart;
			// Apron walks can start directly under the ship before it has
			// even spawned. A visitor lodged under the belly then cannot
			// walk out and their head capsule blocks the cabin above.
			const bool bReserved = OnLandingStand(RawStart);
			if (!bReserved && !ValidateAndSnapSpawnFloor(RawStart, SafeStart, false))
			{
				continue; // Reject wall-embedded stroller start
			}
			if (bReserved || OnLandingStand(SafeStart))
			{
				const auto Aim = [&](int32 A, int32 B, double T)
				{
					if (A == StartIndex && B == StartIndex) { return false; }
					const FVector Candidate = FMath::Lerp(Path[A], Path[B], T);
					if (OnLandingStand(Candidate) || !ValidateAndSnapSpawnFloor(Candidate, SafeStart, false)
						|| OnLandingStand(SafeStart)) { return false; }
					for (AActor* Other : People)
					{
						const auto* Walker = Cast<ASpaceNpc>(Other);
						if (Walker && FVector::DistSquared(SafeStart, Walker->Feet()) < 85.*85.) { return false; }
					}
					return true;
				};
				if (!SpacePadWalk::Start(StartIndex, Path.Num(), Aim)) { continue; }
			}
			ASpaceNpc* Person = GetWorld()->SpawnActor<ASpaceNpc>();
			const int32 EffectivePlace = bIsKharisSite ? FSpaceSystem::Kharis : (Who ? SitePlace : -1);
			Person->Stand(Part, Looks, SafeStart, (Path[1] - Path[0]).GetSafeNormal(), GetActorUpVector(), EffectivePlace, /*bDeferAppearance=*/true, HeadSeed, VoiceSeed);
			if (Who)
			{
				Person->Bind(Who->Id, Who->Name, Who->Faction < ESpaceFaction::Count && !Who->bLeader ? Factions->RankName(*Who) : FString());
			}
			Person->Settle(this, -1, true);
			People.Add(Person);
		}
	}
	if (!People.IsEmpty() && !IsHidden())
	{
		SetActorTickEnabled(true);
	}
}

void ASpaceSite::SetShown(const bool bShown,const bool bKeepBerth)
{
	static const bool bTime=FParse::Param(FCommandLine::Get(),TEXT("TraceSiteHandoff"));
	const bool bFlip=GetActorEnableCollision()!=(bShown || bKeepBerth);
	const double Begin=bTime ? FPlatformTime::Seconds() : 0.;
	if (!bShown && NextTransit)
	{
		NextTransit->CancelJourney();
		if (FSpaceStreetcar* Loop = NextTransit->Streetcars()) { Loop->ReleaseSeats(); }
	}
	if (!bShown && MarketRun) { MarketRun->Cancel(); }
	if (!bShown && WaterGuild) { WaterGuild->Cancel(); }
	if (!bShown && WorkingStreets) { WorkingStreets->Leave(); }
	if (!bShown && ArcadeShops) { ArcadeShops->Cancel(); }
	if (!bShown && OrbitalShuttle) { OrbitalShuttle->LeaveStation(); }
	SetActorHiddenInGame(!bShown);
	const double Visible=bTime ? FPlatformTime::Seconds() : 0.;
	SetActorEnableCollision(bShown || bKeepBerth);
	const double Collision=bTime ? FPlatformTime::Seconds() : 0.;
	SetActorTickEnabled(bShown && (HasMovingElevator() || HasMovingSlidingDoor() || bHasCityInteriorManifest || OrbitalShuttle.IsValid() || !People.IsEmpty()));
	for (USpaceDiegeticScreenComponent* TermComp : DiegeticTerminals)
	{
		if (IsValid(TermComp))
		{
			if (!bShown)
			{
				FSpaceDiegeticScreenPool::Get().Release(TermComp);
				TermComp->NotifyPoolEvicted();
			}
			TermComp->SetVisibility(bShown, true);
		}
	}
	for (AActor* Person : People)
	{
		if (IsValid(Person))
		{
			ASpaceNpc* Npc = Cast<ASpaceNpc>(Person);
			// The passenger keeps the same identity and rig across streaming.
			if (Npc && Npc->OnDayTrip()) { continue; }
			if (Npc && !bShown) { Npc->ReleaseAppearance(); }
			Person->SetActorHiddenInGame(!bShown || (Npc && Npc->IsAway()));
			Person->SetActorEnableCollision(bShown && (!Npc || (!Npc->IsAway() && Npc->HasAppearance())));
			Person->SetActorTickEnabled(bShown);
		}
	}
	for (ASpaceNpc* InteriorNpc : StreamedInteriorNpcs)
	{
		if (IsValid(InteriorNpc))
		{
			if (!bShown) { InteriorNpc->ReleaseAppearance(); }
			InteriorNpc->SetActorHiddenInGame(!bShown || InteriorNpc->IsAway());
			InteriorNpc->SetActorEnableCollision(bShown && !InteriorNpc->IsAway() && InteriorNpc->HasAppearance());
			InteriorNpc->SetActorTickEnabled(bShown);
		}
	}
	if (bTime)
	{
		const double Done=FPlatformTime::Seconds();
		UE_LOG(LogTemp,Display,TEXT("[port-sync] id=%d show=%d keep=%d collision_changed=%d visibility_ms=%.3f physics_ms=%.3f residents_ms=%.3f total_ms=%.3f"),
			PlaceIndex(),bShown,bKeepBerth,bFlip,(Visible-Begin)*1000.,(Collision-Visible)*1000.,(Done-Collision)*1000.,(Done-Begin)*1000.);
	}
	if (bFlip) { TraceSiteBlockBodies(SiteKeyName, GetActorEnableCollision() ? TEXT("enabled") : TEXT("disabled"), Blocks, false); }
}

namespace
{
	FSpaceElevatorScreenState MakeSiteElevatorScreenState(const ASpaceSite& InSite, const int32 InElevIdx)
	{
		FSpaceElevatorScreenState State;
		FString ElevTitle;
		int32 CurStopIdx = 0;
		int32 TgtStopIdx = 0;
		int32 PhaseCode = 0;
		float DoorAlpha = 1.0f;
		float ElevProgress01 = 0.0f;
		TArray<FString> StopLabels;
		TArray<double> StopElevsM;
		if (!InSite.GetElevatorTelemetry(
			InElevIdx, ElevTitle, CurStopIdx, TgtStopIdx, PhaseCode, DoorAlpha, ElevProgress01, StopLabels, StopElevsM))
		{
			return State;
		}
		// Keep the persistent shaft key in telemetry, not on the glass.
		State.ShaftTitle = ElevTitle == TEXT("bldg_00272_elev_0") ? TEXT("WELLHOUSE 07")
			: ElevTitle.IsEmpty() || ElevTitle.Contains(TEXT("_"))
				? FString::Printf(TEXT("LIFT %02d"),InElevIdx+1) : ElevTitle;
		const int32 NumStops = FMath::Min(StopLabels.Num(), StopElevsM.Num());
		State.Floors.Reserve(NumStops);
		for (int32 StopI = 0; StopI < NumStops; ++StopI)
		{
			FSpaceElevatorScreenState::FFloorItem Item;
			Item.Label = StopLabels[StopI];
			Item.ElevationM = StopElevsM[StopI];
			State.Floors.Add(MoveTemp(Item));
		}
		State.CurrentFloorIdx = CurStopIdx;
		State.TargetFloorIdx = TgtStopIdx;
		State.bMoving = (PhaseCode != static_cast<int32>(ASpaceSite::EElevatorPhase::IdleOpen));
		State.bDoorsOpen = (DoorAlpha > 0.5f);
		State.DirectionSign = 0;
		if (State.bMoving && StopElevsM.IsValidIndex(CurStopIdx) && StopElevsM.IsValidIndex(TgtStopIdx))
		{
			State.DirectionSign = (StopElevsM[TgtStopIdx] >= StopElevsM[CurStopIdx]) ? 1 : -1;
		}
		return State;
	}

	FSpaceDoorScreenState MakeSiteDoorScreenState(const ASpaceSite& InSite, const int32 InDoorIdx, const FString& FallbackLabel)
	{
		FSpaceDoorScreenState State;
		State.DoorTitle = FallbackLabel.IsEmpty() ? FString::Printf(TEXT("BULKHEAD %02d"), InDoorIdx + 1) : FallbackLabel;
		const TArray<ASpaceSite::FSiteSlidingDoorRuntime>& Doors = InSite.SlidingDoors();
		if (Doors.IsValidIndex(InDoorIdx))
		{
			const ASpaceSite::FSiteSlidingDoorRuntime& Door = Doors[InDoorIdx];
			if (!Door.DoorId.IsEmpty())
			{
				State.DoorTitle = Door.DoorId.ToUpper().Replace(TEXT("_"), TEXT(" "));
			}
			State.bOpen = (Door.TargetAlpha >= 0.5f || Door.OpenAlpha >= 0.5f);
			State.bLocked = Door.bLocked;
			State.bIsAirlock = (Door.Style == ASpaceSite::ESiteDoorStyle::HeavyBlastChevron);
			State.CycleProgress01 = Door.VisualAlpha;
			State.PressureKpa = State.bIsAirlock ? (State.bOpen ? 98.4f : 101.3f) : 101.3f;
		}
		return State;
	}

	FSpacePadScreenState MakeSitePadScreenState(const ASpaceSite& InSite, const int32 InPadIdx, const FString& FallbackLabel)
	{
		FSpacePadScreenState State;
		State.SiteTitle = InSite.GetSiteTitle().IsEmpty() ? TEXT("STARPORT") : InSite.GetSiteTitle().ToUpper();
		State.PadName = FallbackLabel.IsEmpty() ? FString::Printf(TEXT("PAD %d"), InPadIdx + 1) : FallbackLabel.ToUpper();
		State.DockedShipName = TEXT("STANDBY");
		State.bShipDocked = false;
		const TArray<ASpaceShip::FPad>& SitePads = InSite.Pads();
		if (SitePads.IsValidIndex(InPadIdx))
		{
			const ASpaceShip::FPad& PadInfo = SitePads[InPadIdx];
			if (!PadInfo.Name.IsEmpty())
			{
				State.PadName = PadInfo.Name.ToUpper();
			}
			State.bShipDocked = PadInfo.bTaken;
			State.DockedShipName = PadInfo.bTaken ? TEXT("VESSEL ON PAD") : TEXT("PAD CLEAR");
		}
		return State;
	}

	int32 PersistentMountPriority(const ASpaceSite::FSiteTerminalMount::EKind InKind)
	{
		switch (InKind)
		{
		case ASpaceSite::FSiteTerminalMount::EKind::ElevatorCab:  return 0;
		case ASpaceSite::FSiteTerminalMount::EKind::PadTerminal:  return 1;
		case ASpaceSite::FSiteTerminalMount::EKind::ElevatorCall: return 2;
		case ASpaceSite::FSiteTerminalMount::EKind::SlidingDoor:  return 3;
		default:                                                  return 4;
		}
	}
}

void ASpaceSite::DestroyDiegeticTerminals()
{
	for (USpaceDiegeticScreenComponent* OldScreen : DiegeticTerminals)
	{
		if (IsValid(OldScreen))
		{
			FSpaceDiegeticScreenPool::Get().Release(OldScreen);
			OldScreen->DestroyComponent();
		}
	}
	DiegeticTerminals.Reset();
	DiegeticTerminalBindings.Reset();
}

void ASpaceSite::BuildDiegeticTerminals()
{
	DestroyDiegeticTerminals();
	if (SiteTerminalMounts.IsEmpty())
	{
		return;
	}

	// Collect persistent site-level mounts only (OwnerBuildingIdx == INDEX_NONE), prioritizing
	// ElevatorCab -> PadTerminal -> nearby ElevatorCall -> persistent outpost SlidingDoor up to 64.
	TArray<int32> PersistentIndices;
	PersistentIndices.Reserve(SiteTerminalMounts.Num());
	for (int32 MountIdx = 0; MountIdx < SiteTerminalMounts.Num(); ++MountIdx)
	{
		const FSiteTerminalMount& Item = SiteTerminalMounts[MountIdx];
		if (CityInteriorManifest.CityId == TEXT("mos_karran_medina_v1")
			&& (Item.Kind == FSiteTerminalMount::EKind::ElevatorCab || Item.Kind == FSiteTerminalMount::EKind::ElevatorCall)
			&& ElevatorRuntimes.IsValidIndex(Item.TargetIndex)
			&& ElevatorRuntimes[Item.TargetIndex].ShaftId != TEXT("bldg_00272_elev_0"))
		{
			// Don't instantiate 115 always-live panels behind distant walls.
			continue;
		}
		if (Item.OwnerBuildingIdx == INDEX_NONE)
		{
			PersistentIndices.Add(MountIdx);
		}
	}
	if (PersistentIndices.IsEmpty())
	{
		return;
	}

	Algo::Sort(PersistentIndices, [this](const int32 AIdx, const int32 BIdx)
	{
		const FSiteTerminalMount& MA = SiteTerminalMounts[AIdx];
		const FSiteTerminalMount& MB = SiteTerminalMounts[BIdx];
		const int32 PrioA = PersistentMountPriority(MA.Kind);
		const int32 PrioB = PersistentMountPriority(MB.Kind);
		if (PrioA != PrioB)
		{
			return PrioA < PrioB;
		}
		const double DistSqA = MA.LocalTransformCm.GetLocation().SizeSquared();
		const double DistSqB = MB.LocalTransformCm.GetLocation().SizeSquared();
		if (!FMath::IsNearlyEqual(DistSqA, DistSqB, 1.0))
		{
			return DistSqA < DistSqB;
		}
		return AIdx < BIdx;
	});

	constexpr int32 MaxPersistentTerminals = 64;
	const int32 SpawnCount = FMath::Min(PersistentIndices.Num(), MaxPersistentTerminals);
	DiegeticTerminals.Reserve(SpawnCount);
	DiegeticTerminalBindings.Reserve(SpawnCount);

	const TWeakObjectPtr<ASpaceSite> WeakSite(this);
	for (int32 PickIdx = 0; PickIdx < SpawnCount; ++PickIdx)
	{
		const FSiteTerminalMount& Mount = SiteTerminalMounts[PersistentIndices[PickIdx]];
		USpaceDiegeticScreenComponent* Screen = NewObject<USpaceDiegeticScreenComponent>(this);
		if (!Screen)
		{
			continue;
		}

		// In-cab elevator screens attach to the moving CabMesh so they ride smoothly with the elevator.
		if (Mount.Kind == FSiteTerminalMount::EKind::ElevatorCab
			&& ElevatorRuntimes.IsValidIndex(Mount.TargetIndex)
			&& IsValid(ElevatorRuntimes[Mount.TargetIndex].CabMesh))
		{
			const FElevatorRuntime& Elev = ElevatorRuntimes[Mount.TargetIndex];
			const FTransform CabXform = ElevatorCabLocalTransform(Elev);
			const FTransform RelInCab = Mount.LocalTransformCm.GetRelativeTransform(CabXform);
			Screen->SetupAttachment(Elev.CabMesh);
			Screen->SetRelativeTransform(FTransform(RelInCab.GetRotation(), RelInCab.GetLocation(), FVector::OneVector));
		}
		else
		{
			Screen->SetupAttachment(Root);
			Screen->SetRelativeTransform(FTransform(
				Mount.LocalTransformCm.GetRotation(),
				Mount.LocalTransformCm.GetLocation(),
				FVector::OneVector));
		}

		Screen->SetMobility(EComponentMobility::Movable);
		Screen->RegisterComponent();

		const TWeakObjectPtr<USpaceDiegeticScreenComponent> WeakScreen(Screen);
		const int32 TargetIdx = Mount.TargetIndex;
		const int32 StopIdx = Mount.StopIndex;
		const FString MountLabel = Mount.Label;

		if (Mount.Kind == FSiteTerminalMount::EKind::ElevatorCab)
		{
			Screen->InitializeScreen(Mount.SizeCm, FIntPoint(512, 640), ESpaceDiegeticScreenKind::ElevatorCab);
			const FSpaceElevatorScreenState InitState = MakeSiteElevatorScreenState(*this, TargetIdx);
			FSpaceElevatorScreenCommands ElevCmds;
			ElevCmds.SelectFloor = [WeakSite, WeakScreen, TargetIdx](const int32 FloorIdx)
			{
				if (ASpaceSite* SitePtr = WeakSite.Get())
				{
					SitePtr->CommandElevatorToStop(TargetIdx, FloorIdx);
					if (USpaceDiegeticScreenComponent* Scr = WeakScreen.Get())
					{
						Scr->UpdateElevatorState(MakeSiteElevatorScreenState(*SitePtr, TargetIdx));
					}
				}
			};
			ElevCmds.CallCab = [WeakSite, WeakScreen, TargetIdx, StopIdx]()
			{
				if (ASpaceSite* SitePtr = WeakSite.Get())
				{
					SitePtr->CommandElevatorToStop(TargetIdx, StopIdx >= 0 ? StopIdx : 0);
					if (USpaceDiegeticScreenComponent* Scr = WeakScreen.Get())
					{
						Scr->UpdateElevatorState(MakeSiteElevatorScreenState(*SitePtr, TargetIdx));
					}
				}
			};
			ElevCmds.ToggleDoorHold = [WeakSite, WeakScreen, TargetIdx]()
			{
				if (ASpaceSite* SitePtr = WeakSite.Get())
				{
					if (SitePtr->ElevatorRuntimes.IsValidIndex(TargetIdx))
					{
						FElevatorRuntime& Elev = SitePtr->ElevatorRuntimes[TargetIdx];
						if (!Elev.bMoving)
						{
							const float NextAlpha = (Elev.CabDoorOpenAlpha > 0.5f) ? 0.0f : 1.0f;
							SitePtr->UpdateElevatorDoorsVisual(Elev, Elev.CurrentStopIdx, NextAlpha, NextAlpha);
						}
					}
					if (USpaceDiegeticScreenComponent* Scr = WeakScreen.Get())
					{
						Scr->UpdateElevatorState(MakeSiteElevatorScreenState(*SitePtr, TargetIdx));
					}
				}
			};
			Screen->ConfigureElevatorCab(InitState, MoveTemp(ElevCmds));
		}
		else if (Mount.Kind == FSiteTerminalMount::EKind::ElevatorCall)
		{
			Screen->InitializeScreen(Mount.SizeCm, FIntPoint(384, 512), ESpaceDiegeticScreenKind::ElevatorCall);
			const FSpaceElevatorScreenState InitState = MakeSiteElevatorScreenState(*this, TargetIdx);
			FSpaceElevatorScreenCommands CallCmds;
			CallCmds.SelectFloor = [WeakSite, WeakScreen, TargetIdx](const int32 FloorIdx)
			{
				if (ASpaceSite* SitePtr = WeakSite.Get())
				{
					SitePtr->CommandElevatorToStop(TargetIdx, FloorIdx);
					if (USpaceDiegeticScreenComponent* Scr = WeakScreen.Get())
					{
						Scr->UpdateElevatorState(MakeSiteElevatorScreenState(*SitePtr, TargetIdx));
					}
				}
			};
			CallCmds.CallCab = [WeakSite, WeakScreen, TargetIdx, StopIdx]()
			{
				if (ASpaceSite* SitePtr = WeakSite.Get())
				{
					int32 DestStop = StopIdx;
					if (SitePtr->ElevatorRuntimes.IsValidIndex(TargetIdx))
					{
						const FElevatorRuntime& Elev = SitePtr->ElevatorRuntimes[TargetIdx];
						DestStop = SpacePanelAim::CallTarget(Elev.Stops.Num(), StopIdx, Elev.CurrentStopIdx,
							Elev.bMoving, Elev.bMountAtPanel);
						if (DestStop==INDEX_NONE) { return; }
					}
					SitePtr->CommandElevatorToStop(TargetIdx, DestStop);
					if (USpaceDiegeticScreenComponent* Scr = WeakScreen.Get())
					{
						Scr->UpdateElevatorState(MakeSiteElevatorScreenState(*SitePtr, TargetIdx));
					}
				}
			};
			const bool bDedicated = ElevatorRuntimes.IsValidIndex(TargetIdx) && ElevatorRuntimes[TargetIdx].bMountAtPanel;
			Screen->ConfigureElevatorCall(InitState,MoveTemp(CallCmds),bDedicated ? StopIdx : INDEX_NONE,
				bDedicated ? INDEX_NONE : StopIdx);
		}
		else if (Mount.Kind == FSiteTerminalMount::EKind::SlidingDoor)
		{
			Screen->InitializeScreen(Mount.SizeCm, FIntPoint(384, 512), ESpaceDiegeticScreenKind::DoorAirlock);
			const FSpaceDoorScreenState InitState = MakeSiteDoorScreenState(*this, TargetIdx, MountLabel);
			FSpaceDoorScreenCommands DoorCmds;
			DoorCmds.SetOpen = [WeakSite, WeakScreen, TargetIdx, MountLabel](const bool bWantOpen)
			{
				if (ASpaceSite* SitePtr = WeakSite.Get())
				{
					const bool bIsLocked = SitePtr->SlidingDoorRuntimes.IsValidIndex(TargetIdx)
						? SitePtr->SlidingDoorRuntimes[TargetIdx].bLocked
						: false;
					if (!bIsLocked)
					{
						SitePtr->CommandSlidingDoor(TargetIdx, bWantOpen, false);
					}
					if (USpaceDiegeticScreenComponent* Scr = WeakScreen.Get())
					{
						Scr->UpdateDoorState(MakeSiteDoorScreenState(*SitePtr, TargetIdx, MountLabel));
					}
				}
			};
			DoorCmds.SetLocked = [WeakSite, WeakScreen, TargetIdx, MountLabel](const bool bWantLocked)
			{
				if (ASpaceSite* SitePtr = WeakSite.Get())
				{
					SitePtr->CommandSlidingDoor(TargetIdx, false, bWantLocked);
					if (USpaceDiegeticScreenComponent* Scr = WeakScreen.Get())
					{
						Scr->UpdateDoorState(MakeSiteDoorScreenState(*SitePtr, TargetIdx, MountLabel));
					}
				}
			};
			DoorCmds.CycleAirlock = [WeakSite, WeakScreen, TargetIdx, MountLabel]()
			{
				if (ASpaceSite* SitePtr = WeakSite.Get())
				{
					SitePtr->ToggleSlidingDoor(TargetIdx);
					if (USpaceDiegeticScreenComponent* Scr = WeakScreen.Get())
					{
						Scr->UpdateDoorState(MakeSiteDoorScreenState(*SitePtr, TargetIdx, MountLabel));
					}
				}
			};
			Screen->ConfigureDoorAirlock(InitState, MoveTemp(DoorCmds));
		}
		else // FSiteTerminalMount::EKind::PadTerminal
		{
			Screen->InitializeScreen(Mount.SizeCm, FIntPoint(1024, 640), ESpaceDiegeticScreenKind::PadHangar);
			const FSpacePadScreenState InitState = MakeSitePadScreenState(*this, TargetIdx, MountLabel);
			FSpacePadScreenCommands PadCmds;
			PadCmds.SummonOrStoreShip = [WeakSite, WeakScreen, TargetIdx, MountLabel]()
			{
				if (ASpaceSite* SitePtr = WeakSite.Get())
				{
					if (USpaceDiegeticScreenComponent* Scr = WeakScreen.Get())
					{
						Scr->UpdatePadState(MakeSitePadScreenState(*SitePtr, TargetIdx, MountLabel));
					}
				}
			};
			Screen->ConfigurePadHangar(InitState, MoveTemp(PadCmds));
			if (Mount.bOwnStand) { Screen->AddStand(145.); }
		}

		FDiegeticTerminalBinding Binding;
		Binding.Kind = Mount.Kind;
		Binding.TargetIndex = TargetIdx;
		Binding.StopIndex = StopIdx;
		Binding.FallbackLabel = MountLabel;
		DiegeticTerminals.Add(Screen);
		DiegeticTerminalBindings.Add(MoveTemp(Binding));
	}
}

void ASpaceSite::TickDiegeticTerminals(const float DeltaSeconds, const FVector& ViewerWorldCm)
{
	if (DiegeticTerminals.IsEmpty())
	{
		return;
	}
	DiegeticTerminalSyncAccumSec += FMath::Max(static_cast<double>(DeltaSeconds), 0.0);
	const bool bShouldSyncState = (DiegeticTerminalSyncAccumSec >= 0.20)
		|| HasMovingElevator()
		|| HasMovingSlidingDoor()
		|| DeltaSeconds <= 0.0f;
	if (DiegeticTerminalSyncAccumSec >= 0.20)
	{
		DiegeticTerminalSyncAccumSec = 0.0;
	}

	constexpr double MaxActiveDistSqCm = 2500.0 * 2500.0; // 25 m hard cull around viewer
	const int32 Count = FMath::Min(DiegeticTerminals.Num(), DiegeticTerminalBindings.Num());

	struct FNearbyTermEntry
	{
		int32 TermIdx = INDEX_NONE;
		double DistSqCm = 0.0;
		bool bFocused = false;
	};
	TArray<FNearbyTermEntry> NearbyTerms;
	NearbyTerms.Reserve(FMath::Min(Count, 32));

	// 1. Release any out-of-range (> 25 m) terminals first so their RT slots return to the global pool.
	for (int32 TermIdx = 0; TermIdx < Count; ++TermIdx)
	{
		USpaceDiegeticScreenComponent* Screen = DiegeticTerminals[TermIdx];
		if (!IsValid(Screen))
		{
			continue;
		}
		const double DistSqCm = FVector::DistSquared(Screen->GetComponentLocation(), ViewerWorldCm);
		if (DistSqCm > MaxActiveDistSqCm)
		{
			if (Screen->HasLeasedRenderTarget())
			{
				Screen->TickScreen(static_cast<double>(DeltaSeconds), ViewerWorldCm);
			}
			continue;
		}
		NearbyTerms.Add({TermIdx, DistSqCm, Screen->IsFocused()});
	}

	// 2. Rank nearby terminals (focused first, then closest) so the closest <= 12 hold pool slots without churn.
	Algo::Sort(NearbyTerms, [](const FNearbyTermEntry& A, const FNearbyTermEntry& B)
	{
		if (A.bFocused != B.bFocused)
		{
			return A.bFocused;
		}
		return A.DistSqCm < B.DistSqCm;
	});

	const int32 MaxTickCount = FMath::Min(NearbyTerms.Num(), FSpaceDiegeticScreenPool::MaxConcurrentRTs);
	for (int32 ExcessIdx = MaxTickCount; ExcessIdx < NearbyTerms.Num(); ++ExcessIdx)
	{
		USpaceDiegeticScreenComponent* ExcessScreen = DiegeticTerminals[NearbyTerms[ExcessIdx].TermIdx];
		if (IsValid(ExcessScreen) && ExcessScreen->HasLeasedRenderTarget())
		{
			FSpaceDiegeticScreenPool::Get().Release(ExcessScreen);
			ExcessScreen->NotifyPoolEvicted();
		}
	}

	// 3. Tick farthest-to-closest among the top <= 12 so the closest terminal retains the freshest LRU slot.
	for (int32 RankIdx = MaxTickCount - 1; RankIdx >= 0; --RankIdx)
	{
		const int32 TermIdx = NearbyTerms[RankIdx].TermIdx;
		USpaceDiegeticScreenComponent* Screen = DiegeticTerminals[TermIdx];
		if (!IsValid(Screen))
		{
			continue;
		}
		if (bShouldSyncState)
		{
			const FDiegeticTerminalBinding& Binding = DiegeticTerminalBindings[TermIdx];
			if (Binding.Kind == FSiteTerminalMount::EKind::ElevatorCab
				|| Binding.Kind == FSiteTerminalMount::EKind::ElevatorCall)
			{
				Screen->UpdateElevatorState(MakeSiteElevatorScreenState(*this, Binding.TargetIndex));
			}
			else if (Binding.Kind == FSiteTerminalMount::EKind::SlidingDoor)
			{
				Screen->UpdateDoorState(MakeSiteDoorScreenState(*this, Binding.TargetIndex, Binding.FallbackLabel));
			}
			else if (Binding.Kind == FSiteTerminalMount::EKind::PadTerminal)
			{
				Screen->UpdatePadState(MakeSitePadScreenState(*this, Binding.TargetIndex, Binding.FallbackLabel));
			}
		}
		Screen->TickScreen(static_cast<double>(DeltaSeconds), ViewerWorldCm);
	}
}

// --- getting about the place ------------------------------------------------------------------

bool ASpaceSite::ClearWay(const FVector& A, const FVector& B) const
{
	const FVector Up = GetActorUpVector();
	const double Run = FVector::Dist(A, B);
	const double Rise = FMath::Abs(FVector::DotProduct(B - A, Up));
	if (Run < 1.0)
	{
		return true;
	}
	// No steeper than a stair, nothing solid in the way at the knee or the chest...
	if (Rise > 45.0 && Rise > Run * 0.5)
	{
		return false;
	}
	FHitResult Hit;
	FCollisionQueryParams SweepQuery(FName(TEXT("SiteClearWay")), false);
	const FCollisionShape ShoulderSphere = FCollisionShape::MakeSphere(22.f);
	for (const double High : {45.0, 115.0})
	{
		if (Trace(Hit, A + Up * High, B + Up * High))
		{
			return false;
		}
		if (GetWorld() && GetWorld()->SweepSingleByChannel(
			Hit, A + Up * High, B + Up * High, FQuat::Identity, ECC_Visibility, ShoulderSphere, SweepQuery))
		{
			return false;
		}
	}
	// ...and floor (or bare ground) all the way: no basin, no drop, nothing stood up out of it.
	const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Run / 120.0), 2, 16);
	for (int32 Step = 1; Step < Steps; ++Step)
	{
		const FVector At = FMath::Lerp(A, B, static_cast<double>(Step) / Steps);
		if (Trace(Hit, At + Up * 110.0, At - Up * 260.0) && FMath::Abs(FVector::DotProduct(Hit.ImpactPoint - At, Up)) > 38.0)
		{
			return false;
		}
	}
	return true;
}

struct FSpaceSiteRouting
{
	FSpaceWalkNet Graph;
	FSpaceWalkNet::FSearch Query;
	int32 FirstDistrict = MAX_int32;
	TSet<int32> Adjusted;

	bool Measured(int32 Id) const { return Id >= FirstDistrict || Adjusted.Contains(Id); }

	static planet::Vec3d Point(const FVector& P) { return {P.X, P.Y, P.Z}; }
};

void FSpaceQuarterWalks::RecordArrival(ASpaceSite& Site, const FVector& FloorCm)
{
	if (!Site.QuarterWalks || !Site.WalkIndex) { return; }
	const auto& Network = *Site.QuarterWalks;
	auto& Result = Site.QuarterWalks->Arrival;
	Result = {};
	const int32 Base = Site.WalkIndex->FirstDistrict;
	if (!Site.Nodes.IsValidIndex(Base)) { return; }
	const auto& Graph = Site.WalkIndex->Graph;
	const auto From = FSpaceSiteRouting::Point(FloorCm);
	const auto Local = [&Site](const FVector& At)
	{
		return ASpaceSite::SiteMetersFromLocalCm(Site.GetActorTransform().InverseTransformPositionNoScale(At),true);
	};
	std::vector<int> Starts;
	for (int32 Id : Graph.Nearby(From,64,900.))
	{
		if (Site.QuarterConnection(FloorCm,Site.Nodes[Id])) { Starts.push_back(Id); }
	}
	Result.Starts = static_cast<int32>(Starts.size());
	const auto Reaches = [&](int32 Goal)
	{
		for (int32 Id : Starts) { if (Graph.SameIsland(Id,Goal)) { return true; } }
		return false;
	};
	for (int32 Gate : Network.Portals) { if (Reaches(Base+Gate)) { ++Result.Portals; } }
	int32 End = INDEX_NONE;
	for (int32 Door : Network.Doors)
	{
		const int32 Id = Base+Door;
		if (!Reaches(Id)) { continue; }
		++Result.Doors;
		if (End == INDEX_NONE || FVector::DistSquared(FloorCm,Site.Nodes[Id]) < FVector::DistSquared(FloorCm,Site.Nodes[End]))
		{
			End = Id;
		}
	}
	const int32 Nearest = Graph.Closest(From);
	UE_LOG(LogTemp,Display,TEXT("[quarters-arrival] floor=%s nearest_m=%.2f starts=%d doors=%d/%d portals=%d/%d"),
		*Local(FloorCm).ToString(), Nearest>=0 ? FVector::Dist(FloorCm,Site.Nodes[Nearest])*.01 : -1.,
		Result.Starts,Result.Doors,Network.Doors.Num(),Result.Portals,Network.Portals.Num());
	if (End == INDEX_NONE) { return; }
	FSpaceWalkNet::FSearch Search;
	const auto Walk = Graph.Route(From,FSpaceSiteRouting::Point(Site.Nodes[End]),Starts,{End},Search);
	Result.DistanceM = Walk.Length*.01;
	Result.Path.Add(Local(FloorCm));
	for (int32 Id : Walk.Nodes)
	{
		const FVector Step = Local(Site.Nodes[Id]);
		if (FVector::DistSquared(Result.Path.Last(),Step) > .000001) { Result.Path.Add(Step); }
	}
	UE_LOG(LogTemp,Display,TEXT("[quarters-arrival] shop=%s via=%d distance_m=%.2f"),
		*Local(Site.Nodes[End]).ToString(),Result.Path.Num(),Result.DistanceM);
}

void ASpaceSite::BuildNav()
{
	// The legacy street tape repeats identical directed segments in many
	// named walks. Only the first synchronous NEXT survey can share their
	// answers. Keep live movement, doorway tests and repopulation uncached.
	const bool bNextSurvey = SiteKeyName == TEXT("meridian_next_v2");
	const bool bCheckReuse = bNextSurvey && FParse::Param(FCommandLine::Get(), TEXT("CheckMeridianNavReuse"));
	const bool bRequestReuse = bCheckReuse || (bNextSurvey && FParse::Param(FCommandLine::Get(), TEXT("MeridianNavReuse")));
	const bool bTraceNav = bRequestReuse || (bNextSurvey && FParse::Param(FCommandLine::Get(), TEXT("TraceMeridianHISM")));
	const double SurveyStart = bTraceNav ? FPlatformTime::Seconds() : 0.;
	const UWorld* NavWorld = GetWorld();
	const bool bReuse = bRequestReuse && !WalkIndex && People.IsEmpty() && IsInGameThread()
		&& NavWorld && !NavWorld->bInTick && NavWorld->WorldType == EWorldType::Game && NavWorld->GetNetMode() == NM_Standalone;
	Nodes.Reset();
	WalkIndex = MakeShared<FSpaceSiteRouting>();
	TArray<TArray<int32>> Links;
	SpotNodes.Init(-1, Spots.Num());
	Users.SetNum(Spots.Num());
	TArray<int32> PathOf;
	TSet<int32> GradeSamples;
	const auto Join = [&Links](const int32 A, const int32 B)
	{
		if (A != B)
		{
			Links[A].AddUnique(B);
			Links[B].AddUnique(A);
		}
	};
	// The walks themselves, in steps of 5 m (or 12 m on huge megacities with >150 paths for fast O(N) spatial-hashed nav!).
	const double WalkStepCm = Paths.Num() > 150 ? 1200.0 : 500.0;
	// Small sites specify walk elevations at the survey datum. The
	// actual pavement and entrances may sit a step above it. Project
	// before checking knee clearance or stitching doorways to walks.
	const FVector NavUp = GetActorUpVector();
	const bool bGradeWalks = !Passages.IsEmpty() && Paths.Num() < 150;
	// A trial, off unless asked for: lays walks over open land onto the land. The two looks below miss many decks and terraces (3141 points
	// of the old Meridian were moved, up to the limit), and no point of Fallow, which it was written for, was more than 18 cm off.
	static const bool bLayWalks = FParse::Param(FCommandLine::Get(), TEXT("LayWalks"));
	const ASpaceGameMode* LandGame = GetWorld() ? GetWorld()->GetAuthGameMode<ASpaceGameMode>() : nullptr;
	const APlanetActor* Land = LandGame && !OrbitalShuttle && !bNextSurvey && bLayWalks ? LandGame->BodyAt(GetActorLocation()) : nullptr;
	int32 LandMoved = 0;
	double LandMost = 0.;
	const auto SurfaceAt = [&](const FVector& Raw) -> FVector
	{
		if (bGradeWalks)
		{
			FHitResult Hit;
			if (Trace(Hit, Raw + NavUp * 78., Raw - NavUp * 62.) && Hit.ImpactNormal.Dot(NavUp) > .64)
			{
				return Hit.ImpactPoint;
			}
		}
		if (Land)
		{
			const double High = (Land->GroundUnder(Raw)-Raw).Dot(NavUp);
			FHitResult Built;
			if (FMath::Abs(High) > 5. && FMath::Abs(High) < 260. && !Trace(Built, Raw+NavUp*60., Raw-NavUp*45.) && !Trace(Built, Raw+NavUp*100., Raw+NavUp*(FMath::Max(High, 0.)+230.)))
			{
				if (FMath::Abs(High) > 20.) { ++LandMoved; }
				if (FMath::Abs(High) > FMath::Abs(LandMost)) { LandMost = High; }
				return Raw+NavUp*High;
			}
		}
		return Raw;
	};
	// Exact world doubles in order. Do not snap, reverse or weld edges.
	TMap<TPair<FVector, FVector>, bool> Clearance;
	int32 Requests = 0, Hits = 0, Mismatches = 0;
	auto TestSegment = [&](const FVector& A, const FVector& B)
	{
		if (bTraceNav) { ++Requests; }
		if (!bReuse) { return ClearWay(A, B); }
		const TPair<FVector, FVector> Segment(A, B);
		if (const bool* Seen = Clearance.Find(Segment))
		{
			++Hits;
			if (!bCheckReuse) { return *Seen; }
			// Proof mode always uses the real sweep, even on a mismatch.
			const bool Fresh = ClearWay(A, B);
			if (*Seen != Fresh) { ++Mismatches; }
			return Fresh;
		}
		const bool Result = ClearWay(A, B);
		Clearance.Add(Segment, Result);
		return Result;
	};
	for (int32 Which = 0; Which < Paths.Num() + Passages.Num(); ++Which)
	{
		const bool bPassage = Which >= Paths.Num();
		const bool bOpen = bPassage || OpenWalks.Contains(Which);
		const int32 SourceIndex = bPassage ? Which - Paths.Num() : Which;
		const auto* Grade = QuarterWalks ? QuarterWalks->Approach(SourceIndex,bPassage) : nullptr;
		const TArray<FVector>& Original = bPassage ? Passages[SourceIndex] : Paths[SourceIndex];
		const TArray<FVector>& Loop = Grade ? *Grade : Original;
		const int32 First = Nodes.Num();
		for (int32 Index = 0; Index < Loop.Num() - (bOpen ? 1 : 0); ++Index)
		{
			const FVector& A = Loop[Index];
			const FVector& B = Loop[(Index + 1) % Loop.Num()];
			const int32 Steps = FMath::Max(FMath::CeilToInt32(FVector::Dist(A, B) / WalkStepCm), 1);
			for (int32 Step = 0; Step < Steps; ++Step)
			{
				Nodes.Add(SurfaceAt(FMath::Lerp(A, B, static_cast<double>(Step) / Steps)));
				PathOf.Add(Which);
			}
		}
		if (bOpen)
		{
			Nodes.Add(SurfaceAt(Loop.Last()));
			PathOf.Add(Which);
		}
		Links.SetNum(Nodes.Num());
		const int32 Count = Nodes.Num() - First;
		if (Grade)
		{
			// A sample midway up a ramp is not a new road junction.
			for (int32 Node=First; Node<Nodes.Num(); ++Node)
			{
				WalkIndex->Adjusted.Add(Node);
				if (!Original.ContainsByPredicate([&](const FVector& P)
					{ return FVector::VectorPlaneProject(Nodes[Node]-P,NavUp).SizeSquared() < 1.; }))
				{
					GradeSamples.Add(Node);
				}
			}
		}
		for (int32 Index = 0; Index < Count - (bOpen ? 1 : 0); ++Index)
		{
			const int32 NodeA = First + Index;
			const int32 NodeB = First + (Index + 1) % Count;
			// Always verify wrap-around edge (and any long segment) so walk paths never cut straight through buildings!
			if (!Grade && (bGradeWalks || bPassage || Index + 1 == Count || FVector::DistSquared(Nodes[NodeA], Nodes[NodeB]) > FMath::Square(600.0)))
			{
				if (!TestSegment(Nodes[NodeA], Nodes[NodeB]))
				{
					continue;
				}
			}
			Join(NodeA, NodeB);
		}
	}
	// One walk to another, wherever they pass close with nothing between (2D spatial hash -> O(N) instead of O(N^2)!).
	const int32 OnWalks = Nodes.Num();
	int32 Crossings = 0;
	constexpr double CrossRadiusCm = 1100.0;
	constexpr double CrossRadiusSq = CrossRadiusCm * CrossRadiusCm;
	const FTransform InvSiteXform = GetActorTransform().Inverse();
	auto GridCellOf = [&InvSiteXform](const FVector& WorldPos) -> FIntPoint
	{
		const FVector Local = InvSiteXform.TransformPositionNoScale(WorldPos);
		return FIntPoint(
			FMath::FloorToInt32(Local.X / CrossRadiusCm),
			FMath::FloorToInt32(Local.Y / CrossRadiusCm));
	};
	TMap<FIntPoint, TArray<int32>> NavGrid;
	NavGrid.Reserve(FMath::Max(64, OnWalks / 3));
	for (int32 A = 0; A < OnWalks; ++A)
	{
		if (GradeSamples.Contains(A)) { continue; }
		NavGrid.FindOrAdd(GridCellOf(Nodes[A])).Add(A);
	}
	for (int32 A = 0; A < OnWalks; ++A)
	{
		if (GradeSamples.Contains(A)) { continue; }
		const FIntPoint BaseCell = GridCellOf(Nodes[A]);
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			for (int32 Dy = -1; Dy <= 1; ++Dy)
			{
				if (const TArray<int32>* Bucket = NavGrid.Find(FIntPoint(BaseCell.X + Dx, BaseCell.Y + Dy)))
				{
					for (const int32 B : *Bucket)
					{
						if (B > A && PathOf[A] != PathOf[B] && FVector::DistSquared(Nodes[A], Nodes[B]) < CrossRadiusSq && TestSegment(Nodes[A], Nodes[B]))
						{
							Join(A, B);
							++Crossings;
						}
					}
				}
			}
		}
	}
	const uint64 SurveyBytes = static_cast<uint64>(Clearance.GetAllocatedSize());
	Clearance.Empty();
	// Each spot where someone stands, to the walks near it (via spatial grid).
	int32 Reached = 0;
	constexpr double SpotReachSq = 3200.0 * 3200.0;
	for (int32 Spot = 0; Spot < Spots.Num(); ++Spot)
	{
		const FVector At = SurfaceAt(Spots[Spot].AtCm);
		TArray<int32> Near;
		const FIntPoint SpotCell = GridCellOf(At);
		for (int32 Dx = -3; Dx <= 3; ++Dx)
		{
			for (int32 Dy = -3; Dy <= 3; ++Dy)
			{
				if (const TArray<int32>* Bucket = NavGrid.Find(FIntPoint(SpotCell.X + Dx, SpotCell.Y + Dy)))
				{
					for (const int32 Node : *Bucket)
					{
						if (FVector::DistSquared(Nodes[Node], At) < SpotReachSq)
						{
							Near.Add(Node);
						}
					}
				}
			}
		}
		Near.Sort([this, At](const int32 A, const int32 B) { return FVector::DistSquared(Nodes[A], At) < FVector::DistSquared(Nodes[B], At); });
		const int32 Mine = Nodes.Add(At);
		Links.AddDefaulted();
		int32 Joined = 0;
		for (int32 Index = 0; Index < Near.Num() && Index < 10 && Joined < 2; ++Index)
		{
			if (!Links[Near[Index]].IsEmpty() && ClearWay(At, Nodes[Near[Index]]))
			{
				Join(Mine, Near[Index]);
				++Joined;
			}
		}
		SpotNodes[Spot] = Joined > 0 ? Mine : -1;
		Reached += Joined > 0 ? 1 : 0;
	}
	// Attach the measured network only at its actual pavement ends and
	// retained lobbies. Running the 11 m proximity pass on these vertices
	// would shortcut the turns of the market lanes and the station stairs.
	TArray<int32> JoinedPortals;
	if (QuarterWalks)
	{
		const int32 Base = Nodes.Num();
		WalkIndex->FirstDistrict = Base;
		for (const FVector& P : QuarterWalks->Points) { Nodes.Add(ToWorld(P)); }
		Links.SetNum(Nodes.Num());
		for (FIntPoint Edge : QuarterWalks->Edges) { Join(Base+Edge.X, Base+Edge.Y); }
		for (int32 Portal : QuarterWalks->Portals)
		{
			const int32 Gate = Base+Portal;
			const FVector At = Nodes[Gate];
			const FIntPoint Cell = GridCellOf(At);
			TArray<int32> Near;
			for (int32 Dx=-1; Dx<=1; ++Dx)
			{
				for (int32 Dy=-1; Dy<=1; ++Dy)
				{
					const auto* Bucket = NavGrid.Find(Cell + FIntPoint(Dx,Dy));
					if (!Bucket) { continue; }
					for (int32 Node : *Bucket)
					{
						const FVector D = Nodes[Node]-At;
						if (!Links[Node].IsEmpty() && D.SizeSquared() < FMath::Square(875.)
							&& FMath::Abs(D.Dot(NavUp)) < 65.) { Near.Add(Node); }
					}
				}
			}
			Near.Sort([this,At](int32 A, int32 B)
				{ return FVector::DistSquared(Nodes[A],At) < FVector::DistSquared(Nodes[B],At); });
			for (int32 Node : Near)
			{
				if (QuarterConnection(At,Nodes[Node]))
				{
					Join(Gate,Node);
					JoinedPortals.Add(Gate);
					break;
				}
			}
		}
	}
	if (Land) { UE_LOG(LogTemp, Display, TEXT("[walks] %s: %d of %d points of its walks brought more than 20 cm onto the land, the worst by %.0f cm"), *SiteName(), LandMoved, Nodes.Num(), LandMost); }
	WalkIndex->Graph.Build(Nodes.Num(), [this](int I) { return FSpaceSiteRouting::Point(Nodes[I]); },
		[&Links](int I) -> const TArray<int32>& { return Links[I]; });
	if (QuarterWalks)
	{
		const int32 Base = WalkIndex->FirstDistrict;
		const auto ReachedFromCity = [&](int32 Id)
		{
			return JoinedPortals.ContainsByPredicate([&](int32 Gate)
				{ return WalkIndex->Graph.SameIsland(Base+Id,Gate); });
		};
		QuarterWalks->Connected = JoinedPortals.Num();
		QuarterWalks->Reached = 0;
		for (int32 Door : QuarterWalks->Doors)
		{
			if (ReachedFromCity(Door)) { ++QuarterWalks->Reached; }
		}
		QuarterWalks->UpperReached = 0;
		for (int32 Landing : QuarterWalks->Upper)
		{
			if (ReachedFromCity(Landing)) { ++QuarterWalks->UpperReached; }
		}
		QuarterWalks->bThrough = !QuarterWalks->Portals.ContainsByPredicate(
			[&](int32 Gate) { return !ReachedFromCity(Gate); });
		UE_LOG(LogTemp,Display,TEXT("[quarters] streets vertices=%d edges=%d contacts=%d/%d access=%d doors=%d/%d approaches=%d/%d"),
			QuarterWalks->Points.Num(),QuarterWalks->Edges.Num(),QuarterWalks->Connected,QuarterWalks->Portals.Num(),
			QuarterWalks->bThrough,QuarterWalks->Reached,QuarterWalks->Doors.Num(),QuarterWalks->Fitted(),QuarterWalks->Requested());
	}
	if (bTraceNav)
	{
		const double ElapsedMs = (FPlatformTime::Seconds() - SurveyStart) * 1000.;
		uint32 GraphCrc = FCrc::MemCrc32(Nodes.GetData(), Nodes.Num() * sizeof(FVector));
		for (const auto& Neighbours : Links)
		{
			const int32 Degree = Neighbours.Num();
			GraphCrc = FCrc::MemCrc32(&Degree, sizeof(Degree), GraphCrc);
			if (Degree) { GraphCrc = FCrc::MemCrc32(Neighbours.GetData(), Degree * sizeof(int32), GraphCrc); }
		}
		UE_LOG(LogTemp, Display, TEXT("[meridian-nav] reuse=%d check=%d probes=%d hits=%d mismatches=%d map_bytes=%llu graph=%08x ms=%.2f"),
			int32(bReuse), int32(bCheckReuse), Requests, Hits, Mismatches, SurveyBytes, GraphCrc, ElapsedMs);
	}
	// The way in and out: the point of the walks farthest from the middle.
	GateCm = GetActorLocation();
	double Farthest = -1.0;
	for (int32 Node = 0; Node < OnWalks; ++Node)
	{
		const double Out = FVector::DistSquared(Nodes[Node], GetActorLocation());
		if (Out > Farthest)
		{
			Farthest = Out;
			GateCm = Nodes[Node];
		}
	}
	UE_LOG(LogTemp, Display, TEXT("[site] walk net: %d points on %d walks, %d crossings between them, %d of %d spots reached"), OnWalks, Paths.Num() + Passages.Num(), Crossings, Reached, Spots.Num());
}

int32 ASpaceSite::NearestNode(const FVector& AtCm) const
{
	return WalkIndex ? WalkIndex->Graph.Closest(FSpaceSiteRouting::Point(AtCm)) : INDEX_NONE;
}

bool ASpaceSite::QuarterConnection(const FVector& A, const FVector& B) const
{
	const double Distance = FVector::Dist(A,B);
	if (Distance < 5.) { return true; }
	if (Distance > 900. || !ClearWay(A,B)) { return false; }
	const FVector Up = GetActorUpVector();
	const int32 Samples = FMath::Max(2,FMath::CeilToInt32(Distance/70.));
	for (int32 I=1; I<Samples; ++I)
	{
		FHitResult Hit;
		const FVector P = FMath::Lerp(A,B,double(I)/Samples);
		if (!Trace(Hit,P+Up*49.,P-Up*44.) || Hit.ImpactNormal.Dot(Up) < .65
			|| FMath::Abs((Hit.ImpactPoint-P).Dot(Up)) > 26.) { return false; }
	}
	return true;
}

TArray<FVector> ASpaceSite::Route(const FVector& FromCm, const FVector& ToCm, bool* bKeepTurns) const
{
	if (bKeepTurns) { *bKeepTurns = false; }
	TArray<FVector> Out;
	const int32 Start = NearestNode(FromCm);
	const int32 End = NearestNode(ToCm);
	if (Start < 0 || End < 0)
	{
		Out.Add(ToCm);
		return Out;
	}
	const auto Entry = [&](const FVector& At, int32 Nearest) -> std::vector<int>
	{
		if (!QuarterWalks || !WalkIndex->Measured(Nearest) || QuarterConnection(At,Nodes[Nearest]))
		{
			return {Nearest};
		}
		// The closest measured point can be just across a wall.
		for (int I : WalkIndex->Graph.Nearby(FSpaceSiteRouting::Point(At),16,875.))
		{
			if (I != Nearest && QuarterConnection(At,Nodes[I])) { return {I}; }
		}
		return {};
	};
	const auto Path = WalkIndex->Graph.Route(FSpaceSiteRouting::Point(FromCm), FSpaceSiteRouting::Point(ToCm),
		Entry(FromCm,Start),Entry(ToCm,End),WalkIndex->Query);
	if (Path.Nodes.empty()) { return Out; }
	Out.Reserve(static_cast<int32>(Path.Nodes.size()) + 1);
	bool bMeasured = false;
	for (const int I : Path.Nodes)
	{
		Out.Add(Nodes[I]);
		bMeasured |= QuarterWalks && WalkIndex->Measured(I);
	}
	if (bKeepTurns) { *bKeepTurns = bMeasured; }
	// (Not back to the first point if the second is as near, nor on to the last past where one is going.)
	if (!bMeasured && Out.Num() >= 2 && FVector::Dist(FromCm, Out[1]) < FVector::Dist(Out[0], Out[1]) + 60.0)
	{
		Out.RemoveAt(0);
	}
	if (!bMeasured && Out.Num() >= 2 && FVector::Dist(Out[Out.Num() - 2], ToCm) < FVector::Dist(Out[Out.Num() - 2], Out.Last()) + 60.0)
	{
		Out.Pop();
	}
	if (Out.IsEmpty() || FVector::Dist(Out.Last(), ToCm) > 5.0)
	{
		Out.Add(ToCm);
	}
	return Out;
}

TArray<FVector> ASpaceSite::Directions(const FVector& From, const FVector& To, const AActor* Visitor, const AActor* Contact, bool bLocalSearch) const
{
	TArray<FVector> Path;
	const UWorld* World = GetWorld();
	if (!World || !WalkIndex) { return Path; }
	const FVector Up = GetActorUpVector();
	const FQuat Vertical = FRotationMatrix::MakeFromZ(Up).ToQuat();
	// Walking capsule is 34 x 88 cm with a 45 cm step. Lift the sweep
	// above the step band, then test the missing bottom with floor probes.
	const auto Body = FCollisionShape::MakeCapsule(34.f, 65.f);
	FCollisionQueryParams Query(FName(TEXT("GuideClearance")), true);
	if (Visitor) { Query.AddIgnoredActor(Visitor); }
	if (Contact) { Query.AddIgnoredActor(Contact); }
	for (AActor* Npc : People) { Query.AddIgnoredActor(Npc); }
	const auto Clear = [&](const FVector& A, const FVector& B)
	{
		const double Distance = FVector::Dist(A, B);
		const double Rise = FMath::Abs(Up.Dot(A - B));
		if (Distance > 3600. || Rise > FMath::Max(36., .52*Distance)) { return false; }
		if (Distance < 17.) { return true; }
		// The player may be just inside a doorway or separated from the
		// nearest walk by a counter. Check headroom and footing at both
		// ends of the route, including the floor between visible nodes.
		if (World->SweepTestByChannel(A + Up*111., B + Up*111., Vertical, ECC_Pawn, Body, Query)) { return false; }
		const int32 Samples = FMath::Clamp(FMath::CeilToInt(Distance / 133.), 2, 27);
		for (int32 I = 1; I < Samples; ++I)
		{
			const FVector Point = FMath::Lerp(A, B, static_cast<double>(I) / Samples);
			FHitResult Hit;
			if (!World->LineTraceSingleByChannel(Hit, Point + Up*60., Point - Up*61., ECC_Visibility, Query) ||
				Hit.ImpactNormal.Dot(Up) < .57 || FMath::Abs(Up.Dot(Hit.ImpactPoint-Point)) > 44.) { return false; }
		}
		return true;
	};
	if (Clear(From, To)) { Path.Add(To); return Path; }
	const auto Candidates = [&](const FVector& At)
	{
		std::vector<int> List;
		for (int I : WalkIndex->Graph.Nearby(FSpaceSiteRouting::Point(At), 32, 3200.))
		{
			if (Clear(At, Nodes[I])) { List.push_back(I); }
			if (List.size() == 6) { break; }
		}
		return List;
	};
	int32 Tests = 0;
	const double Started = FPlatformTime::Seconds();
	const auto& Streets = WalkIndex->Graph;
	auto FromNodes = Candidates(From);
	auto ToNodes = Candidates(To);
	TArray<FVector> In, Out;
	// Build the search axes in the local tangent plane. A blocked start
	// and a blocked finish can each have a few short turns of their own.
	// Use the same step, headroom and footing tests in either direction.
	const auto LocalWalk = [&](const FVector& Start, const FVector& Destination, TArray<FVector>& Turns,
		std::vector<int>* Join, const std::vector<int>& OtherEnd)
	{
		using FStep = SpaceFootway::FPoint;
		std::vector<int> Neighbours;
		if (Join)
		{
			for (int I : Streets.Nearby(FSpaceSiteRouting::Point(Start), 24, 1460.))
			{
				const FVector D = Nodes[I]-Start;
				const double Run = FVector::VectorPlaneProject(D, Up).Size();
				if (Run < 60. || FMath::Abs(Up.Dot(D)) > Run * .51) { continue; }
				if (!OtherEnd.empty() && !std::any_of(OtherEnd.begin(), OtherEnd.end(),
					[&](int End) { return Streets.SameIsland(I, End); })) { continue; }
				if (std::any_of(Neighbours.begin(), Neighbours.end(), [&](int Prev)
					{ return FVector::DistSquared(Nodes[Prev], Nodes[I]) < 95.*95.; })) { continue; }
				Neighbours.push_back(I);
				if (Neighbours.size() >= 5) { break; }
			}
			if (Neighbours.empty()) { return; }
		}
		const FVector Aim = Join ? Nodes[Neighbours[0]] : Destination;
		const FVector Axis = FVector::VectorPlaneProject(Aim - Start, Up);
		const FVector Along = Axis.GetSafeNormal();
		const FVector Across = Up.Cross(Along);
		const auto Position = [&](const FStep& P) { return Start + Along*P.X + Across*P.Y + Up*P.Z; };
		const auto Probe = [&](const FStep& Here, FStep& Next)
		{
			++Tests;
			const FVector At = Position(Next);
			FHitResult Hit;
			if (!World->LineTraceSingleByChannel(Hit, At + Up*48., At - Up*48., ECC_Pawn, Query) ||
				Hit.ImpactNormal.Dot(Up) < .65) { return false; }
			Next.Z = (Hit.ImpactPoint - Start).Dot(Up);
			return FMath::Abs(Next.Z - Here.Z) <= 44. && Clear(Position(Here), Position(Next));
		};
		const auto Line = [&](const FStep& A, const FStep& B) { return Clear(Position(A), Position(B)); };
		std::vector<FStep> Steps;
		if (Join)
		{
			std::vector<FStep> Doors;
			for (int I : Neighbours)
			{
				const FVector D = Nodes[I]-Start;
				Doors.push_back({Along.Dot(D), Across.Dot(D), Up.Dot(D)});
			}
			int Chosen = -1;
			Steps = SpaceFootway::Connect(Doors, Chosen, Probe, Line);
			if (Chosen < 0 || Steps.empty()) { return; }
			Join->push_back(Neighbours[Chosen]);
			Steps.pop_back(); // The graph supplies this exact endpoint.
		}
		else
		{
			Steps = SpaceFootway::Find(Axis.Size(), Up.Dot(Destination-Start), Probe, Line, 246, 760-Tests);
		}
		for (const FStep& Step : Steps) { Turns.Add(Position(Step)); }
	};
	if (!bLocalSearch && (FromNodes.empty() || ToNodes.empty())) { return Path; }
	if (FromNodes.empty()) { LocalWalk(From, To, In, &FromNodes, ToNodes); }
	if (!FromNodes.empty() && ToNodes.empty()) { LocalWalk(To, From, Out, &ToNodes, FromNodes); }
	const auto RoutePlan = Streets.Route(FSpaceSiteRouting::Point(From), FSpaceSiteRouting::Point(To),
		FromNodes, ToNodes, WalkIndex->Query);
	if (RoutePlan.Nodes.empty())
	{
		if (bLocalSearch) { LocalWalk(From, To, Path, nullptr, ToNodes); }
	}
	else
	{
		Path.Append(In);
		for (const int I : RoutePlan.Nodes)
		{
			if (FVector::DistSquared(Path.IsEmpty() ? From : Path.Last(), Nodes[I]) > 9.) { Path.Add(Nodes[I]); }
		}
		for (int32 I = Out.Num()-1; I >= 0; --I) { Path.Add(Out[I]); }
		if (Path.IsEmpty() || FVector::DistSquared(Path.Last(), To) > FMath::Square(12.)) { Path.Add(To); }
	}
	static const bool bTraceGuide = FParse::Param(FCommandLine::Get(), TEXT("AutoQA")) ||
		FParse::Param(FCommandLine::Get(), TEXT("TraceWalking"));
	if (Tests && bTraceGuide)
	{
		UE_LOG(LogTemp, Display, TEXT("[walk] exits=%d/%d links=%d/%d across=%.1fm probes=%d turns=%d cost=%.2fms"),
			static_cast<int32>(FromNodes.size()), static_cast<int32>(ToNodes.size()), In.Num(), Out.Num(),
			FVector::Dist(From,To)*.01, Tests, Path.Num(), (FPlatformTime::Seconds() - Started)*1000.);
	}
	// Clip only redundant initial steps with a clear approach. Keep the
	// authored turns farther ahead. The next query rechecks them on foot.
	for (int32 I = FMath::Min(Path.Num()-1, 5); I > 0; --I)
	{
		if (Clear(From, Path[I])) { Path.RemoveAt(0, I); break; }
	}
	return Path;
}

FVector ASpaceSite::Refuge(const FVector& FromCm, const uint32 Seed) const
{
	FVector Best = GateCm;
	double BestSq = -1.0;
	uint32 Dice = Seed * 2654435761u + 1u;
	for (int32 Try = 0; Try < 8 && Nodes.Num() > 0; ++Try)
	{
		Dice = Dice * 1664525u + 1013904223u;
		const int32 Node = static_cast<int32>((Dice >> 8) % Nodes.Num());
		const double Sq = FVector::DistSquared(Nodes[Node], FromCm);
		if (Sq > BestSq && WalkIndex && WalkIndex->Graph.Connected(Node))
		{
			BestSq = Sq;
			Best = Nodes[Node];
		}
	}
	return Best;
}

int32 ASpaceSite::FreeSpot(const FString& RoleOrPose, const FVector& NearCm, const AActor* For, const uint32 Seed) const
{
	int32 Best = -1;
	double BestScore = 1.0e30;
	uint32 Dice = Seed * 2246822519u + 7u;
	for (int32 Spot = 0; Spot < Spots.Num(); ++Spot)
	{
		const AActor* User = SpotUser(Spot);
		if ((Spots[Spot].Role != RoleOrPose && Spots[Spot].Pose != RoleOrPose) || !SpotReachable(Spot) || (User && User != For))
		{
			continue;
		}
		// (Near, but not always the very nearest: people have their own likings.)
		Dice = Dice * 1664525u + 1013904223u;
		const double Score = FVector::Dist(Spots[Spot].AtCm, NearCm) * (0.6 + ((Dice >> 8) % 100) * 0.012);
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = Spot;
		}
	}
	return Best;
}

bool ASpaceSite::TakeSpot(const int32 Spot, AActor* By)
{
	if (!Users.IsValidIndex(Spot) || (Users[Spot].IsValid() && Users[Spot].Get() != By))
	{
		return false;
	}
	Users[Spot] = By;
	return true;
}

void ASpaceSite::LeaveSpot(const int32 Spot, const AActor* By)
{
	if (Users.IsValidIndex(Spot) && Users[Spot].Get() == By)
	{
		Users[Spot] = nullptr;
	}
}

int32 ASpaceSite::BusyPad(const ASpaceShip* Ship) const
{
	if (!Ship || !Ship->IsLanded())
	{
		return -1;
	}
	for (int32 Pad = 0; Pad < LandingPads.Num(); ++Pad)
	{
		if (FVector::Dist(Ship->GetActorLocation(), LandingPads[Pad].CentreCm) < LandingPads[Pad].SizeM * 50.0 + 1500.0)
		{
			return Pad;
		}
	}
	return -1;
}

// --- the people -----------------------------------------------------------------------------

ASpaceNpc::ASpaceNpc()
{
	PrimaryActorTick.bCanEverTick = true;
	Capsule = CreateDefaultSubobject<UCapsuleComponent>(TEXT("Capsule"));
	Capsule->InitCapsuleSize(30.f, 90.f);
	Capsule->SetMobility(EComponentMobility::Movable);
	// In the way of people and of the eye (so they can be spoken to), not of ships or shots' physics.
	Capsule->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Capsule->SetCollisionObjectType(ECC_Pawn);
	Capsule->SetCollisionResponseToAllChannels(ECR_Ignore);
	Capsule->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
	Capsule->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Capsule->SetCanEverAffectNavigation(false);
	SetRootComponent(Capsule);
	Body = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Capsule);
	// (The mannequin faces its own +Y; turned to face the actor's +X, soles at the capsule's foot.)
	Body->SetRelativeLocationAndRotation(FVector(0.0, 0.0, -90.0), FRotator(0.0, -90.0, 0.0));
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetCanEverAffectNavigation(false);
	// People are drawn out to a quarter of a kilometre (beyond that they are specks), and only
	// animated while they are on screen.
	Body->SetCullDistance(26000.f);
	Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	Body->bEnableUpdateRateOptimizations = true;
}

void ASpaceNpc::Place(const FVector& FloorCm, const FVector& InFacing)
{
	FloorAt = FloorCm;
	Facing = (InFacing - Up * FVector::DotProduct(InFacing, Up)).GetSafeNormal(UE_SMALL_NUMBER, FVector::CrossProduct(FVector::RightVector, Up).GetSafeNormal());
	// Match Body's local -90.0 cm offset scaled by ActorScale.Z so feet plant at exact 0.0 cm on FloorCm!
	const double HalfHeightScaled = 90.0 * FMath::Max(GetActorScale3D().Z, 0.5);
	SetActorLocationAndRotation(FloorCm + Up * HalfHeightScaled, FRotationMatrix::MakeFromZX(Up, Facing).ToQuat());
}

bool ASpaceNpc::HasAppearance() const
{
	return Body && Body->GetSkeletalMeshAsset();
}

bool ASpaceNpc::HasVisibleAppearance(const float RenderedWithinSeconds) const
{
	if (IsHidden() || !HasAppearance()) { return false; }
	const auto Drawn = [RenderedWithinSeconds](const USkinnedMeshComponent* Part)
	{
		return Part && Part->IsRegistered() && Part->bRenderInMainPass && Part->IsVisible() && Part->GetSkinnedAsset()
			&& (RenderedWithinSeconds < 0.f || Part->WasRecentlyRendered(RenderedWithinSeconds));
	};
	if (Drawn(Body)) { return true; }
	for (const auto& Weak : ResidentParts)
	{
		if (Drawn(Cast<USkinnedMeshComponent>(Weak.Get()))) { return true; }
	}
	return false;
}

// A wall or a storey between the player and a citizen is a stronger
// signal than distance. Three conservative rays must all hit opaque
// architecture. The moving street proxy still draws and casts shadows.
// One clear ray makes the whole person eligible, so a doorway is enough.
bool ASpaceNpc::BehindBuilding(const FVector& Eye, double Now)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceIndoorSight);
	const bool bJump = FVector::DistSquared(Eye, LastScreenEye) > 480.*480.;
	if (!bJump && Now < NextScreenTest) { return bScreened; }
	if (bJump) { ClearUntil = 0.; }
	LastScreenEye = Eye;
	const FVector Centre = GetActorLocation();
	const FVector UpAxis = GetActorUpVector();
	const FVector Side = UpAxis.Cross(Centre - Eye).GetSafeNormal();
	const FVector Shoulder = Centre + UpAxis * (IsSeated() ? 20. : 57.);
	FCollisionQueryParams Query(TEXT("ResidentInRoom"), false, this);
	FCollisionObjectQueryParams Buildings(ECC_WorldStatic);
	const auto Blocked = [&](const FVector& Aim)
	{
		FHitResult Hit;
		if (!GetWorld()->LineTraceSingleByObjectType(Hit, Eye, Aim, Buildings, Query)) { return false; }
		const UStaticMeshComponent* Piece = Cast<UStaticMeshComponent>(Hit.GetComponent());
		if (!Piece || !Piece->IsVisible() || !Piece->GetStaticMesh() || Hit.Distance < 14.f) { return false; }
		// A translucent panel, foliage card or a simple collision proxy
		// should never cause a close visible face to lose its features.
		if (Piece->GetStaticMesh()->GetBounds().SphereRadius < 135.) { return false; }
		const int32 N = Piece->GetNumMaterials();
		for (int32 Index = 0; Index < N; ++Index)
		{
			const UMaterialInterface* Mat = Piece->GetMaterial(Index);
			if (!Mat || Mat->GetBlendMode() != BLEND_Opaque) { return false; }
		}
		return N > 0;
	};
	const bool bHiddenRoom = Blocked(Shoulder + UpAxis * 31.) && Blocked(Shoulder - 34. * Side)
		&& Blocked(Centre + 34. * Side - UpAxis * 54.);
	if (!bHiddenRoom) { ClearUntil = Now + 1.15; }
	bScreened = bHiddenRoom && Now >= ClearUntil;
	NextScreenTest = Now + (bScreened ? .155 : .29) + (AppearanceSeed % 9u) * .009;
	return bScreened;
}

FString ASpaceNpc::WardrobeRegion() const
{
	// The player's own people dress for the ship, whatever port they signed on in.
	if (bCrew && CrewTrade >= 0) { return TEXT("ship"); }
	// City staff have a site place, strollers sometimes have only their
	// parent body, and itinerant residents can have no home at all.
	if (IsValid(Site.Get()))
	{
		if (Site->SiteName().StartsWith(TEXT("mos_karran"))) { return TEXT("mos_karran"); }
		if (Site->SiteName().StartsWith(TEXT("meridian"))) { return TEXT("meridian"); }
	}
	if (Home == FSpaceSystem::Kharis) { return TEXT("mos_karran"); }
	if (Home == FSpaceSystem::Meridian) { return TEXT("meridian"); }
	return {};
}

bool ASpaceNpc::ReadyForCloseup(bool bAllowRequest)
{
	static const bool bImmediate = FParse::Param(FCommandLine::Get(), TEXT("SyncResidentRigs"));
	if (bImmediate) { return true; }
	if (!bCloseupQueued)
	{
		if (!bAllowRequest) { return false; }
		CloseupRequest = SpaceMetaHuman::StreamAppearance(RawRole, static_cast<int32>(PortraitSeed), WardrobeRegion());
		// Load the current shift's item alongside the rig, independently of
		// face readiness. A different assignment can replace it at any time.
		FName Item = ActiveScheduleDecision.SuggestedHeldProp;
		if (Item.IsNone() && HasActiveSmartClaim() && !ActiveSmartClaim.HeldPropPool.IsEmpty())
		{
			Item = FName(*ActiveSmartClaim.HeldPropPool[0]);
		}
		if (!Item.IsNone()) { PrepareRoutineProp(Item); }
		bCloseupQueued = true;
		if (ProfileResidentSpawns())
		{
			int32 Loaded = 0, Requested = 0;
			if (CloseupRequest) { CloseupRequest->GetLoadedCount(Loaded, Requested); }
			UE_LOG(LogTemp, Display, TEXT("[resident-spawn] request %s seed=%d loaded=%d/%d"),
				*RawRole, static_cast<int32>(PortraitSeed), Loaded, Requested);
		}
	}
	return SpaceMetaHuman::IsAppearanceReady(CloseupRequest);
}

void ASpaceNpc::DropCloseupRequest()
{
	CloseupRequest.Reset();
	bCloseupQueued = false;
	// A resident behind the camera can retain a live capsule with no rig.
	if (!RoutinePropId.IsNone() && !HasAppearance()) { PrepareRoutineProp(NAME_None); }
}

void ASpaceNpc::BuildAppearance(const bool bDistant)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceResidentRig);
	const double Started = FPlatformTime::Seconds();
	const FString& InRole = RawRole;
	const uint32 Seed = PortraitSeed;
	const FPerson& Person = Part(InRole);
	SetActorEnableCollision(!bAway && !IsDead());
	Body->SetComponentTickEnabled(true);
	Body->SetComponentTickInterval(0.f);
	if (IsDead() && !Body->GetSkeletalMeshAsset())
	{
		// (A body that has been let go is no longer held by the capsule, nor where it was made.)
		if (Body->GetAttachParent() != GetRootComponent()) { Body->AttachToComponent(GetRootComponent(), FAttachmentTransformRules::KeepRelativeTransform); }
		Body->SetRelativeLocationAndRotation(FVector(0.0, 0.0, -90.0), FRotator(0.0, -90.0, 0.0));
	}
	if (!Body->GetSkeletalMeshAsset())
	{
		TArray<USceneComponent*> MetaHumanParts;
		const FString RegionHint = WardrobeRegion();
		bDistantBody = bDistant;
		bool bDressed = false;
		// Simple crowd meshes have no groom binding or cloth deformation.
		// Skin these directly in the vertex shader. Allocating a persistent
		// GPU skin-cache section per button, eye and hair card is expensive
		// in a plaza, especially when most residents are behind buildings.
		Body->SkinCacheUsage.Reset();
		Body->SetForcedLOD(0);
		const bool bMetaHuman = !bDistant && SpaceMetaHuman::ApplyToCharacter(
			Body, this, InRole, static_cast<int32>(Seed), false, MetaHumanParts, RegionHint, true);
		bIsMetaHumanBody = bMetaHuman;
		static const bool bNearBounce = !FParse::Param(FCommandLine::Get(), TEXT("NoPortraitBounce"));
		Body->SetLightingChannels(true, bNearBounce && !bDistant, false);
		for (USceneComponent* PartComp : MetaHumanParts)
		{
			ResidentParts.Add(PartComp);
			if (bNearBounce)
			{
				if (UPrimitiveComponent* Surface = Cast<UPrimitiveComponent>(PartComp))
				{
					Surface->SetLightingChannels(true, true, false);
				}
			}
		}
		if (!bMetaHuman)
		{
			// A demoted resident reuses the pose source as the visible street mesh.
			Body->SetCastHiddenShadow(false);
			Body->SetVisibility(true, false);
			Body->SetRenderInMainPass(true);
			Body->SetRenderInDepthPass(true);
			Body->SetCastShadow(!bDistant);
			Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
			USkeletalMesh* Shape = nullptr;
			// The figure in the distance wears what the same person wears close up.
			if (const FString Street = bDistant ? SpaceMetaHuman::StreetFigure(InRole, static_cast<int32>(Seed), RegionHint) : FString(); !Street.IsEmpty())
			{
				Shape = LoadObject<USkeletalMesh>(nullptr, *(Street + TEXT(".") + FPackageName::GetShortName(Street)));
				bDressed = Shape != nullptr;
			}
			if (!Shape) { Shape = PersonMesh(Person, Seed, bDistant); }
			static const bool bCacheAll = FParse::Param(FCommandLine::Get(), TEXT("CacheResidentSkins"));
			if (Shape && bDistant && !bCacheAll)
			{
				Body->SkinCacheUsage.Init(ESkinCacheUsage::Disabled, Shape->GetLODNum());
			}
			Body->SetSkeletalMesh(Shape);
			if (UMaterialInstanceDynamic* Skin = bDressed ? Body->CreateDynamicMaterialInstance(0) : nullptr)
			{
				SpaceMetaHuman::PaintStreetFigure(Skin, InRole, static_cast<int32>(Seed), RegionHint);
			}
			if (bDressed)
			{
				if (USceneComponent* Hat = SpaceMetaHuman::PutOnHeadwear(Body, this, InRole, static_cast<int32>(Seed), RegionHint)) { ResidentParts.Add(Hat); }
			}
		}
		Body->SetAnimInstanceClass(bMetaHuman ? SpaceMetaHuman::ResolveBodyAnimClass() : USpaceAnimInstance::StaticClass());
		// The face mesh extends down to the shoulders. Start its native
		// masking pass with the garment, before the first presentation tick.
		// Otherwise a close resident shows a frame of bind-pose shoulders.
		if (bMetaHuman)
		{
			if (USpaceAnimInstance* Pose = Cast<USpaceAnimInstance>(Body->GetAnimInstance()))
			{
				Pose->Bridge.bMetaHumanPipelineActive = true;
				Pose->Bridge.PlanetUpWorld = Up;
				const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
				if (PC && PC->PlayerCameraManager)
				{
					const double Dist = FVector::Dist(PC->PlayerCameraManager->GetCameraLocation(), GetActorLocation());
					if (Dist < 825.)
					{
						Pose->Bridge.ViewerDistanceCm = static_cast<float>(Dist);
						SpaceMetaHuman::UpdateFaceLodAndRigLogic(this, Pose->Bridge, FMath::Max(0, ActiveNearFaceSlotIndex));
					}
				}
			}
		}
		if (!bMetaHuman && !bDressed)
		{
			// The same few people play many parts: each wears their clothes in colours of their own.
			static const FLinearColor Dyes[] = {FLinearColor(1.f, 1.f, 1.f), FLinearColor(0.72f, 0.8f, 0.95f), FLinearColor(0.95f, 0.8f, 0.66f), FLinearColor(0.7f, 0.86f, 0.74f),
				FLinearColor(0.62f, 0.62f, 0.66f), FLinearColor(1.f, 0.72f, 0.6f), FLinearColor(0.85f, 0.83f, 0.6f)};
			const TArray<FName> Slots = Body->GetMaterialSlotNames();
			for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
			{
				const FString SlotName = Slots[Slot].ToString();
				if (SlotName.StartsWith(TEXT("skin")) || SlotName.StartsWith(TEXT("hair")) || SlotName.StartsWith(TEXT("eye")) || SlotName.StartsWith(TEXT("lash"))
					|| SlotName.StartsWith(TEXT("metal")))
				{
					continue;
				}
				if (UMaterialInstanceDynamic* Dyed = Body->CreateDynamicMaterialInstance(Slot))
				{
					Dyed->SetVectorParameterValue(TEXT("Tint"), Dyes[(Seed + Slot * 3U) % UE_ARRAY_COUNT(Dyes)]);
				}
			}
		}
	}
	PutThingsAside(false);
	if (!bDistant) { DropCloseupRequest(); }
	const double BuildMs = (FPlatformTime::Seconds() - Started) * 1000.0;
	if (BuildMs >= 8.0)
	{
		UE_LOG(LogTemp, Display, TEXT("[population] %s appearance %.1f ms"), *InRole, BuildMs);
	}
}

/** A bag or a cup hung on at the hand of a body that was no longer there: at the person's feet, and the engine complained of it with every step. -PriorLooseThings. */
void ASpaceNpc::PutThingsAside(const bool bAside)
{
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorLooseThings"));
	if (bPrior || !Body) { return; }
	if (bAside)
	{
		for (USceneComponent* Thing : TArray<USceneComponent*>(Body->GetAttachChildren()))
		{
			if (!IsValid(Thing) || Thing == HeldPropMeshComp || Thing->bHiddenInGame) { continue; }
			PutAside.Emplace(Thing, Thing->GetAttachSocketName());
			Thing->SetHiddenInGame(true, true);
			if (!Thing->GetAttachSocketName().IsNone()) { Thing->AttachToComponent(Body, FAttachmentTransformRules::KeepRelativeTransform); }
		}
		return;
	}
	if (!Body->GetSkeletalMeshAsset()) { return; }
	for (const auto& Each : PutAside)
	{
		USceneComponent* Thing = Each.Key.Get();
		if (!Thing) { continue; }
		// (Unless it has gone somewhere else meanwhile.)
		if (Thing->GetAttachParent() == Body && Thing->GetAttachSocketName().IsNone() && !Each.Value.IsNone()) { Thing->AttachToComponent(Body, FAttachmentTransformRules::KeepRelativeTransform, Each.Value); }
		Thing->SetHiddenInGame(false, true);
	}
	PutAside.Reset();
}

void ASpaceNpc::ReleaseAppearance(const bool bKeepCapsule)
{
	if (bCrew || Berth) { return; }
	if (!bKeepCapsule)
	{
		DropCloseupRequest();
		if (!RoutinePropId.IsNone()) { PrepareRoutineProp(NAME_None); }
	}
	SetActorEnableCollision(bKeepCapsule && !bAway && !IsDead());
	if (!HasAppearance()) { return; }
	TRACE_CPUPROFILER_EVENT_SCOPE(SpaceReleaseResident);
	// SetActorTickEnabled(false) alone leaves independent skeletal ticks, hidden
	// shadow casters and hair cards registered with the renderer on distant planets.
	if (Fall) { Fall->Abandon(); }
	SyncHeldPropVisual(NAME_None);
	ClearCounter();
	for (int32 I = ResidentParts.Num() - 1; I >= 0; --I)
	{
		if (USceneComponent* PartComp = ResidentParts[I].Get())
		{
			PartComp->DestroyComponent();
		}
	}
	ResidentParts.Reset();
	PutThingsAside(true);
	Body->SetAnimInstanceClass(nullptr);
	Body->EmptyOverrideMaterials();
	Body->SetSkeletalMesh(nullptr);
	Body->SetComponentTickEnabled(false);
	AppearanceDetail = INDEX_NONE;
}

void ASpaceNpc::UpdateRemotePose(const FVector& Eye)
{
	// Unlike streamed residents, standalone rigs can persist while the
	// camera is several planets away. Their body is a hidden pose source,
	// so was-recently-rendered on that one mesh is not a safe visibility test.
	const double DistanceSq = FVector::DistSquared(Eye, GetActorLocation());
	const bool bPause = !bCrew && !Berth && !bInDialogue && !InStreetTalk() &&
		DistanceSq > FMath::Square(bRemotePosePaused ? 87500. : 105000.);
	if (bPause == bRemotePosePaused) { return; }
	bRemotePosePaused = bPause;
	if (bPause)
	{
		const auto Rest = [this](USceneComponent* Part)
		{
			if (Part && Part->IsComponentTickEnabled())
			{
				SleepingPoseParts.Add(Part);
				Part->SetComponentTickEnabled(false);
			}
		};
		Rest(Body);
		for (const auto& Weak : ResidentParts) { Rest(Weak.Get()); }
	}
	else
	{
		for (const auto& Weak : SleepingPoseParts)
		{
			if (USceneComponent* Part = Weak.Get()) { Part->SetComponentTickEnabled(true); }
		}
		SleepingPoseParts.Reset();
	}
}

void ASpaceNpc::SetAppearanceDetail(const double DistanceCm, const bool bBehindWall, const bool bUnseen)
{
	const int32 Detail = bUnseen ? 5 : bDistantBody ? (DistanceCm < 3000.0 ? 2 : (DistanceCm < 7000.0 ? 3 : 4))
		: (DistanceCm < 1800.0 ? 0 : 1);
	// Preserve silhouettes and near contact shadows. Defer distant,
	// single-section bystanders' shadow work when hidden behind masonry.
	const bool bFacialShadows = !bBehindWall && Detail == 0 && DistanceCm < (bCloseShadows ? 800. : 680.);
	const bool bStreetCaster = !bBehindWall && Detail == 2 && DistanceCm < (bStreetShadow ? 2320. : 2060.);
	if ((Detail == AppearanceDetail && bCloseShadows == bFacialShadows && bStreetShadow == bStreetCaster) || !HasAppearance())
	{
		return;
	}
	// (Back into the picture: posed again at once, not when the slow rate would have come round to it.)
	const bool bAtOnce = AppearanceDetail == 5;
	static const bool bTell = FParse::Param(FCommandLine::Get(), TEXT("WhipTurn"));
	if (bTell && bAtOnce) { UE_LOG(LogTemp, Display, TEXT("[posed] %u back in the picture at frame %llu, %.0f cm off"), GetUniqueID(), GFrameCounter, DistanceCm); }
	const auto Rate = [bAtOnce](UActorComponent& Part, const float Seconds) { if (bAtOnce) { Part.SetComponentTickIntervalAndCooldown(Seconds); } else { Part.SetComponentTickInterval(Seconds); } };
	AppearanceDetail = Detail;
	bCloseShadows = bFacialShadows;
	bStreetShadow = bStreetCaster;
	constexpr float Intervals[] = {0.f, 1.f / 24.f, 1.f / 18.f, 1.f / 12.f, 1.f / 8.f, 1.f / 10.f};
	const float Interval = Intervals[Detail];
	Rate(*Body, Interval);
	if (bDistantBody)
	{
		Body->SetCastShadow(bStreetCaster);
		const int32 Lods = Body->GetSkeletalMeshAsset()->GetLODNum();
		if (!bUnseen) { Body->SetForcedLOD(Detail >= 3 && Lods > 1 ? Lods : 0); }
	}
	for (const TWeakObjectPtr<USceneComponent>& PartWeak : ResidentParts)
	{
		if (UPrimitiveComponent* PartComp = Cast<UPrimitiveComponent>(PartWeak.Get()))
		{
			Rate(*PartComp, Interval);
			// Only the player needs to cast a shadow from a first-person hidden head.
			PartComp->SetCastHiddenShadow(false);
			const bool bSmallDetail = PartComp->ComponentHasTag(TEXT("SpaceFacialHair")) || PartComp->ComponentHasTag(TEXT("PortOptics"));
			const bool bCast = bSmallDetail ? bFacialShadows : (Detail == 0 || Detail == 5 || PartComp->IsA<USkinnedMeshComponent>()
				|| (PartComp->ComponentHasTag(TEXT("Headwear")) && Body->CastShadow));
			PartComp->SetCastShadow(bCast);
		}
	}
}

void ASpaceNpc::Stand(const FString& InRole, const uint32 Seed, const FVector& FloorCm, const FVector& InFacing, const FVector& InUp, const int32 InPlace, const bool bDeferAppearance, const uint32 Portrait, const uint32 Voice)
{
	// Present moves this actor directly. Its capsule has no movement tick
	// for the pose to follow. Keep this order across changes of outfit,
	// including promotion from a single street mesh to a full rig.
	Body->AddTickPrerequisiteActor(this);
	const FPerson& Person = Part(InRole);
	Role = Person.Title;
	RawRole = InRole;
	Home = InPlace;
	Called = InPlace < 0 ? SpaceStreetNames::Pick(Seed) : FString(Person.Names[Seed % 3]);
	Lines.Reset();
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Lines.Add(Person.Lines[(Index + Seed) % 3]);
	}
	Up = InUp.GetSafeNormal();
	AppearanceSeed = Seed;
	PortraitSeed = Portrait ? Portrait : Seed;
	LocalVoiceSeed = Voice;
	if (!bDeferAppearance)
	{
		BuildAppearance();
	}
	else
	{
		Body->SetComponentTickEnabled(false);
		SetActorEnableCollision(false);
	}
	// People are not all one height: set scale BEFORE Place() so scaled capsule half-height plants feet at exact 0.0 cm!
	// In single canonical slim archetype mode (`space.NpcSingleArchetype=1`), lock to exact 1.000x (1.799 m) so every
	// seated/standing bone coordinate matches our millimeter-audited furniture SmartObjects with zero height drift.
	const double CanonicalScale = SpaceMetaHuman::IsSingleArchetypeNpcModeEnabled()
		? 1.0
		: SpaceMetaHuman::BodyScale(InRole, static_cast<int32>(PortraitSeed));
	SetActorScale3D(FVector(CanonicalScale));
	Place(FloorCm, InFacing);
	HomeFacing = Facing;
	PostCm = FloorCm;
	ErrandFace = Facing;
	Pace = 115.0 + 12.0 * (Seed % 3);
	Dice = (Seed * 747796405u + 2891336453u) | 1u;
	// The watch carry arms and use them; the rest run.
	bFighter = InRole == TEXT("guard") || InRole == TEXT("raider") || InRole == TEXT("gate_guard") || InRole == TEXT("smuggler_lookout");
	MaxHealth = Health = bFighter ? 85.0 : 60.0;

	// Phase B Track B3-World: deterministic claimant ID and 24h circadian routine profile.
	if (SmartClaimantId <= 0)
	{
		static int32 GNextSmartClaimantId = 1;
		SmartClaimantId = GNextSmartClaimantId++;
		if (GNextSmartClaimantId <= 0)
		{
			GNextSmartClaimantId = 1;
		}
	}
	ESpaceNpcRole ParsedScheduleRole = ESpaceNpcRole::TransitCommuter;
	FSpaceNpcDailySchedule::RoleFromName(FName(*InRole), ParsedScheduleRole);
	RoutineProfile = FSpaceNpcDailySchedule::MakeProfile(SmartClaimantId, ParsedScheduleRole);
}

void ASpaceNpc::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (DayTrip) { FinishDayTrip(); }
	LetGoPortSeat();
	PrepareRoutineProp(NAME_None);
	DropCloseupRequest();
	if (InFocus()) { EndDialogue(); }
	NeighbourWalk.Reset();
	EndStreetTalk();
	ReleaseActiveSmartClaim();
	Super::EndPlay(EndPlayReason);
}

void ASpaceNpc::Bind(const int32 InPerson, const FString& InName, const FString& InRank)
{
	PersonId = InPerson;
	Called = InName;
	if (!InRank.IsEmpty())
	{
		Role = InRank.ToLower() == Role.ToLower() ? Role : FString::Printf(TEXT("%s, %s"), *InRank, *Role);
	}
	// Whose side they are on, how good they are, and what they carry to fight with.
	const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	if (const FSpacePerson* Who = Game ? Game->Politics().Person(InPerson) : nullptr)
	{
		SideCache = bCrew ? static_cast<int32>(PlayerSide) : Who->Faction < ESpaceFaction::Count ? static_cast<int32>(Who->Faction) : -1;
		Skill = FMath::Max(Skill, Who->Rank);
		if (bFighter && !bCrew)
		{
			MaxHealth = Health = 80.0 + 9.0 * Who->Rank;
		}
	}
	ReadWeapon();
}

void ASpaceNpc::SetTrade(const int32 InTrade, const int32 InSkill)
{
	CrewTrade = InTrade;
	Skill = InSkill;
	// Crew are tougher than townsfolk, and security tougher again.
	MaxHealth = Health = InTrade == static_cast<int32>(FSpaceCrew::ERole::Security) ? 120.0 : 80.0;
	// The player's own: on the player's side in any fight, and they fight if they have anything to fight with.
	bCrew = true;
	bFighter = true;
	SideCache = PlayerSide;
	// (Stood up with their clothes put off until it was known whose crew they are.)
	if (!HasAppearance()) { BuildAppearance(); }
	ReadWeapon();
	if (CrewTrade == static_cast<int32>(FSpaceCrew::ERole::Security))
	{
		bGunShown = false;
		ShowGun(true);
	}
}

void ASpaceNpc::SetPost(const FSpacePostSpec& Post)
{
	PostFaces = Post.Faces.GetSafeNormal2D(UE_SMALL_NUMBER, FVector::ForwardVector);
	bPostSeat = Post.bSeat;
	// (Sat a little back in the seat, against its back.)
	SeatAtM = Post.SeatM - PostFaces * 0.1;
}

void ASpaceNpc::BoardAsEnemy(ASpaceShip* InShip, const FVector& EntryM, const uint32 Seed, const ESpaceFaction Faction)
{
	Arm(nullptr, nullptr, Seed);
	SetBerth(InShip);
	bBoarder = true;
	bHostile = true;
	SideCache = static_cast<int32>(Faction);
	AtM = EntryM;
	StationM = EntryM;
	BoardedFor = 0.0;
	Up = InShip->GetActorUpVector();
	FloorAt = InShip->FromShipM(AtM);
	Body->SetCullDistance(0.f);
}

bool ASpaceNpc::CanGoStraight(const FVector& FromM, const FVector& ToM) const
{
	if (!Berth || FMath::Abs(FromM.Z - ToM.Z) > .06) { return false; }
	const FVector Along = (ToM - FromM).GetSafeNormal2D();
	const double Far = FVector::Dist2D(FromM, ToM);
	if (Far < .05) { return true; }
	if (Far > 9.) { return false; }
	const FVector Side(-Along.Y, Along.X, 0.);
	FCollisionQueryParams Query(TEXT("CrewWay"), true, this);
	const UWorld* World = GetWorld();
	// Room for a body all the way: knees, hips and shoulders, either side of the line.
	for (const double Height : {.32, .95, 1.45})
	{
		for (const double Off : {-.25, 0., .25})
		{
			const FVector Rise = Side*Off + FVector(0., 0., Height);
			if (World->LineTraceTestByChannel(Berth->FromShipM(FromM + Rise), Berth->FromShipM(ToM + Rise), ECC_Visibility, Query)) { return false; }
		}
	}
	// And a level deck under it, with no well or step on the way.
	const int32 Steps = FMath::CeilToInt32(Far/.3);
	for (int32 Step = 1; Step < Steps; ++Step)
	{
		const FVector At = FMath::Lerp(FromM, ToM, static_cast<double>(Step)/Steps);
		FHitResult Deck;
		if (!World->LineTraceSingleByChannel(Deck, Berth->FromShipM(At + FVector(0., 0., .3)), Berth->FromShipM(At - FVector(0., 0., .2)), ECC_Visibility, Query)
			|| FMath::Abs(Berth->ToShipM(Deck.ImpactPoint).Z - At.Z) > .07) { return false; }
	}
	return true;
}

double ASpaceNpc::WalkAboard(const double Dt)
{
	if (Route.IsEmpty())
	{
		WayTo = FVector(1.e9);
		PaceMps = 0.0;
		return 0.0;
	}
	static const bool bPrior = FParse::Param(FCommandLine::Get(), TEXT("PriorCrewWalk"));
	// The marked ways go from middle to middle of the rooms. Past any mark they need not visit, straight on:
	// nobody walks to the middle of a room and back to reach what is beside the door.
	if (!bPrior && (Route.Last() != WayTo || Route.Num() != WayLeft))
	{
		for (int32 Skip = FMath::Min(Route.Num() - 1, 4); Skip > 0; --Skip)
		{
			if (CanGoStraight(AtM, Route[Skip])) { Route.RemoveAt(0, Skip); break; }
		}
		WayTo = Route.Last();
		WayLeft = Route.Num();
		StallFor = 0.0;
		StallFar = 1.0e9;
	}
	FVector To = Route[0] - AtM;
	To.Z = 0.0;
	double Far = To.Size();
	// Round a corner, not up to it and then about.
	if (!bPrior && Route.Num() > 1 && Far < .5 && FMath::Abs(AtM.Z - Route[0].Z) < .06 && CanGoStraight(AtM, Route[1]))
	{
		Route.RemoveAt(0);
		WayLeft = Route.Num();
		StallFor = NoGainFor = 0.0;
		StallFar = LastGap = 1.0e9;
		To = Route[0] - AtM;
		To.Z = 0.0;
		Far = To.Size();
	}
	const double Gait = FMath::Max(1.4, HasteMps); // metres a second
	// (Someone standing on the very spot: within arm's length and getting no nearer, that is near enough.)
	// (Judged by the nearest they have been, so that going round and round it is no nearer either.)
	if (bPrior)
	{
		StallFor = Far < 0.75 && Far > StallFar - 0.02 * Dt * 10.0 ? StallFor + Dt : 0.0;
		StallFar = FMath::Min(StallFar, Far);
	}
	else if (Far < StallFar - .04) { StallFar = Far; StallFor = 0.0; }
	else { StallFor = Far < 0.75 ? StallFor + Dt : 0.0; }
	if (Far < 0.08 || StallFor > 1.2)
	{
		// (Pushed off the very end of it by somebody standing there: not to be set out for again at once.)
		if (!bPrior && Route.Num() == 1 && Far > .35) { bWayBlocked = true; }
		StallFor = 0.0;
		StallFar = 1.0e9;
		NoGainFor = 0.0;
		LastGap = 1.0e9;
		AtM.Z = Route[0].Z;
		Route.RemoveAt(0);
		return Route.IsEmpty() ? 0.0 : (bPrior ? Gait : PaceMps) * 100.0;
	}
	// (Getting nowhere for a while, someone in the way who will not give way: the way is given up.)
	NoGainFor = Far < LastGap - 0.05 * Dt ? 0.0 : NoGainFor + Dt;
	LastGap = Far;
	if (NoGainFor > 2.5)
	{
		NoGainFor = 0.0;
		LastGap = 1.0e9;
		bWayBlocked = true;
		Route.Reset();
		return 0.0;
	}
	FVector Way = To / Far;
	double Pace = Gait;
	if (!bPrior)
	{
		// They come round to it as they go, slower the further they have to turn, and ease up to the last of it.
		const FVector Head = FaceM.GetSafeNormal2D(UE_SMALL_NUMBER, Way);
		const double Off = FMath::Atan2(Head.X*Way.Y - Head.Y*Way.X, Head.Dot(Way));
		const double Turn = FMath::Sign(Off)*FMath::Min(FMath::Abs(Off), FMath::Max(4.4, 2.4*PaceMps/Far)*Dt);
		const double C = FMath::Cos(Turn), S = FMath::Sin(Turn);
		Way = FVector(Head.X*C - Head.Y*S, Head.X*S + Head.Y*C, 0.);
		double Want = Gait*FMath::Lerp(.2, 1., FMath::SmoothStep(-.1, .92, FMath::Cos(Off)));
		if (Route.Num() == 1) { Want = FMath::Min(Want, FMath::Max(.36, FMath::Sqrt(2.*1.5*Far))); }
		PaceMps = FMath::FInterpConstantTo(PaceMps, Want, Dt, Want > PaceMps ? 2.8 : 4.2);
		Pace = FMath::Max(PaceMps, .25);
	}
	const double Step = FMath::Min(Far, Pace * Dt);
	AtM += Way * Step;
	// (Up and down a ramp or a step with the way itself.)
	AtM.Z = FMath::Lerp(AtM.Z, Route[0].Z, FMath::Clamp(Step / Far, 0.0, 1.0));
	FaceM = Way;
	return Pace * 100.0;
}

AActor* ASpaceNpc::NearestAboard(const bool bBoarders, const bool bAndPlayer) const
{
	AActor* Best = nullptr;
	double BestCm = 1.0e12;
	for (TActorIterator<ASpaceNpc> It(GetWorld()); It; ++It)
	{
		ASpaceNpc* Other = *It;
		if (Other != this && Other->IsAboard(Berth) && Other->bBoarder == bBoarders && !Other->IsOutOfIt())
		{
			const double Far = FVector::Dist(Other->GetActorLocation(), GetActorLocation());
			if (Far < BestCm)
			{
				Best = Other;
				BestCm = Far;
			}
		}
	}
	if (bAndPlayer)
	{
		const APlayerController* Player = GetWorld()->GetFirstPlayerController();
		ASpaceCharacter* Pilot = Player ? Cast<ASpaceCharacter>(Player->GetPawn()) : nullptr;
		// (On their feet aboard: someone in the pilot's seat is behind the cockpit door and out of the fight.)
		if (Pilot && !Pilot->IsDown() && Pilot->IsAboard() && FVector::Dist(Pilot->GetActorLocation(), GetActorLocation()) < BestCm)
		{
			Best = Pilot;
		}
	}
	return Best;
}

bool ASpaceNpc::SeesAboard(const AActor* Target) const
{
	if (!Target)
	{
		return false;
	}
	// A bulkhead between them hides one from the other; the people standing about do not (a shot
	// is taken past a shoulder), and nor do the ship's fittings, which are part of her.
	const FVector From = GetActorLocation() + Up * 55.0;
	const FVector At = Target->GetActorLocation() + Up * 20.0;
	if (Berth)
	{
		const FSpaceShipClass& Kind = Berth->Class();
		const FVector A = Berth->ToShipM(From);
		const FVector B = Berth->ToShipM(At);
		// On different decks, or far apart along her: out of sight unless there is a way between that is nearly straight.
		const TArray<FVector> Passage = Kind.Walk(A - FVector(0.0, 0.0, 1.46), B - FVector(0.0, 0.0, 1.11));
		double Walked = 0.0;
		FVector Last = A - FVector(0.0, 0.0, 1.46);
		for (const FVector& Point : Passage)
		{
			Walked += FVector::Dist(Last, Point);
			Last = Point;
		}
		const double Straight = FVector::Dist(A, B);
		if (FMath::Abs(A.Z - B.Z) > 1.6 || (Passage.Num() > 0 && Walked > Straight * 1.35 + 1.5))
		{
			return false;
		}
	}
	FCollisionQueryParams Sight(FName(TEXT("SightAboard")), false, this);
	Sight.AddIgnoredActor(Target);
	for (TActorIterator<ASpaceNpc> It(GetWorld()); It; ++It)
	{
		Sight.AddIgnoredActor(*It);
	}
	if (const APlayerController* Player = GetWorld()->GetFirstPlayerController())
	{
		Sight.AddIgnoredActor(Player->GetPawn());
	}
	FHitResult Block;
	return !GetWorld()->LineTraceSingleByChannel(Block, From, At, ECC_Visibility, Sight) || Block.GetActor() == static_cast<AActor*>(Berth.Get());
}

void ASpaceNpc::ShootAt(AActor* Target, const double Aim)
{
	if (!Target)
	{
		return;
	}
	const FVector From = GetActorLocation() + Up * 55.0;
	const FVector At = Target->GetActorLocation() + Up * 20.0;
	if (!SeesAboard(Target))
	{
		return;
	}
	ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	double Bite = 11.0;
	if (const FSpacePerson* Who = Game ? Game->Politics().Person(PersonId) : nullptr)
	{
		const int32 Held = Who->Pack.Best(ESpaceItemKind::Weapon);
		Bite = Held >= 0 ? 11.0 * SpaceItems::Type(Who->Pack.Stacks()[Held].Type).Power / 16.0 : 5.0;
	}
	const bool bHit = FMath::FRand() < Aim;
	if (ISpaceDamageable* Struck = bHit ? Cast<ISpaceDamageable>(Target) : nullptr)
	{
		Struck->TakeHit(Bite, At, this);
	}
	if (ASpaceBattle* Fight = Game ? Game->Fight() : nullptr)
	{
		// The flash of it at the muzzle, and where it lands (or goes wide).
		Fight->Burst(From + (At - From).GetSafeNormal() * 60.0, 0.05);
		Fight->Burst(bHit ? At : At + FMath::VRand() * 70.0, 0.07);
	}
	FaceM = Berth ? Berth->GetActorQuat().UnrotateVector(At - From).GetSafeNormal2D() : FaceM;
}

void ASpaceNpc::TickCrew(const double Dt)
{
	const FSpaceShipClass& Kind = Berth->Class();
	ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	CrewSpeed = bInPortSeat || Lying > 0. ? 0. : WalkAboard(Dt);
	ThinkClock -= Dt;
	IdleFor = FMath::Max(IdleFor - Dt, 0.0);
	Lacking[0] = FMath::Max(Lacking[0] - Dt, 0.0);
	Lacking[1] = FMath::Max(Lacking[1] - Dt, 0.0);
	const bool bEngineer = CrewTrade == static_cast<int32>(FSpaceCrew::ERole::Engineer);
	const bool bSecurity = CrewTrade == static_cast<int32>(FSpaceCrew::ERole::Security);
	FSpacePerson* Who = Game ? Game->Politics().Person(PersonId) : nullptr;

	// Told to come along, and the captain is out on the ground: to the foot of the ramp, and off.
	const ASpaceCharacter* Captain = Game ? Game->PlayerCharacter() : nullptr;
	if (Told != EOrder::Post && Kind.bWalkIn && Berth->IsLanded() && !Berth->HasPilot() && Captain && !Captain->IsAboard() && !Captain->IsDown() && !NearestAboard(true, false))
	{
		const FVector Foot = Berth->RampFootM();
		bHasJob = false;
		// The ramp shut: whoever is going lowers it (the crew have the codes), and nobody goes until it is down.
		if (Berth->HasRampDoor() && !Berth->IsRampOpen())
		{
			Berth->SetRamp(true, false);
			if (Route.IsEmpty() || FVector::Dist(Route.Last(), Kind.DoorM - Kind.RampOut * 0.6) > 0.3)
			{
				Route = Kind.Walk(AtM, Kind.DoorM - Kind.RampOut * 0.6);
			}
			return;
		}
		if (Route.IsEmpty() && FVector::Dist2D(AtM, Foot) < 0.6)
		{
			LeaveShip();
			return;
		}
		if (Route.IsEmpty() || FVector::Dist(Route.Last(), Foot) > 0.3)
		{
			Route = Kind.Walk(AtM, Foot);
		}
		return;
	}

	// Hurt, with the fight over: their wounds mend, slowly (in four minutes or so from nearly nothing).
	if (Game && !Game->IsAtActionStations() && Health < MaxHealth)
	{
		Health = FMath::Min(MaxHealth, Health + MaxHealth * 0.004 * Dt);
	}
	// A duty given by the ship's company's mind in a fight aboard (SpaceAboard.cpp): that first.
	if (Doing_.Kind != FDuty::EKind::Post)
	{
		TickDuty(Dt, CrewSpeed);
		return;
	}

	// Security: boarders aboard are their business before anything else.
	if (bSecurity)
	{
		ShotClock -= Dt;
		if (AActor* Enemy = NearestAboard(true, false))
		{
			const FVector Gap = Berth->ToShipM(Enemy->GetActorLocation()) - AtM;
			const bool bSeen = SeesAboard(Enemy);
			bHasJob = true;
			if (bSeen && Gap.Size() < 16.0)
			{
				// In sight: stand and shoot (closing a little if it is a long shot).
				FaceM = Gap.GetSafeNormal2D();
				if (Gap.Size() < 9.0)
				{
					Route.Reset();
				}
				if (ShotClock <= 0.0)
				{
					ShotClock = 0.7 + FMath::FRand() * 0.45;
					ShootAt(Enemy, FMath::Clamp(0.5 + 0.08 * Skill - Gap.Size() * 0.012, 0.25, 0.85));
				}
			}
			// Out of sight round a corner or on another deck: go to them.
			if (ThinkClock <= 0.0 && (!bSeen || Gap.Size() >= 9.0))
			{
				ThinkClock = 0.8;
				Route = Kind.Walk(AtM, AtM + Gap * (bSeen ? 0.5 : 0.85));
			}
			return;
		}
		if (bHasJob)
		{
			// All clear: back to the post.
			bHasJob = false;
			Route = Kind.Walk(AtM, StationM);
		}
		if (Route.IsEmpty() && FVector::Dist2D(AtM, StationM) < 0.2)
		{
			FaceM = PostFaces;
		}
		return;
	}

	if (!bEngineer || !Kind.bWalkIn)
	{
		return; // at their station
	}

	// An engineer: whatever most needs mending, gone to and mended; then back to the post.
	if (bHasJob && Route.IsEmpty())
	{
		FaceM = (Task.AtM - AtM).GetSafeNormal2D();
		FSpaceInventory Empty;
		const float Gained = Berth->Work(Task, Dt, Who ? Who->Pack : Empty, Skill);
		Berth->MarkWorked(Task);
		if (Gained == -2.f && Game)
		{
			// Out of parts: more from the ship's stores if she has any, else word to the captain.
			const int32 Part = SpaceItems::Find(Task.bConduit ? TEXT("splice") : TEXT("spares"));
			FSpaceInventory& Hold = Game->Books().Hold();
			const int32 Stowed = Hold.StackOf(Part);
			if (Who && Stowed >= 0 && FSpaceInventory::Move(Hold, Who->Pack, Stowed, 6) > 0)
			{
				return;
			}
			if (Who && FSpaceInventory::Move(Game->Pack(), Who->Pack, Game->Pack().StackOf(Part), 3) > 0)
			{
				return;
			}
			// (Said once, not every time they look: and meanwhile whatever can be done with what there is gets done.)
			if (Lacking[Task.bConduit ? 1 : 0] <= 0.0)
			{
				Game->Announce(FString::Printf(TEXT("%s: OUT OF %s FOR THE %s"), *Called.ToUpper(), Task.bConduit ? TEXT("SPLICES") : TEXT("SPARE PARTS"), *Task.Name.ToUpper()));
			}
			Lacking[Task.bConduit ? 1 : 0] = 40.0;
			bHasJob = false;
			ThinkClock = 0.5;
		}
		else if (Gained <= 0.f)
		{
			if (Game && Gained == 0.f)
			{
				Game->Announce(FString::Printf(TEXT("%s: %s MENDED"), *Called.ToUpper(), *Task.Name.ToUpper()));
			}
			bHasJob = false;
			ThinkClock = 0.5;
		}
		return;
	}
	if (!bHasJob && ThinkClock <= 0.0 && IdleFor <= 0.0)
	{
		ThinkClock = 2.0;
		const FSpaceShipSystems& Machinery = Berth->Machinery();
		// What the captain has said to see to first, first; then what matters most.
		TArray<FSpaceFault> Faults = Machinery.Faults(0.9f);
		const ESpaceBay First = Game ? Game->RepairFirst : ESpaceBay::Count;
		if (First != ESpaceBay::Count)
		{
			const auto KindOf = [&Machinery](const FSpaceFault& Fault)
			{
				const int32 Bay = Fault.bConduit ? (Machinery.Conduits().IsValidIndex(Fault.Index) ? Machinery.Conduits()[Fault.Index].To : -1) : Fault.Index;
				return Machinery.Bays().IsValidIndex(Bay) ? Machinery.Bays()[Bay].Kind : ESpaceBay::Count;
			};
			Faults.StableSort([&](const FSpaceFault& A, const FSpaceFault& B) { return (KindOf(A) == First) > (KindOf(B) == First); });
		}
		for (const FSpaceFault& Fault : Faults)
		{
			const float Limit = Fault.bConduit ? 1.f : Machinery.FieldLimit(Fault.Index);
			// (Not what they have just found they have no parts for, unless parts have turned up since.)
			const TCHAR* Part = Fault.bConduit ? TEXT("splice") : TEXT("spares");
			const bool bParts = (Who && Who->Pack.Count(Part) > 0) || (Game && (Game->Books().Hold().Count(Part) > 0 || Game->Pack().Count(Part) > 0));
			if (Fault.Health < Limit - 0.04f && (bParts || Lacking[Fault.bConduit ? 1 : 0] <= 0.0))
			{
				Task = Fault;
				bHasJob = true;
				Route = Kind.Walk(AtM, Fault.StandM);
				return;
			}
		}
		// Nothing wants doing: a patch on the hull if it needs one and there is one to hand, else the post.
		if (Who && Berth->HullLevel() < 0.95 && Who->Pack.Remove(TEXT("hull_patch"), 1) > 0)
		{
			Berth->MendHull(0.1);
			IdleFor = 12.0;
		}
		if (FVector::Dist2D(AtM, StationM) > 0.6 && Route.IsEmpty())
		{
			Route = Kind.Walk(AtM, StationM);
		}
		else if (Route.IsEmpty())
		{
			FaceM = PostFaces;
		}
	}
}

void ASpaceNpc::TickBoarder(const double Dt)
{
	if (!Berth)
	{
		TickHostile(Dt);
		return;
	}
	if (Health <= 0.0)
	{
		TickDead(Dt);
		return;
	}
	const FSpaceShipClass& Kind = Berth->Class();
	BoardedFor += Dt;
	Up = Berth->GetActorUpVector();
	if (bSurrendered)
	{
		// Given up: on their knees, hands up, until they are taken.
		Route.Reset();
		PresentAboard(Dt, 0.0);
		return;
	}
	const double Speed = WalkAboard(Dt);
	ThinkClock -= Dt;
	if (Doing_.Kind != FDuty::EKind::Post)
	{
		// The party's mind has them about something (SpaceAboard.cpp).
		TickDuty(Dt, Speed);
		PresentAboard(Dt, Speed);
		return;
	}
	ShotClock -= Dt;
	AActor* Enemy = NearestAboard(false, true);
	bool bSeen = false;
	if (Enemy)
	{
		bSeen = SeesAboard(Enemy);
		const FVector Gap = Berth->ToShipM(Enemy->GetActorLocation()) - AtM;
		if (bSeen && Gap.Size() < 14.0)
		{
			// In sight: stand and shoot.
			Route.Reset();
			FaceM = Gap.GetSafeNormal2D();
			if (ShotClock <= 0.0)
			{
				ShotClock = 0.8 + FMath::FRand() * 0.6;
				ShootAt(Enemy, 0.36);
			}
		}
		else if (ThinkClock <= 0.0)
		{
			ThinkClock = 1.0;
			Route = Kind.Walk(AtM, AtM + Gap * 0.6);
		}
	}
	else if (ThinkClock <= 0.0)
	{
		// Nobody to stop them: forward through the ship toward her controls.
		ThinkClock = 2.0;
		Route = Kind.Walk(AtM, Kind.StandBySeatM - FVector(1.2, 0.0, 0.0));
	}
	PresentAboard(Dt, Speed);
}

void ASpaceNpc::Stroll(const TArray<FVector>& Loop, const double StartShare)
{
	Path = Loop;
	double Whole = 0.0;
	for (int32 Index = 0; Index < Path.Num(); ++Index)
	{
		Whole += FVector::Dist(Path[Index], Path[(Index + 1) % Path.Num()]);
	}
	// Start part of the way round.
	double Left = FMath::Frac(StartShare) * Whole;
	Leg = 0;
	while (Path.Num() > 0 && Left > FVector::Dist(Path[Leg], Path[(Leg + 1) % Path.Num()]))
	{
		Left -= FVector::Dist(Path[Leg], Path[(Leg + 1) % Path.Num()]);
		Leg = (Leg + 1) % Path.Num();
	}
	Along = Left;
}

void ASpaceNpc::Board(ASpaceShip* InShip, const FVector& InStationM, const FString& InName, const FString& InRole, const FString& Says)
{
	SetBerth(InShip);
	StationM = InStationM;
	AtM = InStationM;
	Called = InName;
	Role = InRole;
	Lines = {Says, TEXT("Ready when you are."), TEXT("She is a good ship. We will keep her that way.")};
	Path.Reset();
	// Aboard, they are always near: no need to cull them, and the ship is their world.
	Body->SetCullDistance(0.f);
}

void ASpaceNpc::Arm(ASpaceBattle* InBattle, APlanetActor* InPlanet, const uint32 Seed)
{
	// Someone who carries arms and is out in the world with them: on whose side is theirs to say (Bind);
	// with nobody to answer to, a raider.
	bFighter = true;
	Battle = InBattle;
	Ground = InPlanet;
	Dice = (Seed * 747796405u + 12345u) | 1u;
	if (PersonId < 0)
	{
		Called = TEXT("Raider");
		Role = TEXT("raider");
		SideCache = static_cast<int32>(ESpaceFaction::Kites);
	}
	Path.Reset();
	PostCm = FloorAt;
	MaxHealth = Health = FMath::Max(Health, 85.0);
	bGunShown = false;
	ShowGun(true);
	ReadWeapon();
	// Seen and fought from further off than townsfolk are looked at.
	Body->SetCullDistance(60000.f);
	Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
}

void ASpaceNpc::TakeHit(const double Damage, const FVector& AtCm, AActor* By)
{
	if (Health <= 0.0 || bDowned)
	{
		return;
	}
	ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	const bool bByPlayer = By && (By->IsA<ASpaceCharacter>() || By->IsA<ASpaceShip>());
	// A stray shot from one of their own does them no harm (they fight close together).
	if (const ASpaceNpc* Friend = Cast<ASpaceNpc>(By); Friend && Friend->Side() == Side() && Side() >= 0)
	{
		return;
	}
	if (bByPlayer && Side() == PlayerSide)
	{
		return;
	}
	// What they wear stops some of it.
	double Stopped = 0.0;
	if (FSpacePerson* Who = Game ? Game->Politics().Person(PersonId) : nullptr)
	{
		const int32 Worn = Who->Pack.Best(ESpaceItemKind::Apparel);
		if (Worn >= 0)
		{
			Stopped = SpaceItems::Type(Who->Pack.Stacks()[Worn].Type).Power * (0.4 + 0.6 * Who->Pack.Stacks()[Worn].Condition);
			Who->Pack.Wear(Worn, static_cast<float>(Damage * 0.002));
		}
	}
	if (bSurrendered)
	{
		UE_LOG(LogTemp, Display, TEXT("[aboard] %s, who had given up, is hit for %.0f by %s"), *Called, Damage, By ? *By->GetName() : TEXT("nobody"));
	}
	Health -= Damage * (1.0 - Stopped);
	FightStruck(Damage * (1.0 - Stopped), AtCm, By, bBlastHit);
	if (Health <= 0.0 && !Berth && !bLaidDown && FallsWounded(Damage))
	{
		GoDown(By);
		return;
	}
	if (Health <= 0.0 && Berth && (bCrew || bBoarder) && !bSurrendered && Damage < 60.0 && Chance() < 0.8)
	{
		// Aboard, most who are shot down are not killed outright: down, and bleeding, until someone gets to them.
		GoDown(By);
		return;
	}
	Alert = 30.0;
	ShotClock = FMath::Max(ShotClock, 0.35); // flinches
	if (!Berth && By)
	{
		// Shot at: whoever did it is known for an enemy by them and theirs, and it is time to be somewhere better.
		if (bByPlayer)
		{
			for (TActorIterator<ASpaceNpc> It(GetWorld()); It; ++It)
			{
				if (It->Side() == Side() && FVector::Dist(It->GetActorLocation(), GetActorLocation()) < 8000.0)
				{
					It->Grudge = 120.0;
				}
			}
		}
		Warn(By->GetActorLocation(), By);
		PlanClock = FMath::Min(PlanClock, 0.15);
		React = FMath::Min(React, 0.3);
	}
	if (Game && bByPlayer)
	{
		// Shooting someone who was no threat is noticed by everyone there; killing anyone is remembered.
		if (!bHostile && !Game->IsAlarmed(Home))
		{
			Game->PersonHurt(PersonId, false);
		}
		if (!bHostile)
		{
			Game->RaiseAlarm(Home, 120.0);
		}
		if (Health <= 0.0)
		{
			Game->PersonHurt(PersonId, true);
		}
	}
	if (Health <= 0.0 && Game && !bByPlayer)
	{
		// Killed by someone else (crew, a boarder): dead all the same.
		if (FSpacePerson* Fallen = Game->Politics().Person(PersonId))
		{
			Fallen->bAlive = false;
		}
	}
	if (Health <= 0.0)
	{
		// Down: no longer in anyone's way, but still there to be looked at (and searched).
		ReleaseActiveSmartClaim();
		bInCover = false;
		bCoverLow = false;
		bPeeking = false;
		if (CoverMind()) { LeaveCover(); ShapeBehindCover(false); }
		Capsule->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
		Path.Reset();
		Way.Reset();
		if (Site && UsedSpot >= 0)
		{
			Site->LeaveSpot(UsedSpot, this);
		}
		if (Site && MySpot >= 0)
		{
			Site->LeaveSpot(MySpot, this);
		}
		if (ASpaceNpc* With = Cast<ASpaceNpc>(ChatWith.Get()))
		{
			With->ChatWith = nullptr;
		}
		ChatWith = nullptr;
		Mood = EMood::Calm;
		SetActorTickInterval(0.f);
		if (USpaceAnimInstance* Pose = Cast<USpaceAnimInstance>(Body->GetAnimInstance()))
		{
			const FVector SafeDeathUp = Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
			const FVector SafeDeathFwd = (Facing - SafeDeathUp * FVector::DotProduct(Facing, SafeDeathUp)).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
			const FVector SafeDeathRight = FVector::CrossProduct(SafeDeathUp, SafeDeathFwd).GetSafeNormal();
			const FVector HitSourceWorld = By ? By->GetActorLocation() : AtCm;
			const FVector ToSource = HitSourceWorld - GetActorLocation();
			const FVector FlatSource = (ToSource - SafeDeathUp * FVector::DotProduct(ToSource, SafeDeathUp)).GetSafeNormal();
			FVector LocalDeathDir(1.0, 0.0, 0.0);
			if (!FlatSource.IsNearlyZero())
			{
				LocalDeathDir = FVector(
					FVector::DotProduct(FlatSource, SafeDeathFwd),
					FVector::DotProduct(FlatSource, SafeDeathRight),
					0.0).GetSafeNormal(UE_SMALL_NUMBER, FVector(1.0, 0.0, 0.0));
			}

			Pose->Ride.bOn = false;
			Pose->bIsDead = true;
			// (Bled out where they lay: they are down already.)
			if (DeadFor <= 0.0)
			{
				Pose->DeathElapsedSec = 0.0f;
				Pose->DeathDirLocal = LocalDeathDir;
			}
			Pose->DeathSeed = (PersonId >= 0 ? PersonId : static_cast<int32>(GetUniqueID()));
			Pose->SetDivisionCoverSnapshot(FSpaceCoverAnimSnapshot());
			Pose->SetShipErgonomicPose(FSpaceShipErgonomicPoseTarget());
			Pose->Bridge.bInSmartObjectSlot = false;
			Pose->Bridge.CoverNormalWorld = FVector::ZeroVector;
			Pose->Bridge.CoverPeekWorldCm = FVector::ZeroVector;
			Pose->Bridge.CoverPeekMode = 0u;
			Pose->Bridge.WeaponForegripIKAlpha = 0.0f;
			Pose->Bridge.ActiveCombatMontageSlot = NAME_None;
			if (Berth && !bLaidDown) { PickFall(FloorAt + FlatSource * 200.); }
			if (!Berth && !Fall && !bLaidDown)
			{
				StandWhereSeen();
				const APlanetActor* World = Game ? Game->BodyAt(FloorAt) : nullptr;
				Fall = NewObject<USpaceFallComponent>(this);
				Fall->RegisterComponent();
				Fall->Begin(Body, HeldPropMeshComp && HeldPropMeshComp->IsVisible() ? HeldPropMeshComp.Get() : Gun.Get(),
					-FlatSource, Damage / 60.0, World ? World->SurfaceGravityCm : 981.0);
				if (LiesProne()) { Fall->AtOnce(); }
			}
		}
	}
}

void ASpaceNpc::TickDead(const double Dt)
{
	if (LieDead())
	{
		DeadFor += Dt;
		if (DeadFor > 300.0) { Destroy(); }
		return;
	}
	if (Berth && LayDown(DeadFor + Dt, false))
	{
		DeadFor += Dt;
		if (DeadFor > 300.0) { Destroy(); }
		return;
	}
	if (Berth)
	{
		// Aboard, they lie where they fell on the ship's own floor, and go where she goes.
		Up = Berth->GetActorUpVector();
		FloorAt = Berth->FromShipM(AtM);
		Facing = (Facing - Up * FVector::DotProduct(Facing, Up)).GetSafeNormal(UE_SMALL_NUMBER, Berth->GetActorForwardVector());
	}
	// Play verified Lyra directional Death clip cleanly on the ground; legacy -90 deg actor tip only if no clip is loaded.
	DeadFor += Dt;
	const FQuat Stood = FRotationMatrix::MakeFromZX(Up, Facing).ToQuat();
	USpaceAnimInstance* Pose = Body ? Cast<USpaceAnimInstance>(Body->GetAnimInstance()) : nullptr;
	if (Pose)
	{
		Pose->GroundVelocity = FVector2D::ZeroVector;
		Pose->bIsDead = true;
		Pose->DeathElapsedSec = static_cast<float>(DeadFor);
	}
	if (Fall)
	{
		Fall->Step(Dt, Up);
		// (What there is to find and to search is where they have come to, not where they stood.)
		if (Fall->IsLoose() && !Fall->IsAtRest()) { FloorAt = Fall->HipsCm() - Up * 12.0; }
	}
	static const bool bTraceDead = FParse::Param(FCommandLine::Get(), TEXT("CoverTrace"));
	if (bTraceDead && Fall && DeadFor < 9.0 && FMath::FloorToInt32(DeadFor*4.0) != FMath::FloorToInt32((DeadFor-Dt)*4.0))
	{
		// (Bodies were seen to be gone a few seconds after they fell, with the weapon still lying there.)
		UE_LOG(LogTemp, Display, TEXT("[dead] %s %.2f s loose %d rest %d shown %d mesh %s body off %.0f hips off %.0f bounds off %.0f radius %.0f attached %d"), *Name(), DeadFor, Fall->IsLoose(), Fall->IsAtRest(), Body->IsVisible(), *GetNameSafe(Body->GetSkeletalMeshAsset()),
			FVector::Dist(Body->GetComponentLocation(), FloorAt), FVector::Dist(Fall->HipsCm(), FloorAt), FVector::Dist(Body->Bounds.Origin, FloorAt), Body->Bounds.SphereRadius, Body->GetAttachParent() != nullptr);
	}
	static const bool bPriorDeadRest = FParse::Param(FCommandLine::Get(), TEXT("PriorDeadRest"));
	if (!bPriorDeadRest && Fall && Fall->IsLoose() && Fall->IsAtRest())
	{
		// Lying still, and asleep as far as physics goes: nothing moves them about under it.
	}
	else if (Pose && Pose->HasDeathMocapClip())
	{
		SetActorLocationAndRotation(FloorAt + Up * (91.0 * GetActorScale3D().Z), Stood);
	}
	else
	{
		const double Fall = FMath::Min(DeadFor / 0.5, 1.0);
		const FVector Side = FVector::CrossProduct(Up, Facing).GetSafeNormal();
		SetActorLocationAndRotation(FloorAt + Up * FMath::Lerp(91.0, 22.0, Fall), FQuat(Side, -UE_HALF_PI * Fall) * Stood);
	}
	if (DeadFor > 300.0)
	{
		Destroy();
	}
}

void ASpaceNpc::TickHostile(const double Dt)
{
	TickWorld(Dt);
}

void ASpaceNpc::Tick(const float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const double Dt = DeltaSeconds;
	if (InFocus() || InStreetTalk())
	{
		ReplyElapsed += DeltaSeconds;
	}
	if (DayTrip)
	{
		if (Health > 0. && !bDowned && TickDayTrip(Dt)) { return; }
		if (DayTrip) { FinishDayTrip(); }
	}
	if (Health <= 0.0)
	{
		TickDead(Dt);
		return;
	}
	if (bDowned)
	{
		// Shot down aboard: bleeding where they fell until someone patches them up (SpaceAboard.cpp).
		TickDowned(Dt);
		return;
	}
	if (TickRise(Dt)) { return; }
	if (!Berth && Daily && Daily->Ride(*this, Dt)) { return; }
	if (!Berth)
	{
		// On their own feet in the world: a mind of their own (SpaceNpcMind.cpp, SpaceNpcLife.cpp).
		TickWorld(Dt);
		return;
	}
	if (bBoarder)
	{
		TickBoarder(Dt);
		return;
	}
	{
		// One of the crew: about the ship on their own business, wherever she is.
		TickCrew(Dt);
		if (!Berth)
		{
			return; // (gone down the ramp after the captain)
		}
		Up = Berth->GetActorUpVector();
		if (TickPortSeat(Dt)) { return; }
		// At a post with a seat, and nothing else to be about: into it.
		const bool bAtPost = !TakesPortSeat() && Route.IsEmpty() && !bHasJob && FVector::Dist2D(AtM, StationM) < 0.65 && Doing_.Kind == FDuty::EKind::Post;
		// (Or at the helm, in the pilot's own seat; or off watch, on a stool at the mess.)
		const bool bSeatDuty = Doing_.Kind == FDuty::EKind::Helm || Doing_.Kind == FDuty::EKind::Mess;
		const bool bHelm = bSeatDuty && Route.IsEmpty() && FVector::Dist2D(AtM, Doing_.AtM) < 0.5;
		Sitting = FMath::FInterpConstantTo(Sitting, (bAtPost && bPostSeat) || bHelm ? 1.0 : 0.0, Dt, 2.2);
		FloorAt = Berth->FromShipM(FMath::Lerp(AtM, bHelm || (bSeatDuty && Sitting > 0.0) ? Doing_.SeatM : bAtPost || Sitting <= 0.0 ? (SatAtM = SeatAtM) : SatAtM, FMath::SmoothStep(0.0, 1.0, Sitting)));
		HomeFacing = Berth->GetActorQuat().RotateVector(FaceM).GetSafeNormal(UE_SMALL_NUMBER, Berth->GetActorForwardVector());
		Facing = (Facing - Up * FVector::DotProduct(Facing, Up)).GetSafeNormal(UE_SMALL_NUMBER, HomeFacing);
		// Off watch in their berth: in it and lying down (and out of it again, when called).
		if (IsInBunk())
		{
			LastBedM = Doing_.SeatM;
			// (The Wyvern's pillow is at the forward end.)
			BunkAlong = FVector::CrossProduct(FVector::UpVector, Doing_.FaceM) * (Berth->UsesWyvernView() ? -1. : 1.);
		}
		static const bool bPriorBerth = FParse::Param(FCommandLine::Get(), TEXT("PriorBerth"));
		if (bIsMetaHumanBody && !bPriorBerth)
		{
			// Their back to it first; then down on the edge, the legs up and over, and back onto the pillow.
			const FVector Aisle = FVector::VectorPlaneProject(FVector::CrossProduct(BunkAlong, FVector::UpVector) * (Berth->UsesWyvernView() ? -1. : 1.), FVector::UpVector)
				.GetSafeNormal(UE_SMALL_NUMBER, FVector::RightVector);
			const bool bTurned = Lying > 0. || FVector::DotProduct(Facing, Berth->GetActorQuat().RotateVector(Aisle)) > .985;
			Lying = FMath::FInterpConstantTo(Lying, IsInBunk() && bTurned ? 1. : 0., Dt, IsInBunk() ? 1./5.6 : 1./4.4);
			USpaceAnimInstance* Pose = Cast<USpaceAnimInstance>(Body->GetAnimInstance());
			if (Lying > 0. && Pose)
			{
				const double Size = GetActorScale3D().Z;
				SpaceBerth::FBed Bed;
				Bed.Top = LastBedM.Z - AtM.Z + .1;
				Bed.Stand = FMath::Clamp(FVector::DotProduct(AtM - LastBedM, Aisle), .5, .95);
				Bed.Side = Berth->UsesWyvernView() ? 1. : -1.;
				Bed.Scale = Body->GetSocketTransform(TEXT("pelvis"), RTS_Component).GetLocation().Z * Size / 95.;
				const SpaceBerth::FPose Way = SpaceBerth::Sample(Bed, Lying);
				// They sit down where they came to it, and work their way along to the pillow as the legs come up.
				const FVector Slip = BunkAlong * (FVector::DotProduct(AtM - LastBedM, BunkAlong) * (1. - FMath::SmoothStep(.3, .84, Lying)));
				const FVector Middle = Berth->FromShipM(FVector(LastBedM.X, LastBedM.Y, AtM.Z) + Slip);
				// Berth space to the world: along the mattress, out to the aisle, up from the deck.
				const FQuat Deck = Berth->GetActorQuat();
				WearLaidPose(*Pose, Way, Middle, Deck.RotateVector(BunkAlong), Deck.RotateVector(Aisle), Deck.RotateVector(FVector::UpVector));
				Facing = FVector::VectorPlaneProject(Berth->GetActorQuat().RotateVector(Aisle), Up).GetSafeNormal();
				return;
			}
		}
		else
		{
			Lying = FMath::FInterpConstantTo(Lying, IsInBunk() ? 1.0 : 0.0, Dt, IsInBunk() ? 0.8 : 2.0);
		}
		if (Lying > 0.0)
		{
			const bool bSmartBunkSlot = HasActiveSmartClaim()
				&& (ActiveSmartClaim.SlotKindMask & ESpaceSmartSlotKind::LieBunkSleep) != 0u;
			const double L = FMath::SmoothStep(0.0, 1.0, Lying);
			const FVector BunkWay = Berth->GetActorQuat().RotateVector(BunkAlong).GetSafeNormal(UE_SMALL_NUMBER, Berth->GetActorForwardVector());
			const FVector Stood = FloorAt + Up * 91.0 * GetActorScale3D().Z;
			const FVector Bed = bSmartBunkSlot
				? (ActiveSmartClaim.bHasSeatHip ? ActiveSmartClaim.SeatHipWorldCm : ActiveSmartClaim.EntryStandWorldCm)
				: (Berth->FromShipM(LastBedM) + Up * 14.0);
			const FQuat UprightBunkQuat = FRotationMatrix::MakeFromZX(Up, BunkWay).ToQuat();
			const FVector Side = FVector::CrossProduct(Up, BunkWay).GetSafeNormal();
			// Retire rigid -90 deg actor tipping when driven by a Smart-Object LieBunkSleep ContextualAnim slot.
			const FQuat BunkRot = bSmartBunkSlot
				? UprightBunkQuat
				: (FQuat(Side, -UE_HALF_PI * L) * UprightBunkQuat);
			SetActorLocationAndRotation(FMath::Lerp(Stood, Bed, L), BunkRot);
			if (USpaceAnimInstance* Pose = Cast<USpaceAnimInstance>(Body->GetAnimInstance()))
			{
				Pose->GroundVelocity = FVector2D::ZeroVector;
				Pose->Ride.bOn = false;
				Pose->Stance = ESpaceStance::Unarmed;
				Pose->Bridge.bMetaHumanPipelineActive = bIsMetaHumanBody;
				Pose->Bridge.PlanetUpWorld = Up;
				Pose->Bridge.bInSmartObjectSlot = bSmartBunkSlot;
				if (bSmartBunkSlot)
				{
					Pose->Bridge.ActiveSlotKind = SpaceNpcSlotIds::LieBunkSleep();
					Pose->Bridge.ContextualAnimAssetPath = ActiveSmartClaim.ContextualAnimPath;
					Pose->Bridge.bHasSeatHipTarget = ActiveSmartClaim.bHasSeatHip;
					Pose->Bridge.SeatHipTargetWorldCm = ActiveSmartClaim.SeatHipWorldCm;
					if (bIsMetaHumanBody)
					{
						const FTransform BunkWorldXf(UprightBunkQuat, Bed, FVector::OneVector);
						FSpacePilotFlightInputs BunkInputs;
						BunkInputs.TimeSec = GetWorld() ? static_cast<float>(GetWorld()->GetTimeSeconds()) : 0.0f;
						FSpaceShipErgonomicSolver BunkSolver;
						Pose->SetShipErgonomicPose(BunkSolver.EvaluateWorldPose(
							ESpaceShipStationAnimMode::BunkSleep,
							BunkInputs,
							BunkWorldXf,
							0.0f));
					}
				}
				else
				{
					Pose->SetShipErgonomicPose(FSpaceShipErgonomicPoseTarget());
				}
			}
			ShowGun(false);
			return;
		}
	}
	// Whoever the player is, and how near.
	FVector Toward = FVector::ZeroVector;
	double Near = 1.0e9;
	if (const APlayerController* Player = GetWorld()->GetFirstPlayerController())
	{
		if (const APawn* Pawn = Player->GetPawn())
		{
			const FVector Gap = Pawn->GetActorLocation() - GetActorLocation();
			Near = Gap.Size();
			Toward = (Gap - Up * FVector::DotProduct(Gap, Up)).GetSafeNormal();
		}
	}
	// Far from anyone, nothing needs doing: they are too small to see move.
	if (Near > 40000.0 && !WasRecentlyRendered(1.f))
	{
		return;
	}
	Pause = FMath::Max(Pause - Dt, 0.0);
	double Speed = 0.0;
	FVector Want = HomeFacing;
	if (CrewSpeed > 0.0 || bHasJob || Doing_.Kind != FDuty::EKind::Post)
	{
		// Walking somewhere aboard, or at work, or about a duty in a fight: eyes on that.
		Speed = CrewSpeed;
	}
	else if (Sitting <= 0.0 && Near < 380.0 && !Toward.IsNearlyZero() && FVector::DotProduct(Toward, HomeFacing) > -0.5)
	{
		// Someone has come up: turn to them (but not right round, away from a counter).
		Want = Toward;
	}
	Want = (Want - Up * FVector::DotProduct(Want, Up)).GetSafeNormal(UE_SMALL_NUMBER, Facing);
	Facing = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Facing, Want), FMath::Min(1.0, 4.0 * Dt)).RotateVector(Facing).GetSafeNormal();
	Facing = (Facing - Up * FVector::DotProduct(Facing, Up)).GetSafeNormal(UE_SMALL_NUMBER, Want);
	// Room for each body aboard too: crew sharing a post, or meeting in a passage, stand apart (in the ship's own frame,
	// so it holds as she moves).
	NearCm = Near; // (crew aboard keep their own count of it: they never go by TickWorld)
	if (Berth && Sitting < 0.5)
	{
		const FVector Before = FloorAt;
		Jostle(Dt, Speed, Facing);
		AtM += Berth->GetActorQuat().UnrotateVector(FloorAt - Before) * 0.01;
	}
	// (Seated, the hips come down to the cushion: 38 cm lower than they stand; crouched behind a doorway's edge, lower still.)
	// (Only the old bodies crouch by being let down whole. The others bend their legs, and would go through the deck.)
	static const bool bPriorLow = FParse::Param(FCommandLine::Get(), TEXT("PriorCrouchAboard"));
	const double Low = bIsMetaHumanBody && !bPriorLow ? 0.0 : 42.0 * FMath::SmoothStep(0.0, 1.0, CrouchAboard) * (1.0 - Sitting);
	SetActorLocationAndRotation(FloorAt + Up * ((91.0 - SeatDropCm * FMath::SmoothStep(0.0, 1.0, Sitting)) * GetActorScale3D().Z - Low), FRotationMatrix::MakeFromZX(Up, Facing).ToQuat());
	// In a fight aboard, whoever has something to fight with has it out.
	const FDuty::EKind DutyNow = Doing_.Kind;
	const bool bArmsOut = IsArmed() && (DutyNow == FDuty::EKind::Hold || DutyNow == FDuty::EKind::Hunt || DutyNow == FDuty::EKind::Follow || DutyNow == FDuty::EKind::Secure);
	// (Security carry theirs at their post too; off watch, at the mess or in their berth, nobody does.)
	const bool bOffWatch = Doing_.Kind == FDuty::EKind::Mess || Doing_.Kind == FDuty::EKind::Galley || Doing_.Kind == FDuty::EKind::Rest
		|| Doing_.Kind == FDuty::EKind::Firefight || Doing_.Kind == FDuty::EKind::Patch || Doing_.Kind == FDuty::EKind::Chore;
	if (bArmsOut || CrewTrade != static_cast<int32>(FSpaceCrew::ERole::Security) || bOffWatch)
	{
		ShowGun(bArmsOut && !bOffWatch);
		bGunShown = bArmsOut && !bOffWatch;
	}
	else
	{
		ShowGun(true);
		bGunShown = true;
	}
	if (USpaceAnimInstance* Pose = Cast<USpaceAnimInstance>(Body->GetAnimInstance()))
	{
		Pose->GroundVelocity = FVector2D(Speed * 0.01, 0.0);
		Pose->bInAir = false;
		Pose->Stance = bArmsOut ? ESpaceStance::Rifle : ESpaceStance::Unarmed;
		Pose->Bridge.bMetaHumanPipelineActive = bIsMetaHumanBody;
		Pose->Bridge.PlanetUpWorld = Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
		if (bIsMetaHumanBody)
		{
			// Retire legacy SitAstride (SeatedPose / Crouched) for MetaHuman ship crew.
			Pose->Ride.bOn = false;
			if (Sitting > 0.5 && Berth)
			{
				if (!Pose->IsShipErgonomicPoseActive())
				{
					const int32 FallbackStationIdx = (Doing_.Kind == FDuty::EKind::Helm) ? 0 : 1;
					Berth->SyncSeatedCrewAnimBridge(Pose, FallbackStationIdx, GetActorLocation());
				}
			}
			else
			{
				if (Pose->IsShipErgonomicPoseActive()
					&& Pose->BpShipStationMode != ESpaceShipStationAnimMode::EngineeringStandConsole)
				{
					Pose->SetShipErgonomicPose(FSpaceShipErgonomicPoseTarget());
				}
				if (CrouchAboard > 0.3)
				{
					Pose->Bridge.LayerSpec = FSpaceNpcDailySchedule::GetLocomotionLayerSpec(ESpaceLocomotionOverlay::CombatCoverLow);
				}
				else if (!Pose->Bridge.bInSmartObjectSlot)
				{
					Pose->Bridge.LayerSpec = FSpaceNpcDailySchedule::GetLocomotionLayerSpec(
						bArmsOut
							? ESpaceLocomotionOverlay::ArmedPatrolRifleLow
							: ESpaceLocomotionOverlay::RelaxedWalk);
				}
			}
		}
		else
		{
			Pose->Ride = SeatedPose();
			Pose->Ride.bOn = Sitting > 0.5;
			if (!Pose->Ride.bOn && CrouchAboard > 0.3)
			{
				// Down on their haunches: the legs folded under.
				FSpaceRidePose Crouched;
				Crouched.bLegsOnly = true;
				for (int32 Side = 0; Side < 2; ++Side)
				{
					const double Left = Side == 0 ? 1.0 : -1.0;
					Crouched.Knee[Side] = FVector(Left * 17.0, 37.0, Low + 46.0);
					Crouched.Ankle[Side] = FVector(Left * 14.0, 4.0, Low + 9.0);
				}
				Pose->Ride = Crouched;
				Pose->Ride.bOn = true;
			}
		}
		// Their eyes follow whoever is near, as far as a neck comfortably turns.
		FVector2D Look = FVector2D::ZeroVector;
		if (Near < 600.0 && !Toward.IsNearlyZero())
		{
			const double Yaw = FMath::Atan2(FVector::DotProduct(Toward, FVector::CrossProduct(Up, Facing)), FVector::DotProduct(Toward, Facing));
			if (FMath::Abs(Yaw) < 1.9)
			{
				Look = FVector2D(FMath::Clamp(Yaw, -1.1, 1.1), 0.0);
			}
		}
		HeadTurn += (Look - HeadTurn) * FMath::Min(1.0, 3.5 * Dt);
		Pose->HeadYawRad = static_cast<float>(HeadTurn.X);
		Pose->HeadPitchRad = static_cast<float>(HeadTurn.Y);
		TickChore(*Pose, Dt);
		KeepFooting(*Pose, Dt);
		if (bInDialogue || Pose->Bridge.bYieldingToPlayer || StreetPeer.IsValid() || Pose->Bridge.bInStreetTalk)
		{
			SyncAnimBridgeAndFaceLod(Pose, Dt, Speed, Facing, Toward, bArmsOut);
		}
	}
}

namespace
{
	// Whose business is a port service, and how the prompt puts it.
	const TCHAR* Business(const FString& Raw)
	{
		return Raw == TEXT("trader") || Raw == TEXT("farmer") ? TEXT("Trade with") : Raw == TEXT("dock_master") ? TEXT("Jobs and port business:") : Raw == TEXT("mechanic") ? TEXT("Shipyard:")
			: Raw == TEXT("bartender") ? TEXT("Order a drink from") : nullptr;
	}
}

FString ASpaceNpc::InteractPrompt(const ASpaceCharacter& By) const
{
	const ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	if (bDowned)
	{
		// Down aboard: patched up with what the captain carries (a kit, or a stim; with nothing, the bleeding stopped).
		const bool bKit = Game && (Game->Pack().Count(TEXT("medkit")) > 0 || Game->Pack().Count(TEXT("stim")) > 0);
		const FString What = bBoarder ? FString::Printf(TEXT("Patch up %s and take them prisoner"), *Called) : FString::Printf(TEXT("Patch up %s"), *Called);
		return What + (bKit ? FString() : FString(TEXT("  ·  no kit or stim: only the bleeding stopped"))) + (IsStable() ? FString() : FString::Printf(TEXT("  ·  bleeding, %.0f s"), BleedLeft));
	}
	if (bSurrendered && Health > 0.0)
	{
		return FString::Printf(TEXT("Take %s prisoner"), *Called);
	}
	if (Health <= 0.0)
	{
		const FSpacePerson* Who = Game ? Game->Politics().Person(PersonId) : nullptr;
		return Who && (!Who->Pack.IsEmpty() || Who->Pack.Credits > 0) ? FString::Printf(TEXT("Search %s"), *Called) : FString();
	}
	if (!CanConverse())
	{
		return FString();
	}
	if (Site && !bCrew && Site->HasRainPost(MySpot) &&
		FVector::DistSquared(FloorAt,Site->PeopleSpots()[MySpot].AtCm)<FMath::Square(105.))
	{
		const TCHAR* Desk=RawRole==TEXT("water_merchant") ? TEXT("Water guild") :
			RawRole==TEXT("worker") ? TEXT("Dye loft") : RawRole==TEXT("merchant") ? TEXT("Kiln") : TEXT("Wind Tea");
		return FString::Printf(TEXT("Talk to %s  ·  %s"),*Called,Desk);
	}
	if (Site && Site->HasShuttlePost(MySpot) && !bCrew &&
		FVector::DistSquared(FloorAt,Site->PeopleSpots()[MySpot].AtCm)<FMath::Square(110.))
	{
		const TCHAR* Desk=RawRole==TEXT("trader") ? TEXT("Starling Post")
			: Site->RimShuttle() ? TEXT("Letterpress") : TEXT("Paper Loft");
		return FString::Printf(TEXT("Talk to %s  ·  %s"),*Called,Desk);
	}
	const TCHAR* Does = Game && Game->HasServices(Home) && !bStrolls && !bCrew ? Business(RawRole) : nullptr;
	if (!bCrew && RawRole == TEXT("medbay_medic"))
	{
		return FString::Printf(TEXT("Visit %s  ·  Clinic"), *Called);
	}
	if (RawRole == TEXT("bartender") || RawRole == TEXT("barista") || RawRole == TEXT("barkeep"))
	{
		const bool bFreeHand = By.Drink().CanReceive() && !By.IsCarrying();
		const TCHAR* Address = bFreeHand ? TEXT("Order a drink from") : TEXT("Talk to");
		return FString::Printf(TEXT("%s %s  ·  %s"), Address, *Called, Does ? TEXT("Drinks and crew") : TEXT("Café"));
	}
	// (With what they are about just now, for anyone who wonders.)
	const FString About = Doing();
	const FString Tail = About.IsEmpty() ? FString() : FString::Printf(TEXT("  ·  %s"), *About);
	return (Does ? FString::Printf(TEXT("%s %s"), Does, *Called) : FString::Printf(TEXT("Talk to %s"), *Called)) + Tail;
}

void ASpaceNpc::Interact(ASpaceCharacter& By)
{
	ASpaceGameMode* Game = GetWorld()->GetAuthGameMode<ASpaceGameMode>();
	if (bDowned && Game)
	{
		double Share = 0.0;
		if (Game->Pack().Remove(TEXT("medkit"), 1) > 0)
		{
			Share = 0.5;
		}
		else if (Game->Pack().Remove(TEXT("stim"), 1) > 0)
		{
			Share = 0.3;
		}
		Revive(Share);
		if (bBoarder)
		{
			Revive(Share > 0.0 ? Share : 0.2);
			Surrender();
			Game->TakePrisoner(this);
		}
		else
		{
			By.Hear(Called, Share > 0.0 ? TEXT("Thanks, captain. Back on my feet.") : TEXT("The bleeding's stopped. I'll need a kit to get up."));
		}
		return;
	}
	if (bSurrendered && Health > 0.0 && Game)
	{
		Game->TakePrisoner(this);
		return;
	}
	if (Health <= 0.0)
	{
		if (Game)
		{
			Game->OpenPack(PersonId, false);
		}
		return;
	}
	if (!CanConverse()) { return; }
	// What they say goes by what they think of whoever is asking; with nothing much either way, they talk shop.
	FString Says = Lines.IsEmpty() ? FString() : Lines[NextLine % Lines.Num()];
	const FSpacePerson* Who = Game ? Game->Politics().Person(PersonId) : nullptr;
	if (Who && !bCrew)
	{
		const FString Felt = Game->Politics().Greeting(*Who, NextLine);
		Says = Felt.IsEmpty() ? Says : Felt;
		// Now and then it is the pilot's own latest doing they have heard of, and they have a fair idea whose it was.
		const TArray<FSpaceNews>& Heard = Game->Politics().Heard();
		for (int32 Index = Heard.Num() - 1; Index >= 0 && Index >= Heard.Num() - 5 && NextLine % 3 == 1; --Index)
		{
			if (Heard[Index].bPlayers && Game->Books().Now() - Heard[Index].At < FSpaceEconomy::DaySeconds)
			{
				const ESpaceStanding Feels = Game->Politics().AttitudeTier(*Who);
				Says = FString::Printf(TEXT("%s %s"), *Heard[Index].Line, Feels >= ESpaceStanding::Liked ? TEXT("That was you, they say. Good.")
					: Feels >= ESpaceStanding::Neutral ? TEXT("They say that was you. I did not ask.") : TEXT("That was you. People here will remember it."));
				break;
			}
		}
	}
	++NextLine;
	if (!Game)
	{
		By.Hear(FString::Printf(TEXT("%s, %s"), *Called, *Role), Says);
		return;
	}
	const bool bCounter = !bCrew && Game->HasServices(Home) && !bStrolls && Business(RawRole);
	Game->BeginDialogue(this, Says, bCounter, bCrew);
}
