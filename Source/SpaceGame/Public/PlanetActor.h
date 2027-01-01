#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PlanetBiomes.h"
#include "PlanetQuadtree.h"
#include "PlanetPatchExchange.h"
#include "PlanetScatterRetirement.h"
#include "PlanetTerrain.h"
#include "PlanetWeather.h"
#include "PlanetGrassTiles.h"
#include "PlanetActor.generated.h"

namespace planet { class Outlook; class TrackBed; namespace grass { struct PagePatch; } }
struct FPlanetFieldStream;
class UInstancedStaticMeshComponent;
class UHierarchicalInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UProceduralMeshComponent;
class UStaticMesh;
class UTexture2D;
struct FPlanetStream;
struct FTreeFoot;

/** High-level visual and geological archetype of a landable planet or moon. */
enum class EPlanetArchetype : uint8
{
	Earthlike = 0,
	Moon,
	Volcanic,
	IceMoon,
	Desert,
	Alpine,
	Ocean,
	Toxic,
};

/** Atmosphere and volumetric cloud configuration for a planet. */
struct SPACEGAME_API FPlanetAtmoConfig
{
	bool bHasAtmosphere = true;
	float AtmoHeightKm = 30.f;
	FLinearColor RayleighTint = FLinearColor(0.24f, 0.56f, 1.0f, 1.f);
	float RayleighScale = 1.0f;
	float MieScale = 1.0f;
	FLinearColor GroundAlbedo = FLinearColor(0.25f, 0.30f, 0.22f, 1.f);
	bool bHasClouds = true;
	float CloudCoverage = 0.50f;
	float CloudDensity = 1.0f;
	FLinearColor CloudTint = FLinearColor(1.0f, 1.0f, 1.0f, 1.f);
	float CloudAltKm = 6.5f;

	// Ground-hugging valley mist & aerial perspective (faded cleanly with altitude for spherical planets).
	float FogDensity = 0.0f;
	FLinearColor FogInscatteringColor = FLinearColor(0.48f, 0.62f, 0.68f, 1.f);
	FLinearColor FogDirectionalInscatteringColor = FLinearColor(1.0f, 0.84f, 0.56f, 1.f);
	float FogMaxOpacity = 0.55f;
	float FogStartDistanceM = 140.f;
	float MieAnisotropy = 0.82f;
	float AerialPerspectiveScale = 1.15f;
};

/**
 * Complete visual configuration for one planet: ground shader parameters, water/lava ocean,
 * atmosphere/clouds, geological rock tinting, and distant orbital sky-ball look.
 */
struct SPACEGAME_API FPlanetVisualConfig
{
	EPlanetArchetype Archetype = EPlanetArchetype::Earthlike;

	// Ground shader parameters (M_PlanetGround).
	bool bBare = false;
	FLinearColor BareTint = FLinearColor(0.44f, 0.44f, 0.455f, 1.f);
	float BareDark = 0.8f;
	FLinearColor BiomeTint = FLinearColor(1.0f, 1.0f, 1.0f, 1.f);
	float BiomeMode = 0.0f; // 0=Earthlike, 1=Desert, 2=Alpine, 3=Ocean, 4=Volcanic, 5=Toxic/Ice
	float LavaLevelM = -10000.f;
	float LavaGlow = 0.0f;
	float WetShoreStrength = 1.0f;
	float RoughnessScale = 1.0f;

	// Water / lava / acid ocean parameters (M_Sea).
	bool bHasWater = true;
	FLinearColor WaterDeepColor = FLinearColor(0.015f, 0.055f, 0.14f, 1.f);
	FLinearColor WaterShallowColor = FLinearColor(0.06f, 0.26f, 0.32f, 1.f);
	bool bLavaOcean = false;

	// Atmosphere & clouds.
	FPlanetAtmoConfig Atmo;

	// Geological rock/crag scatter tinting (applied via M_Rock MID on non-Earthlike rocky worlds).
	bool bTintRocks = false;
	FLinearColor RockTint = FLinearColor(0.42f, 0.40f, 0.38f, 1.f);
	float RockDesaturate = 0.0f;
	float RockRoughness = 0.92f;

	// Distant orbital sky-ball look (M_Body in ASpaceSky).
	FLinearColor SkyTint = FLinearColor(0.62f, 0.61f, 0.60f, 1.f);
	FLinearColor SkyAtmoTint = FLinearColor(0.35f, 0.62f, 1.0f, 1.f);
	float SkyAtmoStrength = 0.0f;
	float SkyOceanSpec = 0.0f;
	float SkyCloudAmount = 0.0f;
	FString SkySurfaceTexture = TEXT("/Game/Space/T_Moon.T_Moon");

	static FPlanetVisualConfig MakeVisualConfig(EPlanetArchetype InArchetype);
	static EPlanetArchetype ArchetypeFromTerrain(planet::EPlanetTerrainKind Kind);
	static planet::TerrainParams MakeTerrainForArchetype(EPlanetArchetype InArchetype, double RadiusM, uint32 Seed);
};

/**
 * One planet, drawn from the planet core. The actor sits at the planet's centre.
 *
 * The planet follows the camera: call UpdateFor every frame. Terrain patches, trees and ground
 * cover are worked out on background threads for wherever the camera now is, and shown when
 * ready; what is no longer needed is removed. Nothing here blocks the frame.
 *
 *   Terrain  the quadtree's leaves for the camera. A new set replaces the old one in a single
 *            frame, once every patch of it is built, so there is never a hole in the ground.
 *   Trees    in cells about 800 m across, out to where trees have dissolved into the canopy
 *            carpet the ground material draws.
 *   Cover    grass, plants, rocks and dead wood, each kind in cells sized to how far it is
 *            drawn. A cell appears beyond the distance at which its kind has faded out, so
 *            nothing pops.
 *
 * Each terrain vertex carries the blend weights of the ground types (forest floor, rock, sand,
 * snow; grass is the rest) and texture coordinates for the ground material; patches that reach
 * below sea level get a second section for the water.
 */
UCLASS()
class SPACEGAME_API APlanetActor : public AActor
{
	GENERATED_BODY()

public:
	APlanetActor();

	void Configure(double RadiusM, uint32 Seed);
	/**
	 * The same for any terrain. Derives default visual settings from Params.terrainKind while
	 * preserving backwards compatibility with callers that set BareTint/BareDark afterwards.
	 */
	void Configure(const planet::TerrainParams& Params);
	/**
	 * Full configuration entry point for spawning or reconfiguring any landable world: moves the
	 * actor to InCenterCm, applies InVisual (shader, water, atmosphere, rock scatter tinting),
	 * and builds the terrain and scatter streams. Safe to call again when jumping star systems.
	 */
	void ConfigurePlanet(const planet::TerrainParams& InTerrain, const FPlanetVisualConfig& InVisual, const FVector& InCenterCm);
	bool IsBare() const { return bBare; }
	const FPlanetVisualConfig& Visual() const { return VisualConfig; }
	bool HasFlexibleGroundcover() const { return !Understory.IsEmpty(); }
	planet::WeatherClimate Climate() const;
	planet::Weather WeatherAt(const FVector& WorldCm) const;
	/** Wind in Unreal world axes, metres per second. Includes altitude falloff. */
	FVector WindMpsAt(const FVector& WorldCm) const;

	// The actor sits at the planet's centre, which need not be the world's: these go between the
	// world (centimetres) and the planet's own space (metres from its centre).
	planet::Vec3d ToPlanetM(const FVector& WorldCm) const;
	FVector FromPlanetM(const planet::Vec3d& PlanetM) const;
	/** Straight up from a place in the world, away from this planet's centre. */
	FVector UpAt(const FVector& WorldCm) const { return (WorldCm - GetActorLocation()).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector); }
	/** How far above this planet's ground (or sea) a place in the world is, in metres. */
	double HeightAboveGroundM(const FVector& WorldCm) const;
	/** The ground under a place in the world. */
	FVector GroundUnder(const FVector& WorldCm) const;

	/** Call every frame with where the eye is, in metres from the planet's centre. */
	void UpdateFor(const planet::Vec3d& CameraPlanetM, const planet::Vec3d* ArrivalM = nullptr,
		const planet::Vec3d& VelocityMps = {});
	/** Begin work on a known spawn site while the player and ship are being set up. */
	void PrimeTerrain(const planet::Vec3d& CameraPlanetM);

	/** Optional camera-frustum streaming hint used by automated vista capture (-VistaFast). Default off in gameplay. */
	void SetVistaFrustumHint(const planet::Vec3d& CamForwardPlanet, double HalfFovRad, bool bFastUpload);
	void ClearVistaFrustumHint();

	// Stationary survey only. The gameplay streamer retains its omnidirectional cells.
	void SetGrassSurvey(const FTransform& Eye, float Fov, FIntPoint Viewport, bool bExtend);
	void MoveGrassSurvey(const FTransform& Eye, float Fov);
	void ClearGrassSurvey();
	bool PrepareGrassSurvey(bool& bValid);
	void TraceFlightMaterials(int32 ViewNumber) const;

	/** True once everything wanted for the last camera position is on screen. */
	bool IsSettled() const;
	/** The ground alone, without its plants; and whether nothing coarse is left within some metres of a place. */
	bool IsLandSettled() const;
	/** Draws one part of the ground bare, to find a fault (Probe in country_ground.hlsl); 0 is the ground itself. */
	void ProbeGround(float Part);
	/** Nothing that is still being made lies underfoot or before the camera. */
	// (bInSight: what a ridge hides may still be missing.)
	bool IsViewSettled(const planet::Vec3d& EyeM, const FVector& Look, bool bInSight = false) const;
	bool IsNearSettled(const planet::Vec3d& AtM, double WithinM, double EyeM) const;
	/** Every cell of plants, stones and litter wanted within some metres of a place stands there. (The grass has its own pages.) */
	bool IsNearPlanted(const planet::Vec3d& AtM, double WithinM) const;
	/** What a player who arrives still waits for: land in view, and trees within some metres. Both true where neither is due (high up, no nature). */
	void ArrivalState(const planet::Vec3d& EyeM, const FVector& Look, double WoodsM, bool& bLand, bool& bWoods) const;
	// Of the ground around a place, the shares (0..1) that are still missing and that stand with a coarse mesh only.
	void NearShares(const planet::Vec3d& AtM, double WithinM, double EyeM, double& Missing, double& Coarse) const;
	// How long patches stood coarse until their fine mesh came, since the last call: how many, mean and longest in seconds.
	static FString TakeCoarseWait();
	/** What loading has cost since it was last asked, for the tables: patches, ms of their mesh, slopes, colours and the rest, cells, ms of their planting, ms of uploads, worst upload in one frame; then ms the patches waited for a worker, ms the processor gave them, ms they waited for their upload and for the rest of their exchange. */
	static FString TakeLoadCosts();
	/** A stationary coverage comparison also needs the previous view's still-visible cells gone. */
	bool IsSurveyReady() const { return IsSettled() && CellRetirements.count() == 0 && (!bDirtyMeadow || !GroveEnabled()); }
	/** Includes a still-visible coarser parent while a finer mesh is in flight. */
	bool HasTerrainAt(const planet::Vec3d& CameraPlanetM) const;
	/** Current mesh level along a radial ray, or INDEX_NONE if there is no terrain. */
	int32 TerrainDepthAt(const planet::Vec3d& CameraPlanetM) const;
	// Finer ground than what is shown is still to come at this place: whatever were set down there now would float or sink.
	bool IsGroundToCome(const planet::Vec3d& AtM) const;
	/** Desired level for a fresh selection at the actual eye, independent of queue progress. */
	int32 RequestedTerrainDepth(const planet::Vec3d& CameraPlanetM, double AltitudeM) const;
	/** New parts of the visible surface still have no covering mesh. */
	bool NeedsTerrainBackdrop() const;
	int32 MissingTerrainCount() const { return static_cast<int32>(ExchangesLeft); }

	const planet::TerrainModel& Terrain() const { return *Model; }

	/**
	 * Levels the ground for something built on it (see planet::TerrainModel::addSite), and
	 * returns the height of the level, metres above the planet's mean radius. Only straight
	 * after Configure, before the planet is first drawn: the ground is worked out on other
	 * threads from then on.
	 */
	double AddSite(const planet::Vec3d& GroundDir, double RadiusM, double BlendM,
		double PitOuterHalfM = 0.0, double PitInnerHalfM = 0.0, double PitDepthM = 0.0);
	/**
	 * Registers a PerFootprintMicroGrade site whose terrain is graded per individual building/pad OBB
	 * (with tangent-plane spherical curvature compensation and interior cut-guard) while preserving
	 * natural dunes and hillsides outside the footprints. Thread-safe at runtime as well as startup.
	 */
	double AddMicroGradedSite(const planet::Vec3d& SiteDir, const planet::Vec3d& SiteNorth,
		double OuterBoundRadiusM, const TArray<planet::TerrainModel::SitePadPatch>& Patches);
	/**
	 * Registers (or upgrades an existing co-located flat site to) an ESiteGradeMode::TerracedCityField
	 * multi-elevation city heightfield, optionally overlaid with flat landing-pad plateau patches.
	 * Thread-safe at runtime as well as startup.
	 */
	double AddTerracedCitySite(const planet::Vec3d& SiteDir, const planet::Vec3d& SiteNorth,
		const planet::TerrainModel::SiteTerraceField& Field,
		const TArray<planet::TerrainModel::SitePadPatch>& PadPatches = TArray<planet::TerrainModel::SitePadPatch>());
	/**
	 * Lays the world's baked country over it, everywhere but round the sites registered so far
	 * (PlanetNatureLay.cpp). False when there is none, or with -PriorNature.
	 */
	bool LayNature(const TCHAR* World);
	/** Whether that country is there to be laid. */
	static bool HasNature(const planet::TerrainParams& Params);
	void MakeSea(const FPlanetVisualConfig& InVisual); // the water materials of this world
	/** Project the Mos Karris caravan roads into the same local frame as its gates. */
	void SetCaravanFrame(const FTransform& City, bool bFringe = false);
	void SetTrackBed(const std::shared_ptr<const planet::TrackBed>& Bed) { CaravanTracks=Bed; }

	/** The same, shared: for work on other threads that must not outlive it. */
	TSharedPtr<const planet::TerrainModel, ESPMode::ThreadSafe> SharedTerrain() const { return Model; }
	int32 NumChunks() const { return ShownChunks.Num(); }
	/** Segment against the terrain that is actually drawn, including promoted tiles awaiting collision. */
	bool TraceDrawnGround(const FVector& FromCm, const FVector& ToCm, FVector& PointCm, int32& Level) const;
	/** QA sight lines through the mean surface, before wind displacement in the vertex shader. */
	bool TraceDrawnWater(const FVector& FromCm, const FVector& ToCm, FVector& PointCm, int32& Level) const;
	/** QA only. Sample the drawn triangles independently of terrain physics after a stream change. */
	bool VisibleGround(const FVector& AboveCm, double& OutHeightCm, int32& OutLevel) const;
	bool IslandCanopyEnabled() const;
	bool GroveEnabled() const;
	int32 NumTrees() const { return TreeCount; }
	int32 NumCover() const { return CoverCount + SurveyGroups + FieldGroups + FieldRoots + FieldCards; }
	/** The material on the drawn triangles under a point, independent of collision. */
	const UMaterialInterface* VisibleSurfaceMaterial(const FVector& Eye) const;
	/** Count nearby, unhidden plants at the end of a QA take, independent of distant cells. */
	FString DescribeLocalCover(const FVector& LensCm, double RangeM) const;

	/** The longest the planet has held up a frame, in milliseconds, in each of its three jobs since this was last asked. */
	FVector TakeWorstTimesMs()
	{
		const FVector Worst = WorstMs;
		WorstMs = FVector::ZeroVector;
		return Worst;
	}

	/** Finest quadtree level drawn; set from the planet's size in Configure. */
	int32 MaxLevel = 12;

	/** The level of tiles about 19 m wide: what is solid or waited for reaches as far whether finer ones lie under the feet or not. */
	int32 FootLevel = 12;

	/** How hard things fall at its surface, centimetres a second squared. */
	double SurfaceGravityCm = 981.0;
	/** Which of the system's places this world is (FSpaceSystem's index), or -1 for the home world. */
	int32 SystemPlace = -1;
	/** A bare world's own colour: what its dust and stone are tinted once the life is taken out of them. */
	FLinearColor BareTint = FLinearColor(0.44f, 0.44f, 0.455f);
	/** How dark its darker sheets of ground are, as a share of that tint. */
	float BareDark = 0.8f;

	/**
	 * Ground kept clear of what grows on it: a box in a frame's own space (a landed ship's footprint, as she stands).
	 * Trees, brush and grass standing in it go out of sight (and out of the way), now and as more of the ground about
	 * is drawn in, and come back when the clearing is given up. Returns the clearing's number.
	 */
	int32 AddClearing(const FTransform& FrameWorld, const FBox& BoxCm, bool bTreesAndRocksOnly = false);
	/** A temporary landing area. Keep soft stems for the soles and ramp to bend. */
	int32 AddLandingClearance(const FTransform& FrameWorld, const FBox& BoxCm);
	void RemoveClearing(int32 Id);

	/** Loads (once, thread-safe cached) the real-Lidar stamp bank for TerrainKind, or nullptr if none exists. */
	static std::shared_ptr<const planet::StampBank> GetStampBankForTerrain(planet::EPlanetTerrainKind Kind);
	/** True unless disabled via -NoLidarStamps or r.SpaceGame.LidarStamps 0. */
	static bool AreLidarStampsEnabled();

	/** Runtime Tier 2 (TErosion) shader toggles: Weight in [0..1] (default 1), DebugMask in [0..1] (default 0). */
	void SetTier2ErosionModes(float InWeight, float InDebugMask);
	float GetTier2ErosionWeight() const { return Tier2ErosionWeight; }
	float GetTier2DebugMask() const { return Tier2DebugMask; }

	/** Multi-biome runtime queries (backed by Content/Data/Planets/planet_biomes.json with built-in fallback). */
	planet::ResolvedBiome ResolveBiomeAtWorldPos(const FVector& WorldCm) const;
	planet::ResolvedBiome ResolveBiomeAtLatLon(double LatDeg, double LonDeg) const;
	planet::ERuntimeBiomeId ResolveBiomeForStamp(const FString& StampId) const;
	planet::ERuntimeBiomeId ResolveBiomeForSettlementTarget(const FString& BiomeTarget) const;
	FString GetActiveBiomeIdAtWorldPos(const FVector& WorldCm) const;

private:
	struct FClearing
	{
		int32 Id = 0;
		FTransform Frame;    // against this actor
		FTransform InvFrame; // cached Frame.Inverse() for fast instance masking
		FBox Box;
		FBox WorldBounds;    // conservative planet-local AABB (incl. +/-60 m Z & canopy pad)
		FVector CachedCenter = FVector::ZeroVector;
		double CachedRadius = 0.0;
		uint64 NoiseSeedA = 0;
		uint64 NoiseSeedB = 0;
		bool bTreesAndRocksOnly = false;
		bool bLanding = false;
		struct FHidden
		{
			TWeakObjectPtr<UHierarchicalInstancedStaticMeshComponent> Mesh;
			int32 Index;
			FTransform Before;
			bool bTree;
			bool bSolid;
		};
		TArray<FHidden> Hidden;
		void Remember(UHierarchicalInstancedStaticMeshComponent* Mesh, int32 At, const FTransform& Before, bool bTree, bool bSolid);
	};
	// Stable indices let a landing or takeoff change only the buckets
	// touched by that craft, even on a planet with many settlements.
	TSparseArray<FClearing> Clearings;
	TMap<int32, int32> ClearingById;
	static constexpr double ClearingGridCellCm = 2400.0; // 24 m 3D spatial hash buckets
	TMap<FIntVector, TArray<int32>> ClearingGrid;
	TArray<int32> LargeClearings;
	int32 NextClearing = 1;
	int32 RegisterClearing(const FTransform& FrameWorld, const FBox& BoxCm, bool bTreesAndRocksOnly, bool bLanding);
	void RefreshIslandCuts();
	void BindIslandCuts(uint64 Key, UMaterialInstanceDynamic* Ground);
	void IndexClearing(int32 ClearingIdx, bool bInsert);
	void ApplyClearingsToTransforms(const FVector& Origin, TArray<FTransform>& Transforms,
		UHierarchicalInstancedStaticMeshComponent* Instances, bool bIsTreeLayer, bool bIsSolidOrTree,
		bool* DeferLanding = nullptr, int32 IndexOffset = 0);
	bool HideIn(FClearing& Clearing, UHierarchicalInstancedStaticMeshComponent* Instances, double CellEdgeM, bool bIsTreeLayer, bool bIsSolidOrTree);
	bool TraceDrawnSection(const FVector& FromCm, const FVector& ToCm, FVector& PointCm, int32& Level, int32 SectionIndex, const UMaterialInterface** HitMaterial=nullptr) const;
	void UpdateSeaMaterialForAltitude(double AltitudeM, const planet::Vec3d& CameraPlanetM);

	/** One layer of instanced things: the trees (layer 0), or one kind of ground cover. */
	struct FLayer
	{
		int32 CellLevel = 0;
		int32 MeadowTier = INDEX_NONE;
		int32 GrassTier = INDEX_NONE;
		double CellEdgeM = 0.0;
		TMap<uint64, TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>>> Cells;
		TMap<uint64, int32> CellInstances;
		/** The cells within range of the camera, those queued to launch, and those currently being built. */
		TSet<uint64> Wanted;
		/** Swap the two sets on retarget to find departures without scanning old resident cells. */
		TSet<uint64> PreviousWanted;
		TSet<uint64> Pending;
		TArray<planet::NodeId> LaunchQueue;
	};

	void UpdateTerrain(const planet::Vec3d& CameraPlanetM, double GroundHeightM, const planet::Vec3d* ArrivalM = nullptr,
		const planet::Vec3d& VelocityMps = {});
	double SeenFromM = 0.; // how high the camera is above this world's ground
	void PumpTerrainQueue(int32 MaxInFlightChunks = 4);
	void PumpLand(int32 Hands);
	void TakeBackLand();
	static void RunLand(const TSharedPtr<FPlanetStream, ESPMode::ThreadSafe>& Shared);
	void PromoteReadyTerrainChunks(bool bRetargeted = false);
	void UpdateLayers(const planet::Vec3d& CameraPlanetM, double GroundHeightM);
	void StepFarWoods(); // PlanetFarWoods.inl
	void PumpBackgroundQueues();
	void GiveBackPictures();
	void ShowFinishedWork();
	void UpdateMeadowResidency(const planet::Vec3d& CameraPlanetM);
	// A page follows its stable cube-face site as the terrain refines. The
	// component IDs stay on this thread. Worker jobs hold only snapshots.
	void ResetFieldPages();
	bool StreamField();
	void EachFieldPage(TFunctionRef<void(uint64)> Tell) const; // (the pages of grass that stand, those where nothing grows too)
	void FieldTerrainChanged(TConstArrayView<uint64> ChangedTiles);
	void SetFieldParameters(UMaterialInstanceDynamic* Material);
	void InvalidateFieldCut(const FBox& Bounds);
	int32 FieldMode = 0;
	bool bFieldFailed = false;
	int32 FieldGroups = 0, FieldRoots = 0, FieldCards = 0;
	int64 FieldRootCount = 0;
	double FieldEndM = 0.;
	TMap<uint64, TSharedPtr<const planet::grass::PagePatch, ESPMode::ThreadSafe>> FieldGround;
	TSharedPtr<FPlanetFieldStream, ESPMode::ThreadSafe> FieldState;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> FieldMeshes;

	bool PopulateSurveyGrass();
	TOptional<planet::grass::Lens> GrassLens;

	/** Test runs: where the view was a frame ago, and since when it has not jumped. */
	planet::Vec3d FieldEyeM;
	double FieldEyeSince = 0.;

	/** Since when grass that is on has not come where one stands. */
	double FieldMissingSince = 0.;
	FIntPoint FieldPixels = FIntPoint::ZeroValue;
	double SurveyGrassReadyAt = -1.;
	bool bSurveyExtension = false;
	bool bFieldFrustum = false;
	bool bSurveyBuilt = false;
	bool bSurveySucceeded = false;
	int64 SurveyTufts = 0;
	int32 SurveyGroups = 0;
	double SurveyLastM = 0.;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>> SurveyGrass;
	void RemoveCell(FLayer& Layer, int32 LayerIndex, uint64 Key);
	void ResetRuntimeState();
	void ApplyConfiguration(const planet::TerrainParams& InParams, const FPlanetVisualConfig& InVisual);
	bool HasActiveStreamWork() const;
	void CommitUpdatedTerrainModel(const TSharedPtr<planet::TerrainModel, ESPMode::ThreadSafe>& UpdatedModel);

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	/** Terrain patches on screen, and those built for the next set but not yet shown. */
	UPROPERTY()
	TMap<uint64, TObjectPtr<UProceduralMeshComponent>> ShownChunks;

	UPROPERTY()
	TMap<uint64, TObjectPtr<UProceduralMeshComponent>> ReadyChunks;

	/** Retired terrain patches hidden immediately and destroyed smoothly (<= 3/frame) to prevent RenderThread stalls. */
	UPROPERTY()
	TArray<TObjectPtr<UProceduralMeshComponent>> PendingDestroyChunks;

	/** The set of patches being prepared; empty when the terrain is up to date. */
	std::vector<planet::PatchExchange> PatchExchanges;
	int32 ExchangesLeft = 0;
	size_t NearExchanges = 0; // so many of them bring the ground within 200 m
	TMap<uint64, int64> LandedUs; // when a ready patch was uploaded
	bool InView(const planet::NodeId& Leaf, const planet::Vec3d& EyeM, const FVector& Look) const;
	// The order of loading: 0 what is seen or underfoot, 1 what a ridge hides, 2 what lies behind one.
	int32 SightRank(const planet::NodeId& Leaf, const planet::Vec3d& EyeM, const FVector& Look) const;
	void LookOut(double AltitudeM);
	std::shared_ptr<const planet::Outlook> Sight; // over which ridges the eye sees; made by a worker, null until the first is there
	bool bLookingOut = false, bNewSight = false;
	FVector PlannedLook = FVector::ForwardVector; // which way the camera looked when the order was made
	double PlannedAt = 0., EyeSpeedMps = 0.;
	planet::Vec3d EyeVelocityMps;
	planet::Vec3d EyeWasM;       // where the eye was a picture ago, and when it last leapt (put down in a port after losing a ship): then the land has right of way (-FrameShare)
	double LeptAt = -1.0e9;
	/** Tree cells whose feet are read from the net (-FlightWoods), and those just made again, kept until the new ones are drawn. */
	TSet<uint64> NetTrees;
	TArray<TPair<uint64, TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>>>> LeavingTrees;
	std::shared_ptr<const planet::TrackBed> CaravanTracks;
	FVector CaravanCentreM = FVector::ZeroVector;
	FVector CaravanForward = FVector::ZeroVector;
	FVector CaravanAcross = FVector::ZeroVector;
	TSet<uint64> WantedChunks;
	TSet<uint64> StepChunks;       // (-LightSteps) of those, the ones that finer ones will take the place of
	TSet<uint64> PendingChunks;
	TSet<uint64> DraftChunks;      // built with pictures of half the fineness
	TSet<uint64> CoarseChunks;     // of those, the ones whose mesh is coarse too
	TMap<uint64, float> LandErrors; // how far the land lies from each tile's mesh, against its width (planet::landError)
	// Rocks of open slopes that arrive in sight come up out of the ground within seconds instead of standing there at once.
	struct FRising { TWeakObjectPtr<USceneComponent> Rocks; FVector HomeCm; FVector UnderCm; double Since; };
	TArray<FRising> Rising;
	void RaiseRocks();
public:
	static void TellScans(const TCHAR* Where); // how much of each ground scan is in memory, for the log
private:
	planet::Vec3d StreamEyeM{};             // where the land was last asked for from, and which way the camera looked
	FVector StreamLook = FVector::ForwardVector;
	double FromEyeM(const planet::NodeId& Leaf) const;
	TMap<uint64, double> CoarseSince; // when each of them was put up
	TSet<uint64> SharpeningChunks; // the ones a worker is making finer now
	void SharpenPatches(int32 Hands, bool bSeenOnly = false);
	void RefineRelief(); // (-FineRelief)
	void TellFine() const;
	TMap<uint64, int32> FineChunks; // (-FineRelief) points to a side of a tile's finer picture of slopes
	TSet<uint64> RefiningChunks;    // and the ones being made
	void TraceTerrainCoverage(const planet::Vec3d& Eye, double AltitudeM) const;
	// -SeatedWoods (PlanetSeats.inl): trees stand on the land as it is drawn, and go with it.
	bool DrawnLandAt(int32 Face, double U, double V, uint64& TileKey, float& HeightM) const;
	float SeatOf(const planet::NodeId& Node, const planet::NodeBounds& Box, const FTreeFoot& Foot, uint64& Tile, float Else) const;
	double FootAwayM(const planet::NodeId& Node, const planet::NodeBounds& Box, const FTreeFoot& Foot, float Off) const;
	bool SeatSquare(uint64 Key, double Slack);
	// -LateWoods (PlanetLateWoods.inl): no tree springs up before the eyes of somebody who stands there.
	bool HoldsLateTrees() const;
	bool TreeInSight(const FVector& FootCm, double HighCm, double WideCm) const;
	int32 HoldLateTrees(UHierarchicalInstancedStaticMeshComponent& Trees, const FVector& OriginCm, TArray<FTransform>& Transforms);
	void HoldLatePosts(UHierarchicalInstancedStaticMeshComponent& Posts);
	void LetLateTreesIn();
	bool ViewLacksLand() const;
	bool bWoodsAhead = false; // in flight, and no tree is missing for three kilometres ahead // somewhere in front of the eye, up to nine kilometres out, no land is drawn at all
	void SeatWoods(TConstArrayView<uint64> Changed);
	void SeatDueWoods();
	void UnseatWood(const UHierarchicalInstancedStaticMeshComponent* Of);
	void TellWoodTimes();
public:
	/** Adds to a file which tiles are shown and which cells of trees stand, seen from here (SpacePlanetFlight, -SeenLog). */
	void WriteSeen(const FString& File, const planet::Vec3d& Eye, const planet::Vec3d& Look, int32 Leg, double Seconds) const;
	void StandingNear(const planet::Vec3d& Dir, float Out[5]) const;
	// The share of the cells of trees that stand within so many metres of a place.
	float TreesWithin(const planet::Vec3d& Dir, double RangeM) const; // (for test flights: what stands round a place)
private:
	TArray<planet::NodeId> ChunkLaunchQueue;

	/** The tree meshes, each with its own levels of detail. Empty if the content has not been built: cones are drawn instead. */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMesh>> TreeMeshes;

	/** Ground-cover meshes (grass, plants, rocks, dead wood). */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMesh>> CoverMeshes;

	/** One set of scan textures and wind uniforms per species. */
	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<UMaterialInstanceDynamic>> Understory;

	/** -TrueLeaves: the wild plants' materials with the leaves' measured colours, one for each. */
	UPROPERTY(Transient)
	TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInstanceDynamic>> TrueLeaves;
	void ShowTrueLeaves(UStaticMeshComponent& On);
	double LastBreezeTime = -1.;
	FVector LastBreeze = FVector::ZeroVector;
	void UpdateUnderstory(const planet::Vec3d& CameraPlanetM);

	/** Hidden shader-warmup instances destroyed on reconfigure. */
	UPROPERTY()
	TArray<TObjectPtr<UHierarchicalInstancedStaticMeshComponent>> WarmUpComponents;

	/** A plain post, placed unseen at every tree near the player so trunks can be bumped into. */
	UPROPERTY()
	TObjectPtr<UStaticMesh> TrunkMesh;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> TerrainMaterial;

	// Optional exact copy of the selected ground with an extended yard mask.
	UPROPERTY()
	TObjectPtr<UMaterialInterface> KarrisYardGround;

	// Independent, projected leaf masks. Keep the pair alive when no
	// terrain patch currently holds a material instance.
	UPROPERTY()
	TObjectPtr<UTexture2D> MeadowMask;

	UPROPERTY()
	TObjectPtr<UTexture2D> PastureMask;

	// One byte per live grass cell, shared by all terrain tiles of this planet.
	UPROPERTY()
	TObjectPtr<UTexture2D> MeadowLive;
	int32 MeadowLiveLevel = INDEX_NONE;
	bool bDirtyMeadow = false;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> SeaMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> SeaDynamicMaterial;

	/** Vibrant sunlit Blue-Marble opaque ocean material used above 50 km orbit (skips SingleLayerWater pass in space). */
	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> OrbitSeaMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> TreeMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> RockTintMaterial;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> CliffMaterial;

	struct FBiomeMegascansSurfaceTextures
	{
		TObjectPtr<UTexture> BaseColor;
		TObjectPtr<UTexture> Normal;
		TObjectPtr<UTexture> ORM;
		TObjectPtr<UTexture> Optics;
		FLinearColor Relief = FLinearColor(0.f,0.f,.5f);
	};
	/** Complete scans for each biome, with source width, height range and height datum. */
	TMap<uint8, FBiomeMegascansSurfaceTextures> BiomeSurfaceTextures;
	// The two banks can come from different biomes. Loose sediment crosses the
	// boundaries of the broad biome mask. Keep them alive during patch churn.
	FBiomeMegascansSurfaceTextures DefaultGrain;
	FBiomeMegascansSurfaceTextures LooseGrain;
	UPROPERTY()
	TArray<TObjectPtr<UTexture>> SurfaceScanMaps;

	/** Per-biome rock & cliff MIDs for fallback meshes (Megascans meshes preserve their native materials). */
	UPROPERTY()
	TMap<uint8, TObjectPtr<UMaterialInstanceDynamic>> BiomeRockMaterials;

	UPROPERTY()
	TMap<uint8, TObjectPtr<UMaterialInstanceDynamic>> BiomeCliffMaterials;

	/** Shared 4x4 all-zero fallback for TErosion when a planet has no active Lidar stamps. */
	UPROPERTY()
	TObjectPtr<UTexture2D> FlatErosionTexture;

	FPlanetVisualConfig VisualConfig;

	/** Layer 0 is the trees; layer 1 + k is ground-cover kind k; the last is tree trunks to bump into. */
	TArray<FLayer> Layers;
	planet::ScatterRetirements CellRetirements;
	planet::ScatterLaunches CellLaunches;

	/** The ground where the ship will stand, as a direction, while it is coming down on it. (-FeetFirst) */
	TOptional<planet::Vec3d> TouchDown;

	/** The terrain, biome registry, and placement rules, shared with the background threads. */
	TSharedPtr<FPlanetStream, ESPMode::ThreadSafe> Stream;
	TSharedPtr<const planet::TerrainModel, ESPMode::ThreadSafe> Model;
	TSharedPtr<const planet::BiomeRegistry, ESPMode::ThreadSafe> BiomeRegistry;

	planet::Vec3d TerrainCamera{0.0, 0.0, 0.0};
	// Nearest requested leaf, independent of horizon or grass progress.
	uint64 TerrainFocusKey = MAX_uint64;
	planet::Vec3d LayerCamera{0.0, 0.0, 0.0};
	FVector LayerLook = FVector::ForwardVector; // which way the eye looked when the plants were last put in order, and when that was
	double LayerAtS = 0.;
	bool bVistaFrustumActive = false;
	bool bVistaFastUpload = false;
	bool bVistaTerrainHintDirty = false;
	bool bVistaLayerHintDirty = false;
	planet::Vec3d VistaCamForward{1.0, 0.0, 0.0};
	double VistaHalfFovRad = 0.7;
	bool bHasCamera = false;
	bool bUpToDate = false;
	bool bBare = false;
	bool bHasTrees = true;
	int32 TreeCount = 0;
	int32 CoverCount = 0;
	float Tier2ErosionWeight = 1.0f;
	float Tier2DebugMask = 0.0f;
	float LastSeaOrbitBlend = -1.0f;
	double SeaSampleTime = -1.;
	planet::Vec3d SeaSampleM{};
	planet::Vec3d SeaBreeze{};
	FVector SeaPairs[6][2], SeaShare = FVector(.5); // the wave vectors now in use, and the first pair's share of each size
	int32 SeaTurning = -1;                         // the pair that is being laid anew
	bool bSeaLaid = false, bSeaSteered = false;
	void SteerSea(const FVector& Up, const FVector& Wind, double ElapsedS);
	bool bUseOrbitSea = false;
	FVector WorstMs = FVector::ZeroVector; // showing finished work, choosing terrain, choosing trees and cover
};
