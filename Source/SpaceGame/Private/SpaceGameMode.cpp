#include "SpaceGameMode.h"
#include "PlanetSizes.h"
#include "SpaceFoundPlaces.h"
#include "SpaceFootHud.h"
#include "SpaceLog.h"
#include "SpaceReview.h"
#include "SpaceShipMeter.h"
#include "SpaceSeatLevel.h"
#include "SpaceOneEye.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PBDRigidsSolver.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SpaceEyeReading.h"
#include "SpaceDaylight.h"
#include "SpaceCloudscape.h"
#include "SpaceDailyRain.h"
#include "SpaceNightAir.h"
#include "SpaceLunar.h"

#include "SpaceOptions.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "SpaceInstruments.h"
#include "SpaceDiegeticScreen.h"
#include "Engine/StaticMeshActor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SpaceBattle.h"
#include "SpaceFleet.h"
#include "SpaceSite.h"
#include "SpaceOrbitalShuttle.h"
#include "SpaceShuttle.h"
#include "SpaceMeshWatch.h"
#include "SpacePadArrival.h"
#include "SpaceQuarterWalks.h"
#include "SpaceMeridianQuarters.h"
#include "SpaceSystem.h"

#include "SpaceHUD.h"
#include "SpaceHullShine.h"

#include "Algo/AnyOf.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Rendering/SkyAtmosphereCommonData.h"
#include "Components/SkyLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "PlanetActor.h"
#include "PlanetNoise.h"
#include "PlanetPreview.h"
#include "PlanetScatter.h"
#include "PlanetUnreal.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif
#include "Components/StaticMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "SpaceCharacter.h"
#include "SpaceFlightPawn.h"
#include "SpaceProps.h"
#include "SpaceShip.h"
#include "SpaceBike.h"
#include "SpaceSky.h"
#include "Engine/Texture2D.h"
#include "Tasks/Task.h"
#include "TextureResource.h"
#include "Components/CapsuleComponent.h"
#include "UnrealClient.h"
#include "SpaceMeridianChoice.h"
#include "DynamicRHI.h"
#include "RHIStats.h"
#include "RenderTimer.h"

DEFINE_LOG_CATEGORY_STATIC(LogSpaceGame, Log, All);

namespace
{
	// A tenth of Earth's radius: big enough for a horizon a mile off, continents and proper
	// mountains, small enough to fly round in minutes.
	constexpr double PlanetRadiusM = planet::kArdenRadiusM;
	constexpr uint32 PlanetSeed = 42;

	// Earth's air is about 60 km deep. A small planet gets the same total amount of air packed
	// into a thinner shell, so the sky keeps Earth's colours (the approach used by Ephemera,
	// github.com/0xWerz/ephemera, MIT).
	constexpr double EarthAtmosphereKm = 60.0;
	constexpr double AtmosphereHeightKm = 30.0;

	// Seconds with nothing compiling before a shot is taken: time for lighting and exposure to settle.
	constexpr double SettleSeconds = 6.0;
	constexpr double GiveUpSeconds = 3600.0;

	// Sky intensities depend on the atmosphere and local weather.
	constexpr float ExteriorSkyIntensityTemperate = 1.35f;
	constexpr float ClearSunLux = 100000.f;
	constexpr float CloudShadowFraction = .46f;
	constexpr float CloudSurfaceFraction = .77f;
	constexpr float ExteriorSkyIntensityDesert = 1.38f;
	constexpr float ExteriorSkyIntensityAirless = 0.42f;

	// The colour of the sky's light on the ground, and the gain that keeps its brightness.
	// -ShadeTint=1 is a trial, off by default: on 24 December a neutral wall in Port Meridian showed 4.5 times more
	// blue than red in clear noon shade and 1.9 in the evening. An eye used to the place sees such shade far less blue.
	// Local: the same for one place alone (-CityShadeTint), from 0 to 1.5.
	FLinearColor ExteriorSkyColour(bool bDesert, float& Gain, float Local = 0.f)
	{
		static const float Everywhere = []
		{
			float Value = 0.f;
			FParse::Value(FCommandLine::Get(), TEXT("ShadeTint="), Value);
			return FMath::Clamp(Value, 0.f, 1.5f);
		}();
		const float ShadeTint = FMath::Max(Everywhere, Local);
		const FLinearColor Sky = bDesert ? FLinearColor(1.0f, 0.94f, 0.84f) : FLinearColor(1.0f, 0.98f, 0.95f);
		const FLinearColor Tinted(Sky.R, Sky.G - 0.16f * ShadeTint, Sky.B - 0.35f * ShadeTint);
		Gain = Sky.GetLuminance() / Tinted.GetLuminance();
		return Tinted;
	}

	// Calibrated indoor exposure floor (EV100): below our calibrated interior EVs (7.8-8.4) so rooms
	// self-expose naturally without clamping shadows or blowing out sconces.
	constexpr double IndoorMinExposureEV = 6.2;

	// The minimum affects Lumen, forward translucent surfaces and directional
	// height fog. Keep the actual sun direction, cloud shadows, intensity and
	// per-pixel atmosphere untouched. The trace reads the native CPU model
	// without accessing render-thread proxies, even when the switch is off.
	void UpdateGroundSun(USkyAtmosphereComponent& Air, UDirectionalLightComponent& Light,
		const APlanetActor& Body, const FVector& Up, double AltM, bool bInScope,
		bool bEnable, bool bTrace, TOptional<float>& Inherited)
	{
		const bool bAir = Body.Visual().Atmo.bHasAtmosphere && Air.IsVisible() && Light.IsUsedAsAtmosphereSunLight();
		const bool bOverride = Air.IsAtmosphereLightDirectionOverriden(Light.GetAtmosphereSunLightIndex());
		const bool bEligible = bInScope && bAir && Light.bPerPixelAtmosphereTransmittance && !bOverride;
		const FVector ToSun = bOverride ? Air.GetOverridenAtmosphereLightDirection(Light.GetAtmosphereSunLightIndex())
			: -Light.GetDirection();
		const double Pole = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(ToSun.Z, -1., 1.)));
		const double Local = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(ToSun.Dot(Up), -1., 1.)));
		const float Current = Air.TransmittanceMinLightElevationAngle;
		const float Base = Inherited.Get(Current);
		const float Requested = SpaceDaylight::GroundSunMinimum(Base, Current, bEligible, Pole, Local, AltM);
		if (bEnable && Requested != Current)
		{
			Air.SetTransmittanceMinLightElevationAngle(Requested);
			if (Air.TransmittanceMinLightElevationAngle == Base) { Inherited.Reset(); }
			else { Inherited = Base; }
		}
		if (bTrace && (GFrameCounter % 30) == 0)
		{
			FAtmosphereSetup Model(Air);
			// Below -13 degrees, a polar ray can integrate deep inside
			// the planet. Treat it as occulted rather than overflowing exp.
			const auto At = [&](double Elevation)
			{
				if (!bAir) { return FLinearColor::White; }
				if (Elevation < -13.) { return FLinearColor::Black; }
				const double A = FMath::DegreesToRadians(Elevation);
				return Model.GetTransmittanceAtGroundLevel(FVector(FMath::Cos(A), 0., FMath::Sin(A)));
			};
			const float Floor = Air.TransmittanceMinLightElevationAngle;
			Model.TransmittanceMinLightElevationAngle = -90.f;
			const FLinearColor PoleT = At(Pole);
			const FLinearColor LocalT = At(Local);
			const FLinearColor AppliedT = At(FMath::Max(Pole, double(Floor)));
			UE_LOG(LogSpaceGame, Display, TEXT("[ground-sun] body=%d alt_m=%.1f air=%d pixel=%d eligible=%d enabled=%d pole=%.3f local=%.3f target=%.3f floor=%.3f used=%.3f pole_rgb=%.4f,%.4f,%.4f local_rgb=%.4f,%.4f,%.4f used_rgb=%.4f,%.4f,%.4f lux=%.0f"),
				Body.SystemPlace, AltM, bAir, int32(Light.bPerPixelAtmosphereTransmittance), bEligible, bEnable,
				Pole, Local, FMath::Max(Pole, double(Requested)), Floor, FMath::Max(Pole, double(Floor)),
				PoleT.R, PoleT.G, PoleT.B, LocalT.R, LocalT.G, LocalT.B, AppliedT.R, AppliedT.G, AppliedT.B,
				Light.Intensity);
		}
	}

	// Smooth physical outdoor EV100 floor tied to solar elevation above the local planet horizon:
	//   Night (< -2 deg):         2.2 .. 4.0  (starlight & street lamps stay readable)
	//   Dusk / twilight (-2..8):  4.0 .. 8.5  (4.5..8.5 across 0..8 deg; wet-street neon pops like Cycles)
	//   Golden hour (8..20):      8.5 .. 11.5 (9.5..11.5 across 10..20 deg; warm low sun + rich shade)
	//   Bright midday (>= 20):   11.5 .. 12.6 (sunlit ground stays crisp, never clipped to white)
	double ComputeOutdoorMinExposureEV(const double SunElevDeg)
	{
		// -NightEV=3.2: the eye opens a stop less in the depth of night, where open land in moonlight looks like day. (2.2: as before.)
		static const double Night = []() { float V = 2.2f; FParse::Value(FCommandLine::Get(), TEXT("NightEV="), V); return static_cast<double>(FMath::Clamp(V, 1.f, 4.f)); }();
		if (SunElevDeg <= -12.0)
		{
			return Night;
		}
		if (SunElevDeg < -2.0)
		{
			return FMath::Lerp(Night, 4.0, (SunElevDeg + 12.0) / 10.0);
		}
		if (SunElevDeg < 0.0)
		{
			return FMath::Lerp(4.0, 4.5, (SunElevDeg + 2.0) / 2.0);
		}
		if (SunElevDeg < 8.0)
		{
			return FMath::Lerp(4.5, 8.5, SunElevDeg / 8.0);
		}
		if (SunElevDeg < 10.0)
		{
			return FMath::Lerp(8.5, 9.5, (SunElevDeg - 8.0) / 2.0);
		}
		if (SunElevDeg < 20.0)
		{
			return FMath::Lerp(9.5, 11.5, (SunElevDeg - 10.0) / 10.0);
		}
		return FMath::Lerp(11.5, 12.6, FMath::Clamp((SunElevDeg - 20.0) / 30.0, 0.0, 1.0));
	}

	bool IsEyeInsideStreamedCityInterior(const ASpaceSite* Site, const FVector& EyeWorldCm)
	{
		if (!Site || !Site->HasCityInteriorManifest() || Site->ActiveStreamedBuildingCount() <= 0)
		{
			return false;
		}
		const FSpaceCityInteriorManifest& Manifest = Site->CityInteriors();
		const FVector EyeLocalCm = Site->GetActorTransform().InverseTransformPositionNoScale(EyeWorldCm);
		const FVector EyeSiteM = ASpaceSite::SiteMetersFromLocalCm(EyeLocalCm, Site->IsModularV2());
		for (const int32 BldgIdx : Site->CityInteriorStreamerState().ActiveIndices())
		{
			if (!Manifest.Buildings.IsValidIndex(BldgIdx))
			{
				continue;
			}
			const FSpaceCityBuildingInterior& Bldg = Manifest.Buildings[BldgIdx];
			const double HalfX = Bldg.FootprintM.X > 1.0 ? Bldg.FootprintM.X * 0.5 : 10.0;
			const double HalfY = Bldg.FootprintM.Y > 1.0 ? Bldg.FootprintM.Y * 0.5 : 10.0;
			const double HeightM = Bldg.FootprintM.Z > 1.0 ? Bldg.FootprintM.Z : static_cast<double>(FMath::Max(1, Bldg.FloorCount)) * 4.2;
			const double Rad = FMath::DegreesToRadians(-Bldg.YawDeg);
			const double CosA = FMath::Cos(Rad);
			const double SinA = FMath::Sin(Rad);
			const double Dx = EyeSiteM.X - Bldg.WorldCenterM.X;
			const double Dy = EyeSiteM.Y - Bldg.WorldCenterM.Y;
			const double LocalX = Dx * CosA - Dy * SinA;
			const double LocalY = Dx * SinA + Dy * CosA;
			if (FMath::Abs(LocalX) <= HalfX && FMath::Abs(LocalY) <= HalfY
				&& EyeSiteM.Z >= Bldg.WorldCenterM.Z - 1.5
				&& EyeSiteM.Z <= Bldg.WorldCenterM.Z + HeightM)
			{
				return true;
			}
		}
		return false;
	}
}

ASpaceGameMode::ASpaceGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	DefaultPawnClass = nullptr;
	HUDClass = ASpaceHUD::StaticClass();
}

namespace
{
	// Only during initial world construction, before the first physics tick.
	// A completed spatial structure consumes edits strictly older than its
	// sync timestamp. The second zero-delta flush advances that boundary.
	void PublishSiteBodies(UWorld& World, const bool bAtCity)
	{
		int32 Mode = 0;
		if (!FParse::Value(FCommandLine::Get(), TEXT("SiteCollisionBoot="), Mode)
			|| (Mode != 1 && Mode != 2) || (bAtCity && Mode != 2)
			|| World.WorldType != EWorldType::Game || World.bInTick || World.GetNetMode() != NM_Standalone)
		{
			return;
		}
		FPhysScene* const Scene = World.GetPhysicsScene();
		auto* const Solver = Scene ? Scene->GetSolver() : nullptr;
		if (!Solver || !Solver->IsPendingTasksComplete() || Solver->IsUsingAsyncResults()
			|| !Solver->GetEvolution() || Solver->GetEvolution()->IsResimming())
		{
			return;
		}
		TRACE_CPUPROFILER_EVENT_SCOPE(SpaceGame_PublishSiteBodies);
		const int32 Submitted = Solver->GetMarshallingManager().GetExternalTimestamp_External();
		const auto Published = [Scene]()
		{
			auto* const Structure = Scene->GetSpacialAcceleration();
			return Structure ? Structure->GetSyncTimestamp() : INDEX_NONE;
		};
		const double Start = FPlatformTime::Seconds();
		Scene->Flush();
		const double Registered = FPlatformTime::Seconds();
		const int32 FirstStamp = Published();
		if (FirstStamp <= Submitted)
		{
			Scene->Flush();
		}
		const double Pushed = FPlatformTime::Seconds();
		// FChaosScene::Flush advances only three build slices. Complete the
		// same scene's pending spatial work without stepping simulation again.
		// The stock scene retains ownership of all not-yet-consumed edits.
		int32 Passes = 0;
		while (Published() <= Submitted && Passes < 128
			&& Solver->IsPendingTasksComplete() && FPlatformTime::Seconds() - Pushed < 4.)
		{
			Solver->GetEvolution()->FlushSpatialAcceleration();
			Scene->CopySolverAccelerationStructure();
			++Passes;
		}
		const int32 Ready = Published();
		UE_LOG(LogSpaceGame, Display, TEXT("[site-physics] phase=%s submitted=%d first=%d published=%d complete=%d passes=%d register_ms=%.2f advance_ms=%.2f publish_ms=%.2f"),
			bAtCity ? TEXT("meridian") : TEXT("places"), Submitted, FirstStamp, Ready, int32(Ready > Submitted), Passes,
			(Registered-Start)*1000., (Pushed-Registered)*1000., (FPlatformTime::Seconds()-Pushed)*1000.);
	}
}

void ASpaceGameMode::StartPlay()
{
	Super::StartPlay();

	UWorld* World = GetWorld();
	// (Every check and picture run is unattended; a game someone is playing is not.)
	const bool bTestAir = FParse::Param(FCommandLine::Get(), TEXT("RaiderAirTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderPadTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderCourseTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderCabinTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderDeckTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderFitterTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderGlassTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderTouchdownTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderSeatTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderTerrainTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderCourierTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderEntryTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderTransitTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderFieldTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderPortraitTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("RaiderHelmTest"));
	bScripted = bTestAir || FParse::Param(FCommandLine::Get(), TEXT("Unattended")) || FParse::Param(FCommandLine::Get(), TEXT("AutoQA"));
	if (FParse::Param(FCommandLine::Get(), TEXT("AutoQA")))
	{
		InitAutoQAObserver();
	}
	bShakedowns = !bScripted; // (raiders hailing her would change what the checks of fights see; the one about it turns them on)
	bInspections = !bScripted;
	bHunters = !bScripted;
	// The engine deletes actors that fall far below Z = 0. On a round planet that is just the far side.
	World->GetWorldSettings()->bEnableWorldBoundsChecks = false;

	Planet = World->SpawnActor<APlanetActor>();
	Planet->Configure(PlanetRadiusM, PlanetSeed);

	if (!SpaceFoundPlaces::Find(TEXT("arden/start"), Planet->Terrain(), SiteDir))
	{
		SiteDir = planet::findScenicSite(Planet->Terrain());
		SpaceFoundPlaces::Note(TEXT("arden/start"), Planet->Terrain(), SiteDir);
	}

	SpawnSky();
	// The star system: where everything is. The sky draws its bodies; ships steer by it.
	System.Build(SunPlanetM, SiteDir, Planet->Terrain().radiusM(), PlanetSeed);
	// All non-home landable worlds (Pale, Cinder, Hale, Kharis, Vesper, Pelagos): spawned dynamically from System.Bodies().
	if (!FParse::Param(FCommandLine::Get(), TEXT("NoMoon")))
	{
		FSpaceSystem::SyncLandableWorlds(World, System, LandableWorlds);
		MoonPlanet = LandableWorlds.FindRef(FSpaceSystem::Moon);
		CinderPlanet = LandableWorlds.FindRef(FSpaceSystem::Cinder);
		HalePlanet = LandableWorlds.FindRef(FSpaceSystem::Hale);
	}
	SpaceShips::LoadBuilt();
	SetUpPlaces();
	// The country between the sites comes last, so that no place moves and no ground under one does.
	if (Planet) { Planet->LayNature(TEXT("arden")); }
	if (APlanetActor* Kharis = LandableWorlds.FindRef(FSpaceSystem::Kharis)) { Kharis->LayNature(TEXT("kharis")); }
	if (City && City->SiteName() == TEXT("meridian_next_v2")) { PublishSiteBodies(*World, false); }
	SetUpBooks();
	// (-PlanetLoadTest: a kept game is written first, then everything goes on as when someone plays.)
	bLoadTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetLoadTest"));
	if (bLoadTest)
	{
		WriteTestSave();
	}
	const bool bLoaded = LoadGame();
	PopulatePlaces();
	if (Sky)
	{
		Sky->SetBodies(System);
	}
	StartPlanetMap();

	Camera = World->SpawnActor<ACameraActor>();
	Camera->GetCameraComponent()->SetConstraintAspectRatio(false);
	Camera->GetCameraComponent()->SetFieldOfView(60.f);

	FString ShotList;
	if (FParse::Value(FCommandLine::Get(), TEXT("-PlanetShots="), ShotList, false))
	{
		bExitWhenDone = true;
		FParse::Value(FCommandLine::Get(), TEXT("-PlanetShotDir="), ShotDir, false);
		if (ShotDir.IsEmpty())
		{
			ShotDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Shots"));
		}
		TArray<FString> Entries;
		ShotList.ParseIntoArray(Entries, TEXT(";"));
		for (const FString& Entry : Entries)
		{
			TArray<FString> Parts;
			Entry.ParseIntoArray(Parts, TEXT(":"));
			static const TCHAR* Places[] = {TEXT("coast"), TEXT("river"), TEXT("mountain"), TEXT("arid"), TEXT("alpine")};
			const bool bPlaceKnown = Parts.Num() == 5 && Algo::AnyOf(Places, [&Parts](const TCHAR* Place) { return Parts[4] == Place; });
			if (Parts.Num() != 4 && !bPlaceKnown)
			{
				UE_LOG(LogSpaceGame, Error, TEXT("[shots] bad entry '%s': expected name:altitude:pitch:heading[:coast|river|mountain|alpine|arid]"), *Entry);
				continue;
			}
			FShot Shot;
			Shot.Name = Parts[0];
			Shot.AltitudeM = FCString::Atod(*Parts[1]);
			Shot.PitchDeg = FCString::Atod(*Parts[2]);
			Shot.HeadingDeg = FCString::Atod(*Parts[3]);
			Shot.bCoast = Parts.Num() == 5 && Parts[4] == TEXT("coast");
			Shot.bRiver = Parts.Num() == 5 && Parts[4] == TEXT("river");
			Shot.Country = Parts.Num() == 5 && (Parts[4] == TEXT("mountain") || Parts[4] == TEXT("arid") || Parts[4] == TEXT("alpine")) ? Parts[4] : FString();
			Shots.Add(Shot);
		}
	}
	if (Shots.IsEmpty() && FParse::Value(FCommandLine::Get(), TEXT("-PlanetDescent="), DescentSeconds) && DescentSeconds > 0.0)
	{
		Phase = EShotPhase::Finished;
		FParse::Value(FCommandLine::Get(), TEXT("-PlanetShotDir="), ShotDir, false);
		if (ShotDir.IsEmpty())
		{
			ShotDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Shots"));
		}
		IFileManager::Get().MakeDirectory(*ShotDir, true);
		const planet::Vec3d Pole = FMath::Abs(SiteDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
		const planet::Vec3d North = planet::cross(SiteDir, planet::normalized(planet::cross(Pole, SiteDir)));
		DescentTarget = FindClearing(SiteDir, North);
		if (APlayerController* Player = World->GetFirstPlayerController())
		{
			Player->SetViewTarget(Camera);
		}
		TickDescent(0.f);
	}
	else if (Shots.IsEmpty() && FParse::Value(FCommandLine::Get(), TEXT("-PlanetWalk="), WalkSeconds) && WalkSeconds > 0.0)
	{
		Phase = EShotPhase::Finished;
		FParse::Value(FCommandLine::Get(), TEXT("-PlanetShotDir="), ShotDir, false);
		if (ShotDir.IsEmpty())
		{
			ShotDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Shots"));
		}
		IFileManager::Get().MakeDirectory(*ShotDir, true);
		const planet::Vec3d Pole = FMath::Abs(SiteDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
		const planet::Vec3d North = planet::cross(SiteDir, planet::normalized(planet::cross(Pole, SiteDir)));
		const planet::Vec3d Start = FindClearing(SiteDir, North);
		StartWalking(Start, planet::normalized(North - Start * planet::dot(North, Start)));
		Walker->Script = ASpaceCharacter::FCommands();
	}
	else if (Shots.IsEmpty() && bTestAir)
	{
		BeginRaiderAirTest();
	}
	else if (Shots.IsEmpty() && (FParse::Param(FCommandLine::Get(), TEXT("PlanetTradeTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetFightTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetSystemsTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetCityTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetPeopleTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetCarrierTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetMoonTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetWingTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetAnchorageTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetTychoTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetEscortTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetGearTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetGalaxyTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetSiegeTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetPortTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetFleetTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetFleetWorldTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetSkirmishTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetBoardersTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetLookTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetVistaTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetKitTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetArdenShowcase")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetV6FleetShowcase")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetWorldLifeShowcase")) || FParse::Param(FCommandLine::Get(), TEXT("WorldLifeShowcase")) || FParse::Param(FCommandLine::Get(), TEXT("NpcAlignmentShowcase")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetWeatheringParityShowcase")) || FParse::Param(FCommandLine::Get(), TEXT("WeatheringParityShowcase")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetMetaHumanShowcase")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetCitadelTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlaytestVerify")) || FParse::Param(FCommandLine::Get(), TEXT("AutoQA"))))
	{
		bTradeTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetTradeTest"));
		bSystemsTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetSystemsTest"));
		bCityTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetCityTest"));
		bPeopleTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetPeopleTest"));
		bCarrierTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetCarrierTest"));
		bMoonTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetMoonTest"));
		bWingTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetWingTest"));
		bAnchorageTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetAnchorageTest"));
		bTychoTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetTychoTest"));
		bEscortTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetEscortTest"));
		bGearTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetGearTest"));
		bSiegeTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetSiegeTest"));
		bPortTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetPortTest"));
		bFleetTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetFleetTest"));
		bFleetWorldTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetFleetWorldTest"));
		bSkirmishTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetSkirmishTest"));
		bBoardersTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetBoardersTest"));
		bLookTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetLookTest"));
		bVistaTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetVistaTest"));
		bKitTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetKitTest"));
		bArdenShowcase = FParse::Param(FCommandLine::Get(), TEXT("PlanetArdenShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetNpcLivingShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetCombatShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetShipSystemsShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetSpaceOpsShowcase"));
		bV6FleetShowcase = FParse::Param(FCommandLine::Get(), TEXT("PlanetV6FleetShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetWorldLifeShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("WorldLifeShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("NpcAlignmentShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetWeatheringParityShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("WeatheringParityShowcase"));
		bMetaHumanShowcase = FParse::Param(FCommandLine::Get(), TEXT("PlanetMetaHumanShowcase"));
		bCitadelTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetCitadelTest"));
		bPlaytestVerify = FParse::Param(FCommandLine::Get(), TEXT("PlaytestVerify"));
		bAutoQA = FParse::Param(FCommandLine::Get(), TEXT("AutoQA"));
		bNoSkirmish = FParse::Param(FCommandLine::Get(), TEXT("NoSkirmish")) || bAutoQA;
		bGalaxyTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetGalaxyTest"));
		bFightTest = !bTradeTest && !bSystemsTest && !bCityTest && !bPeopleTest && !bCarrierTest && !bMoonTest && !bWingTest && !bAnchorageTest && !bTychoTest && !bEscortTest && !bGearTest && !bGalaxyTest && !bSiegeTest && !bPortTest && !bFleetTest && !bFleetWorldTest && !bSkirmishTest && !bBoardersTest && !bLookTest && !bVistaTest && !bKitTest && !bArdenShowcase && !bV6FleetShowcase && !bMetaHumanShowcase && !bCitadelTest && !bPlaytestVerify && !bAutoQA;
		if (bArdenShowcase || bV6FleetShowcase || bMetaHumanShowcase || bPlaytestVerify || bAutoQA)
		{
			bLogPerformance = true;
		}
		Phase = EShotPhase::Finished;
		if (bAutoQA)
		{
			FParse::Value(FCommandLine::Get(), TEXT("-AutoQAShotDir="), ShotDir, false);
		}
		if (ShotDir.IsEmpty())
		{
			FParse::Value(FCommandLine::Get(), TEXT("-PlaytestShotDir="), ShotDir, false);
		}
		if (ShotDir.IsEmpty())
		{
			FParse::Value(FCommandLine::Get(), TEXT("-PlanetShotDir="), ShotDir, false);
		}
		if (ShotDir.IsEmpty())
		{
			ShotDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / (bAutoQA ? TEXT("AutoQA") : (bPlaytestVerify ? TEXT("PlaytestVerify") : TEXT("Shots"))));
		}
		IFileManager::Get().MakeDirectory(*ShotDir, true);
		ASpaceSite* Arrival = bAutoQA ? RequestedPort() : nullptr;
		if (!StartAt(Arrival ? Arrival : Outpost.Get(), true))
		{
			UE_LOG(LogSpaceGame, Display, TEXT("[%s] there is no outpost to start at: FAILED"), bTradeTest ? TEXT("trade") : TEXT("fight"));
			UE_LOG(LogSpaceGame, Display, TEXT("[%s] done"), bTradeTest ? TEXT("trade") : TEXT("fight"));
			FPlatformMisc::RequestExitWithStatus(true, 1);
			return;
		}
		Walker->Script = ASpaceCharacter::FCommands();
	}
	else if (Shots.IsEmpty() && FParse::Param(FCommandLine::Get(), TEXT("PlanetGroundTest")))
	{
		bGroundTest = true;
		Phase = EShotPhase::Finished;
		FParse::Value(FCommandLine::Get(), TEXT("-PlanetShotDir="), ShotDir, false);
		if (ShotDir.IsEmpty())
		{
			ShotDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Shots"));
		}
		IFileManager::Get().MakeDirectory(*ShotDir, true);
		if (!StartAt(Outpost, true))
		{
			UE_LOG(LogSpaceGame, Display, TEXT("[ground] there is no outpost to start at: FAILED"));
			UE_LOG(LogSpaceGame, Display, TEXT("[ground] done"));
			FPlatformMisc::RequestExitWithStatus(true, 1);
			return;
		}
		Walker->Script = ASpaceCharacter::FCommands();
	}
	else if (Shots.IsEmpty() && FParse::Param(FCommandLine::Get(), TEXT("PlanetPlacesTest")))
	{
		bPlacesTest = true;
		Phase = EShotPhase::Finished;
		FParse::Value(FCommandLine::Get(), TEXT("-PlanetShotDir="), ShotDir, false);
		if (ShotDir.IsEmpty())
		{
			ShotDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Shots"));
		}
		IFileManager::Get().MakeDirectory(*ShotDir, true);
		if (!StartAtOutpost())
		{
			// No outpost yet: from the wild clearing, as the other tests do, and straight to the flying.
			UE_LOG(LogSpaceGame, Display, TEXT("[places] there is no outpost: starting from the clearing"));
			const planet::Vec3d Pole = FMath::Abs(SiteDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
			const planet::Vec3d North = planet::cross(SiteDir, planet::normalized(planet::cross(Pole, SiteDir)));
			SpawnShip(FindClearing(SiteDir, North, 22.0), North);
			bPropsPlaced = true;
			StartWalking(planet::normalized(PlanetUnreal::ToPlanetPosition(Ship->FromShipM(Ship->RampFootM() + Ship->Class().RampOut * 3.0))),
				planet::normalized(PlanetUnreal::ToPlanetPosition(Ship->GetActorForwardVector() * 100.0)));
			PlacesPhase = 1;
		}
		Walker->Script = ASpaceCharacter::FCommands();
	}
	else if (Shots.IsEmpty() && (FParse::Param(FCommandLine::Get(), TEXT("PlanetShipTest")) || FParse::Param(FCommandLine::Get(), TEXT("PlanetSpaceTest"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetBikeTest"))))
	{
		bSpaceTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetSpaceTest"));
		bBikeTest = FParse::Param(FCommandLine::Get(), TEXT("PlanetBikeTest"));
		bShipTest = !bSpaceTest && !bBikeTest;
		Phase = EShotPhase::Finished;
		FParse::Value(FCommandLine::Get(), TEXT("-PlanetShotDir="), ShotDir, false);
		if (ShotDir.IsEmpty())
		{
			ShotDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Shots"));
		}
		IFileManager::Get().MakeDirectory(*ShotDir, true);
		const planet::Vec3d Pole = FMath::Abs(SiteDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
		const planet::Vec3d North = planet::cross(SiteDir, planet::normalized(planet::cross(Pole, SiteDir)));
		const planet::Vec3d Pad = FindClearing(SiteDir, North, 22.0);
		SpawnShip(Pad, North);
		bPropsPlaced = true; // no crates in the way
		// The player starts on the ground three metres behind the foot of the ramp, facing the
		// ship; or, for the bike test, beside the bike.
		const planet::Vec3d Behind = planet::normalized(PlanetUnreal::ToPlanetPosition(Ship->FromShipM(
			bBikeTest ? FVector(-13.0, -5.9, -1.5) : Ship->RampFootM() + Ship->Class().RampOut * 3.0)));
		StartWalking(Behind, planet::normalized(PlanetUnreal::ToPlanetPosition(Ship->GetActorForwardVector() * 100.0)));
		Walker->Script = ASpaceCharacter::FCommands();
	}
	else if (Shots.IsEmpty())
	{
		// Nobody asked for screenshots: hand the player a camera, 150 m above the site, facing north.
		Phase = EShotPhase::Finished;
		const planet::Vec3d Pole = FMath::Abs(SiteDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
		const planet::Vec3d North = planet::cross(SiteDir, planet::normalized(planet::cross(Pole, SiteDir)));
		const planet::TerrainModel& Terrain = Planet->Terrain();
		ViewPlanetM = SiteDir * (Terrain.radiusM() + FMath::Max(Terrain.heightAt(SiteDir), 0.0) + 150.0);
		Flyer = World->SpawnActor<ASpaceFlightPawn>();
		Flyer->Place(Planet, ViewPlanetM, North);
		if (APlayerController* Player = World->GetFirstPlayerController())
		{
			Player->Possess(Flyer);
			Player->SetInputMode(FInputModeGameOnly());
			Player->bShowMouseCursor = false;
		}
		// The game starts where it was last kept, the ship on that port's pad (on foot beside
		// it at the outpost, in the pilot's seat at a station); a new game starts at the outpost.
		// Where nothing has been built, in the air over the site with a ship on open ground.
		// (Kept in another system: aboard at the outpost for now, and taken there, ship and all, once the galaxy is up.)
		const bool bKeptAway = bLoaded && SavedStar >= 0 && SavedPlace >= 100;
		ASpaceSite* Kept = bLoaded && !bKeptAway ? SiteOf(SavedPlace) : bKeptAway ? Outpost.Get() : nullptr;
		ASpaceSite* Arrival = bLoaded ? nullptr : RequestedPort();
		if (!(Kept && StartAt(Kept, Kept == Outpost && !bKeptAway))
			&& !(Arrival && StartAt(Arrival, true)) && !StartAt(Outpost, true))
		{
			SpawnShip(FindClearing(SiteDir, North, 22.0), North);
		}
		if (bLoaded && Ship)
		{
			if (SavedMachinery.IsValid())
			{
				// (Whatever class of ship was being flown when the game was kept.)
				FString KeptClass;
				if (SavedMachinery->TryGetStringField(TEXT("class"), KeptClass) && KeptClass != Ship->Class().Id && SpaceShips::Has(KeptClass))
				{
					Ship->SetClass(KeptClass);
				}
				Ship->Machinery().Load(SavedMachinery);
			}
			Ship->Restore(SavedFuel, SavedHull);
			// (Parked, her gear is down; her ramp as it was left.)
			Ship->SnapParts(1.0, bSavedRampShut ? 0.0 : 1.0);
			Ship->bAutoGear = bSavedAutoGear;
		}
		SpaceMeshWatch::HoldArrival(*World); // -ArrivalHold: dark until the near meshes and the ground underfoot are there, 10 s at most
	}
	// Start terrain generation before the renderer's first frame. A fresh
	// profile can spend several seconds in that frame loading other assets.
	const auto InitialEye = Ship && Ship->HasPilot() ? Ship->EyePositionM() : ViewPlanetM;
	const FVector InitialCm = PlanetUnreal::Position(InitialEye);
	if (APlanetActor* InitialBody = BodyAt(InitialCm))
	{
		InitialBody->PrimeTerrain(InitialBody->ToPlanetM(InitialCm));
	}
	// Enable [perf] FPS / game / render / gpu telemetry AFTER all command-line modes are parsed.
	bLogPerformance = FParse::Param(FCommandLine::Get(), TEXT("PlanetPerf")) || WalkSeconds > 0.0 || bShipTest || bVistaTest || bPlaytestVerify || bAutoQA || RaiderAirRun.IsValid();
	// Immediately distance-cull off-world & far sites on frame 0 so distant megacities (Port Meridian,
	// Mos Karran, Frostveil, Obsidian Forge) don't submit 115k+ off-world instances and 2,500+ lights.
	UpdateSiteVisibility(PlanetUnreal::Position(ViewPlanetM), true);
	StartSeconds = FPlatformTime::Seconds();
}

void ASpaceGameMode::SpawnSky()
{
	UWorld* World = GetWorld();

	// Local compass at the site, in planet axes. The rotation axis is +Z.
	const planet::Vec3d Up = SiteDir;
	const planet::Vec3d Pole = FMath::Abs(Up.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
	const planet::Vec3d East = planet::normalized(planet::cross(Pole, Up));
	const planet::Vec3d North = planet::cross(Up, East);
	const planet::Vec3d ToSun = planet::normalized(East * 0.55 + North * 0.25 + Up * 0.60);

	Sun = World->SpawnActor<ADirectionalLight>();
	UDirectionalLightComponent* SunLight = CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent());
	SunLight->SetMobility(EComponentMobility::Movable);
	SunLight->SetIntensity(ClearSunLux); // lux: real sunlight
	SunLight->SetLightColor(FLinearColor(1.f, 0.95f, 0.87f));
	SunLight->SetAtmosphereSunLight(true);
	// How much the air dims the sun is worked out for each point lit, not once for the whole
	// world: on a round planet the one place the engine would otherwise measure it from can be
	// in the night while the player stands in the day.
	SunLight->bPerPixelAtmosphereTransmittance = true;
	SunLight->SetDynamicShadowDistanceMovableLight(180000.f); // 1.8 km crisp CSM (2x sharper near shadows, far less shadow-pass cost)
	SunLight->SetDynamicShadowCascades(3);
	SunLight->SetCascadeDistributionExponent(3.0f);
	SunLight->SetCastShadows(true);
	// A light shines along its forward axis, away from the sun.
	// The sun itself stands far off in this direction (see ASpaceSky); the light is aimed from
	// it every frame, and the engine's own flat sun disc is switched off in favour of it.
	SunPlanetM = ToSun * ASpaceSky::SunDistanceM;
	Sun->SetActorRotation(PlanetUnreal::Direction(-ToSun).Rotation());
	SunLight->AtmosphereSunDiskColorScale = FLinearColor::Black;
	Sky = World->SpawnActor<ASpaceSky>();
	Sky->Build();
	// Clouds cast soft atmospheric sun-dapple on the ground rather than pitch-black ink spots, and never band the sky.
	SunLight->bCastCloudShadows = true;
	SunLight->CloudShadowStrength = CloudShadowFraction;
	SunLight->CloudShadowOnSurfaceStrength = CloudSurfaceFraction;
	// The map of cloud shadows is worked out afresh every frame: keep it light and soft so it
	// enhances terrain depth without spiking frame time.
	SunLight->CloudShadowExtent = 45.f; // km around the camera
	SunLight->CloudShadowMapResolutionScale = 0.35f;
	SunLight->CloudShadowRaySampleCountScale = 0.20f;
	SunLight->CloudShadowOnAtmosphereStrength = 0.f;
	if (SpaceCloudscape::On())
	{
		// Clouds with an edge throw shadows with one.
		SunLight->CloudShadowExtent = 32.f;
		// 1024 across: some sixty metres to a texel near the ground, and 6 ms instead of the 19 of twice as many. (Never by the engine's own way to
		// carry shadows over from picture to picture, TemporalFiltering: a new view clears that store while the last one may still be drawn from it.)
		SunLight->CloudShadowMapResolutionScale = FParse::Param(FCommandLine::Get(), TEXT("PriorCloudShadow")) ? 4.f : 2.f;
		SunLight->CloudShadowRaySampleCountScale = 1.f;
		SunLight->CloudShadowOnSurfaceStrength = 1.f;
		SunLight->CloudShadowOnAtmosphereStrength = SpaceCloudscape::Beams();
	}

	Fill = World->SpawnActor<ADirectionalLight>();
	UDirectionalLightComponent* FillLight = CastChecked<UDirectionalLightComponent>(Fill->GetLightComponent());
	FillLight->SetMobility(EComponentMobility::Movable);
	FillLight->SetIntensity(0.f);
	FillLight->SetLightColor(FLinearColor(0.62f, 0.76f, 1.f));
	FillLight->SetCastShadows(false);
	FillLight->SetAtmosphereSunLight(false);
	FillLight->bAffectsWorld = true;

	Atmosphere = World->SpawnActor<ASkyAtmosphere>();
	FitAtmosphere(PlanetRadiusM);

	// Ground-hugging valley mist & warm directional aerial scattering; dynamically modulated for
	// spherical-planet altitude and faded cleanly to 0 in space and on airless worlds.
	ValleyFog = World->SpawnActor<AExponentialHeightFog>();
	if (ValleyFog)
	{
		if (UExponentialHeightFogComponent* FogComp = ValleyFog->GetComponent())
		{
			FogComp->SetMobility(EComponentMobility::Movable);
			FogComp->SetFogDensity(0.0f);
			FogComp->SetFogHeightFalloff(0.0f);
			FogComp->SetFogMaxOpacity(0.0f);
			FogComp->SetStartDistance(14000.f);
			FogComp->SetFogCutoffDistance(12000000.f);
			FogComp->SetVolumetricFog(false);
			FogComp->bOverrideLightColorsWithFogInscatteringColors = false;
			FogComp->bVisibleInRealTimeSkyCaptures = false;
			FogComp->SetDirectionalInscatteringExponent(4.0f);
		}
		ValleyFog->SetActorHiddenInGame(true);
	}

	// Cumulus between 2.5 and 4.2 km up. The engine puts the cloud layer around the atmosphere's
	// planet, so it follows the curve of the ground.
	// Scripted views start at native resolution with Unreal's Epic lighting.
	// The interactive game also loads the player's saved choices.
	if (!bScripted)
	{
		FSpaceOptions::Get().Load();
	}
	FSpaceOptions::Get().Apply();
	// (-NoClouds: a clear sky, for looking at the land.)
	UMaterialInterface* CloudMaterial = nullptr;
	if (!FParse::Param(FCommandLine::Get(), TEXT("NoClouds")))
	{
		CloudMaterial = SpaceCloudscape::Material();
		bCirculation = CloudMaterial != nullptr;
		if (!CloudMaterial && !FParse::Param(FCommandLine::Get(), TEXT("LegacyClouds")) &&
			FPackageName::DoesPackageExist(TEXT("/Game/Planet/M_Circulation")))
		{
			CloudMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_Circulation.M_Circulation"));
			bCirculation = CloudMaterial != nullptr;
		}
		if (!CloudMaterial)
		{
			CloudMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_Clouds.M_Clouds"));
		}
	}
	if (CloudMaterial)
	{
#if WITH_EDITOR
		// The cloud renderer stops the program if asked to draw with the stand-in material the
		// engine uses while shaders compile, so this one is finished before it is used.
		CloudMaterial->EnsureIsComplete();
#endif
		CloudActor = World->SpawnActor<AVolumetricCloud>();
		UVolumetricCloudComponent* Clouds = CloudActor->FindComponentByClass<UVolumetricCloudComponent>();
		CloudLook = UMaterialInstanceDynamic::Create(CloudMaterial, this);
		Clouds->SetMaterial(CloudLook ? static_cast<UMaterialInterface*>(CloudLook.Get()) : CloudMaterial);
		// Kilometres above sea level. High enough that mountain valleys lie under the cloud
		// and only the summits stand in it.
		Clouds->SetLayerBottomAltitude(2.5f);
		Clouds->SetLayerHeight(1.7f);
		Clouds->SetPlanetRadius(static_cast<float>(FMath::Max(PlanetRadiusM / 1000.0 - 0.65, 10.0)));
		Clouds->SetTracingStartMaxDistance(8400.f); // km, cover the largest detailed globe out to the limb
		Clouds->SetTracingMaxDistance(62.f);
		Clouds->SetStopTracingTransmittanceThreshold(0.025f);
		Clouds->SetbUsePerSampleAtmosphericLightTransmittance(true);
		// Keep cloud undersides bright and airy without dark ink-blot self-occlusion.
		Clouds->SetSkyLightCloudBottomOcclusion(0.22f);
		// Tuned raymarch budgets: crisp volumetric cumulus with low GPU footprint on surface and orbit.
		Clouds->SetViewSampleCountScale(0.50f);
		Clouds->SetShadowViewSampleCountScale(0.35f);
		Clouds->SetReflectionViewSampleCountScale(0.20f);
		Clouds->SetShadowReflectionViewSampleCountScale(0.20f);
	}

	SkyLight = World->SpawnActor<ASkyLight>();
	USkyLightComponent* SkyComponent = SkyLight->GetLightComponent();
	SkyComponent->SetMobility(EComponentMobility::Movable);
	// World Z isn't local up on a sphere. Occlusion is resolved in the
	// scene, without blacking out a hemisphere relative to the global axes.
	SkyComponent->bLowerHemisphereIsBlack = false;
	SkyComponent->SetRealTimeCapture(true);
	SkyComponent->SetIntensity(ExteriorSkyIntensityTemperate);
	SkyComponent->SetLightColor(FLinearColor(1.0f, 0.98f, 0.95f));

	// This volume controls camera exposure and grading. Lighting quality
	// comes from the renderer, including occlusion from walls and roofs.
	APostProcessVolume* Exposure = World->SpawnActor<APostProcessVolume>();
	ExposureVolume = Exposure;
	Exposure->bUnbound = true;
	FPostProcessSettings& Settings = Exposure->Settings;
	Settings.bOverride_AutoExposureMinBrightness = true;
	Settings.AutoExposureMinBrightness = 11.8f;
	Settings.bOverride_AutoExposureMaxBrightness = true;
	Settings.AutoExposureMaxBrightness = 15.7f;
	Settings.bOverride_AutoExposureSpeedUp = true;
	Settings.AutoExposureSpeedUp = 3.0f;
	Settings.bOverride_AutoExposureSpeedDown = true;
	Settings.AutoExposureSpeedDown = 1.8f;
	Settings.bOverride_AutoExposureLowPercent = true;
	Settings.AutoExposureLowPercent = 35.f;
	Settings.bOverride_AutoExposureHighPercent = true;
	Settings.AutoExposureHighPercent = 82.f;

	// Keep the renderer's film curve, colour balance and surface contrast.
	// A bright point source in space should not cover the entire windshield.
	if (!FParse::Param(FCommandLine::Get(), TEXT("PlainCamera")))
	{
		Settings.bOverride_BloomIntensity = true;
		Settings.BloomIntensity = 0.20f;
		Settings.bOverride_BloomThreshold = true;
		Settings.BloomThreshold = 1.35f;
		Settings.bOverride_LensFlareIntensity = true;
		Settings.LensFlareIntensity = 0.f;
		Settings.bOverride_VignetteIntensity = true;
		Settings.VignetteIntensity = 0.28f;
		// Only compress high-contrast window and cockpit views in the meter.
		Settings.bOverride_LocalExposureHighlightContrastScale = true;
		Settings.LocalExposureHighlightContrastScale = 1.f;
		Settings.bOverride_LocalExposureShadowContrastScale = true;
		Settings.LocalExposureShadowContrastScale = 1.f;
	}
}

void ASpaceGameMode::FitAtmosphere(const double RadiusM)
{
	USkyAtmosphereComponent* Air = Atmosphere->GetComponent();
	const FPlanetAtmoConfig FallbackAtmo;
	const FPlanetAtmoConfig& Atmo = Planet ? Planet->Visual().Atmo : FallbackAtmo;
	const float Pack = static_cast<float>(EarthAtmosphereKm / AtmosphereHeightKm);

	// The atmosphere is a shell around the actor, which sits at the planet's centre (the world origin).
	// Sink BottomRadius 650 m below sea level so distant coarse ocean/fjord mesh chords never dip beneath
	// the virtual planet sphere and grazing horizon rays scatter cleanly into sky haze without a black band.
	Air->TransformMode = ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;
	Air->SetBottomRadius(static_cast<float>(FMath::Max(RadiusM / 1000.0 - 0.65, 10.0)));
	Air->SetAtmosphereHeight(static_cast<float>(AtmosphereHeightKm));
	Air->SetMultiScatteringFactor(1.2f);
	// Packing all of Earth's air into the shell makes a hill 5 km away look 50 km away. The blue
	// (Rayleigh) part is kept at a bit over half strength and the white haze (Mie) at a fifth,
	// with crisp forward Mie anisotropy and aerial perspective tuned for mountain depth.
	Air->SetRayleighScattering(Atmo.RayleighTint);
	Air->SetRayleighScatteringScale(0.0331f * Pack * 0.45f * Atmo.RayleighScale);
	Air->SetRayleighExponentialDistribution(8.f / Pack);
	Air->SetMieScatteringScale(0.003996f * Pack * 0.22f * Atmo.MieScale);
	Air->SetMieAbsorptionScale(0.000444f * Pack * 0.22f * Atmo.MieScale);
	Air->SetMieExponentialDistribution(1.2f / Pack);
	Air->SetMieAnisotropy(Atmo.MieAnisotropy);
	Air->SetOtherAbsorptionScale(0.f);
	Air->SetAerialPespectiveViewDistanceScale(Atmo.AerialPerspectiveScale);
	Air->SetHeightFogContribution(1.0f);
	// The default (40% reflective) lights everything from below; real ground reflects a few percent.
	Air->SetGroundAlbedo(Atmo.GroundAlbedo.ToFColor(true));
	if (Planet) { SpaceCloudscape::FitAir(*Air, *Planet); SpaceCloudscape::Prepare(*Planet); }
	Air->MarkRenderStateDirty();
	Atmosphere->SetActorLocation(FVector::ZeroVector);
	AtmosphereBody.Reset();
}

void ASpaceGameMode::ApplyWorldEnvironment(const APlanetActor* ActiveWorld)
{
	if (!ActiveWorld || !Atmosphere)
	{
		return;
	}
	if (ActiveWorld == AtmosphereBody.Get())
	{
		return;
	}
	AtmosphereBody = ActiveWorld;
	const FPlanetVisualConfig& Vis = ActiveWorld->Visual();
	const FPlanetAtmoConfig& Atmo = Vis.Atmo;
	const FVector WorldCenterCm = ActiveWorld->GetActorLocation();
	const double RadiusM = ActiveWorld->Terrain().radiusM();

	USkyAtmosphereComponent* Air = Atmosphere->GetComponent();
	const float BottomRadiusKm = static_cast<float>(FMath::Max(RadiusM / 1000.0 - 0.65, 10.0));
	if (Atmo.bHasAtmosphere)
	{
		const float HeightKm = FMath::Max(Atmo.AtmoHeightKm, 12.f);
		const float Pack = static_cast<float>(EarthAtmosphereKm / HeightKm);
		Air->TransformMode = ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;
		// Sink BottomRadius 650 m below sea level so distant coarse ocean/fjord chords on smaller moons
		// like Vesper (R=210 km, 253 m coarse chord sagitta) NEVER dip beneath SkyAtmosphere's virtual
		// sphere and cause a solid black horizon band.
		Air->SetBottomRadius(BottomRadiusKm);
		Air->SetAtmosphereHeight(HeightKm);
		Air->SetMultiScatteringFactor(1.2f);
		Air->SetRayleighScattering(Atmo.RayleighTint);
		Air->SetRayleighScatteringScale(0.0331f * Pack * 0.45f * Atmo.RayleighScale);
		Air->SetRayleighExponentialDistribution(8.f / Pack);
		Air->SetMieScatteringScale(0.003996f * Pack * 0.22f * Atmo.MieScale);
		Air->SetMieAbsorptionScale(0.000444f * Pack * 0.22f * Atmo.MieScale);
		Air->SetMieExponentialDistribution(1.2f / Pack);
		Air->SetMieAnisotropy(Atmo.MieAnisotropy);
		Air->SetOtherAbsorptionScale(0.f);
		Air->SetAerialPespectiveViewDistanceScale(Atmo.AerialPerspectiveScale);
		Air->SetHeightFogContribution(1.0f);
		Air->SetGroundAlbedo(Atmo.GroundAlbedo.ToFColor(true));
		SpaceCloudscape::FitAir(*Air, *ActiveWorld);
		Air->SetVisibility(true);
		Atmosphere->SetActorLocation(WorldCenterCm);
		Air->MarkRenderStateDirty();
	}
	else
	{
		// Airless moon/world: hide SkyAtmosphere and zero/hide height fog immediately so no
		// previous planet's scattering or haze can bleed into sunlight or SkyLight captures.
		Air->SetVisibility(false);
		Air->MarkRenderStateDirty();
		if (ValleyFog)
		{
			if (UExponentialHeightFogComponent* FogComp = ValleyFog->GetComponent())
			{
				FogComp->SetFogDensity(0.0f);
				FogComp->SetFogMaxOpacity(0.0f);
			}
			ValleyFog->SetActorHiddenInGame(true);
		}
	}

	if (CloudActor)
	{
		UVolumetricCloudComponent* Clouds = CloudActor->FindComponentByClass<UVolumetricCloudComponent>();
		const bool bShowClouds = Atmo.bHasAtmosphere && Atmo.bHasClouds;
		CloudActor->SetActorHiddenInGame(!bShowClouds);
		if (Clouds)
		{
			Clouds->SetVisibility(bShowClouds);
			if (bShowClouds)
			{
				CloudActor->SetActorLocation(WorldCenterCm);
				const float LayerBottomKm = FMath::Clamp(Atmo.CloudAltKm * 0.55f, 2.5f, 6.0f);
				const float LayerHeightKm = bCirculation ? 4.25f : 1.7f;
				const float CloudTopKm = LayerBottomKm + LayerHeightKm;
				const float HorizonCloudKm = FMath::Sqrt(FMath::Max((BottomRadiusKm + CloudTopKm) * (BottomRadiusKm + CloudTopKm) - BottomRadiusKm * BottomRadiusKm, 100.f));
				const float SurfaceTraceMaxKm = FMath::Clamp(HorizonCloudKm * 0.85f, 34.f, 68.f);
				Clouds->SetPlanetRadius(BottomRadiusKm);
				Clouds->SetGroundAlbedo(Atmo.GroundAlbedo.ToFColor(true));
				Clouds->SetLayerBottomAltitude(LayerBottomKm);
				Clouds->SetLayerHeight(LayerHeightKm);
				// Clamp surface cloud tracing inside the planet's cloud horizon so grazing rays on
				// smaller worlds like Vesper (210 km) never march into the dark night limb!
				Clouds->SetTracingMaxDistance(bCloudsFromSpace ? 68.f : SurfaceTraceMaxKm);
				Clouds->SetStopTracingTransmittanceThreshold(bCloudsFromSpace ? 0.05f : 0.025f);
				Clouds->SetSkyLightCloudBottomOcclusion(bCloudsFromSpace ? 0.14f : 0.22f);
				Clouds->SetViewSampleCountScale(bCirculation ? (bCloudsFromSpace ? .33f : .86f) : (bCloudsFromSpace ? .18f : .50f));
				Clouds->SetShadowViewSampleCountScale(bCloudsFromSpace ? 0.10f : 0.35f);
				if (CloudLook)
				{
					const FLinearColor Centre(static_cast<float>(WorldCenterCm.X), static_cast<float>(WorldCenterCm.Y),
						static_cast<float>(WorldCenterCm.Z), 0.f);
					CloudLook->SetVectorParameterValue(TEXT("PlanetCenter"), Centre);
					CloudLook->SetVectorParameterValue(TEXT("CloudTint"), Atmo.CloudTint);
					const float Opacity = FMath::Clamp(Atmo.CloudDensity, .2f, 2.f);
					if (bCirculation)
					{
						const auto Climate = ActiveWorld->Climate();
						const planet::WeatherFrame Frame = planet::weatherFrame(Climate, 0.);
						const bool bStorm = Climate.pattern == planet::WeatherPattern::Rain || Climate.pattern == planet::WeatherPattern::Snow;
						float CloudRelief = FParse::Param(FCommandLine::Get(), TEXT("PriorClouds")) ? 0.f : 1.f;
						FParse::Value(FCommandLine::Get(), TEXT("CloudRelief="), CloudRelief);
						CloudLook->SetScalarParameterValue(TEXT("CloudRelief"), FMath::Clamp(CloudRelief,0.f,1.f));
						float ConvectiveBanks = FParse::Param(FCommandLine::Get(),TEXT("PriorBanks")) ? 0.f : 1.f;
						FParse::Value(FCommandLine::Get(), TEXT("ConvectiveBanks="), ConvectiveBanks);
						CloudLook->SetScalarParameterValue(TEXT("ConvectiveBanks"),FMath::Clamp(ConvectiveBanks,0.f,1.f));
						float Optics = FParse::Param(FCommandLine::Get(),TEXT("PriorCloudOptics")) ? 0.f : 1.f;
						FParse::Value(FCommandLine::Get(),TEXT("CloudOptics="),Optics);
						CloudLook->SetScalarParameterValue(TEXT("CloudOptics"),FMath::Clamp(Optics,0.f,1.f));
						CloudLook->SetScalarParameterValue(TEXT("CloudNight"),
							FParse::Param(FCommandLine::Get(), TEXT("PriorCloudNight")) ? 0.f : 1.f);
						CloudLook->SetScalarParameterValue(TEXT("StormOverride"), bStorm ? 1.f : 0.f);
						auto Direction = [this](FName Key, const planet::Vec3d& Unit)
						{
							CloudLook->SetVectorParameterValue(Key, FLinearColor(static_cast<float>(Unit.x),
								static_cast<float>(Unit.y),static_cast<float>(Unit.z),0.f));
						};
						Direction(TEXT("ShowerCentre"),Climate.showerCentre);
						Direction(TEXT("LowCentre"),Climate.lowCentre);
						CloudLook->SetScalarParameterValue(TEXT("WetClimate"), Climate.waterCycle ? 1.f : 0.f);
						const FVector Residual = WorldCenterCm - FVector(Centre.R, Centre.G, Centre.B);
						CloudLook->SetVectorParameterValue(TEXT("PlanetCenterLow"), FLinearColor(
							static_cast<float>(Residual.X), static_cast<float>(Residual.Y), static_cast<float>(Residual.Z), 0.f));
						CloudLook->SetVectorParameterValue(TEXT("WeatherOffset"), FLinearColor(static_cast<float>(Frame.shift.x),
							static_cast<float>(Frame.shift.y), static_cast<float>(Frame.shift.z), 0.f));
						// Constant for the duration of this planet's weather. The
						// material uses world time for advection in both the main
						// view and the asynchronous sky reflection captures.
						CloudLook->SetScalarParameterValue(TEXT("WindMps"),static_cast<float>(Climate.speedMps));
						CloudLook->SetScalarParameterValue(TEXT("PressureScale"), static_cast<float>(Frame.scale));
						CloudLook->SetScalarParameterValue(TEXT("CloudCoverage"), static_cast<float>(Frame.coverage));
						CloudLook->SetScalarParameterValue(TEXT("CloudRadiusM"), static_cast<float>(RadiusM));
						// The surface material reconstructs height from the LWC-relative sample.
						// Match the atmosphere floor, which is submerged below ocean level.
						CloudLook->SetScalarParameterValue(TEXT("LayerFloorM"), (BottomRadiusKm + LayerBottomKm) * 1000.f);
						CloudLook->SetScalarParameterValue(TEXT("CloudDensity"), .0042f * Opacity);
						UE_LOG(LogTemp, Display, TEXT("[Weather] world=%d radius=%.0fm floor=%.0fm coverage=%.3f climate=%.3f"),
							ActiveWorld->SystemPlace, RadiusM, (BottomRadiusKm + LayerBottomKm) * 1000. - RadiusM,
							CloudLook->K2_GetScalarParameterValue(TEXT("CloudCoverage")), Frame.coverage);
					}
					else
					{
						CloudLook->SetScalarParameterValue(TEXT("CloudThreshold"), FMath::Clamp(.86f - Atmo.CloudCoverage * .52f, .36f, .78f));
						CloudLook->SetScalarParameterValue(TEXT("CloudDensity"), .045f * Opacity);
					}
					SpaceCloudscape::Dress(*Clouds, *CloudLook, *ActiveWorld);
				}
			}
		}
	}

	const bool bDesertWorld = (Vis.Archetype == EPlanetArchetype::Desert);

	if (Sun)
	{
		if (UDirectionalLightComponent* SunLight = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
		{
			if (Atmo.bHasAtmosphere)
			{
				SunLight->SetAtmosphereSunLight(true);
				SunLight->SetLightColor(bDesertWorld ? FLinearColor(1.0f, 0.91f, 0.76f) : FLinearColor(1.f, 0.95f, 0.87f));
				SunLight->bCastCloudShadows = Atmo.bHasClouds && !bCloudsFromSpace;
				SunLight->CloudShadowStrength = (Atmo.bHasClouds && !bCloudsFromSpace) ? CloudShadowFraction : 0.f;
				SunLight->CloudShadowOnSurfaceStrength = SpaceCloudscape::On() ? 1.f : CloudSurfaceFraction;
			}
			else
			{
				// Vacuum sunlight: pure white with zero residual atmospheric scattering or cloud shadows.
				SunLight->SetAtmosphereSunLight(false);
				SunLight->SetLightColor(FLinearColor(1.0f, 0.995f, 0.99f));
				SunLight->bCastCloudShadows = false;
				SunLight->CloudShadowStrength = 0.0f;
			}
			SunLight->MarkRenderStateDirty();
		}
	}

	if (SkyLight)
	{
		static const bool bShowcaseOwnsEnvSky =
			FParse::Param(FCommandLine::Get(), TEXT("PlanetDiegeticScreenShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetLightingShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetNpcLivingShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetCombatShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetShipSystemsShowcase"))
			|| FParse::Param(FCommandLine::Get(), TEXT("PlanetSpaceOpsShowcase"));
		if (USkyLightComponent* SkyComp = SkyLight->GetLightComponent(); SkyComp && !bShowcaseOwnsEnvSky)
		{
			// Spherical planets: NEVER force world-space N.z < 0 to solid black/0.14 (that kills half
			// the real sky dome at mid-latitude/southern settlements); let SkyAtmosphere supply true
			// spherical sky & GroundAlbedo bounce everywhere on every world.
			SkyComp->bLowerHemisphereIsBlack = false;
			SkyComp->LowerHemisphereColor = Atmo.bHasAtmosphere
				? FLinearColor(0.18f, 0.19f, 0.20f, 1.0f)
				: FLinearColor::Black;
			if (Atmo.bHasAtmosphere)
			{
				SkyComp->SetRealTimeCapture(true);
				float Gain = 1.f;
				SkyComp->SetLightColor(ExteriorSkyColour(bDesertWorld, Gain));
				SkyComp->SetIntensity((bDesertWorld ? ExteriorSkyIntensityDesert : ExteriorSkyIntensityTemperate) * Gain);
			}
			else
			{
				// Airless moons: disable real-time capture so UE5 never time-slices or blends
				// a stale atmospheric sky cubemap from the previous world; recapture cleanly
				// against empty space with cool starlight ambient tint.
				SkyComp->SetRealTimeCapture(false);
				SkyComp->SetIntensity(ExteriorSkyIntensityAirless);
				SkyComp->SetLightColor(FLinearColor(0.84f, 0.90f, 1.0f));
			}
			// Flush render state and recapture cleanly on every world switch so Shot 1 never
			// inherits the previous planet's sky cubemap.
			SkyComp->MarkRenderStateDirty();
			SkyComp->RecaptureSky();
		}
	}
}

namespace
{
	double HarbourLights(const ASpaceSite* City, const FVector& Eye, const double Veil)
	{
		if (!City || City->SiteName() != TEXT("meridian_next_v2")) { return 0.; }
		const FVector Local = ASpaceSite::SiteMetersFromLocalCm(
			City->GetActorTransform().InverseTransformPositionNoScale(Eye), true);
		return SpaceLunar::Harbour(Local.X,Local.Y,Local.Z,Veil);
	}

	bool ArdenNight()
	{
		static const bool bEnabled = !FParse::Param(FCommandLine::Get(),TEXT("PriorArdenNight"));
		return bEnabled;
	}
}

void ASpaceGameMode::UpdateValleyFog(const APlanetActor* ActiveWorld, const FVector& ViewCmNow, const double ActiveAltM,
	const double Showers, const double SunGain)
{
	if (!ValleyFog)
	{
		return;
	}
	UExponentialHeightFogComponent* FogComp = ValleyFog->GetComponent();
	if (!FogComp)
	{
		return;
	}
	static const bool bNoFog = FParse::Param(FCommandLine::Get(), TEXT("NoFog"));
	const bool bEligible = !bNoFog && ActiveWorld && ActiveWorld->Visual().Atmo.bHasAtmosphere
		&& ActiveWorld->Visual().Atmo.FogDensity > 0.0f && ActiveAltM <= 20000.0;
	if (!bEligible)
	{
		if (!ValleyFog->IsHidden())
		{
			FogComp->SetFogDensity(0.0f);
			FogComp->SetFogMaxOpacity(0.0f);
			ValleyFog->SetActorHiddenInGame(true);
		}
		return;
	}

	const double AltAboveGroundM = FMath::Max(ActiveWorld->HeightAboveGroundM(ViewCmNow), 0.0);
	if (AltAboveGroundM > 7000.0)
	{
		if (!ValleyFog->IsHidden())
		{
			FogComp->SetFogDensity(0.0f);
			FogComp->SetFogMaxOpacity(0.0f);
			ValleyFog->SetActorHiddenInGame(true);
		}
		return;
	}

	const FPlanetAtmoConfig& Atmo = ActiveWorld->Visual().Atmo;
	// Keep valley mist very subtle and fade cleanly as we climb so distant mountains stay crisp & high-contrast.
	const double GroundFactor = 1.0 - FMath::SmoothStep(350.0, 2600.0, AltAboveGroundM);

	// Gentle valley-floor whisper when standing low (< 180 m) in a low valley.
	const planet::Vec3d GroundDir = planet::normalized(ActiveWorld->ToPlanetM(ViewCmNow));
	const double TerrainHeightM = ActiveWorld->Terrain().heightAt(GroundDir);
	const double LowCamFactor = 1.0 - FMath::SmoothStep(60.0, 180.0, AltAboveGroundM);
	const double LowValleyFactor = 1.0 - FMath::SmoothStep(180.0, 520.0, FMath::Max(TerrainHeightM, 0.0));
	const double ValleyBoost = 1.0 + 0.15 * LowCamFactor * LowValleyFactor;

	// Anchor fog at the camera's ground point so distance & precision stay exact anywhere on any sphere.
	const FVector GroundCm = ActiveWorld->GroundUnder(ViewCmNow);
	if (ValleyFog->IsHidden() || FVector::DistSquared(ValleyFog->GetActorLocation(), GroundCm) > 25000.0 * 25000.0)
	{
		ValleyFog->SetActorLocation(GroundCm);
	}
	if (ValleyFog->IsHidden())
	{
		ValleyFog->SetActorHiddenInGame(false);
	}

	// Rain mist follows the column up to its own base. The valley
	// contribution alone fades away with height above the local ground.
	const double Veil = SpaceDaylight::BelowCloud(Showers).Veil;
	// In a downpour the far shore is gone, and the haze is as dark as the cloud over it: no glow of a sun that nobody can see.
	static const bool bPriorPour = FParse::Param(FCommandLine::Get(), TEXT("PriorDownpour")) || FParse::Param(FCommandLine::Get(), TEXT("NoPourHaze"));
	const double Storm = bPriorPour || !SpaceCloudscape::On() ? 0. : SpaceDaylight::UnderStorm(Showers) * (1. - FMath::SmoothStep(700., 1500., AltAboveGroundM));
	// With SpaceCloudscape the air itself carries the haze and mist lies in the valleys; this fog then keeps to the rain.
	const double Still = SpaceCloudscape::On() ? .06 : 1.;
	const float TargetDensity = static_cast<float>(Atmo.FogDensity * .55 * Still * GroundFactor * ValleyBoost
		+ (.0032 + .013 * Showers) * Veil + .0045 * Storm * (1. + .35 * FMath::Sin(GetWorld()->GetTimeSeconds() * .31)));
	const float TargetMaxOpacity = static_cast<float>(FMath::Lerp(Atmo.FogMaxOpacity * .60 * GroundFactor, .879 + .106 * Storm, Veil));
	const bool bDesertFog = (ActiveWorld->Visual().Archetype == EPlanetArchetype::Desert);
	const float ClearDistanceM = bDesertFog ? Atmo.FogStartDistanceM : FMath::Max(Atmo.FogStartDistanceM * 1.5f, 450.0f);
	const float TargetStartCm = static_cast<float>(FMath::Lerp(static_cast<double>(ClearDistanceM), 18.,
		FMath::SmoothStep(.03, .88, Showers)) * 100.);

	if (FMath::Abs(FogComp->FogDensity - TargetDensity) > 1.0e-5f)
	{
		FogComp->SetFogDensity(TargetDensity);
	}
	if (FMath::Abs(FogComp->FogMaxOpacity - TargetMaxOpacity) > 1.0e-3f)
	{
		FogComp->SetFogMaxOpacity(TargetMaxOpacity);
	}
	FogComp->SetFogHeightFalloff(0.0f);
	FogComp->SetStartDistance(TargetStartCm);
	FogComp->SetFogCutoffDistance(12000000.f);
	const FLinearColor Mist = FMath::Lerp(Atmo.FogInscatteringColor, FLinearColor(.61f,.686f,.781f), static_cast<float>(Veil));
	// Only the fixed colours need the local light factor. The captured
	// atmospheric contribution is already lit, and mist still obscures
	// distant lamps by the same amount irrespective of the hour.
	const FLinearColor MistTint = FMath::Lerp(FLinearColor(.009f,.019f,.036f), FLinearColor::White,
		static_cast<float>(SpaceDaylight::MistLight(SunGain)));
	FLinearColor Inscatter = Mist * MistTint;
	if (ArdenNight() && City && ActiveWorld == Planet.Get() && IsHomeSystem() && ActiveAltM < 2100. && SunGain < .01)
	{
		const double Dark = 1.-SpaceLunar::Ramp(SpaceDaylight::MistLight(SunGain),.018,.21);
		const float Scatter = static_cast<float>(Dark * SpaceLunar::HarbourMist * HarbourLights(City,ViewCmNow,Veil));
		Inscatter += FLinearColor(.51f,.59f,1.f,0.f)*Scatter;
	}
	FogComp->SetFogInscatteringColor(Inscatter);
	FogComp->SetSkyAtmosphereAmbientContributionColorScale(Mist * static_cast<float>(1. - .52 * Storm));
	FogComp->SetDirectionalInscatteringColor(FMath::Lerp(Atmo.FogDirectionalInscatteringColor,
		FLinearColor(.16f,.177f,.202f), static_cast<float>(Veil)) * MistTint * static_cast<float>(1. - .96 * Storm));
	FogComp->SetDirectionalInscatteringExponent(4.0f);
	FogComp->SetDirectionalInscatteringStartDistance(TargetStartCm);
}

planet::Vec3d ASpaceGameMode::FindClearing(const planet::Vec3d& FromDir, const planet::Vec3d& Toward, const double ClearM) const
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();
	const auto IsOpen = [&](const planet::Vec3d& TestDir)
	{
		const planet::TerrainSample At = Terrain.sampleAt(TestDir);
		const double SlopeDeg = Terrain.slopeDegAt(TestDir, 8.0);
		// (Wild ground only: what has been levelled for building has buildings on it.)
		return planet::heightAboveWaterM(At) > 1.5 && At.riverDistanceM > 30.0 && Terrain.siteAt(TestDir) <= 0.0 &&
			SlopeDeg < 10.0 &&
			planet::forestCoverAt(Terrain, TestDir, At, SlopeDeg) < 0.02;
	};
	const planet::Vec3d Side = planet::cross(Toward, FromDir);
	// Outward in rings, starting the way asked: the first spot with open, level ground all round it.
	for (double Along = 0.0; Along < 6000.0; Along += 8.0)
	{
		for (int32 Step = 0; Step < 12; ++Step)
		{
			const double Angle = Step * UE_DOUBLE_PI / 6.0;
			const planet::Vec3d Way = Toward * FMath::Cos(Angle) + Side * FMath::Sin(Angle);
			const planet::Vec3d Dir = planet::normalized(FromDir + Way * (Along / Radius));
			// Open at the spot and all round it, ClearM out, and at least 12 m clear of any steep drop (>14 deg).
			bool bOpen = IsOpen(Dir);
			const planet::Vec3d Across = planet::cross(Way, FromDir);
			const double SafeRingM = FMath::Max(ClearM, 12.0) + 12.0;
			for (int32 Spoke = 0; bOpen && Spoke < 8; ++Spoke)
			{
				const double Turn = Spoke * UE_DOUBLE_PI / 4.0;
				const planet::Vec3d Out = Way * FMath::Cos(Turn) + Across * FMath::Sin(Turn);
				const planet::Vec3d MidDir = planet::normalized(Dir + Out * (ClearM * 0.5 / Radius));
				const planet::Vec3d EdgeDir = planet::normalized(Dir + Out * (ClearM / Radius));
				const planet::Vec3d DropCheckNear = planet::normalized(Dir + Out * (12.0 / Radius));
				const planet::Vec3d DropCheckFar = planet::normalized(Dir + Out * (SafeRingM / Radius));
				bOpen = IsOpen(EdgeDir) && IsOpen(MidDir) &&
					Terrain.slopeDegAt(DropCheckNear, 8.0) <= 14.0 &&
					Terrain.slopeDegAt(DropCheckFar, 8.0) <= 14.0;
			}
			if (bOpen)
			{
				return Dir;
			}
			if (Along == 0.0)
			{
				break;
			}
		}
	}
	return FromDir;
}

bool ASpaceGameMode::FindRiver(planet::Vec3d& OutDir, planet::Vec3d& OutTowardWater) const
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();
	const planet::Vec3d Pole = FMath::Abs(SiteDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
	const planet::Vec3d East = planet::normalized(planet::cross(Pole, SiteDir));
	const planet::Vec3d North = planet::cross(SiteDir, East);
	// Walk outward from the site in sixteen directions; the first to step into a river wins.
	for (double AlongM = 10.0; AlongM < 30000.0; AlongM += 4.0)
	{
		for (int32 Step = 0; Step < 16; ++Step)
		{
			const double Angle = Step * UE_DOUBLE_PI / 8.0;
			const planet::Vec3d Level = North * FMath::Cos(Angle) + East * FMath::Sin(Angle);
			const planet::Vec3d Dir = planet::normalized(SiteDir + Level * (AlongM / Radius));
			const planet::TerrainSample At = Terrain.sampleAt(Dir);
			if (At.riverDistanceM > 0.0 || !At.underWater() || At.waterHeightM <= 0.0)
			{
				continue;
			}
			// Back up onto the bank, a few metres from the water.
			for (double BackM = AlongM; BackM > AlongM - 200.0; BackM -= 0.5)
			{
				const planet::Vec3d Bank = planet::normalized(SiteDir + Level * (BackM / Radius));
				const planet::TerrainSample Dry = Terrain.sampleAt(Bank);
				if (!Dry.underWater() && Dry.riverDistanceM > 5.0)
				{
					OutDir = Bank;
					OutTowardWater = planet::normalized(Dir - Bank * planet::dot(Dir, Bank));
					return true;
				}
			}
		}
	}
	return false;
}

bool ASpaceGameMode::FindCountry(const FString& Kind, planet::Vec3d& OutDir) const
{
	// Random places, the same ones every run, until one fits.
	const planet::TerrainModel& Terrain = Planet->Terrain();
	uint64 State = 0xC0FFEEull + Terrain.params().seed;
	for (int32 Try = 0; Try < 400000; ++Try)
	{
		State = planet::mix64(State);
		const double Z = planet::hashToUnit(State) * 1.2 - 0.6;
		State = planet::mix64(State);
		const double Phi = planet::hashToUnit(State) * 2.0 * UE_DOUBLE_PI;
		const double Ring = FMath::Sqrt(1.0 - Z * Z);
		const planet::Vec3d Dir(Ring * FMath::Cos(Phi), Ring * FMath::Sin(Phi), Z);
		const planet::TerrainSample At = Terrain.sampleAt(Dir);
		if (At.underWater() || At.heightM < 5.0)
		{
			continue;
		}
		const planet::Climate Climate = Terrain.climateAt(Dir, At.heightM);
		const bool bFits = Kind == TEXT("alpine")
			? At.mountain > 0.4 && Climate.temperatureC > -4.0 && Climate.temperatureC < 3.0 && Terrain.slopeDegAt(Dir, 30.0) < 30.0
			: Kind == TEXT("mountain")
			? At.mountain > 0.45 && Climate.temperatureC > 2.0 && Climate.moisture > 0.45 && Terrain.slopeDegAt(Dir, 30.0) < 25.0
			: Climate.moisture < 0.27 && Climate.temperatureC > 14.0 && At.mountain < 0.1 && Terrain.slopeDegAt(Dir, 30.0) < 12.0;
		if (bFits)
		{
			OutDir = Dir;
			return true;
		}
	}
	return false;
}

bool ASpaceGameMode::FindCoast(planet::Vec3d& OutDir, planet::Vec3d& OutSeaward) const
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();
	const planet::Vec3d Pole = FMath::Abs(SiteDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
	const planet::Vec3d East = planet::normalized(planet::cross(Pole, SiteDir));
	const planet::Vec3d North = planet::cross(SiteDir, East);
	// Walk outward from the site in sixteen directions; the first to reach the sea wins.
	for (double AlongM = 200.0; AlongM < Radius * 1.5; AlongM += 40.0)
	{
		for (int32 Step = 0; Step < 16; ++Step)
		{
			const double Angle = Step * UE_DOUBLE_PI / 8.0;
			const planet::Vec3d Level = North * FMath::Cos(Angle) + East * FMath::Sin(Angle);
			const double Arc = AlongM / Radius;
			const planet::Vec3d Dir = SiteDir * FMath::Cos(Arc) + Level * FMath::Sin(Arc);
			if (Terrain.heightAt(Dir) > -1.5)
			{
				continue;
			}
			// Back up the beach to a spot a couple of metres above the water.
			for (double BackM = AlongM; BackM > AlongM - 400.0; BackM -= 2.0)
			{
				const double BackArc = BackM / Radius;
				const planet::Vec3d Shore = SiteDir * FMath::Cos(BackArc) + Level * FMath::Sin(BackArc);
				if (Terrain.heightAt(Shore) > 1.5)
				{
					OutDir = Shore;
					OutSeaward = planet::normalized(Dir - Shore * planet::dot(Dir, Shore));
					return true;
				}
			}
		}
	}
	return false;
}

void ASpaceGameMode::ApplyShot(const FShot& Shot)
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();

	// Local compass at the site, in planet axes. The rotation axis is +Z.
	const planet::Vec3d SitePole = FMath::Abs(SiteDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
	const planet::Vec3d SiteEast = planet::normalized(planet::cross(SitePole, SiteDir));
	const planet::Vec3d SiteNorth = planet::cross(SiteDir, SiteEast);

	// The site is in thick forest. A camera at head height would be inside a tree, so
	// ground-level shots walk to the nearest clearing first.
	planet::Vec3d Up = Shot.AltitudeM < 30.0 && Shot.Country.IsEmpty() ? FindClearing(SiteDir, SiteNorth) : SiteDir;
	if (!Shot.Country.IsEmpty() && !FindCountry(Shot.Country, Up))
	{
		UE_LOG(LogSpaceGame, Error, TEXT("[shots] %s: no %s country found"), *Shot.Name, *Shot.Country);
	}
	planet::Vec3d Seaward;
	const bool bAtCoast = (Shot.bCoast && FindCoast(Up, Seaward)) || (Shot.bRiver && FindRiver(Up, Seaward));
	if ((Shot.bCoast || Shot.bRiver) && !bAtCoast)
	{
		UE_LOG(LogSpaceGame, Error, TEXT("[shots] %s: no coast or river found"), *Shot.Name);
	}
	const double Ground = FMath::Max(Terrain.heightAt(Up), 0.0);
	const planet::Vec3d CameraM = Up * (Radius + Ground + Shot.AltitudeM);
	{
		// Country found elsewhere on the planet may be in the night; pictures there are taken
		// at the same time of day as at the site, and the sun goes back for the pictures after.
		const planet::Vec3d SunUp = Shot.Country.IsEmpty() ? SiteDir : Up;
		const planet::Vec3d HerePole = FMath::Abs(SunUp.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
		const planet::Vec3d HereEast = planet::normalized(planet::cross(HerePole, SunUp));
		const planet::Vec3d ToSun = planet::normalized(HereEast * 0.55 + planet::cross(SunUp, HereEast) * 0.25 + SunUp * 0.60);
		SunPlanetM = ToSun * ASpaceSky::SunDistanceM;
	}

	const planet::Vec3d Pole = FMath::Abs(Up.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
	planet::Vec3d East = planet::normalized(planet::cross(Pole, Up));
	planet::Vec3d North = planet::cross(Up, East);
	if (bAtCoast)
	{
		// At the coast heading 0 faces out to sea.
		North = Seaward;
		East = planet::cross(North, Up);
	}

	planet::Vec3d Look;
	planet::Vec3d CameraUp;
	const bool bFromSpace = Shot.AltitudeM > 20000.0 && Shot.PitchDeg == 0.0;
	if (bFromSpace)
	{
		Look = -Up;
		CameraUp = North;
	}
	else
	{
		const double Heading = FMath::DegreesToRadians(Shot.HeadingDeg);
		const double Pitch = FMath::DegreesToRadians(Shot.PitchDeg);
		const planet::Vec3d Level = North * FMath::Cos(Heading) + East * FMath::Sin(Heading);
		Look = Level * FMath::Cos(Pitch) + Up * FMath::Sin(Pitch);
		CameraUp = Up;
	}

	const FRotator Rotation = FRotationMatrix::MakeFromXZ(PlanetUnreal::Direction(Look), PlanetUnreal::Direction(CameraUp)).Rotator();
	Camera->SetActorLocationAndRotation(PlanetUnreal::Position(CameraM), Rotation);
	if (APlayerController* Player = GetWorld()->GetFirstPlayerController())
	{
		Player->SetViewTarget(Camera);
	}
	// The planet streams itself in around this point over the next frames (see Tick).
	ViewPlanetM = CameraM;
}

void ASpaceGameMode::LogPerformance(const float DeltaSeconds)
{
	// With -PlanetPerf: every few seconds, where a frame's time goes. The game thread, the
	// render thread and the graphics card each have their own clock; the slowest sets the pace.
	PerfSeconds += DeltaSeconds;
	++PerfFrames;
	PerfGameMs += FPlatformTime::ToMilliseconds(GGameThreadTime);
	PerfRenderMs += FPlatformTime::ToMilliseconds(GRenderThreadTime);
	PerfGpuMs += FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
	PerfDraws += GNumDrawCallsRHI[0];
	PerfTriangles += GNumPrimitivesDrawnRHI[0];
	if (PerfSeconds < 4.0)
	{
		return;
	}
	const double N = PerfFrames;
	UE_LOG(LogSpaceGame, Display, TEXT("[perf] %.1f fps (%.1f ms): game %.1f ms, render %.1f ms, gpu %.1f ms; %.0f draws, %.0f thousand triangles"),
		N / PerfSeconds, 1000.0 * PerfSeconds / N, PerfGameMs / N, PerfRenderMs / N, PerfGpuMs / N, PerfDraws / N, PerfTriangles / N / 1000.0);
	PerfSeconds = PerfGameMs = PerfRenderMs = PerfGpuMs = PerfDraws = PerfTriangles = 0.0;
	PerfFrames = 0;
}

void ASpaceGameMode::Tick(const float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (StarlingRoute) { StarlingRoute->Tick(*this,DeltaSeconds); }
	if (bLogPerformance)
	{
		LogPerformance(DeltaSeconds);
	}
	{
		// (-ProfileEvery=N: where the graphics card's time goes, into the log, every N seconds of the run.)
		static double Every = -1.0;
		static double Next = 0.0;
		if (Every < 0.0)
		{
			Every = 0.0;
			FParse::Value(FCommandLine::Get(), TEXT("ProfileEvery="), Every);
			Next = Every;
		}
		if (Every > 0.0 && GetWorld()->GetRealTimeSeconds() >= Next)
		{
			Next += Every;
			UE_LOG(LogSpaceGame, Display, TEXT("[profile] at %.0f s, %s"), GetWorld()->GetRealTimeSeconds(),
				Ship && Ship->HasPilot() ? TEXT("in the seat") : TEXT("out of the seat"));
			GEngine->Exec(GetWorld(), TEXT("ProfileGPU"));
		}
	}
	if (DescentSeconds > 0.0)
	{
		TickDescent(DeltaSeconds);
	}
	if (WalkSeconds > 0.0)
	{
		TickWalk(DeltaSeconds);
	}
	APlayerController* Player = GetWorld()->GetFirstPlayerController();
	if (bShipTest)
	{
		TickShipTest(DeltaSeconds);
	}
	if (bSpaceTest)
	{
		TickSpaceTest(DeltaSeconds);
	}
	if (bBikeTest)
	{
		TickBikeTest(DeltaSeconds);
	}
	if (bPlacesTest)
	{
		TickPlacesTest(DeltaSeconds);
	}
	if (bTradeTest)
	{
		TickTradeTest(DeltaSeconds);
	}
	if (bFightTest)
	{
		TickFightTest(DeltaSeconds);
	}
	if (bSystemsTest)
	{
		TickSystemsTest(DeltaSeconds);
	}
	if (bCityTest)
	{
		TickCityTest(DeltaSeconds);
	}
	if (bPeopleTest)
	{
		TickPeopleTest(DeltaSeconds);
	}
	if (bCarrierTest)
	{
		TickCarrierTest(DeltaSeconds);
	}
	if (bMoonTest)
	{
		TickMoonTest(DeltaSeconds);
	}
	if (bEscortTest)
	{
		TickEscortTest(DeltaSeconds);
	}
	if (bSiegeTest)
	{
		TickSiegeTest(DeltaSeconds);
	}
	if (bPortTest)
	{
		TickPortTest(DeltaSeconds);
	}
	if (bFleetTest)
	{
		TickFleetTest(DeltaSeconds);
	}
	if (bFleetWorldTest)
	{
		TickFleetWorldTest(DeltaSeconds);
	}
	if (bSkirmishTest)
	{
		TickSkirmishTest(DeltaSeconds);
	}
	if (bBoardersTest)
	{
		TickBoardersTest(DeltaSeconds);
	}
	if (bGearTest)
	{
		TickGearTest(DeltaSeconds);
	}
	if (bGalaxyTest)
	{
		TickGalaxyTest(DeltaSeconds);
	}
	if (bWingTest)
	{
		TickWingTest(DeltaSeconds);
	}
	if (bLookTest)
	{
		TickLookTest(DeltaSeconds);
	}
	if (bVistaTest)
	{
		TickVistaTest(DeltaSeconds);
	}
	if (bKitTest)
	{
		TickKitTest(DeltaSeconds);
	}
	if (bArdenShowcase)
	{
		TickArdenShowcase(DeltaSeconds);
	}
	if (bV6FleetShowcase)
	{
		TickV6FleetShowcase(DeltaSeconds);
	}
	if (bMetaHumanShowcase)
	{
		TickMetaHumanShowcase(DeltaSeconds);
	}
	if (bPlaytestVerify)
	{
		TickPlaytestVerify(DeltaSeconds);
	}
	if (bAutoQA)
	{
		TickAutoQA(DeltaSeconds);
		SpaceReview::CollectStill();
	}
	if (RaiderAirRun.IsValid())
	{
		TickRaiderAirTest(DeltaSeconds);
		SpaceReview::CollectStill();
	}
	if (bCitadelTest)
	{
		TickCitadelTest(DeltaSeconds);
	}
	if (bAnchorageTest)
	{
		TickAnchorageTest(DeltaSeconds);
	}
	if (bTychoTest)
	{
		TickTychoTest(DeltaSeconds);
	}
	if (bGroundTest)
	{
		TickGroundTest(DeltaSeconds);
	}
	if (bLoadTest)
	{
		// The kept game should have put the ship on the station's pad with the pilot in the seat.
		TestClock += DeltaSeconds;
		if (TestPictures == 0 && TestClock > 9.0)
		{
			++TestPictures;
			FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Shots")) / (LoadTestPlace >= 0 ? TEXT("loadaway_1_port.png") : TEXT("load_1_station.png")), true, false);
		}
		if (TestClock > 11.0)
		{
			const int32 Expect = LoadTestPlace >= 0 ? LoadTestPlace : FSpaceSystem::Station;
			bool bOk = Ship && Ship->HasPilot() && Ship->IsLanded() && DockedPlace() == Expect && (LoadTestStar < 0 || StarHere() == LoadTestStar)
				&& Economy.Credits() <= 2500 + 4321 && Economy.Credits() > 2500 + 4321 - 600 // (less what the fuel taken on since has cost)
				&& Economy.Held(ESpaceGood::Alloys) == 5 && FMath::Abs(Ship->HullLevel() - 0.8) < 0.01 && Ship->JumpFuel() >= 0.42;
			// (-LoadMove: what stands where, in a game kept before the worlds and the city were changed.)
			FString Move;
			if (FParse::Value(FCommandLine::Get(), TEXT("LoadMove="), Move) && Ship && Planet)
			{
				bool bAll = true;
				const auto Say = [&bAll](const bool bGood, const FString& What)
				{
					bAll &= bGood;
					UE_LOG(LogSpaceGame, Display, TEXT("[loadmove] %s: %s"), bGood ? TEXT("ok") : TEXT("FAILED"), *What);
				};
				const double Radius = Planet->Terrain().radiusM();
				const ASpaceSite* Port = SiteOf(FSpaceSystem::Meridian);
				if (Port && !Port->Pads().IsEmpty())
				{
					const ASpaceShip::FPad& Pad = Port->Pads()[0];
					const FVector Off = Ship->GetActorLocation() - Pad.CentreCm;
					const double Above = FVector::DotProduct(Off, Pad.Up) / 100., Beside = FVector::VectorPlaneProject(Off, Pad.Up).Size() / 100.;
					Say(FMath::Abs(Above) < 15. && Beside < 5., FString::Printf(TEXT("ship %.2f m above and %.2f m beside pad %s, which lies %.2f m over the level of a %.0f km world"),
						Above, Beside, *Pad.Name, planet::length(Planet->ToPlanetM(Pad.CentreCm)) - Radius, Radius / 1000.));
				}
				else { Say(false, TEXT("no Meridian, or it has no pad")); }
				const APawn* Me = GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr;
				Say(Me && FVector::Dist(Me->GetActorLocation(), Ship->GetActorLocation()) < 6000., FString::Printf(TEXT("player %.1f m from the ship, %s"),
					Me ? FVector::Dist(Me->GetActorLocation(), Ship->GetActorLocation()) / 100. : -1., Ship->HasPilot() ? TEXT("in the seat") : TEXT("on foot")));
				Say(LaidUp.Num() == 1 && LaidUp[0].Place == FSpaceSystem::Meridian, LaidUp.IsEmpty() ? FString(TEXT("no ship laid up"))
					: FString::Printf(TEXT("%s laid up at %s"), *LaidUp[0].Class, *System.Place(LaidUp[0].Place).Name));
				const TArray<const FSpaceJob*> Work = Economy.Taken();
				Say(Work.Num() == 1 && Work[0]->To == FSpaceSystem::Meridian, FString::Printf(TEXT("%d job in hand, to %s"), Work.Num(), Work.IsEmpty() ? TEXT("nowhere") : *System.Place(Work[0]->To).Name));
				const TArray<SpaceSurvey::FEntry>& Notes = SurveyBook.Entries();
				if (Notes.Num() == 1)
				{
					const FVector& At = Notes[0].First.PositionM;
					const planet::Vec3d Dir = planet::normalized(planet::Vec3d(At.X, At.Y, At.Z));
					const planet::TerrainSample Land = Planet->Terrain().sampleAt(Dir);
					const double Level = At.Size() - Radius;
					Say(FMath::Abs(Level - Notes[0].First.ElevationM) < 1. && FMath::Abs(Level - Land.heightM) < 2. && Land.heightM > .5 && !Land.underWater() && Notes[0].Filed == 1,
						FString::Printf(TEXT("survey site at %s, %.1f m up (noted: %.1f m); the land there now: %.1f m, %s"),
						*Notes[0].First.Coordinates(), Level, Notes[0].First.ElevationM, Land.heightM, Land.heightM > .5 && !Land.underWater() ? TEXT("dry") : TEXT("UNDER WATER")));
				}
				else { Say(false, FString::Printf(TEXT("%d survey sites"), Notes.Num())); }
				// (On a larger world the land is another one: the old bearing is given up.)
				const bool bSame = Move != TEXT("read") || Radius < 640001.;
				Say(SurveyBook.Lead().IsSet() == bSame, SurveyBook.Lead().IsSet() ? TEXT("the bearing is still open") : TEXT("the bearing was given up"));
				// The people of the town: written down at the end of the first run, looked for by name and trade in the later one.
				FString Kept = TEXT("space"), Text;
				FParse::Value(FCommandLine::Get(), TEXT("-SaveName="), Kept);
				const FString Aside = FPaths::ProjectSavedDir() / TEXT("SaveGames") / (Kept + TEXT(".moved.json"));
				TSharedPtr<FJsonObject> Root;
				if (!FFileHelper::LoadFileToString(Text, *Aside) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root) { Say(false, TEXT("no kept game to compare with")); }
				else if (Move == TEXT("write"))
				{
					Root->SetObjectField(TEXT("factions"), Factions.Save());
					Root->SetStringField(TEXT("meridian"), SpaceMeridianChoice::Site());
					Text.Reset();
					FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
					Say(FFileHelper::SaveStringToFile(Text, *Aside), TEXT("the people are written down, in ") + SpaceMeridianChoice::Site());
				}
				else if (const TSharedPtr<FJsonObject>* Then = nullptr; Root->TryGetObjectField(TEXT("factions"), Then))
				{
					int32 Were = 0, Stand = 0, Wait = 0;
					for (const TSharedPtr<FJsonValue>& Value : (*Then)->GetArrayField(TEXT("people")))
					{
						const TSharedPtr<FJsonObject> Old = Value->AsObject();
						if (Old->GetNumberField(TEXT("place")) != FSpaceSystem::Meridian || Old->GetNumberField(TEXT("spot")) < 0) { continue; }
						++Were;
						for (const FSpacePerson& Who : Factions.People())
						{
							if (Who.Place == FSpaceSystem::Meridian && Who.Name == Old->GetStringField(TEXT("name")) && Who.Role == Old->GetStringField(TEXT("role")))
							{
								++(Who.Spot >= 0 ? Stand : Wait);
								break;
							}
						}
					}
					FString Town;
					Root->TryGetStringField(TEXT("meridian"), Town);
					Say(Were > 0 && Were == Stand + Wait, FString::Printf(TEXT("%d people of %s: %d stand in %s in their trade, %d are kept without a spot, %d lost"),
						Were, Town.IsEmpty() ? TEXT("an older game") : *Town, Stand, *SpaceMeridianChoice::Site(), Wait, Were - Stand - Wait));
				}
				bOk &= bAll;
			}
			UE_LOG(LogSpaceGame, Display, TEXT("[%s] the kept game came back: at %s, %d cr, %d t of alloys, hull %.0f%%, fuel %.0f%%: %s"), LoadTestPlace >= 0 ? TEXT("loadaway") : TEXT("load"),
				DockedPlace() < 0 ? TEXT("no port") : FSpaceSystem::NameOfWorld && DockedPlace() >= 100 ? *FSpaceSystem::NameOfWorld(DockedPlace()) : *System.Place(DockedPlace()).Name, Economy.Credits(), Economy.Held(ESpaceGood::Alloys), Ship ? Ship->HullLevel() * 100.0 : 0.0,
				Ship ? Ship->JumpFuel() * 100.0 : 0.0, bOk ? TEXT("ok") : TEXT("FAILED"));
			UE_LOG(LogSpaceGame, Display, TEXT("[%s] done"), LoadTestPlace >= 0 ? TEXT("loadaway") : TEXT("load"));
			bLoadTest = false;
			bScripted = true; // and nothing further is kept from this run
			FPlatformMisc::RequestExitWithStatus(true, bOk ? 0 : 1);
		}
	}
	TickBooks(DeltaSeconds);
	if (GuestPause.Active() || GuestAlarm>0.) { TickGuestPause(DeltaSeconds); }
	if (GuestRoute.Active()) { TickGuestRoute(DeltaSeconds); }
	TickDialogue(DeltaSeconds);
	UpdateLocalGuide(DeltaSeconds);
	TickSkills(DeltaSeconds);
	TickFight(DeltaSeconds);
	TickGalaxy(DeltaSeconds);
	TickFleets(DeltaSeconds);
	TickEscorts(DeltaSeconds);
	TickSieges(DeltaSeconds);
	TickWorldBattles(DeltaSeconds);
	TickSkirmishes(DeltaSeconds);
	TickFleetBattle(DeltaSeconds);
	if (Ship && MapTexture)
	{
		Ship->SetPlanetMap(MapTexture);
	}
	if (MapJob && !MapTexture)
	{
		FinishPlanetMap();
	}
	if (Flyer && Player && Player->WasInputKeyJustPressed(EKeys::G) && !(Ship && Ship->HasPilot()))
	{
		// G: set down on foot under the camera, or take off again from where the player stands.
		if (Walker)
		{
			StopWalking();
		}
		else
		{
			StartWalking(planet::normalized(Flyer->PositionM()), Flyer->HeadingDir());
		}
	}
	// Y, aboard (at the helm or on foot), or with crew aboard: orders to the whole ship's company, and who is doing what.
	if (Ship && Player && !MenuStack.IsOpen() && Player->WasInputKeyJustPressed(EKeys::Y) && Ship->Class().bWalkIn
		&& (Ship->HasPilot() || (Walker && Walker->IsAboard()) || bActionStations))
	{
		OpenShipsCompany();
	}
	// K, on foot within 80 m of her: her ramp up or down, from the fob on the player's belt.
	if (Ship && Player && !Ship->HasPilot() && Ship->HasRampDoor() && !MenuStack.IsOpen() && Player->WasInputKeyJustPressed(EKeys::K))
	{
		const APawn* Body = Player->GetPawn();
		if (Body && FVector::Dist(Body->GetActorLocation(), Ship->GetActorLocation()) < 8000.0)
		{
			const bool bOpen = !Ship->IsRampGoingOpen();
			const FString Why = Ship->RampBlocked(bOpen);
			Ship->SetRamp(bOpen);
			Announce(Why.IsEmpty() ? FString(bOpen ? TEXT("The ramp is coming down.") : TEXT("The ramp is going up: she is shut.")) : FString::Printf(TEXT("The ramp will not move: %s."), *Why.ToLower()));
		}
	}
	if (((bVistaTest && bVistaCameraActive) || (bArdenShowcase && bArdenShowcaseCameraActive) || (bV6FleetShowcase && bV6FleetShowcaseCameraActive) || (bMetaHumanShowcase && bMetaHumanShowcaseCameraActive) || (bPlaytestVerify && bPlaytestVerifyCameraActive) || (bAutoQA && bAutoQACameraActive)
		|| (RaiderAirRun.IsValid() && Player && Player->GetViewTarget() == Camera)) && Camera)
	{
		ViewPlanetM = PlanetUnreal::ToPlanetPosition(Camera->GetActorLocation());
	}
	else if (CommandCamera && Player && Player->GetViewTarget() == CommandCamera)
	{
		ViewPlanetM = PlanetUnreal::ToPlanetPosition(CommandCamera->GetActorLocation());
	}
	else if (Ship && Ship->HasPilot())
	{
		ViewPlanetM = Ship->EyePositionM();
	}
	else if (Bike && Bike->HasRider())
	{
		ViewPlanetM = Bike->EyePositionM();
	}
	else if (Walker)
	{
		ViewPlanetM = Walker->EyePositionM();
	}
	else if (Flyer)
	{
		ViewPlanetM = Flyer->PositionM();
	}
	planet::Vec3d ArrivalM;
	const bool bApproaching = Ship && Ship->HasPilot() && Ship->PendingJumpArrival(ArrivalM);
	const double HomeRadiusM = Planet->Terrain().radiusM();
	const bool bHomeArrival = bApproaching && planet::length(ArrivalM) - HomeRadiusM
		< SpaceDaylight::TerrainRangeM(HomeRadiusM, false);
	const planet::Vec3d FlightMps = Ship && Ship->HasPilot() && Player && Player->GetViewTarget() == Ship
		? PlanetUnreal::ToPlanetPosition(Ship->Velocity()) : planet::Vec3d{};
	Planet->UpdateFor(ViewPlanetM, bHomeArrival ? &ArrivalM : nullptr, FlightMps);
	APlanetActor* NearWorld = nullptr;
	const FVector ViewCmNow = PlanetUnreal::Position(ViewPlanetM);
	if (!ArdenManifestSites.IsEmpty())
	{
		ArdenStreamClock += DeltaSeconds;
		if (ArdenStreamClock >= 0.5)
		{
			ArdenStreamClock = 0.0;
			StreamArdenSites(ViewCmNow);
		}
	}
	SiteVisibilityClock += DeltaSeconds;
	if (SiteVisibilityClock >= 0.5)
	{
		SiteVisibilityClock = 0.0;
		UpdateSiteVisibility(ViewCmNow, false);
	}
	// Only one SkyAtmosphere can be active. Keep it on the world with
	// the largest angular radius even when two moons share the view.
	double BestAngle = 0.;
	for (APlanetActor* Other : OtherWorlds())
	{
		const double Radius = Other->Terrain().radiusM();
		const double AboveM = FVector::Dist(ViewCmNow, Other->GetActorLocation()) * 0.01 - Radius;
		const double Range = SpaceDaylight::TerrainRangeM(Radius,Other==AtmosphereBody.Get());
		const auto ArrivalLocal = bApproaching ? Other->ToPlanetM(PlanetUnreal::Position(ArrivalM)) : planet::Vec3d{};
		const bool bArrivingHere = bApproaching && planet::length(ArrivalLocal) - Radius < SpaceDaylight::TerrainRangeM(Radius, false);
		if (AboveM < Range)
		{
			Other->UpdateFor(Other->ToPlanetM(ViewCmNow), bArrivingHere ? &ArrivalLocal : nullptr, FlightMps);
			const double Angle = Radius / FMath::Max(1.,Radius+AboveM);
			if (Angle>BestAngle)
			{
				BestAngle = Angle;
				NearWorld = Other;
			}
		}
		else if (bArrivingHere)
		{
			// Spooling and the first half of the tunnel give a hidden
			// destination several seconds to prepare. Keep the actual
			// camera in charge of visibility, atmosphere and sunlight.
			Other->UpdateFor(ArrivalLocal);
		}
		// A single cached chunk can be on the opposite hemisphere. Keep
		// the distant globe behind incoming terrain until coverage is complete.
		const bool bGround = AboveM < Range && Other->NumChunks() > 0;
		Other->SetActorHiddenInGame(!bGround);
		if (Sky)
		{
			const bool bBackdrop = bGround && Other->NeedsTerrainBackdrop();
			// Leave clearance for valleys and the chord of a coarse triangle.
			const double FloorM = Radius + FMath::Min(0., Other->Terrain().minHeightM());
			Sky->ShowBody(Other->SystemPlace, !bGround || bBackdrop,
				bBackdrop ? FMath::Max(1., .999 * FloorM) : System.Place(Other->SystemPlace).RadiusM);
		}
	}
	// Position SkyLight and aim Sun BEFORE ApplyWorldEnvironment so any SkyLight recapture
	// triggered by a world transition captures from the new world's location and sun angle.
	// The sky light is what the land below sees of the sky, so it is taken near the ground: up at twelve kilometres the sky is nearly black, and
	// with it stood every shadow on the land. Higher up, where hulls count and not the land, it goes back to the eye.
	FVector SkyFromCm = ViewCmNow;
	static const bool bPriorSkyHeight = FParse::Param(FCommandLine::Get(), TEXT("PriorSkyHeight"));
	if (const APlanetActor* Under = NearWorld ? NearWorld : Planet.Get(); Under && !bPriorSkyHeight && Under->Visual().Atmo.bHasAtmosphere)
	{
		const double AboveGroundM = Under->HeightAboveGroundM(ViewCmNow);
		if (AboveGroundM > 1500. && AboveGroundM < 45000.)
		{
			const double DownM = (AboveGroundM - 1500.) * (1. - FMath::SmoothStep(15000., 45000., AboveGroundM));
			SkyFromCm -= (ViewCmNow - Under->GetActorLocation()).GetSafeNormal() * (DownM * 100.);
		}
	}
	SkyLight->SetActorLocation(SkyFromCm);
	const planet::Vec3d FromSun = planet::normalized(ViewPlanetM - SunPlanetM);
	Sun->SetActorRotation(PlanetUnreal::Direction(FromSun).Rotation());

	const APlanetActor* ActiveWorld = NearWorld ? NearWorld : Planet.Get();
	ApplyWorldEnvironment(ActiveWorld);
	const double ActiveAltM = ActiveWorld ? (FVector::Dist(ViewCmNow, ActiveWorld->GetActorLocation()) * 0.01 - ActiveWorld->Terrain().radiusM())
		: (planet::length(ViewPlanetM) - Planet->Terrain().radiusM());
	for (ASpaceNpc* Resident : CampFolk)
	{
		if (IsValid(Resident)) { Resident->UpdateRemotePose(ViewCmNow); }
	}
	const double RainOrSnow = UpdatePrecipitation(ActiveWorld, ViewCmNow, -PlanetUnreal::Direction(FromSun), DeltaSeconds);
	SpaceDaylight::ShowerLight WeatherLight = SpaceDaylight::BelowCloud(RainOrSnow);
	WeatherLight.EyeEV += SpaceCloudscape::DustEV();
	const FVector ActiveUpF = ActiveWorld ? ActiveWorld->UpAt(ViewCmNow) : PlanetUnreal::Direction(planet::normalized(ViewPlanetM));
	const double SunDotUp = -FVector::DotProduct(ActiveUpF, PlanetUnreal::Direction(FromSun));
	const double SunGain = ActiveWorld ? SpaceDaylight::SurfaceSunGain(SunDotUp, ActiveAltM,
		ActiveWorld->Terrain().radiusM(), ActiveWorld->Visual().Atmo.bHasAtmosphere) : 1.;
	static const bool bTraceNight = FParse::Param(FCommandLine::Get(), TEXT("TraceNight"));
	SpaceLunar::FSky Evening;
	double MoonHeight = -1.;
	// -MoonLux=5: a weaker full moon. It lights land, sea and air, never the lamps of a town: the night grows darker and its lights do not.
	static const double FullMoon = [] { float V = SpaceLunar::FullMoonLux; FParse::Value(FCommandLine::Get(), TEXT("MoonLux="), V); return static_cast<double>(FMath::Clamp(V, 0.f, 60.f)); }();
	const auto PaleLamp = [this]
	{
		if (PaleLight || !(PaleLight = GetWorld()->SpawnActor<ADirectionalLight>())) { return; }
		auto* Lamp = CastChecked<UDirectionalLightComponent>(PaleLight->GetLightComponent());
		Lamp->SetMobility(EComponentMobility::Movable);
		Lamp->SetIntensity(0.f);
		Lamp->SetLightColor(FLinearColor(.44f,.65f,1.f));
		Lamp->SetAtmosphereSunLightIndex(1);
		Lamp->SetAtmosphereSunLight(true);
		Lamp->bPerPixelAtmosphereTransmittance = true;
		Lamp->AtmosphereSunDiskColorScale = FLinearColor::Black;
		Lamp->SetLightSourceAngle(1.25f);
		Lamp->SetCastShadows(true);
		Lamp->SetDynamicShadowDistanceMovableLight(92000.f);
		Lamp->SetDynamicShadowCascades(2);
	};
	FVector ToMoon = FVector::ZeroVector;
	const bool bOnArden = ArdenNight() && ActiveWorld && ActiveWorld == Planet.Get() && IsHomeSystem();
	if (bOnArden && IsValid(MoonPlanet.Get()))
	{
		const FVector ToPale = (MoonPlanet->GetActorLocation() - ViewCmNow).GetSafeNormal();
		const double MoonUp = ToPale.Dot(ActiveUpF);
		MoonHeight = MoonUp;
		ToMoon = ToPale;
		const double PhaseCosine = ToPale.Dot(PlanetUnreal::Direction(FromSun));
		Evening = SpaceLunar::Sample(SunDotUp,MoonUp,PhaseCosine,ActiveAltM,WeatherLight.Veil,FullMoon);
		if (Evening.Lux > .001)
		{
			PaleLamp();
			if (PaleLight) { PaleLight->SetActorRotation((-ToPale).Rotation()); }
		}
		if (CloudLook)
		{
			// The sky irradiance sampled by the cloud can remain sunlit
			// at the reference pole when the observer is below the terminator.
			const FLinearColor Tint = ActiveWorld->Visual().Atmo.CloudTint;
			// (The new clouds are told the hour itself.)
			const float K = SpaceCloudscape::On() ? 0.f : static_cast<float>(Evening.Shade);
			CloudLook->SetVectorParameterValue(TEXT("CloudTint"),Tint * FLinearColor(
				FMath::Exp2(-7.f*K),FMath::Exp2(-6.2f*K),FMath::Exp2(-5.2f*K)));
		}
		if (bTraceNight && GFrameCounter % 90 == 0)
		{
			UE_LOG(LogTemp,Display,TEXT("[pale] sun=%.3f lux=%.3f moon=%.3f phase=%.4f flux=%.3f veil=%.3f dusk=%.3f"),
				SunDotUp,ClearSunLux*WeatherLight.Sun*SunGain,MoonUp,PhaseCosine,Evening.Lux,WeatherLight.Veil,Evening.Shade);
		}
	}
	// Higher up the moon goes on shining, as strongly as the picture is exposed for out there, and the night side has its own faint lights.
	if (ActiveWorld && ActiveWorld->Visual().Atmo.bHasAtmosphere && SpaceCloudscape::On())
	{
		const FVector ToSun = -PlanetUnreal::Direction(FromSun);
		const auto Pale = SpaceNightAir::Moon(Evening.Lux, ToMoon, ToSun, MoonHeight, SunDotUp, ActiveAltM);
		if (Pale.Lux > .001 && Pale.Lux > Evening.Lux)
		{
			Evening.Lux = Pale.Lux;
			PaleLamp();
			if (PaleLight) { PaleLight->SetActorRotation((-Pale.Toward).Rotation()); }
		}
		const APlayerCameraManager* const Seer = GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->PlayerCameraManager.Get() : nullptr;
		SpaceNightAir::Shade(*ActiveWorld, ViewCmNow, ActiveUpF, ToSun, ActiveAltM);
		SpaceNightAir::Show(*ActiveWorld, ViewCmNow, bAutoQACameraActive && Camera ? Camera->GetActorForwardVector() : Seer ? Seer->GetCameraRotation().Vector() : FVector::ForwardVector, ToSun, ActiveAltM, Sky ? Sky->Stars() : nullptr);
	}
	if (PaleLight)
	{
		auto* Lamp = PaleLight->GetLightComponent();
		const float Flux = Evening.Lux <= .001 ? 0.f : static_cast<float>(Evening.Lux);
		if (FMath::Abs(Lamp->Intensity - Flux) > FMath::Max(.0001f,.004f*Flux))
		{
			Lamp->SetIntensity(Flux);
		}
	}
	UpdateValleyFog(ActiveWorld, ViewCmNow, ActiveAltM, RainOrSnow, SunGain);
	// Reconstruct high-altitude views separately. Hysteresis prevents
	// repeatedly resetting the volumetric history on a shallow orbit.
	const bool bFromSpace = ActiveAltM > (bCloudsFromSpace ? 30000.0 : 45000.0);
	const int32 Quality = FSpaceOptions::Get().Detail;
	int32 SpaceMode = (bCirculation && Quality > 0) ? 1 : 2;
	int32 SurfaceMode = (bCirculation && Quality > 0) ? 1 : 0;
	FParse::Value(FCommandLine::Get(), TEXT("SpaceCloudMode="), SpaceMode);
	FParse::Value(FCommandLine::Get(), TEXT("SurfaceCloudMode="), SurfaceMode);
	const int32 CloudMode = FMath::Clamp(bFromSpace ? SpaceMode : SurfaceMode, 0, 2);
	// Tangencies near a cloud bank march through kilometres of dense
	// vapor. Spend samples there, keeping the ground and orbital budgets
	// and the temporal history intact. Hysteresis at both crossings.
	const double DeckFloorM = ActiveWorld ? FMath::Clamp(
		static_cast<double>(ActiveWorld->Visual().Atmo.CloudAltKm) * 550., 2500., 6000.) - 650. : 1850.;
	const double DeckAltM = ActiveAltM - DeckFloorM;
	const bool bDeck = bCirculation && Quality > 0 && !bFromSpace &&
		DeckAltM > (bNearCloudDeck ? -490. : -200.) && DeckAltM < (bNearCloudDeck ? 16700. : 14800.);
	// Half-resolution clouds over SingleLayerWater need a front-depth
	// test. The bilateral filter mixes the horizon of the submerged
	// terrain with the nearer sea, drawing a bright band across a storm.
	// Inland the front-depth test leaves a dark pencil line on ridges
	// inside the cloud. Resolve those silhouettes with the bilateral path.
	// Use the actual surface under the camera, with hysteresis through
	// coastal bluffs, instead of switching an entire planet to one filter.
	static const bool bBilateral = FParse::Param(FCommandLine::Get(),TEXT("CloudBilateral"));
	static const bool bPlanetWide = FParse::Param(FCommandLine::Get(),TEXT("PriorCoastalClouds"));
	int32 CloudFilter = 4;
	if (CloudMode == 1 && !bFromSpace && !bBilateral && ActiveWorld && ActiveWorld->Visual().bHasWater)
	{
		const auto Ground = ActiveWorld->Terrain().sampleAt(planet::normalized(ActiveWorld->ToPlanetM(ViewCmNow)));
		const double CoastM = CloudFilterSet == 2 ? 46. : 25.;
		const bool bWater = bPlanetWide || Ground.heightM < CoastM || Ground.heightM < Ground.waterHeightM;
		CloudFilter = bWater ? 2 : 4;
	}
	if (bDeck && CloudMode == 1 && !bBilateral)
	{
		FParse::Value(FCommandLine::Get(),TEXT("CloudDeckFilter="),CloudFilter);
		CloudFilter = FMath::Clamp(CloudFilter,0,4);
	}
	if (!SpaceCloudscape::On() && CloudFilterSet != CloudFilter)
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricRenderTarget.UpsamplingMode")))
		{
			CVar->Set(CloudFilter, ECVF_SetByCode);
			UE_LOG(LogTemp,Display,TEXT("[Weather] cloud composite %d"),CVar->GetInt());
		}
		CloudFilterSet = CloudFilter;
	}
	// The engine takes a step of more than 100 m between two frames for a cut and drops all it has gathered of the picture: above 3 km/s it did so in
	// every frame, and clouds and coasts seen from orbit fell to blocks. From high up such a step hardly shows: a twentieth of the height is allowed.
	static const bool bPriorCut = FParse::Param(FCommandLine::Get(), TEXT("PriorCameraCut"));
	static IConsoleVariable* const CutAt = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CameraCutTranslationThreshold"));
	if (CutAt && !bPriorCut)
	{
		const float StepCm = static_cast<float>(FMath::Clamp(ActiveAltM * 5., 10000., 5.e7));
		if (FMath::Abs(CutAt->GetFloat() - StepCm) > .02f * StepCm) { CutAt->Set(StepCm, ECVF_SetByCode); }
	}
	const bool bCloudscape = SpaceCloudscape::On();
	if (bCloudscape && CloudActor && CloudLook && ActiveWorld && ActiveWorld->Visual().Atmo.bHasAtmosphere && ActiveWorld->Visual().Atmo.bHasClouds)
	{
		if (UVolumetricCloudComponent* Clouds = CloudActor->FindComponentByClass<UVolumetricCloudComponent>())
		{
			SpaceCloudscape::Tick(*Clouds, *CloudLook, *ActiveWorld, Quality);
			SpaceCloudscape::Live(*CloudLook, *ActiveWorld, ViewCmNow, SunDotUp, DeltaSeconds);
			FVector SunNow = Sun ? -Sun->GetActorForwardVector() : FVector::UpVector;
			if (Atmosphere && Atmosphere->GetComponent() && Atmosphere->GetComponent()->IsAtmosphereLightDirectionOverriden(0)) { SunNow = Atmosphere->GetComponent()->GetOverridenAtmosphereLightDirection(0); }
			SpaceCloudscape::Wear(*Clouds, *CloudLook, *ActiveWorld, ViewCmNow, SunNow);
			static const bool bPriorPour = FParse::Param(FCommandLine::Get(), TEXT("PriorDownpour"));
			if (!bPriorPour) { SpaceCloudscape::Swallow(*Clouds, *ActiveWorld, SpaceDaylight::UnderStorm(RainOrSnow) * (1. - FMath::SmoothStep(600., 1200., ActiveAltM))); }
			if (Atmosphere && Atmosphere->GetComponent()) { SpaceCloudscape::ShadeAir(*Atmosphere->GetComponent(), *ActiveWorld, ActiveAltM); }
			SpaceCloudscape::SetHour(SunDotUp, MoonHeight, ActiveAltM);
		}
	}
	const bool bReconfigureClouds = bCloudscape ? false : bFromSpace != bCloudsFromSpace || CloudMode != CloudModeSet || Quality != CloudQualitySet;
	if (bReconfigureClouds || (!bCloudscape && bDeck != bNearCloudDeck))
	{
		bNearCloudDeck = bDeck;
		bCloudsFromSpace = bFromSpace;
		CloudModeSet = CloudMode;
		CloudQualitySet = Quality;
		if (bReconfigureClouds)
		{
			if (IConsoleVariable* Mode = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricRenderTarget.Mode")))
			{
				Mode->Set(CloudMode, ECVF_SetByCode);
			}
		}
		if (IConsoleVariable* Ramp = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.DistanceToSampleMaxCount")))
		{
			Ramp->Set(bDeck ? 8.5f : 15.f, ECVF_SetByCode);
		}
		int32 SpaceSteps = 0;
		const bool bHasCliSteps = FParse::Value(FCommandLine::Get(), TEXT("SpaceCloudSteps="), SpaceSteps) && SpaceSteps > 0;
		if (IConsoleVariable* Steps = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.ViewRaySampleMaxCount")))
		{
			// (With 44 the thin edges of the clouds came out as speckles, from the cockpit above all.)
			float SurfaceSteps = bCirculation ? (Quality == 0 ? 24.f : (Quality >= 2 ? 80.f : 32.f))
				: (Quality == 0 ? 16.f : (Quality >= 2 ? 20.f : 18.f));
			if (bDeck) { SurfaceSteps = Quality >= 2 ? 84.f : 50.f; }
			float SurfaceOverride = 0.f;
			if (FParse::Value(FCommandLine::Get(), TEXT("SurfaceCloudSteps="), SurfaceOverride) && SurfaceOverride > 0.f)
			{
				SurfaceSteps = FMath::Clamp(SurfaceOverride, 8.f, 96.f);
			}
			const float TargetSteps = bFromSpace ? (bHasCliSteps ? static_cast<float>(SpaceSteps) : (bCirculation ? (Quality >= 2 ? 34.f : 20.f) : 10.f)) : SurfaceSteps;
			Steps->Set(TargetSteps, ECVF_SetByCode);
			UE_LOG(LogTemp, Display, TEXT("[Weather] Circulation=%d view=%s mode=%d max steps=%.0f"),
				bCirculation, bFromSpace ? TEXT("orbit") : (bDeck ? TEXT("cloud") : TEXT("surface")), CloudMode, TargetSteps);
		}
		if (bReconfigureClouds && CloudActor)
		{
			if (UVolumetricCloudComponent* Clouds = CloudActor->FindComponentByClass<UVolumetricCloudComponent>())
			{
				float SurfaceTraceMaxKm = 62.f;
				if (ActiveWorld)
				{
					const float BottomKm = static_cast<float>(FMath::Max(ActiveWorld->Terrain().radiusM() / 1000.0 - 0.65, 10.0));
					const float CloudTopKm = FMath::Clamp(ActiveWorld->Visual().Atmo.CloudAltKm * 0.55f, 2.5f, 6.0f) + (bCirculation ? 4.25f : 1.7f);
					const float HorizonKm = FMath::Sqrt(FMath::Max((BottomKm + CloudTopKm) * (BottomKm + CloudTopKm) - BottomKm * BottomKm, 100.f));
					SurfaceTraceMaxKm = FMath::Clamp(HorizonKm * 0.85f, 34.f, 68.f);
				}
				Clouds->SetTracingMaxDistance(bFromSpace ? 68.f : SurfaceTraceMaxKm);
				Clouds->SetStopTracingTransmittanceThreshold(bFromSpace ? 0.05f : 0.025f);
				Clouds->SetSkyLightCloudBottomOcclusion(bFromSpace ? 0.14f : 0.22f);
				Clouds->SetViewSampleCountScale(bCirculation ? (bFromSpace ? .33f : .86f) : (bFromSpace ? .18f : .50f));
				Clouds->SetShadowViewSampleCountScale(bFromSpace ? 0.10f : 0.35f);
			}
		}
	}
	// Smoothly fade cloud shadows out as we climb into orbit (> 18..42 km) so orbital views NEVER
	// project pitch-black ink-blot shadow maps across the planet AND skip cloud shadow raymarching in space.
	if (Sun)
	{
		if (UDirectionalLightComponent* SunLight = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
		{
			const bool bWorldHasClouds = ActiveWorld && ActiveWorld->Visual().Atmo.bHasAtmosphere && ActiveWorld->Visual().Atmo.bHasClouds;
			const float CloudShadowFade = bWorldHasClouds
				? static_cast<float>(1.0 - (bCloudscape ? FMath::SmoothStep(220000.0, 420000.0, ActiveAltM) : FMath::SmoothStep(18000.0, 42000.0, ActiveAltM)))
				: 0.0f;
			const bool bWantCloudShadows = bWorldHasClouds && CloudShadowFade > 0.02f;
			if (bCloudscape && bWantCloudShadows)
			{
				// From higher up more of the land is in sight, and its clouds are to lie on it too.
				const float Reach = SpaceCloudscape::ShadowReachKm(ActiveAltM);
				if (!FMath::IsNearlyEqual(SunLight->CloudShadowExtent, Reach, .1f))
				{
					SunLight->CloudShadowExtent = Reach;
					SunLight->MarkRenderStateDirty();
				}
				// Beams are seen from below. From above, the end of the shadow map would stand in the clear sky as a dark upright bar.
				const float Rays = SpaceCloudscape::Beams() * static_cast<float>(FMath::RoundToDouble(20. * (1. - FMath::SmoothStep(2500., 7000., ActiveAltM))) * .05);
				if (SunLight->CloudShadowOnAtmosphereStrength != Rays)
				{
					SunLight->CloudShadowOnAtmosphereStrength = Rays;
					SunLight->MarkRenderStateDirty();
				}
				// A thick cloud still lets a quarter of the light through, spread out: seen from above, land in its shade is dim and has its colour, not black.
				static const bool bPriorShade = FParse::Param(FCommandLine::Get(), TEXT("PriorShade"));
				const float Shade = bPriorShade ? 1.f : 1.f - static_cast<float>(FMath::RoundToDouble(14. * FMath::SmoothStep(1200., 9000., ActiveAltM)) * .02);
				if (SunLight->CloudShadowOnSurfaceStrength != Shade)
				{
					SunLight->CloudShadowOnSurfaceStrength = Shade;
					SunLight->MarkRenderStateDirty();
				}
				// The engine calls it a filter, but each step of it halves the map. Four of them, meant to soften the shades seen from far up, left
				// cells of two kilometres, and heaps lay on the land as one blue stain. From up there the bare map is soft enough.
				static IConsoleVariable* Filter = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.ShadowMap.SpatialFiltering"));
				static const bool bStain = !SpaceCloudscape::CloseShadeSteps() || FParse::Param(FCommandLine::Get(), TEXT("PriorShadeMap")); // an older engine patch looks too seldom for a bare map
				const int32 Soft = bPriorShade ? 1 : bStain ? 1 + FMath::RoundToInt(3. * FMath::SmoothStep(1200., 9000., ActiveAltM)) : ActiveAltM > 2500. ? 0 : 1;
				if (Filter && Filter->GetInt() != Soft) { Filter->Set(Soft, ECVF_SetByCode); }
			}
			if (bCloudscape && bWorldHasClouds)
			{
				// Through Arden's deep air a sun at half height is as yellow as ours near sunset, and with no eye to get used to it the clouds stood
				// beige beside white ice. High sun is white by itself, and dawn and dusk keep their gold.
				static const bool bPriorCloudTint = FParse::Param(FCommandLine::Get(), TEXT("PriorCloudTint"));
				const double Yellow = bPriorCloudTint || ActiveWorld->Visual().Archetype == EPlanetArchetype::Desert ? 0.
					: FMath::SmoothStep(.10, .30, SunDotUp) * (1. - FMath::SmoothStep(.55, .85, SunDotUp));
				// Seen from a ship at noon they were the other way too much: burnt to paper, with no shape left in them.
				static const float High = []() { float V = .78f; FParse::Value(FCommandLine::Get(), TEXT("CloudNoon="), V); return FParse::Param(FCommandLine::Get(), TEXT("PriorCloudTint")) ? 1.f : V; }();
				const bool bSand = ActiveWorld->Visual().Archetype == EPlanetArchetype::Desert;
				const float Noon = bSand ? 1.f : FMath::Lerp(1.f, High, static_cast<float>(FMath::RoundToDouble(20. * FMath::SmoothStep(.5, .85, SunDotUp)) * .05));
				const FLinearColor White = Noon * FMath::Lerp(FLinearColor::White, FLinearColor(1.08f, 1.17f, 1.34f), static_cast<float>(FMath::RoundToDouble(20. * Yellow) * .05));
				if (!SunLight->CloudScatteredLuminanceScale.Equals(White))
				{
					SunLight->CloudScatteredLuminanceScale = White;
					SunLight->MarkRenderStateDirty();
				}
			}
			const float Direct = static_cast<float>(WeatherLight.Veil);
			// (Dust throws most of the light on forwards: a thin sheet of it takes little of the day away, where as much cloud would take all.)
			static const bool bFullDustShade = FParse::Param(FCommandLine::Get(), TEXT("PriorShade"));
			const bool bDustShade = !bFullDustShade && bCloudscape && ActiveWorld->Visual().Archetype == EPlanetArchetype::Desert;
			const float TargetStrength = bWantCloudShadows ? (bCloudscape ? (bDustShade ? .40f : .93f) : FMath::Lerp(CloudShadowFraction, .914f, Direct))*CloudShadowFade : 0.f;
			const float Penumbra = .5357f + Direct*4.83f;
			if (FMath::Abs(Penumbra-SunLight->LightSourceAngle) > .06f ||
				(Direct == 0.f && SunLight->LightSourceAngle != Penumbra))
			{
				SunLight->SetLightSourceAngle(Penumbra);
			}
			// (Under the new sky the cloud overhead shades the ground; the sun itself stays as bright for everything above it.)
			const float TargetLux = static_cast<float>(ClearSunLux * (bCloudscape ? 1. : WeatherLight.Sun) * SunGain);
			if (SpaceDaylight::RefreshSun(SunLight->Intensity, TargetLux, RainOrSnow == 0.))
			{
				SunLight->SetIntensity(TargetLux);
			}
			if (static_cast<bool>(SunLight->bCastCloudShadows) != bWantCloudShadows
				|| FMath::Abs(SunLight->CloudShadowStrength - TargetStrength) > 0.01f)
			{
				SunLight->bCastCloudShadows = bWantCloudShadows;
				SunLight->CloudShadowStrength = TargetStrength;
				SunLight->MarkRenderStateDirty();
			}
		}
	}
	// Meridian sits far from the atmosphere's +Z pole. Use the local
	// daylight for indirect illumination on its planet, fading back to
	// the inherited value on ascent and when leaving the system.
	static const bool bTestLocalSun = FParse::Param(FCommandLine::Get(), TEXT("LocalGroundSun"));
	static const bool bLocalSun = bTestLocalSun || (SpaceMeridianQuarters::FullDistricts() &&
		!FParse::Param(FCommandLine::Get(), TEXT("PriorMeridianDaylight")) &&
		!FParse::Param(FCommandLine::Get(), TEXT("PriorGroundSun")));
	static const bool bTraceSun = FParse::Param(FCommandLine::Get(), TEXT("TraceGroundSun"));
	if ((bLocalSun || bTraceSun) && ActiveWorld && Atmosphere && Sun)
	{
		if (UDirectionalLightComponent* Key = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
		{
			const bool bScope = IsHomeSystem() && (ActiveWorld == Planet.Get() ||
				(bTestLocalSun && ActiveWorld->SystemPlace == FSpaceSystem::Kharis));
			UpdateGroundSun(*Atmosphere->GetComponent(), *Key, *ActiveWorld, ActiveUpF, ActiveAltM,
				bScope, bLocalSun, bTraceSun, InheritedGroundSunMin);
		}
	}
	double PlanetLightLux = 0.;
	if (Fill)
	{
		// From the far side, and from over the active planet (which is the brightest thing in a ship's sky after the sun):
		// nothing in the air, where the sky's own light does this, and its full two parts in a hundred of the sun's
		// well clear of it. (-NoFill: without, to compare.)
		const planet::Vec3d FillUpPlanet = ActiveWorld ? planet::normalized(ActiveWorld->ToPlanetM(ViewCmNow)) : planet::normalized(ViewPlanetM);
		const planet::Vec3d Way = planet::normalized(FromSun * -0.75 + FillUpPlanet * 0.55 + planet::cross(FillUpPlanet, FromSun) * 0.35);
		static const bool bNoFill = FParse::Param(FCommandLine::Get(), TEXT("NoFill"));
		Fill->SetActorRotation(PlanetUnreal::Direction(Way).Rotation());
		PlanetLightLux = bNoFill ? 0. : 2200. * FMath::SmoothStep(15000.,60000.,ActiveAltM);
		// (A world is dark on its night side: there this lamp only grazed the land from the side.)
		if (ActiveWorld) { PlanetLightLux *= SpaceNightAir::FromBelow(SunDotUp, ActiveAltM, ActiveWorld->Terrain().radiusM()); }
		// -PlanetShine: as much as a sunlit world really throws back, a fifth of the sun and not a fiftieth, and from below. With shadows, or it would
		// come up through the floors of stations and cockpits.
		if (SpaceHullShine::Whole() > 0. && !bNoFill && ActiveWorld)
		{
			const bool bAir = ActiveWorld->Visual().Atmo.bHasAtmosphere;
			const double Shine = .7 * SpaceHullShine::Whole() * FMath::SmoothStep(15000.,60000.,ActiveAltM) *
				SpaceHullShine::GroundLux(ClearSunLux, ActiveAltM, ActiveWorld->Terrain().radiusM(), SunDotUp, bAir);
			const double Share = Shine / FMath::Max(Shine + PlanetLightLux, 1.);
			const planet::Vec3d Up = planet::normalized(FillUpPlanet * .92 + FromSun * -.25);
			Fill->SetActorRotation(PlanetUnreal::Direction(planet::normalized(Way * (1. - Share) + Up * Share)).Rotation());
			PlanetLightLux = FMath::Max(PlanetLightLux, Shine);
			ULightComponent* Lamp = Fill->GetLightComponent();
			Lamp->SetLightColor(FMath::Lerp(FLinearColor(.62f, .76f, 1.f), bAir ? FLinearColor(.84f, .92f, 1.f) : FLinearColor(1.f, .95f, .88f), static_cast<float>(Share)));
			const bool bShade = Shine > (Lamp->CastShadows ? 1500. : 3000.);
			if (static_cast<bool>(Lamp->CastShadows) != bShade) { Lamp->SetCastShadows(bShade); }
		}
	}
	if (Sky)
	{
		// Stars show in space, on airless worlds, and from an atmospheric world's ground at night; a daylit sky hides them.
		const bool bHasAtmo = ActiveWorld && ActiveWorld->Visual().Atmo.bHasAtmosphere;
		const double Night = 1.0 - FMath::SmoothStep(-0.15, 0.05, SunDotUp);
		double StarShow = bHasAtmo ? FMath::Max(FMath::SmoothStep(12000.0, 70000.0, ActiveAltM), Night) : 1.0;
		// Low over the sunlit ground of an airless world the eye is stopped down for the glare of the dust: the
		// stars are still there in a black sky, but faint, and the ground is not let burn out to white.
		double Glare = 0.0;
		if (NearWorld && !NearWorld->Visual().Atmo.bHasAtmosphere)
		{
			const double Day = FMath::SmoothStep(-0.1, 0.2, -FVector::DotProduct(NearWorld->UpAt(ViewCmNow), PlanetUnreal::Direction(FromSun)));
			Glare = Day * (1.0 - FMath::SmoothStep(4000.0, 60000.0, NearWorld->HeightAboveGroundM(ViewCmNow)));
		}
		StarShow *= 1.0 - 0.8 * Glare;
		// Beside a hull or a globe in full sun a camera shows few stars, and faint ones: the dome is drawn for eyes used to the dark.
		static const bool bPriorDome = FParse::Param(FCommandLine::Get(), TEXT("PriorOrbitMeter"));
		if (!bPriorDome && bHasAtmo) { StarShow *= FMath::Lerp(1.0, .20, FMath::SmoothStep(20000.0, 60000.0, ActiveAltM) * FMath::SmoothStep(-.30, -.05, SunDotUp)); }
		// (-SkyRepair: the stars and the sun's glow after sunset put right on every world, to compare.)
		static const bool bRepair = FParse::Param(FCommandLine::Get(), TEXT("SkyRepair"));
		// The giant is as bright by night as by day, but the eye is not: drawn for the open eye it would burn white. (A stop kept back, so that its bands show.)
		if (!bHasAtmo) { Sky->DimGiant(1.); }
		else
		{
			const double OpenEV = ComputeOutdoorMinExposureEV(FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(SunDotUp, -1., 1.))));
			Sky->DimGiant(FMath::Lerp(FMath::Pow(2., FMath::Min(OpenEV - 12.6, 0.) - Night), 1., SpaceLunar::Ramp(ActiveAltM, 20000., 60000.)));
		}
		if (bHasAtmo && SpaceNightAir::Stars())
		{
			StarShow *= SpaceNightAir::StarGain(ComputeOutdoorMinExposureEV(FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(SunDotUp, -1., 1.)))), ActiveAltM);
		}
		else if (bHasAtmo && (bOnArden || (bRepair && SpaceCloudscape::On())))
		{
			StarShow *= SpaceLunar::DomeScale(SunDotUp,ActiveAltM,bOnArden ? SpaceLunar::StarStops : 4.6);
		}
		if (ExposureVolume)
		{
			const FVector Eye = PlanetUnreal::Position(ViewPlanetM);
			// The meter is told to leave the black sky out of its reckoning. (Under a roof it goes by the room as
			// it would anywhere: the change comes over a second or so, as an eye's does going indoors.)
			if (Glare > 0.0)
			{
				FCollisionQueryParams Query(FName(TEXT("Roof")), true);
				Query.AddIgnoredActor(Ship);
				Glare *= GetWorld()->LineTraceTestByChannel(Eye, Eye + NearWorld->UpAt(Eye) * 9000.0, ECC_Visibility, Query) ? 0.0 : 1.0;
			}
			GlareNow = FMath::FInterpTo(GlareNow, Glare, DeltaSeconds, 2.5);

			// Sample overhead cover and eight directions to distinguish a
			// glass arcade or overhang from a deep interior. No per-frame fan
			// of complex traces when the viewer is standing still.
			static const bool bOldMeter = FParse::Param(FCommandLine::Get(), TEXT("LegacyMeter"));
			static const bool bWindows = !bOldMeter && !FParse::Param(FCommandLine::Get(), TEXT("PriorWindowMeter"));
			const FVector ThroughView = bAutoQACameraActive && Camera ? Camera->GetActorForwardVector() :
				(Player && Player->PlayerCameraManager ? Player->PlayerCameraManager->GetCameraRotation().Vector() :
				(Camera ? Camera->GetActorForwardVector() : FVector::ZeroVector));
			static const bool bUseDeckMeter = !bOldMeter &&
				!FParse::Param(FCommandLine::Get(), TEXT("PriorStationMeter"));
			static const bool bUseShade = !bOldMeter && !FParse::Param(FCommandLine::Get(), TEXT("PriorOutdoorMeter"));
			static const bool bDedicatedInteriorShowcase =
				FParse::Param(FCommandLine::Get(), TEXT("PlanetCityInteriorShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("PlanetShipInteriorShowcase"));
			// The ground meter follows a street's local height, including high
			// terraces. Only Meridian NEXT uses the waterfront daylight response.
			// Re-evaluate the site on travel. Command-line switches never change.
			static const bool bCityDaylight = SpaceMeridianQuarters::FullDistricts() &&
				!FParse::Param(FCommandLine::Get(), TEXT("PriorMeridianDaylight"));
			static const bool bTestHarbour = FParse::Param(FCommandLine::Get(), TEXT("HarbourDay"));
			static const bool bTestShade = FParse::Param(FCommandLine::Get(), TEXT("StreetShade"));
			static const bool bTestGround = FParse::Param(FCommandLine::Get(), TEXT("CityGroundMeter"));
			static const bool bTestFront = FParse::Param(FCommandLine::Get(), TEXT("CityFrontMeter"));
			static const bool bPlainCamera = FParse::Param(FCommandLine::Get(), TEXT("PlainCamera"));
			const bool bHarbourDay = bWindows && (bTestHarbour || (bCityDaylight && ActiveWorld == Planet.Get() &&
				IsValid(City.Get()) && City->SiteName() == TEXT("meridian_next_v2")));
			const bool bStreetShade = bWindows && (bHarbourDay || bTestShade);
			const bool bGroundMeter = bWindows && (bStreetShade || bTestGround);
			const bool bFrontMeter = bWindows && !bPlainCamera && (bStreetShade || bTestFront);
			static const bool bCourtHighlights=bWindows && FParse::Param(FCommandLine::Get(),TEXT("CourtHighlights"));
			struct FIndoorExposureState
			{
				TWeakObjectPtr<UWorld> World;
				double SmoothIndoor = 0.0;
				double TargetRoom = 0.0;
				double BrightOpening = 0., Opening = 0., ChamberDepth = 0.;
				double TargetFacade = 0., Facade = 0., TargetClose = 0., Close = 0.;
				bool bNearCity = false, bObserveFront = false;
				FVector LastForward = FVector::ZeroVector;
				double SmoothRoom = 0.0;
				double CabinGlass = 0.;
				double ProbeAge = 0.0;
				FVector LastProbeCm = FVector::ZeroVector;
				double KeySun = 0.0;
				double StreetFace = 0.;
				double Hull = 0.;
				double TargetHull = 0.;
				double Deck = 0., TargetDeck = 0.;
				double SunBlocked = 0., TargetBlocked = 0.;
				double SkyLoss = 0., TargetSkyLoss = 0.;
				FVector LastEyeCm = FVector::ZeroVector;
				bool bHasLastEye = false;
				int32 RoofVote = 0; // slanted rays, of sixteen, that found a roof where the one straight up did not
				int32 RoofHalf[2] = {-1, -1}, RoofLook = 0;
				double HeldRoom = 0., HeldFor = 0., FloorEV = -99.;
				SpaceDaylight::StreetEye Street;
				bool bSunOnEye = false;
				int32 ShadeAhead = -1, SunBearing = 0; // (for the log only)
			};
			static FIndoorExposureState IndoorState;
			if (IndoorState.World.Get() != GetWorld())
			{
				IndoorState = FIndoorExposureState();
				IndoorState.World = GetWorld();
			}

			const bool bTeleported = !IndoorState.bHasLastEye
				|| FVector::DistSquared(Eye, IndoorState.LastEyeCm) > 500.0 * 500.0;
			IndoorState.ProbeAge += DeltaSeconds;
			if (bTeleported || IndoorState.ProbeAge > .55 || (IndoorState.ProbeAge > .115 &&
				(FVector::DistSquared(Eye, IndoorState.LastProbeCm) > 38.0 * 38.0 ||
				(bWindows && (IndoorState.TargetRoom>.115 || IndoorState.bObserveFront) && ThroughView.Dot(IndoorState.LastForward) < .958))))
			{
				bool bInRoom = IsEyeInsideStreamedCityInterior(City.Get(), Eye);
				const ASpaceSite* NearInteriorSite = bInRoom ? City.Get() : SiteNear(Eye, 50000.0);
				bInRoom = bInRoom || (NearInteriorSite && NearInteriorSite != City.Get() &&
					IsEyeInsideStreamedCityInterior(NearInteriorSite, Eye));
				IndoorState.bNearCity = (bGroundMeter || bFrontMeter) && IsValid(NearInteriorSite) &&
					(NearInteriorSite->SiteName()==TEXT("meridian_next_v2") || NearInteriorSite->SiteName()==TEXT("mos_karran_v2"));
				const bool bNearStreet = SpaceDaylight::NearStreet(ActiveAltM,bGroundMeter && IndoorState.bNearCity,
					IndoorState.bNearCity ? .01*(Eye-NearInteriorSite->GetActorLocation()).Dot(NearInteriorSite->GetActorUpVector()) : 0.);
				IndoorState.TargetFacade = IndoorState.TargetClose = 0.;
				IndoorState.bObserveFront = false;
				FCollisionQueryParams RoofQuery(FName(TEXT("IndoorExposureRoof")), true);
				if (Walker) { RoofQuery.AddIgnoredActor(Walker); }
				if (Bike) { RoofQuery.AddIgnoredActor(Bike); }
				if (Ship && Ship->HasPilot()) { RoofQuery.AddIgnoredActor(Ship); }
				if (Dialogue.Speaker.IsValid()) { RoofQuery.AddIgnoredActor(Dialogue.Speaker.Get()); }
				const FVector StationUp = StationUpAt(Eye);
				const FVector Vertical = StationUp.IsZero() ? ActiveUpF : StationUp;
				IndoorState.TargetDeck = 0.;
				IndoorState.TargetHull = 0.;
				IndoorState.TargetBlocked = IndoorState.TargetSkyLoss = IndoorState.BrightOpening = 0.;
				IndoorState.bSunOnEye = ActiveWorld && ActiveUpF.Dot(PlanetUnreal::Direction(FromSun)) < -.018 && !GetWorld()->LineTraceTestByChannel(Eye, Eye - PlanetUnreal::Direction(FromSun) * 20000., ECC_Visibility, RoofQuery);
				IndoorState.ChamberDepth = 0.;
				IndoorState.LastForward=ThroughView;
				// Whoever stands in a strip of sun may look into a lane in shade: for the log, how many of three points 3, 6 and 10 m ahead are in
				// shade (of those in sight), and from where the sun comes in the site's own axes.
				static const bool bTraceAhead = FParse::Param(FCommandLine::Get(), TEXT("TraceExposure"));
				if (bTraceAhead && ActiveWorld && IndoorState.bNearCity)
				{
					const FVector Key = -PlanetUnreal::Direction(FromSun), Level = FVector::VectorPlaneProject(ThroughView, ActiveUpF).GetSafeNormal();
					IndoorState.ShadeAhead = 0;
					for (const double Ahead : {300., 600., 1000.})
					{
						const FVector Point = Eye + Level * Ahead;
						if (GetWorld()->LineTraceTestByChannel(Eye, Point, ECC_Visibility, RoofQuery)) { break; }
						IndoorState.ShadeAhead += 10 + (GetWorld()->LineTraceTestByChannel(Point, Point + Key * 20000., ECC_Visibility, RoofQuery) ? 1 : 0);
					}
					const FVector Local = NearInteriorSite->GetActorQuat().UnrotateVector(Key);
					IndoorState.SunBearing = FMath::RoundToInt32(FMath::RadiansToDegrees(FMath::Atan2(Local.Y, Local.X)));
				}
				if (!StationUp.IsZero() && PlanetLightLux > 0. && !bOldMeter)
				{
					// This source represents the large bright disk below the
					// station. A sealed cabin cannot receive its 2.2 klx through
					// the floor. Sample a cone around the light, not just the roof.
					const FVector Toward = -Fill->GetActorForwardVector();
					FVector U, V;
					Toward.FindBestAxisVectors(U,V);
					for (const FVector& D : {Toward,Toward+.39*U,Toward-.39*U,Toward+.39*V,Toward-.39*V})
					{
						if (GetWorld()->LineTraceTestByChannel(Eye, Eye + D*3300.,ECC_Visibility,RoofQuery))
						{
							IndoorState.TargetHull += .2;
						}
					}
				}
				bool bCanopy = GetWorld()->LineTraceTestByChannel(Eye, Eye + Vertical * 4500., ECC_Visibility, RoofQuery);
				if (bOldMeter || bDedicatedInteriorShowcase)
				{
					IndoorState.TargetRoom = bInRoom || bCanopy || bDedicatedInteriorShowcase ? 1. : 0.;
				}
				else
				{
					int32 Closed = 0;
					constexpr int32 Sides = 8;
					if (bCanopy || bInRoom || bNearStreet || !StationUp.IsZero())
					{
						FVector First, Second;
						Vertical.FindBestAxisVectors(First, Second);
						for (int32 Side = 0; Side < Sides; ++Side)
						{
							const double Bearing = UE_TWO_PI * Side / Sides;
							const FVector Direction = First * FMath::Cos(Bearing) + Second * FMath::Sin(Bearing);
							const FVector End = Eye + Direction * 1370. + Vertical * (Side % 2 == 0 ? 285. : 703.);
							Closed += GetWorld()->LineTraceTestByChannel(Eye, End, ECC_Visibility, RoofQuery) ? 1 : 0;
						}
					}
					// One ray straight up slipped out through every slit and skylight of a covered market: walls all round, no roof, and the picture
					// went dark by up to five stops for a second or two. So how much of what is overhead is roof? Sixteen rays, undersides only, and
					// a share, not yes or no: at an edge a vote went to and fro. Under open sky it is nothing, as before.
					static const bool bPriorRoofVote = FParse::Param(FCommandLine::Get(), TEXT("PriorRoofVote"));
					double Roofed = bCanopy ? 1. : 0.;
					IndoorState.RoofVote = 0;
					if (!bCanopy && !bPriorRoofVote && Closed > 0)
					{
						FVector First, Second;
						Vertical.FindBestAxisVectors(First, Second);
						// (Eight at each look, turn about: the other eight are those of the look before, a step back.)
						const int32 Turn = ++IndoorState.RoofLook & 1;
						const bool bBoth = bTeleported || IndoorState.RoofHalf[1 - Turn] < 0;
						for (int32 Half = 0; Half < 2; ++Half) { if (bBoth || Half == Turn) { IndoorState.RoofHalf[Half] = 0; } }
						for (int32 Ray = bBoth ? 0 : Turn; Ray < 16; Ray += bBoth ? 1 : 2)
						{
							const double Bearing = UE_TWO_PI * (Ray + .5) / 16., Aside = (Ray / 2) % 2 == 0 ? .30 : .75; // 17 and 37 degrees off
							FHitResult Under;
							IndoorState.RoofHalf[Ray % 2] += GetWorld()->LineTraceSingleByChannel(Under, Eye, Eye + (Vertical + (First * FMath::Cos(Bearing) + Second * FMath::Sin(Bearing)) * Aside) * 1900.,
								ECC_Visibility, RoofQuery) && Under.ImpactNormal.Dot(Vertical) < -.35 ? 1 : 0;
						}
						IndoorState.RoofVote = IndoorState.RoofHalf[0] + IndoorState.RoofHalf[1];
						Roofed = FMath::SmoothStep(3., 9., static_cast<double>(IndoorState.RoofVote));
						bCanopy = Roofed > .5;
					}
					else { IndoorState.RoofHalf[0] = IndoorState.RoofHalf[1] = -1; }
					IndoorState.TargetRoom = FMath::Lerp(SpaceDaylight::Enclosure(false, bInRoom, Closed, Sides), SpaceDaylight::Enclosure(true, bInRoom, Closed, Sides), Roofed);
					// Keep the same eight probes on the street. Inside the
					// chamber use the occupied volume and look far enough to
					// distinguish the back wall from the open waterfront door.
					const double Chamber = bNearStreet && bCanopy && IndoorState.bNearCity && StationUp.IsZero()
						&& !(Ship && Ship->HasPilot()) ? NearInteriorSite->ChamberDepthAt(Eye) : 0.;
					IndoorState.TargetRoom = FMath::Max(IndoorState.TargetRoom, .967*Chamber);
					if (bCourtHighlights) { IndoorState.ChamberDepth = Chamber; }
					// Behind the flight door the lamps set the level. (Two of the eight probes got out through the
					// windscreen whenever somebody opened that door, and the whole deck went dark by two stops.)
					static const bool bPriorDeckEye = FParse::Param(FCommandLine::Get(), TEXT("PriorDeckEye"));
					if (!bPriorDeckEye && Ship && !Ship->HasPilot() && Ship->IsBelowDecks(Eye)) { IndoorState.TargetRoom = FMath::Max(IndoorState.TargetRoom, .985); }
					if (bUseDeckMeter && !StationUp.IsZero() && bCanopy && !(Ship && Ship->HasPilot()))
					{
						const bool bDeckBelow = GetWorld()->LineTraceTestByChannel(Eye, Eye - Vertical*740., ECC_Visibility, RoofQuery);
						IndoorState.TargetRoom = SpaceDaylight::DeckEnclosure(IndoorState.TargetRoom, bCanopy, bDeckBelow);
						IndoorState.TargetDeck = bDeckBelow ? IndoorState.TargetRoom : 0.;
					}
					// Covered streets and open shop fronts can be dark even when
					// the window is directly across from a sunlit wall. Test the
					// part of the room actually framed by the camera, including
					// nearby surfaces facing the sun. Ignore the ship and stations.
					const bool bReadWindow = (bCanopy || bInRoom) && IndoorState.TargetRoom>.115;
					const bool bReadFront = bFrontMeter && IndoorState.bNearCity && !bInRoom && IndoorState.TargetRoom<.83;
					IndoorState.bObserveFront = bReadFront && bNearStreet && StationUp.IsZero() && !(Ship && Ship->HasPilot());
					if (bWindows && StationUp.IsZero() && ActiveWorld && bHasAtmo && (bReadWindow || bReadFront) &&
						bNearStreet && !(Ship && Ship->HasPilot()) &&
						ActiveUpF.Dot(PlanetUnreal::Direction(FromSun))<-.035 && FMath::Abs(ThroughView.Dot(Vertical))<.91)
					{
						const FVector Key = -PlanetUnreal::Direction(FromSun);
						const FVector Across = Vertical.Cross(ThroughView).GetSafeNormal();
						const FVector Above = ThroughView.Cross(Across);
						for (const double Lateral : {-.78,-.37,0.,.37,.78})
						{
							// Aim along the horizon on open streets. A downward
							// ray from eye height otherwise sees asphalt after just 17 m.
							for (const double Height : {bReadWindow ? -.093 : .025,.203})
							{
								const FVector Direction = (ThroughView + Lateral*Across + Height*Above).GetSafeNormal();
								FHitResult Surface;
								const double Weight = FMath::Abs(Lateral)>.67 ? .085 : .11;
								const double WindowReach = 2410. + 2070. * Chamber;
								const bool bHit = GetWorld()->LineTraceSingleByChannel(Surface,Eye,
									Eye+Direction*(bReadFront ? 6400. : WindowReach),ECC_Visibility,RoofQuery);
								const bool bPane = bReadWindow && bHit && Surface.Distance<=WindowReach;
								const bool bFace = bReadFront && bHit && Surface.Distance>50. &&
									Surface.GetActor()==NearInteriorSite && Surface.ImpactNormal.Dot(Vertical)<.78;
								bool bInSun = false;
								if (((bPane && Surface.Distance>120.) || bFace) && Surface.ImpactNormal.Dot(Key)>.10)
								{
									const FVector Wall=Surface.ImpactPoint+Surface.ImpactNormal*3.;
									bInSun = !GetWorld()->LineTraceTestByChannel(Wall,Wall+Key*18500.,ECC_Visibility,RoofQuery);
								}
								if (bReadWindow && (!bPane || (Surface.Distance>120. && bInSun)))
								{
									// Through the 12 m opening the foreground can be
									// 25 m from daylight. Keep some adaptation on
									// the chamber and use local exposure on the sky.
									IndoorState.BrightOpening+=Weight*(1.-.63*Chamber+.48*IndoorState.ChamberDepth);
								}
								if (bFace && !bInSun)
								{
									IndoorState.TargetFacade += Weight*SpaceDaylight::StreetWeight(Surface.Distance,false);
									IndoorState.TargetClose += Weight*(bReadWindow ? 1. : SpaceDaylight::StreetWeight(Surface.Distance,true));
								}
							}
						}
					}
					// Sample the direct key at the existing roof-probe cadence.
					// Never switch to a dark interior calibration under a lone awning.
					if (bUseShade && StationUp.IsZero() && ActiveWorld && bHasAtmo &&
						bNearStreet && ActiveUpF.Dot(PlanetUnreal::Direction(FromSun)) < -.018 && (bCanopy || Closed) &&
						!bInRoom && !(Ship && Ship->HasPilot()))
					{
						IndoorState.TargetSkyLoss = FMath::Min(1., double(Closed)/Sides + (bCanopy ? .29 : 0.));
						const FVector Key = -PlanetUnreal::Direction(FromSun);
						const FVector SideRay = Vertical.Cross(Key).GetSafeNormal();
						for (double Lateral : {-56.,0.,56.})
						{
							const FVector Point = Eye + SideRay*Lateral;
							if (GetWorld()->LineTraceTestByChannel(Point,Point+Key*18500.,ECC_Visibility,RoofQuery))
							{
								IndoorState.TargetBlocked += 1./3.;
							}
						}
					}
				}
				IndoorState.ProbeAge = 0.;
				IndoorState.LastProbeCm = Eye;
			}
			if (bFrontMeter)
			{
				IndoorState.Facade = bTeleported ? IndoorState.TargetFacade : SpaceDaylight::SettleStreetFace(
					IndoorState.Facade,IndoorState.TargetFacade,DeltaSeconds);
				IndoorState.Close = bTeleported ? IndoorState.TargetClose : SpaceDaylight::SettleStreetFace(
					IndoorState.Close,IndoorState.TargetClose,DeltaSeconds);
			}
			IndoorState.Opening = bTeleported ? IndoorState.BrightOpening :
				FMath::FInterpTo(IndoorState.Opening,IndoorState.BrightOpening,DeltaSeconds,
					IndoorState.BrightOpening>IndoorState.Opening ? 5.1 : 2.9);
			// Under a slit in the roof one is still under the roof: what was found is kept for two seconds, then given up slowly. Whoever stands in
			// the sun is out, and nothing is kept.
			static const bool bRoofMemory = !FParse::Param(FCommandLine::Get(), TEXT("PriorRoofMemory"));
			if (!bRoofMemory || bTeleported || IndoorState.bSunOnEye || !IndoorState.bNearCity) { IndoorState.HeldRoom = IndoorState.TargetRoom; IndoorState.HeldFor = 0.; }
			else { SpaceDaylight::HoldRoof(IndoorState.HeldRoom, IndoorState.HeldFor, IndoorState.TargetRoom, DeltaSeconds); }
			IndoorState.SmoothRoom = bTeleported ? IndoorState.TargetRoom :
				FMath::FInterpTo(IndoorState.SmoothRoom, IndoorState.HeldRoom, DeltaSeconds, 3.0);
			IndoorState.SmoothIndoor = bOldMeter ? IndoorState.SmoothRoom :
				SpaceDaylight::SkyAttenuation(IndoorState.SmoothRoom);
			IndoorState.SunBlocked = bTeleported ? IndoorState.TargetBlocked :
				FMath::FInterpTo(IndoorState.SunBlocked,IndoorState.TargetBlocked,DeltaSeconds,
					IndoorState.TargetBlocked < IndoorState.SunBlocked ? 4.2 : 1.85);
			IndoorState.SkyLoss = bTeleported ? IndoorState.TargetSkyLoss :
				FMath::FInterpTo(IndoorState.SkyLoss,IndoorState.TargetSkyLoss,DeltaSeconds,2.4);
			IndoorState.Deck = bTeleported ? IndoorState.TargetDeck :
				FMath::FInterpTo(IndoorState.Deck, IndoorState.TargetDeck, DeltaSeconds, 3.);
			IndoorState.Hull = bTeleported ? IndoorState.TargetHull :
				FMath::FInterpTo(IndoorState.Hull,IndoorState.TargetHull,DeltaSeconds,4.);
			if (IndoorState.Hull > .001 && !bOldMeter)
			{
				PlanetLightLux *= SpaceDaylight::HullTransmission(IndoorState.Hull,IndoorState.SmoothRoom);
			}
			IndoorState.LastEyeCm = Eye;
			IndoorState.bHasLastEye = true;

			static const bool bShowcaseOwnsExposure =
				FParse::Param(FCommandLine::Get(), TEXT("PlanetDiegeticScreenShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("PlanetLightingShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("PlanetNpcLivingShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("PlanetCombatShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("PlanetShipSystemsShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("PlanetSpaceOpsShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("PlanetPlayerShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("PlanetWorldLifeShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("WorldLifeShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("NpcAlignmentShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("PlanetWeatheringParityShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("WeatheringParityShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("PlanetAnimGymShowcase"))
				|| FParse::Param(FCommandLine::Get(), TEXT("AnimGymShowcase"));
			if (!bShowcaseOwnsExposure)
			{
				// Smooth sun-elevation-driven outdoor EV100 floor (never hard-clamped at 12.6 at dusk/night).
				const double SinSunElev = FMath::Clamp(-FVector::DotProduct(ActiveUpF, PlanetUnreal::Direction(FromSun)), -1.0, 1.0);
				const double SunElevDeg = FMath::RadiansToDegrees(FMath::Asin(SinSunElev));
				double SurfaceOutdoorMinEV = ComputeOutdoorMinExposureEV(SunElevDeg);
				// Volcanic obsidian worlds (Cinder) have very dark basalt albedo (0.03-0.06) and blazing
				// incandescent lava channels; keep a higher daylight EV floor so AutoExposure preserves
				// dramatic pitch-black obsidian rather than over-exposing dark basalt into chalky grey.
				if (ActiveWorld && ActiveWorld->Visual().Archetype == EPlanetArchetype::Volcanic && SunElevDeg > 4.0)
				{
					const double VolcanicDayBlend = FMath::SmoothStep(4.0, 12.0, SunElevDeg);
					SurfaceOutdoorMinEV = FMath::Max(SurfaceOutdoorMinEV, FMath::Lerp(9.5, 12.6, VolcanicDayBlend));
				}
				else if (ActiveWorld && ActiveWorld->Visual().Archetype == EPlanetArchetype::Desert && SunElevDeg > 6.0)
				{
					// Preserve Kharis's rich golden-hour shadow contrast and deep terracotta redrock mesas.
					const double DesertDayBlend = FMath::SmoothStep(6.0, 14.0, SunElevDeg);
					SurfaceOutdoorMinEV = FMath::Max(SurfaceOutdoorMinEV, FMath::Lerp(9.8, 12.2, DesertDayBlend));
				}
				// In high orbit (> 20-60 km), blend gently toward orbital daylight floor so sunlit planets stay crisp.
				const double OrbitBlend = FMath::SmoothStep(20000.0, 60000.0, ActiveAltM);
				const FVector ViewForward = ThroughView;
				static const bool bPriorCabin = FParse::Param(FCommandLine::Get(),TEXT("PriorCabinMeter"));
				const double PaneAim = !bOldMeter && !bPriorCabin && StarlingRoute && Walker
					? StarlingRoute->ForwardAlignment(Walker,ViewForward) : -1.;
				const double PaneTarget = SpaceDaylight::CabinPane(PaneAim,ActiveAltM);
				IndoorState.CabinGlass = bTeleported ? PaneTarget : FMath::FInterpTo(
					IndoorState.CabinGlass,PaneTarget,DeltaSeconds,PaneTarget>IndoorState.CabinGlass ? 9. : 3.7);
				const double Pane = IndoorState.CabinGlass;
				static const bool bPriorLimb = FParse::Param(FCommandLine::Get(),TEXT("PriorLimbMeter"));
				const double OpenSky = (!bOldMeter && ActiveWorld && bHasAtmo)
					? 1.-IndoorState.SmoothIndoor*(1.-Pane) : 0.;
				const double Radius = ActiveWorld ? ActiveWorld->Terrain().radiusM() : 0.;
				const double Aim = -ViewForward.Dot(ActiveUpF);
				const double Limb = !bPriorLimb && OpenSky>0. ? OpenSky * SpaceDaylight::LimbMeter(
					ActiveAltM,Radius,Aim,SinSunElev,-ViewForward.Dot(PlanetUnreal::Direction(FromSun))) : 0.;
				const double Disc = FMath::Max(.81*Limb,OpenSky * SpaceDaylight::DiscMeter(ActiveAltM,Radius,Aim,SinSunElev));
				const bool Sand = ActiveWorld && ActiveWorld->Visual().Archetype==EPlanetArchetype::Desert;
				// Out of the air a sunlit hull is as bright as a street at noon, and the black round it must not open the eye
				// four stops past it. In the seat the cabin needs some of that; in the planet's shadow all of it.
				static const bool bPriorOrbit = FParse::Param(FCommandLine::Get(),TEXT("PriorOrbitMeter"));
				// Pale paint in 100,000 lux clips below 14.7. From the seat only when the view is the seat's: a film's or the
				// fleet map's camera looks at hulls from outside while somebody still sits at the stick.
				const AActor* const Seen = Player ? Player->GetViewTarget() : nullptr;
				const bool bFromSeat = Ship && Ship->HasPilot() && !Ship->IsThirdPersonCamera() && (Seen == Ship || Seen == Walker);
				// And from the seat too when a sunlit hull fills part of the window: the eye goes by what it looks at, not by the cabin.
				static double HullsInView = 0., HullsSeen = 0., HullsNextS = 0.;
				if (const double Now = GetWorld()->GetTimeSeconds(); OrbitBlend > 0. && (bFromSeat || IndoorState.SmoothRoom > .3) && (Now > HullsNextS || Now < HullsNextS - 1.))
				{
					HullsSeen = SpaceShipMeter::InView(GetWorld(), Eye, ViewForward, Ship);
					HullsNextS = Now + .25;
				}
				HullsInView = bTeleported ? HullsSeen : FMath::FInterpTo(HullsInView, HullsSeen, DeltaSeconds, 1.6);
				// 4.3 was made for white paint; grey stations and dark hulls stood nearly black in full sun beside it. At 2.4 they have form and the
				// white hull still holds (brightest hundredth 191 of 255). The seat keeps its 2.9. -SpaceEye=4.3 is the old way.
				static const double OutsideStops = [] { float Told = 2.4f; FParse::Value(FCommandLine::Get(), TEXT("SpaceEye="), Told); return FMath::Clamp(static_cast<double>(Told), 1.5, 4.3); }();
				const double SunlitHull = bPriorOrbit ? 0. : FMath::SmoothStep(-.30,-.05,SinSunElev) * (bFromSeat ? FMath::Lerp(2.9, FMath::Max(2.9, OutsideStops), HullsInView) : OutsideStops);   // (the meter's own bias opens a stop again)
				const double OutdoorMinEV = FMath::Lerp(SurfaceOutdoorMinEV, 11.8 + FMath::Max(1.94*Disc + (Sand ? 1.1 : 0.)*Limb, SunlitHull), OrbitBlend);
				FSpaceSeatLevel::Outside(OutdoorMinEV);

				FPostProcessSettings& Meter = ExposureVolume->Settings;
				// A speaker can stand in direct sun while the viewer is under a
				// canopy. Meter that face instead of widening exposure for the
				// shadowed wall behind it. Fade back to normal when they move.
				const double Day = (1.0 - OrbitBlend) * FMath::SmoothStep(.018, .32, SinSunElev);
				UpdatePortraitLighting(Eye, -PlanetUnreal::Direction(FromSun), Day * (1. - .5*WeatherLight.Veil) * SpaceCloudscape::DustLight(),
					IndoorState.SmoothRoom, DeltaSeconds, bTeleported);
				double SunlitFace = 0.0;
				const ASpaceNpc* Person = Dialogue.Speaker.Get();
				if (!Person && Walker && !bAutoQACameraActive)
				{
					// Cover the instant before F, when a clerk is already
					// framed by the service window. Ignore off-axis passers-by.
					const ASpaceNpc* Clerk = Cast<ASpaceNpc>(Walker->FocusTarget());
					if (Clerk && Clerk == PortraitSubject.Get()
						&& FVector::DistSquared(Eye, Clerk->GetActorLocation()) <= FMath::Square(330.))
					{
						Person = Clerk;
					}
				}
				if (Person && Day > .01 && !bOldMeter)
				{
					FCollisionQueryParams Query(TEXT("SpeakerMeter"), true, Person);
					if (Walker) { Query.AddIgnoredActor(Walker); }
					const FVector At = Person->TalkPoint() + Person->GetActorUpVector() * 6.;
					const FVector ToSun = -PlanetUnreal::Direction(FromSun);
					if (!GetWorld()->LineTraceTestByChannel(At, At + ToSun * 20000.0, ECC_Visibility, Query))
					{
						const double FacingSun = FVector::DotProduct(ToSun, (Eye - At).GetSafeNormal());
						SunlitFace = SpaceDaylight::KeyOnFace(FacingSun);
					}
				}
				static const bool bStreetMeter = !FParse::Param(FCommandLine::Get(),TEXT("PriorStreetMeter"));
				double Reading = 0.;
				// Reuse the incident light and visibility probes on the current
				// subject. PortraitSubject can linger while a fill fades away.
				if (!bOldMeter && bStreetMeter && Day > .01 && BounceTargetCd>1.)
				{
					if (const auto* Nearby = Cast<ASpaceNpc>(PortraitSubject.Get()))
					{
						const FVector Ray = Nearby->TalkPoint() - Eye;
						const FVector Sight = Ray.GetSafeNormal();
						Reading = SpaceDaylight::StreetFace(PortraitKey, Sight.Dot(ViewForward),
							-Sight.Dot(Nearby->GetActorForwardVector()), Ray.Size());
					}
				}
				IndoorState.StreetFace = bTeleported ? Reading : SpaceDaylight::SettleStreetFace(
					IndoorState.StreetFace, Reading, DeltaSeconds);
				SunlitFace = FMath::Max(SunlitFace, IndoorState.StreetFace);
				IndoorState.KeySun = bTeleported ? SunlitFace : FMath::FInterpTo(IndoorState.KeySun,
					SunlitFace, DeltaSeconds, SunlitFace > IndoorState.KeySun ? 7.0 : 3.6);
				const double Room = IndoorState.SmoothRoom;
				const double Portrait = IndoorState.KeySun * WeatherLight.Sun;
				const auto Shade = SpaceDaylight::OpenShade(IndoorState.SkyLoss,IndoorState.SunBlocked,
					Room,bUseShade ? Day*FMath::SmoothStep(0.,.10,IndoorState.SkyLoss) : 0.,WeatherLight.Veil,Portrait);
				const double ExposureFloor = bOldMeter ? FMath::Lerp(OutdoorMinEV, IndoorMinExposureEV, Room)
					: SpaceDaylight::MinEV(OutdoorMinEV - Day * WeatherLight.EyeEV - .68*Shade.Stops, IndoorMinExposureEV, Room, Day, Portrait);
				const auto Daylight = SpaceDaylight::DayWindow(ExposureFloor, OutdoorMinEV-Day*WeatherLight.EyeEV,
					Room, IndoorState.Opening, Day, WeatherLight.Veil, Portrait);
				const auto Window = SpaceDaylight::HallOpening(Daylight, IndoorState.ChamberDepth, IndoorState.Opening, Day);
				const auto Front = bFrontMeter && IndoorState.bNearCity && !(Ship && Ship->HasPilot()) ? SpaceDaylight::FrontMeter(
					IndoorState.Facade,Room,IndoorState.Opening,Day,WeatherLight.Veil,Portrait,Window.FloorEV,IndoorMinExposureEV,IndoorState.Close)
					: SpaceDaylight::FrontReading{};
				Meter.AutoExposureMinBrightness = static_cast<float>(SpaceDaylight::CabinFloor(
					bWindows ? Window.FloorEV - Front.LowerEV : ExposureFloor,Pane));
				// Under a cabin's roof in space the floor above is the cabin's alone, whatever the window shows: a sunlit hull beside it was
				// eight stops over and pure white, and the dust between the stars as bright as the lamps. The hull in the window takes the
				// floor up with it, and what is left between the two is taken in locally further down.
				static const bool bPriorHulls = FParse::Param(FCommandLine::Get(),TEXT("PriorHullMeter"));
				static bool bOneEyeAboard = false;
				const double AboardInSpace = bOldMeter || bPriorHulls || bPriorOrbit ? 0. : OrbitBlend * Room;
				const double HullOutside = AboardInSpace * HullsInView * FMath::SmoothStep(-.30,-.05,SinSunElev);
				if (AboardInSpace > 0.)
				{
					const double Floor = Meter.AutoExposureMinBrightness + 1.1 * AboardInSpace;
					Meter.AutoExposureMinBrightness = static_cast<float>(FMath::Lerp(Floor, FMath::Max(Floor, OutdoorMinEV - 3.), HullOutside));
				}
				// Aboard a ship with one eye the cabin's never opens more than half a stop past the seat's; her lamps make up the rest (SpaceOneEye.h).
				// (Who steps out keeps it until the roof is gone from over them, or the floor would dip on the ramp.)
				{
					const double SeatEV = SpaceOneEye::SeatEV(SurfaceOutdoorMinEV + .68*Day, OrbitBlend, bPriorOrbit ? 0. : FMath::SmoothStep(-.30,-.05,SinSunElev), Day*WeatherLight.EyeEV);
					const bool bOneEye = !bOldMeter && Ship && FSpaceSeatLevel::OneEye(*Ship);
					bOneEyeAboard = bOneEye && (Ship->IsInCabin(Eye) || (bOneEyeAboard && !bTeleported && Room > .05));
					FSpaceSeatLevel::Aboard(SeatEV, Day, bOneEyeAboard, bTeleported);
					if (bOneEyeAboard) { Meter.AutoExposureMinBrightness = static_cast<float>(SpaceOneEye::CabinEV(Meter.AutoExposureMinBrightness, SeatEV, Day, Room, FSpaceSeatLevel::Give())); }
				}
				// Between houses the least brightness moves with the roof alone: half a stop a second up; one down, more the
				// further it still has to go: who walks into a dark hall has to see. Out in the sun it is free, and the
				// meter itself still follows a bright picture as fast as ever.
				if (!bRoofMemory || bTeleported || IndoorState.bSunOnEye || !IndoorState.bNearCity || (Ship && Ship->HasPilot()) || IndoorState.FloorEV < -90.)
				{
					IndoorState.FloorEV = Meter.AutoExposureMinBrightness;
				}
				else
				{
					const double Left = Meter.AutoExposureMinBrightness - IndoorState.FloorEV;
					IndoorState.FloorEV += FMath::Clamp(Left, -FMath::Max(1., -Left) * DeltaSeconds, .5 * DeltaSeconds);
					Meter.AutoExposureMinBrightness = static_cast<float>(IndoorState.FloorEV);
				}
				// How many stops the eye may open in a street in shade, at the most. (-ShadeEye=0: as before.)
				static const double ShadeEye = []() { float V = 2.2f; FParse::Value(FCommandLine::Get(), TEXT("ShadeEye="), V); return static_cast<double>(FMath::Clamp(V, 0.f, 4.f)); }();
				if (ShadeEye > 0.)
				{
					FSpaceEyeReading::Begin();
					const bool bStreet = !bOneEyeAboard && IndoorState.bNearCity && ActiveWorld && bHasAtmo && !(Ship && (Ship->HasPilot() || Ship->IsBelowDecks(Eye)));
					const double Share = bStreet ? FMath::SmoothStep(0., .5, Day) * (1. - FMath::SmoothStep(.35, .75, Portrait)) : 0.; // a sunlit face close by keeps its light
					IndoorState.Street.Look(Meter.AutoExposureMinBrightness - Meter.AutoExposureBias - FSpaceEyeReading::Scene(), Room, ShadeEye, Share, DeltaSeconds, bTeleported);
					FSpaceEyeReading::Opened = IndoorState.Street.Opened;
					Meter.AutoExposureMinBrightness -= static_cast<float>(IndoorState.Street.Opened);
				}
				// -EveningEye=2.7: between houses at a low sun the eye opened until the shaded street was as light as at noon: the sky went white and
				// the town pale. The least brightness then lies so many stops higher, most of all from sunset to five degrees; off until seen as a pair.
				static const double EveningEye = []() { float V = 0.f; FParse::Value(FCommandLine::Get(), TEXT("EveningEye="), V); return static_cast<double>(FMath::Clamp(V, 0.f, 4.f)); }();
				if (EveningEye > 0. && IndoorState.bNearCity && ActiveWorld && bHasAtmo && !(Ship && (Ship->HasPilot() || Ship->IsBelowDecks(Eye))))
				{
					const double Low = FMath::SmoothStep(-6., 0., SunElevDeg) * (1. - FMath::SmoothStep(5., 11., SunElevDeg)) * (1. - Room) * (1. - OrbitBlend);
					Meter.AutoExposureMinBrightness = FMath::Max(Meter.AutoExposureMinBrightness, static_cast<float>(FMath::Lerp(static_cast<double>(Meter.AutoExposureMinBrightness), OutdoorMinEV + EveningEye, Low)));
				}
				// Preserve the daylight slats of the skylight on the floor and
				// fabric while retaining the low end in enclosed corridors.
				static const bool bSoftDeck = !FParse::Param(FCommandLine::Get(),TEXT("PriorDeckHighlights"));
				const double DeckRollOff = bSoftDeck ? IndoorState.Deck : 0.;
				if (!bOldMeter)
				{
					// Compress bright windows locally without dimming the furniture
					// and people immediately inside a sun-facing doorway.
					const double Transition = FMath::Clamp(FMath::Max3(Room, IndoorState.Deck, Portrait) + Shade.Stops, 0., 1.);
					const double Bright = 1. - .27*Transition - Day*(.21*Room + .085*Portrait)
						- Shade.HighlightRoll - .137*IndoorState.Deck - .096*DeckRollOff - Window.Compress;
					const double Dark = 1. - .21*Transition - Day*(.076*Room + .043*Portrait)
						- Shade.ShadowLift - .108*IndoorState.Deck - Window.ShadowLift - Front.ShadowLift;
					// In the seat in orbit the eye is set for the hulls outside; the cabin round it is lifted locally instead.
					const double SeatInOrbit = bFromSeat && !bPriorOrbit ? OrbitBlend : 0.;
					const double AfterDark = Evening.Night * (1. - .84*Room);
					Meter.LocalExposureHighlightContrastScale = static_cast<float>(FMath::Lerp(FMath::Clamp(Bright-.19*AfterDark, .08, 1.), .42, HullOutside));
					const double LowerContrast = bStreetShade && bFrontMeter && IndoorState.bNearCity
						? SpaceDaylight::FacadeContrast(IndoorState.Facade,Room,Pane,Portrait,Day,Dark) : Dark;
					Meter.LocalExposureShadowContrastScale = static_cast<float>(FMath::Clamp(LowerContrast-.27*AfterDark-.30*SeatInOrbit-.25*HullOutside, .18, 1.));
				}
				// Include bright windows and doorways without letting a small
				// emissive sign or the solar disc darken the entire room.
				const double Shoulders = bOldMeter ? 0. : Day * (.57 + .43 * IndoorState.SmoothIndoor);
				Meter.AutoExposureLowPercent = static_cast<float>(FMath::Lerp(35.0, 56.0, GlareNow) + 15.0 * Shoulders + 22.*Disc);
				Meter.AutoExposureHighPercent = static_cast<float>(FMath::Lerp(82.0, 90.0, GlareNow) + (9.0 * Shoulders + 11.*Disc) * (1.0 - GlareNow));
				Meter.bOverride_AutoExposureBias = !bOldMeter;
				if (!bOldMeter) { Meter.AutoExposureBias = static_cast<float>(1.0 - Day * (.28 - .18 * Room + .16 * Portrait) - .53*Disc + .32*Shade.Stops + .19 * IndoorState.Deck - .123 * DeckRollOff + Window.Bias - .36*Pane); }
				static const bool bAuditLight = FParse::Param(FCommandLine::Get(),TEXT("TraceExposure"));
				// (-TraceExposureEvery=4: a dip of a third of a second falls between two lines otherwise.)
				static const int32 AuditEvery = []() { int32 N = 60; FParse::Value(FCommandLine::Get(),TEXT("TraceExposureEvery="),N); return FMath::Max(1, N); }();
				if (bAuditLight) { FSpaceEyeReading::Begin(); }
				if (bAuditLight && (GFrameCounter % AuditEvery)==0)
				{
					UE_LOG(LogTemp,Display,TEXT("[eye] exposure=%.2f scene=%.2f stops, floor=%.2f bias=%.2f roof=%.2f key=%.2f vote=%d sun=%d blocked=%.2f skyloss=%.2f ahead=%d of %d in shade, sun from %d high %.0f"),
						FSpaceEyeReading::Stops(),FSpaceEyeReading::Scene(),Meter.AutoExposureMinBrightness,Meter.AutoExposureBias,Room,Portrait,IndoorState.RoofVote,IndoorState.bSunOnEye,IndoorState.SunBlocked,IndoorState.SkyLoss,
						IndoorState.ShadeAhead < 0 ? 0 : IndoorState.ShadeAhead % 10, IndoorState.ShadeAhead < 0 ? 0 : IndoorState.ShadeAhead / 10, IndoorState.SunBearing, SunElevDeg);
					FSpaceSeatLevel::Trace();
					UE_LOG(LogTemp,Display,TEXT("[meter] roof=%.2f deck=%.2f hull=%.2f planet=%.0flx min=%.2f bias=%.2f disc=%.2f window=%.2f raw=%.2f pane=%.2f aim=%.2f limb=%.2f street=%.3f key=%.3f hulls=%.2f seat=%d"),
						Room,IndoorState.Deck,IndoorState.Hull,PlanetLightLux,Meter.AutoExposureMinBrightness,Meter.AutoExposureBias,Disc,IndoorState.Opening,ExposureFloor,Pane,PaneAim,Limb,IndoorState.StreetFace,Portrait,HullsInView,bFromSeat);
					if (bGroundMeter || bFrontMeter)
					{
						UE_LOG(LogTemp,Display,TEXT("[city-meter] opened=%.2f gap=%.2f ground=%d front=%d enabled=%d radial=%.1f area=%.3f smooth=%.3f close=%.3f lower=%.3f lift=%.3f dark=%.3f blocked=%.2f sky=%.2f"),
							IndoorState.Street.Opened,IndoorState.Street.Gap,bGroundMeter,bFrontMeter,IndoorState.bObserveFront,ActiveAltM,IndoorState.TargetFacade,IndoorState.Facade,
							IndoorState.Close,Front.LowerEV,Front.ShadowLift,Meter.LocalExposureShadowContrastScale,IndoorState.SunBlocked,IndoorState.SkyLoss);
					}
				}
				// The camera meter adapts to dark rooms. Keep daylight outside
				// the same when crossing a threshold or looking through glass.
				if (SkyLight)
				{
					if (USkyLightComponent* SkyComp = SkyLight->GetLightComponent())
					{
						const bool bActiveDesert = ActiveWorld && ActiveWorld->Visual().Archetype == EPlanetArchetype::Desert;
						const float ExteriorSky = !bHasAtmo
							? ExteriorSkyIntensityAirless
							: (bActiveDesert ? ExteriorSkyIntensityDesert : ExteriorSkyIntensityTemperate);
						float ShadeGain = 1.f, StreetTint = 0.f;
						static const float SkyBounce = []()
						{
							float Value=0.f; // (0: as the place asks. -SkyBounce=1 is the plain sky of before.)
							FParse::Value(FCommandLine::Get(),TEXT("SkyBounce="),Value);
							return Value;
						}();
						double SkyScale = SkyBounce>0.f ? SkyBounce : 1.;
						if (bHarbourDay && SkyBounce<=0.f && bHasAtmo && ActiveWorld==Planet.Get() && City &&
							City->SiteName()==TEXT("meridian_next_v2") && ActiveAltM<2400.)
						{
							const FVector Local = ASpaceSite::SiteMetersFromLocalCm(
								City->GetActorTransform().InverseTransformPositionNoScale(Eye),true);
							SkyScale=SpaceDaylight::HarbourSky(Local.X,Local.Y,Local.Z,WeatherLight.Veil);
						}
						// -CityShadeTint=.5: shade less blue in the streets of Port Meridian by day, and nowhere else. (0: as before.) The colour goes the
						// same way as the strength, without a new capture of the sky, so it may change in every frame.
						static const float CityTint = []() { float V = 0.f; FParse::Value(FCommandLine::Get(), TEXT("CityShadeTint="), V); return FMath::Clamp(V, 0.f, 1.5f); }();
						if (CityTint > 0.f && bHasAtmo && ActiveWorld==Planet.Get() && City && City->SiteName()==TEXT("meridian_next_v2"))
						{
							const FVector Local = ASpaceSite::SiteMetersFromLocalCm(City->GetActorTransform().InverseTransformPositionNoScale(Eye),true);
							StreetTint = CityTint * static_cast<float>(Day * SpaceDaylight::MeridianStreets(Local.X,Local.Y,Local.Z));
						}
						if (bHasAtmo)
						{
							const FLinearColor Colour = ExteriorSkyColour(bActiveDesert, ShadeGain, StreetTint);
							static bool bTinted = false;
							if ((StreetTint > 0.f || bTinted) && SkyComp->LightColor != Colour.ToFColor(true)) { SkyComp->SetLightColor(Colour); }
							bTinted = StreetTint > 0.f;
						}
						if (SkyBounce<=0.f && bHasAtmo) { SkyScale=SpaceDaylight::GroundSky(SkyScale); }
						const double ReturnLight = Evening.Night>0. && City
							? std::exp2(SpaceLunar::HarbourStops * Evening.Night * HarbourLights(City,ViewCmNow,WeatherLight.Veil)) : 1.;
						const float ClearSky = ExteriorSky * ShadeGain * static_cast<float>(WeatherLight.Sky * ReturnLight * SpaceCloudscape::DustLight() *
							SpaceDaylight::SkyGain(SkyScale,Day,ActiveAltM-FVector::Dist(ViewCmNow,SkyFromCm)*.01,bHasAtmo));
						// What is left of those gains under a closed sky of cloud, once the captured sky sees the whole of it: in the open as much light
						// as before, under trees less, or a wood in cloud is paler than one in the sun. (-CloudSky=.4, or =open,wood: other values.)
						static const FVector2f CloudSky = []()
						{
							const bool bWhole = SpaceCloudscape::WholeCapture();
							FVector2f V(bWhole ? .7f : 1.f, bWhole ? .4f : 1.f); FString Text, Open, Wood;
							if (FParse::Value(FCommandLine::Get(), TEXT("CloudSky="), Text, false))
							{
								if (Text.Split(TEXT(","), &Open, &Wood)) { V = FVector2f(FCString::Atof(*Open), FCString::Atof(*Wood)); }
								else { V = FVector2f(FCString::Atof(*Text)); }
							}
							return V;
						}();
						static double Overhead = 0., Trees = 0.;
						const double Above = ActiveWorld && bHasAtmo && ActiveAltM < 12000. ? SpaceCloudscape::Overhead(*ActiveWorld, ViewCmNow) : 0.;
						Overhead = bTeleported ? Above : FMath::FInterpTo(Overhead, Above, DeltaSeconds, .4);
						if (CloudSky.X != CloudSky.Y && Overhead > .05)
						{
							const double Now = ActiveWorld && bHasAtmo && ActiveAltM < 12000. ? SpaceCloudscape::UnderTrees(*ActiveWorld, ViewCmNow, bTeleported) : 0.;
							Trees = bTeleported ? Now : FMath::FInterpTo(Trees, Now, DeltaSeconds, .4);
						}
						// (Over lying snow much more is left: the light goes back and forth between white land and white cloud. Without that, snow was grey at midday.)
						static const double SnowGain = FParse::Param(FCommandLine::Get(), TEXT("NoSnowLight")) ? 0. : .75;
						static double White = 0.;
						White = bTeleported ? SpaceDailyRain::SnowLies : FMath::FInterpTo(White, SpaceDailyRain::SnowLies, DeltaSeconds, .4);
						const double CloudLeast = FMath::Min(1., FMath::Lerp(static_cast<double>(CloudSky.X), static_cast<double>(CloudSky.Y), Trees) * (1. + SnowGain * White));
						const float TargetSky = ClearSky * static_cast<float>(FMath::Lerp(1., SpaceDaylight::UnderCloud(Overhead, CloudLeast), Day));
						if (bAuditLight && (GFrameCounter % AuditEvery)==0)
						{
							UE_LOG(LogTemp,Display,TEXT("[eye] sky light %.3f, clear %.3f, cloud overhead %.2f, trees %.2f: place %.3f shade %.3f weather %.3f (fall %.3f) night %.3f dust %.3f gain %.3f of %.3f"),
								TargetSky,ClearSky,Overhead,Trees,ExteriorSky,ShadeGain,WeatherLight.Sky,RainOrSnow,ReturnLight,SpaceCloudscape::DustLight(),
								SpaceDaylight::SkyGain(SkyScale,Day,ActiveAltM-FVector::Dist(ViewCmNow,SkyFromCm)*.01,bHasAtmo),SkyScale);
						}
						if (FMath::Abs(SkyComp->Intensity - TargetSky) > 0.002f)
						{
							SkyComp->SetIntensity(TargetSky);
						}
					}
				}
			}
		}
		if (!FParse::Param(FCommandLine::Get(), TEXT("PlanetSpaceOpsShowcase")))
		{
			// The glow round the sun is a wide card, and would stand over the horizon long after the sun itself has gone.
			double SunShown = 1.;
			if (bRepair && ActiveWorld && SpaceCloudscape::On())
			{
				const double Dip = FMath::Acos(FMath::Clamp(ActiveWorld->Terrain().radiusM() / (ActiveWorld->Terrain().radiusM() + FMath::Max(ActiveAltM, 0.)), 0., 1.));
				SunShown = FMath::SmoothStep(-.022, .008, FMath::Asin(FMath::Clamp(SunDotUp, -1., 1.)) + Dip);
			}
			Sky->Update(PlanetUnreal::Position(ViewPlanetM), PlanetUnreal::Position(SunPlanetM), StarShow, Ship ? Ship->WarpAmount() : 0.0,
				Ship ? Ship->WarpAhead() : FVector::ForwardVector, SunShown);
		}
	}
	if (ActiveWorld)
	{
		const APlayerController* Eyes = GetWorld()->GetFirstPlayerController();
		const FVector Look = bAutoQACameraActive && Camera ? Camera->GetActorForwardVector() :
			Eyes && Eyes->PlayerCameraManager ? Eyes->PlayerCameraManager->GetCameraRotation().Vector() : FVector::ForwardVector;
		SpaceHullShine::Tick(*GetWorld(), ActiveUpF, Look, ClearSunLux*WeatherLight.Sun*SpaceCloudscape::DustLight(), ActiveAltM, ActiveWorld->Terrain().radiusM(), SunDotUp,
			ActiveWorld->Visual().Atmo.bHasAtmosphere, SpaceNightAir::Hulls() && ExposureVolume ? ExposureVolume->Settings.AutoExposureMinBrightness : 99.);
	}
	if (Fill && FMath::Abs(Fill->GetLightComponent()->Intensity-PlanetLightLux) > .01)
	{
		Fill->GetLightComponent()->SetIntensity(static_cast<float>(PlanetLightLux));
	}
	TickShots();
}

ASpaceCrate* ASpaceGameMode::SpawnCrate(const planet::Vec3d& GroundDir, const double AboveGroundM)
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const planet::Vec3d Dir = planet::normalized(GroundDir);
	const FVector Location = PlanetUnreal::Position(Dir * (Terrain.radiusM() + Terrain.heightAt(Dir) + AboveGroundM));
	const FRotator Upright = FRotationMatrix::MakeFromZ(PlanetUnreal::Direction(Dir)).Rotator();
	return GetWorld()->SpawnActor<ASpaceCrate>(Location, Upright);
}

void ASpaceGameMode::StartWalking(const planet::Vec3d& GroundDir, const planet::Vec3d& Heading)
{
	UWorld* World = GetWorld();
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();
	const planet::Vec3d Up = planet::normalized(GroundDir);
	const planet::Vec3d Ahead = planet::normalized(Heading - Up * planet::dot(Heading, Up));
	const planet::Vec3d Side = planet::cross(Ahead, Up);

	if (!bPropsPlaced)
	{
		// Something to do on arrival: a stack of crates to the right and a lamp to the left.
		bPropsPlaced = true;
		const auto At = [&](const double AheadM, const double SideM) { return planet::normalized(Up + (Ahead * AheadM + Side * SideM) * (1.0 / Radius)); };
		SpawnCrate(At(6.0, 2.5), 0.4);
		SpawnCrate(At(6.0, 3.2), 0.4);
		SpawnCrate(At(6.7, 2.8), 0.4);
		SpawnCrate(At(6.3, 2.9), 1.1);
		const planet::Vec3d LampDir = At(5.0, -3.0);
		World->SpawnActor<ASpaceBeacon>(PlanetUnreal::Position(LampDir * (Radius + Terrain.heightAt(LampDir) - 0.05)),
			FRotationMatrix::MakeFromZ(PlanetUnreal::Direction(LampDir)).Rotator());
	}

	if (!Walker)
	{
		FActorSpawnParameters Spawn;
		Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Walker = World->SpawnActor<ASpaceCharacter>(PlanetUnreal::Position(Up * (Radius + 100.0)), FRotator::ZeroRotator, Spawn);
	}
	Walker->SetShip(Ship);
	Walker->Place(Planet, Up, Ahead);
	ViewPlanetM = Walker->EyePositionM();
	if (APlayerController* Player = World->GetFirstPlayerController())
	{
		Player->Possess(Walker);
		Player->SetInputMode(FInputModeGameOnly());
		Player->bShowMouseCursor = false;
	}
}

void ASpaceGameMode::StopWalking()
{
	if (!Walker || !Flyer)
	{
		return;
	}
	// Take off from where the player stands, a few metres up.
	const planet::Vec3d Eye = Walker->EyePositionM();
	Flyer->Place(Planet, Eye + planet::normalized(Eye) * 3.0, Flyer->HeadingDir());
	if (APlayerController* Player = GetWorld()->GetFirstPlayerController())
	{
		Player->Possess(Flyer);
	}
	Walker->Destroy();
	Walker = nullptr;
}

void ASpaceGameMode::SpawnShip(const planet::Vec3d& GroundDir, const planet::Vec3d& Heading)
{
	SpaceShips::LoadBuilt();
	Ship = GetWorld()->SpawnActor<ASpaceShip>();
	if (SpaceShips::Has(TEXT("wyvern_v7")) && Ship->Class().Id != TEXT("wyvern_v7"))
	{
		Ship->SetClass(TEXT("wyvern_v7"));
	}
	Ship->SetSystem(&System);
	Ship->Park(Planet, GroundDir, Heading);
	if (!Battle)
	{
		Battle = GetWorld()->SpawnActor<ASpaceBattle>();
	}
	Battle->Build(Ship);
	Ship->SetBattle(Battle);
	// Every place's pads are known to the ship: she can be landed on them by her computer, and standing on one is being in port there.
	TArray<const ASpaceSite*> AllSites = {Outpost.Get(), Station.Get(), Anchorage.Get(), City.Get(), Base.Get(), Claim.Get()};
	for (const TObjectPtr<ASpaceSite>& Extra : HelionExtraSites)
	{
		if (Extra)
		{
			AllSites.Add(Extra.Get());
		}
	}
	for (const TObjectPtr<ASpaceSite>& Streamed : ArdenStreamedActors)
	{
		if (Streamed)
		{
			AllSites.Add(Streamed.Get());
		}
	}
	for (const ASpaceSite* Site : AllSites)
	{
		if (Site)
		{
			for (const ASpaceShip::FPad& Pad : Site->Pads())
			{
				Ship->AddPad(Pad);
			}
		}
	}
	// The speeder bike stands behind the ship and off to its left, nose away from it.
	Bike = GetWorld()->SpawnActor<ASpaceBike>();
	Bike->SetShip(Ship);
	Bike->Park(Planet, planet::normalized(PlanetUnreal::ToPlanetPosition(Ship->FromShipM(FVector(-13.0, -7.0, -1.5)))),
		planet::normalized(PlanetUnreal::ToPlanetPosition(-Ship->GetActorForwardVector() * 100.0)));
}

bool ASpaceGameMode::StandingReady(const float DeltaSeconds, const TCHAR* Test)
{
#if WITH_EDITOR
	const bool bCompiling = GShaderCompilingManager && GShaderCompilingManager->IsCompiling();
#else
	const bool bCompiling = false;
#endif
	if (!bCompiling && Walker->bGroundFound)
	{
		return true;
	}
	// If solid ground never comes, say why and give up rather than hang.
	StandWaited += DeltaSeconds;
	if (StandWaited > StandWaitReported + 15.0)
	{
		StandWaitReported = StandWaited;
		UE_LOG(LogSpaceGame, Display,
			TEXT("[%s] waiting %.0f s: shaders compiling %d, ground found %d, feet %.2f m above the terrain, %d patches, settled %d"), Test,
			StandWaited, bCompiling ? 1 : 0, Walker->bGroundFound ? 1 : 0, Walker->FeetAboveGroundM(), Planet->NumChunks(),
			Planet->IsSettled() ? 1 : 0);
	}
	if (StandWaited > 240.0)
	{
		UE_LOG(LogSpaceGame, Display, TEXT("[%s] never stood on solid ground: FAILED"), Test);
		UE_LOG(LogSpaceGame, Display, TEXT("[%s] done"), Test);
		FPlatformMisc::RequestExitWithStatus(true, 1);
	}
	return false;
}

void ASpaceGameMode::TickShipTest(const float DeltaSeconds)
{
	if (!Walker || !StandingReady(DeltaSeconds, TEXT("ship")))
	{
		return;
	}
	// Start each flight or walking sequence after the seat handoff, even
	// when the pilot goes through the full turn and stand animation.
	if (ShipPhase > 0 && Ship->PilotChairMoving())
	{
		ShipChairWait += DeltaSeconds;
		Walker->Script = ASpaceCharacter::FCommands();
		Ship->Script = ASpaceShip::FCommands();
		if (ShipChairWait > 6.0)
		{
			UE_LOG(LogSpaceGame, Error, TEXT("[ship] seat handoff phase %d timed out: FAILED"), ShipPhase);
			FPlatformMisc::RequestExitWithStatus(true, 1);
		}
		return;
	}
	ShipChairWait = 0.0;
	ShipClock += DeltaSeconds;
	const double T = ShipClock;
	const double HalfHeightM = Walker->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 0.01;
	const FVector InShip = Ship->ToShipM(Walker->GetActorLocation());
	const double FeetAboveFloorM = InShip.Z - HalfHeightM;
	const auto Picture = [this](const TCHAR* Name)
	{
		const FString File = ShotDir / FString::Printf(TEXT("ship_%s.png"), Name);
		IFileManager::Get().Delete(*File, false, true, true);
		FScreenshotRequest::RequestScreenshot(File, false, false);
	};
	const auto Next = [this]()
	{
		++ShipPhase;
		ShipClock = 0.0;
		ShipLogAt = 0.0;
	};
	ASpaceCharacter::FCommands Walk;
	ASpaceShip::FCommands Fly;

	if (!bShipPortraitsDone)
	{
		// First, the ship from outside, parked: the camera stands at a few places round it
		// (metres in the ship's own axes), looking at its middle, long enough for the picture to settle.
		struct FPortrait
		{
			const TCHAR* Name;
			FVector FromM;
			FVector AtM;
		};
		const FPortrait Portraits[] = {
			{TEXT("0_front"), FVector(21.0, -15.0, 3.2), FVector(0.0, 0.0, 1.2)},
			{TEXT("0_rear"), FVector(-20.0, 12.0, 4.5), FVector(-1.0, 0.0, 1.0)},
			{TEXT("0_side"), FVector(1.0, -24.0, 1.0), FVector(-0.5, 0.0, 1.6)},
			{TEXT("0_nose"), FVector(13.5, 4.5, 0.6), FVector(4.0, 0.0, 1.4)},
			{TEXT("0_engine"), FVector(4.0, -11.5, 2.6), FVector(-1.5, -5.6, 1.8)},
		};
		const int32 Index = FMath::FloorToInt32(ShipClock / 1.6);
		if (Index >= UE_ARRAY_COUNT(Portraits))
		{
			bShipPortraitsDone = true;
			ShipClock = 0.0;
			ShipPortraitsTaken = 0;
			if (APlayerController* Player = GetWorld()->GetFirstPlayerController())
			{
				Player->SetViewTarget(Walker);
			}
			return;
		}
		const FPortrait& Portrait = Portraits[Index];
		const FVector From = Ship->FromShipM(Portrait.FromM);
		const FVector At = Ship->FromShipM(Portrait.AtM);
		Camera->SetActorLocationAndRotation(From, FRotationMatrix::MakeFromXZ((At - From).GetSafeNormal(), Ship->GetActorUpVector()).Rotator());
		if (APlayerController* Player = GetWorld()->GetFirstPlayerController())
		{
			Player->SetViewTarget(Camera);
		}
		if (ShipPortraitsTaken == Index && ShipClock > Index * 1.6 + 1.3)
		{
			Picture(Portrait.Name);
			++ShipPortraitsTaken;
		}
		Walker->Script = Walk;
		Ship->Script = Fly;
		return;
	}

	if (ShipPhase == 0)
	{
		// Up the ramp and through the cabin to the pilot's seat.
		Walk.Forward = 1.0;
		if (T >= ShipLogAt)
		{
			ShipLogAt += 1.5;
			UE_LOG(LogSpaceGame, Display, TEXT("[ship] walking aboard: %.1f m along the ship, %.2f m off its middle, feet %.2f m above its floor%s"),
				InShip.X, InShip.Y, FeetAboveFloorM, Walker->IsAboard() ? TEXT(", aboard") : TEXT(""));
		}
		if (ShipPictures == 0 && T > 0.6)
		{
			Picture(TEXT("1_outside"));
			++ShipPictures;
		}
		if (ShipPictures == 1 && InShip.X > -3.0)
		{
			Picture(TEXT("2_cabin"));
			++ShipPictures;
		}
		const double SeatAlongM = Ship->StandBySeatM().X - 0.15;
		if (InShip.X >= SeatAlongM || T > 25.0)
		{
			bShipBoarded = Walker->IsAboard() && InShip.X >= SeatAlongM;
			ShipFloorErrorM = FMath::Abs(FeetAboveFloorM);
			Walk.Forward = 0.0;
			Walk.bUse = true; // sit down
			Next();
		}
	}
	else if (ShipPhase == 1)
	{
		// Take off: straight up, then nose up and full burn.
		bShipSeated = bShipSeated || Ship->HasPilot();
		if (T < 4.0)
		{
			Fly.Up = 1.0;
		}
		else if (T < 7.0)
		{
			Fly.Up = 0.5;
			Fly.Forward = 0.5;
			Fly.PitchRad = 0.16 * DeltaSeconds;
		}
		else
		{
			Fly.Forward = 1.0;
			Fly.bBurn = true;
		}
		ShipTopAltitudeM = FMath::Max(ShipTopAltitudeM, Ship->AltitudeM());
		if (T >= ShipLogAt)
		{
			ShipLogAt += 3.0;
			UE_LOG(LogSpaceGame, Display, TEXT("[ship] flying: %.0f m up, %.0f m/s, nose %.0f degrees above level"), Ship->AltitudeM(),
				Ship->SpeedMps(), FMath::RadiansToDegrees(FMath::Asin(FVector::DotProduct(Ship->GetActorForwardVector(),
					Ship->GetActorLocation().GetSafeNormal()))));
		}
		const double PictureTimes[] = {3.0, 14.0, 30.0};
		const TCHAR* PictureNames[] = {TEXT("3_liftoff"), TEXT("4_climb"), TEXT("5_high")};
		if (ShipPictures >= 2 && ShipPictures < 5 && T >= PictureTimes[ShipPictures - 2])
		{
			Picture(PictureNames[ShipPictures - 2]);
			++ShipPictures;
		}
		if (T > 32.0)
		{
			Fly.bLeave = true; // stand up; the ship keeps its course
			ShipLeftAtCm = Ship->GetActorLocation();
			Next();
		}
	}
	else if (ShipPhase == 2)
	{
		// On foot in the cabin while the ship flies on: walk back from the cockpit, then stand.
		if (T > 0.5 && T < 3.0)
		{
			const FVector Aft = -Ship->GetActorForwardVector();
			Walk.Forward = FVector::DotProduct(Aft, Walker->GetActorForwardVector());
			Walk.Right = FVector::DotProduct(Aft, Walker->GetActorRightVector());
		}
		if (T > 0.5)
		{
			bShipStayedAboard = bShipStayedAboard && Walker->IsAboard() && !Ship->HasPilot();
			ShipCabinWorstM = FMath::Max(ShipCabinWorstM, FMath::Abs(FeetAboveFloorM));
		}
		ShipCruisedM = FVector::Dist(Ship->GetActorLocation(), ShipLeftAtCm) * 0.01;
		if (T >= ShipLogAt)
		{
			ShipLogAt += 1.5;
			UE_LOG(LogSpaceGame, Display, TEXT("[ship] in the cabin in flight: %.1f m along the ship, feet %.2f m above its floor, ship at %.0f m/s, %.0f m up"),
				InShip.X, FeetAboveFloorM, Ship->SpeedMps(), Ship->AltitudeM());
		}
		if (ShipPictures == 5 && T > 4.0)
		{
			Picture(TEXT("6_cabin_in_flight"));
			++ShipPictures;
		}
		if (T > 7.0)
		{
			const bool bFloor = ShipFloorErrorM < 0.15;
			const bool bClimbed = ShipTopAltitudeM > 5000.0;
			const bool bCarried = bShipStayedAboard && ShipCabinWorstM < 0.2 && ShipCruisedM > 1000.0;
			UE_LOG(LogSpaceGame, Display, TEXT("[ship] walked up the ramp to the seat, feet %.2f m off the floor there: %s"), ShipFloorErrorM,
				bShipBoarded && bFloor ? TEXT("ok") : TEXT("FAILED"));
			UE_LOG(LogSpaceGame, Display, TEXT("[ship] sat in the pilot's seat: %s"), bShipSeated ? TEXT("ok") : TEXT("FAILED"));
			UE_LOG(LogSpaceGame, Display, TEXT("[ship] climbed to %.0f m: %s"), ShipTopAltitudeM, bClimbed ? TEXT("ok") : TEXT("FAILED"));
			UE_LOG(LogSpaceGame, Display,
				TEXT("[ship] walked in the cabin while the ship flew %.0f m, feet never more than %.2f m off the floor: %s"), ShipCruisedM,
				ShipCabinWorstM, bCarried ? TEXT("ok") : TEXT("FAILED"));
			UE_LOG(LogSpaceGame, Display, TEXT("[ship] done"));
			FPlatformMisc::RequestExitWithStatus(true, 0);
		}
	}
	Walker->Script = Walk;
	Ship->Script = Fly;
}

// --- the planet's map --------------------------------------------------------------------

namespace
{
	constexpr int32 MapWidth = 1024;
	constexpr int32 MapHeight = 512;
}

struct ASpaceGameMode::FMapJob
{
	TArray<FColor> Pixels;
	TAtomic<bool> bDone{false};
};

void ASpaceGameMode::StartPlanetMap()
{
	// The whole planet, longitude across and latitude down, in the colours of its country and
	// shaded as if lit from the north-west. It takes a second or two, on another thread.
	MapJob = MakeShared<FMapJob, ESPMode::ThreadSafe>();
	UE::Tasks::Launch(UE_SOURCE_LOCATION, [Job = MapJob, Terrain = Planet->SharedTerrain()]()
	{
		Job->Pixels.SetNumUninitialized(MapWidth * MapHeight);
		const double Radius = Terrain->radiusM();
		const double PixelM = 2.0 * UE_DOUBLE_PI * Radius / MapWidth;
		for (int32 Y = 0; Y < MapHeight; ++Y)
		{
			const double Lat = (0.5 - (Y + 0.5) / MapHeight) * UE_DOUBLE_PI;
			for (int32 X = 0; X < MapWidth; ++X)
			{
				const double Lon = ((X + 0.5) / MapWidth - 0.5) * 2.0 * UE_DOUBLE_PI;
				const planet::Vec3d Dir(FMath::Cos(Lat) * FMath::Cos(Lon), FMath::Cos(Lat) * FMath::Sin(Lon), FMath::Sin(Lat));
				const planet::Vec3d East = planet::normalized(planet::cross(planet::Vec3d(0.0, 0.0, 1.0), Dir));
				const planet::Vec3d North = planet::cross(Dir, East);
				const planet::TerrainSample Here = Terrain->sampleAt(Dir, PixelM * 2.0);
				planet::Vec3d Colour;
				if (Here.underWater() && Here.waterHeightM > 0.0)
				{
					Colour = planet::Vec3d(0.10, 0.30, 0.48); // a river or lake
				}
				else if (Here.underWater())
				{
					Colour = planet::previewSurfaceColor(*Terrain, Dir, Here.heightM, 0.0);
				}
				else
				{
					const double Step = PixelM / Radius;
					const double Eastward = (Terrain->heightAt(planet::normalized(Dir + East * Step), PixelM * 2.0) - Here.heightM) / PixelM;
					const double Northward = (Terrain->heightAt(planet::normalized(Dir + North * Step), PixelM * 2.0) - Here.heightM) / PixelM;
					const double Slope = FMath::RadiansToDegrees(FMath::Atan(FMath::Sqrt(Eastward * Eastward + Northward * Northward)));
					const planet::Vec3d Normal = planet::normalized(planet::Vec3d(-Eastward * 6.0, -Northward * 6.0, 1.0));
					const double Shade = 0.55 + 0.75 * FMath::Max(planet::dot(Normal, planet::normalized(planet::Vec3d(-0.55, 0.55, 0.63))), 0.0);
					Colour = planet::previewSurfaceColor(*Terrain, Dir, Here.heightM, Slope) * Shade;
				}
				Job->Pixels[Y * MapWidth + X] = FLinearColor(static_cast<float>(Colour.x), static_cast<float>(Colour.y), static_cast<float>(Colour.z)).ToFColor(false);
			}
		}
		Job->bDone = true;
	}, UE::Tasks::ETaskPriority::BackgroundNormal);
}

void ASpaceGameMode::FinishPlanetMap()
{
	if (!MapJob->bDone)
	{
		return;
	}
	MapTexture = UTexture2D::CreateTransient(MapWidth, MapHeight, PF_B8G8R8A8);
	MapTexture->SRGB = true;
	MapTexture->Filter = TF_Bilinear;
	FByteBulkData& Bulk = MapTexture->GetPlatformData()->Mips[0].BulkData;
	FMemory::Memcpy(Bulk.Lock(LOCK_READ_WRITE), MapJob->Pixels.GetData(), MapJob->Pixels.Num() * sizeof(FColor));
	Bulk.Unlock();
	MapTexture->UpdateResource();
	MapJob->Pixels.Empty();
}

// --- the bike test -------------------------------------------------------------------------

void ASpaceGameMode::TickBikeTest(const float DeltaSeconds)
{
	if (!Walker || (BikePhase == 0 && !Bike->HasRider() && !StandingReady(DeltaSeconds, TEXT("bike"))))
	{
		return;
	}
	BikeClock += DeltaSeconds;
	const double T = BikeClock;
	const auto Picture = [this](const TCHAR* Name)
	{
		const FString File = ShotDir / FString::Printf(TEXT("bike_%s.png"), Name);
		IFileManager::Get().Delete(*File, false, true, true);
		FScreenshotRequest::RequestScreenshot(File, true, false);
	};
	const auto PictureAt = [this, T, &Picture](const int32 Index, const double When, const TCHAR* Name)
	{
		if (BikePictures == Index && T >= When)
		{
			Picture(Name);
			++BikePictures;
		}
	};
	const auto Next = [this]()
	{
		++BikePhase;
		BikeClock = 0.0;
		BikeLogAt = 0.0;
		BikePictures = 0;
	};
	const auto Check = [this](const bool bOk, const FString& What)
	{
		BikeFailures += bOk ? 0 : 1;
		UE_LOG(LogSpaceGame, Display, TEXT("[bike] %s: %s"), *What, bOk ? TEXT("ok") : TEXT("FAILED"));
	};
	// Steers for a place given in the ship's own axes (metres), at a share of full throttle.
	const FVector InShip = Ship->ToShipM(Bike->GetActorLocation());
	const auto Toward = [this](const FVector& ShipM, const double Throttle)
	{
		ASpaceBike::FCommands Ride;
		const FVector Up = Bike->GetActorLocation().GetSafeNormal();
		const FVector Way = FVector::VectorPlaneProject(Ship->FromShipM(ShipM) - Bike->GetActorLocation(), Up).GetSafeNormal();
		const FVector Ahead = FVector::VectorPlaneProject(Bike->GetActorForwardVector(), Up).GetSafeNormal();
		const double Across = FVector::DotProduct(FVector::CrossProduct(Up, Ahead), Way);
		Ride.Steer = FVector::DotProduct(Ahead, Way) < 0.0 ? (Across >= 0.0 ? 1.0 : -1.0) : FMath::Clamp(Across * 3.0, -1.0, 1.0);
		// Slowly while turning round, so the turn is tight; briskly once pointed the right way.
		Ride.Throttle = FVector::DotProduct(Ahead, Way) > 0.8 ? Throttle : FMath::Min(Throttle, 0.12);
		return Ride;
	};
	ASpaceBike::FCommands Ride;
	ASpaceShip::FCommands Fly;
	if (Bike->HasRider())
	{
		BikeRodeM += FVector::Dist(Bike->GetActorLocation(), BikeLastCm) * 0.01;
	}
	BikeLastCm = Bike->GetActorLocation();
	if (T >= BikeLogAt && BikePhase >= 1 && BikePhase <= 3)
	{
		BikeLogAt += BikePhase == 3 && InShip.X > -9.0 ? 0.25 : 2.0;
		UE_LOG(LogSpaceGame, Display, TEXT("[bike] riding: %.1f m along the ship, %.1f m off its middle, %.1f m above its floor, %.1f m/s"), InShip.X,
			InShip.Y, InShip.Z, Bike->SpeedMps());
	}

	if (BikePhase == 0)
	{
		// On to the saddle. (The prompt and the F key are the same call.)
		if (T > 1.0 && !Bike->HasRider())
		{
			Check(!Bike->InteractPrompt(*Walker).IsEmpty(), FString::Printf(TEXT("standing by the bike, offered \"%s\""), *Bike->InteractPrompt(*Walker)));
			Bike->Mount(Walker);
		}
		PictureAt(0, 2.4, TEXT("1_mounted"));
		if (T > 3.2)
		{
			Check(Bike->HasRider() && Walker->IsRiding(), TEXT("got on the bike"));
			Next();
		}
	}
	else if (BikePhase == 1)
	{
		// Out across the clearing, away from the ship.
		Ride.Throttle = 0.3;
		PictureAt(0, 2.2, TEXT("2_riding"));
		if (T > 3.2)
		{
			Next();
		}
	}
	else if (BikePhase == 2)
	{
		// Round, and back to a point straight behind the ship's ramp.
		Ride = Toward(FVector(-44.0, 0.0, -1.5), 0.25);
		PictureAt(0, 1.6, TEXT("3_turning"));
		if (FVector2D(InShip.X + 44.0, InShip.Y).Size() < 3.0 || T > 40.0)
		{
			Check(T <= 40.0, FString::Printf(TEXT("rode round to behind the ship, %.0f m ridden"), BikeRodeM));
			Next();
		}
	}
	else if (BikePhase == 3)
	{
		// Up the ramp and into the cabin.
		// (Aiming well up the ship's middle line, so it is square to the ramp before it reaches it.)
		Ride = Toward(FVector(InShip.X + 6.0, 0.0, 0.0), 1.0);
		if (BikePictures == 0 && InShip.X > -7.5)
		{
			Picture(TEXT("4_ramp"));
			++BikePictures;
		}
		if (InShip.X > -1.2 || T > 60.0)
		{
			Check(Ship->IsInCabin(Bike->GetActorLocation() + Bike->GetActorUpVector() * 60.0),
				FString::Printf(TEXT("rode up the ramp into the cabin: %.1f m along the ship, %.2f m above its floor"), InShip.X, InShip.Z));
			Next();
		}
	}
	else if (BikePhase == 4)
	{
		// Stop, and get off; the bike is now the ship's cargo.
		Ride.bLeave = T > 1.0 && Bike->HasRider();
		if (T > 2.5)
		{
			BikeStowedAtM = Ship->ToShipM(Bike->GetActorLocation());
			Check(!Bike->HasRider() && Bike->IsStowed(), TEXT("got off and left the bike aboard"));
			Check(Walker->IsAboard(), TEXT("standing in the cabin beside it"));
			// A look at it from the cockpit door.
			const FVector From = Ship->FromShipM(FVector(2.6, 0.9, 1.7));
			const FVector At = Ship->FromShipM(BikeStowedAtM + FVector(0.0, 0.0, 0.7));
			Camera->SetActorLocationAndRotation(From, FRotationMatrix::MakeFromXZ((At - From).GetSafeNormal(), Ship->GetActorUpVector()).Rotator());
			if (APlayerController* Player = GetWorld()->GetFirstPlayerController())
			{
				Player->SetViewTarget(Camera);
			}
			Next();
		}
	}
	else if (BikePhase == 5)
	{
		PictureAt(0, 1.2, TEXT("5_stowed"));
		if (T > 2.0)
		{
			if (APlayerController* Player = GetWorld()->GetFirstPlayerController())
			{
				Player->SetViewTarget(Walker);
			}
			Ship->SeatPilot(Walker);
			Next();
		}
	}
	else if (BikePhase == 6)
	{
		// Fly: the bike must go where the ship goes.
		Fly.Up = 1.0;
		Fly.Forward = T > 4.0 ? 1.0 : 0.0;
		if (T > 9.0)
		{
			const double Slipped = FVector::Dist(Ship->ToShipM(Bike->GetActorLocation()), BikeStowedAtM);
			Check(Ship->AltitudeM() > 50.0 && Slipped < 0.05,
				FString::Printf(TEXT("the ship climbed to %.0f m and the bike moved %.2f m in its cabin"), Ship->AltitudeM(), Slipped));
			Next();
		}
	}
	else
	{
		UE_LOG(LogSpaceGame, Display, TEXT("[bike] %s"), BikeFailures == 0 ? TEXT("all checks passed") : TEXT("some checks FAILED"));
		UE_LOG(LogSpaceGame, Display, TEXT("[bike] done"));
		FPlatformMisc::RequestExitWithStatus(true, BikeFailures == 0 ? 0 : 1);
	}
	Bike->Script = Ride;
	Ship->Script = Fly;
}

// --- the space test ------------------------------------------------------------------------

void ASpaceGameMode::TickSpaceTest(const float DeltaSeconds)
{
	// (Only the start waits for the ground to be solid and shaders to be ready: once the ship is
	// flying, the script must keep time with it whatever else is going on.)
	if (!Walker || (!Ship->HasPilot() && SpacePhase == 0 && !StandingReady(DeltaSeconds, TEXT("space"))))
	{
		return;
	}
	SpaceClock += DeltaSeconds;
	const double T = SpaceClock;
	const auto Picture = [this](const TCHAR* Name)
	{
		const FString File = ShotDir / FString::Printf(TEXT("space_%s.png"), Name);
		IFileManager::Get().Delete(*File, false, true, true);
		FScreenshotRequest::RequestScreenshot(File, true, false); // with the instruments drawn over it
	};
	const auto Next = [this]()
	{
		++SpacePhase;
		SpaceClock = 0.0;
		SpaceLogAt = 0.0;
		SpacePictures = 0;
	};
	const auto Check = [this](const bool bOk, const FString& What)
	{
		SpaceFailures += bOk ? 0 : 1;
		UE_LOG(LogSpaceGame, Display, TEXT("[space] %s: %s"), *What, bOk ? TEXT("ok") : TEXT("FAILED"));
	};
	// One picture at a given time within the phase.
	const auto PictureAt = [this, T, &Picture](const int32 Index, const double When, const TCHAR* Name)
	{
		if (SpacePictures == Index && T >= When)
		{
			Picture(Name);
			++SpacePictures;
		}
	};
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const planet::Vec3d ShipM = PlanetUnreal::ToPlanetPosition(Ship->GetActorLocation());
	ASpaceShip::FCommands Fly;
	// Stick to bring the nose round to a direction.
	const auto SteerTo = [this, &Fly, DeltaSeconds](const FVector& Direction)
	{
		const FVector Local = Ship->GetActorQuat().UnrotateVector(Direction.GetSafeNormal());
		Fly.YawRad = FMath::Clamp(FMath::Atan2(Local.Y, Local.X), -0.8, 0.8) * 1.5 * DeltaSeconds;
		Fly.PitchRad = FMath::Clamp(FMath::Atan2(Local.Z, FMath::Max(Local.X, 0.05)), -0.8, 0.8) * 1.5 * DeltaSeconds;
	};
	// The legs flown by hyperspace after the first, which is chosen on the map.
	struct FLeg
	{
		int32 Place;
		const TCHAR* Name;
	};
	static const FLeg Legs[] = {{FSpaceSystem::Mark, TEXT("far_side")}, {FSpaceSystem::Station, TEXT("station")}, {FSpaceSystem::Giant, TEXT("giant")},
		{FSpaceSystem::Moon, TEXT("moon")}, {FSpaceSystem::Outpost, TEXT("home")}};
	const int32 NumLegs = UE_ARRAY_COUNT(Legs);
	// Phases: 0 guns, 1 climb, 2 the map, 3 the first jump, 4 cruise, then for each further leg a
	// phase that asks for the jump and one that rides it.
	const bool bRiding = SpacePhase == 3 || (SpacePhase >= 6 && SpacePhase < 5 + 2 * (NumLegs - 1) && SpacePhase % 2 == 0);
	const int32 Leg = (SpacePhase - 3) / 2;

	if (SpacePhase == 0)
	{
		// Straight into the seat (the ship test is the one that walks there).
		if (!Ship->HasPilot())
		{
			Ship->SeatPilot(Walker);
		}
		// Sitting on the ground: the guns, fired level across the clearing.
		Fly.bFire = T > 1.5 && T < 3.5;
		PictureAt(0, 2.6, TEXT("1_guns"));
		if (T > 6.5)
		{
			Check(Ship->ShotsFired() > 10, FString::Printf(TEXT("fired the guns, %d shots"), Ship->ShotsFired()));
			Check(Ship->ShotsLanded() > 0, FString::Printf(TEXT("%d shots struck something"), Ship->ShotsLanded()));
			Next();
		}
	}
	else if (SpacePhase == 1)
	{
		// Take off and climb out of the air, as the ship test does.
		if (T < 4.0)
		{
			Fly.Up = 1.0;
		}
		else if (T < 7.0)
		{
			Fly.Up = 0.5;
			Fly.Forward = 0.5;
			Fly.PitchRad = 0.16 * DeltaSeconds;
		}
		else
		{
			Fly.Forward = 1.0;
			Fly.bBurn = true;
		}
		Fly.Power = T > 8.0 && T < 8.1 ? 1 : 0; // more of the reactor to the engines
		PictureAt(0, 12.0, TEXT("2_climb"));
		if (T >= SpaceLogAt)
		{
			SpaceLogAt += 4.0;
			UE_LOG(LogSpaceGame, Display, TEXT("[space] climbing: %.0f m up, %.0f m/s"), Ship->AltitudeM(), Ship->SpeedMps());
		}
		if (Ship->AltitudeM() > 75000.0 || T > 80.0)
		{
			Check(Ship->AltitudeM() > 75000.0, FString::Printf(TEXT("climbed out of the air, to %.0f m"), Ship->AltitudeM()));
			Check(Ship->Pips(ASpaceShip::Engines) > 2, FString::Printf(TEXT("moved reactor power to the engines, %d shares of 6"), Ship->Pips(ASpaceShip::Engines)));
			Next();
		}
	}
	else if (SpacePhase == 2)
	{
		// Pick open ground near the subsolar point. A populated system can
		// have a named port inside the map's snap radius at local noon.
		if (SpaceLogAt == 0.)
		{
			SpaceLogAt = 1.;
			const FVector2D Noon = FSpaceSystem::DegreesAt(planet::normalized(SunPlanetM)) / 90.;
			SpaceAwayDir = planet::normalized(SunPlanetM);
			for (int32 I = 0; I < 100; ++I)
			{
				const double SearchAngle = I * 2.399963;
				const FVector2D Aim = Noon + .05 * FMath::Sqrt(double(I)) * FVector2D(FMath::Cos(SearchAngle), FMath::Sin(SearchAngle));
				if (FMath::Abs(Aim.X) > 1.98 || FMath::Abs(Aim.Y) > .96) { continue; }
				bool bOpen = true;
				for (int32 Place = 0; Place < System.Num(); ++Place)
				{
					const auto View = ASpaceShip::EMapView::Surface;
					if (SpaceInstruments::MapShows(System, View, Place)
						&& FVector2D::Distance(Aim, SpaceInstruments::MapPoint(System, View, System.Place(Place).CentreM)) < .11)
					{
						bOpen = false;
						break;
					}
				}
				if (bOpen) { SpaceAwayDir = FSpaceSystem::DirectionAt(Aim*90.); break; }
			}
		}
		Fly.bMap = T > 0.5 && T < 1.0 && !Ship->IsMapOpen();
		PictureAt(0, 1.8, TEXT("3_map_system"));
		// (A picture is taken a frame or two after it is asked for: the view changes a moment later.)
		Fly.MapView = SpacePictures == 1 && T > 2.3 && Ship->MapView() == ASpaceShip::EMapView::System ? 2
			: SpacePictures == 2 && T > 4.1 && Ship->MapView() == ASpaceShip::EMapView::Local ? 3 : 0;
		if (SpacePictures == 1 && T > 2.4 && Ship->MapView() == ASpaceShip::EMapView::Local && Ship->MapHover() != FSpaceSystem::Station)
		{
			// Rest the cursor on the station, as a pilot would.
			const FVector2D Want = SpaceInstruments::MapPoint(System, ASpaceShip::EMapView::Local, System.Place(FSpaceSystem::Station).CentreM);
			Fly.MapMove = (Want - Ship->MapCursor()) * FMath::Min(1.0, 8.0 * DeltaSeconds) + FVector2D(1.0e-5, 0.0);
		}
		PictureAt(1, 3.6, TEXT("3_map_local"));
		if (SpacePictures == 2 && Ship->MapView() == ASpaceShip::EMapView::Surface && T < 6.0)
		{
			const FVector2D Want = FSpaceSystem::DegreesAt(SpaceAwayDir) / 90.0;
			Fly.MapMove = (Want - Ship->MapCursor()) * FMath::Min(1.0, 6.0 * DeltaSeconds);
		}
		Fly.bMapPick = Ship->IsMapOpen() && T > 6.0 && Ship->Destination() != FSpaceSystem::Mark;
		PictureAt(2, 6.8, TEXT("3_map_surface"));
		if (SpacePictures == 3 && T > 7.6)
		{
			Check(Ship->Destination() == FSpaceSystem::Mark, FString::Printf(TEXT("marked a place on the map: %s"), *Ship->DestinationName()));
			Check(Ship->JumpBlocked().IsEmpty(), FString::Printf(TEXT("the drive is ready (%s)"), *Ship->JumpBlocked()));
			Fly.bMap = true; // close it
			Fly.bJump = true;
			Next();
		}
	}
	else if (bRiding)
	{
		SpaceReview::Tick(SpacePhase, T, ShotDir);
		// A jump under way: pictures of the spool (first leg only), the tunnel and the arrival.
		if (Leg == 0)
		{
			PictureAt(0, 2.6, TEXT("4_spool"));
			PictureAt(1, 4.3, TEXT("5_tunnel"));
		}
		else
		{
			SpacePictures = FMath::Max(SpacePictures, 2);
		}
		PictureAt(2, 11.0, *FString::Printf(TEXT("%d_%s"), 6 + Leg, Legs[Leg].Name));
		if (T > 12.5)
		{
			const FSpacePlace& Place = System.Place(Legs[Leg].Place);
			const double Away = planet::length(ShipM - Place.CentreM);
			if (Place.IsOnGround())
			{
				const double OffM = planet::length(planet::normalized(ShipM) - planet::normalized(Place.CentreM)) * Terrain.radiusM();
				Check(Ship->JumpState() == ASpaceShip::EJump::None && OffM < 400000.0 && Ship->AltitudeM() > 100000.0 && Ship->AltitudeM() < 400000.0,
					FString::Printf(TEXT("came out of hyperspace %.0f km up and %.0f km from over %s"), Ship->AltitudeM() / 1000.0, OffM / 1000.0, *Place.Name));
			}
			else if (Place.Kind == FSpacePlace::EKind::Station)
			{
				Check(Away > 400.0 && Away < 6000.0, FString::Printf(TEXT("came out %.0f m from %s"), Away, *Place.Name));
			}
			else
			{
				Check(Away / Place.RadiusM > 2.8 && Away / Place.RadiusM < 4.2,
					FString::Printf(TEXT("came out %.1f radii from the middle of %s, %.0f%% of the fuel left"), Away / Place.RadiusM, *Place.Name, Ship->JumpFuel() * 100.0));
			}
			Next();
		}
	}
	else if (SpacePhase == 4)
	{
		// The cruise drive: nose away from the planet, engage, open the throttle.
		SteerTo(Ship->GetActorLocation());
		Fly.bCruise = T > 5.0 && T < 16.0 && !Ship->IsCruising();
		Fly.Forward = Ship->IsCruising() ? 1.0 : 0.0;
		PictureAt(0, 14.0, TEXT("6_cruise"));
		if (SpacePictures == 1 && T > 14.5)
		{
			// The three displays of the dash, as they stand in cruise.
			Ship->DrawDisplays();
			const TCHAR* Names[3] = {TEXT("display_navigation.png"), TEXT("display_situation.png"), TEXT("display_systems.png")};
			for (int32 Index = 0; Index < 3; ++Index)
			{
				if (UTextureRenderTarget2D* Screen = Ship->Display(Index))
				{
					UKismetRenderingLibrary::ExportRenderTarget(this, Screen, ShotDir, Names[Index]);
				}
			}
			++SpacePictures;
		}
		if (T > 16.0)
		{
			Check(Ship->IsCruising() && Ship->SpeedMps() > 20000.0,
				FString::Printf(TEXT("cruised away from the planet at %.0f km/s, %.0f km up"), Ship->SpeedMps() / 1000.0, Ship->AltitudeM() / 1000.0));
			Fly.bCruise = true; // drop out
			Next();
		}
	}
	else if (SpacePhase < 5 + 2 * (NumLegs - 1))
	{
		// The next place, and the jump to it.
		if (T > 0.5)
		{
			Ship->SetDestination(Legs[Leg].Place);
		}
		// Beside a station there is not the room to jump: back away from it first.
		const bool bCrowded = T > 1.0 && Ship->JumpBlocked() == TEXT("MORE ROOM NEEDED");
		Fly.Forward = bCrowded ? -1.0 : 0.0;
		Fly.bBurn = bCrowded;
		if (T > 1.5 && ((Ship->DriveCharge() >= 1.0 && !bCrowded) || T > 40.0))
		{
			Check(!Ship->IsCruising(), TEXT("out of cruise"));
			Check(Ship->JumpBlocked().IsEmpty(), FString::Printf(TEXT("the drive is ready for %s (%s)"), *Ship->DestinationName(), *Ship->JumpBlocked()));
			Fly.bJump = true;
			Next();
		}
	}
	else
	{
		UE_LOG(LogSpaceGame, Display, TEXT("[space] %s"), SpaceFailures == 0 ? TEXT("all checks passed") : TEXT("some checks FAILED"));
		SpaceReview::Finish();
		UE_LOG(LogSpaceGame, Display, TEXT("[space] done"));
		FPlatformMisc::RequestExitWithStatus(true, SpaceFailures == 0 ? 0 : 1);
	}
	Ship->Script = Fly;
}

// --- places ---------------------------------------------------------------------------------

planet::Vec3d ASpaceGameMode::FindCityGround() const
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();
	const planet::Vec3d Up = SiteDir;
	const planet::Vec3d Pole = FMath::Abs(Up.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
	const planet::Vec3d East = planet::normalized(planet::cross(Pole, Up));
	const planet::Vec3d North = planet::cross(Up, East);
	const auto At = [&](const planet::Vec3d& From, const double NorthM, const double EastM)
	{
		return planet::normalized(From + (North * NorthM + East * EastM) * (1.0 / Radius));
	};
	planet::Vec3d Best = At(Up, 0.0, 40000.0);
	double BestScore = TNumericLimits<double>::Max();
	// Rings of candidates from twenty-five to seventy kilometres out: a flight away, not a walk.
	for (double Out = 25000.0; Out <= 70000.0; Out += 5000.0)
	{
		for (int32 Step = 0; Step < 36; ++Step)
		{
			const double Bearing = UE_TWO_PI * Step / 36.0;
			const planet::Vec3d Middle = At(Up, Out * FMath::Cos(Bearing), Out * FMath::Sin(Bearing));
			const planet::TerrainSample Sample = Terrain.sampleAt(Middle);
			if (Sample.heightM < 8.0 || Sample.mountain > 0.05 || Sample.riverDistanceM < 700.0 || planet::heightAboveWaterM(Sample) < 6.0)
			{
				continue;
			}
			// How far the ground strays from level over the city's whole footprint, and its margin.
			double Relief = 0.0;
			bool bDry = true;
			for (const double Reach : {110.0, 225.0, 400.0})
			{
				for (int32 Around = 0; Around < 10; ++Around)
				{
					const double A = UE_TWO_PI * Around / 10.0;
					const planet::TerrainSample Edge = Terrain.sampleAt(At(Middle, Reach * FMath::Cos(A), Reach * FMath::Sin(A)));
					Relief = FMath::Max(Relief, FMath::Abs(Edge.heightM - Sample.heightM) * (Reach > 300.0 ? 0.5 : 1.0));
					bDry &= planet::heightAboveWaterM(Edge) > 2.0;
				}
			}
			const double Score = Relief + Out * 0.0001;
			if (bDry && Score < BestScore)
			{
				BestScore = Score;
				Best = Middle;
			}
		}
	}
	if (BestScore >= 1.0e12)
	{
		// Relaxed fallback so city placement never falls back to DBL_MAX if all primary ring points were near mountains/rivers.
		for (double Out = 20000.0; Out <= 85000.0; Out += 5000.0)
		{
			for (int32 Step = 0; Step < 36; ++Step)
			{
				const double Bearing = UE_TWO_PI * Step / 36.0;
				const planet::Vec3d Middle = At(Up, Out * FMath::Cos(Bearing), Out * FMath::Sin(Bearing));
				const planet::TerrainSample Sample = Terrain.sampleAt(Middle);
				if (Sample.heightM < 4.0 || Sample.mountain > 0.30 || Sample.riverDistanceM < 250.0 || planet::heightAboveWaterM(Sample) < 3.0)
				{
					continue;
				}
				double Relief = 0.0;
				bool bDry = true;
				for (const double Reach : {110.0, 225.0, 400.0})
				{
					for (int32 Around = 0; Around < 10; ++Around)
					{
						const double A = UE_TWO_PI * Around / 10.0;
						const planet::TerrainSample Edge = Terrain.sampleAt(At(Middle, Reach * FMath::Cos(A), Reach * FMath::Sin(A)));
						Relief = FMath::Max(Relief, FMath::Abs(Edge.heightM - Sample.heightM) * (Reach > 300.0 ? 0.5 : 1.0));
						bDry &= planet::heightAboveWaterM(Edge) > 1.0;
					}
				}
				const double Score = Relief + Sample.mountain * 25.0 + Out * 0.0001;
				if (bDry && Score < BestScore)
				{
					BestScore = Score;
					Best = Middle;
				}
			}
		}
	}
	UE_LOG(LogSpaceGame, Display, TEXT("[places] city ground: %.1f km from the site, relief score %.1f"), planet::length(Best - Up) * Radius / 1000.0, BestScore);
	return Best;
}

namespace
{
	/**
	 * Finds a true coastal harbour bay site on Arden for Port Meridian (`meridian_v2`), bisecting onto
	 * the exact sea-level shoreline (`0.05..0.90 m`) and orienting `OutCityNorth` along the coast so
	 * Port Meridian's Harbour Bay (`JSON -Y`, mapped to `+CityEast = cross(CityNorth, CityDir)`) faces
	 * directly out into Arden's open ocean while Downtown & hillside terraces (`JSON +Y`) rise inland.
	 */
	bool FindCoastalMeridianSite(
		const planet::TerrainModel& Terrain,
		const planet::Vec3d& RefUp,
		planet::Vec3d& OutCityDir,
		planet::Vec3d& OutCityNorth)
	{
		const double Radius = Terrain.radiusM();
		const planet::Vec3d RefPole = FMath::Abs(RefUp.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
		const planet::Vec3d RefEast = planet::normalized(planet::cross(RefPole, RefUp));
		const planet::Vec3d RefNorth = planet::cross(RefUp, RefEast);
		const auto OffsetDir = [Radius](const planet::Vec3d& Base, const planet::Vec3d& AxisA, const double DistA,
			const planet::Vec3d& AxisB, const double DistB) -> planet::Vec3d
		{
			return planet::normalized(Base + (AxisA * DistA + AxisB * DistB) * (1.0 / Radius));
		};

		double BestScore = TNumericLimits<double>::Max();
		bool bFound = false;

		auto SearchCoastalPass = [&](const double MaxDistM, const double StepDistM, const int32 Bearings, const bool bRelaxed)
		{
			for (int32 Step = 0; Step < Bearings; ++Step)
			{
				const double Bearing = UE_TWO_PI * static_cast<double>(Step) / static_cast<double>(Bearings);
				const double CosB = FMath::Cos(Bearing);
				const double SinB = FMath::Sin(Bearing);

				planet::Vec3d PrevDir = OffsetDir(RefUp, RefNorth, 15000.0 * CosB, RefEast, 15000.0 * SinB);
				double PrevH = Terrain.heightAt(PrevDir);

				for (double Out = 20000.0; Out <= MaxDistM; Out += StepDistM)
				{
					const planet::Vec3d CurrDir = OffsetDir(RefUp, RefNorth, Out * CosB, RefEast, Out * SinB);
					const double CurrH = Terrain.heightAt(CurrDir);
					const bool bCrossedShore = (PrevH > 0.0 && CurrH <= 0.0) || (PrevH <= 0.0 && CurrH > 0.0);
					if (bCrossedShore)
					{
						// Bisect onto the exact shoreline (0.05..0.95 m above sea level).
						planet::Vec3d LandDir = (PrevH > 0.0) ? PrevDir : CurrDir;
						planet::Vec3d SeaDir = (PrevH > 0.0) ? CurrDir : PrevDir;
						for (int32 Iter = 0; Iter < 14; ++Iter)
						{
							const planet::Vec3d MidDir = planet::normalized(LandDir + SeaDir);
							const double MidH = Terrain.heightAt(MidDir);
							if (MidH > 0.35)
							{
								LandDir = MidDir;
							}
							else
							{
								SeaDir = MidDir;
							}
						}
						const planet::Vec3d ShoreDir = LandDir;
						const planet::TerrainSample ShoreSample = Terrain.sampleAt(ShoreDir);
						const double MinRiverDist = bRelaxed ? 120.0 : 320.0;
						const double MaxMountain = bRelaxed ? 0.45 : 0.25;
						if (ShoreSample.heightM >= 0.02 && ShoreSample.heightM <= 1.60
							&& ShoreSample.riverDistanceM >= MinRiverDist
							&& ShoreSample.mountain <= MaxMountain)
						{
							const planet::Vec3d LocalPole = FMath::Abs(ShoreDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
							const planet::Vec3d BaseE = planet::normalized(planet::cross(LocalPole, ShoreDir));
							const planet::Vec3d BaseN = planet::cross(ShoreDir, BaseE);

							// Test 16 candidate seaward directions (CityEast = SeawardDir, CityNorth = cross(ShoreDir, SeawardDir)).
							for (int32 Az = 0; Az < 16; ++Az)
							{
								const double Angle = UE_TWO_PI * static_cast<double>(Az) / 16.0;
								const planet::Vec3d Seaward = planet::normalized(BaseN * FMath::Cos(Angle) + BaseE * FMath::Sin(Angle));
								const planet::Vec3d CoastNorth = planet::normalized(planet::cross(ShoreDir, Seaward));

								// Seaward (+Seaward = JSON -Y): MUST be open ocean across the Harbour Bay!
								const double SeaNear = Terrain.heightAt(OffsetDir(ShoreDir, Seaward, 750.0, CoastNorth, 0.0));
								const double SeaMid = Terrain.heightAt(OffsetDir(ShoreDir, Seaward, 1800.0, CoastNorth, 0.0));
								const double SeaFar = Terrain.heightAt(OffsetDir(ShoreDir, Seaward, 3200.0, CoastNorth, 0.0));
								const double SeaWingW = Terrain.heightAt(OffsetDir(ShoreDir, Seaward, 1400.0, CoastNorth, -1400.0));
								const double SeaWingE = Terrain.heightAt(OffsetDir(ShoreDir, Seaward, 1400.0, CoastNorth, 1400.0));

								const double MaxSeaH = bRelaxed ? -0.5 : -2.0;
								if (SeaNear > MaxSeaH || SeaMid > MaxSeaH || SeaFar > MaxSeaH
									|| SeaWingW > (bRelaxed ? 2.0 : -0.5) || SeaWingE > (bRelaxed ? 2.0 : -0.5))
								{
									continue;
								}

								// Landward (-Seaward = JSON +Y): MUST be rising dry coastal land behind the Harbour Quay!
								const double LandNear = Terrain.heightAt(OffsetDir(ShoreDir, Seaward, -650.0, CoastNorth, 0.0));
								const double LandMid = Terrain.heightAt(OffsetDir(ShoreDir, Seaward, -1500.0, CoastNorth, 0.0));
								const double LandBack = Terrain.heightAt(OffsetDir(ShoreDir, Seaward, -2500.0, CoastNorth, 0.0));
								const double LandWingW = Terrain.heightAt(OffsetDir(ShoreDir, Seaward, -800.0, CoastNorth, -1600.0));
								const double LandWingE = Terrain.heightAt(OffsetDir(ShoreDir, Seaward, -800.0, CoastNorth, 1600.0));

								if (LandNear < (bRelaxed ? 0.5 : 2.0) || LandMid < (bRelaxed ? 1.0 : 4.0)
									|| LandWingW < (bRelaxed ? -4.0 : 0.0) || LandWingE < (bRelaxed ? -4.0 : 0.0))
								{
									continue;
								}

								// Ideal Port Meridian topography: gentle rising coastal slope (LandNear ~25 m, LandMid ~65 m, LandBack ~120 m).
								const double SlopeErr = FMath::Abs(LandNear - 25.0) * 0.7
									+ FMath::Abs(LandMid - 65.0) * 0.5
									+ FMath::Abs(LandBack - 125.0) * 0.3
									+ FMath::Abs(LandWingW - 28.0) * 0.35
									+ FMath::Abs(LandWingE - 28.0) * 0.35;
								const double DistKm = planet::length(ShoreDir - RefUp) * Radius * 0.001;
								const double Score = SlopeErr + ShoreSample.mountain * 60.0 + DistKm * 0.35 + FMath::Abs(ShoreSample.heightM - 0.35) * 15.0;
								if (Score < BestScore)
								{
									BestScore = Score;
									OutCityDir = ShoreDir;
									OutCityNorth = CoastNorth;
									bFound = true;
								}
							}
						}
					}
					PrevDir = CurrDir;
					PrevH = CurrH;
				}
			}
		};

		SearchCoastalPass(165000.0, 4500.0, 48, false);
		if (!bFound)
		{
			SearchCoastalPass(260000.0, 5000.0, 64, true);
		}
		if (bFound)
		{
			const double DistKm = planet::length(OutCityDir - RefUp) * Radius * 0.001;
			const double ShoreH = Terrain.heightAt(OutCityDir);
			const planet::Vec3d Seaward = planet::normalized(planet::cross(OutCityNorth, OutCityDir));
			const double BayDepth = Terrain.heightAt(OffsetDir(OutCityDir, Seaward, 1500.0, OutCityNorth, 0.0));
			const double HillsH = Terrain.heightAt(OffsetDir(OutCityDir, Seaward, -1500.0, OutCityNorth, 0.0));
			UE_LOG(LogSpaceGame, Display,
				TEXT("[places] Port Meridian coastal harbour bay: %.1f km from start, shore=%.2f m, bay(1.5km)=%.1f m, hills(1.5km)=+%.1f m (score=%.1f)"),
				DistKm, ShoreH, BayDepth, HillsH, BestScore);
		}
		return bFound;
	}
}

planet::Vec3d ASpaceGameMode::FindOutpostGround() const
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();
	const planet::Vec3d Up = SiteDir;
	const planet::Vec3d Pole = FMath::Abs(Up.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
	const planet::Vec3d East = planet::normalized(planet::cross(Pole, Up));
	const planet::Vec3d North = planet::cross(Up, East);
	const auto At = [&](const planet::Vec3d& From, const double NorthM, const double EastM)
	{
		return planet::normalized(From + (North * NorthM + East * EastM) * (1.0 / Radius));
	};
	planet::Vec3d Best = At(Up, 2500.0, 0.0);
	double BestScore = TNumericLimits<double>::Max();

	const auto SearchRings = [&](const double MinOutM, const double MaxOutM, const double StepOutM, const int32 Bearings,
		const double MinHeightM, const double MaxMountain, const double MinRiverDistM, const double MinAboveWaterM, const double MinEdgeWaterM)
	{
		for (double Out = MinOutM; Out <= MaxOutM; Out += StepOutM)
		{
			for (int32 Step = 0; Step < Bearings; ++Step)
			{
				const double Bearing = UE_TWO_PI * Step / static_cast<double>(Bearings);
				const planet::Vec3d Middle = At(Up, Out * FMath::Cos(Bearing), Out * FMath::Sin(Bearing));
				const planet::TerrainSample Sample = Terrain.sampleAt(Middle);
				if (Sample.heightM < MinHeightM || Sample.mountain > MaxMountain
					|| Sample.riverDistanceM < MinRiverDistM || planet::heightAboveWaterM(Sample) < MinAboveWaterM)
				{
					continue;
				}
				// How far the ground strays from level over the outpost's whole footprint, and its margin.
				double Relief = 0.0;
				bool bDry = true;
				for (const double Reach : {50.0, 95.0, 190.0})
				{
					for (int32 Around = 0; Around < 8; ++Around)
					{
						const double A = UE_TWO_PI * Around / 8.0;
						const planet::TerrainSample Edge = Terrain.sampleAt(At(Middle, Reach * FMath::Cos(A), Reach * FMath::Sin(A)));
						Relief = FMath::Max(Relief, FMath::Abs(Edge.heightM - Sample.heightM) * (Reach > 150.0 ? 0.5 : 1.0));
						bDry &= planet::heightAboveWaterM(Edge) > MinEdgeWaterM;
					}
				}
				// Prefer genuinely flat valley floors (mountain <= 0.05) while smoothly accepting gentle foothill flats.
				const double Score = Relief + Sample.mountain * 24.0 + Out * 0.0006;
				if (bDry && Score < BestScore)
				{
					BestScore = Score;
					Best = Middle;
				}
			}
		}
	};

	// Pass 1: Ideal dry river-valley terrace 1.5 - 8.0 km from the starting clearing.
	SearchRings(1500.0, 8000.0, 500.0, 36, 4.0, 0.18, 260.0, 3.5, 1.2);
	// Pass 2: Expanded valley/foothill fallback up to 14 km if Pass 1 found no candidate.
	if (BestScore >= 1.0e12)
	{
		SearchRings(1500.0, 14000.0, 500.0, 36, 2.5, 0.45, 140.0, 2.0, 0.5);
	}
	// Pass 3: Guaranteed finite relief evaluation on Best so BestScore is NEVER DBL_MAX.
	if (BestScore >= 1.0e12)
	{
		const planet::TerrainSample BaseSample = Terrain.sampleAt(Best);
		double Relief = 0.0;
		for (const double Reach : {50.0, 95.0, 190.0})
		{
			for (int32 Around = 0; Around < 8; ++Around)
			{
				const double A = UE_TWO_PI * Around / 8.0;
				const planet::TerrainSample Edge = Terrain.sampleAt(At(Best, Reach * FMath::Cos(A), Reach * FMath::Sin(A)));
				Relief = FMath::Max(Relief, FMath::Abs(Edge.heightM - BaseSample.heightM) * (Reach > 150.0 ? 0.5 : 1.0));
			}
		}
		BestScore = Relief + BaseSample.mountain * 24.0 + planet::length(Best - Up) * Radius * 0.0006;
	}
	UE_LOG(LogSpaceGame, Display, TEXT("[places] outpost ground: %.0f m from the site, relief score %.1f"), planet::length(Best - Up) * Radius, BestScore);
	return Best;
}

void ASpaceGameMode::SetUpPlaces()
{
	UWorld* World = GetWorld();
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();
	// (-NoPlaces: the planet as it is without anything built on or over it.)
	const bool bPlaces = !FParse::Param(FCommandLine::Get(), TEXT("NoPlaces"));
	OutpostDir = SiteDir;
	double Height = FMath::Max(Terrain.heightAt(SiteDir), 0.0);
	// (-OutpostAs=name: another place stood where the outpost is, to look at: one laid out from blocks, say.)
	// Default to our reworked Tier-3 Arden river-valley town (Valehaven, 79 native PBR blocks,
	// 7 enterable rooms, 2 wyvern_v7-cleared landing pads), falling back to legacy outpost only if missing.
	FString OutpostName = ASpaceSite::Exists(TEXT("arden_town_valehaven"))
		? TEXT("arden_town_valehaven")
		: TEXT("outpost");
	const bool bStandIn = FParse::Value(FCommandLine::Get(), TEXT("-OutpostAs="), OutpostName);
	const bool bIsValehaven = OutpostName.Equals(TEXT("arden_town_valehaven"), ESearchCase::IgnoreCase);
	// Whichever plan stands there, the town is Fallow: the map, the traders and its own people call it that.
	const FString OutpostTitle = TEXT("FALLOW");
	if (bPlaces && ASpaceSite::Exists(OutpostName))
	{
		// The starting base: its ground is levelled first, then it is stood on the level, facing north.
		if (!SpaceFoundPlaces::Find(TEXT("arden/outpost"), Terrain, OutpostDir))
		{
			OutpostDir = FindOutpostGround();
			SpaceFoundPlaces::Note(TEXT("arden/outpost"), Terrain, OutpostDir);
		}
		const double OutpostFlatR = bStandIn ? 240.0 : (bIsValehaven ? 135.0 : 92.0);
		const double OutpostBlendR = bStandIn ? 180.0 : (bIsValehaven ? 85.0 : 130.0);
		Height = Planet->AddSite(OutpostDir, OutpostFlatR, OutpostBlendR);
		const planet::Vec3d Pole = FMath::Abs(OutpostDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
		const planet::Vec3d North = planet::cross(OutpostDir, planet::normalized(planet::cross(Pole, OutpostDir)));
		Outpost = World->SpawnActor<ASpaceSite>(PlanetUnreal::Position(OutpostDir * (Radius + Height)),
			FRotationMatrix::MakeFromZX(PlanetUnreal::Direction(OutpostDir), PlanetUnreal::Direction(North)).Rotator());
		if (Outpost->Build(OutpostName, FSpaceSystem::Outpost, *OutpostTitle))
		{
			Outpost->RegisterPlanetClearings(Planet);
			// (Its people are put there once the factions and any kept game are known: see PopulatePlaces.)
		}
		else
		{
			Outpost->Destroy();
			Outpost = nullptr;
		}
	}
	System.SetOutpost(OutpostDir, Height);
	if (FParse::Param(FCommandLine::Get(), TEXT("NpcAlignmentShowcase")))
	{
		// Single-archetype studio alignment showcase spawns its own isolated furniture props & NPCs;
		// skip secondary planetary cities, orbital megastations, and 65 outposts so VRAM stays lean.
		return;
	}
	const bool bDedicatedShowcase =
		FParse::Param(FCommandLine::Get(), TEXT("PlanetV6FleetShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetArdenShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetCityInteriorShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetMeridianLiveShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetMosKarranLiveShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetShipInteriorShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetKharisOutpostShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetDiegeticScreenShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetLightingShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetNpcLivingShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetCombatShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetShipSystemsShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetSpaceOpsShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetCloudBaseShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetPlayerShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetWorldLifeShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("WorldLifeShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("NpcAlignmentShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetWeatheringParityShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("WeatheringParityShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("PlanetAnimGymShowcase"))
		|| FParse::Param(FCommandLine::Get(), TEXT("AnimGymShowcase"));
	// The new Port Meridian, at the same place in the world; the old one if a part is missing or -MeridianOld asks for it.
	const bool bMeridianNext = SpaceMeridianChoice::Next();
	const bool bUseMeridianV2 = bMeridianNext || ASpaceSite::Exists(TEXT("meridian_v2"));
	const FString CityAsset = bMeridianNext ? TEXT("meridian_next_v2") : (bUseMeridianV2 ? TEXT("meridian_v2") : TEXT("meridian"));
	if (bPlaces && !bDedicatedShowcase && ASpaceSite::Exists(CityAsset))
	{
		// Port Meridian (`meridian_v2`) is a coastal harbour-bay capital (`datum_z_m = 0`, Harbour Bay seabed = -24 m,
		// Harbor Promenade Quay at Z = 0..3.2 m): place it on an actual Arden coastal shoreline oriented with its
		// Harbour Bay facing the open ocean so real animated ocean water (`M_Sea`) fills the entire bay right up
		// against the quay seawall. Falls back cleanly to FindCityGround() for legacy `meridian` or if no coast found.
		planet::Vec3d CoastalNorth(0.0, 0.0, 0.0);
		bool bHasCoastalOrientation = false;
		if (bUseMeridianV2)
		{
			bHasCoastalOrientation = SpaceFoundPlaces::Find(TEXT("arden/meridian"), Terrain, CityDir, &CoastalNorth);
			if (!bHasCoastalOrientation)
			{
				bHasCoastalOrientation = FindCoastalMeridianSite(Terrain, SiteDir, CityDir, CoastalNorth);
				if (bHasCoastalOrientation) { SpaceFoundPlaces::Note(TEXT("arden/meridian"), Terrain, CityDir, &CoastalNorth); }
			}
		}
		if (!bHasCoastalOrientation)
		{
			CityDir = FindCityGround();
			const planet::Vec3d Pole = FMath::Abs(CityDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
			CoastalNorth = planet::cross(CityDir, planet::normalized(planet::cross(Pole, CityDir)));
		}
		const double CityFlatR = bMeridianNext ? 4450.0 : (bUseMeridianV2 ? 1950.0 : 226.0);
		const double CityBlendR = bUseMeridianV2 ? 3600.0 : 190.0;
		const double CityHeight = Planet->AddSite(CityDir, CityFlatR, CityBlendR);
		City = World->SpawnActor<ASpaceSite>(PlanetUnreal::Position(CityDir * (Radius + CityHeight)),
			FRotationMatrix::MakeFromZX(PlanetUnreal::Direction(CityDir), PlanetUnreal::Direction(CoastalNorth)).Rotator());
		if (City->Build(CityAsset, FSpaceSystem::Meridian, bUseMeridianV2 ? TEXT("PORT MERIDIAN") : TEXT("MERIDIAN"),
			/*bUseAuthoredSupports=*/ bMeridianNext))
		{
			if (bMeridianNext) { PublishSiteBodies(*World, true); }
			City->RegisterPlanetClearings(Planet);
			System.SetCity(CityDir, CityHeight);
		}
		else
		{
			City->Destroy();
			City = nullptr;
		}
	}
	if (bPlaces && MoonPlanet && ASpaceSite::Exists(TEXT("tycho")))
	{
		// Tycho Deep, on the moon: the most level ground to be found in the morning of its day (the sun half way
		// up its sky), made level for it.
		const planet::TerrainModel& Lunar = MoonPlanet->Terrain();
		const planet::Vec3d ToSun = planet::normalized(MoonPlanet->ToPlanetM(PlanetUnreal::Position(SunPlanetM)));
		const planet::Vec3d Across = planet::normalized(planet::cross(ToSun, planet::Vec3d(0.0, 0.0, 1.0)));
		double Best = 1.0e9;
		const bool bKept = SpaceFoundPlaces::Find(TEXT("pale/tycho"), Lunar, BaseDir);
		for (int32 Try = bKept ? 600 : 0; Try < 600; ++Try)
		{
			const double Angle = 0.7 + 0.005 * (Try % 30);
			const double Round = 0.314 * (Try / 30);
			const planet::Vec3d Side = Across * FMath::Cos(Round) + planet::cross(ToSun, Across) * FMath::Sin(Round);
			const planet::Vec3d Dir = planet::normalized(ToSun * FMath::Cos(Angle) + Side * FMath::Sin(Angle));
			const double Slope = Lunar.slopeDegAt(Dir, 220.0) + Lunar.slopeDegAt(Dir, 60.0) + Lunar.slopeDegAt(Dir, 12.0);
			if (Slope < Best)
			{
				Best = Slope;
				BaseDir = Dir;
			}
		}
		if (!bKept) { SpaceFoundPlaces::Note(TEXT("pale/tycho"), Lunar, BaseDir); }
		const double BaseHeight = MoonPlanet->AddSite(BaseDir, 170.0, 140.0);
		const planet::Vec3d Pole = FMath::Abs(BaseDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
		const planet::Vec3d North = planet::cross(BaseDir, planet::normalized(planet::cross(Pole, BaseDir)));
		const FVector At = MoonPlanet->FromPlanetM(BaseDir * (Lunar.radiusM() + BaseHeight));
		Base = World->SpawnActor<ASpaceSite>(At, FRotationMatrix::MakeFromZX(PlanetUnreal::Direction(BaseDir), PlanetUnreal::Direction(North)).Rotator());
		if (Base->Build(TEXT("tycho"), FSpaceSystem::Tycho, TEXT("TYCHO DEEP")))
		{
			Base->RegisterPlanetClearings(MoonPlanet);
			System.SetTycho(PlanetUnreal::ToPlanetPosition(At));
			UE_LOG(LogSpaceGame, Display, TEXT("[places] Tycho Deep: on Pale, %.1f degrees of slope before levelling, %.0f m above its datum"), Best / 3.0, BaseHeight);
		}
		else
		{
			Base->Destroy();
			Base = nullptr;
		}
	}
	const bool bHasCinderObsidianV1 = ASpaceSite::Exists(TEXT("cinder_obsidian_v1"));
	if (bPlaces && CinderPlanet && (bHasCinderObsidianV1 || ASpaceSite::Exists(TEXT("kiln"))))
	{
		// Obsidian Forge (or legacy The Kiln) on Cinder: level ground in the long morning of its day,
		// where the sun stands lower and the shades can keep it off, made level for it.
		const planet::TerrainModel& Burnt = CinderPlanet->Terrain();
		const planet::Vec3d ToSun = planet::normalized(CinderPlanet->ToPlanetM(PlanetUnreal::Position(SunPlanetM)));
		const planet::Vec3d Across = planet::normalized(planet::cross(ToSun, planet::Vec3d(0.0, 0.0, 1.0)));
		double Best = 1.0e9;
		const bool bKept = SpaceFoundPlaces::Find(TEXT("cinder/kiln"), Burnt, ClaimDir);
		for (int32 Try = bKept ? 600 : 0; Try < 600; ++Try)
		{
			const double Angle = 0.85 + 0.005 * (Try % 30);
			const double Round = 0.314 * (Try / 30);
			const planet::Vec3d Side = Across * FMath::Cos(Round) + planet::cross(ToSun, Across) * FMath::Sin(Round);
			const planet::Vec3d Dir = planet::normalized(ToSun * FMath::Cos(Angle) + Side * FMath::Sin(Angle));
			const double Slope = Burnt.slopeDegAt(Dir, 220.0) + Burnt.slopeDegAt(Dir, 60.0) + Burnt.slopeDegAt(Dir, 12.0);
			if (Slope < Best)
			{
				Best = Slope;
				ClaimDir = Dir;
			}
		}
		const double ClaimFlatR = bHasCinderObsidianV1 ? 545.0 : 130.0;
		const double ClaimBlendR = bHasCinderObsidianV1 ? 960.0 : 120.0;
		if (!bKept) { SpaceFoundPlaces::Note(TEXT("cinder/kiln"), Burnt, ClaimDir); }
		const double ClaimHeight = CinderPlanet->AddSite(ClaimDir, ClaimFlatR, ClaimBlendR);
		const planet::Vec3d Pole = FMath::Abs(ClaimDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
		const planet::Vec3d North = planet::cross(ClaimDir, planet::normalized(planet::cross(Pole, ClaimDir)));
		const FVector At = CinderPlanet->FromPlanetM(ClaimDir * (Burnt.radiusM() + ClaimHeight));
		Claim = World->SpawnActor<ASpaceSite>(At, FRotationMatrix::MakeFromZX(PlanetUnreal::Direction(ClaimDir), PlanetUnreal::Direction(North)).Rotator());
		const TCHAR* CinderAssetName = bHasCinderObsidianV1 ? TEXT("cinder_obsidian_v1") : TEXT("kiln");
		const TCHAR* CinderSiteTitle = bHasCinderObsidianV1 ? TEXT("OBSIDIAN FORGE") : TEXT("THE KILN");
		if (Claim->Build(CinderAssetName, FSpaceSystem::Kiln, CinderSiteTitle))
		{
			Claim->RegisterPlanetClearings(CinderPlanet);
			System.SetKiln(PlanetUnreal::ToPlanetPosition(At));
			UE_LOG(LogSpaceGame, Display, TEXT("[places] %s (%s): on Cinder, %.1f degrees of slope before levelling, %.0f m above its datum"),
				CinderSiteTitle, CinderAssetName, Best / 3.0, ClaimHeight);
		}
		else
		{
			Claim->Destroy();
			Claim = nullptr;
		}
	}
	const auto HasV6OrbitalKits = []() -> bool
	{
		return FPackageName::DoesPackageExist(TEXT("/Game/Art/Modular/orbital_v6_megascale_kit/SM_orb6_mega_ring_arc_90deg"))
			&& FPackageName::DoesPackageExist(TEXT("/Game/Art/Modular/orbital_v4_specialty_kit/SM_orb4_capital_hangar_bay_64m"));
	};
	const auto PickOrbitalStationAsset = [&HasV6OrbitalKits](const TCHAR* Decks, const TCHAR* V6Candidate, const TCHAR* FallbackA, const TCHAR* FallbackB = nullptr) -> FString
	{
		if (FSpaceOrbitalShuttle::Available(Decks)) { return Decks; }
		if (V6Candidate && HasV6OrbitalKits() && ASpaceSite::Exists(V6Candidate))
		{
			return V6Candidate;
		}
		if (FallbackA && ASpaceSite::Exists(FallbackA))
		{
			return FallbackA;
		}
		if (FallbackB && ASpaceSite::Exists(FallbackB))
		{
			return FallbackB;
		}
		return FString();
	};
	const FString AnchorageAsset = PickOrbitalStationAsset(
		TEXT("orbit_anchorage"), TEXT("v6_mega_kharis_megascale_refinery_hybrid"), TEXT("anchorage"), TEXT("station"));
	if (bPlaces && !AnchorageAsset.IsEmpty())
	{
		// Ringers’ orbital refinery with the original kit as a fallback.
		Anchorage = World->SpawnActor<ASpaceSite>(PlanetUnreal::Position(System.Place(FSpaceSystem::Anchorage).CentreM),
			FRotationMatrix::MakeFromZX(PlanetUnreal::Direction(System.AnchorageUp()), PlanetUnreal::Direction(System.AnchorageForward())).Rotator());
		FVector At, Face;
		if (!Anchorage->Build(AnchorageAsset, FSpaceSystem::Anchorage, TEXT("ANCHORAGE")))
		{
			Anchorage->Destroy();
			Anchorage = nullptr;
		}
		else
		{
			UE_LOG(LogSpaceGame, Display, TEXT("[places] ANCHORAGE built from '%s'"), *AnchorageAsset);
			// (People: see PopulatePlaces.)
			if (Anchorage->Approach(At, Face))
			{
				System.SetApproach(FSpaceSystem::Anchorage, PlanetUnreal::ToPlanetPosition(At), PlanetUnreal::ToPlanetPosition(Face));
			}
		}
	}
	// Modular-kit settlements on Helion's outer & newly discovered worlds (Hale, Kharis, Vesper, Pelagos).
	if (bPlaces && !bDedicatedShowcase)
	{
		struct FWorldSettlementSpec
		{
			int32 BodyPlace;
			const TCHAR* AssetName;
			const TCHAR* Title;
			const TCHAR* What;
			FLinearColor Colour;
			double FlatR;
			double BlendR;
			double MinHeightM;
		};
		const bool bHasMosKarranV2 = ASpaceSite::Exists(TEXT("mos_karran_v2"));
		const bool bHasVesperFrostveilV1 = ASpaceSite::Exists(TEXT("vesper_frostveil_v1"));
		const FWorldSettlementSpec ExtraSpecs[] = {
			{FSpaceSystem::Hale,    TEXT("world_frosthold"), TEXT("FROSTHOLD"), TEXT("a cryo-mining camp on Hale's ice crust"), FLinearColor(0.66f, 0.84f, 1.0f), 185.0, 140.0, -1.0e6},
			{FSpaceSystem::Kharis,  bHasMosKarranV2 ? TEXT("mos_karran_v2") : TEXT("world_sunreach"), bHasMosKarranV2 ? TEXT("MOS KARRAN") : TEXT("SUNREACH"), bHasMosKarranV2 ? TEXT("the domed desert capital of Kharis") : TEXT("a desert starport on Kharis"), FLinearColor(1.0f, 0.78f, 0.42f), bHasMosKarranV2 ? 485.0 : 210.0, bHasMosKarranV2 ? 980.0 : 160.0, 25.0},
			{FSpaceSystem::Vesper,  bHasVesperFrostveilV1 ? TEXT("vesper_frostveil_v1") : TEXT("world_highspire"), bHasVesperFrostveilV1 ? TEXT("FROSTVEIL SPIRE") : TEXT("HIGHSPIRE"), bHasVesperFrostveilV1 ? TEXT("a 3-terrace glacial amphitheater fjord city on Vesper") : TEXT("an alpine mountain town on Vesper"), bHasVesperFrostveilV1 ? FLinearColor(0.46f, 0.72f, 0.92f) : FLinearColor(0.55f, 0.86f, 0.72f), bHasVesperFrostveilV1 ? 540.0 : 195.0, bHasVesperFrostveilV1 ? 960.0 : 150.0, 30.0},
			{FSpaceSystem::Pelagos, TEXT("world_tidewatch"), TEXT("TIDEWATCH"), TEXT("an island refinery port on Pelagos's seas"), FLinearColor(0.35f, 0.82f, 0.92f), 190.0, 140.0, 15.0},
		};
		for (const FWorldSettlementSpec& Spec : ExtraSpecs)
		{
			APlanetActor* WorldBody = LandableWorlds.FindRef(Spec.BodyPlace);
			if (!WorldBody || !ASpaceSite::Exists(Spec.AssetName))
			{
				continue;
			}
			FSpacePlace NewPlace;
			NewPlace.Name = Spec.Title;
			NewPlace.What = Spec.What;
			NewPlace.Kind = FSpacePlace::EKind::Outpost;
			NewPlace.RadiusM = Spec.FlatR;
			NewPlace.Parent = Spec.BodyPlace;
			NewPlace.Ground = Spec.BodyPlace;
			NewPlace.Colour = Spec.Colour;
			NewPlace.bServices = true;

			const planet::TerrainModel& BodyTerrain = WorldBody->Terrain();
			const planet::Vec3d ToSun = planet::normalized(WorldBody->ToPlanetM(PlanetUnreal::Position(SunPlanetM)));
			const planet::Vec3d Across = planet::normalized(planet::cross(ToSun, planet::Vec3d(0.0, 0.0, 1.0)));
			planet::Vec3d PickDir = ToSun;
			double BestScore = 1.0e9;
			const FString Key = FString(TEXT("world/")) + Spec.AssetName;
			const bool bKept = SpaceFoundPlaces::Find(Key, BodyTerrain, PickDir);
			for (int32 Try = bKept ? 700 : 0; Try < 700; ++Try)
			{
				const double Angle = 0.55 + 0.008 * (Try % 35);
				const double Round = 0.314 * (Try / 35);
				const planet::Vec3d Side = Across * FMath::Cos(Round) + planet::cross(ToSun, Across) * FMath::Sin(Round);
				const planet::Vec3d Cand = planet::normalized(ToSun * FMath::Cos(Angle) + Side * FMath::Sin(Angle));
				const double Elev = BodyTerrain.heightAt(Cand);
				if (Elev < Spec.MinHeightM)
				{
					continue;
				}
				const double Score = BodyTerrain.slopeDegAt(Cand, 200.0) + BodyTerrain.slopeDegAt(Cand, 55.0) + BodyTerrain.slopeDegAt(Cand, 12.0);
				if (Score < BestScore)
				{
					BestScore = Score;
					PickDir = Cand;
				}
			}
			if (!bKept) { SpaceFoundPlaces::Note(Key, BodyTerrain, PickDir); }
			const double SiteElev = WorldBody->AddSite(PickDir, Spec.FlatR, Spec.BlendR);
			const planet::Vec3d Pole = FMath::Abs(PickDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
			const planet::Vec3d North = planet::cross(PickDir, planet::normalized(planet::cross(Pole, PickDir)));
			const FVector AtCm = WorldBody->FromPlanetM(PickDir * (BodyTerrain.radiusM() + SiteElev));
			NewPlace.CentreM = PlanetUnreal::ToPlanetPosition(AtCm);
			const int32 PlaceIdx = System.AddPlace(NewPlace);
			ASpaceSite* MadeSite = World->SpawnActor<ASpaceSite>(AtCm, FRotationMatrix::MakeFromZX(PlanetUnreal::Direction(PickDir), PlanetUnreal::Direction(North)).Rotator());
			if (MadeSite && MadeSite->Build(Spec.AssetName, PlaceIdx, Spec.Title))
			{
				MadeSite->RegisterPlanetClearings(WorldBody);
				HelionExtraSites.Add(MadeSite);
				UE_LOG(LogSpaceGame, Display, TEXT("[places] %s: on %s (kit '%s'), slope %.1f deg, %.0f m elev"),
					Spec.Title, *System.Place(Spec.BodyPlace).Name, Spec.AssetName, BestScore / 3.0, SiteElev);
			}
			else if (MadeSite)
			{
				MadeSite->Destroy();
			}
		}
	}
	if (bPlaces)
	{
		LoadArdenWorldManifest();
	}
	Battle = World->SpawnActor<ASpaceBattle>();
	Battle->Build(nullptr);
	if (bPlaces)
	{
		SetUpCamp();
	}
	// Rocks to mine: a drift near home, and a richer one in the giant's rings, lying in their plane.
	if (bPlaces)
	{
		ShoalRocks = World->SpawnActor<ASpaceRocks>(PlanetUnreal::Position(System.Place(FSpaceSystem::Shoals).CentreM), FRotator::ZeroRotator);
		ShoalRocks->Build(7, System.Place(FSpaceSystem::Shoals).RadiusM * 100.0, 150, 0.12, 0.05);
		RingRocks = World->SpawnActor<ASpaceRocks>(PlanetUnreal::Position(System.Place(FSpaceSystem::Rings).CentreM),
			FRotationMatrix::MakeFromZ(PlanetUnreal::Direction(System.GiantPole())).Rotator());
		RingRocks->Build(11, System.Place(FSpaceSystem::Rings).RadiusM * 100.0, 180, 0.34, 0.14);
	}
	const FString HighportAsset = PickOrbitalStationAsset(
		TEXT("orbit_highport"), TEXT("v6_mega_everus_megascale_highport"), TEXT("station"));
	if (bPlaces && !HighportAsset.IsEmpty())
	{
		Station = World->SpawnActor<ASpaceSite>(PlanetUnreal::Position(System.Place(FSpaceSystem::Station).CentreM),
			FRotationMatrix::MakeFromZX(PlanetUnreal::Direction(System.StationUp()), PlanetUnreal::Direction(System.StationForward())).Rotator());
		FVector At, Face;
		if (!Station->Build(HighportAsset, FSpaceSystem::Station, TEXT("HIGHPORT")))
		{
			Station->Destroy();
			Station = nullptr;
		}
		else
		{
			UE_LOG(LogSpaceGame, Display, TEXT("[places] HIGHPORT built from '%s'"), *HighportAsset);
			// (People: see PopulatePlaces.)
			if (Station->Approach(At, Face))
			{
				System.SetApproach(FSpaceSystem::Station, PlanetUnreal::ToPlanetPosition(At), PlanetUnreal::ToPlanetPosition(Face));
			}
		}
	}
	StarlingRoute = FSpaceShuttle::Build(*this,Station.Get(),City.Get());
}

namespace
{
	// Per-site custom tangent North orientation computed from pre-grading terrain gradients
	// (used by `alpine_cloud_ridge` sites so JSON -Y launch arms project straight downhill over the canyon
	// and JSON +Y terraced bunkers climb straight uphill into the granite peak).
	TMap<FString, planet::Vec3d> GCustomSiteNorthByAssetId;

	planet::Vec3d ComputeDownhillAlpineSiteNorth(
		const planet::TerrainModel& Model,
		const planet::Vec3d& SiteDir,
		planet::Vec3d& OutUphillDir,
		double& OutDownhillDrop80M)
	{
		const double R = FMath::Max(Model.radiusM(), 1.0);
		const planet::Vec3d Pole = FMath::Abs(SiteDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
		const planet::Vec3d East0 = planet::normalized(planet::cross(Pole, SiteDir));
		const planet::Vec3d North0 = planet::cross(SiteDir, East0);
		const double StepRad = 60.0 / R;
		const double H_eP = Model.heightAt(planet::normalized(SiteDir + East0 * StepRad));
		const double H_eM = Model.heightAt(planet::normalized(SiteDir - East0 * StepRad));
		const double H_nP = Model.heightAt(planet::normalized(SiteDir + North0 * StepRad));
		const double H_nM = Model.heightAt(planet::normalized(SiteDir - North0 * StepRad));
		const double GradE = (H_eP - H_eM) / 120.0;
		const double GradN = (H_nP - H_nM) / 120.0;
		const planet::Vec3d UphillVec = East0 * GradE + North0 * GradN;
		OutUphillDir = (planet::length(UphillVec) > 1.0e-5) ? planet::normalized(UphillVec) : North0;
		const planet::Vec3d DownhillDir = OutUphillDir * -1.0;

		const double H0 = Model.heightAt(SiteDir);
		const double HDown80 = Model.heightAt(planet::normalized(SiteDir + DownhillDir * (80.0 / R)));
		OutDownhillDrop80M = H0 - HDown80;

		// Exact frame contract: SiteNorth = cross(SiteDir, DownhillDir) =>
		// site.east = cross(SiteNorth, SiteDir) = DownhillDir =>
		// Modular V2 SiteLocalCm reflects Y -> -Y, so JSON -Y maps to +ActorY = +site.east = DownhillDir
		// (cantilevered launch arms over cloud canyon) and JSON +Y maps to -site.east = UphillDir (climbing ridge)!
		return planet::normalized(planet::cross(SiteDir, DownhillDir));
	}

	bool BuildAlpineCloudMicroGradePatches(
		const FString& AssetId,
		TArray<planet::TerrainModel::SitePadPatch>& OutPatches,
		double& OutOuterBoundR)
	{
		OutPatches.Reset();
		OutOuterBoundR = 190.0;

		// 1. Start from ASpaceSite::BuildMicroGradePatchesFromReport, stripping downhill cantilevered
		//    launch-arm patches (centerEastM > 8 m <=> JSON Y < -8 m) so the granite cliff plunges
		//    freely beneath the cantilevered arms and triggers automatic steel truss support pylons!
		TArray<planet::TerrainModel::SitePadPatch> ReportPatches;
		double ReportBoundR = 96.0;
		if (ASpaceSite::BuildMicroGradePatchesFromReport(AssetId, ReportPatches, ReportBoundR, 14.0))
		{
			for (const planet::TerrainModel::SitePadPatch& Patch : ReportPatches)
			{
				if (Patch.centerEastM > 8.0)
				{
					continue;
				}
				OutPatches.Add(Patch);
			}
			OutOuterBoundR = FMath::Max(OutOuterBoundR, ReportBoundR);
		}

		// 2. Append explicit stepped alpine mountain terraces (`micro_grade_terraces[]`, e.g. Z = 0, +12, +24, +36, +48 m)
		//    so every fortress tier carves cleanly into the granite slope with bInteriorCutGuard = true!
		const FString ReportPath = FPaths::ProjectContentDir() / TEXT("Places") / (AssetId + TEXT(".json"));
		FString ReportText;
		TSharedPtr<FJsonObject> ReportRoot;
		const TArray<TSharedPtr<FJsonValue>>* TerraceArr = nullptr;
		if (FFileHelper::LoadFileToString(ReportText, *ReportPath)
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ReportText), ReportRoot)
			&& ReportRoot.IsValid()
			&& ReportRoot->TryGetArrayField(TEXT("micro_grade_terraces"), TerraceArr)
			&& TerraceArr)
		{
			for (const TSharedPtr<FJsonValue>& Val : *TerraceArr)
			{
				const TSharedPtr<FJsonObject> TObj = Val.IsValid() ? Val->AsObject() : nullptr;
				if (!TObj.IsValid())
				{
					continue;
				}
				double Cx = 0.0, Cy = 0.0, Hx = 24.0, Hy = 16.0, Zm = 0.0, YawDeg = 0.0, BlendM = 14.0;
				bool bCutGuard = true;
				TObj->TryGetNumberField(TEXT("cx"), Cx);
				TObj->TryGetNumberField(TEXT("cy"), Cy);
				TObj->TryGetNumberField(TEXT("hx"), Hx);
				TObj->TryGetNumberField(TEXT("hy"), Hy);
				TObj->TryGetNumberField(TEXT("z"), Zm);
				TObj->TryGetNumberField(TEXT("yaw"), YawDeg);
				TObj->TryGetNumberField(TEXT("blend"), BlendM);
				TObj->TryGetBoolField(TEXT("cut_guard"), bCutGuard);

				const double LocalYawRad = FMath::DegreesToRadians(-YawDeg);
				planet::TerrainModel::SitePadPatch Patch;
				Patch.centerNorthM = Cx;
				Patch.centerEastM = -Cy;
				Patch.halfX = FMath::Max(Hx, 2.0);
				Patch.halfY = FMath::Max(Hy, 2.0);
				Patch.cosYaw = FMath::Sin(LocalYawRad);
				Patch.sinYaw = FMath::Cos(LocalYawRad);
				Patch.floorRelM = Zm;
				Patch.blendM = FMath::Clamp(BlendM, 6.0, 24.0);
				Patch.bInteriorCutGuard = bCutGuard;

				const double Reach = FVector2D(Patch.centerEastM, Patch.centerNorthM).Size()
					+ FVector2D(Patch.halfX, Patch.halfY).Size();
				OutOuterBoundR = FMath::Max(OutOuterBoundR, Reach);
				OutPatches.Add(Patch);
			}
		}

		return !OutPatches.IsEmpty();
	}
}

void ASpaceGameMode::LoadArdenWorldManifest()
{
	if (!Planet)
	{
		return;
	}
	GCustomSiteNorthByAssetId.Reset();
	const FString ManifestPath = FPaths::ProjectContentDir() / TEXT("Places/arden_world_manifest.json");
	FString JsonText;
	TSharedPtr<FJsonObject> RootObj;
	if (!FPaths::FileExists(ManifestPath)
		|| !FFileHelper::LoadFileToString(JsonText, *ManifestPath)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), RootObj)
		|| !RootObj.IsValid())
	{
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* SitesArr = nullptr;
	if (!RootObj->TryGetArrayField(TEXT("sites"), SitesArr) || SitesArr->IsEmpty())
	{
		return;
	}

	TArray<TSharedPtr<FJsonValue>> CombinedSites = *SitesArr;
	const TArray<TSharedPtr<FJsonValue>>* AlpineHeroArr = nullptr;
	if (RootObj->TryGetArrayField(TEXT("alpine_hero_sites"), AlpineHeroArr) && AlpineHeroArr)
	{
		CombinedSites.Append(*AlpineHeroArr);
	}
	// Guarantee Cloudspire Garrison is registered on Arden's 2,550-3,200m alpine cloud ridge whenever built,
	// even if an older manifest omits alpine_hero_sites (without touching paused arden_town_* sites).
	if (ASpaceSite::Exists(TEXT("cloudspire_garrison")))
	{
		bool bHasCloudspireEntry = false;
		for (const TSharedPtr<FJsonValue>& ExistingVal : CombinedSites)
		{
			const TSharedPtr<FJsonObject> ExistingObj = ExistingVal.IsValid() ? ExistingVal->AsObject() : nullptr;
			FString ExistingId;
			if (ExistingObj.IsValid() && ExistingObj->TryGetStringField(TEXT("id"), ExistingId)
				&& ExistingId.Equals(TEXT("cloudspire_garrison"), ESearchCase::IgnoreCase))
			{
				bHasCloudspireEntry = true;
				break;
			}
		}
		if (!bHasCloudspireEntry)
		{
			TSharedPtr<FJsonObject> CloudObj = MakeShared<FJsonObject>();
			CloudObj->SetStringField(TEXT("id"), TEXT("cloudspire_garrison"));
			CloudObj->SetStringField(TEXT("title"), TEXT("Cloudspire Garrison"));
			CloudObj->SetStringField(TEXT("subtitle"), TEXT("a Concord alpine mountain fortress inside Arden's cloud deck"));
			CloudObj->SetStringField(TEXT("biome_target"), TEXT("alpine_cloud_ridge"));
			CloudObj->SetStringField(TEXT("archetype"), TEXT("alpine_cloud_garrison"));
			CloudObj->SetNumberField(TEXT("flat_radius_m"), 185.0);
			CloudObj->SetNumberField(TEXT("blend_radius_m"), 95.0);
			CloudObj->SetNumberField(TEXT("seed"), 4251.0);
			CloudObj->SetNumberField(TEXT("stream_spawn_km"), 16.0);
			CloudObj->SetNumberField(TEXT("stream_despawn_km"), 20.0);
			TArray<TSharedPtr<FJsonValue>> CloudColor;
			CloudColor.Add(MakeShared<FJsonValueNumber>(0.92));
			CloudColor.Add(MakeShared<FJsonValueNumber>(0.56));
			CloudColor.Add(MakeShared<FJsonValueNumber>(0.30));
			CloudObj->SetArrayField(TEXT("map_color"), CloudColor);
			CombinedSites.Add(MakeShared<FJsonValueObject>(CloudObj));
		}
	}

	const double Radius = Planet->Terrain().radiusM();
	const uint32 TerrainSeed = Planet->Terrain().params().seed;
	double DefaultSpawnKm = 14.0;
	double DefaultDespawnKm = 18.0;
	double MinSepKm = 11.0;
	RootObj->TryGetNumberField(TEXT("stream_spawn_km"), DefaultSpawnKm);
	RootObj->TryGetNumberField(TEXT("stream_despawn_km"), DefaultDespawnKm);
	RootObj->TryGetNumberField(TEXT("min_separation_km"), MinSepKm);

	TArray<planet::Vec3d> TakenDirs = {SiteDir, OutpostDir, CityDir};
	int32 LoadedCount = 0;
	uint32 BasePeopleSeed = 2101u;

	for (int32 Idx = 0; Idx < CombinedSites.Num(); ++Idx)
	{
		// Keep System.Places indices below 100 so star-system gates stay cleanly in Helion's local address space
		// (19 base + 4 Helion extra capitals + 50 Arden outposts + 1 Cloudspire + 15 Kharis outposts = 89 <= 94 < 100).
		if (System.Num() >= 94)
		{
			UE_LOG(LogSpaceGame, Warning, TEXT("[arden-manifest] reached local System.Places cap (%d); remaining sites skipped"), System.Num());
			break;
		}
		const TSharedPtr<FJsonObject> Obj = CombinedSites[Idx]->AsObject();
		if (!Obj.IsValid())
		{
			continue;
		}
		FString AssetId, Title, Subtitle, BiomeTarget, Archetype;
		if (!Obj->TryGetStringField(TEXT("id"), AssetId) || AssetId.IsEmpty() || !ASpaceSite::Exists(AssetId))
		{
			continue;
		}
		Obj->TryGetStringField(TEXT("title"), Title);
		if (Title.IsEmpty())
		{
			Title = AssetId;
		}
		Obj->TryGetStringField(TEXT("subtitle"), Subtitle);
		if (Subtitle.IsEmpty())
		{
			Subtitle = TEXT("a regional settlement on Arden");
		}
		Obj->TryGetStringField(TEXT("biome_target"), BiomeTarget);
		if (BiomeTarget.IsEmpty())
		{
			BiomeTarget = TEXT("forest_valley");
		}
		Obj->TryGetStringField(TEXT("archetype"), Archetype);

		double PitOuterHalfM = 0.0;
		double PitInnerHalfM = 0.0;
		double PitDepthM = 0.0;
		if (Archetype.Contains(TEXT("large_open_pit")))
		{
			PitOuterHalfM = 146.0;
			PitInnerHalfM = 42.0;
			PitDepthM = 150.0;
		}
		else if (Archetype.Contains(TEXT("open_pit")))
		{
			PitOuterHalfM = 60.0;
			PitInnerHalfM = 18.0;
			PitDepthM = 54.0;
		}

		double FlatR = 110.0;
		double BlendR = 130.0;
		double SiteSeedNum = static_cast<double>(3000 + Idx * 97);
		double SpawnKm = DefaultSpawnKm;
		double DespawnKm = DefaultDespawnKm;
		Obj->TryGetNumberField(TEXT("flat_radius_m"), FlatR);
		Obj->TryGetNumberField(TEXT("blend_radius_m"), BlendR);
		Obj->TryGetNumberField(TEXT("seed"), SiteSeedNum);
		Obj->TryGetNumberField(TEXT("stream_spawn_km"), SpawnKm);
		Obj->TryGetNumberField(TEXT("stream_despawn_km"), DespawnKm);

		FLinearColor MapCol(0.55f, 0.85f, 0.65f);
		const TArray<TSharedPtr<FJsonValue>>* ColArr = nullptr;
		if (Obj->TryGetArrayField(TEXT("map_color"), ColArr) && ColArr->Num() >= 3)
		{
			MapCol = FLinearColor(
				static_cast<float>((*ColArr)[0]->AsNumber()),
				static_cast<float>((*ColArr)[1]->AsNumber()),
				static_cast<float>((*ColArr)[2]->AsNumber()));
		}

		// Deterministic biome-matched site selection across Arden's actual terrain.
		const planet::TerrainModel& Terrain = Planet->Terrain();
		uint64 State = 0xA2DE4050ull ^ static_cast<uint64>(TerrainSeed)
			^ (static_cast<uint64>(static_cast<uint32>(SiteSeedNum)) * 0x9E3779B97F4A7C15ull)
			^ (static_cast<uint64>(Idx + 1) * 0xBF58476D1CE4E5B9ull);

		planet::Vec3d BestDir = SiteDir;
		double BestScore = TNumericLimits<double>::Max();
		const double MinSepM = MinSepKm * 1000.0;
		const bool bAlpineCloudRidge = (BiomeTarget == TEXT("alpine_cloud_ridge"));
		const int32 MaxTries = bAlpineCloudRidge ? 4800 : 420;
		const double ZBand = bAlpineCloudRidge ? 0.82 : 0.70;

		const FString Key = TEXT("arden/") + AssetId;
		const bool bKept = SpaceFoundPlaces::Find(Key, Terrain, BestDir);
		if (bKept) { BestScore = 0.0; }
		for (int32 Try = bKept ? MaxTries : 0; Try < MaxTries; ++Try)
		{
			State = planet::mix64(State);
			const double Z = (planet::hashToUnit(State) * 2.0 - 1.0) * ZBand; // temperate & alpine mountain belt
			State = planet::mix64(State);
			const double Lon = planet::hashToUnit(State) * UE_TWO_PI;
			const double Rxy = FMath::Sqrt(FMath::Max(1.0 - Z * Z, 0.0));
			const planet::Vec3d Cand = planet::normalized(planet::Vec3d(Rxy * FMath::Cos(Lon), Rxy * FMath::Sin(Lon), Z));

			bool bTooClose = false;
			for (const planet::Vec3d& Other : TakenDirs)
			{
				if (planet::length(Cand - Other) * Radius < MinSepM)
				{
					bTooClose = true;
					break;
				}
			}
			if (bTooClose)
			{
				continue;
			}

			const planet::TerrainSample S = Terrain.sampleAt(Cand);
			const double AboveWater = planet::heightAboveWaterM(S);
			if (AboveWater < 1.2 || S.underWater())
			{
				continue;
			}
			// Keep open-pit excavations strictly above sea level all the way to the pit floor!
			if (PitDepthM > 0.0 && S.heightM < PitDepthM + 18.0)
			{
				continue;
			}
			const double Slope = Terrain.slopeDegAt(Cand, bAlpineCloudRidge ? 45.0 : 35.0);
			const planet::BiomeSample B = Terrain.biomeAt(Cand, S.heightM, Slope, S.mountain);

			double Score = 0.0;
			if (BiomeTarget == TEXT("coast"))
			{
				if (S.heightM < 1.0 || S.heightM > 28.0 || S.landness > 0.65)
				{
					continue;
				}
				Score = FMath::Abs(S.heightM - 8.0) * 1.5 + Slope * 1.8 + FMath::Max(0.0, S.landness - 0.50) * 120.0;
			}
			else if (BiomeTarget == TEXT("forest_valley"))
			{
				if (S.heightM < 25.0 || S.heightM > 165.0 || S.riverDistanceM < 220.0)
				{
					continue;
				}
				Score = FMath::Abs(S.heightM - 80.0) * 0.25 + Slope * 2.2 + (1.0 - B.woodland) * 45.0;
			}
			else if (BiomeTarget == TEXT("meadow"))
			{
				if (S.heightM < 15.0 || S.heightM > 110.0 || S.riverDistanceM < 220.0)
				{
					continue;
				}
				Score = FMath::Abs(S.heightM - 50.0) * 0.30 + Slope * 3.0 + (1.0 - B.meadow) * 40.0 + S.mountain * 60.0;
			}
			else if (BiomeTarget == TEXT("highland_ridge"))
			{
				if (S.heightM < 140.0 || S.heightM > 460.0)
				{
					continue;
				}
				Score = FMath::Abs(S.heightM - 260.0) * 0.15 + FMath::Abs(Slope - 10.0) * 1.6 + (1.0 - B.highlandRock) * 30.0;
			}
			else if (BiomeTarget == TEXT("river_gorge"))
			{
				if (S.heightM < 18.0 || S.heightM > 280.0 || S.riverDistanceM < 120.0 || S.riverDistanceM > 1600.0)
				{
					continue;
				}
				Score = FMath::Abs(S.riverDistanceM - 320.0) * 0.08 + Slope * 1.4;
			}
			else if (BiomeTarget == TEXT("fjord_cliff"))
			{
				if (S.heightM < 10.0 || S.heightM > 150.0 || S.landness > 0.68)
				{
					continue;
				}
				Score = FMath::Abs(S.heightM - 45.0) * 0.4 + (1.0 - B.coastalCliff) * 35.0 + FMath::Max(0.0, Slope - 18.0) * 2.0;
			}
			else if (bAlpineCloudRidge)
			{
				// Real Arden Lidar alpine peak right inside/above the 2,530..4,230 m volumetric cloud deck!
				if (S.heightM < 2480.0 || S.heightM > 3250.0 || Slope < 18.0 || Slope > 34.0
					|| S.mountain < 0.45 || B.highlandRock < 0.55)
				{
					continue;
				}
				planet::Vec3d CandUphill;
				double CandDownDrop80M = 0.0;
				ComputeDownhillAlpineSiteNorth(Terrain, Cand, CandUphill, CandDownDrop80M);
				if (CandDownDrop80M < 8.0)
				{
					continue;
				}
				const double HUp160 = Terrain.heightAt(planet::normalized(Cand + CandUphill * (160.0 / FMath::Max(Radius, 1.0))));
				const double UpGain160M = HUp160 - S.heightM;
				if (UpGain160M < 18.0)
				{
					continue;
				}
				Score = FMath::Abs(S.heightM - 2780.0) * 0.22
					+ FMath::Abs(Slope - 25.0) * 3.0
					+ FMath::Abs(UpGain160M - 52.0) * 0.65
					+ (1.0 - S.mountain) * 60.0
					+ (1.0 - B.highlandRock) * 45.0;
			}
			else
			{
				if (S.heightM < 10.0 || S.heightM > 220.0)
				{
					continue;
				}
				Score = Slope * 2.0;
			}

			if (Score < BestScore)
			{
				BestScore = Score;
				BestDir = Cand;
			}
		}

		// Relaxed fallback if a rare biome wasn't matched within tight constraints.
		if (BestScore >= TNumericLimits<double>::Max() * 0.5 && bAlpineCloudRidge)
		{
			for (int32 Try = 0; Try < 2400; ++Try)
			{
				State = planet::mix64(State);
				const double Z = (planet::hashToUnit(State) * 2.0 - 1.0) * 0.85;
				State = planet::mix64(State);
				const double Lon = planet::hashToUnit(State) * UE_TWO_PI;
				const double Rxy = FMath::Sqrt(FMath::Max(1.0 - Z * Z, 0.0));
				const planet::Vec3d Cand = planet::normalized(planet::Vec3d(Rxy * FMath::Cos(Lon), Rxy * FMath::Sin(Lon), Z));
				bool bTooClose = false;
				for (const planet::Vec3d& Other : TakenDirs)
				{
					if (planet::length(Cand - Other) * Radius < MinSepM)
					{
						bTooClose = true;
						break;
					}
				}
				if (bTooClose)
				{
					continue;
				}
				const planet::TerrainSample S = Terrain.sampleAt(Cand);
				if (S.underWater() || S.heightM < 2000.0)
				{
					continue;
				}
				const double Slope = Terrain.slopeDegAt(Cand, 45.0);
				if (Slope < 12.0 || Slope > 40.0)
				{
					continue;
				}
				const double Score = FMath::Abs(S.heightM - 2750.0) * 0.35 + FMath::Abs(Slope - 24.0) * 3.0;
				if (Score < BestScore)
				{
					BestScore = Score;
					BestDir = Cand;
				}
			}
		}

		if (BestScore >= TNumericLimits<double>::Max() * 0.5)
		{
			for (int32 Try = 0; Try < 200; ++Try)
			{
				State = planet::mix64(State);
				const double Z = (planet::hashToUnit(State) * 2.0 - 1.0) * 0.65;
				State = planet::mix64(State);
				const double Lon = planet::hashToUnit(State) * UE_TWO_PI;
				const double Rxy = FMath::Sqrt(FMath::Max(1.0 - Z * Z, 0.0));
				const planet::Vec3d Cand = planet::normalized(planet::Vec3d(Rxy * FMath::Cos(Lon), Rxy * FMath::Sin(Lon), Z));
				bool bTooClose = false;
				for (const planet::Vec3d& Other : TakenDirs)
				{
					if (planet::length(Cand - Other) * Radius < MinSepM)
					{
						bTooClose = true;
						break;
					}
				}
				if (bTooClose)
				{
					continue;
				}
				const planet::TerrainSample S = Terrain.sampleAt(Cand);
				if (planet::heightAboveWaterM(S) >= 3.0 && !S.underWater()
					&& (PitDepthM <= 0.0 || S.heightM >= PitDepthM + 18.0))
				{
					const double Slope = Terrain.slopeDegAt(Cand, 35.0);
					if (Slope < BestScore)
					{
						BestScore = Slope;
						BestDir = Cand;
					}
				}
			}
		}

		if (BestScore >= TNumericLimits<double>::Max() * 0.5)
		{
			continue;
		}
		if (!bKept) { SpaceFoundPlaces::Note(Key, Terrain, BestDir); }

		double Elev = 0.0;
		if (bAlpineCloudRidge)
		{
			planet::Vec3d UphillDir;
			double DownDrop80M = 0.0;
			const double PreSlopeDeg = Terrain.slopeDegAt(BestDir, 45.0);
			const planet::Vec3d SiteNorth = ComputeDownhillAlpineSiteNorth(Terrain, BestDir, UphillDir, DownDrop80M);
			TArray<planet::TerrainModel::SitePadPatch> Patches;
			double OuterBoundR = FlatR;
			BuildAlpineCloudMicroGradePatches(AssetId, Patches, OuterBoundR);
			Elev = Planet->AddMicroGradedSite(BestDir, SiteNorth, OuterBoundR, Patches);
			GCustomSiteNorthByAssetId.Add(AssetId, SiteNorth);
			UE_LOG(LogSpaceGame, Display,
				TEXT("[arden-manifest] alpine_cloud_ridge '%s' (%s) at alt=%.1fm slope=%.1fdeg drop80m=%.1fm patches=%d outerR=%.1fm"),
				*Title, *AssetId, Elev, PreSlopeDeg, DownDrop80M, Patches.Num(), OuterBoundR);
		}
		else
		{
			Elev = Planet->AddSite(BestDir, FlatR, BlendR, PitOuterHalfM, PitInnerHalfM, PitDepthM);
		}
		TakenDirs.Add(BestDir);

		FSpacePlace NewPlace;
		NewPlace.Name = Title.ToUpper();
		NewPlace.What = Subtitle;
		NewPlace.Kind = FSpacePlace::EKind::Outpost;
		NewPlace.CentreM = BestDir * (Radius + Elev);
		NewPlace.RadiusM = FlatR;
		NewPlace.Parent = FSpaceSystem::Home;
		NewPlace.Ground = -1; // home planet Arden
		NewPlace.Colour = MapCol;
		NewPlace.bServices = true;
		const int32 PlaceIdx = System.AddPlace(NewPlace);

		FArdenStreamedSite Entry;
		Entry.AssetId = AssetId;
		Entry.Title = Title;
		Entry.BiomeTarget = BiomeTarget;
		Entry.PlaceIndex = PlaceIdx;
		Entry.GroundDir = BestDir;
		Entry.HeightM = Elev;
		Entry.FlatRadiusM = FlatR;
		Entry.BlendRadiusM = BlendR;
		Entry.PeopleSeed = BasePeopleSeed;
		Entry.StreamSpawnCm = SpawnKm * 100000.0;
		Entry.StreamDespawnCm = FMath::Max(DespawnKm, SpawnKm + 2.0) * 100000.0;
		ArdenManifestSites.Add(MoveTemp(Entry));
		BasePeopleSeed += 137u;
		++LoadedCount;
	}

	UE_LOG(LogSpaceGame, Display, TEXT("[arden-manifest] registered %d Arden sites on terrain & nav map (spawn %.0f km / despawn %.0f km)"),
		LoadedCount, DefaultSpawnKm, DefaultDespawnKm);

	// LoadKharisWorldManifest: stream all 15 Kharis desert outposts (Content/Places/kharis_world_manifest.json)
	// onto Planet Kharis with >= 5 km separation from Mos Karran V4 and from each other.
	auto LoadKharisWorldManifest = [&]()
	{
		APlanetActor* KharisPlanet = LandableWorlds.FindRef(FSpaceSystem::Kharis);
		if (!KharisPlanet)
		{
			return;
		}
		const FString KharisManifestPath = FPaths::ProjectContentDir() / TEXT("Places/kharis_world_manifest.json");
		FString KharisJsonText;
		TSharedPtr<FJsonObject> KharisRootObj;
		if (!FPaths::FileExists(KharisManifestPath)
			|| !FFileHelper::LoadFileToString(KharisJsonText, *KharisManifestPath)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(KharisJsonText), KharisRootObj)
			|| !KharisRootObj.IsValid())
		{
			return;
		}
		const TArray<TSharedPtr<FJsonValue>>* KharisSitesArr = nullptr;
		if (!KharisRootObj->TryGetArrayField(TEXT("sites"), KharisSitesArr) || KharisSitesArr->IsEmpty())
		{
			return;
		}

		const planet::TerrainModel& KharisTerrain = KharisPlanet->Terrain();
		const double KharisRadius = KharisTerrain.radiusM();
		double KharisSpawnKm = 14.0;
		double KharisDespawnKm = 18.0;
		double KharisMinSepKm = 5.0;
		KharisRootObj->TryGetNumberField(TEXT("stream_spawn_km"), KharisSpawnKm);
		KharisRootObj->TryGetNumberField(TEXT("stream_despawn_km"), KharisDespawnKm);
		KharisRootObj->TryGetNumberField(TEXT("min_separation_km"), KharisMinSepKm);
		const double KharisMinSepM = KharisMinSepKm * 1000.0;

		// Seed KharisTakenDirs with Mos Karran V4 (and any other already-placed Kharis settlement).
		TArray<planet::Vec3d> KharisTakenDirs;
		for (int32 PIdx = 0; PIdx < System.Num(); ++PIdx)
		{
			const FSpacePlace& Existing = System.Place(PIdx);
			if (Existing.bExists && Existing.Ground == FSpaceSystem::Kharis)
			{
				const planet::Vec3d RelM = KharisPlanet->ToPlanetM(PlanetUnreal::Position(Existing.CentreM));
				if (planet::length(RelM) > 1.0)
				{
					KharisTakenDirs.Add(planet::normalized(RelM));
				}
			}
		}

		int32 KharisLoaded = 0;
		for (int32 KIdx = 0; KIdx < KharisSitesArr->Num(); ++KIdx)
		{
			if (System.Num() >= 94)
			{
				UE_LOG(LogSpaceGame, Warning, TEXT("[kharis-manifest] reached local System.Places cap (%d); remaining sites skipped"), System.Num());
				break;
			}
			const TSharedPtr<FJsonObject> KObj = (*KharisSitesArr)[KIdx]->AsObject();
			if (!KObj.IsValid())
			{
				continue;
			}
			FString KAssetId, KTitle, KSubtitle, KBiomeTarget, KArchetype;
			if (!KObj->TryGetStringField(TEXT("id"), KAssetId) || KAssetId.IsEmpty() || !ASpaceSite::Exists(KAssetId))
			{
				continue;
			}
			KObj->TryGetStringField(TEXT("title"), KTitle);
			if (KTitle.IsEmpty())
			{
				KTitle = KAssetId;
			}
			KObj->TryGetStringField(TEXT("subtitle"), KSubtitle);
			if (KSubtitle.IsEmpty())
			{
				KSubtitle = TEXT("a desert outpost on Kharis");
			}
			KObj->TryGetStringField(TEXT("biome_target"), KBiomeTarget);
			if (KBiomeTarget.IsEmpty())
			{
				KBiomeTarget = TEXT("dune_basin");
			}
			KObj->TryGetStringField(TEXT("archetype"), KArchetype);

			double KPitOuterHalfM = 0.0;
			double KPitInnerHalfM = 0.0;
			double KPitDepthM = 0.0;
			if (KArchetype.Contains(TEXT("abyssal_quarry")) || KArchetype.Contains(TEXT("large_open_pit")))
			{
				KPitOuterHalfM = 146.0;
				KPitInnerHalfM = 42.0;
				KPitDepthM = 150.0;
			}

			double KFlatR = 90.0;
			double KBlendR = 60.0;
			double KSeedNum = static_cast<double>(6401 + KIdx);
			double KSpawnKm = KharisSpawnKm;
			double KDespawnKm = KharisDespawnKm;
			KObj->TryGetNumberField(TEXT("flat_radius_m"), KFlatR);
			KObj->TryGetNumberField(TEXT("blend_radius_m"), KBlendR);
			KObj->TryGetNumberField(TEXT("seed"), KSeedNum);
			KObj->TryGetNumberField(TEXT("stream_spawn_km"), KSpawnKm);
			KObj->TryGetNumberField(TEXT("stream_despawn_km"), KDespawnKm);

			double KElevMin = 15.0;
			double KElevMax = 320.0;
			const TArray<TSharedPtr<FJsonValue>>* ElevArr = nullptr;
			if (KObj->TryGetArrayField(TEXT("elevation_range_m"), ElevArr) && ElevArr->Num() >= 2)
			{
				KElevMin = (*ElevArr)[0]->AsNumber();
				KElevMax = (*ElevArr)[1]->AsNumber();
			}

			FLinearColor KMapCol(0.94f, 0.72f, 0.42f);
			const TArray<TSharedPtr<FJsonValue>>* KColArr = nullptr;
			if (KObj->TryGetArrayField(TEXT("map_color"), KColArr) && KColArr->Num() >= 3)
			{
				KMapCol = FLinearColor(
					static_cast<float>((*KColArr)[0]->AsNumber()),
					static_cast<float>((*KColArr)[1]->AsNumber()),
					static_cast<float>((*KColArr)[2]->AsNumber()));
			}

			uint64 KState = 0x4B4841524953ull ^ static_cast<uint64>(KharisTerrain.params().seed)
				^ (static_cast<uint64>(static_cast<uint32>(KSeedNum)) * 0x9E3779B97F4A7C15ull)
				^ (static_cast<uint64>(KIdx + 1) * 0xBF58476D1CE4E5B9ull);

			planet::Vec3d KBestDir(1.0, 0.0, 0.0);
			double KBestScore = TNumericLimits<double>::Max();

			const FString KKey = TEXT("kharis/") + KAssetId;
			const bool bKept = SpaceFoundPlaces::Find(KKey, KharisTerrain, KBestDir);
			if (bKept) { KBestScore = 0.0; }
			for (int32 Try = bKept ? 420 : 0; Try < 420; ++Try)
			{
				KState = planet::mix64(KState);
				const double Z = (planet::hashToUnit(KState) * 2.0 - 1.0) * 0.72;
				KState = planet::mix64(KState);
				const double Lon = planet::hashToUnit(KState) * UE_TWO_PI;
				const double Rxy = FMath::Sqrt(FMath::Max(1.0 - Z * Z, 0.0));
				const planet::Vec3d Cand = planet::normalized(planet::Vec3d(Rxy * FMath::Cos(Lon), Rxy * FMath::Sin(Lon), Z));

				bool bTooClose = false;
				for (const planet::Vec3d& Other : KharisTakenDirs)
				{
					if (planet::length(Cand - Other) * KharisRadius < KharisMinSepM)
					{
						bTooClose = true;
						break;
					}
				}
				if (bTooClose)
				{
					continue;
				}

				const planet::TerrainSample S = KharisTerrain.sampleAt(Cand);
				if (KPitDepthM > 0.0 && S.heightM < KPitDepthM + 18.0)
				{
					continue;
				}
				if (S.heightM < KElevMin || S.heightM > KElevMax)
				{
					continue;
				}
				const double Slope = KharisTerrain.slopeDegAt(Cand, 35.0);
				const double MidElev = 0.5 * (KElevMin + KElevMax);
				double KScore = FMath::Abs(S.heightM - MidElev) * 0.18 + Slope * 2.0;
				if (KBiomeTarget == TEXT("red_rock_ridge") || KBiomeTarget == TEXT("mesa_plateau"))
				{
					KScore = FMath::Abs(S.heightM - MidElev) * 0.15 + FMath::Abs(Slope - 8.0) * 1.4;
				}
				else if (KBiomeTarget == TEXT("salt_flat") || KBiomeTarget == TEXT("dune_basin"))
				{
					KScore = FMath::Abs(S.heightM - MidElev) * 0.22 + Slope * 3.0 + S.mountain * 40.0;
				}
				if (KScore < KBestScore)
				{
					KBestScore = KScore;
					KBestDir = Cand;
				}
			}

			// Relaxed desert fallback guaranteeing every Kharis outpost spawns cleanly above min_separation_km.
			if (KBestScore >= TNumericLimits<double>::Max() * 0.5)
			{
				for (int32 Try = 0; Try < 240; ++Try)
				{
					KState = planet::mix64(KState);
					const double Z = (planet::hashToUnit(KState) * 2.0 - 1.0) * 0.72;
					KState = planet::mix64(KState);
					const double Lon = planet::hashToUnit(KState) * UE_TWO_PI;
					const double Rxy = FMath::Sqrt(FMath::Max(1.0 - Z * Z, 0.0));
					const planet::Vec3d Cand = planet::normalized(planet::Vec3d(Rxy * FMath::Cos(Lon), Rxy * FMath::Sin(Lon), Z));
					bool bTooClose = false;
					for (const planet::Vec3d& Other : KharisTakenDirs)
					{
						if (planet::length(Cand - Other) * KharisRadius < KharisMinSepM)
						{
							bTooClose = true;
							break;
						}
					}
					if (bTooClose)
					{
						continue;
					}
					const planet::TerrainSample S = KharisTerrain.sampleAt(Cand);
					if (KPitDepthM > 0.0 && S.heightM < KPitDepthM + 18.0)
					{
						continue;
					}
					const double Slope = KharisTerrain.slopeDegAt(Cand, 35.0);
					if (Slope < KBestScore)
					{
						KBestScore = Slope;
						KBestDir = Cand;
					}
				}
			}

			if (KBestScore >= TNumericLimits<double>::Max() * 0.5)
			{
				continue;
			}

			if (!bKept) { SpaceFoundPlaces::Note(KKey, KharisTerrain, KBestDir); }
			const double KElev = KharisPlanet->AddSite(KBestDir, KFlatR, KBlendR, KPitOuterHalfM, KPitInnerHalfM, KPitDepthM);
			KharisTakenDirs.Add(KBestDir);

			FSpacePlace KPlace;
			KPlace.Name = KTitle.ToUpper();
			KPlace.What = KSubtitle;
			KPlace.Kind = FSpacePlace::EKind::Outpost;
			KPlace.CentreM = PlanetUnreal::ToPlanetPosition(KharisPlanet->FromPlanetM(KBestDir * (KharisRadius + KElev)));
			KPlace.RadiusM = KFlatR;
			KPlace.Parent = FSpaceSystem::Kharis;
			KPlace.Ground = FSpaceSystem::Kharis;
			KPlace.Colour = KMapCol;
			KPlace.bServices = true;
			const int32 KPlaceIdx = System.AddPlace(KPlace);

			FArdenStreamedSite KEntry;
			KEntry.AssetId = KAssetId;
			KEntry.Title = KTitle;
			KEntry.BiomeTarget = KBiomeTarget;
			KEntry.PlaceIndex = KPlaceIdx;
			KEntry.GroundDir = KBestDir;
			KEntry.HeightM = KElev;
			KEntry.FlatRadiusM = KFlatR;
			KEntry.BlendRadiusM = KBlendR;
			KEntry.PeopleSeed = BasePeopleSeed;
			KEntry.StreamSpawnCm = KSpawnKm * 100000.0;
			KEntry.StreamDespawnCm = FMath::Max(KDespawnKm, KSpawnKm + 2.0) * 100000.0;
			ArdenManifestSites.Add(MoveTemp(KEntry));
			BasePeopleSeed += 137u;
			++KharisLoaded;
		}

		UE_LOG(LogSpaceGame, Display, TEXT("[kharis-manifest] registered %d Kharis desert sites on terrain & nav map (min_sep %.1f km, spawn %.0f km / despawn %.0f km)"),
			KharisLoaded, KharisMinSepKm, KharisSpawnKm, KharisDespawnKm);
	};
	LoadKharisWorldManifest();
}

void ASpaceGameMode::StreamArdenSites(const FVector& PlayerPosCm)
{
	if (!Planet || ArdenManifestSites.IsEmpty())
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// While travelling in another star system, despawn all Helion planetary surface actors cleanly.
	if (!IsHomeSystem())
	{
		for (FArdenStreamedSite& Entry : ArdenManifestSites)
		{
			if (Entry.Actor.IsValid())
			{
				ArdenStreamedActors.Remove(Entry.Actor.Get());
				Entry.Actor->Destroy();
				Entry.Actor.Reset();
			}
		}
		return;
	}

	TSet<int32> ActiveTargets;
	if (Ship && Ship->HasDestination())
	{
		ActiveTargets.Add(Ship->Destination());
	}
	for (const FSpaceJob* Job : Economy.Taken())
	{
		if (Job)
		{
			ActiveTargets.Add(Job->From);
			ActiveTargets.Add(Job->To);
		}
	}

	const int32 Docked = (Ship && Ship->IsLanded()) ? DockedPlace() : -1;

	for (FArdenStreamedSite& Entry : ArdenManifestSites)
	{
		const int32 GroundIdx = (Entry.PlaceIndex >= 0 && Entry.PlaceIndex < System.Num())
			? System.Place(Entry.PlaceIndex).Ground
			: -1;
		APlanetActor* HostPlanet = (GroundIdx >= 0) ? LandableWorlds.FindRef(GroundIdx).Get() : Planet.Get();
		if (!HostPlanet)
		{
			continue;
		}
		const double HostRadius = HostPlanet->Terrain().radiusM();
		const FVector SitePosCm = (GroundIdx >= 0)
			? HostPlanet->FromPlanetM(Entry.GroundDir * (HostRadius + Entry.HeightM))
			: PlanetUnreal::Position(Entry.GroundDir * (HostRadius + Entry.HeightM));
		const double DistCm = FVector::Dist(PlayerPosCm, SitePosCm);
		const bool bKeepForMission = ActiveTargets.Contains(Entry.PlaceIndex) || Docked == Entry.PlaceIndex;

		if (!Entry.Actor.IsValid())
		{
			const bool bWantSpawn = DistCm <= Entry.StreamSpawnCm
				|| (bKeepForMission && DistCm <= Entry.StreamDespawnCm * 2.0);
			if (!bWantSpawn)
			{
				continue;
			}
			const planet::Vec3d Pole = FMath::Abs(Entry.GroundDir.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
			planet::Vec3d North = planet::cross(Entry.GroundDir, planet::normalized(planet::cross(Pole, Entry.GroundDir)));
			if (const planet::Vec3d* CustomNorth = GCustomSiteNorthByAssetId.Find(Entry.AssetId))
			{
				North = *CustomNorth;
			}
			ASpaceSite* Spawned = World->SpawnActor<ASpaceSite>(
				SitePosCm,
				FRotationMatrix::MakeFromZX(PlanetUnreal::Direction(Entry.GroundDir), PlanetUnreal::Direction(North)).Rotator());
			if (Spawned && Spawned->Build(Entry.AssetId, Entry.PlaceIndex, Entry.Title.ToUpper()))
			{
				if (Entry.BiomeTarget == TEXT("alpine_cloud_ridge"))
				{
					Spawned->BindToPlanet(HostPlanet);
				}
				else
				{
					Spawned->RegisterPlanetClearings(HostPlanet);
				}
				Entry.Actor = Spawned;
				ArdenStreamedActors.Add(Spawned);
				if (bArdenPlacesPopulated)
				{
					Spawned->Populate(Entry.PeopleSeed, &Factions);
				}
				if (Ship && !Entry.bPadsRegistered)
				{
					for (const ASpaceShip::FPad& Pad : Spawned->Pads())
					{
						Ship->AddPad(Pad);
					}
					Entry.bPadsRegistered = true;
				}
				UE_LOG(LogSpaceGame, Display, TEXT("[world-stream] spawned %s (%s) at %.1f km"), *Entry.Title, *Entry.AssetId, DistCm / 100000.0);
			}
			else if (Spawned)
			{
				Spawned->Destroy();
			}
		}
		else if (!bKeepForMission && DistCm >= Entry.StreamDespawnCm)
		{
			ASpaceSite* OldSite = Entry.Actor.Get();
			ArdenStreamedActors.Remove(OldSite);
			OldSite->Destroy();
			Entry.Actor.Reset();
			UE_LOG(LogSpaceGame, Display, TEXT("[world-stream] despawned %s at %.1f km"), *Entry.Title, DistCm / 100000.0);
		}
	}
}

void ASpaceGameMode::UpdateSiteVisibility(const FVector& ViewerCm, const bool bForceAll)
{
	// Dedicated showcases manage site visibility explicitly; don't fight them.
	if (bV6FleetShowcase)
	{
		return;
	}
	// Only manage Helion sites while in the home star system.
	if (StarHere() != Sim.HomeStar())
	{
		return;
	}
	// A Skylark passenger can be several hundred kilometres away from a
	// parked ship. The ship still samples its real deck while unoccupied.
	// Retain the supporting port's collision without its visuals or crowd.
	const bool bPassengerLine=StarlingRoute && StarlingRoute->InService();
	int32 Berth=INDEX_NONE;
	if (bPassengerLine && IsValid(Ship) && !Ship->HasPilot() && Ship->IsLanded())
	{
		const auto* Pad=Ship->PadInReach();
		if (Pad && FVector::DistSquared(Ship->GetActorLocation(),Pad->CentreCm)<FMath::Square(80.*Pad->SizeM))
		{
			Berth=Pad->Place;
		}
	}
	// The two ends of a live shuttle line own persistent, static support.
	// Toggling collision on a city HISM walks every instance's physics
	// filter and queues the changes on Chaos. Avoid doing this in the
	// middle of descent or ascent. Visibility and crowds stream as usual.
	static const bool bCyclePorts=FParse::Param(FCommandLine::Get(),TEXT("CyclePortCollision"));
	const bool bLineCollision=bPassengerLine && !bCyclePorts;
	auto SyncOne = [&ViewerCm, bForceAll, bPassengerLine, Berth](ASpaceSite* Site, const double ShowKm, const double HideKm,
		bool bHoldStop=false)
	{
		if (!IsValid(Site))
		{
			return;
		}
		const double DistKm = FVector::Dist(ViewerCm, Site->GetActorLocation()) / 100000.0;
		const bool bCurrentlyShown = !Site->IsHidden();
		bool bWantShown = bCurrentlyShown;
		if (bForceAll)
		{
			bWantShown = DistKm <= ShowKm;
		}
		else if (bCurrentlyShown && DistKm >= HideKm)
		{
			bWantShown = false;
		}
		else if (!bCurrentlyShown && DistKm <= ShowKm)
		{
			bWantShown = true;
		}
		const bool bSupportsShip=bHoldStop || (bPassengerLine && Berth!=INDEX_NONE && Site->PlaceIndex()==Berth);
		if (bForceAll || bWantShown != bCurrentlyShown)
		{
			Site->SetShown(bWantShown,bSupportsShip);
		}
		else if (!bWantShown && bPassengerLine && Site->GetActorEnableCollision()!=bSupportsShip)
		{
			Site->SetActorEnableCollision(bSupportsShip);
		}
	};

	// Planetary hubs: visible within 25 km (hysteresis hide at 28 km).
	SyncOne(Outpost.Get(), 25.0, 28.0);
	SyncOne(City.Get(), 25.0, 28.0, bLineCollision);
	SyncOne(Base.Get(), 25.0, 28.0);
	SyncOne(Claim.Get(), 25.0, 28.0);
	for (const TObjectPtr<ASpaceSite>& Extra : HelionExtraSites)
	{
		SyncOne(Extra.Get(), 25.0, 28.0);
	}
	// Orbital megastations: visible within 60 km (hysteresis hide at 66 km).
	SyncOne(Station.Get(), 60.0, 66.0, bLineCollision);
	SyncOne(Anchorage.Get(), 60.0, 66.0);
}

TArray<APlanetActor*> ASpaceGameMode::OtherWorlds() const
{
	TArray<APlanetActor*> Out;
	for (const TPair<int32, TObjectPtr<APlanetActor>>& Pair : LandableWorlds)
	{
		if (Pair.Value)
		{
			Out.Add(Pair.Value.Get());
		}
	}
	return Out;
}

APlanetActor* ASpaceGameMode::BodyAt(const FVector& WorldCm) const
{
	// (A world's hold reaches three of its own radii from its middle.)
	for (APlanetActor* Each : OtherWorlds())
	{
		if (FVector::Dist(WorldCm, Each->GetActorLocation()) < Each->Terrain().radiusM() * 300.0)
		{
			return Each;
		}
	}
	return Planet;
}

ASpaceSite* ASpaceGameMode::SiteOf(const int32 Place) const
{
	if (Place == FSpaceSystem::Outpost) { return Outpost.Get(); }
	if (Place == FSpaceSystem::Station) { return Station.Get(); }
	if (Place == FSpaceSystem::Anchorage) { return Anchorage.Get(); }
	if (Place == FSpaceSystem::Meridian) { return City.Get(); }
	if (Place == FSpaceSystem::Tycho) { return Base.Get(); }
	if (Place == FSpaceSystem::Kiln) { return Claim.Get(); }
	for (const TObjectPtr<ASpaceSite>& Extra : HelionExtraSites)
	{
		if (Extra && Extra->PlaceIndex() == Place) { return Extra.Get(); }
	}
	for (const TObjectPtr<ASpaceSite>& Streamed : ArdenStreamedActors)
	{
		if (Streamed && Streamed->PlaceIndex() == Place) { return Streamed.Get(); }
	}
	for (const TObjectPtr<ASpaceSite>& Away : ElsewhereSites)
	{
		if (Away && Away->PlaceIndex() == Place) { return Away.Get(); }
	}
	return nullptr;
}

ASpaceSite* ASpaceGameMode::SiteNear(const FVector& WorldCm, const double ReachCm) const
{
	ASpaceSite* Best = nullptr;
	double BestSq = FMath::Square(ReachCm);
	TArray<ASpaceSite*> Candidates = {Outpost.Get(), Station.Get(), Anchorage.Get(), City.Get(), Base.Get(), Claim.Get()};
	for (const TObjectPtr<ASpaceSite>& Extra : HelionExtraSites)
	{
		if (Extra) { Candidates.Add(Extra.Get()); }
	}
	for (const TObjectPtr<ASpaceSite>& Streamed : ArdenStreamedActors)
	{
		if (Streamed) { Candidates.Add(Streamed.Get()); }
	}
	for (const TObjectPtr<ASpaceSite>& Away : ElsewhereSites)
	{
		if (Away) { Candidates.Add(Away.Get()); }
	}
	for (ASpaceSite* Each : Candidates)
	{
		const int32 Node = Each ? Each->NearestNode(WorldCm) : -1;
		if (Node >= 0 && FVector::DistSquared(Each->NavNodes()[Node], WorldCm) < BestSq)
		{
			BestSq = FVector::DistSquared(Each->NavNodes()[Node], WorldCm);
			Best = Each;
		}
	}
	return Best;
}

ASpaceSite* ASpaceGameMode::FindElevatorSiteNear(const FVector& WorldCm) const
{
	TArray<ASpaceSite*> Candidates = {Outpost.Get(), Station.Get(), Anchorage.Get(), City.Get(), Base.Get(), Claim.Get()};
	for (const TObjectPtr<ASpaceSite>& Extra : HelionExtraSites)
	{
		if (Extra) { Candidates.Add(Extra.Get()); }
	}
	for (const TObjectPtr<ASpaceSite>& Streamed : ArdenStreamedActors)
	{
		if (Streamed) { Candidates.Add(Streamed.Get()); }
	}
	for (const TObjectPtr<ASpaceSite>& Away : ElsewhereSites)
	{
		if (Away) { Candidates.Add(Away.Get()); }
	}
	int32 ElevIdx = INDEX_NONE;
	int32 NextStopIdx = INDEX_NONE;
	FString Prompt;
	for (ASpaceSite* Each : Candidates)
	{
		if (IsValid(Each) && !Each->IsHidden() && !Each->Elevators().IsEmpty()
			&& Each->FindNearbyElevator(WorldCm, ElevIdx, NextStopIdx, Prompt))
		{
			return Each;
		}
	}
	return nullptr;
}

bool ASpaceGameMode::StartAtOutpost()
{
	return StartAt(Outpost, true);
}

ASpaceSite* ASpaceGameMode::RequestedPort() const
{
	// New campaigns can start beside the Wyvern at either capital. A
	// loaded campaign always uses its last berth and original ship.
	FString Port;
	if (!FParse::Value(FCommandLine::Get(), TEXT("StartPort="), Port)) { return nullptr; }
	if (Port.Equals(TEXT("Meridian"), ESearchCase::IgnoreCase)) { return City.Get(); }
	if (Port.Equals(TEXT("Highport"), ESearchCase::IgnoreCase) && StarlingRoute && StarlingRoute->InService())
	{
		return Station.Get();
	}
	if (Port.Equals(TEXT("MosKarris"), ESearchCase::IgnoreCase) ||
		Port.Equals(TEXT("MosKarran"), ESearchCase::IgnoreCase))
	{
		for (ASpaceSite* Site : HelionExtraSites)
		{
			if (IsValid(Site) && Site->SiteName().StartsWith(TEXT("mos_karran"))) { return Site; }
		}
	}
	UE_LOG(LogSpaceGame, Warning, TEXT("[arrival] Unknown or unavailable port %s. Using Valehaven."), *Port);
	return nullptr;
}

bool ASpaceGameMode::StartAt(ASpaceSite* Site, const bool bOnFoot)
{
	if (!Site || Site->Pads().IsEmpty())
	{
		return false;
	}
	const ASpaceShip::FPad& Pad = Site->Pads()[0];
	const planet::Vec3d North = planet::normalized(PlanetUnreal::ToPlanetPosition(Site->GetActorForwardVector() * 100.0));
	SpawnShip(OutpostDir, North);
	APlanetActor* Home = BodyAt(Pad.CentreCm);
	Ship->ParkOnPad(Home, Pad);
	SavedPlace = Pad.Place;
	LastDocked = Pad.Place;
	if (!bOnFoot || Site != Outpost)
	{
		// When berthed elsewhere the bike waits at the outpost.
		if (Outpost)
		{
			FVector BikeAt, BikeFacing;
			if (Outpost->PlayerSpot(TEXT("bike_parking"), BikeAt, BikeFacing))
			{
				Bike->Park(Planet, planet::normalized(PlanetUnreal::ToPlanetPosition(BikeAt)), planet::normalized(PlanetUnreal::ToPlanetPosition(BikeFacing * 100.0)));
			}
		}
		bPropsPlaced = true;
		StartWalking(OutpostDir, North);
		if (bOnFoot && Site != Outpost)
		{
			// Start on the actual pad deck. A trace from the sky can find a
			// gantry, and the terrain is far below the quay in both ports.
			Site->SetShown(true);
			Ship->SetRamp(true, true);
			const auto Spot = SpacePadArrival::Choose(*Site, *Ship, *Walker);
			if (Spot.Clear() && FParse::Param(FCommandLine::Get(), TEXT("QuarterArrival")))
			{
				FSpaceQuarterWalks::RecordArrival(*Site, Spot.Floor);
			}
			Home->PrimeTerrain(Home->ToPlanetM(Spot.Floor));
			Walker->SetFirstPerson(true);
			Walker->PlaceOnFloor(Home, Spot.Floor, Spot.Facing);
			UE_LOG(LogSpaceGame, Display, TEXT("[arrival] patch=%d deck=%d room=%d ramp=%d hull=%d walk=%d"),
				Spot.Index, Spot.bSupport, Spot.bRoom, Spot.bRamp, Spot.bHull, Spot.bWalk);
			ViewPlanetM = Walker->EyePositionM();
			UpdateSiteVisibility(PlanetUnreal::Position(ViewPlanetM), true);
			UE_LOG(LogSpaceGame, Display, TEXT("[arrival] On foot at %s on %s with %s"), *Pad.Name, *Site->SiteName(), *Ship->Class().Id);
			return true;
		}
		Walker->StandAt(Ship->FromShipM(Ship->StandBySeatM() + FVector(0.0, 0.0, 1.0)));
		Walker->bGroundFound = true;
		Ship->SeatPilot(Walker);
		return true;
	}
	// The bike where the outpost keeps a place for it, or cleanly beside the ship aft-starboard on the landing pad.
	FVector BikeAt = Ship->FromShipM(FVector(-13.8, 6.5, -1.5));
	FVector BikeFacing = Ship->GetActorForwardVector();
	Outpost->PlayerSpot(TEXT("bike_parking"), BikeAt, BikeFacing);
	Bike->Park(Planet, planet::normalized(PlanetUnreal::ToPlanetPosition(BikeAt)), planet::normalized(PlanetUnreal::ToPlanetPosition(BikeFacing * 100.0)));
	// Stand the player cleanly on the open landing pad off the starboard-aft quarter of the ship (clear of wings & ramp),
	// framing the full wyvern_v7, speeder bike, and reworked Tier-3 Valehaven town ahead.
	bPropsPlaced = true;
	const FVector PlayerStartCm = Ship->FromShipM(FVector(-14.5, 13.5, -1.5));
	Home->PrimeTerrain(Home->ToPlanetM(PlayerStartCm));
	const FVector PlayerLookCm = Ship->FromShipM(FVector(12.0, 2.0, 1.0));
	const FVector PlayerFwdCm = (PlayerLookCm - PlayerStartCm).GetSafeNormal();
	StartWalking(planet::normalized(PlanetUnreal::ToPlanetPosition(PlayerStartCm)),
		planet::normalized(PlanetUnreal::ToPlanetPosition(PlayerFwdCm * 100.0)));
	UpdateSiteVisibility(PlanetUnreal::Position(ViewPlanetM), true);
	return true;
}

void ASpaceGameMode::TickPlacesTest(const float DeltaSeconds)
{
	if (!Walker || (!Ship->HasPilot() && PlacesPhase == 0 && !StandingReady(DeltaSeconds, TEXT("places"))))
	{
		return;
	}
	PlacesClock += DeltaSeconds;
	const double T = PlacesClock;
	APlayerController* Player = GetWorld()->GetFirstPlayerController();
	const auto Next = [this]()
	{
		++PlacesPhase;
		PlacesClock = 0.0;
		PlacesLogAt = 0.0;
		PlacesPictures = 0;
	};
	const auto Check = [this](const bool bOk, const FString& What)
	{
		PlacesFailures += bOk ? 0 : 1;
		UE_LOG(LogSpaceGame, Display, TEXT("[places] %s: %s"), *What, bOk ? TEXT("ok") : TEXT("FAILED"));
	};
	const auto PictureAt = [this, T](const int32 Index, const double When, const TCHAR* Name)
	{
		if (PlacesPictures == Index && T >= When)
		{
			const FString File = ShotDir / FString::Printf(TEXT("places_%s.png"), Name);
			IFileManager::Get().Delete(*File, false, true, true);
			FScreenshotRequest::RequestScreenshot(File, true, false);
			++PlacesPictures;
		}
	};
	// The loose camera, somewhere about a place and looking at a point of it (both in the place's own metres).
	const auto LookFrom = [this, Player](const ASpaceSite* Site, const FVector& FromM, const FVector& AtM)
	{
		const FVector From = Site->ToWorld(FromM);
		Camera->SetActorLocationAndRotation(From, FRotationMatrix::MakeFromXZ(Site->ToWorld(AtM) - From, Site->GetActorUpVector()).Rotator());
		Camera->GetCameraComponent()->SetFieldOfView(70.f);
		Player->SetViewTarget(Camera);
	};
	ASpaceShip::FCommands Fly;
	ASpaceCharacter::FCommands Walk;

	if (PlacesPhase == 0)
	{
		// The outpost: from where the player starts, then from the air and from the street.
		PictureAt(0, 3.0, TEXT("1_start"));
		if (PlacesPictures == 1 && T > 3.6)
		{
			LookFrom(Outpost, FVector(-150.0, -110.0, 75.0), FVector(0.0, 0.0, 4.0));
		}
		PictureAt(1, 5.6, TEXT("2_outpost_air"));
		if (PlacesPictures == 2 && T > 6.2)
		{
			LookFrom(Outpost, FVector(120.0, 90.0, 40.0), FVector(0.0, 0.0, 3.0));
		}
		PictureAt(2, 8.2, TEXT("3_outpost_air"));
		if (PlacesPictures == 3 && T > 8.8 && T < 9.1)
		{
			// From the edge of the pad at head height, down the street.
			LookFrom(Outpost, FVector(-9.0, 1.5, 1.75), FVector(40.0, 0.0, 3.5));
		}
		PictureAt(3, 10.8, TEXT("3_street"));
		if (PlacesPictures == 4 && T > 11.4)
		{
			Check(Outpost->Folk().Num() > 0, FString::Printf(TEXT("%d people at the outpost"), Outpost->Folk().Num()));
			Player->SetViewTarget(Walker);
			Next();
		}
	}
	else if (PlacesPhase == 1 && !Outpost)
	{
		if (!Station)
		{
			Check(false, TEXT("there is a station to fly to"));
			PlacesPhase = 7;
			return;
		}
		Ship->SeatPilot(Walker);
		Ship->SetDestination(FSpaceSystem::Station);
		Next();
	}
	else if (PlacesPhase == 1)
	{
		// A word with whoever stands nearest the middle of the outpost.
		ASpaceNpc* Nearest = nullptr;
		for (AActor* Person : Outpost->Folk())
		{
			ASpaceNpc* Npc = Cast<ASpaceNpc>(Person);
			if (Npc && (!Nearest || FVector::Dist(Npc->GetActorLocation(), Outpost->GetActorLocation()) < FVector::Dist(Nearest->GetActorLocation(), Outpost->GetActorLocation())))
			{
				Nearest = Npc;
			}
		}
		if (Nearest && PlacesPictures == 0 && T > 0.2 && T < 0.4)
		{
			const FVector Front = Nearest->GetActorLocation() + Nearest->GetActorForwardVector() * 190.0;
			Walker->Place(Planet, planet::normalized(PlanetUnreal::ToPlanetPosition(Front)),
				planet::normalized(PlanetUnreal::ToPlanetPosition(-Nearest->GetActorForwardVector() * 100.0)));
			Walker->SetActorLocation(Front + Outpost->GetActorUpVector() * 20.0);
		}
		if (Nearest && T > 2.5 && Walker->HeardFresh() <= 0.0 && PlacesPictures == 0)
		{
			Nearest->Interact(*Walker);
		}
		PictureAt(0, 3.4, TEXT("4_talk"));
		if (T > 4.4)
		{
			Check(Nearest && Walker->HeardFresh() > 0.0, FString::Printf(TEXT("spoke with %s: \"%s\""), Nearest ? *Nearest->Name() : TEXT("nobody"), *Walker->HeardWords()));
			Ship->SeatPilot(Walker);
			Ship->SetDestination(FSpaceSystem::Station);
			Next();
		}
	}
	else if (PlacesPhase == 2)
	{
		// Up and away until there is room to jump, then the jump to the station.
		if (T < 4.0)
		{
			Fly.Up = 1.0;
		}
		else if (T < 7.5)
		{
			Fly.Up = 0.6;
			Fly.Forward = 0.5;
			Fly.PitchRad = 0.2 * DeltaSeconds;
		}
		else
		{
			Fly.Forward = 1.0;
			Fly.bBurn = true;
		}
		PictureAt(0, 5.0, TEXT("5_takeoff"));
		if (T >= PlacesLogAt)
		{
			PlacesLogAt += 5.0;
			UE_LOG(LogSpaceGame, Display, TEXT("[places] climbing: %.0f m up, %.0f m/s, drive %s"), Ship->AltitudeM(), Ship->SpeedMps(), *Ship->JumpBlocked());
		}
		if (T > 8.0 && (Ship->JumpBlocked().IsEmpty() || T > 120.0))
		{
			Check(Ship->JumpBlocked().IsEmpty(), FString::Printf(TEXT("clear to jump to %s (%s)"), *Ship->DestinationName(), *Ship->JumpBlocked()));
			Fly.bJump = true;
			Next();
		}
	}
	else if (PlacesPhase == 3)
	{
		// Out of hyperspace by the station; then the ship is told to land itself.
		PictureAt(0, 9.5, TEXT("6_station_arrival"));
		Fly.bAutoLand = T > 10.5 && !Ship->IsAutoLanding() && !Ship->IsLanded() && PlacesPictures == 1;
		if (T > 11.0 && T >= PlacesLogAt)
		{
			PlacesLogAt = T + 5.0;
			const ASpaceShip::FPad* Pad = Ship->PadInReach();
			UE_LOG(LogSpaceGame, Display, TEXT("[places] landing: %s, %.0f m from the pad, %.1f m/s, auto %d"), Pad ? *Pad->Name : TEXT("no pad"),
				Pad ? FVector::Dist(Pad->CentreCm, Ship->GetActorLocation()) * 0.01 : -1.0, Ship->SpeedMps(), Ship->IsAutoLanding() ? 1 : 0);
		}
		PictureAt(1, 22.0, TEXT("7_station_approach"));
		if (T > 12.0 && (Ship->IsLanded() || T > 200.0))
		{
			const ASpaceShip::FPad* Pad = Ship->PadInReach();
			const double Off = Pad ? FVector::Dist(Pad->CentreCm, Ship->GetActorLocation()) * 0.01 : -1.0;
			Check(Ship->IsLanded() && Pad && Off < 8.0, FString::Printf(TEXT("landed itself on %s, %.1f m from its middle, after %.0f s"), Pad ? *Pad->Name : TEXT("no pad"), Off, T - 10.5));
			Next();
		}
	}
	else if (PlacesPhase == 4)
	{
		// Standing on the pad: fuel comes aboard. Then out of the seat and into the hall.
		PictureAt(0, 1.5, TEXT("8_station_landed"));
		if (PlacesPictures == 1 && T > 4.0)
		{
			Check(Ship->IsRefuelling() || Ship->JumpFuel() >= 1.0, FString::Printf(TEXT("taking on fuel, %.0f%%"), Ship->JumpFuel() * 100.0));
			Ship->Script.Reset();
			Ship->UnseatPilot();
			FVector At, Facing;
			if (Station->PlayerSpot(TEXT("arrivals"), At, Facing))
			{
				Walker->SetActorLocation(At + Station->GetActorUpVector() * 110.0);
				Walker->FaceAlong(Facing);
			}
			Walker->Script = ASpaceCharacter::FCommands();
			Next();
		}
	}
	else if (PlacesPhase == 5)
	{
		// In the hall: look about, then walk a few paces.
		PictureAt(0, 2.5, TEXT("9_hall"));
		Walk.YawRad = T > 3.0 && T < 5.0 ? 1.0 * DeltaSeconds : 0.0;
		PictureAt(1, 5.5, TEXT("9_hall_turned"));
		Walk.Forward = T > 6.0 && T < 8.5 ? 1.0 : 0.0;
		if (T > 9.5)
		{
			FVector At, Facing;
			const bool bSpot = Station->PlayerSpot(TEXT("arrivals"), At, Facing);
			const double Drop = bSpot ? FVector::DotProduct(At - Walker->GetActorLocation(), Station->GetActorUpVector()) * 0.01 : 0.0;
			Check(bSpot && Drop > -2.0 && Drop < 1.0, FString::Printf(TEXT("standing in the station's hall, feet %.2f m from its floor's height"), -(Drop + 0.9)));
			Check(Station->Folk().Num() > 0, FString::Printf(TEXT("%d people aboard the station"), Station->Folk().Num()));
			Next();
		}
		Walker->Script = Walk;
	}
	else if (PlacesPhase == 6)
	{
		// The station from outside, far and near.
		FVector At, Face;
		if (PlacesPictures == 0 && T < 0.3 && Station->Approach(At, Face))
		{
			Camera->SetActorLocationAndRotation(At, FRotationMatrix::MakeFromXZ(Station->GetActorLocation() - At, Station->GetActorUpVector()).Rotator());
			Camera->GetCameraComponent()->SetFieldOfView(40.f);
			Player->SetViewTarget(Camera);
		}
		PictureAt(0, 2.0, TEXT("10_station_far"));
		if (PlacesPictures == 1 && T > 2.6 && T < 2.9)
		{
			LookFrom(Station, FVector(420.0, 260.0, 160.0), FVector(0.0, 0.0, 0.0));
		}
		PictureAt(1, 4.6, TEXT("11_station_near"));
		if (PlacesPictures == 2 && T > 5.4)
		{
			Next();
		}
	}
	else
	{
		UE_LOG(LogSpaceGame, Display, TEXT("[places] %s"), PlacesFailures == 0 ? TEXT("all checks passed") : TEXT("some checks FAILED"));
		UE_LOG(LogSpaceGame, Display, TEXT("[places] done"));
		FPlatformMisc::RequestExitWithStatus(true, PlacesFailures == 0 ? 0 : 1);
	}
	if (Ship->HasPilot())
	{
		Ship->Script = Fly;
	}
}

void ASpaceGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ShutdownAutoQAObserver();
	FSpaceDiegeticScreenPool::Get().Reset();
	SaveGame();
	Super::EndPlay(EndPlayReason);
}

// --- the world's traffic, where the player can see it ------------------------------------------

void ASpaceGameMode::TickFleets(const float DeltaSeconds)
{
	if (!Sim.IsBuilt() || !Ship || !Battle)
	{
		return;
	}
	FleetClock += DeltaSeconds;
	if (FleetClock < 1.0)
	{
		return;
	}
	FleetClock = 0.0;
	const planet::Vec3d HereM = PlanetUnreal::ToPlanetPosition(Ship->GetActorLocation());
	const bool bOut = Ship->HasPilot() && !Ship->IsLanded() && Ship->JumpState() == ASpaceShip::EJump::None && Ship->AltitudeM() > 20000.0 && Ship->SpeedMps() < 6000.0
		&& (!bScripted || FParse::Param(FCommandLine::Get(), TEXT("LivingWorld")));
	// Those put up already: gone from sight, or all shot down, they go back to the world, which carries on with them.
	for (auto It = FleetCraft.CreateIterator(); It; ++It)
	{
		TArray<TWeakObjectPtr<ASpaceRaider>>& Craft = It.Value();
		Craft.RemoveAll([](const TWeakObjectPtr<ASpaceRaider>& Each) { return !Each.IsValid() || !Each->IsAlive(); });
		double Nearest = 1.0e18;
		for (const TWeakObjectPtr<ASpaceRaider>& Each : Craft)
		{
			Nearest = FMath::Min(Nearest, FVector::Dist(Each->GetActorLocation(), Ship->GetActorLocation()));
		}
		if (Craft.IsEmpty() || !bOut || Nearest > 250000000.0)
		{
			for (const TWeakObjectPtr<ASpaceRaider>& Each : Craft)
			{
				Each->Destroy();
			}
			Sim.SetShown(It.Key(), 0);
			It.RemoveCurrent();
		}
	}
	if (!bOut || Battle->Craft().Num() > 10)
	{
		return;
	}
	// A fleet of the world's out in space within sight (900 km) is put up as its ships: one fleet a second at most.
	for (const FSpaceFleet& Each : Sim.Fleets())
	{
		if (Each.Shown > 0 || Each.Ships <= 0 || FleetCraft.Contains(Each.Id) || Each.State == FSpaceFleet::EState::Gone || Each.State == FSpaceFleet::EState::Docked)
		{
			continue;
		}
		planet::Vec3d AtM = Sim.FleetAt(Each, System);
		// (Laying siege: high over the place, a little out from where its garrison comes up to meet them.)
		const int32 SiegeIndex = Each.State == FSpaceFleet::EState::Besieging ? LocalIndexOf(Each.At) : -1;
		if (SiegeIndex >= 0)
		{
			planet::Vec3d Up;
			AtM = PortSkyM(SiegeIndex, Up) + Up * 6000.0 + planet::normalized(planet::cross(Up, planet::Vec3d(0.0, 0.0, 1.0))) * 5000.0;
		}
		const double FarM = planet::length(AtM - HereM);
		// (Not inside a world: a lane from the ground is out of sight until it has climbed.)
		if (FarM > 900000.0 || planet::length(AtM) < System.HomeRadiusM() + 30000.0 || System.ClearanceM(AtM) < 5000.0)
		{
			continue;
		}
		FVector About = PlanetUnreal::Position(AtM);
		if (FarM < 150000.0 && SiegeIndex < 0)
		{
			// (Right on top of the player: they are seen coming in, a little way off.)
			About = Ship->GetActorLocation() + (Ship->GetActorForwardVector() * 0.8 + FMath::VRand() * 0.5).GetSafeNormal() * 30000000.0;
		}
		const bool bCarrier = Each.Kind == FSpaceFleet::EKind::Hauler || Each.Kind == FSpaceFleet::EKind::Miner;
		const int32 Bound = Each.Moving() ? Each.To : Each.Home;
		// (Bound for a place on the ground: they make for the top of its approach, high over it.)
		const int32 BoundIndex = LocalIndexOf(Bound);
		planet::Vec3d BoundUp;
		const planet::Vec3d BoundM = BoundIndex >= 0 ? PortSkyM(BoundIndex, BoundUp) : AtM;
		const FVector BoundCm = bCarrier ? PlanetUnreal::Position(BoundM) : About;
		const int32 Count = FMath::Min(Each.Ships, 4);
		const TArray<ASpaceRaider*> Made = Battle->SpawnCraft(About, Count, Each.Faction, bCarrier ? ESpaceCraftRole::Hauler : ESpaceCraftRole::Fighter, BoundCm, Each.Id);
		TArray<TWeakObjectPtr<ASpaceRaider>>& Kept = FleetCraft.Add(Each.Id);
		for (ASpaceRaider* Craft : Made)
		{
			Craft->Callsign = Each.Name;
			Kept.Add(Craft);
		}
		Sim.SetShown(Each.Id, Count);
		const double Now = GetWorld()->GetTimeSeconds();
		const double* Called = FleetCalled.Find(Each.Id);
		if (Called && Now - *Called < 120.0)
		{
			break;
		}
		FleetCalled.Add(Each.Id, Now);
		Announce(bCarrier && BoundIndex >= 0 ? FString::Printf(TEXT("%s ON THE SCOPE, BOUND FOR %s"), *Each.Name.ToUpper(), *System.Place(BoundIndex).Name.ToUpper())
			: FString::Printf(TEXT("%s ON THE SCOPE"), *Each.Name.ToUpper()));
		break;
	}
}

// --- escorts -------------------------------------------------------------------------------------

void ASpaceGameMode::TickEscorts(const float DeltaSeconds)
{
	if (!Sim.IsBuilt() || !Ship || !Battle)
	{
		return;
	}
	for (const FSpaceJob* Job : Economy.Taken())
	{
		if (Job->Kind != FSpaceJob::EKind::Escort || Escorts.Contains(Job->Id))
		{
			continue;
		}
		Escorts.Add(Job->Id);
		Sim.HoldForEscort(Job->Fleet);
	}
	const bool bFlying = Ship->HasPilot() && !Ship->IsLanded() && Ship->JumpState() == ASpaceShip::EJump::None;
	for (auto It = Escorts.CreateIterator(); It; ++It)
	{
		const FSpaceJob* Job = Economy.Job(It.Key());
		FEscortRun& Run = It.Value();
		const FSpaceFleet* Convoy = Job ? Sim.Fleet(Job->Fleet) : nullptr;
		const auto Finish = [&](const bool bDone)
		{
			for (const TWeakObjectPtr<ASpaceRaider>& Each : Run.Convoy)
			{
				if (Each.IsValid())
				{
					Each->Destroy();
				}
			}
			if (Job)
			{
				Announce(Economy.Settle(Job->Id, bDone));
				Sim.ReleaseEscort(Job->Fleet);
				if (bDone)
				{
					Sim.AddRenown(5);
					Learn(ESpaceSkill::Leadership, 40.0);
				}
			}
			It.RemoveCurrent();
		};
		if (!Job || Job->State != FSpaceJob::EState::Taken)
		{
			if (Job)
			{
				Sim.ReleaseEscort(Job->Fleet);
			}
			It.RemoveCurrent();
			continue;
		}
		if (!Convoy || Convoy->Ships <= 0 || Convoy->State == FSpaceFleet::EState::Gone)
		{
			Finish(false);
			continue;
		}
		// Flown in one system: an escort who leaves it by a lane leaves the convoy behind.
		if (Run.bStarted && Run.Star != StarHere())
		{
			Finish(false);
			continue;
		}
		// The convoy waits in its port, in whatever system that is, until the escort is there.
		const int32 PortIndex = LocalIndexOf(Job->From);
		if (PortIndex < 0)
		{
			continue;
		}
		// Where the port's traffic comes and goes: over it, for a place on the ground.
		planet::Vec3d Up;
		const planet::Vec3d PortM = PortSkyM(PortIndex, Up);
		const FVector PortCm = PlanetUnreal::Position(PortM);
		if (!Run.bStarted)
		{
			// Waiting in port until the escort is out there with them: up out of the air, and within 150 km.
			if (!bFlying || Ship->AltitudeM() < 10000.0 || FVector::Dist(Ship->GetActorLocation(), PortCm) > 15000000.0)
			{
				continue;
			}
			Run.bStarted = true;
			Run.Star = StarHere();
			const FVector Out = PlanetUnreal::Direction(Up);
			// (Eighty kilometres out; fifteen, for a quick check.)
			const double RunCm = FParse::Param(FCommandLine::Get(), TEXT("EscortShort")) ? 1500000.0 : 8000000.0;
			Run.BoundCm = PortCm + (Out * 0.7 + FMath::VRand() * 0.5).GetSafeNormal() * RunCm;
			// (Near enough: a seventh of the way, but more than the three kilometres at which a hauler is gone into its port.)
			Run.ThereCm = FMath::Max(RunCm * 0.15, 400000.0);
			const int32 Count = FMath::Min(Convoy->Ships, 4);
			const FVector From = PortCm + Out * 300000.0;
			for (ASpaceRaider* Craft : Battle->SpawnCraft(From, Count, Convoy->Faction, ESpaceCraftRole::Hauler, Run.BoundCm, Convoy->Id))
			{
				Run.Convoy.Add(Craft);
			}
			Sim.SetShown(Convoy->Id, Count);
			// And the ones they feared: waiting out along the way.
			const FVector Ambush = PortCm + (Run.BoundCm - PortCm) * 0.55 + FMath::VRand() * 1500000.0;
			Battle->SpawnRaiders(Ambush, FMath::Clamp(1 + Convoy->Ships / 2, 1, 3), 0);
			Announce(FString::Printf(TEXT("%s ARE LEAVING %s: SEE THEM TO THEIR CRUISE POINT"), *Convoy->Name.ToUpper(), *System.Place(PortIndex).Name.ToUpper()));
			continue;
		}
		Run.Convoy.RemoveAll([](const TWeakObjectPtr<ASpaceRaider>& Each) { return !Each.IsValid() || !Each->IsAlive(); });
		if (Run.Convoy.IsEmpty())
		{
			Finish(false);
			continue;
		}
		double Nearest = 1.0e18;
		bool bThere = false;
		for (const TWeakObjectPtr<ASpaceRaider>& Each : Run.Convoy)
		{
			Nearest = FMath::Min(Nearest, FVector::Dist(Each->GetActorLocation(), Ship->GetActorLocation()));
			bThere |= FVector::Dist(Each->GetActorLocation(), Run.BoundCm) < Run.ThereCm;
		}
		if (bThere)
		{
			Finish(true);
			continue;
		}
		// Left behind for a minute: the convoy goes on alone, and the escort is not paid.
		Run.AwayFor = Nearest > 60000000.0 || !bFlying ? Run.AwayFor + DeltaSeconds : 0.0;
		if (Run.AwayFor > 60.0)
		{
			Finish(false);
		}
	}
}

// --- fights, ore, and losing the ship ---------------------------------------------------------

void ASpaceGameMode::TickFight(const float DeltaSeconds)
{
	if (!Ship || !Battle)
	{
		return;
	}
	// What the mining laser has cut goes into the hold, a whole tonne at a time.
	for (int32 Index = 0; Index < static_cast<int32>(ESpaceGood::Count); ++Index)
	{
		const int32 Cut = Ship->TakeMined(static_cast<ESpaceGood>(Index));
		Learn(ESpaceSkill::Mining, Cut * 3.0);
		if (Cut > 0 && Economy.Load(static_cast<ESpaceGood>(Index), Cut) < Cut)
		{
			Announce(TEXT("THE HOLD IS FULL: ORE LEFT BEHIND"));
		}
	}
	for (const FSpaceKill& Kill : Battle->TakeKills())
	{
		if (Kill.Role == ESpaceCraftRole::Escort)
		{
			if (Kill.Slot >= 10)
			{
				// A ship of the player's own, flown on the wing: she is gone, and so is whoever flew her.
				LaidUp.RemoveAll([&Kill](const FKeptShip& Kept) { return Kept.Pilot == Kill.Pilot; });
				Economy.Dismiss(Kill.Pilot);
				Announce(FString::Printf(TEXT("%s IS LOST WITH THEIR SHIP"), *Kill.Pilot.ToUpper()));
				continue;
			}
			// One of the player's own fighters, and whoever was flying it.
			DeckFighters = FMath::Max(DeckFighters - 1, 0);
			if (BayOut.IsValidIndex(Kill.Slot))
			{
				// (The bays close up: the fighters left stand in the first of them.)
				BayOut.RemoveAt(Kill.Slot);
				BayOut.Add(false);
			}
			Economy.Dismiss(Kill.Pilot);
			Announce(FString::Printf(TEXT("%s IS LOST WITH THEIR FIGHTER"), *Kill.Pilot.ToUpper()));
			continue;
		}
		// One of a besieged place's garrison, put up over it: the garrison is a ship the fewer.
		if (Kill.Fleet <= GarrisonFleet(0))
		{
			Sim.GarrisonLost(-Kill.Fleet - 1000, Kill.bByPlayer, Factions);
		}
		// One of the world's fleets: it is a ship the fewer, and its share of the cargo is in the wreck.
		int32 Wreck[static_cast<int32>(ESpaceGood::Count)] = {};
		if (Kill.Fleet > 0)
		{
			if (const FSpaceFleet* Lost = Sim.Fleet(Kill.Fleet); Lost && Lost->Ships > 0)
			{
				for (int32 Good = 0; Good < static_cast<int32>(ESpaceGood::Count); ++Good)
				{
					Wreck[Good] = Lost->Cargo[Good] / Lost->Ships;
				}
			}
			if (const FSpaceFleet* Lost = Sim.Fleet(Kill.Fleet); Lost && Kill.bByPlayer)
			{
				Sim.ShipOfTheirs(Lost->Faction); // (its realm's lords think the worse of the player)
			}
			Sim.ShipLost(Kill.Fleet, Kill.bByPlayer, Factions);
			// A bounty on that very fleet, taken: one of its ships the fewer.
			if (Kill.bByPlayer)
			{
				for (const FSpaceJob* Job : Economy.BountiesAt(-1))
				{
					if (Job->Fleet == Kill.Fleet)
					{
						Announce(Economy.Destroyed(Job->Id));
						break;
					}
				}
			}
		}
		if (Kill.bByPlayer)
		{
			Learn(ESpaceSkill::Gunnery, 25.0);
		}
		int32 KillPlace = -1;
		const FString KillNear = PlaceNear(Ship->GetActorLocation(), &KillPlace);
		const TCHAR* KillWhose = FSpaceFactions::Info(Kill.Faction).Short;
		// What is lost and won near a contested place tells on whoever holds it.
		if (const FSpaceHold* Held = Factions.Hold(HoldNear(KillPlace)))
		{
			const ESpaceFaction Holder = Factions.Owner(Held->Place);
			Factions.Press(Held->Place, Kill.Faction == ESpaceFaction::Kites ? 2.0 : Kill.Faction == Holder ? -4.0 : Kill.Faction == Held->Rival ? 3.0 : 0.0);
		}
		if (!Kill.bByPlayer)
		{
			// The factions' own quarrels: told, all the same.
			if (Kill.Faction != ESpaceFaction::Kites)
			{
				Rumour(FString::Printf(TEXT("A %s %s was lost near %s."), KillWhose, Kill.Role == ESpaceCraftRole::Hauler ? TEXT("hauler") : TEXT("patrol ship"), *KillNear), KillPlace);
			}
			continue;
		}
		Rumour(Kill.Faction == ESpaceFaction::Kites ? FString::Printf(TEXT("Somebody in a %s shot a Red Kite raider out of the sky near %s."), *Ship->Class().Name, *KillNear)
			: FString::Printf(TEXT("A %s with no colours destroyed a %s %s near %s."), *Ship->Class().Name, KillWhose, Kill.Role == ESpaceCraftRole::Hauler ? TEXT("hauler") : TEXT("patrol ship"), *KillNear),
			KillPlace, true);
		Factions.ShipDown(Kill.Faction); // (someone may have been paying for it)
		if (Kill.Job > 0)
		{
			Announce(Economy.Destroyed(Kill.Job));
		}
		if (Kill.Faction == ESpaceFaction::Kites)
		{
			if (Kill.Job <= 0)
			{
				Economy.Pay(180);
				Announce(TEXT("RAIDER DESTROYED: SALVAGE +180 cr"));
			}
			// Everyone the Kites prey on hears of it (the factions' ties see to that).
			Factions.Adjust(ESpaceFaction::Kites, -2.5, TEXT("a raider destroyed"));
		}
		else
		{
			// One of a faction's own ships: they will not forget it, and their enemies will not mind.
			const bool bHauler = Kill.Role == ESpaceCraftRole::Hauler;
			Factions.Adjust(Kill.Faction, bHauler ? -16.0 : -11.0, TEXT("you destroyed one of their ships"));
			int32 Salvaged = 0;
			for (int32 Good = 0; Good < static_cast<int32>(ESpaceGood::Count); ++Good)
			{
				// (About half of what a hauler carried comes through her going up.)
				const int32 Got = Wreck[Good] > 0 ? Economy.Load(static_cast<ESpaceGood>(Good), FMath::Max(Wreck[Good] / 2, 1)) : 0;
				if (Got > 0)
				{
					Salvaged += Got;
					Announce(FString::Printf(TEXT("%d t OF %s TAKEN FROM THE WRECK"), Got, *FString(FSpaceEconomy::Good(static_cast<ESpaceGood>(Good)).Name).ToUpper()));
				}
			}
			if (bHauler && Salvaged == 0 && Kill.Fleet <= 0)
			{
				const ESpaceGood Loot = static_cast<ESpaceGood>(FMath::RandRange(0, static_cast<int32>(ESpaceGood::Count) - 1));
				const int32 Got = Economy.Load(Loot, FMath::RandRange(2, 5));
				Announce(FString::Printf(TEXT("%s HAULER DESTROYED: %d t OF %s TAKEN FROM THE WRECK"), *FString(FSpaceFactions::Info(Kill.Faction).Short).ToUpper(), Got,
					*FString(FSpaceEconomy::Good(Loot).Name).ToUpper()));
			}
		}
		Announce(Factions.TakeNews());
	}
	const planet::Vec3d HereM = PlanetUnreal::ToPlanetPosition(Ship->GetActorLocation());
	// The factions' own traffic: patrols, convoys, raids on them and fights between them, wherever
	// the pilot is in open space to see it.
	for (const FSpaceEvent& Event : Factions.TakeEvents())
	{
		if (Sim.IsBuilt())
		{
			continue; // (the world's own fleets are what is out there now: see TickFleets)
		}
		// (Whether or not the pilot is where it can be seen, it happens, and is talked of.)
		if (Event.Place >= 0 && System.Place(Event.Place).bExists)
		{
			const FString At = Spoken(Event.Place);
			const TCHAR* A = FSpaceFactions::Info(Event.A).Short;
			const TCHAR* B = Event.B < ESpaceFaction::Count ? FSpaceFactions::Info(Event.B).Short : TEXT("");
			Rumour(Event.Kind == FSpaceEvent::EKind::Patrol ? FString::Printf(TEXT("A %s patrol went out past %s, %d ships."), A, *At, Event.Ships)
				: Event.Kind == FSpaceEvent::EKind::Convoy ? FString::Printf(TEXT("%s haulers came through by %s with full holds."), A, *At)
				: Event.Kind == FSpaceEvent::EKind::Raid ? FString::Printf(TEXT("Red Kites hit %s haulers off %s."), B, *At)
				: FString::Printf(TEXT("The %s and the Kites had it out near %s."), A, *At), Event.Place);
		}
		if (bScripted || !Ship->HasPilot() || Ship->IsLanded() || Ship->JumpState() != ASpaceShip::EJump::None || Ship->AltitudeM() < 20000.0 || Ship->SpeedMps() > 6000.0
			|| Battle->Craft().Num() > 5)
		{
			continue;
		}
		// Coming from, or bound for, whichever port is nearest.
		int32 Port = -1;
		double PortM = 1.0e18;
		for (const int32 Place : {FSpaceSystem::Station, FSpaceSystem::Anchorage, FSpaceSystem::Outpost})
		{
			const double Far = planet::length(System.Place(Place).CentreM - HereM);
			if (System.Place(Place).bExists && Far < PortM)
			{
				Port = Place;
				PortM = Far;
			}
		}
		if (Port < 0)
		{
			continue;
		}
		const FVector Bound = PlanetUnreal::Position(System.Place(Port).CentreM);
		const FVector Off = FMath::VRand();
		const FVector About = Ship->GetActorLocation() + (Ship->GetActorForwardVector() * 0.8 + Off * 0.6).GetSafeNormal() * FMath::FRandRange(900000.0, 1300000.0);
		const FString Whose = FString(FSpaceFactions::Info(Event.A).Short).ToUpper();
		switch (Event.Kind)
		{
		case FSpaceEvent::EKind::Patrol:
			Battle->SpawnCraft(About, Event.Ships, Event.A, ESpaceCraftRole::Fighter, About);
			Announce(FString::Printf(TEXT("%s PATROL ON THE SCOPE"), *Whose));
			break;
		case FSpaceEvent::EKind::Convoy:
			Battle->SpawnCraft(About, Event.Ships, Event.A, ESpaceCraftRole::Hauler, Bound);
			Announce(FString::Printf(TEXT("%s HAULERS ON THE SCOPE, BOUND FOR %s"), *Whose, *System.Place(Port).Name));
			break;
		case FSpaceEvent::EKind::Raid:
			Battle->SpawnCraft(About, 2, Event.B, ESpaceCraftRole::Hauler, Bound);
			Battle->SpawnCraft(About + Off * 500000.0, Event.Ships, ESpaceFaction::Kites, ESpaceCraftRole::Fighter, About);
			Announce(FString::Printf(TEXT("%s HAULERS UNDER ATTACK BY RAIDERS"), *FString(FSpaceFactions::Info(Event.B).Short).ToUpper()));
			break;
		default:
			Battle->SpawnCraft(About, 2, Event.A, ESpaceCraftRole::Fighter, About);
			Battle->SpawnCraft(About + Off * 600000.0, Event.Ships, Event.B, ESpaceCraftRole::Fighter, About);
			Announce(FString::Printf(TEXT("%s SHIPS ARE FIGHTING %s"), *Whose, *FString(FSpaceFactions::Info(Event.B).Short).ToUpper()));
			break;
		}
	}
	if (Ship->HasPilot() && !Ship->IsLanded() && Ship->JumpState() == ASpaceShip::EJump::None)
	{
		// Bounties taken: their raiders are found where the board said, when the ship gets there.
		for (const FSpaceJob* Job : Economy.BountiesAt(-1))
		{
			// (A bounty on one of the world's own fleets needs no raiders put up: that fleet is out there, and shows when near.)
			if (Job->To < 0 || Job->Fleet > 0 || BountyWings.Contains(Job->Id))
			{
				continue;
			}
			const FSpacePlace& Haunt = System.Place(Job->To);
			if (planet::length(Haunt.CentreM - HereM) - Haunt.RadiusM * (Haunt.IsBody() ? 3.2 : 1.0) < 30000.0)
			{
				BountyWings.Add(Job->Id);
				Battle->SpawnRaiders(Ship->GetActorLocation() + Ship->GetActorForwardVector() * 700000.0 + Ship->GetActorRightVector() * 250000.0, Job->Targets, Job->Id);
				SpaceLog::Alarm(*this, FString::Printf(TEXT("RAIDERS ON THE SCOPE: %d"), Job->Targets));
			}
		}
		// The rings are rough company: a ship there with something in its hold may be jumped.
		if (!bScripted && !Sim.IsBuilt() && planet::length(System.Place(FSpaceSystem::Rings).CentreM - HereM) < 8000.0)
		{
			AmbushClock -= DeltaSeconds;
			if (AmbushClock <= 0.0)
			{
				AmbushClock = 150.0 + FMath::FRandRange(0.0, 200.0);
				if (Economy.HoldUsed() > 0 && Battle->Raiders().IsEmpty())
				{
					Battle->SpawnRaiders(Ship->GetActorLocation() - Ship->GetActorForwardVector() * 600000.0 + Ship->GetActorUpVector() * 300000.0, FMath::RandRange(1, 2), 0);
					SpaceLog::Alarm(*this, TEXT("RAIDERS: THEY ARE AFTER THE CARGO"));
				}
			}
		}
	}
	// The camp: every raider that falls is paid for, by a bounty if one is in hand, else as salvage.
	for (ASpaceNpc* Raider : CampFolk)
	{
		if (IsValid(Raider) && Raider->IsDead() && !CampCounted.Contains(Raider))
		{
			CampCounted.Add(Raider);
			const TArray<const FSpaceJob*> Wanted = Economy.BountiesAt(FSpaceSystem::Camp);
			if (Wanted.Num() > 0)
			{
				Announce(Economy.Destroyed(Wanted[0]->Id));
			}
			else
			{
				// (What they carried is on them, for whoever goes and looks.)
			}
		}
	}
	// With the camp cleared and the player long gone, more raiders move in.
	const bool bCleared = CampFolk.Num() > 0 && !CampFolk.ContainsByPredicate([](const TObjectPtr<ASpaceNpc>& Each) { return IsValid(Each) && !Each->IsDead(); });
	CampEmptyFor = bCleared && planet::length(CampDir * Planet->Terrain().radiusM() - planet::normalized(HereM) * Planet->Terrain().radiusM()) > 3000.0 ? CampEmptyFor + DeltaSeconds : 0.0;
	if (CampEmptyFor > 600.0)
	{
		CampEmptyFor = 0.0;
		FillCamp();
	}
	// Shot down leading a boarding: her people carry her back (SpaceBoardingAction.cpp).
	if (Walker && Walker->IsDown() && IsLeadingBoarding())
	{
		EndBoardingAction(false);
	}
	// Shot down at a turret: out of it first.
	if (Walker && Walker->IsDown() && Ship && Ship->IsGunning())
	{
		Ship->LeaveTurret();
	}
	// Shot down on foot: the pilot comes to aboard the ship, patched up and billed for it.
	if (Walker && Walker->IsDown())
	{
		const int32 Bill = FMath::Min(Economy.Credits(), 250);
		Economy.Spend(Bill);
		Walker->Revive();
		// (Stood straight on the cabin floor: looked for from above, the first floor found would be the roof.)
		Walker->StandAt(Ship->FromShipM(Ship->StandBySeatM() + FVector(-1.5, 0.0, 0.95)));
		Walker->bGroundFound = true;
		Walker->StandUpAboard(Ship->GetActorForwardVector());
		SpaceFootHud::Woke();
		Announce(FString::Printf(TEXT("YOU WERE SHOT DOWN. YOU COME TO ABOARD YOUR SHIP: %d cr FOR THE PATCHING UP"), Bill));
	}
	if (Ship->IsWrecked())
	{
		// The ship is lost. The pilot wakes at the last port, in a ship put back together, the
		// hold empty and the insurers' excess paid. (A fleet battle she was in goes on without her: for her it is over.)
		if (FleetWar.IsValid())
		{
			FleetWar->PlayerLost();
		}
		Battle->Burst(Ship->GetActorLocation(), 16.0);
		for (ASpaceRaider* Raider : Battle->Craft())
		{
			Raider->Destroy();
		}
		Economy.LoseHold();
		const int32 Excess = FMath::Min(Economy.Credits(), FMath::Max(500, Economy.Credits() / 10));
		Economy.Spend(Excess);
		ASpaceSite* Home = SiteOf(SavedPlace) ? SiteOf(SavedPlace) : Outpost ? Outpost.Get() : Station.Get();
		Ship->Restore(0.6, 1.0);
		if (Home && Home->Pads().Num() > 0)
		{
			Ship->ParkOnPad(Planet, Home->Pads()[0]);
			Announce(FString::Printf(TEXT("SHIP LOST. RECOVERED TO %s: THE HOLD IS GONE, %d cr EXCESS PAID"), *System.Place(Home->Pads()[0].Place).Name, Excess));
		}
		else
		{
			Announce(TEXT("SHIP LOST AND PATCHED UP WHERE IT LAY: THE HOLD IS GONE"));
		}
	}
}

// --- the raiders' camp --------------------------------------------------------------------------

void ASpaceGameMode::SetUpCamp()
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();
	// Seven kilometres beyond the outpost, on the side away from the site: open ground big enough for a ship.
	planet::Vec3d Away = OutpostDir - SiteDir * planet::dot(OutpostDir, SiteDir);
	Away = planet::length(Away) > 1.0e-9 ? planet::normalized(Away) : planet::normalized(planet::cross(SiteDir, planet::Vec3d(0.0, 0.0, 1.0)));
	CampDir = FindClearing(planet::normalized(OutpostDir + Away * (7000.0 / Radius)), Away, 26.0);
	const double Height = FMath::Max(Terrain.heightAt(CampDir), 0.0);
	System.SetCamp(CampDir, Height);
	const FVector Up = PlanetUnreal::Direction(CampDir);
	CampHeading = PlanetUnreal::Direction(planet::normalized(Away - CampDir * planet::dot(Away, CampDir)));
	// Their ship, down on its gear with the ramp open: the same exterior as any other Wyvern in the world, in the Kites' paint.
	SpaceShips::LoadBuilt();
	FString RaiderHull;
	const bool bModern = SpaceShips::Has(TEXT("wyvern_v7"))
		&& SpaceShips::ResolveHullStaticMeshObjectPath(SpaceShips::Class(TEXT("wyvern_v7")), RaiderHull)
		&& RaiderHull.StartsWith(TEXT("/Game/Art/Ships/V7/"));
	UStaticMesh* RaiderV7Mesh = bModern ? FSpaceShipExterior::ResolveHull(RaiderHull) : nullptr;
	const double StandM = RaiderV7Mesh ? SpaceShips::Class(TEXT("wyvern_v7")).GearM : 1.5;
	const FQuat CampBaseQuat = FRotationMatrix::MakeFromZX(Up, CampHeading).ToQuat();
	const FRotator HullRot = RaiderV7Mesh
		? CampBaseQuat.Rotator()
		: (CampBaseQuat * FQuat(FRotator(0.0, -90.0, 0.0))).Rotator();
	AStaticMeshActor* Hull = GetWorld()->SpawnActor<AStaticMeshActor>(
		PlanetUnreal::Position(CampDir * (Radius + Height + StandM)), HullRot);
	UStaticMeshComponent* Body = Hull->GetStaticMeshComponent();
	Body->SetMobility(EComponentMobility::Movable);
	Body->SetCollisionProfileName(TEXT("BlockAll"));
	if (RaiderV7Mesh)
	{
		Body->SetStaticMesh(RaiderV7Mesh);
		Body->EmptyOverrideMaterials();
		CampShip.Build(*Body, SpaceShips::Class(TEXT("wyvern_v7")), FPackageName::ObjectPathToPackageName(RaiderHull), ESpaceFaction::Kites, false, true);
		CampShip.Pose(1.0, 1.0);
	}
	else
	{
		Body->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Ships/Wyvern/SM_ship_wyvern.SM_ship_wyvern")));
		UMaterialInterface* Plain = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Planet/M_Prop.M_Prop"));
		const auto Paint = [Body, Plain, Hull](const TCHAR* Slot, const FLinearColor& Colour)
		{
			const int32 Index = Body->GetMaterialIndex(FName(Slot));
			if (Index != INDEX_NONE && Plain)
			{
				UMaterialInstanceDynamic* Look = UMaterialInstanceDynamic::Create(Plain, Hull);
				Look->SetVectorParameterValue(TEXT("Color"), Colour);
				Body->SetMaterial(Index, Look);
			}
		};
		Paint(TEXT("hull_primary"), FLinearColor(0.035f, 0.03f, 0.032f));
		Paint(TEXT("hull_accent"), FLinearColor(0.45f, 0.012f, 0.01f));
	}
	bCampBuilt = true; // (its raiders are put there by PopulatePlaces)
	UE_LOG(LogSpaceGame, Display, TEXT("[places] raider camp: %.0f m from the outpost"), planet::length(CampDir - OutpostDir) * Radius);
}

void ASpaceGameMode::PopulatePlaces()
{
	if (FParse::Param(FCommandLine::Get(), TEXT("NpcAlignmentShowcase")))
	{
		return;
	}
	// Everyone at a place is a person of the factions' own: so they are put there only once the
	// factions are set up and any kept game has been read (the dead stay dead).
	if (Outpost)
	{
		Outpost->Populate(11, &Factions);
	}
	if (Anchorage)
	{
		Anchorage->Populate(301, &Factions);
	}
	if (Station)
	{
		Station->Populate(101, &Factions);
	}
	if (City)
	{
		City->Populate(501, &Factions);
	}
	if (Claim)
	{
		Claim->Populate(901, &Factions);
	}
	if (Base)
	{
		Base->Populate(701, &Factions);
	}
	int32 ExtraSeed = 1101;
	for (const TObjectPtr<ASpaceSite>& Extra : HelionExtraSites)
	{
		if (Extra)
		{
			Extra->Populate(ExtraSeed, &Factions);
			ExtraSeed += 200;
		}
	}
	bArdenPlacesPopulated = true;
	for (FArdenStreamedSite& Entry : ArdenManifestSites)
	{
		if (Entry.Actor.IsValid())
		{
			Entry.Actor->Populate(Entry.PeopleSeed, &Factions);
		}
	}
	if (bCampBuilt)
	{
		FillCamp();
	}
}

void ASpaceGameMode::FillCamp()
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
	const double Radius = Terrain.radiusM();
	for (ASpaceNpc* Old : CampFolk)
	{
		if (IsValid(Old))
		{
			Old->Destroy();
		}
	}
	CampFolk.Reset();
	CampCounted.Reset();
	++CampRound;
	const FVector Up = PlanetUnreal::Direction(CampDir);
	const FVector Side = FVector::CrossProduct(Up, CampHeading);
	// Five of them, standing about their ship: each a different one of the people, armed.
	static const TCHAR* Looks[] = {TEXT("worker"), TEXT("traveller"), TEXT("guard"), TEXT("trader"), TEXT("bartender")};
	for (int32 Index = 0; Index < 5 && !ASpaceNpc::AreNpcsDisabled(); ++Index)
	{
		const double Angle = UE_TWO_PI * (Index + 0.3) / 5.0;
		const double Out = 1500.0 + 350.0 * (Index % 3);
		const FVector Way = CampHeading * FMath::Cos(Angle) + Side * FMath::Sin(Angle);
		const planet::Vec3d Dir = planet::normalized(PlanetUnreal::ToPlanetPosition(PlanetUnreal::Position(CampDir * Radius) + Way * Out));
		const FVector Floor = PlanetUnreal::Position(Dir * (Radius + FMath::Max(Terrain.heightAt(Dir), 0.0)));
		ASpaceNpc* Raider = GetWorld()->SpawnActor<ASpaceNpc>();
		Raider->Stand(Looks[Index], 40 + Index, Floor, Way, PlanetUnreal::Direction(Dir), -1);
		Raider->Arm(Battle, Planet, 900 + Index);
		// Each is somebody: a Red Kite with a rank and what a raider carries. The first leads them.
		FSpacePerson& Who = Factions.Stranger(ESpaceFaction::Kites, Index == 0 ? 4 : 1 + Index % 2, TEXT("raider"), Looks[Index], 900 + Index + 31 * CampRound);
		Who.Place = FSpaceSystem::Camp;
		Who.bLeader = Index == 0;
		Raider->Bind(Who.Id, Who.Name, Factions.RankName(Who));
		CampFolk.Add(Raider);
	}
	// What they have taken, in strongboxes by their ship: there for whoever clears the camp.
	for (ASpaceStore* Old : CampStores)
	{
		if (IsValid(Old))
		{
			Old->Destroy();
		}
	}
	CampStores.Reset();
	FRandomStream Loot(7001 + 97 * CampRound);
	static const TCHAR* Common[] = {TEXT("salvage"), TEXT("shard"), TEXT("charge_pack"), TEXT("spares"), TEXT("splice"), TEXT("ration"), TEXT("medkit"), TEXT("stim")};
	static const TCHAR* Prize[] = {TEXT("data_core"), TEXT("rifle_2"), TEXT("armour"), TEXT("multitool_2"), TEXT("pistol_2"), TEXT("hull_patch"), TEXT("scanner"), TEXT("insignia")};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FVector Way = (CampHeading * (Index == 0 ? -0.2 : 0.5) + Side * (Index - 1.0) * 0.9).GetSafeNormal();
		const planet::Vec3d Dir = planet::normalized(PlanetUnreal::ToPlanetPosition(PlanetUnreal::Position(CampDir * Radius) + Way * (1150.0 + 140.0 * Index)));
		const FVector Floor = PlanetUnreal::Position(Dir * (Radius + FMath::Max(Terrain.heightAt(Dir), 0.0)));
		const FVector Out = PlanetUnreal::Direction(Dir);
		ASpaceStore* Box = GetWorld()->SpawnActor<ASpaceStore>(Floor, FRotationMatrix::MakeFromZX(Out, FQuat(Out, 0.6 + 1.3 * Index).RotateVector(Way)).Rotator());
		if (!Box)
		{
			continue;
		}
		Box->Fit(false, Index == 0 ? TEXT("The Kites' strongbox") : TEXT("Raiders' plunder"), FLinearColor(0.45f, 0.012f, 0.01f));
		for (int32 Lot = 0; Lot < 4; ++Lot)
		{
			Box->Things().Add(SpaceItems::Find(Common[Loot.RandRange(0, 7)]), Loot.RandRange(1, 4));
		}
		Box->Things().Add(SpaceItems::Find(Prize[Loot.RandRange(0, 7)]), 1, Loot.FRandRange(0.55f, 1.f));
		if (Index == 0)
		{
			// The leader's own: something worth the fight.
			Box->Things().Add(SpaceItems::Find(Prize[Loot.RandRange(0, 4)]), 1, Loot.FRandRange(0.7f, 1.f));
			Box->Things().Add(SpaceItems::Find(TEXT("data_core")), Loot.RandRange(1, 2));
		}
		CampStores.Add(Box);
	}
}

void ASpaceGameMode::TickGroundTest(const float DeltaSeconds)
{
	if (!Walker || (TestPhase == 0 && !StandingReady(DeltaSeconds, TEXT("ground"))))
	{
		return;
	}
	TestClock += DeltaSeconds;
	const double T = TestClock;
	APlayerController* Player = GetWorld()->GetFirstPlayerController();
	const auto Next = [this]()
	{
		++TestPhase;
		TestClock = 0.0;
		TestLogAt = 0.0;
		TestPictures = 0;
		TestNote = 0;
	};
	const auto Check = [this](const bool bOk, const FString& What)
	{
		TestFailures += bOk ? 0 : 1;
		UE_LOG(LogSpaceGame, Display, TEXT("[ground] %s: %s"), *What, bOk ? TEXT("ok") : TEXT("FAILED"));
	};
	const auto PictureAt = [this, T](const int32 Index, const double When, const TCHAR* Name)
	{
		if (TestPictures == Index && T >= When)
		{
			const FString File = ShotDir / FString::Printf(TEXT("ground_%s.png"), Name);
			IFileManager::Get().Delete(*File, false, true, true);
			FScreenshotRequest::RequestScreenshot(File, true, false);
			++TestPictures;
		}
	};
	ASpaceCharacter::FCommands Walk;
	const double Radius = Planet->Terrain().radiusM();
	const int32 Alive = CampFolk.FilterByPredicate([](const TObjectPtr<ASpaceNpc>& Each) { return IsValid(Each) && !Each->IsDead(); }).Num();

	if (TestPhase == 0)
	{
		// Out to the camp: set down sixty metres short of it, behind the raiders' ship's tail, rifle in hand.
		// (At that range a steady rifle tells, and five of them firing from the hip do not all hit.)
		if (TestNote == 0 && T > 1.0)
		{
			TestNote = 1;
			// (Kitted as anyone would be who meant to take on five of them: a marine's hard suit over the jacket.)
			if (PlayerPack.Count(TEXT("armour")) == 0)
			{
				PlayerPack.Add(TEXT("armour"));
			}
			TestCredits = Economy.Credits();
			const planet::Vec3d Back = planet::normalized(PlanetUnreal::ToPlanetPosition(-CampHeading * 100.0));
			const planet::Vec3d Dir = planet::normalized(CampDir + Back * (62.0 / Radius));
			Walker->Place(Planet, Dir, planet::normalized(Back * -1.0));
		}
		Walk.Select = T > 1.5 && T < 1.7 ? 2 : -1;
		if (T > 2.0 && Walker->bGroundFound)
		{
			Check(Alive == 5, FString::Printf(TEXT("at the raiders' camp, %.0f m from the outpost: %d raiders about their ship"), planet::length(CampDir - OutpostDir) * Radius, Alive));
			Next();
		}
	}
	else if (TestPhase == 1)
	{
		// The fight. The script aims as a steady hand would: onto the nearest raider standing, firing when on.
		ASpaceNpc* Mark = nullptr;
		for (ASpaceNpc* Each : CampFolk)
		{
			if (IsValid(Each) && !Each->IsDead() && (!Mark || FVector::Dist(Each->GetActorLocation(), Walker->GetActorLocation()) < FVector::Dist(Mark->GetActorLocation(), Walker->GetActorLocation())))
			{
				Mark = Each;
			}
		}
		if (Mark)
		{
			const FVector Up = Walker->GetActorUpVector();
			const FVector To = (Mark->GetActorLocation() + Up * 15.0 - (Walker->GetActorLocation() + Up * 80.0)).GetSafeNormal();
			const FVector Look = Walker->LookDirection();
			const FVector Level = (Look - Up * FVector::DotProduct(Look, Up)).GetSafeNormal();
			const FVector Right = FVector::CrossProduct(Up, Level);
			const FVector ToLevel = (To - Up * FVector::DotProduct(To, Up)).GetSafeNormal();
			const double Yaw = FMath::Atan2(FVector::DotProduct(ToLevel, Right), FVector::DotProduct(ToLevel, Level));
			const double Pitch = FMath::Asin(FMath::Clamp(FVector::DotProduct(To, Up), -1.0, 1.0)) - Walker->LookPitchRad();
			Walk.YawRad = FMath::Clamp(Yaw, -0.6, 0.6) * FMath::Min(1.0, 9.0 * DeltaSeconds);
			Walk.PitchRad = FMath::Clamp(Pitch, -0.6, 0.6) * FMath::Min(1.0, 9.0 * DeltaSeconds);
			Walk.bFire = FMath::Abs(Yaw) < 0.012 && FMath::Abs(Pitch) < 0.012;
			// (And not stood stock still to be shot at: a step to one side and back, over and over.)
			Walk.Right = FMath::Sin(T * 2.4) > 0.0 ? 0.8 : -0.8;
		}
		TestLow = FMath::Min(TestLow, Walker->HealthShare() * 100.0);
		PictureAt(0, 1.2, TEXT("1_camp"));
		PictureAt(1, 5.0, TEXT("2_firefight"));
		if (T >= TestLogAt)
		{
			TestLogAt = T + 4.0;
			UE_LOG(LogSpaceGame, Display, TEXT("[ground] %d raiders standing; health %.0f%%, lowest %.0f%%"), Alive, Walker->HealthShare() * 100.0, TestLow);
		}
		if (Alive <= 1 || T > 80.0)
		{
			Check(Alive <= 1, FString::Printf(TEXT("%d of 5 raiders shot down in %.0f s"), 5 - Alive, T));
			Check(TestLow < 100.0, FString::Printf(TEXT("they shot back: health fell to %.0f%%"), TestLow));
			Check(Economy.Credits() > TestCredits, FString::Printf(TEXT("paid for them: %d cr"), Economy.Credits() - TestCredits));
			Next();
		}
	}
	else if (TestPhase == 2)
	{
		PictureAt(0, 1.0, TEXT("3_after"));
		// And the worst case: shot down.
		if (TestPictures == 1 && T > 2.0 && TestNote == 0)
		{
			TestNote = 1;
			TestCredits = Economy.Credits();
			Walker->TakeHit(1000.0, Walker->GetActorLocation(), nullptr);
		}
		PictureAt(1, 5.0, TEXT("4_aboard"));
		if (T > 6.0)
		{
			Check(!Walker->IsDown() && Walker->IsAboard() && Economy.Credits() < TestCredits, FString::Printf(TEXT("shot down and picked up: %s"), *BannerText));
			Next();
		}
	}
	else
	{
		UE_LOG(LogSpaceGame, Display, TEXT("[ground] %s"), TestFailures == 0 ? TEXT("all checks passed") : TEXT("some checks FAILED"));
		UE_LOG(LogSpaceGame, Display, TEXT("[ground] done"));
		FPlatformMisc::RequestExitWithStatus(true, TestFailures == 0 ? 0 : 1);
	}
	Walker->Script = Walk;
}

// --- the trade test: buy low, take a job, fly, sell high, fit out, hire --------------------------

void ASpaceGameMode::TickTradeTest(const float DeltaSeconds)
{
	if (!Walker || (!Ship->HasPilot() && TestPhase == 0 && !StandingReady(DeltaSeconds, TEXT("trade"))))
	{
		return;
	}
	TestClock += DeltaSeconds;
	const double T = TestClock;
	const auto Next = [this]()
	{
		++TestPhase;
		TestClock = 0.0;
		TestLogAt = 0.0;
		TestPictures = 0;
	};
	const auto Check = [this](const bool bOk, const FString& What)
	{
		TestFailures += bOk ? 0 : 1;
		UE_LOG(LogSpaceGame, Display, TEXT("[trade] %s: %s"), *What, bOk ? TEXT("ok") : TEXT("FAILED"));
	};
	const auto PictureAt = [this, T](const int32 Index, const double When, const TCHAR* Name)
	{
		if (TestPictures == Index && T >= When)
		{
			const FString File = ShotDir / FString::Printf(TEXT("trade_%s.png"), Name);
			IFileManager::Get().Delete(*File, false, true, true);
			FScreenshotRequest::RequestScreenshot(File, true, false);
			++TestPictures;
		}
	};
	ASpaceShip::FCommands Fly;
	const ESpaceGood Crop = ESpaceGood::Produce;

	if (TestPhase == 0)
	{
		// The trader at the outpost: a word, and their market.
		ASpaceNpc* Trader = nullptr;
		for (AActor* Person : Outpost->Folk())
		{
			ASpaceNpc* Npc = Cast<ASpaceNpc>(Person);
			if (Npc && Npc->Trade() == TEXT("trader") && Npc->InteractPrompt(*Walker).StartsWith(TEXT("Trade")))
			{
				Trader = Npc;
				break;
			}
		}
		if (Trader && T > 0.3 && T < 0.5)
		{
			const FVector Front = Trader->GetActorLocation() + Trader->GetActorForwardVector() * 170.0;
			Walker->Place(Planet, planet::normalized(PlanetUnreal::ToPlanetPosition(Front)), planet::normalized(PlanetUnreal::ToPlanetPosition(-Trader->GetActorForwardVector() * 100.0)));
			Walker->SetActorLocation(Front + Outpost->GetActorUpVector() * 20.0);
		}
		if (Trader && T > 2.5 && TestNote == 0)
		{
			TestCredits = Economy.Credits();
			Trader->Interact(*Walker);
			Check(MenuStack.Find(TEXT("Trade goods")), TEXT("the trader offers a market in person"));
			MenuStack.Pick();
			TestNote = 1;
		}
		PictureAt(0, 3.6, TEXT("1_market"));
		if (TestPictures == 1 && TestNote == 1 && T > 4.2)
		{
			Check(MenuStack.IsOpen() && MenuStack.Find(TEXT("Produce")), TEXT("the trader's market is open, with produce on it"));
			const int32 Price = Economy.BuyPrice(FSpaceSystem::Outpost, Crop);
			for (int32 Tonne = 0; Tonne < 12; ++Tonne)
			{
				MenuStack.Right();
			}
			Check(Economy.Held(Crop) == 12 && Economy.Credits() < TestCredits && Economy.BuyPrice(FSpaceSystem::Outpost, Crop) > Price,
				FString::Printf(TEXT("bought 12 t of produce for %d cr; the price rose from %d to %d"), TestCredits - Economy.Credits(), Price, Economy.BuyPrice(FSpaceSystem::Outpost, Crop)));
			TestNote = 2;
		}
		PictureAt(1, 5.0, TEXT("2_bought"));
		if (TestPictures == 2 && TestNote == 2 && T > 5.8)
		{
			Check(MenuStack.Tab(TEXT("Jobs")), TEXT("the port's other services are a tab away"));
			TestNote = 3;
		}
		PictureAt(2, 6.8, TEXT("3_jobs"));
		if (TestPictures == 3 && TestNote == 3 && T > 7.6)
		{
			// A job for the station if the board has one that fits, else a courier run anywhere.
			int32 Chosen = 0;
			for (const FSpaceJob* Job : Economy.Board(FSpaceSystem::Outpost))
			{
				if (Job->Kind != FSpaceJob::EKind::Bounty && Job->Kind != FSpaceJob::EKind::Supply && Economy.CannotTake(Job->Id).IsEmpty() && (Chosen == 0 || Job->To == FSpaceSystem::Station))
				{
					Chosen = Job->Id;
				}
			}
			Check(Economy.Board(FSpaceSystem::Outpost).Num() >= 3, FString::Printf(TEXT("%d jobs on the board"), Economy.Board(FSpaceSystem::Outpost).Num()));
			if (Chosen != 0)
			{
				Check(Economy.Take(Chosen), FString::Printf(TEXT("took a job: %s, for %d cr"), *Economy.Job(Chosen)->Title, Economy.Job(Chosen)->Reward));
			}
			TestNote = Chosen;
			MenuStack.Close();
			Ship->SeatPilot(Walker);
			Ship->SetDestination(FSpaceSystem::Station);
			Next();
		}
	}
	else if (TestPhase == 1)
	{
		if (T < 4.0)
		{
			Fly.Up = 1.0;
		}
		else if (T < 7.5)
		{
			Fly.Up = 0.6;
			Fly.Forward = 0.5;
			Fly.PitchRad = 0.2 * DeltaSeconds;
		}
		else
		{
			Fly.Forward = 1.0;
			Fly.bBurn = true;
		}
		if (T > 8.0 && (Ship->JumpBlocked().IsEmpty() || T > 120.0))
		{
			Check(Ship->JumpBlocked().IsEmpty(), FString::Printf(TEXT("clear to jump to %s (%s)"), *Ship->DestinationName(), *Ship->JumpBlocked()));
			Fly.bJump = true;
			Next();
		}
	}
	else if (TestPhase == 2)
	{
		Fly.bAutoLand = T > 10.5 && !Ship->IsAutoLanding() && !Ship->IsLanded();
		if (T > 12.0 && (Ship->IsLanded() || T > 200.0))
		{
			Check(Ship->IsLanded() && DockedPlace() == FSpaceSystem::Station, TEXT("landed at Highport"));
			Next();
		}
	}
	else if (TestPhase == 3)
	{
		const FSpaceJob* Job = TestNote > 0 ? Economy.Job(TestNote) : nullptr;
		if (TestPictures == 0 && T > 1.5 && !MenuStack.IsOpen())
		{
			if (Job && Job->To == FSpaceSystem::Station)
			{
				Check(Job->State == FSpaceJob::EState::Done, FString::Printf(TEXT("the job was handed over on landing: %s"), *BannerText));
			}
			OpenServices(FSpaceSystem::Station, TEXT("trader"));
		}
		PictureAt(0, 2.6, TEXT("4_station_market"));
		if (TestPictures == 1 && T > 3.2 && Economy.Held(Crop) > 0)
		{
			const int32 Before = Economy.Credits();
			Check(MenuStack.Find(TEXT("Produce")), TEXT("produce is traded at the station"));
			for (int32 Tonne = 0; Tonne < 12; ++Tonne)
			{
				MenuStack.Left();
			}
			Check(Economy.Held(Crop) == 0 && Economy.Credits() > TestCredits,
				FString::Printf(TEXT("sold the produce for %d cr: %d cr up on the day, with %d cr now"), Economy.Credits() - Before, Economy.Credits() - TestCredits, Economy.Credits()));
		}
		if (TestPictures == 1 && T > 4.2 && TestLogAt < 0.5)
		{
			TestLogAt = 1.0;
			MenuStack.Tab(TEXT("Shipyard"));
			if (MenuStack.Find(TEXT("Mining laser")))
			{
				// Its bay, and the plain one of the two that fit it.
				MenuStack.Pick();
				if (MenuStack.Find(TEXT("Tessel")))
				{
					MenuStack.Pick();
				}
				MenuStack.Back();
			}
		}
		PictureAt(1, 5.2, TEXT("5_shipyard"));
		if (TestPictures == 2 && T > 5.8 && TestLogAt < 1.5)
		{
			TestLogAt = 2.0;
			Check(Ship->Machinery().Has(ESpaceBay::Utility), TEXT("a mining laser was fitted at the shipyard"));
			MenuStack.Tab(TEXT("Crew"));
			// Whoever can be afforded.
			for (const FSpaceCrew* Each : Economy.ForHire(FSpaceSystem::Station))
			{
				if (Each->Fee <= Economy.Credits() && Economy.Crew().IsEmpty())
				{
					const FString Name = Each->Name;
					Check(MenuStack.Find(Name) , FString::Printf(TEXT("%s is on the bar's list"), *Name));
					MenuStack.Pick();
					break;
				}
			}
		}
		PictureAt(2, 6.8, TEXT("6_crew"));
		if (TestPictures == 3 && T > 7.6)
		{
			Check(Economy.Crew().Num() == 1, FString::Printf(TEXT("%d of the crew signed on%s"), Economy.Crew().Num(),
				Economy.Crew().Num() > 0 ? *FString::Printf(TEXT(": %s, %s"), *Economy.Crew()[0].Name, FSpaceEconomy::RoleName(Economy.Crew()[0].Role)) : TEXT("")));
			Check(CrewAboard.Num() == Economy.Crew().Num(), FString::Printf(TEXT("%d of the crew standing at a station aboard"), CrewAboard.Num()));
			// The books, kept and read back, say the same thing.
			FSpaceEconomy Copy;
			Copy.Build(FSpaceSystem::Station, FSpaceSystem::Outpost, FSpaceSystem::Anchorage, 1);
			const bool bRead = Copy.Load(Economy.Save());
			Check(bRead && Copy.Credits() == Economy.Credits() && Copy.Crew().Num() == Economy.Crew().Num() && Copy.Taken().Num() == Economy.Taken().Num(),
				TEXT("the books read back as they were kept"));
			MenuStack.Close();
			OpenLedger();
			Next();
		}
	}
	else if (TestPhase == 4)
	{
		PictureAt(0, 1.0, TEXT("7_books"));
		if (T > 2.0)
		{
			MenuStack.Close();
			Next();
		}
	}
	else
	{
		UE_LOG(LogSpaceGame, Display, TEXT("[trade] %s"), TestFailures == 0 ? TEXT("all checks passed") : TEXT("some checks FAILED"));
		UE_LOG(LogSpaceGame, Display, TEXT("[trade] done"));
		FPlatformMisc::RequestExitWithStatus(true, TestFailures == 0 ? 0 : 1);
	}
	if (Ship->HasPilot())
	{
		Ship->Script = Fly;
	}
}

// --- the fight test: mine a rock, fight raiders, lose the ship ----------------------------------

void ASpaceGameMode::TickFightTest(const float DeltaSeconds)
{
	if (!Walker || (!Ship->HasPilot() && TestPhase == 0 && !StandingReady(DeltaSeconds, TEXT("fight"))))
	{
		return;
	}
	TestClock += DeltaSeconds;
	const double T = TestClock;
	const auto Next = [this]()
	{
		++TestPhase;
		TestClock = 0.0;
		TestLogAt = 0.0;
		TestPictures = 0;
		TestNote = 0;
	};
	const auto Check = [this](const bool bOk, const FString& What)
	{
		TestFailures += bOk ? 0 : 1;
		UE_LOG(LogSpaceGame, Display, TEXT("[fight] %s: %s"), *What, bOk ? TEXT("ok") : TEXT("FAILED"));
	};
	const auto PictureAt = [this, T](const int32 Index, const double When, const TCHAR* Name)
	{
		if (TestPictures == Index && T >= When)
		{
			const FString File = ShotDir / FString::Printf(TEXT("fight_%s.png"), Name);
			IFileManager::Get().Delete(*File, false, true, true);
			FScreenshotRequest::RequestScreenshot(File, true, false);
			++TestPictures;
		}
	};
	ASpaceShip::FCommands Fly;
	// Stick to bring the nose round to a point of the world; returns how far off it still is, radians.
	const auto SteerAt = [this, &Fly, DeltaSeconds](const FVector& Point)
	{
		const FVector Local = Ship->GetActorQuat().UnrotateVector((Point - Ship->GetActorLocation()).GetSafeNormal());
		const double Yaw = FMath::Atan2(Local.Y, Local.X);
		const double Pitch = FMath::Atan2(Local.Z, FMath::Max(Local.X, 0.05));
		// (A firmer hand on the stick once the raiders are about: they do not fly straight either.)
		const double Hand = TestPhase == 3 ? 5.5 : 3.0;
		Fly.YawRad = FMath::Clamp(Yaw, -0.9, 0.9) * Hand * DeltaSeconds;
		Fly.PitchRad = FMath::Clamp(Pitch, -0.9, 0.9) * Hand * DeltaSeconds;
		return FMath::Acos(FMath::Clamp(Local.X, -1.0, 1.0));
	};

	if (TestPhase == 0)
	{
		// Fitted out for the day's work, into the seat, and off to the rocks.
		if (!Ship->HasPilot())
		{
			Economy.Pay(20000);
			FitComponent(FSpaceSystem::Outpost, Ship->Machinery().BayOf(ESpaceBay::Utility), SpaceItems::ForBay(ESpaceBay::Utility, 1)[0], false);
			Ship->SeatPilot(Walker);
			Ship->SetDestination(FSpaceSystem::Shoals);
		}
		if (T < 4.0)
		{
			Fly.Up = 1.0;
		}
		else if (T < 7.5)
		{
			Fly.Up = 0.6;
			Fly.Forward = 0.5;
			Fly.PitchRad = 0.2 * DeltaSeconds;
		}
		else
		{
			Fly.Forward = 1.0;
			Fly.bBurn = true;
		}
		if (T > 8.0 && (Ship->JumpBlocked().IsEmpty() || T > 120.0))
		{
			Check(Ship->JumpBlocked().IsEmpty(), FString::Printf(TEXT("clear to jump to %s (%s)"), *Ship->DestinationName(), *Ship->JumpBlocked()));
			Fly.bJump = true;
			Next();
		}
	}
	else if (TestPhase == 1)
	{
		// Out of the jump by the rocks; then up to the nearest of them.
		PictureAt(0, 10.0, TEXT("1_rocks"));
		if (T > 9.0 && ShoalRocks)
		{
			int32 Nearest = 0;
			double NearestCm = TNumericLimits<double>::Max();
			for (int32 Index = 0; Index < ShoalRocks->NumRocks(); ++Index)
			{
				const double Far = FVector::Dist(ShoalRocks->GetActorTransform().TransformPosition(ShoalRocks->RockAt(Index)), Ship->GetActorLocation());
				if (Far < NearestCm)
				{
					NearestCm = Far;
					Nearest = Index;
				}
			}
			const FVector Rock = ShoalRocks->GetActorTransform().TransformPosition(ShoalRocks->RockAt(Nearest));
			const double Stand = ShoalRocks->RockSizeCm(Nearest) * 0.6 + 45000.0;
			const double Off = SteerAt(Rock);
			Fly.Forward = Off < 0.3 ? FMath::Clamp((NearestCm - Stand) / 60000.0, -0.3, 1.0) : 0.0;
			if (T >= TestLogAt)
			{
				TestLogAt = T + 5.0;
				UE_LOG(LogSpaceGame, Display, TEXT("[fight] closing on a rock: %.0f m off, %.0f m/s"), NearestCm * 0.01, Ship->SpeedMps());
			}
			if (NearestCm < Stand + 6000.0 || T > 120.0)
			{
				Check(NearestCm < Stand + 6000.0, FString::Printf(TEXT("flew up to a rock among %d, %.0f m off"), ShoalRocks->NumRocks(), NearestCm * 0.01));
				Fly.bMineMode = true;
				TestCredits = Nearest;
				Next();
			}
		}
	}
	else if (TestPhase == 2)
	{
		// The laser, held on it.
		const FVector Rock = ShoalRocks->GetActorTransform().TransformPosition(ShoalRocks->RockAt(TestCredits));
		SteerAt(Rock);
		Fly.bFire = T > 1.0 && T < 16.0;
		PictureAt(0, 6.0, TEXT("2_mining"));
		if (T > 18.0)
		{
			const int32 Cut = Economy.Held(ESpaceGood::Ferrite) + Economy.Held(ESpaceGood::Water) + Economy.Held(ESpaceGood::Lumenite);
			Check(Ship->IsMiningMode() && Cut >= 2, FString::Printf(TEXT("cut %d t from it: %d ferrite, %d ice, %d lumenite in the hold"), Cut, Economy.Held(ESpaceGood::Ferrite),
				Economy.Held(ESpaceGood::Water), Economy.Held(ESpaceGood::Lumenite)));
			Fly.bMineMode = true; // back to the guns
			Next();
			TestPhase = 20; // (running dark, first)
		}
	}
	else if (TestPhase == 20)
	{
		// Running dark: a raider 25 km off does not make her out (once the laser has been off long enough not to give
		// her away), and with her lights on it does, and comes for her. Then a second, close behind her.
		if (TestNote == 0 && T > 21.0)
		{
			TestNote = 1;
			Ship->SetLights(0);
			Battle->SpawnRaiders(Ship->GetActorLocation() + Ship->GetActorRightVector() * 2500000.0 + Ship->GetActorUpVector() * 400000.0, 1, 0);
		}
		ASpaceRaider* Far = Battle->Nearest(Ship->GetActorLocation());
		PictureAt(0, 30.0, TEXT("2b_dark"));
		if (TestNote == 1 && T > 33.0)
		{
			TestNote = 2;
			const double Off = Far ? FVector::Dist(Far->GetActorLocation(), Ship->GetActorLocation()) / 100.0 : 0.0;
			Check(Far && Far->After() != Ship && Ship->SeenAtM() < Off, FString::Printf(TEXT("running dark, a raider %.1f km off does not see her (she is seen at %.0f km): it is %s"),
				Off / 1000.0, Ship->SeenAtM() / 1000.0, Far ? *Far->Doing() : TEXT("not there")));
			Ship->SetLights(1);
		}
		if (TestNote == 2 && T > 39.0)
		{
			Check(Far && Far->After() == Ship, FString::Printf(TEXT("lit again (seen at %.0f km), it comes for her: it is %s"), Ship->SeenAtM() / 1000.0, Far ? *Far->Doing() : TEXT("not there")));
			Battle->SpawnRaiders(Ship->GetActorLocation() - Ship->GetActorForwardVector() * 500000.0 + Ship->GetActorUpVector() * 150000.0, 1, 0);
			Next();
			TestPhase = 3;
		}
	}
	else if (TestPhase == 3)
	{
		// Two raiders. The script flies as a careful pilot would: nose to where the locked one
		// will be, firing when it is on, easing off when close.
		ASpaceRaider* Mark = Ship->LockedRaider() ? Ship->LockedRaider() : Battle->Nearest(Ship->GetActorLocation());
		if (Mark)
		{
			const double Far = FVector::Dist(Mark->GetActorLocation(), Ship->GetActorLocation());
			const double Off = SteerAt(Ship->LeadOn(*Mark));
			// (Closing from far off, holding a few hundred metres, backing away from a collision; firing only when
			// the nose is really on it, which is a wider thing close in than far out; and never flying straight, so
			// that those shooting at her have to guess.)
			Fly.Forward = Far > 70000.0 ? 0.8 : Far < 22000.0 ? -0.3 : 0.25;
			Fly.bFire = (Ship->GunsBear() || Off < FMath::Clamp(900.0 / FMath::Max(Far, 1.0), 0.012, 0.04)) && Far < 200000.0;
			Fly.Right = 0.7 * FMath::Sin(T * 1.9);
			Fly.Up = 0.55 * FMath::Sin(T * 1.3 + 1.0);
			Fly.Power = TestNote == 0 ? 2 : 0; // a share more to the weapons
			// (Locked, so that the guns' gimbals have something to follow; and locked afresh when that one is gone.)
			Fly.bNextHostile = !Ship->LockedRaider();
			if (TestNote == 0)
			{
				// (Their time counted from here: the dogfight, not the long way in.)
				for (double& Each : Battle->Tally)
				{
					Each = 0.0;
				}
			}
			TestNote = 1;
		}
		PictureAt(0, 7.0, TEXT("3_raiders"));
		PictureAt(1, 16.0, TEXT("4_fight"));
		if (T >= TestLogAt)
		{
			TestLogAt = T + 2.0;
			int32 TheirShots = 0;
			int32 TheirHits = 0;
			for (const ASpaceRaider* Each : Battle->Raiders())
			{
				TheirShots += Each->ShotsFired;
				TheirHits += Each->ShotsLanded;
			}
			UE_LOG(LogSpaceGame, Display, TEXT("[fight] %d raiders left, nearest %.0f m; shield %.0f%%, hull %.0f%%, %d shots, %d hits; theirs %d shots, %d hits"), Battle->Raiders().Num(), Ship->HostileRangeM(),
				Ship->Shield() * 100.0, Ship->HullLevel() * 100.0, Ship->ShotsFired(), Ship->ShotsLanded(), TheirShots, TheirHits);
			const double* Tally = Battle->Tally;
			UE_LOG(LogSpaceGame, Display, TEXT("[fight]   their time on you: attacking %.0f s (in reach %.0f s, nose on %.0f s), breaking away %.0f s, evading %.0f s, retiring %.0f s; %.0f shots at you in all"),
				Tally[0], Tally[4], Tally[5], Tally[1], Tally[2], Tally[3], Tally[6]);
			for (const ASpaceRaider* Each : Battle->Raiders())
			{
				UE_LOG(LogSpaceGame, Display, TEXT("[fight]   one is %s"), *Each->Doing());
			}
		}
		if (Battle->Raiders().IsEmpty() || T > 240.0 || Ship->HullLevel() < 0.2)
		{
			Check(Battle->Raiders().IsEmpty(), FString::Printf(TEXT("both raiders destroyed in %.0f s; shield %.0f%%, hull %.0f%%; salvage paid"), T, Ship->Shield() * 100.0, Ship->HullLevel() * 100.0));
			Next();
		}
	}
	else if (TestPhase == 4)
	{
		// And the worst case: the ship lost.
		PictureAt(0, 1.0, TEXT("5_after"));
		if (TestPictures == 1 && T > 2.0 && TestNote == 0)
		{
			TestNote = 1;
			Ship->TakeHit(1000.0, Ship->GetActorLocation(), nullptr);
		}
		PictureAt(1, 6.0, TEXT("6_recovered"));
		if (T > 7.0)
		{
			Check(!Ship->IsWrecked() && Ship->IsLanded() && Economy.HoldUsed() == 0 && Ship->HullLevel() > 0.99,
				FString::Printf(TEXT("ship lost and recovered: %s"), *BannerText));
			Next();
		}
	}
	else
	{
		UE_LOG(LogSpaceGame, Display, TEXT("[fight] %s"), TestFailures == 0 ? TEXT("all checks passed") : TEXT("some checks FAILED"));
		UE_LOG(LogSpaceGame, Display, TEXT("[fight] done"));
		FPlatformMisc::RequestExitWithStatus(true, TestFailures == 0 ? 0 : 1);
	}
	Ship->Script = Fly;
}

void ASpaceGameMode::TickWalk(const float DeltaSeconds)
{
	if (!Walker)
	{
		return;
	}
	if (!StandingReady(DeltaSeconds, TEXT("walk")))
	{
		return; // the clock starts when the player is standing on solid ground
	}
	if (WalkElapsed == 0.0)
	{
		WalkStart = Walker->EyePositionM();
	}
	WalkElapsed += DeltaSeconds;
	const double T = WalkElapsed;
	const UCharacterMovementComponent* Movement = Walker->GetCharacterMovement();
	const bool bOnGround = Movement->IsMovingOnGround();
	const double FeetM = Walker->FeetAboveGroundM();
	const double Speed = Walker->GetVelocity().Size() * 0.01;

	// The script. Times are seconds since standing on the ground.
	ASpaceCharacter::FCommands Commands;
	if (T > 1.0 && T < 7.0)
	{
		Commands.Forward = 1.0; // walk
	}
	else if (T >= 7.0 && T < 11.0)
	{
		Commands.Forward = 1.0; // run in a curve
		Commands.bRun = true;
		Commands.YawRad = 0.25 * DeltaSeconds;
	}
	else if (T >= 11.5 && T < 11.7)
	{
		Commands.bJump = true;
	}
	if (T >= 13.0 && !WalkTarget)
	{
		// A crate drops in seven metres ahead, to be shot and then carried.
		const planet::Vec3d Eye = Walker->EyePositionM();
		const planet::Vec3d Up = planet::normalized(Eye);
		const FVector Forward = Walker->GetActorForwardVector();
		const planet::Vec3d Ahead = planet::normalized(PlanetUnreal::ToPlanetPosition(Forward * 100.0));
		WalkTarget = SpawnCrate(planet::normalized(Up + Ahead * (7.0 / Planet->Terrain().radiusM())), 0.6);
	}
	if (T >= 12.6 && T < 12.6 + DeltaSeconds * 1.5)
	{
		Commands.Select = 2; // the rifle, for the crate
	}
	if (T >= 14.5 && T < 16.0)
	{
		Commands.bFire = true;
		Commands.PitchRad = T < 14.5 + DeltaSeconds * 1.5 ? -0.14 : 0.0; // tip the aim down onto the crate once
	}
	else if (T >= 16.0 && T < 16.0 + DeltaSeconds * 1.5)
	{
		Commands.PitchRad = 0.14 - 0.006 * Walker->ShotsFired; // level again (shots nudge the aim up)
	}
	const double CrateM = WalkTarget ? FVector::Dist(WalkTarget->GetActorLocation(), Walker->GetActorLocation()) * 0.01 : 0.0;
	if (T >= 16.5 && WalkPickedAt < 0.0)
	{
		// Walk up to the crate, look down at it and pick it up.
		Commands.Forward = CrateM > 1.7 ? 1.0 : 0.0;
		if (CrateM <= 1.7)
		{
			Commands.PitchRad = -0.8;
			Commands.bUse = true;
			WalkPickedAt = T;
		}
	}
	else if (WalkPickedAt > 0.0 && !bWalkDropped && T > WalkPickedAt + 2.0)
	{
		Commands.bUse = true; // put it down again
		bWalkDropped = true;
	}
	if (bWalkDropped && T >= WalkPickedAt + 4.6 && T < WalkPickedAt + 4.6 + DeltaSeconds * 1.5)
	{
		Commands.Select = 1; // the pistol, once the crate is down
	}
	// (It goes down when it is up: the picture of it was taken while they were still lifting.)
	static double SetsDownAt = -1.;
	if (SetsDownAt < 0. && bWalkDropped && Walker->FocusPrompt() == TEXT("Setting crate down"))
	{
		SetsDownAt = T;
		Commands.PitchRad = -.7;
	}
	bWalkCarried = bWalkCarried || Walker->IsCarrying();
	Walker->Script = Commands;

	if (T > 1.5 && (T < 11.4 || T > 13.0))
	{
		WalkGroundedSeconds += bOnGround ? DeltaSeconds : 0.0;
		WalkMovingSeconds += DeltaSeconds;
		WalkWorstFeetM = FMath::Max(WalkWorstFeetM, FMath::Abs(FeetM));
	}
	if (T >= 11.4 && T <= 13.0)
	{
		WalkJumpPeakM = FMath::Max(WalkJumpPeakM, FeetM);
	}
	if (T >= WalkLogAt)
	{
		WalkLogAt += 2.0;
		UE_LOG(LogSpaceGame, Display, TEXT("[walk] %.0f s: feet %.2f m above the ground, %.1f m/s, %s, %d shots (%d hit), crate %.1f m away%s"),
			T, FeetM, Speed, bOnGround ? TEXT("on the ground") : TEXT("in the air"), Walker->ShotsFired, Walker->ShotsHit, CrateM,
			Walker->IsCarrying() ? TEXT(", carrying it") : TEXT(""));
	}
	// Pictures: through the player's eyes, and of the player from outside (view, orbit in
	// degrees round the body, distance). The outside view is set a few frames ahead of its picture.
	struct FWalkPicture
	{
		double Time;
		const TCHAR* Name;
		bool bOutside;
		double OrbitDeg;
		double BoomCm;
	};
	const FWalkPicture Pictures[] = {
		{0.6, TEXT("body_front"), true, 160.0, 300.0},
		{0.9, TEXT("body_back"), true, 25.0, 300.0},
		{3.0, TEXT("body_walking"), true, 110.0, 380.0},
		{5.0, TEXT("1"), false, 0.0, 0.0},
		{8.5, TEXT("body_running"), true, 0.0, 420.0},
		{13.6, TEXT("body_rifle"), true, 150.0, 260.0},
		{13.9, TEXT("body_rifle_side"), true, 80.0, 260.0},
		{15.2, TEXT("2"), false, 0.0, 0.0},
		{15.6, TEXT("body_firing"), true, 0.0, 330.0},
		{WalkPickedAt > 0.0 ? WalkPickedAt + 1.0 : 1e9, TEXT("3"), false, 0.0, 0.0},
		{WalkPickedAt > 0.0 ? WalkPickedAt + 1.4 : 1e9, TEXT("body_carrying"), true, 140.0, 300.0},
		{SetsDownAt > 0.0 ? SetsDownAt + .55 : 1e9, TEXT("4_setting_down"), false, 0.0, 0.0},
		{WalkPickedAt > 0.0 ? WalkPickedAt + 6.0 : 1e9, TEXT("body_pistol"), true, 150.0, 240.0},
		{WalkPickedAt > 0.0 ? WalkPickedAt + 7.5 : 1e9, TEXT("5_pistol"), false, 0.0, 0.0}, // (well after the outside view: the camera needs a few frames to come in)
	};
	if (WalkPictures < UE_ARRAY_COUNT(Pictures))
	{
		const FWalkPicture& Next = Pictures[WalkPictures];
		Walker->bThirdPerson = Next.bOutside && T >= Next.Time - 0.2;
		if (Walker->bThirdPerson)
		{
			Walker->OrbitRad = FMath::DegreesToRadians(Next.OrbitDeg);
			Walker->BoomCm = Next.BoomCm;
		}
		if (T >= Next.Time)
		{
			++WalkPictures;
			const FString File = ShotDir / FString::Printf(TEXT("walk_%s.png"), Next.Name);
			IFileManager::Get().Delete(*File, false, true, true);
			FScreenshotRequest::RequestScreenshot(File, false, false);
		}
	}
	else
	{
		Walker->bThirdPerson = false;
	}
	if (T > WalkSeconds)
	{
		const double WalkedM = planet::length(Walker->EyePositionM() - WalkStart);
		const double Grounded = WalkMovingSeconds > 0.0 ? WalkGroundedSeconds / WalkMovingSeconds : 0.0;
		const bool bStood = Grounded > 0.9 && WalkWorstFeetM < 0.6;
		const bool bWalked = WalkedM > 20.0;
		const bool bJumped = WalkJumpPeakM > 0.4 && WalkJumpPeakM < 3.0;
		const bool bShot = Walker->ShotsFired > 5 && Walker->ShotsHit > 5;
		UE_LOG(LogSpaceGame, Display,
			TEXT("[walk] stood on the ground %.0f%% of the time, feet never more than %.2f m off it: %s"), Grounded * 100.0, WalkWorstFeetM,
			bStood ? TEXT("ok") : TEXT("FAILED"));
		UE_LOG(LogSpaceGame, Display, TEXT("[walk] covered %.0f m: %s"), WalkedM, bWalked ? TEXT("ok") : TEXT("FAILED"));
		UE_LOG(LogSpaceGame, Display, TEXT("[walk] jump peaked %.2f m up: %s"), WalkJumpPeakM, bJumped ? TEXT("ok") : TEXT("FAILED"));
		UE_LOG(LogSpaceGame, Display, TEXT("[walk] %d shots, %d hit something: %s"), Walker->ShotsFired, Walker->ShotsHit,
			bShot ? TEXT("ok") : TEXT("FAILED"));
		UE_LOG(LogSpaceGame, Display, TEXT("[walk] picked the crate up: %s"), bWalkCarried ? TEXT("ok") : TEXT("FAILED"));
		UE_LOG(LogSpaceGame, Display, TEXT("[walk] done"));
		FPlatformMisc::RequestExitWithStatus(true, 0);
	}
}

void ASpaceGameMode::TickDescent(const float DeltaSeconds)
{
	const planet::TerrainModel& Terrain = Planet->Terrain();
#if WITH_EDITOR
	const bool bCompiling = GShaderCompilingManager && GShaderCompilingManager->IsCompiling();
#else
	const bool bCompiling = false;
#endif
	if (!bCompiling)
	{
		// The clock only runs once shaders are in, so first-run compiling does not eat the flight.
		DescentElapsed += DeltaSeconds;
		// Saving a picture stalls a frame or two by itself; those do not count.
		if (DescentSkipFrames > 0)
		{
			--DescentSkipFrames;
		}
		else
		{
			DescentWorstFrame = FMath::Max(DescentWorstFrame, static_cast<double>(DeltaSeconds));
			if (DeltaSeconds > 0.12f)
			{
				// A stall: say when, and which of the three clocks it was on.
				UE_LOG(LogSpaceGame, Display, TEXT("[descent] stall of %.0f ms at %.1f s: game thread %.0f ms, render thread %.0f ms, graphics card %.0f ms"),
					DeltaSeconds * 1000.0, DescentElapsed, FPlatformTime::ToMilliseconds(GGameThreadTime),
					FPlatformTime::ToMilliseconds(GRenderThreadTime), FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
			}
		}
		DescentBehindSeconds += Planet->IsSettled() ? 0.0 : DeltaSeconds;
	}
	const double T = FMath::Clamp(DescentElapsed / DescentSeconds, 0.0, 1.0);

	// Height falls by the same factor every second (250 km to head height); the camera comes in
	// from the south, 60 km out, and levels off as it nears the ground.
	const planet::Vec3d Up0 = DescentTarget;
	const planet::Vec3d Pole = FMath::Abs(Up0.z) < 0.999 ? planet::Vec3d(0.0, 0.0, 1.0) : planet::Vec3d(1.0, 0.0, 0.0);
	const planet::Vec3d North0 = planet::cross(Up0, planet::normalized(planet::cross(Pole, Up0)));
	const double AltitudeM = 250000.0 * FMath::Pow(1.75 / 250000.0, T);
	const double BackM = 60000.0 * FMath::Square(1.0 - T);
	const planet::Vec3d Up = planet::normalized(Up0 - North0 * (BackM / Terrain.radiusM()));
	const planet::Vec3d CameraM = Up * (Terrain.radiusM() + FMath::Max(Terrain.heightAt(Up), 0.0) + AltitudeM);
	const planet::Vec3d North = planet::normalized(North0 - Up * planet::dot(North0, Up));
	const double Pitch = FMath::DegreesToRadians(FMath::Lerp(-55.0, -4.0, T));
	const planet::Vec3d Look = North * FMath::Cos(Pitch) + Up * FMath::Sin(Pitch);
	Camera->SetActorLocationAndRotation(PlanetUnreal::Position(CameraM),
		FRotationMatrix::MakeFromXZ(PlanetUnreal::Direction(Look), PlanetUnreal::Direction(Up)).Rotator());
	ViewPlanetM = CameraM;

	// A picture and a line of numbers every tenth of the way.
	if (T * 10.0 >= DescentPictures + 1)
	{
		++DescentPictures;
		const FString File = ShotDir / FString::Printf(TEXT("descent_%02d.png"), DescentPictures);
		IFileManager::Get().Delete(*File, false, true, true);
		FScreenshotRequest::RequestScreenshot(File, false, false);
		const FVector Worst = Planet->TakeWorstTimesMs();
		UE_LOG(LogSpaceGame, Display,
			TEXT("[descent] %d/10 at %.0f m: slowest frame %.0f ms (planet: showing %.0f, terrain %.0f, plants %.0f), behind the camera for %.1f s, %d patches, %d trees, %d ground-cover items"),
			DescentPictures, AltitudeM, DescentWorstFrame * 1000.0, Worst.X, Worst.Y, Worst.Z, DescentBehindSeconds, Planet->NumChunks(),
			Planet->NumTrees(), Planet->NumCover());
		DescentWorstFrame = 0.0;
		DescentBehindSeconds = 0.0;
		DescentSkipFrames = 4;
	}
	if (DescentElapsed > DescentSeconds + 3.0)
	{
		UE_LOG(LogSpaceGame, Display, TEXT("[descent] done"));
		FPlatformMisc::RequestExitWithStatus(true, 0);
	}
}

void ASpaceGameMode::TickShots()
{
	const double Now = FPlatformTime::Seconds();
	if (Phase == EShotPhase::Finished)
	{
		return;
	}
	if (bExitWhenDone && Now - StartSeconds > GiveUpSeconds)
	{
		UE_LOG(LogSpaceGame, Error, TEXT("[shots] gave up after %.0f s"), GiveUpSeconds);
		FPlatformMisc::RequestExitWithStatus(true, 2);
		return;
	}

	if (Phase == EShotPhase::Setup)
	{
		ApplyShot(Shots[ShotIndex]);
		Phase = EShotPhase::Settling;
		PhaseStartSeconds = Now;
		QuietSinceSeconds = Now;
		return;
	}

	if (Phase == EShotPhase::Settling)
	{
		bool bCompiling = false;
#if WITH_EDITOR
		bCompiling = (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
			|| FAssetCompilingManager::Get().GetNumRemainingAssets() > 0;
#endif
		if (bCompiling || !Planet->IsSettled())
		{
			QuietSinceSeconds = Now;
			return;
		}
		const double QuietFor = Now - QuietSinceSeconds;
		if (QuietFor < SettleSeconds)
		{
			// The frame rate is measured over the second half of the wait, once things are steady.
			if (QuietFor < SettleSeconds * 0.5)
			{
				MeasureStartSeconds = Now;
				MeasureFrames = 0;
			}
			else
			{
				++MeasureFrames;
			}
			return;
		}
		const double MeasuredSeconds = Now - MeasureStartSeconds;
		const double FramesPerSecond = MeasuredSeconds > 0.0 ? MeasureFrames / MeasuredSeconds : 0.0;
		UE_LOG(LogSpaceGame, Display,
			TEXT("[shots] %s: %d terrain patches, %d trees, %d ground-cover items; ready %.1f s after the move; %.0f frames per second (%.1f ms)"),
			*Shots[ShotIndex].Name, Planet->NumChunks(), Planet->NumTrees(), Planet->NumCover(), QuietSinceSeconds - PhaseStartSeconds,
			FramesPerSecond, FramesPerSecond > 0.0 ? 1000.0 / FramesPerSecond : 0.0);
		if (!bExitWhenDone)
		{
			Phase = EShotPhase::Finished;
			return;
		}
		PendingFile = ShotDir / (Shots[ShotIndex].Name + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*ShotDir, true);
		IFileManager::Get().Delete(*PendingFile, false, true, true);
		if (bLogPerformance)
		{
			// Where the graphics card's time goes in this view, pass by pass, into the log.
			GEngine->Exec(GetWorld(), TEXT("ProfileGPU"));
		}
		FScreenshotRequest::RequestScreenshot(PendingFile, false, false);
		UE_LOG(LogSpaceGame, Display, TEXT("[shots] capturing %s after %.0f s"), *PendingFile, Now - PhaseStartSeconds);
		Phase = EShotPhase::Saving;
		PhaseStartSeconds = Now;
		return;
	}

	if (Phase == EShotPhase::Saving)
	{
		const bool bWritten = IFileManager::Get().FileSize(*PendingFile) > 0;
		if (!bWritten && Now - PhaseStartSeconds < 30.0)
		{
			return;
		}
		if (bWritten)
		{
			UE_LOG(LogSpaceGame, Display, TEXT("[shots] wrote %s"), *PendingFile);
		}
		else
		{
			UE_LOG(LogSpaceGame, Error, TEXT("[shots] no file was written for %s"), *PendingFile);
		}
		++ShotIndex;
		if (ShotIndex < Shots.Num())
		{
			Phase = EShotPhase::Setup;
			return;
		}
		Phase = EShotPhase::Finished;
		UE_LOG(LogSpaceGame, Display, TEXT("[shots] done"));
		// Forced: a normal shutdown can hang for minutes on macOS.
		FPlatformMisc::RequestExitWithStatus(true, 0);
	}
}
